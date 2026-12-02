#include "app/async_player_summary.h"
#include "app/player_profile.h"
#include "app/account_session.h"
#include "app/online_screen_controller.h"
#include "app/online_attempt_session.h"
#include "app/editor_publication.h"
#include "app/account_view.h"
#include "core/route.h"
#include "core/judgement.h"
#include "app/demo_transport.h"
#include "app/audio_device.h"
#include "app/hit_sound_player.h"
#include "app/editor_metronome_sound.h"
#include "app/local_music.h"
#include "app/chart_playback.h"
#include "app/music_picker.h"
#include "app/chart_editor_ui.h"
#include "app/app_input.h"
#include "app/app_runtime_policy.h"
#include "app/play_screen_actions.h"
#include "app/play_adjustments.h"
#include "app/play_presentation.h"
#include "app/screen_fade_transition.h"
#include "app/app_smoke_checks.h"
#include "app/executable_directory.h"
#include "locus_required_assets.h"
#include <fstream>
#include <exception>
#include "app/app_frame_renderer.h"
#include "app/image_asset_texture.h"
#include "app/results_background.h"
#include "app/menu_controller.h"
#include "app/settings_input.h"
#include "app/settings_runtime.h"
#include "app/editor_session.h"
#include "app/editor_file_actions.h"
#include "app/editor_set_controller.h"
#include "app/editor_comparison.h"
#include "app/editor_screen_actions.h"
#include "app/editor_entry_policy.h"
#include "app/listen_session.h"
#include "app/menu_music_preview.h"
#include "app/audio_volume_fade.h"
#include "app/skin_profile_actions.h"
#include "app/visual_style.h"
#include "app/game_session.h"
#include "app/gameplay_ui.h"
#include "app/song_library.h"
#include "app/async_library_refresh.h"
#include "app/async_result_history.h"
#include "app/song_set_storage.h"
#include "app/native_menu_ui.h"
#include "app/run_results.h"
#include "core/chart_revision.h"
#include "app/library_browser.h"
#include "app/library_launch_actions.h"
#include "app/library_playback.h"
#include "app/game_settings.h"
#include "app/skin.h"
#include "app/skin_menu.h"
#include "app/skin_preview_session.h"
#include "app/menu_ui.h"
#include "app/native_close.h"
#include "app/native_key_capture.h"
#include "app/window_mode.h"
#include "app/screen_flow.h"
#include "app/session_transition.h"
#include "app/quit_media.h"
#include "app/editor_confirmation.h"
#include "app/chart_editor_layout.h"
#include "core/tempo_map.h"

#include "raylib.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>

// Production screens share one window and one input/update/render loop.
namespace {
using locus::app::AppState;
using locus::app::FrameInput;
using locus::app::MenuEvents;
using locus::app::Screen;
using locus::app::kSmokeFrames;
using locus::app::UpdateState;
using locus::app::UiFont;
using locus::app::LoadUiFont;
using locus::app::RenderFrame;
using locus::app::GameplayView;

constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 540;

double MonotonicSeconds() {
    using Clock = std::chrono::steady_clock;
    static const auto epoch = Clock::now();
    return std::chrono::duration<double>(Clock::now() - epoch).count();
}

bool HasArgument(int argc, char** argv, const char* argument) {
    return argc == 2 && std::strcmp(argv[1], argument) == 0;
}
 
} // namespace

