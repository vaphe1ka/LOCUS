#include "app/library_playback.h"
#include "app/chart_playability.h"
#include "app/menu_music_preview.h"
#include "app/skin_preview_session.h"
#include "app/online_revision.h"
#include "app/song_archive.h"

#include "app/chart_playback.h"
#include "app/demo_transport.h"
#include "app/game_session.h"
#include "app/local_music.h"
#include "app/pitch_preserving_stream.h"
#include "app/run_results.h"
#include "song_fixture.h"
#include "app/chart_file.h"
#include "app/song_set_storage.h"
#include "app/song_timing.h"
#include "core/chart_revision.h"
#include "core/judgement.h"
#include "core/route.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>

using namespace locus;

namespace {
class FakeStream final : public app::MusicOutputStream {
public:
    FakeStream(double duration,float& pitch):duration_(duration),pitch_(pitch){}
    double DurationSeconds() const override { return duration_; }
    double PlayedSeconds() const override { return 0; }
    bool Playing() const override { return false; }
    void SetVolume(float) override {}
    void SetPitch(float pitch) override { pitch_=pitch; }
    void Play() override {}
    void Seek(float) override {}
    void Pause() override {}
    void Resume() override {}
    void Stop() override {}
    void Update() override {}
private:
    double duration_;
    float& pitch_;
};
class FakeBackend final : public app::MusicOutputBackend {
public:
    double duration=3;
    bool fail=false;
    float pitch=1.0f;
    bool Ready() const override { return true; }
    std::unique_ptr<app::MusicOutputStream> Open(const char*,const std::uint8_t*,int) override {
        if(fail) return {};
        return std::make_unique<FakeStream>(duration,pitch);
    }
};
// Playback-aware fake for the SKINS transport. Unlike the decoder-failure
// fixture above it remains playing until the caller pauses/stops it.
class PreviewStream final : public app::MusicOutputStream {
public:
    double DurationSeconds() const override { return 3.0; }
    double PlayedSeconds() const override { return position_; }
    bool Playing() const override { return playing_; }
    void SetVolume(float) override {}
    void SetPitch(float) override {}
    void Play() override { playing_=true; }
    void Seek(float value) override { position_=value; }
    void Pause() override { playing_=false; }
    void Resume() override { playing_=true; }
    void Stop() override { playing_=false;position_=0.0; }
    void Update() override {}
private:
    bool playing_=false;
    double position_=0.0;
};
class PreviewBackend final : public app::MusicOutputBackend {
public:
    bool Ready() const override { return true; }
    std::unique_ptr<app::MusicOutputStream> Open(const char*,const std::uint8_t*,int) override {
        return std::make_unique<PreviewStream>();
    }
};
bool Check(bool condition, const char* message) {
    if (!condition) std::cerr << "LIBRARY_PLAYBACK_FAIL " << message << '\n';
    return condition;
}
}

