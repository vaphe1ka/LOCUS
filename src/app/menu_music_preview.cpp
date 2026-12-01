#include "app/menu_music_preview.h"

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
        readingPath_.clear();
    }
}

void MenuMusicPreview::QueueSwitch(Source source,const std::wstring& path,int startMs,double now) {
    pending_=source;
    pendingPath_=path;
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
    const auto path=selected?(difficulty?difficulty->audioFile:selected->audioFile).wstring():std::wstring{};
    const int startMs=selected?selected->previewStartMs:0;
    if (desired!=wanted_ || path!=wantedPath_ || startMs!=wantedStartMs_) {
        wanted_=desired;
        wantedPath_=path;
        wantedStartMs_=startMs;
        wantedAt_=now;
        error_.clear();
        if (desired!=Source::Song || readingPath_!=path) CancelRead();
        // Never activate a staged decoder for a superseded selection.
        if (switching_ && (pending_!=desired || pendingPath_!=path || pendingStartMs_!=startMs)) {
            switching_=false;
            pending_=Source::None;
            pendingPath_.clear();
            staged_.Shutdown();
            if (active_!=Source::None) envelope_.Restore(now);
        }
    }
    if (reader_.valid() && reader_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        ReadOutcome result;
        try { result=reader_.get(); }
        catch (const std::exception& e) { result.error=e.what(); }
        catch (...) { result.error="Unexpected audio read failure."; }
        const bool current=desired==Source::Song && readingPath_==path &&
            cancelRead_ && !cancelRead_->load(std::memory_order_relaxed);
        cancelRead_.reset();
        readingPath_.clear();
        if (current) {
            if (!result.source) error_=result.error.empty()?"Audio read failed.":std::move(result.error);
            else {
                // All raylib device/decoder operations stay on the owner
                // thread. Only file bytes cross the worker boundary.
                LocalMusic candidate(song_.Backend());
                candidate.SetVolume(0.0f);
                if (candidate.LoadPrepared(path,std::move(result.source))) {
                    staged_.SwapWith(candidate);
                    QueueSwitch(desired,path,startMs,now);
                } else error_=candidate.Error();
            }
        }
    }
    if (!error_.empty()) { error=error_; return false; }
    error.clear();
    if ((switching_ && pending_==desired && pendingPath_==path && pendingStartMs_==startMs) ||
        (!switching_ && active_==desired && loadedPath_==path && activeStartMs_==startMs)) return true;
    if (desired==Source::Song && path.empty()) {
        error=error_="Selected song has no audio file.";
        return false;
    }
    if (desired==Source::Demo || (path==loadedPath_ && song_.Ready())) {
        staged_.Shutdown();
        QueueSwitch(desired,path,startMs,now);
        return true;
    }
    // A held arrow should not initiate a read for every transient row.
    // One bounded in-flight read; the latest selection is reconsidered
    // once the previous request has drained or cancelled.
    if (!reader_.valid() && now-wantedAt_>=0.06) {
        try {
            auto stop=std::make_shared<std::atomic<bool>>(false);
            readingPath_=path;
            cancelRead_=stop;
            reader_=std::async(std::launch::async,[path,stop] {
                ReadOutcome result;
                result.source=ReadEncodedMusic(path,result.error,stop.get());
                return result;
            });
        } catch (const std::exception& e) {
            cancelRead_.reset();
            readingPath_.clear();
            error=error_=e.what();
            return false;
        }
    }
    return true;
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
        loadedPath_.clear();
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
        loadedPath_.clear();
    } else {
        if (pendingPath_ != loadedPath_ || !song_.Ready()) {
            song_.SwapWith(staged_);
        }
        staged_.Shutdown(); // Retire the displaced or superseded decoder.
        loadedPath_ = pendingPath_;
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
    pendingPath_.clear();
    switching_ = false;
    envelope_.FadeIn(now);
}

void MenuMusicPreview::FadeOut(double now) {
    wanted_=Source::None;
    wantedPath_.clear();
    error_.clear();
    CancelRead();
    // A suspended preview (PLAY/RESULTS or a modal) must not be resumed
    // just to fade out when entering a different screen.
    if (paused_) {
        pending_=Source::None;
        pendingPath_.clear();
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
    pendingPath_.clear();
    staged_.Shutdown();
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
    readingPath_.clear();
    wanted_=Source::None;
    wantedPath_.clear();
    error_.clear();
    StopActive();
    song_.Shutdown();
    staged_.Shutdown();
    demo_.Shutdown();
    loadedPath_.clear();
    pendingPath_.clear();
    switching_ = false;
    paused_ = false;
    outputSuspended_=false;
}

} // namespace locus::app
