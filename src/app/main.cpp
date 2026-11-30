#include "app/async_player_summary.h"
#include "app/player_profile.h"
#include "app/account_session.h"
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
#include "app/library_file_actions.h"
#include "app/screen_action_buttons.h"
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
#ifdef LOCUS_WITH_RMLUI
#include "app/native_menu_ui.h"
#endif
#include "app/run_results.h"
#include "core/chart_revision.h"
#include "app/library_browser.h"
#include "app/library_launch_actions.h"
#include "app/library_playback.h"
#include "app/game_settings.h"
#include "app/skin.h"
#include "app/skin_menu.h"
#include "app/menu_ui.h"
#include "app/native_close.h"
#include "app/native_key_capture.h"
#include "app/window_mode.h"
#include "app/screen_flow.h"
#include "app/session_transition.h"
#include "app/quit_media.h"
#include "app/editor_discard_guard.h"
#include "app/editor_confirmation.h"
#include "app/editor_save_modal_layout.h"
#include "app/chart_editor_layout.h"
#include "core/tempo_map.h"

#include "raylib.h"

#include <algorithm>
#include <chrono>
#include <cmath>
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
using locus::app::HandleMenuInput;
using locus::app::Screen;
using locus::app::EditorPending;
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
                     "--session-check | --asset-check | --window-smoke | --debug-screens]\n";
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
#ifdef LOCUS_WITH_RMLUI
    locus::app::NativeMenuUi nativeMenu;
    std::cerr << "LOCUS_STARTUP rml_ui\n";
    if (!nativeMenu.Initialize())
        std::cerr << "RMLUI_UNAVAILABLE_FALLING_BACK_TO_LEGACY_UI\n";
#endif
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

    const auto applyDisplaySettings = [&settings]() {
        // Change the Windows swap interval live; the GPU driver may still
        // override the request. Never tie musical time to rendering.
        if (settings.vsync) SetWindowState(FLAG_VSYNC_HINT);
        else ClearWindowState(FLAG_VSYNC_HINT);
        // A 0 cap means unlimited; VSync, if enabled, still paces frames.
        SetTargetFPS(settings.fpsLimit);
    };
    applyDisplaySettings();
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
    locus::app::SongLibrary library(userData / L"Songs");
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
    if (settings.fullscreen && !locus::app::SetBorderlessDesktop(true)) {
        settings.fullscreen = false;
        settingsUi.notice = "BORDERLESS DESKTOP MODE UNAVAILABLE";
        settingsUi.noticeError = true;
    }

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
    gameSession.SetGlobalOffsetMs(settings.globalOffsetMs);
    bool customChart = false;
    bool sessionCompleted = false;
    std::wstring editorChartPath;
    std::wstring editorAudioPath;
    std::wstring loadedAudioPath; // Reuse already-decoded audio for each difficulty.
    locus::app::EditorDiscardGuard editorDiscard;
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
    locus::app::LibraryFileActions libraryFileActions{
        library, libraryUi, menuStatus, musicError,
        {locus::app::ChooseLibraryImportFiles,
         locus::app::ChooseSongSetExportFile, MonotonicSeconds,
         locus::app::ChooseSongBackgroundFile}
    };
    locus::app::PlayPresentation presentation;
    locus::app::PathRibbonWorkspace ribbonWorkspace;
    locus::app::PlayScreenActions playActions{
        {state, gameSession, judge, transport, chartPlayback,
         customChart, sessionCompleted, activeChart, presentation.Outro()}
    };
    std::cerr << "LOCUS_STARTUP audio\n";
    if (!audioDevice.Initialize())
        std::cerr << "AUDIO_DEVICE_UNAVAILABLE\n";
    locus::app::HitSoundPlayer hitSounds, previewHitSounds;
    locus::app::EditorMetronomeSound editorMetronome;
    editorMetronome.Initialize();
    if (!hitSounds.Configure(activeSkin))
        std::cerr << "HITSOUND_LOAD_FAILED\n";
    transport.Initialize(demo); // Borrows AudioDevice; failure does not close it.
    // Dedicated calibration stream. It does not touch scoring transports,
    // chart data or the player's existing audio decoder.
    locus::app::DemoTransport calibrationTransport;
    locus::app::MenuMusicPreview menuMusic;
    menuMusic.Initialize(demo);
    locus::app::ImageAssetTexture songBackground;
    locus::app::AudioVolumeFade gameplayVolume;
    gameplayVolume.Full();
    bool drainingGameplayAudio = false;
    bool drainingCustomAudio = false;
    transport.SetVolume(settings.volume);
    localSong.SetVolume(settings.volume);


    const auto persistSettings = [&]() {
        std::string failure;
        if (!locus::app::SaveGameSettings(userData / L"settings.json",
                                          settings, failure)) {
            settingsUi.notice = "SETTINGS NOT SAVED: " + failure;
            settingsUi.noticeError = true;
        } else {
            settingsUi.notice = "SETTINGS SAVED";
            settingsUi.noticeError = false;
        }
    };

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
    // Online is explicitly enabled by the operator/developer. No default
    // public endpoint, and no network worker for an offline installation.
    // Construct before the account worker: even exceptional teardown
    // must join the network owner before removing its staged archive.
    locus::app::EditorPublication editorPublication(userData/"PublicationStaging");
    std::unique_ptr<locus::app::account::SessionManager> onlineAccount;
    std::uint64_t onlineRevision = ~std::uint64_t(0);
    locus::app::account::SessionView onlineSession;
    std::unique_ptr<locus::app::account::OnlineLaunch> onlineRun;
    std::string onlinePlaybackError;
    bool onlineCaptureFailed=false;
#ifdef _WIN32
    if (!smokeWindow && !debugScreens) {
        const auto* issuer = std::getenv("LOCUS_ONLINE_ISSUER");
        const auto* api = std::getenv("LOCUS_ONLINE_API");
        if (issuer || api) {
            locus::app::account::Config config{issuer ? issuer : "", api ? api : "", "locus-desktop"};
            if (locus::app::account::DiscoveryTarget(config)) {
                try {
                    onlineAccount = std::make_unique<locus::app::account::SessionManager>(
                        locus::app::account::CreateWindowsSessionBackend(std::move(config), userData));
                    onlineAccount->BeginRestore();
                } catch (...) {
                    homeUi.account = {true, locus::app::account::Action::None, "OFFLINE", "ACCOUNT WORKER UNAVAILABLE"};
                }
            } else {
                homeUi.account = {true, locus::app::account::Action::None, "OFFLINE", "INVALID ONLINE CONFIGURATION"};
            }
        }
    }