int main() {
    bool ok = true;
    {
        core::Chart route;
        route.turns={{2,core::Heading::Up}};
        std::string error;
        ok &= Check(app::ValidatePlayableRoute(route,error),"valid route accepted");
        ok &= Check(app::ValidatePlayableRoute(route,error,core::ModBit(core::PlayMod::Mirror)),"mirror preserves valid heading transitions");
        ok &= Check(!app::ValidatePlayableRoute(route,error,core::ModBit(core::PlayMod::Random),6) &&
            error.find("RANDOM MOD")!=std::string::npos,"random seed that reverses a valid route is rejected");
        route.turns.front().direction=core::Heading::Left;
        ok &= Check(!app::ValidatePlayableRoute(route,error) && error.find("180-DEGREE")!=std::string::npos,
            "legacy route is unplayable even without mods");
    }
    app::LibraryChart incomplete;
    incomplete.audioFile = L"song/song.wav";
    core::LoadedChart untouched;
    untouched.title = "UNCHANGED";
    std::string badError;
    ok &= Check(!app::PrepareLibraryDifficulty(incomplete, 30.0,
                                               untouched, badError) &&
                untouched.title == "UNCHANGED" && !badError.empty(),
                "unpublished metadata cannot be prepared as a playable chart");
    // Actual compact indexed fixture; invalid WAV bytes are intentional
    // to exercise transactional failure without a physical audio device.
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/("locus-playback-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(root,ec);
    if (ec) return 1;
    struct Cleanup { fs::path root; ~Cleanup() { std::error_code e; fs::remove_all(root,e); } } cleanup{root};
    // CPU PCM preparation must not require a physical output device.
    const auto pcmFile=root/"pitch-fixture.wav";
    ok &= Check(test::WriteSilentWav(pcmFile),"PCM fixture");
    auto encoded=app::ReadEncodedMusic(pcmFile.wstring(),badError);
    auto pcm=encoded?app::PreparePitchAudio(encoded,badError):nullptr;
    ok &= Check(pcm && pcm->source==encoded && pcm->decoder &&
                pcm->decoder->SampleRate()>0 && pcm->decoder->Channels()<=2,
                "CPU pitch preparation retains encoded bytes and a seekable decoder");
    if (pcm) {
        std::vector<float> samples(256*pcm->decoder->Channels());
        ok &= Check(pcm->decoder->SeekFrame(pcm->decoder->SampleRate()) &&
                    pcm->decoder->ReadFrames(samples.data(),256)==256 &&
                    pcm->decoder->SeekFrame(0) &&
                    pcm->decoder->ReadFrames(samples.data(),256)==256,
                    "bounded streaming decoder supports forward/backward seek");
    }
    ok &= Check(!app::PreparePitchAudio({},badError) && !badError.empty(),
                "invalid pitch source fails before creating a stream");
    fs::remove(pcmFile,ec);
    if (ec) return 1;
    // Exercise the same-handle streaming comparison across several chunks,
    // including the changed final chunk and verified prefix reconstruction.
    {
        const auto file=root/"encoded-fixture.wav";
        std::string bytes(150000,'a');
        { std::ofstream out(file,std::ios::binary); out.write(bytes.data(),bytes.size()); }
        const auto prior=app::ReadEncodedMusic(file.wstring(),badError);
        ok &= Check(prior && app::ReadEncodedMusic(file.wstring(),badError,nullptr,prior)==prior,
                    "unchanged multi-chunk source retains exact allocation");
        bytes.back()='z';
        { std::ofstream out(file,std::ios::binary|std::ios::trunc); out.write(bytes.data(),bytes.size()); }
        const auto changed=app::ReadEncodedMusic(file.wstring(),badError,nullptr,prior);
        ok &= Check(changed && changed!=prior &&
            std::string(changed->bytes.begin(),changed->bytes.end())==bytes,
            "changed final chunk preserves exact verified prefix");
        std::atomic<bool> stop{true};
        ok &= Check(!app::ReadEncodedMusic(file.wstring(),badError,&stop,changed),
                    "retained source does not bypass cancellation");
        fs::remove(file,ec);
        if (ec) return 1;
    }
    const auto audio=root/"song.wav";
    { std::ofstream out(audio,std::ios::binary); out<<"invalid wav"; }
    const auto chartPath=root/"easy.locus.json";
    { std::ofstream out(chartPath,std::ios::binary);
      out<<R"({"formatVersion":4,"difficultyId":"0123456789abcdef0123456789abcdef","title":"Selected difficulty","audioPath":"song.wav","bpm":120,"offsetMs":0,"tempoMap":[{"timeMs":0,"bpm":120}],"ticksPerBeat":1,"snapDivision":1,"grid":{"width":8,"height":8},"start":{"x":3,"y":3,"heading":"r"},"previewLeadBeats":4,"turns":[{"timeMs":1000,"heading":"u"}]})";
    }
    app::SongSetManifest manifest;
    manifest.id="playback-fixture";
    manifest.title="Song";
    manifest.audioFile="song.wav";
    manifest.bpm=120.0;
    manifest.offsetMs=0;
    manifest.tempoMap={{0,120.0}};
    std::string error;
    if (!Check(app::WriteNewSongSetManifest(root/"set.locus.json",manifest,error),
               "fixture manifest saved")) return 1;
    app::LibraryChart difficulty;
    difficulty.file=chartPath;
    difficulty.songSetId=manifest.id;
    core::LoadedChart authored;
    std::wstring resolvedAudio;
    if (!Check(app::OpenChartWithAudioPath(chartPath.wstring(),authored,resolvedAudio,error,
                    nullptr,&difficulty.indexedContentFingerprint) &&
               app::ApplySongTiming(authored,manifest.tempoMap,error),
               "fixture file verified")) return 1;
    difficulty.audioFile=fs::path(resolvedAudio);
    difficulty.indexedFingerprintValid=true;
    difficulty.RefreshMetadata(authored);
    difficulty.gameplayRevision=core::ChartGameplayRevision(authored);

    core::LoadedChart prepared;
    prepared.title = "UNCHANGED";
    ok &= Check(app::PrepareLibraryDifficulty(difficulty, 30.0, prepared, error) &&
                error.empty() && prepared.title == "Selected difficulty" &&
                prepared.route.lengthBeats >= 32,
                "valid difficulty prepares independently of the audio device");

    {
        PreviewBackend backend;
        app::LocalMusic original(backend);
        auto bytes=app::ReadEncodedMusic(audio.wstring(),error);
        core::LoadedChart selected;
        const bool available=bytes && original.LoadPrepared(audio.wstring(),bytes) &&
            app::PrepareLibraryDifficulty(difficulty,original.DurationSeconds(),selected,error);
        ok &= Check(available,"skin preview has a selected chart and independent audio fixture");
        if (available) {
            auto demo=core::MakeDemoChart();
            app::SkinPreviewSession preview(demo,backend);
            app::SkinPreviewUi ui;
            app::Skin skin;
            app::GameSettings settings;
            preview.RememberLaunch(&difficulty,selected.route,true,selected.offsetSeconds,
                original,audio.wstring(),selected.title,root/"background.png");
            preview.Open(&difficulty,ui,10.0);
            preview.Update(ui,skin,settings,10.0,false,true);
            ok &= Check(ui.available && preview.View() &&
                preview.View()->timedRoute && preview.View()->routePreview &&
                preview.View()->title==selected.title && preview.Background()==root/"background.png" &&
                std::abs(ui.duration-3.0)<1e-8,
                "SKINS autoplays the selected real chart using the shared presentation");
            ui.toggleRequested=true;
            preview.Update(ui,skin,settings,10.1,false,true);
            const double pausedAt=ui.seconds;
            preview.Update(ui,skin,settings,10.4,false,true);
            ok &= Check(ui.paused && std::abs(ui.seconds-pausedAt)<1e-8,
                "skin preview pause freezes song time");
            ui.dragging=true;
            ui.dragFraction=0.5;
            preview.Update(ui,skin,settings,10.5,false,true);
            ok &= Check(preview.View() && std::abs(preview.View()->songSeconds-1.5)<1e-8 &&
                preview.Hud().combo==1 && std::abs(ui.seconds-pausedAt)<1e-8,
                "scrub moves the displayed route and combo without seeking the paused audio");
            ui.dragging=false;
            ui.seekFraction=0.5;
            ok &= Check(std::abs(ui.Fraction()-0.5)<1e-8 &&
                std::abs(ui.DisplaySeconds()-1.5)<1e-8 &&
                std::abs(ui.seconds-pausedAt)<1e-8,
                "queued seek retains displayed position before transport update");
            preview.Update(ui,skin,settings,10.6,false,true);
            ok &= Check(ui.paused && !ui.seekFraction &&
                std::abs(ui.seconds-1.5)<1e-6 &&
                std::abs(ui.DisplaySeconds()-1.5)<1e-6 &&
                std::abs(ui.Fraction()-0.5)<1e-6,
                "committing scrub seeks independent audio without cursor rollback and preserves pause");
            preview.ReleaseOutput(10.7);
            ok &= Check(preview.RestoreOutput(10.8),"skin preview recreates its own audio output");
            preview.Update(ui,skin,settings,10.8,false,true);
            ok &= Check(ui.paused && std::abs(ui.seconds-1.5)<1e-6,
                "audio device recovery preserves preview position");
            ui.toggleRequested=true;
            preview.Update(ui,skin,settings,11.0,false,true);
            preview.Update(ui,skin,settings,11.2,false,true);
            ok &= Check(!ui.paused && ui.seconds>1.6,
                "preview resumes from selected position");
            preview.Close(ui);
            ok &= Check(!ui.available && !preview.View() && original.Ready() &&
                !original.Playing() && original.EncodedSource()==bytes,
                "leaving SKINS releases only its own stream");
        }
    }

    const std::string previousTitle = prepared.title;
    ok &= Check(!app::PrepareLibraryDifficulty(difficulty, 0.0, prepared, error) &&
                !error.empty() && prepared.title == previousTitle,
                "invalid duration cannot partly replace prepared chart");

    ok &= Check(!app::PrepareLibraryDifficulty(difficulty, 0.5, prepared, error) &&
                prepared.title == previousTitle && !error.empty(),
                "events outside actual song duration are rejected without mutation");

    app::LibraryChart missingAudio = difficulty;
    missingAudio.audioFile.clear();
    ok &= Check(!app::PrepareLibraryDifficulty(
                    missingAudio, 30.0, prepared, error) &&
                prepared.title == previousTitle && !error.empty(),
                "difficulty with no audio file cannot be published");

    ok &= Check(app::RequiresLibraryAudioLoad(difficulty, L"another.wav", true) &&
                app::RequiresLibraryAudioLoad(
                    difficulty, difficulty.audioFile.wstring(), false) &&
                !app::RequiresLibraryAudioLoad(
                    difficulty, difficulty.audioFile.wstring(), true),
                "decoded audio reuse is keyed to the selected Song Set audio");

    // The CTest runner deliberately does not create a physical audio device.
    // Decode failure must preserve previous game/editor session state.
    core::Chart activeChart = core::MakeDemoChart();
    const auto originalTurns = activeChart.turns.size();
    core::TurnJudge judge(activeChart);
    app::DemoTransport demo;
    app::LocalMusic song;
    app::ChartPlayback playback(song);
    const auto initialClock = playback.Snapshot(2.0);
    ok &= Check(!initialClock.playing && !initialClock.paused &&
                !initialClock.finished &&
                initialClock.judgeSeconds == initialClock.visualSeconds &&
                initialClock.practiceRate == 1.0,
                "stopped audio exposes one coherent judge/visual clock sample");
    playback.SetSpeed(0.5, 2.0);
    const auto slowerClock = playback.Snapshot(2.1);
    ok &= Check(!slowerClock.playing && slowerClock.practiceRate == 0.5 &&
                slowerClock.judgeSeconds == slowerClock.visualSeconds,
                "stopped slow transport has no phantom visual smoothing");
    playback.SetSpeed(1.0, 2.2);
    app::GameSession session(activeChart, judge, demo, playback);
    std::wstring loadedAudioPath = L"old-audio.wav";
    std::string chartTitle = "OLD CHART";
    bool customChart = false;
    session.SetTestOrigin({2.5, 5});
    const app::LibraryPlaybackContext context{
        song, loadedAudioPath, activeChart, chartTitle,
        playback, judge, session, customChart
    };
    ok &= Check(!app::ActivateLibraryDifficulty(
                    difficulty, context, 1.0, error) &&
                !error.empty() &&
                chartTitle == "OLD CHART" &&
                loadedAudioPath == L"old-audio.wav" &&
                activeChart.turns.size() == originalTurns &&
                !customChart && session.IsEditorTest() && !song.Ready(),
                "failed audio load preserves chart, playback and TEST origin");

    ok &= Check(!app::ActivateLibraryDifficulty(
                    missingAudio, context, 2.0, error) &&
                !error.empty() && chartTitle == "OLD CHART" &&
                loadedAudioPath == L"old-audio.wav" &&
                !customChart && session.IsEditorTest(),
                "missing revision cannot mutate current session");

    // Build an actual immutable online lease; the fake decoder isolates
    // duration parity and transaction semantics from the Windows device.
    app::PackageRevisionContent contents;
    app::ContentDigest archiveDigest;
    const auto archive=root/"online.locuspack";
    if(!Check(app::DescribePackageRevision(root,contents,error)&&
        app::ExportSongSetArchive(root,{chartPath},archive,error)&&
        app::HashContentFile(archive,app::kMaxPackageBytes,archiveDigest,error),"online fixture")) {
        std::cerr<<error<<'\n';return 1;
    }
    const auto& digest=contents.difficulties.at(authored.difficultyId);
    app::online::Revision revision{
        "10000000-0000-0000-0000-000000000001","20000000-0000-0000-0000-000000000001",
        "30000000-0000-0000-0000-000000000001","40000000-0000-0000-0000-000000000001",
        authored.difficultyId,digest.gameplaySha256,contents.manifest.sha256,digest.file.sha256,
        contents.audio.sha256,{archiveDigest.bytes,archiveDigest.sha256},3000,core::kChartDifficultyVersion};
    std::unique_ptr<app::online::PreparedRevision> lease;
    if(!Check(app::online::InstallRevision(root/"online",revision,archive,error,nullptr,&lease)&&lease,
        "prepared online lease")){std::cerr<<error<<'\n';return 1;}
    FakeBackend backend;
    app::LocalMusic onlineSong(backend);
    app::ChartPlayback onlinePlayback(onlineSong);
    core::Chart onlineActive=core::MakeDemoChart();
    core::TurnJudge onlineJudge(onlineActive);
    app::GameSession onlineSession(onlineActive,onlineJudge,demo,onlinePlayback);
    std::wstring onlinePath=audio.wstring();
    std::string onlineTitle="previous";
    bool onlineCustom=false;
    ok &= Check(onlineSong.LoadFromFile(onlinePath),"previous decoder");
    const auto previousRevision=onlineSong.SourceRevision();
    const auto previousSource=onlineSong.EncodedSource();
    ok &= Check(previousSource && !previousSource->bytes.empty() && previousSource->format==".wav" &&
        onlineSong.EncodedSource()==previousSource,"immutable source snapshot is shared");
    onlineSession.SetTestOrigin({0.0,0});
    const app::LibraryPlaybackContext onlineContext{
        onlineSong,onlinePath,onlineActive,onlineTitle,onlinePlayback,onlineJudge,onlineSession,onlineCustom};
    {
        const auto origin=app::online::StoreForOrigin(root,"https://library.example");
        ok &= Check(origin&&app::online::InstallRevision(*origin,revision,archive,error),
            "downloaded library fixture");
        app::SongLibrary downloaded(root/"Songs",root);
        ok &= Check(downloaded.Refresh(error,nullptr,true)&&downloaded.Songs().size()==1&&
            downloaded.ChartCount()==1,"downloaded snapshot visible in normal library");
        if(downloaded.Songs().size()!=1||downloaded.Songs().front().charts.size()!=1)return 1;
        const auto& row=downloaded.Songs().front();
        const auto& selected=row.charts.front();
        int si=-1,di=-1;
        ok &= Check(row.installed&&!row.managed&&selected.installed&&selected.file.empty()&&
            selected.audioFile.empty()&&selected.HasPayload()&&
            !downloaded.FindChart({},si,di)&&downloaded.FindChartById(row.id,selected.metadata.difficultyId,si,di),
            "downloaded snapshot uses typed identity, not mutable Songs file");
        core::LoadedChart payload;
        ok &= Check(selected.CopyPayload(payload,error)&&payload.title==authored.title,
            "downloaded chart materializes from verified archive");
        {
            FakeBackend previewBackend;
            app::MenuMusicPreview preview(previewBackend);
            double now=0;
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(!preview.HasActiveMusic()&&std::chrono::steady_clock::now()<deadline){
                if(!preview.Select(&row,&selected,now,error))break;
                preview.Update(now,1.0f);now+=0.02;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            ok &= Check(preview.HasActiveMusic(),"downloaded preview uses verified archive");
            preview.Pause(now);
            preview.Resume(now+1);
            ok &= Check(preview.Select(&row,&selected,now+1,error),"downloaded preview resumes");
            preview.Shutdown();
        }
        app::AsyncLibraryPlay loader;
        FakeBackend offlineBackend;
        app::LocalMusic offlineSong(offlineBackend);
        app::ChartPlayback clock(offlineSong);
        core::Chart active=core::MakeDemoChart();
        core::TurnJudge localJudge(active);
        app::GameSession offlineSession(active,localJudge,demo,clock);
        std::wstring path;
        std::string title="previous";
        bool custom=false;
        const app::LibraryPlaybackContext ctx{offlineSong,path,active,title,clock,localJudge,offlineSession,custom};
        ok &= Check(loader.Request(selected,downloaded.Revision(),ctx,error),"offline downloaded launch queued");
        auto state=app::AsyncLibraryPlay::State::Pending;
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(state==app::AsyncLibraryPlay::State::Pending&&std::chrono::steady_clock::now()<until){
            state=loader.Poll(&selected,downloaded.Revision(),ctx,0.0,error);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ok &= Check(state==app::AsyncLibraryPlay::State::Activated&&custom&&title==authored.title&&
            offlineSong.Ready()&&active.turns.size()==authored.route.turns.size(),
            "downloaded difficulty starts offline through ordinary worker");
        if(state!=app::AsyncLibraryPlay::State::Activated)std::cerr<<error<<'\n';
        offlineSong.Shutdown();
    }
    // Local launch tests have their own transport and exact indexed path;
    // never mutate the baseline for the independent online transaction.
    {
        FakeBackend localBackend;
        app::LocalMusic local(localBackend);
        app::ChartPlayback clock(local);
        core::Chart active=core::MakeDemoChart();
        core::TurnJudge localJudge(active);
        app::GameSession session(active,localJudge,demo,clock);
        std::wstring path=difficulty.audioFile.wstring();
        std::string title="previous";
        bool custom=false;
        const app::LibraryPlaybackContext ctx{local,path,active,title,clock,localJudge,session,custom};
        ok &= Check(local.LoadFromFile(path),"local decoder fixture");
        const auto source=local.EncodedSource();
        const auto revision=local.SourceRevision();
        app::AsyncLibraryPlay loader;
        ok &= Check(loader.Request(difficulty,1,ctx,error) &&
            loader.Poll(&difficulty,1,ctx,0.0,error)==app::AsyncLibraryPlay::State::Pending,
            "launch stages disk work without replacing the live chart");
        loader.Cancel();
        ok &= Check(loader.Poll(nullptr,1,ctx,0.0,error)==app::AsyncLibraryPlay::State::Idle &&
            title=="previous","cancel does not commit a prepared launch");
        ok &= Check(loader.Request(difficulty,2,ctx,error),"latest request accepted");
        auto state=app::AsyncLibraryPlay::State::Pending;
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while (state==app::AsyncLibraryPlay::State::Pending &&
               std::chrono::steady_clock::now()<until) {
            state=loader.Poll(&difficulty,2,ctx,0.0,error);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ok &= Check(state==app::AsyncLibraryPlay::State::Activated &&
            title=="Selected difficulty" && custom && local.EncodedSource()==source &&
            local.SourceRevision()==revision,
            "latest prepared chart commits using the already decoded audio");
        if (state!=app::AsyncLibraryPlay::State::Activated) std::cerr<<error<<'\n';
        // Replacing audio in place must not silently reuse the old decoder,
        // even when the file size and timestamp are unchanged.
        const auto audioStamp=fs::last_write_time(audio,ec);
        { std::ofstream out(audio,std::ios::binary|std::ios::trunc); out<<"changed wav"; }
        fs::last_write_time(audio,audioStamp,ec);
        ok &= Check(!ec && loader.Request(difficulty,3,ctx,error),
                    "same-path audio replacement fixture");
        state=app::AsyncLibraryPlay::State::Pending;
        const auto replacementUntil=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while (state==app::AsyncLibraryPlay::State::Pending &&
               std::chrono::steady_clock::now()<replacementUntil) {
            state=loader.Poll(&difficulty,3,ctx,0.0,error);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto replacementSource=local.EncodedSource();
        ok &= Check(state==app::AsyncLibraryPlay::State::Activated &&
            replacementSource && replacementSource!=source &&
            replacementSource->bytes.size()==source->bytes.size() &&
            replacementSource->bytes!=source->bytes && local.SourceRevision()!=revision,
            "changed audio bytes force decoder replacement on the same path");
        fs::remove(audio,ec);
        ok &= Check(!ec && !app::ActivateLibraryDifficulty(difficulty,ctx,0.0,error) &&
            local.EncodedSource()==replacementSource && !error.empty(),
            "missing audio fails without replacing the current decoder");
        { std::ofstream out(audio,std::ios::binary); out<<"invalid wav"; }
        fs::last_write_time(audio,audioStamp,ec);
        ok &= Check(!ec,"restore original fixture");
        ok &= Check(loader.Request(difficulty,4,ctx,error,false,10) &&
            loader.Poll(&difficulty,4,ctx,0.0,error,10)==app::AsyncLibraryPlay::State::Pending &&
            loader.Poll(&difficulty,4,ctx,0.0,error,11)==app::AsyncLibraryPlay::State::Idle,
            "disk mutation cancels a launch even before catalog revision advances");

        // Saved replay uses the same worker and validates against the
        // authored chart before the owner can adopt a new decoder.
        app::RunResultsStore results(root/"results","abcdef0123456789abcdef0123456789");
        core::TurnJudge recorded(authored.route);
        recorded.SetOffsetSeconds(authored.offsetSeconds);
        recorded.BeginReplayCapture();
        recorded.PressHeading(core::Heading::Up,1.0);
        const auto* trace=recorded.CompletedReplay();
        app::RunResult run;
        run.songSetId=difficulty.songSetId;
        run.difficultyId=authored.difficultyId;
        run.gameplayRevision=difficulty.gameplayRevision;
        run.songTitle=manifest.title;
        run.chartTitle=authored.title;
        run.grades=recorded.Counts();
        run.notesJudged=recorded.Counts().Resolved();
        run.statistics=recorded.Statistics();
        if (!Check(trace && results.Save(run,error,trace) && run.hasReplay,
                   "saved replay fixture")) return 1;
        const auto awaitReplay=[&](const app::RunResult& visible) {
            auto result=app::AsyncLibraryPlay::State::Pending;
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while (result==app::AsyncLibraryPlay::State::Pending &&
                   std::chrono::steady_clock::now()<deadline) {
                result=loader.Poll(&difficulty,5,ctx,0.0,error,11,&visible);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return result;
        };
        auto invalid=run;
        invalid.grades={0,1,0,0};
        invalid.accuracyPercent=invalid.grades.AccuracyPercent();
        invalid.statistics.reset();
        ok &= Check(loader.RequestReplay(&difficulty,core::MakeDemoChart(),results,invalid,5,ctx,error,false,11) &&
            awaitReplay(invalid)==app::AsyncLibraryPlay::State::Failed && !session.IsReplay(),
            "worker rejects replay with a mismatching stored score");
        ok &= Check(loader.RequestReplay(&difficulty,core::MakeDemoChart(),results,run,5,ctx,error,false,11) &&
            awaitReplay(run)==app::AsyncLibraryPlay::State::Activated && session.IsReplay(),
            "worker validates saved replay before activating its chart");
        session.ClearReplay();
        ok &= Check(loader.RequestReplay(&difficulty,core::MakeDemoChart(),results,run,5,ctx,error,false,11) &&
            loader.Poll(&difficulty,5,ctx,0.0,error,11,&run)==app::AsyncLibraryPlay::State::Pending &&
            loader.Poll(nullptr,5,ctx,0.0,error,11)==app::AsyncLibraryPlay::State::Idle &&
            !session.IsReplay(),"leaving results cancels replay activation");
    }
    auto preparedOnline=app::PrepareOnlineDifficulty(*lease,false,error);
    ok &= Check(preparedOnline && onlineSong.SourceRevision()==previousRevision && !onlineCustom,
        "online CPU preparation does not mutate live audio or chart");
    if (preparedOnline) {
        auto wrong=std::move(*preparedOnline);
        wrong.revisionId="another-revision";
        ok &= Check(!app::ActivatePreparedOnlineDifficulty(*lease,std::move(wrong),onlineContext,1.0,error) &&
            onlineSong.SourceRevision()==previousRevision && !onlineCustom,"mismatched online preparation cannot commit");
    }
    backend.duration=3.010;
    ok &= Check(!app::ActivateOnlineDifficulty(*lease,onlineContext,1.0,error)&&
        onlinePath==audio.wstring()&&onlineTitle=="previous"&&onlineSession.IsEditorTest()&&
        onlineSong.SourceRevision()==previousRevision&&!onlineCustom,"decoder mismatch preserves state");
    backend.duration=3;
    backend.fail=true;
    ok &= Check(!app::ActivateOnlineDifficulty(*lease,onlineContext,1.0,error)&&
        onlineSong.SourceRevision()==previousRevision&&!onlineCustom,"decoder failure preserves state");
    backend.fail=false;
    ok &= Check(app::ActivateOnlineDifficulty(*lease,onlineContext,1.0,error)&&onlineCustom&&
        onlinePath==lease->Audio().wstring()&&onlineTitle==lease->Chart().title&&
        onlineActive.lengthBeats==lease->Chart().route.lengthBeats&&!onlineSession.IsEditorTest()&&
        onlineSong.Ready()&&onlineSong.DurationSeconds()==3,"online activation commits exact revision");
    const auto nextSource=onlineSong.EncodedSource();
    ok &= Check(nextSource && nextSource!=previousSource && !previousSource->bytes.empty(),
        "old source retained across successful swap");
    core::PlayMods audioMods;
    audioMods.rateMod=core::RateMod::DoubleTime;
    audioMods.nightcore=true;
    onlineSession.SetMods(audioMods);
    onlineSession.SetGlobalOffsetMs(84);
    onlineSession.Start(true,10.0);
    onlineSession.SetGlobalOffsetMs(-17);
    ok &= Check(onlineSession.GlobalOffsetMs()==84,
                "changing output cannot shift an in-progress scoring clock");
    // Scored preroll can postpone physical stream startup. Seek directly
    // using the mode configured by the real GameSession.
    onlinePlayback.StartAtAudioSeconds(0.0,10.5);
    ok &= Check(onlineSong.RateMode()==app::MusicRateMode::FollowPitch &&
        std::abs(backend.pitch-1.25f)<0.001f,
        "NC uses resampling pitch at the unchanged fixed score rate");
    onlineSession.Restart(true,11.0);
    ok &= Check(onlineSession.GlobalOffsetMs()==-17,
                "retry snapshots the newly selected device offset");
    onlineSession.Stop(true);
    onlinePlayback.SetSpeed(.75,12.0,app::MusicRateMode::FollowPitch);
    onlinePlayback.StartAtAudioSeconds(0.0,12.0);
    ok &= Check(std::abs(backend.pitch-.75f)<.001f &&
        onlinePlayback.Speed()==.75,"DC follows slower playback pitch");
    onlinePlayback.Stop();
    onlinePlayback.SetSpeed(.75,13.0);
    ok &= Check(onlineSong.RateMode()==app::MusicRateMode::PreservePitch,
        "ordinary preview resets pitch mode even at identical rate");
    onlineSong.Shutdown();lease.reset();
    ok &= Check(!onlineSong.EncodedSource() && nextSource && !nextSource->bytes.empty(),
        "worker snapshot survives transport shutdown");

    if (!ok) return 1;
    std::cout << "LIBRARY_PLAYBACK_PASS validation=1 audio-reuse=1 failure-atomic=1\n";
    return 0;
}
