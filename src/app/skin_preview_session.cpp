#include "app/skin_preview_session.h"
#include "app/route_renderer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace locus::app {

SkinPreviewSession::SkinPreviewSession(const core::Chart& demo)
    : demoChart_(demo),chart_(demo),playback_(song_),judge_(chart_),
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
        const std::string& title) {
    launchSelection_=SelectionKey(selected);
    // Encoded bytes are immutable and shared, including downloaded maps
    // whose extracted file may disappear after leaving the online attempt.
    lastLaunch_=Launch{chart,custom,offset,custom?audio.EncodedSource():nullptr,path,title};
}

LibraryPlaybackContext SkinPreviewSession::Context() {
    return {song_,loadedPath_,chart_,title_,playback_,judge_,session_,custom_};
}

void SkinPreviewSession::Open(const LibraryChart* selected,SkinPreviewUi& ui,double now) {
    Close(ui);
    open_=true;
    ++revision_;
    ui.status="PREPARING AUTOPLAY";
    if (lastLaunch_ && SelectionKey(selected)==launchSelection_) {
        const auto& launch=*lastLaunch_;
        if (!launch.custom) { StartDemo(ui,now);return; }
        if (launch.audio && song_.LoadPrepared(launch.path,launch.audio)) {
            chart_=launch.chart;
            title_=launch.title;
            loadedPath_=launch.path;
            custom_=true;
            playback_.Configure(chart_.bpm,launch.offset,chart_.tempoMap,chart_.ticksPerBeat);
            judge_.SetOffsetSeconds(launch.offset);
            Activate(ui,now);
            return;
        }
    }
    if (selected) {
        requested_=*selected;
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
    const double offset=custom_?playback_.OffsetSeconds():0.0;
    if (!route_.Compile(chart_,offset)) {
        ui.status="INVALID PREVIEW ROUTE";
        return;
    }
    ui.duration=session_.DurationSeconds(custom_);
    if (!(ui.duration>0.0)) {ui.status="AUDIO UNAVAILABLE";return;}
    camera_.Reset();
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

unsigned SkinPreviewSession::Update(SkinPreviewUi& ui,const Skin& skin,double now,float volume,
                                    bool blocked,bool deviceReady) {
    // Poll a cancelled request even when the preview screen is closed.
    if (!open_) {
        loader_.Poll(nullptr,revision_,Context(),now,error_);
        return 0;
    }
    song_.SetVolume(volume);
    demo_.SetVolume(volume);
    if (pending_ && deviceReady && !outputBlocked_) {
        const auto state=loader_.Poll(requested_?&*requested_:nullptr,revision_,Context(),now,error_);
        if (state==AsyncLibraryPlay::State::Activated) Activate(ui,now);
        else if (state==AsyncLibraryPlay::State::Failed) StartDemo(ui,now,error_);
    }
    if (!ready_) return 0;
    if (ui.toggleRequested && !blocked) userPaused_=!userPaused_;
    ui.toggleRequested=false;
    const bool hold=blocked || !deviceReady || outputBlocked_ || ui.dragging || userPaused_;
    PauseFor(hold,now);
    if (ui.seekFraction) {
        if (!blocked && deviceReady && !outputBlocked_) {
            if (session_.SeekSpectator(custom_,*ui.seekFraction*ui.duration,now))
                camera_.Reset();
        }
        ui.seekFraction.reset();
    }
    if (wasDragging_!=ui.dragging) camera_.Reset();
    wasDragging_=ui.dragging;
    PauseFor(hold,now);
    if (!hold) {
        session_.Update(custom_,now,{});
        if (custom_?playback_.Finished():demo_.Finished()) {
            session_.Restart(custom_,now);
            camera_.Reset();
        }
    }
    const double actual=session_.RawSongSeconds(custom_,now);
    const double at=ui.dragging?std::clamp(ui.dragFraction*ui.duration,0.0,
                            std::max(0.0,ui.duration-0.001)):actual;
    ui.seconds=std::clamp(actual,0.0,ui.duration);
    ui.paused=userPaused_;
    PrepareRoutePreview(route_,at,skin.lookaheadMs,preview_);
    const float step=StepForTimedRoute(skin.baseSpeedPxPerSecond,route_);
    // Recenter each scrub sample: the camera must not treat a seek as
    // actual player movement. Ordinary playback uses the real follower.
    if (ui.dragging) camera_.Reset();
    cameraAnchor_=camera_.Follow(preview_.marker,step,now,hold,skin.cameraLagMs);
    hud_=MakeGameplayHudStats(judge_,1.0);
    if (ui.dragging) {
        const auto& turns=route_.Turns();
        const auto end=std::upper_bound(turns.begin(),turns.end(),at,
            [](double seconds,const core::TimedTurn& turn){return seconds<turn.songSeconds;});
        hud_.grades={static_cast<int>(end-turns.begin()),0,0,0};
        hud_.combo=static_cast<int>(end-turns.begin());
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
    open_=pending_=ready_=custom_=userPaused_=wasDragging_=false;
    preview_.ready=false;
    preview_.spans.clear();
    preview_.turnsFarToNear.clear();
    camera_.Reset();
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
