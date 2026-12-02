#include "app/skin_preview_session.h"
#include "app/route_renderer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace locus::app {

SkinPreviewSession::SkinPreviewSession(const core::Chart& demo)
    : demoChart_(demo),chart_(demo),playback_(song_),judge_(chart_),
      session_(chart_,judge_,demo_,playback_) {}

SkinPreviewSession::SkinPreviewSession(const core::Chart& demo,MusicOutputBackend& backend)
    : demoChart_(demo),chart_(demo),song_(backend),playback_(song_),judge_(chart_),
      session_(chart_,judge_,demo_,playback_) {}

std::string SkinPreviewSession::SelectionKey(const LibraryChart* selected) {
    if (!selected) return {};
    return selected->songSetId+"/"+selected->metadata.difficultyId+"/"+selected->gameplayRevision;
}

void SkinPreviewSession::ObserveSelection(const LibraryChart* selected) {
    if (lastLaunch_ && SelectionKey(selected)!=launchSelection_) lastLaunch_.reset();
}

void SkinPreviewSession::RememberLaunch(const LibraryChart* selected,const core::Chart& chart,
        bool custom,double offset,const LocalMusic& audio,const std::wstring& path,
        const std::string& title,const std::filesystem::path& background) {
    launchSelection_=SelectionKey(selected);
    // Encoded bytes are immutable and shared, including downloaded maps
    // whose extracted file may disappear after leaving the online attempt.
    lastLaunch_=Launch{chart,custom,offset,custom?audio.EncodedSource():nullptr,path,title,background};
}

LibraryPlaybackContext SkinPreviewSession::Context() {
    return {song_,loadedPath_,chart_,title_,playback_,judge_,session_,custom_};
}

void SkinPreviewSession::Open(const LibraryChart* selected,SkinPreviewUi& ui,double now,
                              const std::filesystem::path& background) {
    Close(ui);
    open_=true;
    ++revision_;
    ui.status="PREPARING AUTOPLAY";
    if (selected) requested_=*selected;
    background_=background;
    useLastLaunch_=lastLaunch_ && SelectionKey(selected)==launchSelection_;
    startPending_=true;
    gain_.Silent();
    (void)now;
}

void SkinPreviewSession::BeginOpen(SkinPreviewUi& ui,double now) {
    startPending_=false;
    if (useLastLaunch_ && lastLaunch_) {
        const auto& launch=*lastLaunch_;
        if (!launch.custom) { StartDemo(ui,now);return; }
        if (launch.audio && song_.LoadPrepared(launch.path,launch.audio)) {
            chart_=launch.chart;
            title_=launch.title;
            loadedPath_=launch.path;
            background_=launch.background;
            custom_=true;
            playback_.Configure(chart_.bpm,launch.offset,chart_.tempoMap,chart_.ticksPerBeat);
            judge_.SetOffsetSeconds(launch.offset);
            Activate(ui,now);
            return;
        }
    }
    if (requested_) {
        pending_=loader_.Request(*requested_,revision_,Context(),error_);
        if (!pending_) StartDemo(ui,now,error_);
    } else StartDemo(ui,now);
}

void SkinPreviewSession::StartDemo(SkinPreviewUi& ui,double now,const std::string& reason) {
    pending_=false;
    requested_.reset();
    custom_=false;
    chart_=demoChart_;
    title_="BUILT-IN DEMO";
    background_.clear();
    judge_.SetOffsetSeconds(0.0);
    if (!demo_.Ready() && !demo_.Initialize(chart_)) {
        ui.status="AUDIO UNAVAILABLE";
        return;
    }
    Activate(ui,now);
    if (!reason.empty() && ready_) ui.status="DEMO / "+reason;
}

void SkinPreviewSession::Activate(SkinPreviewUi& ui,double now) {
    pending_=false;
    requested_.reset();
    session_.ClearReplay();
    session_.ClearTestOrigin();
    core::PlayMods mods;
    mods.flags=core::ModBit(core::PlayMod::Autoplay);
    session_.SetMods(mods);
    session_.SetGlobalOffsetMs(0);
    ui.duration=session_.DurationSeconds(custom_);
    if (!(ui.duration>0.0)) {ui.status="AUDIO UNAVAILABLE";return;}
    // A diagonal scores two cardinal inputs. The immutable prefix lets
    // scrubbing show the same autoplay combo in O(log notes) without a
    // full judge rebuild or an audio seek for every pointer sample.
    autoPrefix_.clear();
    autoPrefix_.reserve(chart_.turns.size()+1);
    autoPrefix_.push_back(0);
    for (const auto& turn:chart_.turns)
        autoPrefix_.push_back(autoPrefix_.back()+(core::IsDiagonal(turn.direction)?2:1));
    presentation_.EnterPlay();
    gain_.FadeIn(now,kAudioFadeOutSeconds);
    song_.SetVolume(0.0f);
    demo_.SetVolume(0.0f);
    session_.Start(custom_,now);
    ready_=true;
    ui.available=true;
    ui.status="AUTO / "+title_;
    ui.seconds=std::max(0.0,session_.RawSongSeconds(custom_,now));
}

