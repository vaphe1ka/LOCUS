#pragma once

#include "app/chart_editor_ui.h"
#include "app/prepared_pitch_audio.h"
#include "core/chart_json.h"
#include "core/tempo_map.h"
#include "core/metronome.h"

#include <string>
#include <future>
#include <atomic>
#include <memory>

namespace locus::core { class TurnJudge; }
namespace locus::app {
class ChartPlayback;
class LocalMusic;
class GameSession;
struct ChartClockFrame;

// Validation is independent of raylib's audio device. A failed plan never
// modifies the output or the active chart; gameplay commits only after it
// knows audio is attached and the selected position is within its duration.
struct EditorTestPlan {
    core::LoadedChart chart;
    double audioSeconds = 0.0;
    double exactBeat = 0.0;
    int firstScoredBeat = 0;
};

bool PrepareEditorTest(core::LoadedChart source, double audioSeconds,
                       double durationSeconds, EditorTestPlan& plan,
                       std::string& error);

struct EditorTestTarget {
    core::Chart& activeChart; // Identity must remain stable for judge/session.
    std::string& title;
    core::TurnJudge& judge;
    GameSession& gameSession;
    bool& customChart;
};

// The note ruler, native time readout and all comparison panes share one
// presentation clock. The authored selected tick is never mutated by sampling.
struct EditorRenderClock {
    double songSeconds=0.0;
    double tick=0.0;
    double practiceRate=1.0;
    bool playing=false;
    bool paused=false;
};

EditorRenderClock ProjectEditorRenderClock(const core::ChartEditor& editor,
    const EditorUiState& ui,const ChartClockFrame& audio) noexcept;

// Coordinates ROUTE editor input and its independent audio preview, without
// owning the editor document, the music decoder or the GUI screen.
// The caller retains control of native file pickers and navigation.
class EditorSession {
public:
    EditorSession(core::ChartEditor& editor, EditorUiState& ui,
                  ChartPlayback& playback, LocalMusic& music,
                  std::wstring& editorAudioPath, int& previewStartBeat,
                  std::string& status) noexcept
        : editor_(editor), ui_(ui), playback_(playback), music_(music),
          audioPath_(editorAudioPath), previewBeat_(previewStartBeat),
          status_(status) {}
    ~EditorSession();

    EditorRenderClock SampleRenderClock(double now) const noexcept;
    EditorUiAction ApplyControls(const EditorControls& input, double now);
    // Freeze the in-memory draft, cursor, rate and audio identity. The
    // worker never borrows a mutable editor or an audio device.
    bool RequestTest(double now,std::uint64_t workspaceRevision,std::string& error);
    bool PollTest(bool allow,EditorTestTarget target,double now,
                  std::uint64_t workspaceRevision,std::string& error);
    bool TestPreparing() const noexcept { return testJob_.valid(); }
    void CancelTest() noexcept;
    void UpdatePreview(double now);
    void UpdateWaveform();
    void ToggleMetronome() noexcept { ui_.metronomeEnabled=!ui_.metronomeEnabled; metronome_.Reset(); }
    core::MetronomeClick UpdateMetronome(double now) noexcept;
    void ResetMetronome() noexcept { metronome_.Reset(); }
    // Tempo-table commits invalidate the configured playback beat clock.
    // Stop rather than letting the old and new BPM rulers diverge mid-song.
    void StopPreviewForTempoChange();
    std::vector<core::TempoMarker> TempoMap() const {
        return core::EffectiveTempoMap(editor_.Data().route,
                                       editor_.Data().offsetSeconds);
    }

private:
    void StartPreview(int beat, double now);
    void SetCursorTime(double seconds);
    bool SeekSongTime(long long ms);
    double previewStartSeconds_=0.0;
    struct TestRequest {
        std::uint64_t sourceRevision=0,routeRevision=0,workspaceRevision=0;
        int selectedBeat=0,rate=100;
        double focus=0;
        std::wstring audioPath;
    };
    struct TestOutcome {
        EditorTestPlan plan;
        std::unique_ptr<PreparedPitchAudio> pitch;
        std::string error;
        bool valid=false;
    };
    std::optional<TestRequest> testRequest_;
    std::shared_ptr<std::atomic_bool> testCancel_;
    std::future<TestOutcome> testJob_;
    bool TestMatches(std::uint64_t workspaceRevision) const noexcept;

    core::MetronomeCursor metronome_;
    std::future<std::shared_ptr<const core::AudioWaveform>> waveformJob_;
    std::shared_ptr<std::atomic<bool>> waveformCancel_;
    std::uint64_t waveformRevision_=~std::uint64_t{0};
    std::uint64_t jobRevision_=0;
    std::shared_ptr<const core::AudioWaveform> waveform_;
    core::ChartEditor& editor_;
    EditorUiState& ui_;
    ChartPlayback& playback_;
    LocalMusic& music_;
    std::wstring& audioPath_;
    int& previewBeat_;
    std::string& status_;
};

} // namespace locus::app
