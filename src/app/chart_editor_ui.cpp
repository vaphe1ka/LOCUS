#include "app/chart_editor_ui.h"
#include "core/audio_waveform.h"
#include "app/path_mesh.h"
#include "core/tempo_map.h"
#include "app/editor_comparison.h"
#include "core/utf8.h"
#include "app/chart_editor_layout.h"
#include "core/judgement.h"
#include "app/route_renderer.h"
#include "app/viewport.h"
#include "app/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace locus::app {
using namespace detail;
namespace {

void Label(Font font, const char* value, float x, float y, float size, Color color) {
    DrawTextEx(font, value, {x, y}, size, 1.0f, color);
}

std::string Truncate(const std::string& value, std::size_t maxCharacters) {
    return core::utf8::Truncate(value, maxCharacters);
}

void DrawComparisonPreviews(Font font, const EditorUiState& ui,
                            const EditorComparisonFrame& comparison,
                            float pixelsPerSongSecond,
                            const Skin& skin,PathRibbonWorkspace& ribbon) {
    const int count = std::clamp(comparison.count, 1, 3);
    for (int index = 0; index < count; ++index) {
        const auto& pane = comparison.panes[static_cast<std::size_t>(index)];
        const Rectangle bounds = ComparisonPreviewBounds(ui, count, index);
        if (!HasLayoutArea(bounds)) continue;
        DrawRectangleRounded(bounds, 0.05f, 5, Color{23, 30, 43, 242});
        const Color accent = pane.editable
            ? Color{111, 221, 198, 255}
            : Color{141, 157, 195, 255};
        DrawRectangleRoundedLinesEx(bounds, 0.05f, 5,
                                    pane.editable ? 2.0f : 1.0f, accent);
        if (pane.route && pane.route->Ready() && pane.preview) {
            // The presentation cache has already prepared immutable geometry.
            const RoutePreviewFrame& preview = *pane.preview;
            // One visual px/s scale across every pane, regardless of BPM,
            // authoring snap/grid, note density or panel dimensions.
            const float step = pixelsPerSongSecond /
                static_cast<float>(pane.route->UnitsPerSecond());
            const RouteCanvas canvas{
                bounds.x + bounds.width * 0.5f,
                bounds.y + bounds.height * 0.5f,
                step, preview.marker};
            // Scissor coordinates are physical pixels, not virtual UI units.
            const auto clip = ui.layout.Coordinates(
                GetScreenWidth(), GetScreenHeight()).Scissor(bounds);
            BeginScissorMode(clip.x, clip.y, clip.width, clip.height);
            const Vector2 marker = DrawTimedRouteTrajectory(
                preview,canvas,skin,ribbon);
            DrawTimedRouteJunctions(preview, canvas, skin);
            const float radius = std::min(10.0f, bounds.width * 0.04f);
            DrawCircleV(marker, radius * 1.65f,
                        Color{112, 219, 216, 48});
            DrawCircleV(marker, radius, Color{124, 229, 225, 255});
            DrawCircleV(marker, radius * 0.34f,
                        Color{246, 251, 252, 255});
            EndScissorMode();
        }
        // Draw a short identifier rather than prose across the playing field.
        const int maxCharacters = std::max(6, static_cast<int>(
            (bounds.width - (pane.editable ? 95.0f : 12.0f)) / 7.6f));
        const std::string title = (pane.editable
            ? (pane.dirty ? "EDIT* " : "EDIT ")
            : (pane.dirty ? "VIEW* " : "VIEW ")) +
            Truncate(pane.title, static_cast<std::size_t>(maxCharacters - 5));
        Label(font, title.c_str(), bounds.x + 5.0f, bounds.y + 5.0f,
              bounds.width < 155.0f ? 10.0f : 12.0f, accent);
    }

    // Time now lives in the shared bottom overview, not the route field.

}

// Zoomable, note-bearing ruler. Its pixel scale never controls the
// full-song overview or the compiled song-time route.
// Time-linear, note-bearing ruler. Source milliseconds are authoritative.
// Each tempo marker starts its own beat grid at a strong beat; increasing BPM
// packs lines more tightly instead of changing the ruler's song-time speed.
// One min/max query per visible column, never per PCM sample.
void DrawWaveform(const core::AudioWaveform& waveform,Rectangle bounds,
                  double from,double to,Color color) {
    if (waveform.Empty() || bounds.width<1 || bounds.height<2 || !(to>from)) return;
    const int columns=std::clamp(static_cast<int>(std::ceil(bounds.width)),1,2048);
    const float width=bounds.width/columns;
    const float center=bounds.y+bounds.height*0.5f;
    // Keep headroom even for brickwall-limited masters. The quiet outer
    // peak envelope preserves transients, while the brighter RMS interior
    // makes local energy changes visible even if every bin reaches full scale.
    const float radius=bounds.height*0.42f;
    Color peaks=color;
    peaks.a=static_cast<unsigned char>(color.a/3);
    for (int i=0;i<columns;++i) {
        const auto peak=waveform.Range(from+(to-from)*i/columns,
                                      from+(to-from)*(i+1)/columns);
        if (peak.maximum==0 && peak.minimum==0) continue;
        const float x=bounds.x+i*width;
        DrawRectangleRec({x,center-peak.maximum*radius,width,
            (peak.maximum-peak.minimum)*radius},peaks);
        const float rms=peak.Rms()*radius;
        if (rms>0)
            DrawRectangleRec({x,center-rms,width,2*rms},color);
    }
}

void DrawTimeline(Font font, const core::ChartEditor& draft,
                  const EditorUiState& ui, double previewBeat) {
    const auto strip = TimelineBounds(ui);
    if (!HasLayoutArea(strip)) return;
    const auto& loaded = draft.Data();
    const auto& chart = loaded.route;
    const double anchor = ui.draggingTimeline
        ? ui.dragViewBeat : ViewBeat(draft, previewBeat);
    const auto projection=MakeTimelineProjection(draft,ui,anchor);
    const double pixelsPerSecond=projection.pixelsPerSecond;
    if (!std::isfinite(pixelsPerSecond) || pixelsPerSecond<=0.0) return;
    const auto atX=[&](double songSeconds) {
        return projection.XAtSeconds(songSeconds);
    };
    const double leftTime=projection.SecondsAtX(strip.x+5.0f);
    const double rightTime=projection.SecondsAtX(strip.x+strip.width-5.0f);
    const double firstChartTime = core::TempoSecondsAtTick(
        chart, loaded.offsetSeconds, chart.firstBeat);
    const double lastChartTime = core::TempoSecondsAtTick(
        chart, loaded.offsetSeconds, chart.lengthBeats);
    const double visibleFrom = std::max(leftTime, firstChartTime);
    const double visibleTo = std::min(rightTime, lastChartTime);
    const float lineY = strip.y + 25.0f;

    DrawRectangleRounded(strip, UiRoundness(strip,8), 8,
                         Color{30, 37, 58, 255});
    DrawRectangleRoundedLinesEx(strip, UiRoundness(strip,8), 8, 1,
                                ApprovedUiTheme().divider);
    DrawRectangleRec({strip.x + 2.0f, strip.y + 2.0f,
                      PlayheadX(ui) - strip.x - 2.0f,
                      strip.height - 4.0f}, Color{41, 62, 70, 255});

    if (ui.waveformVisible && ui.waveform)
        DrawWaveform(*ui.waveform,{strip.x+5,strip.y+4,strip.width-10,strip.height-8},
                     leftTime,rightTime,Color{100,168,193,115});

    if (ui.tab == EditorTab::Route && ui.HasRange()) {
        const double halfStep = 0.5 * chart.ticksPerBeat / chart.snapDivision;
        const float firstX = atX(core::TempoSecondsAtTick(
            chart, loaded.offsetSeconds, ui.rangeFirst - halfStep));
        const float lastX = atX(core::TempoSecondsAtTick(
            chart, loaded.offsetSeconds, ui.rangeLast + halfStep));
        const float x1 = std::max(firstX, strip.x + 2.0f);
        const float x2 = std::min(lastX, strip.x + strip.width - 2.0f);
        if (x2 > x1)
            DrawRectangleRec({x1, strip.y + 2.0f, x2 - x1,
                              strip.height - 4.0f},
                             Color{187, 160, 231, 96});
    }
    DrawLineEx({strip.x + 4.0f, lineY},
               {strip.x + strip.width - 4.0f, lineY},
               2.0f, Color{98, 125, 150, 255});

    // Draw each tempo segment independently in SONG SECONDS. This avoids
    // scanning thousands of offscreen integer ticks or accumulating rounding
    // drift at BPM boundaries. The marker itself is local beat zero.
    // Authored maps are borrowed; only the empty-map fallback owns a
    // synthesized marker. Never copy the chart's tempo vector per frame.
    const auto fallback=chart.tempoMap.empty()
        ? core::EffectiveTempoMap(chart,loaded.offsetSeconds)
        : std::vector<core::TempoMarker>{};
    const auto& markers=chart.tempoMap.empty()?fallback:chart.tempoMap;
    if (visibleTo > visibleFrom) {
        const auto segments=TimelineTempoSegments(markers,visibleFrom,visibleTo);
        for (std::size_t i=segments.first;i<segments.second;++i) {
            const double origin = markers[i].timeMs / 1000.0;
            const double begin = std::max(visibleFrom,
                i == 0 ? visibleFrom : origin);
            const double finish = std::min(visibleTo,
                i+1 == markers.size() ? visibleTo
                                      : markers[i+1].timeMs / 1000.0);
            if (finish <= begin) continue;
            const double quarter = 60.0 / markers[i].bpm;
            const double subdivision = quarter / chart.snapDivision;
            const double subdivPx = subdivision * pixelsPerSecond;
            const double beatPx = quarter * pixelsPerSecond;
            const double barPx = 4.0 * beatPx;

            const auto lines = [&](double interval, int kind, long long stride) {
                if (!std::isfinite(interval) || interval <= 0.0 ||
                    stride < 1) return;
                const double low = std::ceil((begin-origin)/interval - 1e-8);
                const double high = std::floor((finish-origin)/interval + 1e-8);
                const long long from = static_cast<long long>(low);
                const long long through = static_cast<long long>(high);
                // At extremely high BPM, subpixel lines are aggregated
                // into only the visible resolution; always keep bar zero.
                const long long first = from >= 0
                    ? ((from + stride - 1) / stride) * stride
                    : -((-from) / stride) * stride;
                for (long long k = first; k <= through; k += stride) {
                    if (kind == 0 && k % chart.snapDivision == 0) continue;
                    if (kind == 1 && k % 4 == 0) continue;
                    const double songSeconds = origin + k * interval;
                    if (i + 1 < markers.size() &&
                        songSeconds >= markers[i+1].timeMs / 1000.0 - 1e-8)
                        break;
                    const float x = atX(songSeconds);
                    if (x < strip.x + 5.0f ||
                        x > strip.x + strip.width - 5.0f)
                        continue;
                    const bool bar = kind == 2;
                    const bool major = kind == 1;
                    DrawLineEx(
                        {x, strip.y + (bar ? 11.0f
                                    : major ? 17.0f : 23.0f)},
                        {x, strip.y + 34.0f},
                        bar ? 2.5f : major ? 1.5f : 1.0f,
                        bar ? Color{199, 220, 234, 255}
                            : major ? Color{113, 141, 163, 255}
                                    : Color{81, 126, 135, 220});
                }
            };
            if (subdivPx >= 4.0)
                lines(subdivision, 0, 1);
            if (beatPx >= 3.0)
                lines(quarter, 1, 1);
            if (barPx > 0.0) {
                const long long stride = std::max(1LL, static_cast<long long>(
                    std::ceil(3.0 / barPx)));
                lines(4.0 * quarter, 2, stride);
            }
        }

        // BPM markers are always highlighted even when nearby subdivisions
        // become too dense to display at the current zoom.
        const auto firstMarker=std::lower_bound(markers.begin()+1,markers.end(),visibleFrom,
            [](const core::TempoMarker& marker,double seconds) {
                return marker.timeMs/1000.0<seconds;
            });
        for(auto it=firstMarker;it!=markers.end();++it) {
            const double time=it->timeMs/1000.0;
            if(time>visibleTo) break;
            const float x=atX(time);
            DrawLineEx({x, strip.y + 7.0f},
                       {x, strip.y + 39.0f},
                       3.0f, Color{111, 233, 198, 255});
            const char* bpm=TextFormat("%.1f",it->bpm);
            Label(font, bpm, x + 5.0f, strip.y + 1.0f, 10.0f,
                  Color{160, 236, 211, 255});
        }
    }

    // Notes are indexed by absolute time, not cached editor tick positions.
    // Tempo changes may shift their tick IDs without moving a note in audio.
    const auto firstVisible = std::lower_bound(
        chart.turns.begin(), chart.turns.end(), leftTime * 1000.0,
        [&](const core::TurnEvent& event, double ms) {
            return core::EventTimeMs(chart, event, loaded.offsetSeconds) < ms;
        });
    const auto* selected=draft.SelectedTurnTimeMs()?draft.SelectedTurn():nullptr;
    for (auto it = firstVisible; it != chart.turns.end(); ++it) {
        const auto& event = *it;
        const double songSeconds =
            core::EventTimeMs(chart, event, loaded.offsetSeconds) / 1000.0;
        if (songSeconds > rightTime) break;
        const float x = atX(songSeconds);
        if (x < strip.x + 8.0f ||
            x > strip.x + strip.width - 8.0f)
            continue;
        const auto next = std::upper_bound(markers.begin(), markers.end(),
            songSeconds * 1000.0,
            [](double ms, const core::TempoMarker& marker) {
                return ms < marker.timeMs;
            });
        const double bpm = (next == markers.begin() ? markers.front()
                                                   : *(next - 1)).bpm;
        const float spacing = static_cast<float>(
            pixelsPerSecond * 60.0 / (bpm * chart.snapDivision));
        const bool narrow = spacing < 26.0f;
        const float width = narrow
            ? std::max(5.0f, std::min(spacing - 1.0f, 12.0f))
            : std::min(spacing - 3.0f, 32.0f);
        const Color tint = core::IsDiagonal(event.direction)
            ? Color{175, 155, 236, 255} : Color{111, 214, 202, 255};
        DrawRectangleRec({x - width * 0.5f, strip.y + 29.0f,
                          width, 12.0f}, tint);
        if (selected==&event) {
            // Exact event selection is visible even if another authored
            // note shares this musical grid cell.
            DrawRectangleLinesEx({x - width * 0.5f - 2.0f,
                                  strip.y + 27.0f,
                                  width + 4.0f, 16.0f},
                                 2.0f, ApprovedUiTheme().foreground);
        }
        if (!narrow) {
            constexpr const char* names[] = {
                "U", "R", "D", "L", "UR", "DR", "DL", "UL"
            };
            const char* label = names[static_cast<int>(event.direction)];
            const float widthText = MeasureTextEx(font, label, 10, 1).x;
            Label(font, label, x - widthText * 0.5f,
                  strip.y + 29.0f, 10, Color{18, 26, 36, 255});
        }
    }
    if (ui.pendingExactPlacementTimeMs) {
        const float x = atX(*ui.pendingExactPlacementTimeMs / 1000.0);
        if (x >= strip.x + 6.0f &&
            x <= strip.x + strip.width - 6.0f) {
            DrawLineEx({x, strip.y + 3.0f},
                       {x, strip.y + 43.0f},
                       2.0f, Color{255, 190, 112, 255});
        }
    }
    DrawRectangleRec({PlayheadX(ui) - 3.0f, strip.y + 1.0f,
                      6.0f, strip.height - 2.0f},
                     ApprovedUiTheme().softBlue);
    DrawCircleV({PlayheadX(ui), lineY}, 5.0f, ApprovedUiTheme().foreground);

}

void DrawSongOverview(Font font, const core::ChartEditor& draft,
                      const EditorSetView& set, const EditorUiState& ui, double songSeconds) {
    const Rectangle bounds = OverviewBounds(ui);
    if (!HasLayoutArea(bounds)) return;
    DrawRectangleRounded(bounds,UiRoundness(bounds,8),8,Color{30,38,60,255});
    DrawRectangleRoundedLinesEx(bounds,UiRoundness(bounds,8),8,1,
                                ApprovedUiTheme().divider);
    const double duration = draft.SongDurationSeconds();
    if (!std::isfinite(duration) || duration <= 0.0) {
        Label(font, "NO AUDIO", bounds.x + 9.0f, bounds.y + 8.0f,
              12.0f, Color{136, 158, 178, 255});
        return;
    }

    const float right = bounds.x + bounds.width;
    const float cursor = SongOverviewX(songSeconds, duration, bounds);
    const float lineY = bounds.y + bounds.height - 8.0f;
    // Song Setup describes the shared audio, not the currently loaded
    // difficulty. Do not even calculate its strain graph in that view.
    if (ui.tab==EditorTab::Route && bounds.height>24.0f) {
        const auto& graph=draft.DifficultyGraph();
        if (graph.maximum>0.0 && !graph.peaks.empty()) {
            const float top=bounds.y+14.0f;
            const float width=bounds.width/graph.peaks.size();
            if (width>0) for (std::size_t i=0;i<graph.peaks.size();++i) {
                const float height=static_cast<float>(graph.peaks[i]/graph.maximum)*(lineY-top);
                if (height>0) DrawRectangleRec({bounds.x+i*width,lineY-height,width,height},
                                               Color{181,164,243,150});
            }
        }
    }
    if (cursor > bounds.x + 2.0f) {
        DrawRectangleRec({bounds.x + 2.0f, lineY - 2.0f,
                          cursor - bounds.x - 2.0f, 5.0f},
                         Color{98,102,161,120});
    }
    DrawLineEx({bounds.x + 3.0f, lineY}, {right - 3.0f, lineY},
               1.5f, Color{104, 134, 154, 255});

    // This is the pack's shared tempo/beat-zero anchor, not a chart note.
    // Additional tempo events can later be supplied through this collection,
    // without changing full-song navigation or the note ruler.
    const auto& chart=draft.Data().route;
    const auto fallback=(!set.managed || set.tempoMap.empty()) && chart.tempoMap.empty()
        ? core::EffectiveTempoMap(chart,draft.Data().offsetSeconds)
        : std::vector<core::TempoMarker>{};
    const auto& tempoMarkers=set.managed && !set.tempoMap.empty()?set.tempoMap:
        (chart.tempoMap.empty()?fallback:chart.tempoMap);
    const int total = static_cast<int>(std::ceil(duration));
    const std::string end=TextFormat("%d:%02d", total / 60, total % 60);
    const float timeWidth=MeasureTextEx(font,end.c_str(),11.0f,1.0f).x;
    const float timeX=right-timeWidth-7.0f;
    float previousTextRight = bounds.x;
    for (const auto& marker : tempoMarkers) {
        const float x = SongOverviewX(marker.timeMs / 1000.0, duration, bounds);
        DrawLineEx({x, bounds.y + 5.0f}, {x, lineY+4.0f},
                   2.0f, Color{128, 223, 210, 255});
        const char* name = TextFormat("%g BPM", marker.bpm);
        const float width = MeasureTextEx(font, name, 11.0f, 1.0f).x;
        const float labelX = std::clamp(x + 4.0f, bounds.x + 7.0f,
            std::max(bounds.x + 7.0f, right - width - 6.0f));
        if (labelX > previousTextRight + 6.0f && labelX+width+6.0f<timeX) {
            Label(font, name, labelX, bounds.y + 3.0f, 11.0f,
                  Color{172, 233, 219, 255});
            previousTextRight = labelX + width;
        }
    }

    // Song-time cursor is distinct from the anchored, moving upper ruler.
    DrawRectangleRec({cursor - 2.0f, bounds.y + 2.0f,
                      4.0f, bounds.height - 4.0f},
                     Color{241, 206, 118, 255});
    DrawCircleV({cursor, lineY}, 4.0f, ApprovedUiTheme().foreground);
    Label(font, end.c_str(), timeX, bounds.y + 3.0f, 11.0f,
          Color{170, 191, 211, 255});
}

} // namespace

