#pragma once

#include "app/audio_volume_fade.h"
#include "app/play_presentation.h"
#include "app/game_session.h"
#include "app/library_playback.h"
#include "app/route_preview.h"
#include "app/skin_menu.h"
#include "app/gameplay_hud.h"

namespace locus::app {

// Dedicated non-scored transport. No borrowed chart/catalog pointers,
// no result writer, no online attempt, and no mutation of PLAY or EDIT.
class SkinPreviewSession {
public:
    explicit SkinPreviewSession(const core::Chart& demo);
    SkinPreviewSession(const core::Chart& demo,MusicOutputBackend& backend);
    void ObserveSelection(const LibraryChart* selected);
    void RememberLaunch(const LibraryChart* selected,const core::Chart& chart,
        bool custom,double offset,const LocalMusic& audio,const std::wstring& path,
        const std::string& title,const std::filesystem::path& background={});
    void Open(const LibraryChart* selected,SkinPreviewUi& ui,double now,
              const std::filesystem::path& background={});
    const std::filesystem::path& Background() const noexcept { return background_; }
    void Close(SkinPreviewUi& ui);
    // Also called outside SKINS to retire a cancelled background load.
    unsigned Update(SkinPreviewUi& ui,const Skin& skin,const GameSettings& settings,
                    double now,bool blocked,bool deviceReady);
    void ReleaseOutput(double now);
    bool RestoreOutput(double now);
    void Shutdown();
    bool Ready() const noexcept { return ready_; }
    const GameplayView* View() const noexcept { return view_?&*view_:nullptr; }
    GameplayHudStats Hud() const noexcept { return hud_; }
private:
    struct Launch {
        core::Chart chart;
        bool custom=false;
        double offset=0.0;
        std::shared_ptr<const EncodedMusicSource> audio;
        std::wstring path;
        std::string title;
        std::filesystem::path background;
    };
    static std::string SelectionKey(const LibraryChart* selected);
    LibraryPlaybackContext Context();
    void BeginOpen(SkinPreviewUi& ui,double now);
    void StartDemo(SkinPreviewUi& ui,double now,const std::string& reason={});
    void Activate(SkinPreviewUi& ui,double now);
    void PauseFor(bool pause,double now);
    bool Paused() const noexcept;
    const core::Chart& demoChart_;
    core::Chart chart_;
    DemoTransport demo_;
    LocalMusic song_;
    ChartPlayback playback_;
    core::TurnJudge judge_;
    GameSession session_;
    AsyncLibraryPlay loader_;
    std::optional<LibraryChart> requested_;
    std::optional<Launch> lastLaunch_;
    std::string launchSelection_,title_,error_;
    std::wstring loadedPath_;
    std::filesystem::path background_;
    std::uint64_t revision_=0;
    bool open_=false,startPending_=false,useLastLaunch_=false;
    bool pending_=false,ready_=false,custom_=false;
    bool userPaused_=false,outputBlocked_=false,wasDragging_=false;
    AudioVolumeFade gain_;
    PlayPresentation presentation_;
    std::optional<GameplayView> view_;
    std::vector<int> autoPrefix_;
    GameplayHudStats hud_{};
};
} // namespace locus::app