bool SkinPreviewSession::Paused() const noexcept {
    return custom_?playback_.Paused():demo_.Paused();
}

void SkinPreviewSession::PauseFor(bool pause,double now) {
    if (!ready_ || Paused()==pause) return;
    session_.TogglePause(custom_,now);
}

unsigned SkinPreviewSession::Update(SkinPreviewUi& ui,const Skin& skin,
                                    const GameSettings& settings,double now,
                                    bool blocked,bool deviceReady) {
    // Poll a cancelled request even when the preview screen is closed.
    if (!open_) {
        loader_.Poll(nullptr,revision_,Context(),now,error_);
        return 0;
    }
    if (startPending_) {
        if (!deviceReady || outputBlocked_) {
            ui.status="WAITING FOR AUDIO OUTPUT";
            return 0;
        }
        BeginOpen(ui,now);
    }
    const float volume=settings.volume*gain_.Gain(now);
    song_.SetVolume(volume);
    demo_.SetVolume(volume);
    if (pending_ && deviceReady && !outputBlocked_) {
        const auto state=loader_.Poll(requested_?&*requested_:nullptr,revision_,Context(),now,error_);
        if (state==AsyncLibraryPlay::State::Activated) {
            if (requested_ && requested_->installed) background_=loader_.OfflineBackground();
            Activate(ui,now);
        }
        else if (state==AsyncLibraryPlay::State::Failed) StartDemo(ui,now,error_);
    }
    if (!ready_) return 0;
    if (ui.toggleRequested && !blocked) userPaused_=!userPaused_;
    ui.toggleRequested=false;
    const bool hold=blocked || !deviceReady || outputBlocked_ || ui.dragging || userPaused_;
    PauseFor(hold || ui.seekFraction.has_value(),now);
    if (ui.seekFraction) {
        if (!blocked && deviceReady && !outputBlocked_) {
            if (session_.SeekSpectator(custom_,*ui.seekFraction*ui.duration,now))
                presentation_.OnSeek();
        }
        ui.seekFraction.reset();
    }
    if (wasDragging_!=ui.dragging) presentation_.OnSeek();
    wasDragging_=ui.dragging;
    PauseFor(hold,now);
    if (!hold) {
        session_.Update(custom_,now,{});
        if (custom_?playback_.Finished():demo_.Finished()) {
            session_.Restart(custom_,now);
            presentation_.OnSeek();
        }
    }
    const double actual=session_.RawSongSeconds(custom_,now);
    const double at=ui.dragging?std::clamp(ui.dragFraction*ui.duration,0.0,
                            std::max(0.0,ui.duration-0.001)):actual;
    ui.seconds=std::clamp(actual,0.0,ui.duration);
    ui.paused=userPaused_;
    // Share PLAY's exact route compilation, break transitions, camera,
    // and marker visibility. A scrub is a discontinuity, not motion.
    if (ui.dragging) presentation_.OnSeek();
    GameplayView input{chart_,judge_,session_.Flash(),title_,at,
        custom_?playback_.OffsetSeconds():0.0,hold,false,custom_,1.0,
        "AUTO",settings.hitFlash,settings,skin};
    input.spectator=true;
    view_.emplace(presentation_.Prepare(input,true,blocked,now));
    hud_=MakeGameplayHudStats(judge_,1.0);
    if (ui.dragging && view_->timedRoute) {
        const auto& turns=view_->timedRoute->Turns();
        const auto end=std::upper_bound(turns.begin(),turns.end(),at,
            [](double seconds,const core::TimedTurn& turn){return seconds<turn.songSeconds;});
        const auto index=static_cast<std::size_t>(end-turns.begin());
        if (index<autoPrefix_.size()) {
            hud_.grades={autoPrefix_[index],0,0,0};
            hud_.combo=autoPrefix_[index];
        }
    }
    const unsigned hits=session_.TakeHitSoundCount();
    return hold?0:hits;
}

void SkinPreviewSession::Close(SkinPreviewUi& ui) {
    loader_.Cancel();
    requested_.reset();
    session_.Stop(custom_);
    playback_.Stop();
    song_.Shutdown();
    demo_.Shutdown();
    loadedPath_.clear();
    background_.clear();
    open_=startPending_=useLastLaunch_=pending_=ready_=custom_=userPaused_=wasDragging_=false;
    view_.reset();
    autoPrefix_.clear();
    presentation_.EnterPlay();
    ui=SkinPreviewUi{};
}

void SkinPreviewSession::ReleaseOutput(double now) {
    outputBlocked_=true;
    PauseFor(true,now);
    song_.ReleaseOutput(now);
    demo_.ReleaseOutput(now);
}

bool SkinPreviewSession::RestoreOutput(double now) {
    const bool songReady=song_.RestoreOutput(now);
    const bool demoReady=demo_.RestoreOutput(now);
    outputBlocked_=!(songReady&&demoReady);
    return !outputBlocked_;
}

void SkinPreviewSession::Shutdown() {
    SkinPreviewUi unused;
    Close(unused);
    lastLaunch_.reset();
}

} // namespace locus::app
