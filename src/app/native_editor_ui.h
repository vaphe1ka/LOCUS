#pragma once

#include "app/virtual_list.h"
#include "app/rml_glyph_alignment.h"
#include "core/route.h"
#include <vector>
#include <string>
#include <unordered_map>

namespace Rml { class ElementDocument; class Event; }
namespace locus::core { class ChartEditor; }
namespace locus::app {
struct EditorUiState;
struct FrameInput;
struct GameSettings;
struct EditorSetView;

// Shared editor chrome presenter. RmlUi handles the menu header and
// transport buttons; chart authoring, waveform, route preview and timelines
// remain under their existing raylib/core controllers.
class NativeEditorUi final {
public:
    void Attach(Rml::ElementDocument* document) noexcept;
    void BeginFrame(EditorUiState& ui, FrameInput& input) noexcept;
    void ProcessEvent(Rml::Event& event);
    void Sync(const EditorUiState& ui, const std::string& chartTitle,
              bool dirty, double playbackRate, bool previewRunning,
              long long timeMs, const core::ChartEditor* draft = nullptr,
              const GameSettings* settings = nullptr,
              const EditorSetView* setView = nullptr);
    void SyncStatus(const EditorUiState& ui,const std::string& status);
    void EndFrame() noexcept;
    void CancelFocusedField();
    bool HasPendingDocumentEdit() const;
private:
    void SetText(const char* id, const std::string& value);
    Rml::ElementDocument* document_ = nullptr;
    EditorUiState* ui_ = nullptr;
    FrameInput* input_ = nullptr;
    std::unordered_map<std::string, std::string> textCache_;
    Rml::ElementList iconLabels_;
    std::unordered_map<Rml::Element*,RmlGlyphAlignment> glyphAlignment_;
    int lastRatePercent_ = 100;
    long long lastSongTimeMs_ = 0;
    std::string focusedInitialValue_;
    struct DifficultyList {
        LibraryRowWindow window;
        std::string identity,visibleSignature;
        float stepDp=0.0f;
        bool valid=false;
    };
    void SyncDifficultyList(const EditorUiState& ui,const EditorSetView& view,
                            const std::string& title,bool compare);
    DifficultyList setList_,compareList_;
    std::string activeSetId_;
    bool compareVisible_ = false;
    int lastTab_=-1;
    struct TempoRowText {
        core::TempoMarker marker{};
        std::string offset,bpm;
    };
    std::vector<TempoRowText> tempoText_;
    int tempoRows_=-1;
    void SyncTempo(const EditorSetView& view,const core::ChartEditor* draft);
};
} // namespace locus::app
