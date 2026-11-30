#pragma once
#include "app/app_input.h"
#include "app/screen_flow.h"
#include "core/judgement.h"

namespace locus::app {
// Navigation and chart-completion policy has no dependency on rendering,
// audio devices or filesystem persistence. Used by the actual runtime
// and the headless scenario checks.
void UpdateState(AppState& state, const FrameInput& input, bool smokeWindow);

// Editor overlays/text own file and navigation shortcuts, but never the
// native close request. A plain Back from Route returns to Song Setup.
void GuardEditorNavigation(FrameInput& input,EditorUiState& ui,
                           bool canReturnToSet) noexcept;

// Keep attempt-specific routing outside the window event loop. Online play
// is one-shot; local editor TEST returns to the authoring workspace.
void GuardAttemptNavigation(Screen screen,bool online,bool editorTest,
                            bool modal,FrameInput& input,bool& watchReplay) noexcept;
bool ChartReadyForResults(const core::TurnJudge& judge,
                          bool audioFinished) noexcept;
void FinishSession(AppState& state, core::TurnJudge& judge);
} // namespace locus::app