void RenderEditorCanvases(Font font, const core::ChartEditor& draft,
    const EditorUiState& ui, double previewBeat, double previewSeconds,
    const GameSettings& settings, const Skin& skin, const EditorSetView& set,
    const EditorComparisonFrame& comparisons, PathRibbonWorkspace& ribbon) {
    // Measured RmlUi slots are the only drawing authority. Hidden slots
    // are intentionally empty, never a request to resurrect old widgets.
    if (!ui.layout.native) return;
    if (ui.tab == EditorTab::Route) {
        const auto& theme=ApprovedUiTheme();
        const Rectangle previewArea=PreviewBounds(ui);
        if (comparisons.count>0 && HasLayoutArea(previewArea)) {
            DrawRectangleRounded(previewArea,UiRoundness(previewArea,12),10,
                                 Color{25,33,53,235});
            DrawRectangleRoundedLinesEx(previewArea,UiRoundness(previewArea,12),
                                        10,1,theme.divider);
            Skin editorSkin=skin;
            editorSkin.lookaheadMs=settings.editorPreviewLengthMs;
            DrawComparisonPreviews(font,ui,comparisons,settings.editorPreviewSpeed,editorSkin,ribbon);
            const int focused=std::clamp(ui.comparisonFocusedSlot,0,comparisons.count-1);
            const Rectangle focusedBounds=ComparisonPreviewBounds(ui,comparisons.count,focused);
            Label(font,TextFormat("%.1f",draft.Difficulty().overall),
                  focusedBounds.x+focusedBounds.width-43,
                  focusedBounds.y+23,12,theme.softBlue);
        }
        DrawTimeline(font,draft,ui,previewBeat);
    }
    DrawSongOverview(font,draft,set,ui,previewSeconds);
}

} // namespace locus::app
