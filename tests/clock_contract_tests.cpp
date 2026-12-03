#include "app/chart_playback.h"
#include "app/game_session.h"
#include "app/demo_transport.h"
#include "app/sampled_song_time.h"
#include "app/global_offset_calibrator.h"
#include "app/local_music.h"
#include "app/play_intro_skip.h"
#include "core/tempo_map.h"
#include "core/judgement.h"
#include "song_fixture.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

namespace {
using namespace locus;
namespace fs = std::filesystem;

bool Check(bool good, const char* scenario) {
    if (!good) std::cerr << "CLOCK_CONTRACT_FAIL " << scenario << '\n';
    return good;
}
bool Close(double x, double y, double tolerance = 1e-7) {
    return std::abs(x - y) <= tolerance;
}
std::uint32_t ReadLe32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
        (static_cast<std::uint32_t>(p[1]) << 8) |
        (static_cast<std::uint32_t>(p[2]) << 16) |
        (static_cast<std::uint32_t>(p[3]) << 24);
}

// The ONLY replaced layer is hardware output/decoder. Production LocalMusic
// still validates the actual WAV from disk; ChartPlayback owns all song time.
class SilentStream final : public app::MusicOutputStream {
public:
    explicit SilentStream(double duration) : duration_(duration) {}
    double DurationSeconds() const override { return duration_; }
    double PlayedSeconds() const override { return position_; }
    bool Playing() const override { return started_ && !paused_; }
    void SetVolume(float) override {}
    void SetPitch(float) override {}
    void Play() override { started_ = true; paused_ = false; }
    void Seek(float seconds) override { position_ = seconds; }
    void Pause() override { paused_ = true; }
    void Resume() override { paused_ = false; }
    void Stop() override { started_ = false; paused_ = false; position_ = 0.0; }
    void Update() override {}
private:
    double duration_;
    double position_ = 0.0;
    bool started_ = false;
    bool paused_ = false;
};
class SilentOutput final : public app::MusicOutputBackend {
public:
    bool available=true;
    bool Ready() const override { return available; }
    bool SupportsPitchPreserving() const noexcept override { return false; }
    bool HasConsumedAudioCursor() const noexcept override { return false; }
    std::unique_ptr<app::MusicOutputStream> Open(
        const char* format, const std::uint8_t* data, int size) override {
        if (size < 44 || std::strcmp(format, ".wav") != 0 ||
            std::memcmp(data, "RIFF", 4) != 0 ||
            std::memcmp(data + 8, "WAVE", 4) != 0 ||
            ReadLe32(data + 28) == 0) return nullptr;
        return std::make_unique<SilentStream>(
            static_cast<double>(ReadLe32(data + 40)) /
            ReadLe32(data + 28));
    }
};
// Simulates a real output driver with a consumed cursor which can lag
// behind the mathematical wall-clock position while buffering audio.
struct CursorState { double position = 0.0; };
class CursorStream final : public app::MusicOutputStream {
public:
    explicit CursorStream(std::shared_ptr<CursorState> state)
        : state_(std::move(state)) {}
    double DurationSeconds() const override { return 4.0; }
    double PlayedSeconds() const override { return state_->position; }
    bool Playing() const override { return playing_ && !paused_; }
    void SetVolume(float) override {}
    void SetPitch(float) override {}
    void Play() override { playing_ = true; paused_ = false; }
    void Seek(float seconds) override { state_->position = seconds; }
    void Pause() override { paused_ = true; }
    void Resume() override { paused_ = false; }
    void Stop() override {
        playing_ = false;
        paused_ = false;
        state_->position = 0.0;
    }
    void Update() override {}
private:
    std::shared_ptr<CursorState> state_;
    bool playing_ = false;
    bool paused_ = false;
};
class CursorOutput final : public app::MusicOutputBackend {
public:
    std::shared_ptr<CursorState> state = std::make_shared<CursorState>();
    bool Ready() const override { return true; }
    bool SupportsPitchPreserving() const noexcept override { return false; }
    bool HasConsumedAudioCursor() const noexcept override { return true; }
    std::unique_ptr<app::MusicOutputStream> Open(
        const char* format, const std::uint8_t* bytes, int count) override {
        if (count < 44 || std::strcmp(format, ".wav") != 0 ||
            std::memcmp(bytes, "RIFF", 4) != 0) return {};
        return std::make_unique<CursorStream>(state);
    }
};