#endif
    editorSet.SetPublishAction([&](const auto& folder,const auto& id,const auto& title){
        editorPublication.Click(onlineAccount.get(),library.Root(),folder,id,title);
    });
    locus::app::RunKey playedRunKey;
    std::string playedGameplayRevision;
    std::string playedSongTitle = "BUILT-IN DEMO";
    std::optional<locus::app::RunResult> displayedResult;
    std::optional<locus::app::RunResult> replaySource; // spectator is never a new attempt
    bool historicalResult = false;
    // Cached on result selection, not searched across the library per frame.
    // Historical scores identify their own Song Set, never the most recently
    // played chart (which may be an entirely different song).
    std::filesystem::path displayedResultBackgroundPath;
    // A full content hash is O(chart notes). Compute only when the selected
    // difficulty or the published library generation changes, not per frame.
    locus::app::RunKey cachedRevisionKey;
    std::uint64_t cachedLibraryRevision = ~std::uint64_t(0);
    std::string selectedGameplayRevision;
    const auto currentRunKey = [&]() -> locus::app::RunKey {
        if (libraryUi.selectedSong == 0)
            return {"builtin-demo", "00000000000000000000000000000001"};
        const int index = libraryUi.selectedSong - 1;
        if (index < 0 || index >= static_cast<int>(library.Songs().size()))
            return {};
        const auto* chart = libraryUi.Selected(library);
        if (!chart) return {};
        return {library.Songs()[static_cast<std::size_t>(index)].id,
                chart->metadata.difficultyId};
    };
    locus::app::ListenSession listener{
        localSong, loadedAudioPath, musicError,
        locus::app::ChooseLocalMusicFile, MonotonicSeconds
    };

    while (state.running) {
        if (editorSet.PollImport()) libraryRefresh.Request(library,menuStatus);
        if(state.screen==Screen::Editor||editorPublication.Active())editorPublication.Tick(onlineAccount.get());
        if(state.screen==Screen::Editor)editorSet.SetPublicationPresentation(editorPublication.Status(),editorPublication.Button(),editorPublication.Enabled());
        if (state.screen==Screen::Home || state.screen==Screen::Profile)
            playerSummary.Update(homeUi.profile);
        std::string onlineResultStatus;
        std::shared_ptr<const locus::app::online::VerifiedScore> verifiedOnlineScore;
        if(onlineRun&&onlineAccount&&state.screen==Screen::Results){
            using P=locus::app::account::ReplaySavePhase;
            using S=locus::app::online::SubmissionStatus;
            const auto save=onlineAccount->ReplaySaveSnapshot();
            const auto queue=onlineAccount->ReplayQueueSnapshot();
            const auto verified=onlineAccount->ScoreSnapshot();
            using V=locus::app::online::ScoreStatus;
            const bool sameScore=verified.playerId==onlineRun->PlayerId()&&
                verified.requestId==onlineRun->Attempt().request.requestId;
            if(judge.Failed())onlineResultStatus="ONLINE FAILED";
            else if(onlineCaptureFailed)onlineResultStatus="REPLAY NOT CAPTURED";
            else if(save.phase==P::Failed)onlineResultStatus="SAVE FAILED / RETRYING";
            else if(save.phase!=P::Saved)onlineResultStatus="SAVING REPLAY";
            else if(sameScore&&verified.status==V::Verified&&verified.score){
                verifiedOnlineScore=verified.score;onlineResultStatus="SERVER VERIFIED";
            }else if(sameScore&&verified.status==V::Rejected)onlineResultStatus="SERVER REJECTED";
            else if(sameScore&&verified.status==V::Failed)onlineResultStatus="SERVER FAILED";
            else if(sameScore&&verified.status==V::Expired)onlineResultStatus="ATTEMPT EXPIRED";
            else if(sameScore&&verified.accepted)onlineResultStatus=verified.status==V::Waiting?
                "SERVER ACCEPTED / VERIFYING":"SERVER ACCEPTED / CHECKING STATUS";
            else if(queue.playerId==onlineRun->PlayerId()&&queue.requestId==onlineRun->Attempt().request.requestId&&
                    queue.status==S::Accepted&&!queue.submitting)onlineResultStatus="SERVER ACCEPTED / NOT VERIFIED";
            else onlineResultStatus="REPLAY SAVED / PENDING";
        }
        if (onlineAccount && (state.screen==Screen::Home || state.screen==Screen::Online || onlineRun)) {
            onlineSession=onlineAccount->Snapshot();
            if (onlineRevision != onlineSession.revision) {
                homeUi.account = locus::app::account::Present(onlineSession);
                onlineRevision = onlineSession.revision;
            }
        }
        // Publish the worker result only from the main thread. Any import or
        // editor Save that advanced the catalog revision while scanning
        // invalidates the worker snapshot and queues a fresh scan.
        if (libraryRefresh.Busy() && !editorSet.ImportBusy()) {
            // Selection bookmarks allocate strings/paths. Capturing one on
            // every gameplay frame when no scan is active is unnecessary;
            // the current selection is needed only at the publish boundary.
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
        const bool wasQuitConfirmation = state.quitConfirmation;
        const bool wasLevelExitConfirmation = state.levelExitConfirmation;
        const bool wasAnyModal = wasQuitConfirmation || wasLevelExitConfirmation;
        const double inputNow = MonotonicSeconds();
        if (state.screen == Screen::SongSelect) {
            const auto key = currentRunKey();
            if (key != cachedRevisionKey ||
                library.Revision() != cachedLibraryRevision) {
                cachedRevisionKey = key;
                cachedLibraryRevision = library.Revision();
                selectedGameplayRevision.clear();
                if (libraryUi.selectedSong == 0) {
                    locus::core::LoadedChart demoSnapshot;
                    demoSnapshot.route = demo;
                    selectedGameplayRevision =
                        locus::core::ChartGameplayRevision(demoSnapshot);
                } else if (const auto* picked = libraryUi.Selected(library)) {
                    selectedGameplayRevision = picked->gameplayRevision;
                }
            }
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
                libraryUi.notice = "RESULTS: " + historyError;
            }
        }
#ifdef LOCUS_WITH_RMLUI
        const bool nativeEditorTextInput = state.screen == Screen::Editor &&
            nativeMenu.EditorTextFocused();
#else
        const bool nativeEditorTextInput = false;
#endif
        const auto globalConfirmation = [&]() {
            if (!state.quitConfirmation && !state.levelExitConfirmation) return locus::app::ConfirmationView{};
            const bool dirtySkin = state.screen == Screen::Skin &&
                (skinUi.dirty || skinUi.editingName || skinUi.editingNumberRow >= 0 || skinUi.editingHex);
            return locus::app::GlobalConfirmationView(state.quitConfirmation,
                state.levelExitConfirmation, editorFiles.AnyDirty(), dirtySkin,
                state.screen == Screen::Editor && editorUi.EditingText(),editorStatus);
        };
#ifdef LOCUS_WITH_RMLUI
        const bool nativeConfirmation = nativeMenu.ConfirmationAvailable();
        const bool nativeResults = nativeMenu.ResultsAvailable();
#else
        const bool nativeConfirmation = false;
        const bool nativeResults = false;
#endif
        FrameInput input = locus::app::PollFrameInput(
            debugScreens, state, settings, inputNow,
            state.screen == Screen::Play &&
                (customChart ? chartPlayback.Paused() : transport.Paused()),
            nativeEditorTextInput, nativeConfirmation, nativeResults);
        auto globalChoice = locus::app::ConfirmationChoice::None;
#ifdef LOCUS_WITH_RMLUI
        if (nativeConfirmation && wasAnyModal)
            globalChoice = nativeMenu.UpdateConfirmation(globalConfirmation());
#endif
        if (nativeConfirmation && wasQuitConfirmation) {
            input.quitConfirmed = globalChoice == locus::app::ConfirmationChoice::Approve;
            input.quitCanceled = globalChoice == locus::app::ConfirmationChoice::Cancel;
        } else if (nativeConfirmation && wasLevelExitConfirmation) {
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
        } else {
            nativeDirectionInput.DiscardPending();
        }
#endif
        const auto [repeatSpeed, repeatPreview] = adjustmentRepeater.Advance(
            input.baseSpeedHeld, input.previewTimeHeld, GetFrameTime());
        input.baseSpeedDelta += repeatSpeed;
        input.previewTimeDelta += repeatPreview;
        MenuEvents menuEvents;
        using locus::app::ConfirmationChoice;
        const auto confirmation = locus::app::EditorConfirmationView(
            editorSet.Pending(), editorDiscard.Pending(),
            !editorFiles.PendingClose().empty(), editorStatus);
        bool nativeEditorConfirmation = false;
        ConfirmationChoice editorChoice = ConfirmationChoice::None;
        if (!(wasAnyModal || input.closeRequested)) {
#ifdef LOCUS_WITH_RMLUI
            if (state.screen == Screen::Editor && confirmation.visible) {
                // Even an unavailable editor document can use the common
                // confirmation host. Never forward input behind a prompt.
                nativeEditorConfirmation = nativeConfirmation;
                if (nativeEditorConfirmation) {
                    editorChoice = nativeMenu.UpdateConfirmation(confirmation);
                    if (auto edit=nativeMenu.TakeTaikoEdit()) editorSet.EditTaiko(*edit);
                }
            } else if (state.screen == Screen::Home && nativeMenu.HomeAvailable())
                nativeMenu.UpdateHome(input, menuStatus, homeUi, menuEvents,
                    onlineAccount && onlineSession.phase==locus::app::account::SessionPhase::SignedIn);
            else if (state.screen == Screen::Online && nativeMenu.OnlineAvailable() && onlineAccount) {
                const auto command=nativeMenu.UpdateOnline(input,onlineSession,
                    onlineAccount->CatalogSnapshot(),onlineAccount->MapFetchSnapshot(),
                    onlineAccount->LaunchSnapshot(),onlinePlaybackError,onlineAccount->ReplayQueueSnapshot(),
                    onlineAccount->HistorySnapshot(),onlineAccount->LeaderboardSnapshot(),onlineAccount->ProfileSnapshot(),onlineAccount->RankingSnapshot());
                using locus::app::CatalogAction;
                switch(command.action) {
                    case CatalogAction::First: onlineAccount->BeginCatalog(); break;
                    case CatalogAction::Next: onlineAccount->BeginCatalog(true); break;
                    case CatalogAction::CancelPage: onlineAccount->CancelCatalog(); break;
                    case CatalogAction::HistoryFirst: onlineAccount->BeginHistory(); break;
                    case CatalogAction::HistoryNext: onlineAccount->BeginHistory(true); break;
                    case CatalogAction::HistoryCancel: onlineAccount->CancelHistory(); break;
                    case CatalogAction::Leaderboard: onlineAccount->BeginLeaderboard(command.revisionId,command.pageRevision); break;
                    case CatalogAction::LeaderboardCancel: onlineAccount->CancelLeaderboard(); break;
                    case CatalogAction::Profile: onlineAccount->BeginProfile(command.revisionId); break;
                    case CatalogAction::ProfileCancel: onlineAccount->CancelProfile(); break;
                    case CatalogAction::Ranking: onlineAccount->BeginRanking(); break;
                    case CatalogAction::RankingCancel: onlineAccount->CancelRanking(); break;
                    case CatalogAction::Download:
                        onlineAccount->BeginCatalogMapFetch(command.revisionId,command.pageRevision); break;
                    case CatalogAction::CancelMap: onlineAccount->CancelMapFetch(); break;
                    case CatalogAction::Play:
                        onlinePlaybackError.clear();
                        if(!onlineAccount->BeginOnlineLaunch(command.revisionId,command.pageRevision,command.ratePercent,command.modFlags)){
                            const auto save=onlineAccount->ReplaySaveSnapshot();
                            using P=locus::app::account::ReplaySavePhase;
                            onlinePlaybackError=(save.phase==P::Failed||save.phase==P::Queued||save.phase==P::Saving)
                                ?"PREVIOUS REPLAY NOT SAVED YET":"PLAY NOT AVAILABLE / TRY AGAIN";
                        }
                        break;
                    case CatalogAction::RetryLaunch:
                        onlinePlaybackError.clear();
                        onlineAccount->RetryOnlineLaunch(command.launchRevision); break;
                    case CatalogAction::CancelLaunch: onlineAccount->CancelOnlineLaunch(); break;
                    case CatalogAction::QueueRefresh:
                    case CatalogAction::QueueRetry:
                    case CatalogAction::QueueDiscard: {
                        using A=locus::app::account::ReplayQueueAction;
                        onlineAccount->BeginQueueAction(command.action==CatalogAction::QueueRefresh?A::Refresh:
                            command.action==CatalogAction::QueueRetry?A::Retry:A::Discard,
                            command.revisionId,command.queueRevision);
                        break;
                    }
                    default: break;
                }
            }
            else if (state.screen == Screen::Profile && nativeMenu.ProfileAvailable())
                nativeMenu.UpdateProfile(input,homeUi.profile);
            else if (state.screen == Screen::SongSelect && nativeMenu.Available())
                menuEvents = nativeMenu.Update(library, libraryUi, input);
            else if (state.screen == Screen::Skin && nativeMenu.SkinAvailable())
                menuEvents = nativeMenu.UpdateSkin(draftSkin, skinUi, input);
            else if (state.screen == Screen::Results && nativeMenu.ResultsAvailable())
                menuEvents = nativeMenu.UpdateResults(input,
                    displayedResult ? &*displayedResult : nullptr,
                    displayedResult ? displayedResult->grades : judge.Counts(),
                    displayedResult ? displayedResult->notesJudged :
                        static_cast<int>(judge.ScorableCount()),
                    onlineRun ? chartTitle + " / " + onlineResultStatus :
                    !displayedResult && judge.Failed() ? chartTitle + " / FAILED" :
                    !displayedResult && locus::core::HasMod(judge.Mods(),locus::core::PlayMod::Autoplay) ? chartTitle + " / AUTOPLAY (NOT SAVED)" : chartTitle, historicalResult, libraryUi,verifiedOnlineScore.get());
            else if (state.screen == Screen::Editor && nativeMenu.EditorAvailable()) {
                nativeMenu.UpdateEditor(editorUi, input, editor.Data().title,
                    editor.Dirty(), chartPlayback.Speed(),
                    chartPlayback.Playing() && !chartPlayback.Paused(),
                    std::llround(1000.0*(chartPlayback.Playing()
                        ? chartPlayback.VisualAudioSeconds(MonotonicSeconds())
                        : std::isfinite(editorUi.focusSongSeconds) ? editorUi.focusSongSeconds
                            : editor.AudioSecondsAtBeat(editor.SelectedBeat()))),
                    editor, settings, editorSet.FrameView());
            } else if (state.screen == Screen::Settings &&
                     nativeMenu.SettingsAvailable()) {
                const bool exclusiveKeyboard =
                    settingsUi.capturing >= 0 ||
                    settingsUi.editingGlobalOffset ||
                    settingsUi.calibrationOpen;
                menuEvents = HandleMenuInput(state, input, library, libraryUi,
                    settings, settingsUi, draftSkin, skinUi, homeUi, inputNow, true);
                nativeMenu.UpdateSettings(settings, settingsUi, input,
                    menuEvents, exclusiveKeyboard);
            } else
#endif
                menuEvents = HandleMenuInput(state, input, library, libraryUi,
                    settings, settingsUi, draftSkin, skinUi, homeUi, inputNow);
        }
        if (onlineAccount && state.screen == Screen::Home) {
            if (menuEvents.accountAction == locus::app::account::Action::SignIn)
                onlineAccount->BeginSignIn();
            else if (menuEvents.accountAction == locus::app::account::Action::SignOut)
                onlineAccount->SignOut();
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
        if (menuEvents.calibrationStop) calibrationTransport.Shutdown();
        if (menuEvents.calibrationStart) {
            locus::core::Chart clickGuide = demo;
            clickGuide.bpm = locus::app::GlobalOffsetCalibrator::kBpm;
            clickGuide.lengthBeats =
                locus::app::GlobalOffsetCalibrator::kTotalQuarterBeats;
            calibrationTransport.Shutdown();
            if (!calibrationTransport.Initialize(clickGuide)) {
                settingsUi.calibrationOpen = false;
                settingsUi.notice = "METRONOME COULD NOT START: CHECK AUDIO DEVICE";
                settingsUi.noticeError = true;
            } else {
                const double startNow = MonotonicSeconds();
                calibrationTransport.SetVolume(settings.metronomeVolume);
                calibrationTransport.Start(startNow);
                settingsUi.calibration.Start();
                settingsUi.calibrationExpired = false;
            }
        }
        if (menuEvents.calibrationTap && settingsUi.calibrationOpen &&
            calibrationTransport.Playing()) {
            // Use the captured physical key-down timestamp, not the later
            // UI handler's time; both clocks share MonotonicSeconds().
            settingsUi.calibration.Tap(calibrationTransport.SongSeconds(
                menuEvents.calibrationTapAt));
            if (settingsUi.calibration.Complete())
                calibrationTransport.Stop();
        }
        if (menuEvents.toggleFullscreen &&
            !locus::app::SetBorderlessDesktop(settings.fullscreen)) {
            settings.fullscreen = !settings.fullscreen;
            settingsUi.notice = "DISPLAY MODE SWITCH FAILED";
            settingsUi.noticeError = true;
        }
        if (menuEvents.applyDisplaySettings) applyDisplaySettings();
        if (state.screen == Screen::Skin) {
            skinProfiles.Apply(menuEvents.skinCommand);
            if (menuEvents.skinCommand==locus::app::SkinCommand::PreviewHitSound) {
                if (draftSkin.hitSound && previewHitSounds.Configure(draftSkin)) {
                    previewHitSounds.Play(settings.hitSoundVolume);
                    skinUi.notice="HITSOUND PREVIEW"; skinUi.noticeError=false;
                } else {
                    skinUi.notice="NO PLAYABLE HITSOUND"; skinUi.noticeError=true;
                }
            }
            if (menuEvents.skinCommand==locus::app::SkinCommand::ClearHitSound)
                previewHitSounds.Clear();
            // Applied resources are prepared in menus, not on the first hit.
            if (menuEvents.skinCommand!=locus::app::SkinCommand::None &&
                !hitSounds.Configure(activeSkin)) {
                skinUi.notice="HITSOUND AUDIO UNAVAILABLE";
                skinUi.noticeError=true;
            }
        }
        if (menuEvents.saveSettings) {
            transport.SetVolume(settings.volume);
            localSong.SetVolume(settings.volume);
            calibrationTransport.SetVolume(settings.metronomeVolume);
            gameSession.SetGlobalOffsetMs(settings.globalOffsetMs);
        
            persistSettings();
        }
        if (state.screen == Screen::Editor && !wasQuitConfirmation &&
            !editorSet.HasPending() && editorFiles.PendingClose().empty() &&
            editorDiscard.Pending() == locus::app::EditorPending::None &&
            !input.editor.nativeChrome &&
            IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && editorUi.EditingText()) {
            double blurNow = MonotonicSeconds();
            editorActions.BlurTextOnPointer(
                locus::app::EditorVirtualMouse(GetMousePosition(), GetScreenWidth(),
                                               GetScreenHeight()), blurNow);
        }
        // Comparison popup owns ALL actions until it closes. Global
        // file/Back shortcuts are decoded before EditorSetController sees
        // the click, so suppress them here too. Otherwise clicking outside
        // the popup could accidentally save, replace or leave the draft.
        if (state.screen == Screen::Editor &&
            editorUi.tab == locus::app::EditorTab::Route &&
            editorUi.comparisonPickerOpen) {
            input.backPressed = false;
            input.homePressed = false;
            input.editorNew = false;
            input.editorOpen = false;
            input.editorSave = false;
            input.editorSaveAs = false;
            input.chooseMusicPressed = false;
            input.editorTest = false;
            input.requestedScreen.reset();
        }
        // Typing into a field cannot simultaneously leave the editor or
        // trigger a file dialog, shortcut, heading rotation, or Test Play.
        if (state.screen == Screen::Editor && editorUi.EditingText()) {
            input.homePressed = false;
            input.backPressed = false;
            // An OS window-close request must still show confirmation,
            // even when a chart text field currently has focus.
            input.requestedScreen.reset();
            input.editorNew = false;
            input.editorOpen = false;
            input.editorSave = false;
            input.editorSaveAs = false;
            input.chooseMusicPressed = false;
            input.editorTest = false;
        }
        if (state.screen == Screen::Editor && input.backPressed &&
            !input.closeRequested && !state.quitConfirmation && !wasQuitConfirmation &&
            editorUi.tab == locus::app::EditorTab::Route &&
            !editorUi.EditingText() && !editorSet.HasPending() &&
            editorFiles.PendingClose().empty() &&
            editorDiscard.Pending() == locus::app::EditorPending::None) {
            editorUi.tab = locus::app::EditorTab::Set;
            editorUi.comparisonPickerOpen = false;
            editorUi.rateDropdownOpen = false;
            input = FrameInput{};
        }
        const bool editorModalClick = state.screen == Screen::Editor &&
            !nativeEditorConfirmation && confirmation.visible &&
            IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        const bool editorModalConfirm = editorModalClick &&
            locus::app::MenuActionHit(locus::app::kEditorModalConfirmButton,
                 GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        const bool editorModalCancel = editorModalClick &&
            locus::app::MenuActionHit(locus::app::kEditorModalCancelButton,
                 GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        const bool saveDraftClick = editorModalClick &&
            locus::app::MenuActionHit(locus::app::kEditorSaveDraftButton,
                GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        const bool discardDraftClick = editorModalClick &&
            locus::app::MenuActionHit(confirmation.taiko ? locus::app::kTaikoImportButton : locus::app::kEditorDiscardDraftButton,
                GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        const bool cancelDraftClick = editorModalClick &&
            locus::app::MenuActionHit(confirmation.taiko ? locus::app::kTaikoCancelButton : locus::app::kEditorCancelDraftButton,
                GetMousePosition(), GetScreenWidth(), GetScreenHeight());
        if (!nativeEditorConfirmation)
            editorChoice = locus::app::ChooseConfirmation(confirmation,
                IsKeyPressed(KEY_S) || saveDraftClick,
                IsKeyPressed(KEY_Y) || ((confirmation.canSave || confirmation.taiko) ? discardDraftClick : editorModalConfirm),
                IsKeyPressed(KEY_N) || IsKeyPressed(KEY_ESCAPE) ||
                    ((confirmation.canSave || confirmation.taiko) ? cancelDraftClick : editorModalCancel));
        const Screen previousScreen = state.screen;
        if (previousScreen == Screen::Editor && editorSet.HasPending() &&
            !wasQuitConfirmation) {
            if (input.closeRequested) {
                // Do not save/quit against a worker-owned disk transaction.
                // First request cancellation; after it drains, normal quit is available.
                if (editorSet.ImportBusy()) input=FrameInput{};
                editorSet.CancelPending();
            } else {
                const bool save = editorChoice == ConfirmationChoice::Save;
                bool approve = editorChoice == ConfirmationChoice::Approve;
                const bool cancel = editorChoice == ConfirmationChoice::Cancel;
                const bool gridChoice = !editorSet.ImportBusy() && editorSet.Pending()->action ==
                    locus::app::EditorSetAction::ImportTaiko;
                if (gridChoice) {
                    using namespace locus::app;
                    auto hit=[&](Rectangle r) {
                        return editorModalClick && MenuActionHit(r,GetMousePosition(),GetScreenWidth(),GetScreenHeight());
                    };
                    if (hit(kTaikoStyleButton) || IsKeyPressed(KEY_S)) editorSet.EditTaiko({TaikoEditKind::Style});
                    if (hit(kTaikoGridButton) || IsKeyPressed(KEY_G)) editorSet.EditTaiko({TaikoEditKind::Grid});
                    if (hit(kTaikoRepeatButton) || IsKeyPressed(KEY_R)) editorSet.EditTaiko({TaikoEditKind::Repeat});
                    if (!nativeEditorConfirmation) {
                        const auto& request=*editorSet.Pending();
                        if (hit(kTaikoExpandButton) || IsKeyPressed(KEY_A)) editorSet.EditTaiko({TaikoEditKind::Expand});
                        if (hit(kTaikoResetButton) || IsKeyPressed(KEY_HOME)) editorSet.EditTaiko({TaikoEditKind::Reset});
                        if (request.tuning.expanded && request.taiko.style!=locus::core::TaikoStyle::Classic) {
                            if (hit(kTaikoPreviousButton) || IsKeyPressed(KEY_UP)) editorSet.EditTaiko({TaikoEditKind::Previous});
                            if (hit(kTaikoNextButton) || IsKeyPressed(KEY_DOWN)) editorSet.EditTaiko({TaikoEditKind::Next});
                            const int i=request.tuning.selected;
                            const double delta=(hit(kTaikoIncreaseButton) || IsKeyPressed(KEY_RIGHT)) ? .05 :
                                (hit(kTaikoDecreaseButton) || IsKeyPressed(KEY_LEFT)) ? -.05 : 0.;
                            if (delta) editorSet.EditTaiko({TaikoEditKind::Weight,i,request.taiko.weights.Value(kTaikoControls[i].key)+delta});
                        }
                    }
                }
                if (save) {
                    double saveNow = MonotonicSeconds();
                    approve = editorFiles.SaveAll(saveNow);
                }
                input = FrameInput{}; // No actions beneath a modal confirmation.
                editorSet.Confirm(approve, cancel);
                editorChoice = ConfirmationChoice::None; // one dialog owns one decision
            }
        }
        // Inactive comparison panes own real dirty drafts. Closing one
        // requires an explicit Save, Discard, or Cancel before any other
        // editor action is allowed through.
        if (previousScreen == Screen::Editor && !wasQuitConfirmation &&
            !editorFiles.PendingClose().empty() && !input.closeRequested) {
            const bool save = editorChoice == ConfirmationChoice::Save;
            const bool discard = editorChoice == ConfirmationChoice::Approve;
            const bool cancel = editorChoice == ConfirmationChoice::Cancel;
            input = FrameInput{};
            if (save || discard || cancel) {
                double saveNow = MonotonicSeconds();
                editorFiles.ResolveClose(save, discard, saveNow);
            }
            editorChoice = ConfirmationChoice::None;
        }
        if (previousScreen == Screen::Editor && !wasQuitConfirmation) {
            bool approvedBySaving = false;
            if (editorDiscard.Pending() != EditorPending::None &&
                editorChoice == ConfirmationChoice::Save &&
                editorFiles.PendingClose().empty()) {
                double saveNow = MonotonicSeconds();
                approvedBySaving = editorFiles.SaveAll(saveNow);
                if (!approvedBySaving) input = FrameInput{};
            }
            const auto outcome = editorDiscard.Handle(
                input, editorFiles.AnyDirty(),
                approvedBySaving || editorChoice == ConfirmationChoice::Approve,
                editorChoice == ConfirmationChoice::Cancel);
            if (outcome == locus::app::EditorDiscardOutcome::ChangesKept)
                editorStatus = "CHANGES KEPT - CTRL+S TO SAVE";
        }
        // Native window close has its own modal. S saves ALL dirty editor
        // documents before confirming quit; Y quits without saving, N stays.
        if (wasQuitConfirmation && editorFiles.AnyDirty() &&
            (globalChoice == ConfirmationChoice::Save ||
             (!nativeConfirmation && (IsKeyPressed(KEY_S) ||
             (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
              locus::app::EditorQuitSavePointerHit(
                  state.screen, GetMousePosition(),
                  GetScreenWidth(), GetScreenHeight())))))) {
            const bool skinHasEdits = state.screen == Screen::Skin &&
                (skinUi.dirty || skinUi.editingName ||
                 skinUi.editingNumberRow >= 0 || skinUi.editingHex);
            if (skinHasEdits) {
                // "Save charts and quit" must not erase an unrelated unsaved
                // skin. Cancel the quit modal and save the skin explicitly.
                input.quitConfirmed = false;
                input.quitCanceled = false;
            } else {
                double saveNow = MonotonicSeconds();
                if (editorFiles.SaveAll(saveNow)) {
                    input.quitConfirmed = true;
                    input.quitCanceled = false;
                } else {
                    input.quitConfirmed = false;
                    input.quitCanceled = false;
                }
            }
        }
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
        if (input.fullscreenPressed && !input.closeRequested) {
            if (locus::app::SetBorderlessDesktop(!settings.fullscreen)) {
                settings.fullscreen = !settings.fullscreen;
                persistSettings();
            }
        }
        // Online attempts are one-shot: no local restart/replay/edit path.
        // Retrying means returning to the catalog and obtaining a new attempt.
        if(onlineRun && previousScreen==Screen::Play) {
            if(input.restartPressed||(input.requestedScreen&&*input.requestedScreen==Screen::Play)) {
                input.restartPressed=false;input.requestedScreen.reset();
                if(!wasAnyModal&&!input.closeRequested)input.leaveRequested=true;
            }
            if(input.levelExitConfirmed)input.requestedScreen=Screen::Online;
            else if(input.requestedScreen)input.requestedScreen.reset();
        } else if(onlineRun && previousScreen==Screen::Results) {
            if(input.startPressed||input.restartPressed||input.openEditorPressed||input.backPressed||
                input.homePressed||input.requestedScreen) {
                input.requestedScreen=Screen::Online;
                input.startPressed=input.restartPressed=input.openEditorPressed=false;
                menuEvents.watchReplay=false;
            }
        }
        if (input.levelExitConfirmed && playCameFromEditor)
            input.requestedScreen = Screen::Editor;
        UpdateState(state, input, smokeWindow);
#ifdef LOCUS_WITH_RMLUI
        if(state.screen==Screen::Online && previousScreen!=Screen::Online && !onlineRun) {
            if(!onlineAccount || !nativeMenu.OnlineAvailable() ||
                onlineAccount->Snapshot().phase!=locus::app::account::SessionPhase::SignedIn)
                state.screen=Screen::Home;
            else onlineAccount->BeginCatalog();
        }
        if(previousScreen==Screen::Online && state.screen!=Screen::Online && onlineAccount) {
            onlineAccount->CancelCatalog();
            onlineAccount->CancelHistory();
            onlineAccount->CancelLeaderboard();
            onlineAccount->CancelProfile();
            onlineAccount->CancelRanking();
            onlineAccount->CancelMapFetch();
            onlineAccount->CancelOnlineLaunch();
        }
#endif
        // The metronome is owned by the settings overlay. Never let it
        // survive navigation, an OS quit confirmation or app shutdown.
        if (settingsUi.calibrationOpen &&
            (state.screen != Screen::Settings || state.quitConfirmation)) {
            settingsUi.calibrationOpen = false;
            calibrationTransport.Shutdown();
        }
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
        }
        if (previousScreen == Screen::Skin && state.screen != Screen::Skin) {
            // Back/Esc cancels all unsaved skin edits.
            draftSkin = activeSkin;
            skinUi.dirty = false;
            skinUi.editingName = false;
            skinUi.editingNumberRow = -1;
            skinUi.numberBuffer.clear();
            skinUi.hexBuffer.clear();
            skinUi.editingHex = false;
            skinUi.draggingRow = -1;
            skinUi.draggingColor = 0;
        }
        if (!state.running) {
            break;
        }
        double now = MonotonicSeconds();
        if (settingsUi.calibrationOpen && calibrationTransport.Playing()) {
            calibrationTransport.Update(now);
            if (!calibrationTransport.Playing() &&
                !settingsUi.calibration.Complete())
                settingsUi.calibrationExpired = true;
        }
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
            if (state.screen == Screen::SongSelect) menuMusic.Pause(now);
            if (state.screen == Screen::Play || state.screen == Screen::Results)
                presentation.Pause(now);
        } else if (wasAnyModal && !anyModal) {
            if (state.screen == Screen::SongSelect) menuMusic.Resume(now);
            if (state.screen == Screen::Play || state.screen == Screen::Results)
                presentation.Resume(now);
        }
        bool loadedNewSong = false;
        // Home uses E to enter Editor and E also rotates its heading.
        // Ignore that initial key-down; start editing on the next frame.
        if (state.screen == Screen::Editor &&
            previousScreen == Screen::Editor &&
            !state.quitConfirmation && !state.levelExitConfirmation &&
            editorDiscard.Pending() == EditorPending::None) {
            // Independent editor preview controls live beside the compass.
            // They are presentation settings, never chart edits or SKIN
            // changes. Consume the click before note/pattern handlers.
            if (editorUi.tab == locus::app::EditorTab::Route &&
                !input.editor.nativeChrome && input.editor.mouseClick &&
                !editorUi.comparisonPickerOpen &&
                !editorSet.HasPending() && editorFiles.PendingClose().empty()) {
                const int speedDelta = locus::app::detail::
                    EditorSpeedControlDelta(input.editor.mouse);
                const int lengthDelta = locus::app::detail::
                    EditorPathControlDelta(input.editor.mouse);
                if (speedDelta || lengthDelta) {
                    const bool changed = speedDelta
                        ? settings.StepEditorPreviewSpeed(speedDelta)
                        : settings.StepEditorPreviewLength(lengthDelta);
                    if (changed) persistSettings();
                    input.editor.mouseClick = false;
                }
            }
            if (editorUi.tab == locus::app::EditorTab::Route &&
                (input.editor.previewSpeedDelta || input.editor.previewLengthDelta)) {
                const bool changed = input.editor.previewSpeedDelta
                    ? settings.StepEditorPreviewSpeed(input.editor.previewSpeedDelta)
                    : settings.StepEditorPreviewLength(input.editor.previewLengthDelta);
                if (changed) persistSettings();
            }
            if (editorActions.Apply(input, now))
                state.screen = Screen::Play;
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
            localSong.Shutdown();
            loadedAudioPath.clear();
            playedChartPath.clear();playedBackgroundPath.clear();displayedResultBackgroundPath.clear();
            songBackground.Shutdown();
            onlineAccount->ReturnOnlineLaunch(onlineRun);
            drainingGameplayAudio=false;
        }
#ifdef LOCUS_WITH_RMLUI
        if(state.screen==Screen::Online&&previousScreen==Screen::Online&&!anyModal&&onlineAccount&&!onlineRun) {
            const auto launch=onlineAccount->LaunchSnapshot();
            if(launch.phase==locus::app::account::LaunchPhase::Ready) {
                auto candidate=onlineAccount->TakeOnlineLaunch(launch.revision);
                if(candidate) {
                    const locus::app::LibraryPlaybackContext playback{
                        localSong,loadedAudioPath,activeChart,chartTitle,chartPlayback,judge,gameSession,customChart};
                    if(locus::app::ActivateOnlineDifficulty(candidate->Map(),playback,now,musicError)) {
                        gameSession.SetMods(candidate->Attempt().Mods());
                        onlineRun=std::move(candidate);
                        onlineCaptureFailed=false;
                        replaySource.reset();
                        loadedNewChart=true;
                        onlinePlaybackError.clear();
                        state.screen=Screen::Play;
                        now=MonotonicSeconds(); // Audio decode may have taken time.
                        input=FrameInput{};
                    } else {
                        onlinePlaybackError="PLAY FAILED: "+musicError;
                        onlineAccount->ReturnOnlineLaunch(candidate);
                    }
                }
            }
        }
#endif
        if (previousScreen==Screen::Results && state.screen==Screen::Results &&
            menuEvents.watchReplay && displayedResult && !anyModal) {
            locus::app::ReplayLaunchInfo replayInfo;
            if (displayedResult->songSetId=="builtin-demo" && !transport.Ready()) {
                libraryUi.replayNotice="REPLAY: DEMO AUDIO UNAVAILABLE";
            } else if (locus::app::LaunchSavedReplay(
                    libraryLaunch,resultsStore,*displayedResult,replayInfo,now)) {
                replaySource=*displayedResult;
                loadedNewChart=customChart;
                playedChartPath=std::move(replayInfo.chart);
                playedBackgroundPath=std::move(replayInfo.background);
                playedRunKey={replaySource->songSetId,replaySource->difficultyId};
                playedGameplayRevision=replaySource->gameplayRevision;
                playedSongTitle=replaySource->songTitle;
                playCameFromEditor=false;
                libraryUi.replayNotice.clear();
            } else {
                libraryUi.replayNotice="REPLAY: "+musicError;
            }
        }
        if (state.screen == Screen::SongSelect) {
            if (menuEvents.refresh) {
                std::string queued;
                const bool accepted = libraryRefresh.Request(library, queued);
                libraryUi.notice = accepted ? queued : "RESCAN FAILED: " + queued;
                menuStatus = libraryUi.notice;
            }
            if (menuEvents.import)
                libraryFileActions.Apply(menuEvents, false, now);
            loadedNewChart = locus::app::LaunchLibrarySelection(
                libraryLaunch, menuEvents, now);
            if (state.screen == Screen::Editor)
                editorUi.tab = locus::app::EditorTab::Set;
        }

        // Menu listening never borrows the chart's scored stream. A change
        // of selected audio or preview time fades out the old track and
        // starts the replacement at silence, then eases it back up.
        if (state.screen == Screen::SongSelect && !state.quitConfirmation) {
            const locus::app::LibrarySong* selected = nullptr;
            if (libraryUi.selectedSong > 0 &&
                libraryUi.selectedSong <= static_cast<int>(library.Songs().size()))
                selected = &library.Songs()[static_cast<std::size_t>(
                    libraryUi.selectedSong - 1)];
            std::string error;
            if (!menuMusic.Select(selected, libraryUi.Selected(library), now, error))
                libraryUi.notice = "MENU MUSIC FAILED: " + error;
        } else if (previousScreen == Screen::SongSelect &&
                   state.screen != Screen::SongSelect) {
            menuMusic.FadeOut(now);
        }
        if (state.screen != previousScreen) {
            if (previousScreen==Screen::Editor) { editorMetronome.Stop(); editorSession.ResetMetronome(); }
            if (previousScreen==Screen::Skin) previewHitSounds.Clear();
            if (previousScreen==Screen::Play) hitSounds.Stop();
            if (state.screen == Screen::Play) {
                if (!replaySource) gameSession.ClearReplay();
                libraryUi.replayNotice.clear();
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
                    playedSongTitle=onlineRun->Map().Title();
                    playedBackgroundPath=onlineRun->Map().Background();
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
            }
            if (state.screen == Screen::Editor) {
                const auto action = locus::app::ChooseEditorEntry(
                    previousScreen, state.screen, playCameFromEditor,
                    customChart, !playedChartPath.empty());
                if (editorFiles.AnyDirty()) {
                    // A TEST launch may be followed by another PLAY or a
                    // library visit. Even an entry classified KeepLoaded
                    // must restore the ORIGINAL audio before resuming edits.
                    std::string restoreError;
                    if (editorFiles.RestoreWorkspaceAudio(restoreError))
                        editorStatus = "UNSAVED EDITOR WORKSPACE RESTORED";
                    else
                        editorStatus = "EDITOR AUDIO RESTORE FAILED: " + restoreError;
                } else if (action == locus::app::EditorEntryAction::NewDraft) {
                    editorFiles.NewDraft();
                } else if (action ==
                           locus::app::EditorEntryAction::OpenPlayedDifficulty) {
                    std::string error;
                    if (!editorFiles.OpenFromLibrary(playedChartPath.wstring(), error)) {
                        editorStatus = "EDIT FAILED: " + error;
                        editorFiles.NewDraft();
                    }
                    editorUi.tab = locus::app::EditorTab::Set;
                }
            }
        } else if (state.screen == Screen::Play) {
            const float nextSpeed = locus::app::AdjustBaseSpeed(
                activeSkin.baseSpeedPxPerSecond, input.baseSpeedDelta);
            const float nextPreview = locus::app::AdjustPreviewTimeMs(
                activeSkin.lookaheadMs, input.previewTimeDelta);
            const bool speedChanged = nextSpeed != activeSkin.baseSpeedPxPerSecond;
            const bool previewChanged = nextPreview != activeSkin.lookaheadMs;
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
            if (playActions.HandleControls(input, now)) {
                presentation.OnSeek();
                hitSounds.Stop();
            }
        }
        if (state.screen == Screen::Listen)
            listener.Update(loadedNewSong, input.restartPressed,
                            input.startPressed, input.pausePressed, now);
        if (state.screen == Screen::Editor) {
            editorSession.UpdateWaveform();
            editorSession.UpdatePreview(now);
            editorMetronome.Play(editorSession.UpdateMetronome(now),settings.metronomeVolume);
        }
        if (state.screen == Screen::Play) {
            const bool alreadyCompleted = sessionCompleted;
            if (input.pausePressed || input.restartPressed) hitSounds.Stop();
            playActions.Update(input, now);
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
                historicalResult=true;
                displayedResultBackgroundPath=playedBackgroundPath;
                gameSession.Stop(customChart);
                gameSession.ClearReplay();
            } else if(!alreadyCompleted&&sessionCompleted&&onlineRun) {
                // The complete live trace moves to the account worker. The
                // owner and attempt come from the taken lease, never from
                // the account currently signed in when the song ends.
                auto trace=judge.TakeCompletedReplay();
                onlineCaptureFailed=!trace||judge.Failed()||gameSession.VariablePracticeRate()||
                    !onlineAccount->CaptureOnlineReplay(*onlineRun,std::move(*trace),judge.ScorableCount());
                if(onlineCaptureFailed)std::cerr<<"ONLINE_REPLAY_CAPTURE_FAILED\n";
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
                if (!completion.editorTest && !completion.launchedFromEditor &&
                    !completion.spectator && !completion.variablePracticeRate &&
                    completion.key.songSetId!="builtin-demo" && !judge.Failed()) {
                    try {
                        completion.performanceDifficulty=locus::core::CalculatePerformanceDifficulty(
                            activeChart,scoredTransport.offsetSeconds,
                            static_cast<int>(std::lround(scoredTransport.practiceSpeed*100.0)),
                            judge.Mods(),judge.ModSeed());
                        if (completion.performanceDifficulty &&
                            completion.performanceDifficulty->keyPresses!=completion.scorableCount)
                            completion.performanceDifficulty.reset();
                    } catch (const std::exception& e) {
                        std::cerr<<"PERFORMANCE_UNAVAILABLE "<<e.what()<<'\n';
                    }
                }
                locus::app::RunResult record;
                std::string error;
                if (locus::app::CaptureCompletedRun(
                        resultsStore, completion, record, error)) {
                    if (!record.hasReplay) {
                        libraryUi.notice = "RESULT SAVED / REPLAY NOT AVAILABLE";
                        std::cerr << libraryUi.notice << '\n';
                    }
                    playerSummary.Invalidate();
                    displayedResult = record;
                    displayedResultBackgroundPath = playedBackgroundPath;
                    historicalResult = false;
                    libraryUi.resultKey = {}; // Reload history on return.
                } else if (!error.empty()) {
                    libraryUi.notice = "RESULT NOT SAVED: " + error;
                    std::cerr << libraryUi.notice << '\n';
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
        const double renderNow = MonotonicSeconds();
        if (state.screen != previousScreen)
            screenFade.Begin(previousScreen, state.screen, renderNow);
        const auto fadeFrame = screenFade.Frame(renderNow);
        // Input and music have already switched. Only the picture holds its
        // outgoing screen for 65ms; Play itself is never delayed.
        AppState visibleState = state;
        if (!state.quitConfirmation)
            visibleState.screen = fadeFrame.visibleScreen;
        // Do not sample the scored audio stream during ordinary editing or
        // menus: the editor is about to sample that SAME transport once for
        // its synchronized preview and ruler.
        const bool showGameplay = state.screen == Screen::Play ||
            state.screen == Screen::Results ||
            visibleState.screen == Screen::Play ||
            visibleState.screen == Screen::Results;
        const auto transportView = showGameplay
            ? playActions.Transport(renderNow)
            : locus::app::PlayTransportView{};
        GameplayView gameplay = presentation.Prepare(
            {judge.EffectiveChart(), judge, gameSession.Flash(), chartTitle,
             transportView.songSeconds, transportView.offsetSeconds,
             transportView.paused, sessionCompleted, customChart,
             transportView.practiceSpeed, transportView.status,
             settings.hitFlash, settings, activeSkin},
            state.screen == Screen::Play,
            state.quitConfirmation || state.levelExitConfirmation, renderNow);
        gameplay.watchingReplay=gameSession.IsReplay();
        gameplay.spectator=state.screen==Screen::Play && gameSession.IsSpectator();
        if (gameplay.spectator) {
            gameplay.spectatorSeconds=playActions.TimelineSeconds(renderNow);
            gameplay.spectatorDuration=playActions.TimelineDuration();
        }
        // The editor and COMPARE pane routes all see the same one clock
        // snapshot; no transport sampling happens inside drawing methods.
        locus::app::EditorRenderClock editorClock;
        if (visibleState.screen == Screen::Editor) {
            const auto audioFrame = chartPlayback.Snapshot(renderNow);
            editorClock.playing = audioFrame.playing;
            editorClock.paused = audioFrame.paused;
            editorClock.practiceRate = audioFrame.practiceRate;
            const bool preservedFocusTime =
                std::isfinite(editorUi.focusSongSeconds);
            editorClock.songSeconds = audioFrame.playing
                ? audioFrame.visualSeconds
                : preservedFocusTime ? editorUi.focusSongSeconds
                    : editor.AudioSecondsAtBeat(editor.SelectedBeat());
            // A focus click never seeks. Keep the exact shared millisecond
            // even while stopped; the newly focused chart's authored cursor
            // is only a nearest-tick projection for note editing.
            editorClock.tick = audioFrame.playing || preservedFocusTime
                ? locus::core::TempoBeatAtSeconds(
                    editor.Data().route, editor.Data().offsetSeconds,
                    editorClock.songSeconds) * editor.Data().route.ticksPerBeat
                : static_cast<double>(editor.SelectedBeat());
        }
        const locus::app::EditorSetView emptyEditorSetView;
        const auto& editorSetView=visibleState.screen==Screen::Editor
            ? editorSet.FrameView():emptyEditorSetView;
#ifdef LOCUS_WITH_RMLUI
        if (visibleState.screen == Screen::Editor && nativeMenu.EditorAvailable()) {
            nativeMenu.SyncEditor(editorUi, editor.Data().title, editor.Dirty(),
                editorClock.practiceRate,
                editorClock.playing && !editorClock.paused,
                std::llround(editorClock.songSeconds*1000.0),
                editor, settings, editorSetView);
        }
#endif
        if (visibleState.screen == Screen::Editor &&
            editorChartPath != comparisonCacheChartPath) {
            editorComparison.Reset();
            comparisonCacheChartPath = editorChartPath;
        }
        const auto comparisonFrame = visibleState.screen == Screen::Editor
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
        if (visibleState.screen == Screen::SongSelect) {
            if (libraryUi.selectedSong > 0 &&
                libraryUi.selectedSong <= static_cast<int>(library.Songs().size()))
                artPath = library.Songs()[static_cast<std::size_t>(
                    libraryUi.selectedSong - 1)].backgroundImage;
        } else if (visibleState.screen == Screen::Editor) {
            artPath = editorSetView.backgroundPath;
        } else if (visibleState.screen == Screen::Results) {
            // Saved results must show THEIR song's artwork, even if the
            // current scored transport is the built-in demo or another song.
            artPath = historicalResult ? displayedResultBackgroundPath
                                       : playedBackgroundPath;
        } else if (visibleState.screen == Screen::Play && customChart) {
            artPath = playedBackgroundPath;
        }
        std::string imageError;
        if (!songBackground.Sync(artPath, imageError) && !imageError.empty()) {
            const std::string notice = "BACKGROUND FAILED: " + imageError;
            if (state.screen == Screen::Editor) {
                editorUi.feedback = notice;
                editorUi.feedbackError = true;
            } else {
                libraryUi.notice = notice;
            }
        }
#ifdef LOCUS_WITH_RMLUI
        if (visibleState.screen != Screen::SongSelect &&
            visibleState.screen != Screen::Home &&
            visibleState.screen != Screen::Profile &&
            visibleState.screen != Screen::Online &&
            visibleState.screen != Screen::Settings &&
            visibleState.screen != Screen::Editor &&
            visibleState.screen != Screen::Results &&
            visibleState.screen != Screen::Skin) nativeMenu.Hide();
#endif
#ifdef LOCUS_WITH_RMLUI
        auto activeConfirmation = globalConfirmation();
        if (!activeConfirmation.visible && state.screen == Screen::Editor)
            activeConfirmation = locus::app::EditorConfirmationView(editorSet.Pending(),
                editorDiscard.Pending(), !editorFiles.PendingClose().empty(), editorStatus);
        nativeMenu.SyncConfirmation(activeConfirmation);
#endif
        // Cursor ownership follows the live interaction state, not a
        // transient fade frame. Hide without locking or warping the mouse.
        const bool hidePointer = locus::app::HideGameplayCursor(
            state, gameplay.paused, IsWindowFocused()) && !gameplay.spectator;
        if (hidePointer != IsCursorHidden()) {
            if (hidePointer) HideCursor();
            else ShowCursor();
        }
        RenderFrame(visibleState, debugScreens, uiFont.value, demo,
                    gameplay, ribbonWorkspace, localSong, editor, editorUi, editorClock,
                    editorStatus, editorDiscard.Pending(),
                    editorSetView, comparisonFrame, editorSet.Pending(),
                    editorFiles.PendingClose(), editorFiles.AnyDirty(),
                    musicError, renderNow,
                    library, homeUi, homeBrand, libraryUi, settings, settingsUi,
                    draftSkin, skinUi, menuStatus,
                    state.quitConfirmation ? 0.0f : fadeFrame.opacity,
                    &songBackground,
                    displayedResult ? &*displayedResult : nullptr,
                    historicalResult
#ifdef LOCUS_WITH_RMLUI
                    , &nativeMenu
#endif
                    );
    }

    if(onlineRun) {
        gameSession.Stop(true);localSong.Shutdown();songBackground.Shutdown();
        onlineAccount->ReturnOnlineLaunch(onlineRun);
    }
    onlineAccount.reset(); // Cancel and join before destroying the UI/window.
    playerSummary.CancelAndJoin();
    historyReader.CancelAndJoin(); // Both readers finish before teardown.
    libraryRefresh.CancelAndJoin(); // No worker survives application teardown.
    persistHotkeySkin(); // Flush pending adjustments on exit.
    // Both borrowed streams must unload BEFORE closing the shared device.
    chartPlayback.Stop();
    menuMusic.Shutdown();
#ifdef LOCUS_WITH_RMLUI
    nativeMenu.Shutdown(); // Rml glyph textures before raylib context.
#endif
    songBackground.Shutdown(); // GPU texture before CloseWindow.
    homeBrand.Unload();
    localSong.Shutdown();
    transport.Shutdown();
    previewHitSounds.Clear();
    hitSounds.Clear();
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
