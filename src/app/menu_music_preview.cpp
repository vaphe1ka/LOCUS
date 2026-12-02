#include "app/menu_music_preview.h"
#include "app/online_revision.h"
#include "app/image_asset_decode.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <utility>

namespace locus::app {

bool MenuMusicPreview::Initialize(const core::Chart& demo) {
    // Headless checks may have no device: silently keep the preview disabled.
    return demo_.Initialize(demo);
}

void MenuMusicPreview::CancelRead() noexcept {
    if (cancelRead_) cancelRead_->store(true,std::memory_order_relaxed);
}

void MenuMusicPreview::DiscardFinishedRead() {
    if (reader_.valid() && reader_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try { (void)reader_.get(); } catch (...) {}
        cancelRead_.reset();
        readingKey_={};
    }
}

void MenuMusicPreview::QueueSwitch(Source source,const PreviewKey& key,int startMs,double now) {
    pending_=source;
    pendingKey_=key;
    pendingStartMs_=startMs;
    switching_=true;
    if (active_==Source::None) ActivatePending(now);
    else envelope_.FadeOut(now);
}

bool MenuMusicPreview::Select(const LibrarySong* selected,
                              const LibraryChart* difficulty,
                              double now, std::string& error) {
    if (outputSuspended_) { error.clear();return true; }
    const Source desired=selected?Source::Song:Source::Demo;
    const auto* installed=selected&&selected->installed?
        (difficulty&&difficulty->installed==selected->installed?difficulty:
            (selected->charts.empty()?nullptr:&selected->charts.front())):nullptr;
    const PreviewKey key=installed?PreviewKey{{},selected->id}:
        PreviewKey{selected?(difficulty?difficulty->audioFile:selected->audioFile).wstring():std::wstring{},{}};

    const int startMs=selected?selected->previewStartMs:0;
    if (desired!=wanted_ || key!=wantedKey_ || startMs!=wantedStartMs_) {
        wanted_=desired;
        wantedKey_=key;
        wantedStartMs_=startMs;
        wantedAt_=now;
        error_.clear();
        if (desired!=Source::Song || readingKey_!=key) CancelRead();
        // Never activate a staged decoder for a superseded selection.
        if (switching_ && (pending_!=desired || pendingKey_!=key || pendingStartMs_!=startMs)) {
            switching_=false;
            pending_=Source::None;
            pendingKey_={};
            staged_.Shutdown();stagedArtwork_.reset();
            if (active_!=Source::None) envelope_.Restore(now);
        }
    }
    if (reader_.valid() && reader_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        ReadOutcome result;
        try { result=reader_.get(); }
        catch (const std::exception& e) { result.error=e.what(); }
        catch (...) { result.error="Unexpected audio read failure."; }
        const bool current=desired==Source::Song && readingKey_==key &&
            cancelRead_ && !cancelRead_->load(std::memory_order_relaxed);
        cancelRead_.reset();
        readingKey_={};
        if (current) {
            if (!result.source) error_=result.error.empty()?"Audio read failed.":std::move(result.error);
            else {
                // All raylib device/decoder operations stay on the owner
                // thread. Only file bytes cross the worker boundary.
                LocalMusic candidate(song_.Backend());
                candidate.SetVolume(0.0f);
                if (candidate.LoadPrepared(result.decoderPath,std::move(result.source))) {
                    staged_.SwapWith(candidate);
                    stagedArtwork_=std::move(result.artwork);
                    QueueSwitch(desired,key,startMs,now);
                } else error_=candidate.Error();
            }
        }
    }
    if (!error_.empty()) { error=error_; return false; }
    error.clear();
    if ((switching_ && pending_==desired && pendingKey_==key && pendingStartMs_==startMs) ||
        (!switching_ && active_==desired && loadedKey_==key && activeStartMs_==startMs)) return true;
    if (desired==Source::Song && key.Empty()) {
        error=error_="Selected song has no audio file.";
        return false;
    }
    if (desired==Source::Demo || (key==loadedKey_ && song_.Ready())) {
        staged_.Shutdown();stagedArtwork_.reset();
        QueueSwitch(desired,key,startMs,now);
        return true;
    }
    // A held arrow should not initiate a read for every transient row.
    // One bounded in-flight read; the latest selection is reconsidered
    // once the previous request has drained or cancelled.
    if (!reader_.valid() && now-wantedAt_>=0.06) {
        try {
            auto stop=std::make_shared<std::atomic<bool>>(false);
            readingKey_=key;
            cancelRead_=stop;
            reader_=std::async(std::launch::async,[key,stop,
                chart=installed?std::optional<LibraryChart>(*installed):std::nullopt] {
                ReadOutcome result;
                std::unique_ptr<online::PreparedOfflineChart> lease;
                result.decoderPath=key.localPath;
                if(chart){
                    lease=chart->OpenInstalled(result.error,stop.get());
                    if(!lease)return result;
                    result.decoderPath=lease->Audio().wstring();
                }
                result.source=ReadEncodedMusic(result.decoderPath,result.error,stop.get());
                if(result.source&&lease&&!lease->Background().empty()&&!stop->load()){
                    auto pixels=std::shared_ptr<Image>(new Image{},[](Image* p){
                        if(p->data)UnloadImage(*p);delete p;
                    });
                    std::string artError;
                    if(DecodeImageAssetFile(lease->Background(),*pixels,artError))
                        result.artwork=std::move(pixels);
                }
                // The verified extraction is retired on this worker. Only
                // immutable encoded audio and decoded pixels cross threads.
                return result;
            });
        } catch (const std::exception& e) {
            cancelRead_.reset();
            readingKey_={};
            error=error_=e.what();
            return false;
        }
    }
    return true;
}

std::shared_ptr<const Image> MenuMusicPreview::InstalledArtwork() const noexcept {
    if(wantedKey_.publication.empty())return {};
    if(switching_&&pendingKey_==wantedKey_&&stagedArtwork_)return stagedArtwork_;
    return loadedKey_==wantedKey_?activeArtwork_:nullptr;
}
void MenuMusicPreview::StopActive() {
    if (active_ == Source::Demo) demo_.Stop();
    if (active_ == Source::Song) song_.Stop();
    active_ = Source::None;
}

void MenuMusicPreview::ActivatePending(double now) {
    StopActive();
    if (pending_ == Source::None) {
        song_.Shutdown(); // The preview no longer owns any encoded song bytes.
        loadedKey_={};
        activeArtwork_.reset();stagedArtwork_.reset();
        staged_.Shutdown();
        switching_ = false;
        envelope_.Silent();
        return;
    }
    if (pending_ == Source::Demo) {
        song_.Shutdown();
        staged_.Shutdown();
        demo_.SetVolume(0.0f);
        demo_.Start(now);
        active_ = Source::Demo;
        loadedKey_={};
        activeArtwork_.reset();stagedArtwork_.reset();
    } else {
        if (pendingKey_ != loadedKey_ || !song_.Ready()) {
            song_.SwapWith(staged_);
            activeArtwork_=std::move(stagedArtwork_);
        }
        staged_.Shutdown(); // Retire the displaced or superseded decoder.
        loadedKey_ = pendingKey_;
        song_.SetSpeed(1.0, now);
        song_.SetVolume(0.0f);
        if (song_.Ready()) {
            const double from = pendingStartMs_ / 1000.0;
            const double safeFrom = from + 0.10 < song_.DurationSeconds()
                ? from : 0.0;
            song_.StartAt(now, safeFrom);
        }
        active_ = Source::Song;
    }
    activeStartMs_ = pendingStartMs_;
    pending_ = Source::None;
    pendingKey_={};
    switching_ = false;
    envelope_.FadeIn(now);
}

void MenuMusicPreview::FadeOut(double now) {
    wanted_=Source::None;
    wantedKey_={};
    error_.clear();
    CancelRead();
    // A suspended preview (PLAY/RESULTS or a modal) must not be resumed
    // just to fade out when entering a different screen.
    if (paused_) {
        pending_=Source::None;
        pendingKey_={};
        ActivatePending(now);
        paused_=false;
        return;
    }
    // Repeated requests (e.g. empty filtered selection) must not restart
    // the same fade every frame and keep the old song audible forever.
    if ((switching_ && pending_==Source::None) ||
        (!switching_ && active_==Source::None)) return;
    const bool wasSwitching=switching_;
    pending_ = Source::None;
    pendingKey_={};
    staged_.Shutdown();stagedArtwork_.reset();
    switching_ = true;
    if (active_ == Source::None) ActivatePending(now);
    else if (!wasSwitching) envelope_.FadeOut(now);
}

void MenuMusicPreview::Update(double now, float masterVolume) {
    if (wanted_==Source::None) DiscardFinishedRead();
    if (paused_ || outputSuspended_) return;
    if (active_ == Source::Song) song_.Update(now);
    if (active_ == Source::Demo) demo_.Update(now);
    if (switching_ && envelope_.Finished(now)) ActivatePending(now);

    const float volume = std::clamp(masterVolume, 0.0f, 1.0f) *
                         envelope_.Gain(now);
    if (active_ == Source::Song) {
        song_.SetVolume(volume);
        if (song_.Finished() && !switching_) {
            // Listen continually in SongSelect; restart using the stored
            // song-time origin rather than falling silent at EOF.
            const double from = activeStartMs_ / 1000.0;
            const double safeFrom = from + 0.10 < song_.DurationSeconds()
                ? from : 0.0;
            song_.StartAt(now, safeFrom);
            envelope_.FadeIn(now);
        }
    } else if (active_ == Source::Demo) {
        demo_.SetVolume(volume);
        if (demo_.Finished() && !switching_) {
            demo_.Start(now);
            envelope_.FadeIn(now);
        }
    }
}

void MenuMusicPreview::Pause(double now) {
    if (paused_) return;
    paused_ = true;
    pausedAt_ = now;
    if (active_ == Source::Song && song_.Playing()) song_.Pause(now);
    if (active_ == Source::Demo && demo_.Playing()) demo_.Pause(now);
}

void MenuMusicPreview::Resume(double now) {
    if (!paused_) return;
    paused_ = false;
    envelope_.Shift(now - pausedAt_);
    if (active_ == Source::Song && song_.Paused()) song_.Resume(now);
    if (active_ == Source::Demo && demo_.Paused()) demo_.Resume(now);
}

void MenuMusicPreview::ReleaseOutput(double now) {
    if (!outputSuspended_) {
        outputReleasedAt_=now;
        outputSuspended_=true;
    }
    song_.ReleaseOutput(now);
    staged_.ReleaseOutput(now);
    demo_.ReleaseOutput(now);
}

bool MenuMusicPreview::RestoreOutput(double now) {
    const bool songReady=song_.RestoreOutput(now);
    const bool stagedReady=staged_.RestoreOutput(now);
    const bool demoReady=demo_.RestoreOutput(now);
    if (!songReady || !stagedReady || !demoReady) return false;
    if (outputSuspended_) {
        if (!paused_) {
            envelope_.Shift(now-outputReleasedAt_);
            if (active_==Source::Song && song_.Paused()) song_.Resume(now);
            if (active_==Source::Demo && demo_.Paused()) demo_.Resume(now);
        }
        outputSuspended_=false;
        error_.clear(); // retry a selection that failed during device loss
    }
    return true;
}

void MenuMusicPreview::Shutdown() {
    CancelRead();
    if (reader_.valid()) { try { (void)reader_.get(); } catch (...) {} }
    cancelRead_.reset();
    readingKey_={};
    wanted_=Source::None;
    wantedKey_={};
    error_.clear();
    StopActive();
    song_.Shutdown();
    staged_.Shutdown();
    demo_.Shutdown();
    activeArtwork_.reset();stagedArtwork_.reset();
    loadedKey_={};
    pendingKey_={};
    switching_ = false;
    paused_ = false;
    outputSuspended_=false;
}

} // namespace locus::app