class MissingOutput final : public app::MusicOutputBackend {
public:
    bool Ready() const override { return false; }
    std::unique_ptr<app::MusicOutputStream> Open(
        const char*, const std::uint8_t*, int) override { return nullptr; }
};

struct TempSong {
    fs::path folder;
    fs::path wav;
    TempSong() {
        folder = fs::temp_directory_path() /
            ("locus-clock-contract-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(folder);
        wav = folder / "song.wav";
    }
    ~TempSong() {
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
};
} // namespace

int main() {
    bool ok = true;
    TempSong file;
    ok &= Check(test::WriteSilentWav(file.wav),
                "fixture is a real four-second PCM WAV");
    SilentOutput silentDevice;
    app::LocalMusic song(silentDevice);
    app::ChartPlayback play(song);
    ok &= Check(song.LoadFromFile(file.wav.wstring()) &&
                Close(song.DurationSeconds(), 4.0),
                "real LocalMusic loads a four-second song");

    // A disconnected output must keep the authored bytes, exact cursor
    // and rate across failed reopen attempts and a later reconnection.
    {
        app::LocalMusic reconnect(silentDevice);
        ok &= Check(reconnect.LoadFromFile(file.wav.wstring()),"recovery fixture loaded");
        auto source=reconnect.EncodedSource();
        const auto revision=reconnect.SourceRevision();
        reconnect.SetSpeed(0.5,10.0);
        reconnect.StartAt(10.0,1.0);
        reconnect.ReleaseOutput(11.0);
        silentDevice.available=false;
        ok &= Check(!reconnect.Ready() && reconnect.Paused() &&
            !reconnect.RestoreOutput(15.0) && reconnect.EncodedSource()==source &&
            reconnect.SourceRevision()==revision && Close(reconnect.SongSeconds(15.0),1.5),
            "device release preserves paused cursor and immutable source");
        reconnect.Resume(15.0);
        ok &= Check(reconnect.Paused(),"unavailable device cannot resume clock");
        silentDevice.available=true;
        ok &= Check(reconnect.RestoreOutput(20.0) && reconnect.Ready() &&
            reconnect.Paused() && Close(reconnect.SongSeconds(21.0),1.5) &&
            reconnect.EncodedSource()==source && reconnect.SourceRevision()==revision,
            "device reopen recreates output without replacing source");
        reconnect.Resume(21.0);
        ok &= Check(Close(reconnect.SongSeconds(22.0),2.0),"recovered transport resumes at original rate");
        reconnect.ReleaseOutput(22.0);
        ok &= Check(reconnect.RestoreOutput(23.0) && reconnect.Paused() &&
            Close(reconnect.SongSeconds(24.0),2.0),"second reconnection is reusable");
    }

    core::Chart firstAtZero;
    firstAtZero.tempoMap = {{0, 120.0}};
    firstAtZero.turns = {{0, core::Heading::Up, 0}};
    const double lead = app::ScoredChartStartSeconds(firstAtZero, 0.0);
    ok &= Check(lead <= -app::kMinimumFirstNoteLeadSeconds &&
                std::isfinite(lead),
                "first note at zero gets a negative silent movement lead-in");

    const std::vector<core::TempoMarker> varied{{-125,120.0},{1751,180.0},{2699,73.0},{3123,200.0}};
    play.Configure(120.0,-0.125,varied,48);
    for (double at:{-1.0,-0.125,0.0,1.750,1.751,1.752,2.699,3.123,4.0})
        ok &= Check(Close(play.BeatAtAudioSeconds(at),48*core::TempoBeatAtMs(varied,at*1000)),
                    "indexed playback timing agrees with scalar reference across markers");
    play.Configure(120.0, 0.0, {{0, 120.0}, {2000, 180.0}}, 1);
    constexpr double t0 = 100.0;
    ok &= Check(play.StartAtAudioSeconds(-2.0, t0) &&
                play.Playing() && !song.Playing() &&
                Close(play.Snapshot(t0).judgeSeconds, -2.0) &&
                Close(play.Snapshot(t0 + 0.5).judgeSeconds, -1.5),
                "silent preroll moves continuously while audio is not started");

    play.Update(t0 + 2.0);
    ok &= Check(song.Playing() &&
                Close(play.AudioSeconds(t0 + 2.0), 0.0) &&
                Close(play.AudioSeconds(t0 + 2.5), 0.5),
                "silent preroll crosses song zero once, without a clock jump");
    ok &= Check(Close(play.AudioSeconds(t0 + 3.0), 1.0) &&
                Close(play.BeatAtAudioSeconds(1.0), 2.0),
                "100% song clock and first tempo segment");

    play.Pause(t0 + 3.0);
    ok &= Check(play.Paused() &&
                Close(play.AudioSeconds(t0 + 10.0), 1.0),
                "pause excludes wall-clock time");
    play.Resume(t0 + 10.0);
    ok &= Check(Close(play.AudioSeconds(t0 + 11.0), 2.0) &&
                Close(play.Beat(t0 + 11.0), 4.0),
                "resume preserves exact time across the BPM change");

    play.SetSpeed(0.5, t0 + 11.0);
    ok &= Check(Close(play.Speed(), 0.5) &&
                Close(play.AudioSeconds(t0 + 13.0), 3.0) &&
                Close(play.Beat(t0 + 13.0), 7.0),
                "50% practice rate advances one song second in two wall seconds");

    { core::SongClock fastClock;
      fastClock.SetRate(1.25, t0);
      fastClock.Start(t0);
      ok &= Check(Close(fastClock.SecondsAt(t0 + 4.0),5.0),
                  "125 percent DT advances five song seconds in four wall seconds"); }
    play.Pause(t0 + 13.0);
    play.SetSpeed(0.1, t0 + 13.0);
    ok &= Check(play.Paused() &&
                Close(play.AudioSeconds(t0 + 20.0), 3.0),
                "changing to 10% while paused never moves the playhead");
    play.Resume(t0 + 20.0);
    ok &= Check(Close(play.AudioSeconds(t0 + 21.0), 3.1) &&
                Close(play.Beat(t0 + 21.0), 7.3),
                "resume at 10% without resuming the old rate");

    // At 50%, the audio device only reports the consumed cursor at the
    // CURRENT frame. Historical queries of that cursor would collapse both
    // events to one song timestamp. A single sampled cursor preserves 7ms
    // physical spacing, i.e. 3.5ms in slowed chart time.
    const app::SampledSongTime keyBatchClock{202.0, 1.054, 0.5};
    const double keyUpTime = keyBatchClock.At(201.986);
    const double keyRightTime = keyBatchClock.At(201.993);
    ok &= Check(Close(keyUpTime, 1.047) &&
                Close(keyRightTime, 1.0505) &&
                Close(keyRightTime - keyUpTime, 0.0035),
                "one 50%-speed cursor snapshot retains 7ms event separation");
    core::Chart thresholdDiagonal;
    thresholdDiagonal.turns = {{2, core::Heading::UpRight, 1000}};
    core::TurnJudge thresholdJudge(thresholdDiagonal);
    const auto upJudgement = thresholdJudge.PressHeading(
        core::Heading::Up, keyUpTime);
    const auto rightJudgement = thresholdJudge.PressHeading(
        core::Heading::Right, keyRightTime);
    ok &= Check(upJudgement && rightJudgement &&
                upJudgement->grade == core::Grade::Perfect &&
                rightJudgement->grade == core::Grade::Good,
                "separate key times legitimately split Perfect / Good");

    ok &= Check(Close(app::CalibratedSongSeconds(2.0, 200, 1.0), 1.8) &&
                Close(app::CalibratedSongSeconds(2.0, 200, 0.5), 1.9) &&
                Close(app::CalibratedSongSeconds(2.0, -200, 0.1), 2.02),
                "global output latency has one explicit sign and practice-rate scale");

    ok &= Check(play.StartAtAudioSeconds(1.5, t0 + 30.0) &&
                Close(play.AudioSeconds(t0 + 30.0), 1.5) &&
                Close(play.AudioSeconds(t0 + 32.0), 1.7),
                "explicit seek is one discontinuity followed by a continuous clock");
    play.SetSpeed(1.0, t0 + 32.0);
    play.Update(t0 + 35.0);
    ok &= Check(play.Finished() &&
                Close(play.AudioSeconds(t0 + 35.0), 4.0),
                "song end transitions to finished clock at exact duration");

    // A slow decoder can lag behind the independent preroll clock.
    // At a rate switch the app must keep the *consumed* position even when
    // its 100%-speed wall-clock projection differs by 250 milliseconds.
    CursorOutput cursorDevice;
    app::LocalMusic cursorMusic(cursorDevice);
    app::ChartPlayback cursorPlay(cursorMusic);
    ok &= Check(cursorMusic.LoadFromFile(file.wav.wstring()) &&
                cursorPlay.StartAtAudioSeconds(1.0, 200.0),
                "decoder-backed transport starts at a real song position");
    cursorPlay.SetSpeed(0.5, 200.0);
    cursorDevice.state->position = 1.75;
    const double beforeChange = cursorPlay.AudioSeconds(202.0);
    ok &= Check(Close(beforeChange, 1.75),
                "slow playback obeys the lagged decoder cursor");
    cursorPlay.SetSpeed(1.0, 202.0);
    const auto firstFullSpeed = cursorPlay.Snapshot(202.0);
    ok &= Check(Close(firstFullSpeed.judgeSeconds, beforeChange) &&
                Close(firstFullSpeed.visualSeconds, beforeChange) &&
                Close(cursorPlay.AudioSeconds(202.1), 1.85),
                "switch 50 to 100 percent cannot jump to stale preroll clock");

    cursorPlay.SetSpeed(0.5,202.1);
    cursorDevice.state->position=2.2;
    cursorPlay.Pause(204.0);
    cursorDevice.state->position=2.3; // late buffered update while paused
    ok &= Check(Close(cursorPlay.AudioSeconds(210.0),2.2),
                "pause freezes consumed position despite driver cursor changes");
    cursorDevice.state->position=0.0; // temporarily unavailable cursor
    cursorPlay.Resume(210.0);
    ok &= Check(Close(cursorPlay.AudioSeconds(210.2),2.3),
                "resume fallback is anchored to the frozen consumed position");
    cursorDevice.state->position=4.0;
    cursorPlay.SetSpeed(1.0,212.0);
    cursorPlay.Update(212.0);
    ok &= Check(cursorPlay.Finished() && Close(cursorPlay.AudioSeconds(212.0),4.0),
                "rate change at EOF cannot restart the chart clock at zero");

    // DT (including pitch-following NC and the DSP fallback) can expose
    // buffer-stepped audio time just like HT. The public transport must
    // advance the visual cursor each frame without changing judge time.
    for (const double rate : {1.01, 1.25, 1.5}) {
        for (const auto mode : {app::MusicRateMode::PreservePitch,
                               app::MusicRateMode::FollowPitch}) {
            cursorPlay.SetSpeed(rate, 250.0, mode);
            ok &= Check(cursorPlay.StartAtAudioSeconds(0.0, 250.0),
                        "DT transport starts");
            double previousVisual = 0.0;
            for (int i = 0; i <= 240; ++i) {
                const double elapsed = i / 120.0;
                const double raw = std::floor((elapsed + 1e-9) / 0.060) * 0.060 * rate;
                cursorDevice.state->position = raw;
                const auto frame = cursorPlay.Snapshot(250.0 + elapsed);
                ok &= Check(Close(frame.judgeSeconds, raw) &&
                            Close(frame.visualSeconds, elapsed * rate) &&
                            (i == 0 || Close(frame.visualSeconds - previousVisual, rate / 120.0)),
                            "DT interpolates between audio packets without moving judge cursor");
                previousVisual = frame.visualSeconds;
            }
            cursorPlay.Stop();
        }
    }

    // Integration regression: the real GameSession must NOT ask the slow
    // device cursor separately for each historical key press. Both lookups
    // would return 1.054 and produce Good + Good, losing the 7ms skew.
    core::Chart scoredDiagonal;
    scoredDiagonal.bpm = 120.0;
    scoredDiagonal.turns = {{2, core::Heading::UpRight, 1000}};
    core::TurnJudge realtimeJudge(scoredDiagonal);
    app::DemoTransport unusedDemo;
    app::GameSession realtimeSession(
        scoredDiagonal, realtimeJudge, unusedDemo, cursorPlay);
    cursorPlay.Configure(120.0, 0.0, {{0, 120.0}}, 1);
    ok &= Check(cursorPlay.StartAtAudioSeconds(0.0, 300.0),
                "real scored transport starts for the buffered cursor test");
    cursorPlay.SetSpeed(0.5, 300.0);
    cursorDevice.state->position = 1.054;
    constexpr double frameAt = 302.12;
    app::DirectionKeyBatch edges;
    edges.size = 2;
    edges.events[0] = {
        core::Heading::Up, true, frameAt - 0.014, 0};
    edges.events[1] = {
        core::Heading::Right, true, frameAt - 0.007, 1};
    app::ArrowInput arrows;
    arrows.events = &edges;
    arrows.precise = true;
    realtimeSession.Update(true, frameAt, arrows);
    ok &= Check(realtimeJudge.Counts().perfect == 1 &&
                realtimeJudge.Counts().good == 1 &&
                realtimeJudge.Counts().Resolved() == 2,
                "real GameSession preserves distinct Perfect/Good at 50%");

    // The final authored note may be within the last audio buffer.
    // Reaching the exact WAV duration is NOT permission to resolve Miss:
    // the standard late window survives into a silent tail.
    core::Chart tailChart;
    tailChart.bpm = 120.0;
    tailChart.turns = {{8, core::Heading::Up, 3950}};
    core::TurnJudge lateJudge(tailChart);
    app::GameSession lateSession(tailChart, lateJudge, unusedDemo, play);
    play.Configure(120.0, 0.0, {{0, 120.0}}, 1);
    constexpr double tailStart = 400.0;
    ok &= Check(play.StartAtAudioSeconds(3.5, tailStart),
                "seek near last authored note");
    lateSession.Update(true, tailStart + 0.50, {});
    ok &= Check(play.Finished() && lateJudge.Counts().Resolved() == 0,
                "audio ending does not prematurely miss the last note");
    app::ArrowInput afterAudio;
    afterAudio.pressed[0] = true;
    afterAudio.capturedAt[0] = tailStart + 0.55;
    lateSession.Update(true, tailStart + 0.55, afterAudio);
    ok &= Check(lateJudge.Counts().good == 1 &&
                lateJudge.Counts().miss == 0,
                "keypress 50ms after audio end can still earn Good");

    core::TurnJudge missedJudge(tailChart);
    app::GameSession missedSession(tailChart, missedJudge, unusedDemo, play);
    play.Configure(120.0, 0.0, {{0, 120.0}}, 1);
    ok &= Check(play.StartAtAudioSeconds(3.5, 500.0),
                "replay late-note case without key input");
    missedSession.Update(true, 500.50, {});
    missedSession.Update(true, 500.75, {});
    ok &= Check(missedJudge.Counts().miss == 1 &&
                missedJudge.Counts().Resolved() == 1,
                "only expiration of the late silent window records a Miss");

    // Skipping a long empty intro is navigation, not an authored hit.
    core::Chart skipChart;
    skipChart.bpm = 120.0;
    skipChart.turns = {{6, core::Heading::Right, 3000}};
    core::TurnJudge skipJudge(skipChart);
    app::GameSession skipSession(skipChart, skipJudge, unusedDemo, play);
    play.Configure(120.0, 0.0, {{0, 120.0}}, 1);
    skipSession.Start(true, 600.0);
    app::ArrowInput skipPress;
    skipPress.pressed[1] = true;
    skipPress.capturedAt[1] = 600.1;
    skipSession.Update(true, 600.1, skipPress);
    ok &= Check(Close(play.AudioSeconds(600.1), 1.0) &&
                skipJudge.Counts().Resolved() == 0,
                "first physical input skips intro without scoring the note");

    // A native press queued during a long UI/frame update must not be
    // expired using the later update time before the next pump delivers it.
    core::Chart queuedChart;
    queuedChart.bpm=120.0;
    queuedChart.turns={{2,core::Heading::Up,1000}};
    core::TurnJudge queuedJudge(queuedChart);
    app::GameSession queuedSession(queuedChart,queuedJudge,unusedDemo,play);
    play.Configure(120.0,0.0,{{0,120.0}},1);
    play.StartAtAudioSeconds(0.0,700.0);
    app::DirectionKeyBatch queuedEdges;
    app::ArrowInput queuedInput;
    queuedInput.precise=true;
    queuedInput.events=&queuedEdges;
    queuedInput.completeThrough=701.10;
    queuedSession.Update(true,701.25,queuedInput);
    ok &= Check(queuedJudge.Counts().Resolved()==0,
                "expiry cannot run ahead of drained native events");
    queuedEdges.size=1;
    queuedEdges.events[0]={core::Heading::Up,true,701.15,0};
    queuedInput.completeThrough=701.25;
    queuedSession.Update(true,701.30,queuedInput);
    ok &= Check(queuedJudge.Counts().bad==1 && queuedJudge.Counts().miss==0,
                "queued late press survives a frame beyond its judgement window");

    // EOF can be crossed between event pumps too. Preserve the observed
    // clock overshoot and score queued inputs on either side of audio end.
    core::TurnJudge queuedTailJudge(tailChart);
    app::GameSession queuedTail(tailChart,queuedTailJudge,unusedDemo,play);
    play.Configure(120.0,0.0,{{0,120.0}},1);
    play.StartAtAudioSeconds(3.5,800.0);
    queuedEdges.Clear();
    queuedInput.completeThrough=800.45;
    queuedTail.Update(true,800.75,queuedInput);
    ok &= Check(play.Finished() && queuedTailJudge.Counts().Resolved()==0,
                "long EOF frame preserves late input window through queue watermark");
    queuedEdges.size=1;
    queuedEdges.events[0]={core::Heading::Up,true,800.55,0};
    queuedInput.completeThrough=800.75;
    queuedTail.Update(true,800.80,queuedInput);
    ok &= Check(queuedTailJudge.Counts().good==1 &&
                Close(queuedTailJudge.Statistics().meanErrorMs,100.0,1e-4),
                "queued EOF hit preserves its true signed timing error");

    MissingOutput missingDevice;
    app::LocalMusic missing(missingDevice);
    ok &= Check(!missing.LoadFromFile(file.wav.wstring()) &&
                !missing.Ready() && !missing.Error().empty(),
                "no audio output device fails cleanly, not with a phantom clock");

    return ok ? 0 : 1;
}