int main(int argc, char** argv) try {
    if(HasArgument(argc,argv,"--version")){
        std::cout << "{\"version\":\"" LOCUS_BUILD_VERSION "\",\"issuer\":\"" LOCUS_RELEASE_ISSUER
            "\",\"apiOrigin\":\"" LOCUS_RELEASE_API "\"}\n";
        return 0;
    }
    if (HasArgument(argc, argv, "--loop-check")) {
        if (!locus::app::CheckLoopState()) {
            std::cerr << "LOOP_STATE_FAIL\n";
            return 1;
        }
        std::cout << "LOOP_STATE_PASS frames=" << kSmokeFrames << '\n';
        return 0;
    }
    if (HasArgument(argc, argv, "--screen-check")) {
        if (!locus::app::CheckScreenTransitions()) {
            std::cerr << "SCREEN_STATE_FAIL\n";
            return 1;
        }
        std::cout << "SCREEN_STATE_PASS transitions=7\n";
        return 0;
    }
    if (HasArgument(argc, argv, "--session-check")) {
        if (!locus::app::CheckSessionFlow()) {
            std::cerr << "SESSION_FLOW_FAIL\n";
            return 1;
        }
        std::cout << "SESSION_FLOW_PASS turns=9 retry=true results=true\n";
        return 0;
    }

    if (HasArgument(argc, argv, "--asset-check")) {
        const auto root = locus::app::ExecutableDirectory() / "assets" / "ui";
        for (const auto* name : kLocusRequiredUiAssets) {
            const auto path = root / name;
            std::ifstream file(path, std::ios::binary);
            if (!file || file.peek() == std::char_traits<char>::eof()) {
                std::cerr << "ASSET_CHECK_FAIL " << path.u8string() << std::endl;
                return 1;
            }
        }
        std::cout << "ASSET_CHECK_PASS" << std::endl;
        return 0;
    }
    const bool smokeWindow = HasArgument(argc, argv, "--window-smoke");
    const bool debugScreens = HasArgument(argc, argv, "--debug-screens");
    if (argc != 1 && !smokeWindow && !debugScreens) {
        std::cerr << "Usage: locus.exe [--loop-check | --screen-check | "
                     "--session-check | --asset-check | --window-smoke | --debug-screens | --version]\n";
        return 2;
    }

    // Rendering must swap on the monitor's vertical blank. Without VSync
    // a vertical path can jump sideways partway down the screen while the
    // monitor scans two different camera positions (screen tearing).
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(kWindowWidth, kWindowHeight, "LOCUS");
    if (!IsWindowReady()) {
        std::cerr << "WINDOW_INIT_FAILED\n";
        return 1;
    }
    SetWindowMinSize(800, 450);
    SetExitKey(KEY_NULL); // Esc is Back; quitting always needs explicit consent.
    if (!locus::app::InstallNativeCloseGuard()) {
        std::cerr << "WINDOW_CLOSE_GUARD_FAILED\n";
        CloseWindow();
        return 1;
    }
    std::cerr << "LOCUS_STARTUP executable_directory=" << locus::app::ExecutableDirectory().u8string() << '\n';
    std::cerr << "LOCUS_STARTUP ui_font\n";
    UiFont uiFont = LoadUiFont();
    locus::app::HomeBrandAssets homeBrand;
    std::cerr << "LOCUS_STARTUP brand_assets\n";
    homeBrand.Load();
    locus::app::HomeMenuUi homeUi;
    locus::app::NativeMenuUi nativeMenu;
    std::cerr << "LOCUS_STARTUP rml_ui\n";
    if (!nativeMenu.Initialize()) {
        std::cerr << "RMLUI_STARTUP_FAILED: required UI resources unavailable. Reinstall the complete LOCUS package.\n";
        nativeMenu.Shutdown();
        homeBrand.Unload();
        if (uiFont.owned) UnloadFont(uiFont.value);
        locus::app::RemoveNativeCloseGuard();
        CloseWindow();
        return 1;
    }
    std::cout << "LOCUS_WINDOW_OPEN" << std::endl;
    std::cerr << "LOCUS_STARTUP user_data\n";

    const auto userData = locus::app::UserDataDirectory();
    locus::app::GameSettings settings;
    locus::app::SettingsUi settingsUi;
    std::string settingsError;
    if (!locus::app::LoadGameSettings(userData / L"settings.json",
                                      settings, settingsError)) {
        settingsUi.notice = "DEFAULTS USED: " + settingsError;
        settingsUi.noticeError = true;
    }
    locus::app::DirectionInputEvents nativeDirectionInput;
#ifdef _WIN32
    nativeDirectionInput.Configure({
        settings.Key(locus::app::GameAction::Up),
        settings.Key(locus::app::GameAction::Right),
        settings.Key(locus::app::GameAction::Down),
        settings.Key(locus::app::GameAction::Left)
    });
    locus::app::BindNativeDirectionEvents(
        &nativeDirectionInput, MonotonicSeconds());
#endif

    locus::app::ApplyDisplaySettings(settings);
    // A single selected skin applies to every chart, independently of Songs.
    const auto activeSkinFile = userData / L"Skins" / L"active.locus-skin.json";
    locus::app::Skin activeSkin;
    locus::app::Skin draftSkin;
    locus::app::SkinUi skinUi;
    std::string skinError;
    if (!locus::app::LoadSkin(activeSkinFile, activeSkin, skinError)) {
        skinUi.notice = "SKIN DEFAULTS USED: " + skinError;
        skinUi.noticeError = true;
    }
    draftSkin = activeSkin;
    skinUi.saved = activeSkin;
    locus::app::SongLibrary library(userData / L"Songs",userData);
    std::string menuStatus;
    locus::app::AsyncLibraryRefresh libraryRefresh;
    bool hotkeySkinSavePending = false;
    double hotkeySkinSaveAfter = 0.0;
    const auto persistHotkeySkin = [&]() {
        if (!hotkeySkinSavePending) return;
        std::string error;
        if (!locus::app::SaveSkin(activeSkinFile, activeSkin, error)) {
            std::cerr << "SKIN_HOTKEY_SAVE_FAILED " << error << '\n';
            menuStatus = "SKIN SETTINGS NOT SAVED: " + error;
        }
        hotkeySkinSavePending = false;
    };
    if (!libraryRefresh.Request(library, menuStatus))
        std::cerr << "LIBRARY_SCAN_START_FAIL " << menuStatus << '\n';
    locus::app::SongSelectUi libraryUi;
    libraryUi.notice = menuStatus;
    bool initialMenuSelectionPending=true;
    locus::app::ApplyInitialFullscreen(settings,settingsUi);

    AppState state;
    const locus::core::Chart demo = locus::core::MakeDemoChart();
    locus::core::Chart activeChart = demo;
    locus::core::ChartEditor editor;
    locus::app::EditorUiState editorUi;
    locus::core::TurnJudge judge(activeChart); // Stable reference across chart loads.
    locus::app::AudioDevice audioDevice; // Outlives every borrowed music stream.
    locus::app::DemoTransport transport;
    locus::app::LocalMusic localSong;
    locus::app::ChartPlayback chartPlayback(localSong);
    locus::app::GameSession gameSession(activeChart, judge, transport, chartPlayback);
    gameSession.SetGlobalOffsetMs(settings.AudioOffsetMs());
    bool customChart = false;
    bool sessionCompleted = false;
    std::wstring editorChartPath;
    std::wstring editorAudioPath;
    std::wstring loadedAudioPath; // Reuse already-decoded audio for each difficulty.
    std::string editorStatus = "O ATTACH AUDIO  |  CTRL+S SAVE  |  T TEST PLAY";
    int editorPreviewStartBeat = 0; // R returns to this preview origin.
    std::string chartTitle = "BUILT-IN DEMO";
    std::string musicError;
    locus::app::EditorSession editorSession{
        editor, editorUi, chartPlayback, localSong,
        editorAudioPath, editorPreviewStartBeat, editorStatus
    };
    locus::app::EditorFileActions editorFiles{
        {editor, editorUi, localSong, chartPlayback, editorChartPath,
         editorAudioPath, loadedAudioPath, editorPreviewStartBeat, editorStatus,
         library, libraryUi, menuStatus},
        {locus::app::ChooseChartFile, locus::app::ChooseLocalMusicFile,
         locus::app::ChooseChartSaveFile, MonotonicSeconds}
    };
    locus::app::EditorSetController editorSet{
        {library, editorFiles, editor, editorUi, editorChartPath,
         editorStatus, libraryUi, menuStatus},
        {locus::app::ChooseEditorImportFiles,
         locus::app::ChooseSongSetExportFile,
         locus::app::ChooseSongBackgroundFile}
    };
    locus::app::EditorNavigation editorNavigation{
        editorFiles,editorSet,editorUi,editorStatus,MonotonicSeconds};
    locus::app::EditorComparisonCache editorComparison;
    std::wstring comparisonCacheChartPath;
    locus::app::EditorScreenActions editorActions{
        {editorSession, editorFiles, editorSet, editorUi,
         {activeChart, chartTitle, judge, gameSession, customChart},
         musicError, MonotonicSeconds}
    };
    const locus::app::SessionTransitionContext transitions{
        activeChart, demo, judge, gameSession, chartPlayback, localSong, editorUi,
        customChart, sessionCompleted, chartTitle
    };
    const locus::app::LibraryLaunchContext libraryLaunch{
        library, libraryUi, editorFiles, transitions, loadedAudioPath,
        state, musicError
    };
    locus::app::AsyncLibraryPlay libraryPlay;
    locus::app::PlayPresentation presentation;
    locus::app::PathRibbonWorkspace ribbonWorkspace;
    locus::app::PlayScreenActions playActions{
        {state, gameSession, judge, transport, chartPlayback,
         customChart, sessionCompleted, activeChart, presentation.Outro()}
    };
    std::cerr << "LOCUS_STARTUP audio\n";
    if (!audioDevice.Initialize())
        std::cerr << "AUDIO_DEVICE_UNAVAILABLE\n";
    locus::app::HitSoundPlayer hitSounds,missSounds,previewHitSounds,previewMissSounds;
    locus::app::EditorMetronomeSound editorMetronome;
    editorMetronome.Initialize();
    if (!(hitSounds.Configure(activeSkin) & missSounds.Configure(activeSkin,true)))
        std::cerr << "HITSOUND_LOAD_FAILED\n";
    transport.Initialize(demo); // Borrows AudioDevice; failure does not close it.
    locus::app::SettingsRuntime settingsRuntime{
        settings, settingsUi, userData / L"settings.json",
        transport, localSong, gameSession, demo, MonotonicSeconds};

    locus::app::SkinPreviewSession skinPreview(demo);
    locus::app::MenuMusicPreview menuMusic;
    menuMusic.Initialize(demo);
    locus::app::ImageAssetTexture songBackground;
    locus::app::AudioVolumeFade gameplayVolume;
    gameplayVolume.Full();
    bool drainingGameplayAudio = false;
    bool drainingCustomAudio = false;
    transport.SetVolume(settings.volume);
    localSong.SetVolume(settings.volume);


    locus::app::SkinProfileActions skinProfiles{
        activeSkin, draftSkin, skinUi, activeSkinFile,
        {locus::app::ChooseSkinFile, locus::app::ChooseSkinSaveFile,
         locus::app::ChooseHitSoundFile}
    };
    skinProfiles.RefreshProfiles();
    locus::app::QuitMediaCoordinator quitMedia;
    locus::app::PlayAdjustmentRepeater adjustmentRepeater;
    locus::app::ScreenFadeTransition screenFade;
    bool playCameFromEditor = false;
    std::filesystem::path playedChartPath;
    std::filesystem::path playedBackgroundPath;
    locus::app::LocalPlayerProfile localPlayer;
    std::string playerError;
    if (!locus::app::LoadOrCreateLocalPlayer(userData,localPlayer,playerError)) {
        libraryUi.notice="LOCAL PLAYER UNAVAILABLE: "+playerError;
        std::cerr<<libraryUi.notice<<'\n';
    }
    // The owner is immutable for this process/session. Future account
    // switching must replace both adapters at a session boundary.
    const locus::app::RunResultsStore resultsStore(userData / L"Results",localPlayer.id);
    locus::app::AsyncResultHistory historyReader(userData / L"Results",localPlayer.id);
    locus::app::AsyncPlayerSummary playerSummary(resultsStore);
    locus::app::AsyncRunWriter resultWriter(resultsStore);
    resultWriter.StartRecovery();
    // Online is explicitly enabled by the operator/developer. No default
    // public endpoint, and no network worker for an offline installation.
    // The persistent queue survives normal and exceptional teardown.
    locus::app::EditorPublication editorPublication(userData);
    std::unique_ptr<locus::app::account::SessionManager> onlineAccount;
    std::uint64_t onlineRevision = ~std::uint64_t(0);
    locus::app::account::SessionView onlineSession;
    locus::app::OnlineAttemptSession onlineRun;
    locus::app::OnlineScreenController onlineScreen;
    bool onlineLibraryDirty=false;
#ifdef _WIN32
    if (!smokeWindow && !debugScreens) {
        using namespace locus::app::account;
        auto selected=SelectConfig(LOCUS_RELEASE_ISSUER,LOCUS_RELEASE_API,
            std::getenv("LOCUS_ONLINE_ISSUER"),std::getenv("LOCUS_ONLINE_API"));
        if(selected.state==ConfigState::Invalid) {
            homeUi.account={true,Action::None,"OFFLINE","INVALID ONLINE CONFIGURATION"};
        }else if(selected.config){
            try {
                auto config=std::move(*selected.config);
                editorPublication.Configure(config.apiOrigin);
                const auto originKey=locus::app::online::StoreKeyForOrigin(config.apiOrigin).value_or(std::string{});
                onlineAccount=std::make_unique<SessionManager>(
                    CreateWindowsSessionBackend(std::move(config),userData),originKey);
                onlineAccount->BeginRestore();
            }catch(...){
                homeUi.account={true,Action::None,"OFFLINE","ACCOUNT WORKER UNAVAILABLE"};
            }
        }
    }
#endif
    editorSet.SetPublishAction([&](const auto& folder,const auto& id,const auto& title){
        editorPublication.Click(onlineAccount.get(),library.Root(),folder,id,title);
    });
    editorSet.SetVisibilityAction([&](std::uint64_t revision,bool withdraw){
        return editorPublication.ChangeVisibility(onlineAccount.get(),revision,withdraw);
    });
    locus::app::RunKey playedRunKey;
    std::string playedGameplayRevision;
    std::string playedSongTitle = "BUILT-IN DEMO";
    std::optional<locus::app::RunResult> displayedResult;
    std::optional<locus::app::RunResult> replaySource; // spectator is never a new attempt
    bool historicalResult = false;
    std::uint64_t nextSaveTicket=0;
    std::optional<std::uint64_t> displayedSaveTicket;
    // Cached on result selection, not searched across the library per frame.
    // Historical scores identify their own Song Set, never the most recently
    // played chart (which may be an entirely different song).
    std::filesystem::path displayedResultBackgroundPath;
    // A full content hash is O(chart notes). Compute only when the selected
    // difficulty or the published library generation changes, not per frame.
    locus::app::RunKey cachedRevisionKey;
    std::string selectedGameplayRevision;
    locus::app::ListenSession listener{
        localSong, loadedAudioPath, musicError,
        locus::app::ChooseLocalMusicFile, MonotonicSeconds
    };

#ifdef _WIN32
    double directionQueueThrough=locus::app::NativeDirectionQueueTime();
#endif
    // Default endpoint transitions can leave the Windows WASAPI device
    // alive but permanently silent. Recreate the sole device owner only
    // after every stream/voice has released its hardware buffers.
    double audioRecoverAt=audioDevice.Ready()?std::numeric_limits<double>::infinity():MonotonicSeconds()+0.5;
    bool audioRecoveryFailed=false;
    while (state.running) {
        if (auto outcome=resultWriter.Poll()) {
            if (outcome->ticket==0) {
                if (outcome->recovered) {
                    playerSummary.Invalidate();
                    libraryUi.resultKey={};
                    libraryUi.notice="RECOVERED "+std::to_string(outcome->recovered)+" RESULTS";
                }
                if (!outcome->error.empty()) {
                    libraryUi.notice="RESULT RECOVERY: "+outcome->error;
                    std::cerr<<libraryUi.notice<<'\n';
                }
            } else if (outcome->saved) {
                playerSummary.Invalidate();
                libraryUi.resultKey={};
            } else {
                libraryUi.notice=(outcome->retrying?"RESULT SAVE RETRYING: ":"RESULT NOT SAVED: ")+outcome->error;
                std::cerr<<libraryUi.notice<<'\n';
            }
            if (displayedSaveTicket==outcome->ticket && state.screen==Screen::Results && !historicalResult) {
                if (!outcome->retrying) displayedSaveTicket.reset();
                if (outcome->saved) {
                    displayedResult=std::move(*outcome->saved);
                    libraryUi.replayNotice=displayedResult->hasReplay?"":"RESULT SAVED / REPLAY NOT AVAILABLE";
                } else libraryUi.replayNotice=libraryUi.notice;
            }
        }
        const double outputNow=MonotonicSeconds();
        if (settingsRuntime.PollAudioOutput()) audioRecoverAt=outputNow+0.25;
        if (outputNow>=audioRecoverAt) {
            // Pause the score clock (including silent preroll) before
            // closing its device. Unverified output interruptions must
            // never result in a submitted ranked attempt.
            if (state.screen==Screen::Play &&
                (customChart?chartPlayback.Playing():transport.Playing())) {
                gameSession.MarkInputIntegrityLost();
                if (!(customChart?chartPlayback.Paused():transport.Paused()))
                    gameSession.TogglePause(customChart,outputNow);
                presentation.ShowAdjustment("AUDIO OUTPUT CHANGED / RETRY TO SCORE",outputNow);
            }
            if (chartPlayback.Playing() && !chartPlayback.Paused())
                chartPlayback.Pause(outputNow);
            settingsRuntime.Shutdown();
            menuMusic.ReleaseOutput(outputNow);
            skinPreview.ReleaseOutput(outputNow);
            localSong.ReleaseOutput(outputNow);
            transport.ReleaseOutput(outputNow);
            previewHitSounds.Clear(); previewMissSounds.Clear();
            hitSounds.Clear(); missSounds.Clear();
            editorMetronome.Clear();
            std::cerr<<"AUDIO_OUTPUT_DEVICE_CLOSE_BEGIN\n";
            audioDevice.Shutdown();
            std::cerr<<"AUDIO_OUTPUT_DEVICE_OPEN_BEGIN\n";
            const bool deviceReady=audioDevice.Initialize();
            bool restored=false;
            if (deviceReady) {
                const double restoredAt=MonotonicSeconds();
                const bool localReady=localSong.RestoreOutput(restoredAt);
                const bool demoReady=transport.RestoreOutput(restoredAt);
                const bool menuReady=menuMusic.RestoreOutput(restoredAt);
                const bool skinReady=skinPreview.RestoreOutput(restoredAt);
                editorMetronome.Initialize();
                if (!(hitSounds.Configure(activeSkin) & missSounds.Configure(activeSkin,true))) std::cerr<<"HITSOUND_REOPEN_FAILED\n";
                restored=localReady && demoReady && menuReady && skinReady;
            }
            audioRecoveryFailed=!restored;
            audioRecoverAt=restored?std::numeric_limits<double>::infinity():MonotonicSeconds()+1.0;
            if (restored) {
                std::cout<<"AUDIO_OUTPUT_RESTORED\n";
                if (state.screen==Screen::Editor)
                    editorStatus="AUDIO OUTPUT RESTORED - RESUME PREVIEW";
                if (state.screen==Screen::SongSelect)
                    libraryUi.notice="AUDIO OUTPUT RESTORED";
            } else {
                std::cerr<<"AUDIO_OUTPUT_REOPEN_FAILED / retry\n";
                if (state.screen==Screen::Editor) editorStatus="WAITING FOR AUDIO OUTPUT";
                if (state.screen==Screen::SongSelect) libraryUi.notice="WAITING FOR AUDIO OUTPUT";
            }
        }
        editorFiles.PollSave();
        editorFiles.PollOpen();
        if (editorSet.PollMutation()) libraryRefresh.Request(library,menuStatus);
        if (editorSet.PollImport()) libraryRefresh.Request(library,menuStatus);
        if(state.screen==Screen::Editor){
            const auto& set=editorSet.FrameView();
            editorPublication.ObserveSet(onlineAccount.get(),set.managed?std::string_view(set.id):std::string_view{});
        }else editorPublication.ObserveSet(onlineAccount.get(),{});
        editorPublication.Tick(onlineAccount.get());
        if(state.screen==Screen::Editor)editorSet.SetPublicationPresentation(editorPublication.Status(),editorPublication.Button(),editorPublication.Enabled(),editorPublication.IdentityStatus(),editorPublication.QueueAction(),
            editorPublication.VisibilityButton(),editorPublication.VisibilityEnabled(),editorPublication.VisibilityRevision());
        if (state.screen==Screen::Home || state.screen==Screen::Profile || state.screen==Screen::SongSelect)
            playerSummary.Update(homeUi.profile);
        if (libraryUi.bestRanks!=homeUi.profile.snapshot.bestRanks)
            libraryUi.bestRanks=homeUi.profile.snapshot.bestRanks;
        locus::app::OnlineResultPresentation onlineResult;
        if (onlineRun && state.screen==Screen::Results)
            onlineResult=onlineRun.Result(judge.Failed());
        if (onlineAccount && state.screen==Screen::Home) {
            onlineSession=onlineAccount->Snapshot();
            if (onlineRevision != onlineSession.revision) {
                homeUi.account = locus::app::account::Present(onlineSession);
                onlineRevision = onlineSession.revision;
            }
            homeUi.privacyOwner=onlineSession.player?onlineSession.player->id:std::string{};
            homeUi.privacyEnabled=onlineSession.phase==locus::app::account::SessionPhase::SignedIn;
            homeUi.privacy=onlineAccount->PrivacySnapshot();
            homeUi.accountSettingsAvailable=true;
            using P=locus::app::account::SessionPhase;
            homeUi.managementEnabled=onlineSession.phase==P::SignedOut||onlineSession.phase==P::Failed||onlineSession.phase==P::SignedIn;
            homeUi.management=onlineAccount->ManagementSnapshot();
        }
        if(onlineLibraryDirty&&(state.screen==Screen::Home||state.screen==Screen::SongSelect)){
            using Phase=locus::app::account::MapFetchPhase;
            const auto phase=onlineAccount?onlineAccount->MapFetchSnapshot().phase:Phase::Idle;
            if(phase!=Phase::Queued&&phase!=Phase::Running&&libraryRefresh.Request(library,menuStatus))
                onlineLibraryDirty=false;
        }
        // Publish the worker result only from the main thread. Any import or
        // editor Save that advanced the catalog revision while scanning
        // invalidates the worker snapshot and queues a fresh scan.
        if (!editorSet.ImportBusy() && !editorSet.MutationBusy() && !editorFiles.Busy() && libraryRefresh.Ready()) {
            // Capture the current selection only at the completed scan
            // boundary, not on every frame while a worker is still running.
            const auto bookmark = locus::app::CaptureLibrarySelection(
                library, libraryUi);
            std::string scanNotice;
            const auto scanned = libraryRefresh.Poll(library, scanNotice);
            if (scanned == locus::app::AsyncLibraryRefresh::PollState::Published) {
                locus::app::RestoreLibrarySelection(
                    library, libraryUi, bookmark, std::move(scanNotice), menuStatus);
            } else if (scanned == locus::app::AsyncLibraryRefresh::PollState::Failed) {
                libraryUi.notice = "LIBRARY SCAN FAILED: " + scanNotice;
                menuStatus = libraryUi.notice;
                std::cerr << "LIBRARY_SCAN_FAIL " << scanNotice << '\n';
            }
        }
        // A fast navigation away from HOME must not consume the initial
        // random choice before the first actual menu is shown.
        if (initialMenuSelectionPending && library.Revision()!=0 &&
                locus::app::UsesMenuMedia(state.screen)) {
            initialMenuSelectionPending=false;
            locus::app::SelectStartupSong(library,libraryUi,static_cast<std::uint32_t>(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        }
        const bool wasQuitConfirmation = state.quitConfirmation;
        const bool wasLevelExitConfirmation = state.levelExitConfirmation;
        const bool wasAnyModal = wasQuitConfirmation || wasLevelExitConfirmation;
        const double inputNow = MonotonicSeconds();
        if (state.screen == Screen::SongSelect) {
            libraryUi.ReconcileFilteredSelection(library);
            const auto identity=libraryUi.VisibleIdentity(library);
            if (!identity.Matches(cachedRevisionKey)) cachedRevisionKey=identity.Key();
            if (identity.revision!=std::string_view(selectedGameplayRevision))
                selectedGameplayRevision=identity.revision;
            const auto& key=cachedRevisionKey;
            if (key != libraryUi.resultKey ||
                selectedGameplayRevision != libraryUi.resultGameplayRevision) {
                libraryUi.ReplaceResults(key, {}, selectedGameplayRevision);
                libraryUi.resultsLoading = false;
                if (!key.Empty()) {
                    std::string startError;
                    libraryUi.resultsLoading = historyReader.Request(
                        key, startError);
                    if (!libraryUi.resultsLoading)
                        libraryUi.notice = "RESULTS: " + startError;
                }
            }
            std::vector<locus::app::RunResult> loaded;
            std::string historyError;
            const auto historyState = historyReader.Poll(
                key, loaded, historyError);
            if (historyState == locus::app::AsyncResultHistory::PollState::Ready) {
                libraryUi.ReplaceResults(key, std::move(loaded),
                                         selectedGameplayRevision);
                libraryUi.resultsLoading = false;
            } else if (historyState ==
                       locus::app::AsyncResultHistory::PollState::Failed) {
                libraryUi.ReplaceResults(key, {}, selectedGameplayRevision);
                libraryUi.resultsLoading = false;
                if (!key.Empty()) libraryUi.notice = "RESULTS: " + historyError;
            }
        }
        const auto dirtySkin=[&] {
            return state.screen==Screen::Skin && (skinUi.dirty || nativeMenu.SkinTextEdited());
        };
        const auto dirtyEditorText=[&] {
            return state.screen==Screen::Editor &&
                nativeMenu.EditorTextEdited();
        };
        const auto globalConfirmation = [&]() {
            if (!state.quitConfirmation && !state.levelExitConfirmation) return locus::app::ConfirmationView{};
            if (state.quitConfirmation && editorNavigation.QuitSaving()) return editorNavigation.View();
            return locus::app::GlobalConfirmationView(state.quitConfirmation,
                state.levelExitConfirmation,editorFiles.AnyDirty(),dirtySkin(),
                dirtyEditorText(),editorStatus);
        };
        const auto confirmation = state.screen==Screen::Editor
            ? editorNavigation.View() : locus::app::ConfirmationView{};
        FrameInput input = locus::app::PollFrameInput(
            debugScreens, state, settings, inputNow,
            state.screen == Screen::Play &&
                (customChart ? chartPlayback.Paused() : transport.Paused()),
            state.screen==Screen::Editor && confirmation.visible);
        auto globalChoice = locus::app::ConfirmationChoice::None;
        if (wasAnyModal)
            globalChoice = nativeMenu.UpdateConfirmation(globalConfirmation());
        if (wasQuitConfirmation) {
            input.quitConfirmed = globalChoice == locus::app::ConfirmationChoice::Approve;
            input.quitCanceled = globalChoice == locus::app::ConfirmationChoice::Cancel;
        } else if (wasLevelExitConfirmation) {
            input.levelExitConfirmed = globalChoice == locus::app::ConfirmationChoice::Approve;
            input.levelExitCanceled = globalChoice == locus::app::ConfirmationChoice::Cancel;
        }
#ifdef _WIN32
        nativeDirectionInput.Configure({
            settings.Key(locus::app::GameAction::Up),
            settings.Key(locus::app::GameAction::Right),
            settings.Key(locus::app::GameAction::Down),
            settings.Key(locus::app::GameAction::Left)
        });
        if (state.screen == Screen::Play && !state.quitConfirmation &&
            !state.levelExitConfirmation) {
            nativeDirectionInput.DrainInto(input.directionEvents);
            input.exactDirectionEvents = true;
            input.directionEventsThrough=directionQueueThrough;
        } else {
            nativeDirectionInput.DiscardPending();
        }
#endif
        const auto [repeatSpeed, repeatPreview] = adjustmentRepeater.Advance(
            input.baseSpeedHeld, input.previewTimeHeld, GetFrameTime());
        input.baseSpeedDelta += repeatSpeed;
        input.previewTimeDelta += repeatPreview;
        MenuEvents menuEvents;
        bool onlineEntryHasRequest=false;
        using locus::app::ConfirmationChoice;
        ConfirmationChoice editorChoice = ConfirmationChoice::None;
        if (!(wasAnyModal || input.closeRequested)) {
            if (state.screen == Screen::Editor && confirmation.visible) {
                // The native confirmation owns every input event while open.
                editorChoice = nativeMenu.UpdateConfirmation(confirmation);
                if (auto edit=nativeMenu.TakeTaikoEdit()) editorSet.EditTaiko(*edit);
            } else if (state.screen == Screen::Home)
                nativeMenu.UpdateHome(input, menuStatus, homeUi, menuEvents,
                    onlineAccount && onlineSession.phase==locus::app::account::SessionPhase::SignedIn);
            else if (state.screen == Screen::Online && onlineAccount) {
                const auto command=nativeMenu.UpdateOnline(input,onlineAccount->BrowserSnapshot(),onlineScreen.PlaybackError());
                if (command.action==locus::app::CatalogAction::CancelLaunch)
                    onlineRun.CancelPreparation();
                onlineScreen.Apply(*onlineAccount,command);
            }
            else if (state.screen == Screen::Profile)
                nativeMenu.UpdateProfile(input,homeUi.profile);
            else if (state.screen == Screen::SongSelect)
                menuEvents = nativeMenu.Update(library, libraryUi, input);
            else if (state.screen == Screen::Skin)
                menuEvents = nativeMenu.UpdateSkin(draftSkin, skinUi, input);
            else if (state.screen == Screen::Results)
                menuEvents = nativeMenu.UpdateResults(input,
                    displayedResult ? &*displayedResult : nullptr,
                    displayedResult ? displayedResult->grades : judge.Counts(),
                    displayedResult ? displayedResult->notesJudged :
                        static_cast<int>(judge.ScorableCount()),
                    onlineRun ? chartTitle + " / " + onlineResult.status :
                    !displayedResult && judge.Failed() ? chartTitle + " / FAILED" :
                    !displayedResult && locus::core::HasMod(judge.Mods(),locus::core::PlayMod::Autoplay) ? chartTitle + " / AUTOPLAY (NOT SAVED)" : chartTitle, historicalResult, libraryUi,onlineResult.verifiedScore.get());
            else if (state.screen == Screen::Editor) {
                const auto clock=editorSession.SampleRenderClock(MonotonicSeconds());
                nativeMenu.UpdateEditor(editorUi,input,editor.Data().title,
                    editor.Dirty(),clock.practiceRate,clock.playing&&!clock.paused,
                    std::llround(clock.songSeconds*1000.0),
                    editor,settings,editorSet.FrameView());
            } else if (state.screen == Screen::Settings) {
                const bool exclusiveKeyboard=locus::app::SettingsOwnsKeyboard(settingsUi);
                menuEvents=locus::app::ApplySettingsKeyboard(input,settings,settingsUi,
                    locus::app::PollSettingsKeyboard(settingsUi));
                nativeMenu.UpdateSettings(settings, settingsUi, input,
                    menuEvents, exclusiveKeyboard);
            }
        }
        if(state.screen==Screen::SongSelect&&(menuEvents.browseOnline||menuEvents.playInstalledOnline)){
            if(onlineAccount&&nativeMenu.OnlineAvailable()&&
                onlineAccount->Snapshot().phase==locus::app::account::SessionPhase::SignedIn){
                const auto* chart=libraryUi.HasFilteredSelection(library)?libraryUi.Selected(library):nullptr;
                if(chart&&chart->installed){
                    locus::app::online::InstalledTarget target{chart->installed->root.filename().u8string(),
                        chart->installed->setId,chart->installed->publicationId,
                        chart->metadata.difficultyId,chart->onlineGameplaySha256};
                    std::optional<std::pair<int,locus::core::ModFlags>> play;
                    if(menuEvents.playInstalledOnline)
                        play=std::make_pair(libraryUi.mods.RatePercent(),libraryUi.mods.flags);
                    onlineEntryHasRequest=onlineAccount->BeginInstalledCatalog(target,play);
                    if(!onlineEntryHasRequest)libraryUi.notice="SERVER SET UNAVAILABLE / CHECK ORIGIN OR MODS";
                }
                if(onlineEntryHasRequest||(!menuEvents.playInstalledOnline&&!(chart&&chart->installed))){
                    input.requestedScreen=Screen::Online;
                    onlineScreen.ClearPlaybackError();
                    libraryPlay.Cancel();
                }
            }else{
                libraryUi.notice="SIGN IN FROM HOME TO BROWSE ONLINE MAPS";
            }
        }
        if (onlineAccount && state.screen == Screen::Home) {
            if (menuEvents.accountAction == locus::app::account::Action::SignIn)
                onlineAccount->BeginSignIn();
            else if (menuEvents.accountAction == locus::app::account::Action::SignOut)
                onlineAccount->SignOut();
            else if(menuEvents.manageAccount)
                onlineAccount->BeginAccountManagement();
            else if(menuEvents.privacyAction!=locus::app::account::PrivacyAction::None)
                onlineAccount->BeginPrivacy(menuEvents.privacyAction,menuEvents.privacyOwner,menuEvents.privacyRevision);
        }
        if (!onlineRun && (state.screen == Screen::SongSelect || state.screen == Screen::Results) &&
            menuEvents.viewResultIndex >= 0 &&
            menuEvents.viewResultIndex <
                static_cast<int>(libraryUi.results.size())) {
            displayedResult = libraryUi.results[
                static_cast<std::size_t>(menuEvents.viewResultIndex)];
            displayedResultBackgroundPath = locus::app::BackgroundForSavedResult(
                library.Songs(), *displayedResult);
            historicalResult = true;
            displayedSaveTicket.reset();
            libraryUi.replayNotice.clear();
            input.requestedScreen = Screen::Results;
            input.startPressed = false;
            input.restartPressed = false;
            input.openEditorPressed = false;
            input.homePressed = false;
            input.backPressed = false;
        }
        if (state.screen == Screen::Results && historicalResult) {
            input.startPressed = false;
            input.restartPressed = false;
            input.openEditorPressed = false;
        }
        if (state.screen==Screen::SongSelect)
            skinPreview.ObserveSelection(libraryUi.Selected(library));
        settingsRuntime.Apply(menuEvents);
        if (state.screen == Screen::Skin) {
            skinProfiles.Apply(menuEvents.skinCommand);
            using locus::app::SkinCommand;
            const auto soundCommand=menuEvents.skinCommand;
            if (soundCommand==SkinCommand::PreviewHitSound || soundCommand==SkinCommand::PreviewMissSound) {
                const bool miss=soundCommand==SkinCommand::PreviewMissSound;
                auto& player=miss?previewMissSounds:previewHitSounds;
                if ((miss?draftSkin.missSound:draftSkin.hitSound) && player.Configure(draftSkin,miss)) {
                    player.Play(settings.hitSoundVolume);
                    skinUi.notice=miss?"MISS SOUND PREVIEW":"HIT SOUND PREVIEW";
                    skinUi.noticeError=false;
                } else {
                    skinUi.notice="NO PLAYABLE SOUND"; skinUi.noticeError=true;
                }
            }
            if (soundCommand!=SkinCommand::None) {
                previewHitSounds.Configure(draftSkin);
                previewMissSounds.Configure(draftSkin,true);
            }
            // Applied resources are prepared in menus, not on the first hit.
            if (menuEvents.skinCommand!=locus::app::SkinCommand::None &&
                !(hitSounds.Configure(activeSkin) & missSounds.Configure(activeSkin,true))) {
                skinUi.notice="HITSOUND AUDIO UNAVAILABLE";
                skinUi.noticeError=true;
            }
        }
        const Screen previousScreen = state.screen;
        if (state.screen==Screen::Editor && !wasAnyModal)
            editorNavigation.Handle(input,editorChoice);
        if (wasQuitConfirmation && (globalChoice==ConfirmationChoice::Save || editorNavigation.QuitSaving()))
            editorNavigation.SaveForQuit(input,dirtySkin() || dirtyEditorText());
        // TEST is a temporary view of the *same unsaved editor document*.
        // Returning through SongSelect previously reopened the last selected
        // saved difficulty, making the edited chart appear to vanish.
        if (state.screen != Screen::Play &&
            locus::app::EditorTestExitToEditor(
                state.screen, playCameFromEditor,
                input.backPressed, input.homePressed)) {
            input.requestedScreen = Screen::Editor;
            input.backPressed = false;
            input.homePressed = false;
        }
        // Editor discard confirmation must filter F11 before any UI action
        // takes effect; only the approved navigation request may proceed.
        if (input.fullscreenPressed && !input.closeRequested)
            settingsRuntime.ToggleFullscreen();
        locus::app::GuardAttemptNavigation(previousScreen,static_cast<bool>(onlineRun),
            playCameFromEditor,wasAnyModal,input,menuEvents.watchReplay);
        UpdateState(state, input, smokeWindow);
        if (state.screen==Screen::Online && previousScreen!=Screen::Online && !onlineRun &&
            !onlineScreen.Enter(onlineAccount.get(),nativeMenu.OnlineAvailable(),!onlineEntryHasRequest)){
            state.screen=state.onlineReturn==Screen::SongSelect?Screen::SongSelect:Screen::Home;
            if(state.screen==Screen::SongSelect)libraryUi.notice="SIGN IN FROM HOME TO BROWSE ONLINE MAPS";
        }
        if (previousScreen==Screen::Online && state.screen!=Screen::Online){
            onlineLibraryDirty=true;
            onlineScreen.Leave(onlineAccount.get());
        }
        settingsRuntime.OnScreenState(state);
        if (previousScreen == Screen::Editor && state.screen == Screen::Home) {
            // Back/Home occurs only after the dirty workspace prompt has
            // been approved or there are no changes. Free all parked drafts,
            // histories and the shared editor decoder instead of presenting
            // already-discarded changes at the next quit confirmation.
            editorFiles.NewDraft();
        }
        if (state.quitConfirmation || state.levelExitConfirmation)
            input = FrameInput{}; // Exclusive modal input.
        if (previousScreen != Screen::Skin && state.screen == Screen::Skin) {
            // PLAY can change global skin speed without visiting SKIN.
            // Entering the editor always previews the actual active skin,
            // not a stale draft from a previous screen visit.
            draftSkin = activeSkin;
            skinUi.saved = activeSkin;
            skinUi.dirty = false;
            skinProfiles.RefreshProfiles();
            const auto* selectedSong=locus::app::SelectedMenuSong(library,libraryUi,false);
            skinPreview.Open(libraryUi.Selected(library),skinUi.preview,MonotonicSeconds(),
                selectedSong?selectedSong->backgroundImage:std::filesystem::path{});
        }
        if (previousScreen == Screen::Skin && state.screen != Screen::Skin) {
            skinPreview.Close(skinUi.preview);
            // Back/Esc cancels all unsaved skin edits.
            draftSkin = activeSkin;
            skinUi.dirty = false;
            skinUi.draggingRow = -1;
            skinUi.draggingColor = 0;
        }
        if (!state.running) {
            break;
        }
        double now = MonotonicSeconds();
        settingsRuntime.Update(now);
        // Only the transport paused by the quit modal may be resumed.
        const bool anyModal = state.quitConfirmation || state.levelExitConfirmation;
        if (wasLevelExitConfirmation && !anyModal &&
            state.screen != Screen::Play) {
            // A confirmed leave is not a modal dismissal: do not resume
            // audio from a level that we just left.
            quitMedia.Reset();
        } else {
            locus::app::UpdateQuitMedia(
                quitMedia, wasAnyModal, anyModal, state.screen,
                customChart, now, gameSession, transport, chartPlayback, localSong);
        }
        // Freeze visual outro and independent library preview whenever the
        // native confirmation blocks input; preserve easing progress.
        if (!wasAnyModal && anyModal) {
            if (state.screen == Screen::Play || state.screen == Screen::Results)
                presentation.Pause(now);
        } else if (wasAnyModal && !anyModal) {
            if (state.screen == Screen::Play || state.screen == Screen::Results)
                presentation.Resume(now);
        }
        bool loadedNewSong = false;
        // Home uses E to enter Editor and E also rotates its heading.
        // Ignore that initial key-down; start editing on the next frame.
        if (state.screen == Screen::Editor &&
            previousScreen == Screen::Editor &&
            !state.quitConfirmation && !state.levelExitConfirmation &&
            !editorNavigation.HasPrompt()) {
            // The native presenter emits semantic preview adjustments.
            if (editorUi.tab == locus::app::EditorTab::Route &&
                (input.editor.previewSpeedDelta || input.editor.previewLengthDelta)) {
                const bool changed = input.editor.previewSpeedDelta
                    ? settings.StepEditorPreviewSpeed(input.editor.previewSpeedDelta)
                    : settings.StepEditorPreviewLength(input.editor.previewLengthDelta);
                if (changed) settingsRuntime.Persist();
            }
            editorActions.Apply(input,now);
        }
        if (editorActions.PollTest(state.screen==Screen::Editor &&
                previousScreen==Screen::Editor && !anyModal && !editorNavigation.HasPrompt(),now)) {
            state.screen=Screen::Play;
            now=MonotonicSeconds();
            input=FrameInput{};
        }
        if (input.chooseMusicPressed &&
            (state.screen == Screen::Home || state.screen == Screen::Listen)) {
            loadedNewSong = listener.ChooseAudio(state.screen, now);
            if (loadedNewSong) state.screen = Screen::Listen;
        }

        bool loadedNewChart = false;
        if(onlineRun && state.screen!=Screen::Play && state.screen!=Screen::Results) {
            // Stop consumers before transferring the lease for worker cleanup.
            gameSession.Stop(true);
            gameSession.ClearReplay();
            localSong.Shutdown();
            loadedAudioPath.clear();
            playedChartPath.clear();playedBackgroundPath.clear();displayedResultBackgroundPath.clear();
            songBackground.Shutdown();
            onlineRun.Release();
            drainingGameplayAudio=false;
        }
        if (onlineAccount && !onlineRun &&
            (onlineRun.Preparing() || state.screen==Screen::Online)) {
            const bool canActivate=state.screen==Screen::Online &&
                previousScreen==Screen::Online && !anyModal;
            const locus::app::LibraryPlaybackContext playback{
                localSong,loadedAudioPath,activeChart,chartTitle,chartPlayback,judge,gameSession,customChart};
            const bool supportsPitch=localSong.Backend().SupportsPitchPreserving();
            const auto activation=onlineRun.PollActivation(*onlineAccount,canActivate,
                [playback,supportsPitch,daycore=libraryUi.mods.daycore,nightcore=libraryUi.mods.nightcore]
                (const auto& candidate,const std::atomic_bool& stop) {
                    using Prepared=locus::app::OnlineAttemptSession::PreparedActivation;
                    auto mods=candidate.Mods();
                    mods.daycore=daycore;
                    mods.nightcore=nightcore;
                    const int rate=mods.RatePercent();
                    std::string error;
                    auto prepared=locus::app::PrepareOnlineDifficulty(candidate.Map(),
                        supportsPitch && rate!=100 && !mods.PitchFollowsRate(rate),error,&stop);
                    if (!prepared) return Prepared{{},std::move(error)};
                    // The lease outlives this closure. App references are
                    // captured, not accessed, until commit on the UI thread.
                    return Prepared{
                        [playback,lease=&candidate,
                         prepared=std::make_shared<locus::app::PreparedOnlineDifficulty>(std::move(*prepared)),mods]
                        (double at,std::string& error) mutable {
                            if (!locus::app::ActivatePreparedOnlineDifficulty(
                                    lease->Map(),std::move(*prepared),playback,at,error)) return false;
                            playback.session.SetMods(mods);
                            return true;
                        },{}};
                },now,musicError);
            if (activation==locus::app::OnlineActivation::Activated) {
                onlineLibraryDirty=true;
                replaySource.reset();
                if(auto trace=onlineRun.TakeSpectatorTrace())gameSession.SetReplay(std::move(*trace));
                loadedNewChart=true;
                onlineScreen.ClearPlaybackError();
                state.screen=Screen::Play;
                now=MonotonicSeconds();
                input=FrameInput{};
            } else if (activation==locus::app::OnlineActivation::Failed) {
                onlineScreen.SetPlaybackError("PLAY FAILED: "+musicError);
            }
        }
        if (state.screen == Screen::SongSelect) {
            if (menuEvents.refresh) {
                std::string queued;
                const bool accepted = libraryRefresh.Request(library, queued);
                libraryUi.notice = accepted ? queued : "RESCAN FAILED: " + queued;
                menuStatus = libraryUi.notice;
            }
            loadedNewChart = locus::app::LaunchLibrarySelection(
                libraryLaunch, menuEvents, now,libraryPlay);
            if (state.screen == Screen::Editor)
                editorUi.tab = locus::app::EditorTab::Set;
        }

        // One cancellable preparation owner for local PLAY and saved replays.
        // Only the matching visible selection/result and disk epoch may commit.
        {
            const bool canLaunch=state.screen==Screen::SongSelect && !anyModal &&
                !libraryUi.modsOpen && libraryUi.HasFilteredSelection(library);
            const bool canReplay=previousScreen==Screen::Results && state.screen==Screen::Results &&
                displayedResult && !anyModal;
            const auto* visibleReplay=canReplay?&*displayedResult:nullptr;
            const locus::app::LibraryChart* selected=canLaunch?libraryUi.Selected(library):nullptr;
            int replaySong=-1,replayChart=-1;
            const bool demoReplay=visibleReplay && visibleReplay->songSetId=="builtin-demo" &&
                visibleReplay->difficultyId=="00000000000000000000000000000001";
            if (visibleReplay && !demoReplay && library.FindChartById(
                    visibleReplay->songSetId,visibleReplay->difficultyId,replaySong,replayChart))
                selected=&library.Songs()[static_cast<std::size_t>(replaySong)]
                    .charts[static_cast<std::size_t>(replayChart)];
            const locus::app::LibraryPlaybackContext playback{
                localSong,loadedAudioPath,activeChart,chartTitle,chartPlayback,judge,gameSession,customChart};
            if (visibleReplay && menuEvents.watchReplay) {
                const int rate=static_cast<int>(std::lround(visibleReplay->practiceRate*100));
                const bool stretch=rate!=100 && !libraryUi.mods.PitchFollowsRate(rate);
                if (demoReplay && !transport.Ready()) {
                    libraryPlay.Cancel();
                    libraryUi.replayNotice="REPLAY: DEMO AUDIO UNAVAILABLE";
                } else if (libraryPlay.RequestReplay(selected,demo,resultsStore,*visibleReplay,
                        library.Revision(),playback,musicError,stretch,library.DiskMutationEpoch()))
                    libraryUi.replayNotice="PREPARING REPLAY...";
                else libraryUi.replayNotice="REPLAY: "+musicError;
            }
            const bool previousCustom=customChart;
            const auto result=libraryPlay.Poll(selected,library.Revision(),playback,now,musicError,
                library.DiskMutationEpoch(),visibleReplay);
            if (result==locus::app::AsyncLibraryPlay::State::Activated) {
                if (visibleReplay) {
                    if (previousCustom!=customChart) gameSession.Stop(previousCustom);
                    replaySource=*visibleReplay;
                    playedChartPath=selected?selected->file:std::filesystem::path{};
                    playedBackgroundPath=selected?(selected->installed?libraryPlay.OfflineBackground():
                        library.Songs()[static_cast<std::size_t>(replaySong)].backgroundImage):std::filesystem::path{};
                    playedRunKey={replaySource->songSetId,replaySource->difficultyId};
                    playedGameplayRevision=replaySource->gameplayRevision;
                    playedSongTitle=replaySource->songTitle;
                    playCameFromEditor=false;
                    libraryUi.SelectSong(demoReplay?0:replaySong+1,library);
                    if (selected) libraryUi.SelectChart(replayChart,library);
                    libraryUi.replayNotice.clear();
                }
                gameSession.SetMods(libraryUi.mods);
                loadedNewChart=customChart;
                state.screen=Screen::Play;
                libraryUi.notice.clear();
                now=MonotonicSeconds();
                input=FrameInput{};
            } else if (result==locus::app::AsyncLibraryPlay::State::Failed) {
                if (visibleReplay) libraryUi.replayNotice="REPLAY: "+musicError;
                else libraryUi.notice="PLAY FAILED: "+musicError;
            } else if (result==locus::app::AsyncLibraryPlay::State::Idle) {
                if (libraryUi.notice=="PREPARING CHART..."||libraryUi.notice=="PREPARING OFFLINE DOWNLOAD...") libraryUi.notice.clear();
                if (libraryUi.replayNotice=="PREPARING REPLAY...") libraryUi.replayNotice.clear();
            }
        }

        // HOME and Song Select share one menu transport and selection.
        // Keep its cursor across scored play/results, never mix the menu
        // stream into an attempt. Other screens retire menu audio normally.
        const bool menuVisible=locus::app::UsesMenuMedia(state.screen);
        const bool menuBlocked=state.quitConfirmation || state.levelExitConfirmation;
        if (menuVisible) {
            if (menuBlocked) menuMusic.Pause(now);
            else {
                menuMusic.Resume(now);
                const auto* selected=locus::app::SelectedMenuSong(library,libraryUi,
                    state.screen==Screen::SongSelect);
                const bool demoSelected=libraryUi.selectedSong==0 &&
                    (state.screen==Screen::SongSelect?libraryUi.HasFilteredSelection(library):
                        menuMusic.HasActiveMusic());
                if (selected || demoSelected) {
                    std::string error;
                    if (!menuMusic.Select(selected,selected?libraryUi.Selected(library):nullptr,now,error)) {
                        libraryUi.notice="MENU MUSIC FAILED: "+error;
                        if (state.screen==Screen::Home) menuStatus=libraryUi.notice;
                    }
                } else menuMusic.FadeOut(now);
            }
        } else if (state.screen==Screen::Play || state.screen==Screen::Results) {
            menuMusic.Pause(now);
        } else {
            // FadeOut retires an already paused stream without resuming it.
            menuMusic.FadeOut(now);
        }
        if (state.screen != previousScreen) {
            if (previousScreen==Screen::Editor) { editorMetronome.Stop(); editorSession.ResetMetronome(); }
            if (previousScreen==Screen::Skin) {previewHitSounds.Clear();previewMissSounds.Clear();}
            if (previousScreen==Screen::Play) {hitSounds.Stop();missSounds.Stop();}
            if (state.screen == Screen::Play) {
                if (!replaySource&&!onlineRun.IsSpectator()) gameSession.ClearReplay();
                libraryUi.replayNotice.clear();
                displayedSaveTicket.reset();
                displayedResult.reset();
                displayedResultBackgroundPath.clear();
                historicalResult = false;
                if (previousScreen != Screen::Results)
                    playCameFromEditor = previousScreen == Screen::Editor;
            } else if (previousScreen == Screen::Play && replaySource) {
                gameSession.ClearReplay();
                replaySource.reset();
            } else if (previousScreen == Screen::Results &&
                       state.screen != Screen::Results) {
                displayedSaveTicket.reset();
                displayedResult.reset();
                displayedResultBackgroundPath.clear();
                historicalResult = false;
            }
            if (state.screen == Screen::Play) {
                presentation.EnterPlay();
                playActions.ResetSpectatorControls();
                drainingGameplayAudio = false;
                // The outgoing menu song fades first; the new gameplay
                // stream starts silent and eases up just afterwards.
                gameplayVolume.FadeIn(now, locus::app::kAudioFadeOutSeconds);
            } else if ((previousScreen == Screen::Play ||
                        previousScreen == Screen::Results) &&
                       state.screen != Screen::Results) {
                // The editor and Listen share the scored decoder; stop
                // immediately there rather than a delayed drain that could
                // stop a newly loaded authoring stream.
                drainingGameplayAudio = state.screen != Screen::Online && state.screen != Screen::Editor &&
                                        state.screen != Screen::Listen;
                drainingCustomAudio = customChart;
                gameplayVolume.FadeOut(now);
            }
            locus::app::ApplySessionTransition(
                transitions, previousScreen, state.screen, loadedNewChart, now);
            if (state.screen == Screen::Play && previousScreen != Screen::Results) {
                // Freeze document and artwork identity at launch. Another
                // library selection later must not change the scored song.
                playedChartPath.clear();
                playedBackgroundPath.clear();
                playedRunKey = {"builtin-demo", "00000000000000000000000000000001"};
                // Built-in demo has no authoring JSON but the same gameplay
                // revision contract as a managed difficulty.
                locus::core::LoadedChart demoSnapshot;
                demoSnapshot.route = activeChart;
                playedGameplayRevision = locus::core::ChartGameplayRevision(demoSnapshot);
                playedSongTitle = "BUILT-IN DEMO";
                if(onlineRun) {
                    playedRunKey={};playedGameplayRevision.clear();
                    playedSongTitle=onlineRun.Map().Title();
                    playedBackgroundPath=onlineRun.Map().Background();
                } else if (const auto* picked=libraryUi.Selected(library);
                        customChart&&previousScreen==Screen::SongSelect&&picked&&picked->installed){
                    playedRunKey={picked->songSetId,picked->metadata.difficultyId};
                    playedGameplayRevision=picked->gameplayRevision;
                    playedSongTitle=library.Songs()[static_cast<std::size_t>(libraryUi.selectedSong-1)].title;
                    playedBackgroundPath=libraryPlay.OfflineBackground();
                } else if (customChart) {
                    if (previousScreen == Screen::Editor)
                        playedChartPath = std::filesystem::path(editorChartPath);
                    else if (const auto* picked = libraryUi.Selected(library))
                        playedChartPath = picked->file;
                    int songIndex = -1, difficultyIndex = -1;
                    if (!playedChartPath.empty() && library.FindChart(
                            playedChartPath, songIndex, difficultyIndex) &&
                        songIndex >= 0 &&
                        songIndex < static_cast<int>(library.Songs().size()))
                    {
                        const auto& song = library.Songs()[
                            static_cast<std::size_t>(songIndex)];
                        playedBackgroundPath = song.backgroundImage;
                        playedRunKey = {song.id,
                            song.charts[static_cast<std::size_t>(difficultyIndex)].metadata.difficultyId};
                        playedGameplayRevision = song.charts[
                            static_cast<std::size_t>(difficultyIndex)].gameplayRevision;
                        playedSongTitle = song.title;
                    }
                }
                skinPreview.RememberLaunch(libraryUi.Selected(library),activeChart,customChart,
                    customChart?chartPlayback.OffsetSeconds():0.0,localSong,loadedAudioPath,chartTitle,playedBackgroundPath);
            }
            if (state.screen == Screen::Editor) {
                const auto action = locus::app::ChooseEditorEntry(
                    previousScreen, state.screen, playCameFromEditor,
                    customChart, !playedChartPath.empty());
                if (editorFiles.Loading()) {
                    // Library EDIT already owns the pending replacement.
                } else if (editorFiles.AnyDirty()) {
                    // A TEST launch may be followed by another PLAY or a
                    // library visit. Even an entry classified KeepLoaded
                    // must restore the ORIGINAL audio before resuming edits.
                    std::string restoreError;
                    if (!editorFiles.RequestRestoreWorkspaceAudio(restoreError))
                        editorStatus="EDITOR AUDIO RESTORE FAILED: "+restoreError;
                } else if (action == locus::app::EditorEntryAction::NewDraft) {
                    editorFiles.NewDraft();
                } else if (action ==
                           locus::app::EditorEntryAction::OpenPlayedDifficulty) {
                    std::string error;
                    if (!editorFiles.RequestOpenFromLibrary(playedChartPath.wstring(),
                            locus::app::EditorTab::Set,error))
                        editorStatus="EDIT FAILED: "+error;
                    editorUi.tab=locus::app::EditorTab::Set;
                }
            }
        } else if (state.screen == Screen::Play) {
            const float nextSpeed = locus::app::AdjustBaseSpeed(
                activeSkin.baseSpeedPxPerSecond, input.baseSpeedDelta);
            const float nextPreview = locus::app::AdjustPreviewTimeMs(
                activeSkin.lookaheadMs, input.previewTimeDelta);
            const bool canAdjust=!presentation.Outro().Active();
            const bool speedChanged = canAdjust && nextSpeed != activeSkin.baseSpeedPxPerSecond;
            const bool previewChanged = canAdjust && nextPreview != activeSkin.lookaheadMs;
            if (speedChanged || previewChanged) {
                activeSkin.baseSpeedPxPerSecond = nextSpeed;
                activeSkin.lookaheadMs = nextPreview;
                draftSkin = activeSkin;
                skinUi.saved = activeSkin;
                presentation.ShowAdjustment(
                    previewChanged
                        ? "PREVIEW " + std::to_string(
                              static_cast<int>(nextPreview)) + " MS"
                        : "SPEED " + std::to_string(
                              static_cast<int>(nextSpeed)) + " PX/S", now);
                // Repeat reaches 25 adjustments/s: persist only after idle.
                hotkeySkinSavePending = true;
                hotkeySkinSaveAfter = now + 0.25;
            }
            if (!audioRecoveryFailed && playActions.HandleControls(input, now)) {
                presentation.OnSeek();
                hitSounds.Stop(); missSounds.Stop();
            }
        }
        if (state.screen == Screen::Listen)
            listener.Update(loadedNewSong, !audioRecoveryFailed && input.restartPressed,
                            !audioRecoveryFailed && input.startPressed,
                            !audioRecoveryFailed && input.pausePressed, now);
        if (state.screen == Screen::Editor) {
            editorSession.UpdateWaveform();
            editorSession.UpdatePreview(now);
            editorMetronome.Play(editorSession.UpdateMetronome(now),settings.metronomeVolume);
        }
        if (state.screen == Screen::Play) {
            const bool alreadyCompleted = sessionCompleted;
            if (input.pausePressed || input.restartPressed) {hitSounds.Stop();missSounds.Stop();}
            const bool hadInputLoss=gameSession.InputIntegrityLost();
            const int missesBefore=judge.Counts().miss;
            playActions.Update(input, now);
            const int newMisses=std::clamp(judge.Counts().miss-missesBefore,0,16);
            for (int i=0;i<newMisses;++i) missSounds.Play(settings.hitSoundVolume);
            if (!hadInputLoss && gameSession.InputIntegrityLost()) {
                presentation.ShowAdjustment("INPUT OR AUDIO INTERRUPTED / RESULT WILL NOT BE SAVED",now);
                std::cerr<<"PLAY_INPUT_OVERFLOW\n";
            }
            const auto hitCount=gameSession.TakeHitSoundCount();
            for (unsigned i=0;i<std::min(hitCount,16u);++i)
                hitSounds.Play(settings.hitSoundVolume);
            // The same completed-outro edge is used in live play and the
            // headless journey test. Save only once; never save Editor TEST.
            if (!alreadyCompleted && sessionCompleted && gameSession.IsReplay()) {
                // A spectator completion only returns to the original score.
                // It never enters CaptureCompletedRun or becomes a new record.
                displayedResult=std::move(replaySource);
                replaySource.reset();
                historicalResult=!onlineRun.IsSpectator();
                displayedResultBackgroundPath=playedBackgroundPath;
                gameSession.Stop(customChart);
                gameSession.ClearReplay();
            } else if (!alreadyCompleted && sessionCompleted && gameSession.InputIntegrityLost()) {
                libraryUi.replayNotice="INPUT OR AUDIO INTERRUPTED / RESULT NOT SAVED";
                libraryUi.notice=libraryUi.replayNotice;
                if (onlineRun) onlineRun.Complete({},false,false,judge.ScorableCount());
            } else if(!alreadyCompleted&&sessionCompleted&&onlineRun) {
                // The complete live trace moves to the account worker. The
                // owner and attempt come from the taken lease, never from
                // the account currently signed in when the song ends.
                if (!onlineRun.Complete(judge.TakeCompletedReplay(),judge.Failed(),
                        gameSession.VariablePracticeRate(),judge.ScorableCount()))
                    std::cerr<<"ONLINE_REPLAY_CAPTURE_FAILED\n";
            } else if (!alreadyCompleted && sessionCompleted && !onlineRun) {
                const auto scoredTransport=playActions.Transport(now);
                locus::app::CompletedRunContext completion{
                    true, gameSession.IsEditorTest(), playCameFromEditor,
                    playedRunKey, playedSongTitle, chartTitle, judge.Counts(),
                    judge.ScorableCount(), scoredTransport.practiceSpeed,
                    playedGameplayRevision,
                    gameSession.VariablePracticeRate(), judge.Statistics(),
                    judge.CompletedReplay(), gameSession.IsReplay(), judge.Mods(), judge.ModSeed()
                };
                std::string error;
                try {
                    if (auto record=locus::app::BuildCompletedRun(completion,error)) {
                        locus::app::RunSaveJob job;
                        job.ticket=++nextSaveTicket;
                        job.record=*record;
                        job.replay=judge.TakeCompletedReplay();
                        if (!completion.variablePracticeRate &&
                            completion.key.songSetId!="builtin-demo" && !judge.Failed()) {
                            job.chart=activeChart;
                            job.offsetSeconds=scoredTransport.offsetSeconds;
                        }
                        displayedResult=std::move(*record); // immediate grades/telemetry
                        displayedResultBackgroundPath=playedBackgroundPath;
                        historicalResult=false;
                        if (resultWriter.Submit(std::move(job),error)) {
                            displayedSaveTicket=nextSaveTicket;
                            libraryUi.replayNotice="SAVING RESULT...";
                        }
                    }
                } catch (const std::exception& e) { error=e.what(); }
                if (!error.empty()) {
                    libraryUi.notice="RESULT NOT SAVED: "+error;
                    libraryUi.replayNotice=libraryUi.notice;
                    std::cerr<<libraryUi.notice<<'\n';
                }
            }
        } else if (state.screen == Screen::Results && !historicalResult) {
            if (customChart) chartPlayback.Update(now);
            else transport.Update(now);
        }
        if (drainingGameplayAudio && state.screen != Screen::Play &&
            state.screen != Screen::Results) {
            if (drainingCustomAudio) chartPlayback.Update(now);
            else transport.Update(now);
            if (gameplayVolume.Finished(now)) {
                if (drainingCustomAudio) chartPlayback.Stop();
                else transport.Stop();
                drainingGameplayAudio = false;
            }
        }
        if (state.screen == Screen::Play || state.screen == Screen::Results ||
            drainingGameplayAudio) {
            const float gain = settings.volume * gameplayVolume.Gain(now);
            if (customChart) localSong.SetVolume(gain);
            else transport.SetVolume(gain);
        } else {
            // Editor/Listen own the same decoder and need unattenuated audio.
            localSong.SetVolume(settings.volume);
            transport.SetVolume(settings.volume);
        }
        if (hotkeySkinSavePending &&
            (now >= hotkeySkinSaveAfter || state.screen != Screen::Play))
            persistHotkeySkin();
        menuMusic.Update(now, settings.volume);
        const auto previewHits=skinPreview.Update(skinUi.preview,draftSkin,settings,now,
            anyModal || !skinUi.pendingDeleteProfile.empty(),audioDevice.Ready() && !audioRecoveryFailed);
        if (state.screen==Screen::Skin && previewHits && draftSkin.hitSound &&
            previewHitSounds.Configure(draftSkin))
            for (unsigned i=0;i<previewHits && i<16;++i)
                previewHitSounds.Play(settings.hitSoundVolume);
        const double renderNow = MonotonicSeconds();
        if (state.screen != previousScreen)
            screenFade.Begin(previousScreen, state.screen, renderNow);
        const auto fadeFrame = screenFade.Frame(renderNow);
        // The live screen owns both input and rendering. Fade is opacity
        // only; never retain an outgoing screen or its released resources.
        const bool showGameplay = state.screen == Screen::Play ||
            state.screen == Screen::Results;
        const auto transportView = showGameplay
            ? playActions.Transport(renderNow)
            : locus::app::PlayTransportView{};
        GameplayView gameplayInput{
            judge.EffectiveChart(), judge, gameSession.Flash(), chartTitle,
            transportView.songSeconds, transportView.offsetSeconds,
            transportView.paused, sessionCompleted, customChart,
            transportView.practiceSpeed, transportView.status,
            settings.hitFlash, settings, activeSkin};
        gameplayInput.watchingReplay=gameSession.IsReplay();
        gameplayInput.spectator=state.screen==Screen::Play && gameSession.IsSpectator();
        if (gameplayInput.spectator) {
            gameplayInput.spectatorSeconds=playActions.TimelineSeconds(renderNow);
            gameplayInput.spectatorDuration=playActions.TimelineDuration();
        }
        const auto gameplay=presentation.Prepare(gameplayInput,state.screen==Screen::Play,
            state.quitConfirmation || state.levelExitConfirmation,renderNow);
        // One post-update clock feeds the entire editor render frame.
        const auto editorClock=state.screen==Screen::Editor
            ? editorSession.SampleRenderClock(renderNow)
            : locus::app::EditorRenderClock{};
        const locus::app::EditorSetView emptyEditorSetView;
        const auto& editorSetView=state.screen==Screen::Editor
            ? editorSet.FrameView():emptyEditorSetView;
        if (state.screen == Screen::Editor) {
            nativeMenu.SyncEditor(editorUi,editor.Data().title,editorStatus,editor.Dirty(),
                editorClock.practiceRate,
                editorClock.playing && !editorClock.paused,
                std::llround(editorClock.songSeconds*1000.0),
                editor, settings, editorSetView);
        }
        if (state.screen == Screen::Editor &&
            editorChartPath != comparisonCacheChartPath) {
            editorComparison.Reset();
            comparisonCacheChartPath = editorChartPath;
        }
        const auto comparisonFrame = state.screen==Screen::Editor &&
            editorUi.tab==locus::app::EditorTab::Route &&
            locus::app::HasLayoutArea(editorUi.layout.preview)
            ? editorComparison.Prepare(
                editor, editorUi, editorSetView, localSong.DurationSeconds(),
                editorClock.songSeconds, settings.editorPreviewLengthMs,
                [&editorFiles](const std::filesystem::path& path) {
                    return editorFiles.ParkedEditor(path);
                })
            : locus::app::EditorComparisonFrame{};
        // Artwork lives at Song Set scope, independent of difficulty/BPM.
        // Cached GPU resources change only when the selected image changes.
        std::filesystem::path artPath;
        std::shared_ptr<const Image> previewPixels;
        if (locus::app::UsesMenuMedia(state.screen)) {
            if (const auto* selected=locus::app::SelectedMenuSong(library,libraryUi,
                    state.screen==Screen::SongSelect)) {
                if(selected->installed)previewPixels=menuMusic.InstalledArtwork();
                else artPath=selected->backgroundImage;
            }
        } else if (state.screen == Screen::Editor) {
            artPath = editorSetView.backgroundPath;
        } else if (state.screen == Screen::Skin) {
            artPath=skinPreview.Background();
        } else if (state.screen == Screen::Results) {
            // Saved results must show THEIR song's artwork, even if the
            // current scored transport is the built-in demo or another song.
            artPath = historicalResult ? displayedResultBackgroundPath
                                       : playedBackgroundPath;
        } else if (state.screen == Screen::Play && customChart) {
            artPath = playedBackgroundPath;
        }
        std::string imageError;
        const bool artReady=previewPixels?songBackground.SyncPreview(std::move(previewPixels),imageError):
            songBackground.Sync(artPath,imageError);
        if (!artReady && !imageError.empty()) {
            const std::string notice = "BACKGROUND FAILED: " + imageError;
            if (state.screen == Screen::Editor) {
                editorUi.feedback = notice;
                editorUi.feedbackError = true;
            } else {
                libraryUi.notice = notice;
            }
        }
        if (!locus::app::UsesNativeScreen(state.screen)) nativeMenu.Hide();
        auto activeConfirmation = globalConfirmation();
        if (!activeConfirmation.visible && state.screen == Screen::Editor)
            activeConfirmation = editorNavigation.View();
        nativeMenu.SyncConfirmation(activeConfirmation);
        // Cursor ownership follows the live interaction state, not a
        // transient fade frame. Hide without locking or warping the mouse.
        const bool hidePointer = locus::app::HideGameplayCursor(
            state, gameplay.paused, IsWindowFocused()) && !gameplayInput.spectator;
        if (hidePointer != IsCursorHidden()) {
            if (hidePointer) HideCursor();
            else ShowCursor();
        }
#ifdef _WIN32
        // RenderFrame ends in raylib's native message pump. Sample BEFORE
        // it, never after: input arriving after the pump remains queued.
        directionQueueThrough=locus::app::NativeDirectionQueueTime();
#endif
        RenderFrame(state, debugScreens, uiFont.value,
                    gameplay, ribbonWorkspace, localSong, editor, editorUi, editorClock,
                    editorSetView,comparisonFrame,musicError,renderNow,
                    homeBrand, settings, draftSkin, skinUi, skinPreview,
                    state.quitConfirmation ? 0.0f : fadeFrame.opacity,
                    &songBackground, historicalResult, nativeMenu);
    }

    if(onlineRun) {
        gameSession.Stop(true);localSong.Shutdown();songBackground.Shutdown();
    }
    onlineRun.Release(); // Join a pending reader before retiring its lease.
    onlineAccount.reset(); // Cancel and join before destroying the UI/window.
    resultWriter.Finish(); // Accepted completions are durable before normal exit.
    playerSummary.CancelAndJoin();
    historyReader.CancelAndJoin(); // Both readers finish before teardown.
    libraryRefresh.CancelAndJoin(); // No worker survives application teardown.
    persistHotkeySkin(); // Flush pending adjustments on exit.
    // Both borrowed streams must unload BEFORE closing the shared device.
    chartPlayback.Stop();
    menuMusic.Shutdown();
    skinPreview.Shutdown();
    settingsRuntime.Shutdown();
    nativeMenu.Shutdown(); // Rml glyph textures before raylib context.
    songBackground.Shutdown(); // GPU texture before CloseWindow.
    homeBrand.Unload();
    localSong.Shutdown();
    transport.Shutdown();
    previewHitSounds.Clear(); previewMissSounds.Clear();
    hitSounds.Clear(); missSounds.Clear();
    editorMetronome.Clear();
    audioDevice.Shutdown();
    if (uiFont.owned) {
        UnloadFont(uiFont.value);
    }
    locus::app::SetBorderlessDesktop(false);
    locus::app::BindNativeDirectionEvents(nullptr, MonotonicSeconds());
    locus::app::RemoveNativeCloseGuard();
    CloseWindow();
    std::cout << "LOCUS_WINDOW_CLOSED\n";
    if (smokeWindow) {
        if (IsWindowReady() || state.frames != kSmokeFrames) {
            std::cerr << "WINDOW_SMOKE_FAIL\n";
            return 1;
        }
        std::cout << "WINDOW_SMOKE_PASS frames=" << state.frames << '\n';
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "LOCUS_FATAL " << error.what() << std::endl;
    return 1;
} catch (...) {
    std::cerr << "LOCUS_FATAL unknown exception" << std::endl;
    return 1;
}
