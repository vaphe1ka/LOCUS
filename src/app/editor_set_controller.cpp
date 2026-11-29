#include "app/editor_set_controller.h"

#include "app/chart_editor_layout.h"
#include "app/editor_comparison.h"
#include "app/editor_tempo_controls.h"
#include "app/editor_file_actions.h"
#include "app/image_asset_decode.h"
#include "app/menu_ui.h"
#include "app/open_folder.h"
#include "app/song_library.h"
#include "app/song_set_storage.h"
#include "core/chart_editor.h"
#include "core/utf8.h"
#include "core/osu_taiko.h"
#include "app/osu_set_import.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <iostream>
#include <string>

namespace locus::app {
namespace {
namespace fs = std::filesystem;

const LibrarySong* FindSet(const SongLibrary& library, const fs::path& folder) {
    if (folder.empty()) return nullptr;
    for (const auto& song : library.Songs())
        if (song.managed && song.folder == folder) return &song;
    return nullptr;
}

std::string TrimWhitespace(std::string text) {
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.front())))
        text.erase(text.begin());
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.back())))
        text.pop_back();
    return text;
}

std::string FieldValue(const EditorSetView& view, EditorSetField field) {
    switch (field) {
        case EditorSetField::Title: return view.title;
        case EditorSetField::Artist: return view.artist;
        case EditorSetField::Mapper: return view.mapper;
        case EditorSetField::Tags: return FormatSongSetTags(view.tags);
        case EditorSetField::None: return "";
    }
    return "";
}

std::wstring ImportExtension(const fs::path& path) {
    auto ext=path.extension().wstring();
    for (auto& c:ext) if (c>=L'A' && c<=L'Z') c+=L'a'-L'A';
    return ext;
}
bool IsOsuImport(const fs::path& path) {
    const auto ext=ImportExtension(path);
    return ext==L".osu" || ext==L".osz";
}
bool ReplacesDraft(EditorSetAction action) {
    // Opening a different document is checked separately by identity.
    return action == EditorSetAction::NewDifficulty ||
           action == EditorSetAction::Duplicate ||
           action == EditorSetAction::DeleteSongSet;
}

} // namespace

bool ParseSongPreviewMs(std::string_view input, int& value) noexcept {
    if (input.empty() || input.size() > 7) return false;
    int parsed = 0;
    for (unsigned char ch : input) {
        if (ch < '0' || ch > '9') return false;
        parsed = parsed * 10 + (ch - '0');
    }
    if (parsed > kMaxSongPreviewStartMs) return false;
    value = parsed;
    return true;
}

bool EditorSetNeedsConfirmation(const EditorSetRequest& request) noexcept {
    return request.discardsDraft ||
           request.action == EditorSetAction::DeleteDifficulty ||
           request.action == EditorSetAction::DeleteSongSet;
}

const EditorSetView& EditorSetController::FrameView() const {
    auto& cache=viewCache_;
    const auto catalog=ctx_.library.Revision();
    const auto workspace=ctx_.files.WorkspaceViewRevision();
    const auto& title=ctx_.editor.Data().title;
    const bool hasAudio=ctx_.editor.HasSongDuration();
    const bool rebuild=!cache.ready || cache.catalogRevision!=catalog ||
        cache.workspaceRevision!=workspace || cache.chartPath!=ctx_.chartPath ||
        cache.title!=title || cache.hasAudio!=hasAudio;
    if (rebuild) {
        cache.view=BuildView();
        cache.catalogRevision=catalog;
        cache.workspaceRevision=workspace;
        cache.chartPath=ctx_.chartPath;
        cache.title=title;
        cache.hasAudio=hasAudio;
        cache.ready=true;
    }
    const auto& ui=ctx_.ui;
    if (rebuild || cache.selectedId!=ui.setSelectedId ||
        cache.selected!=ui.setSelected || cache.firstVisible!=ui.setFirstVisible) {
        UpdateViewSelection(cache.view);
        cache.selectedId=ui.setSelectedId;
        cache.selected=ui.setSelected;
        cache.firstVisible=ui.setFirstVisible;
    }
    cache.view.publicationStatus=publicationStatus_;
    cache.view.publicationButton=publicationButton_;
    cache.view.publicationEnabled=publicationEnabled_;
    return cache.view;
}

EditorSetView EditorSetController::BuildView() const {
    EditorSetView view;
    view.catalogRevision=ctx_.library.Revision();
    const fs::path folder = ctx_.files.ActiveSetFolder();
    const LibrarySong* set = FindSet(ctx_.library, folder);
    view.hasAudio = ctx_.editor.HasSongDuration();
    view.newDifficultyDraft = ctx_.chartPath.empty();
    if (!set) return view;

    view.managed = true;
    view.title = set->title;
    view.artist = set->artist;
    view.mapper = set->mapper;
    view.tags = set->tags;
    view.audioName = set->audioFile.filename().u8string();
    view.id = set->id;
    view.newDifficultyDraft = ctx_.chartPath.empty();
    view.previewStartMs = set->previewStartMs;
    view.bpm = set->bpm;
    view.offsetMs = set->offsetMs;
    view.tempoMap = set->tempoMap;
    view.hasBackground = !set->backgroundImage.empty();
    view.backgroundPath = set->backgroundImage;
    // Resolve by identity against the current library, not a captured
    // pointer to an entry that may be replaced by a background refresh.
    view.loadComparison = [library=&ctx_.library, folder](
            const fs::path& file,core::LoadedChart& result,std::string& error) {
        int song=-1,chart=-1;
        if (!library->FindChart(file,song,chart) ||
            library->Songs()[static_cast<std::size_t>(song)].folder != folder) {
            error = "Comparison difficulty is no longer in this Song Set.";
            return false;
        }
        return library->Songs()[static_cast<std::size_t>(song)].charts[
            static_cast<std::size_t>(chart)].CopyPayload(result,error);
    };
    view.difficulties.reserve(set->charts.size());
    view.difficultyIds.reserve(set->charts.size());
    view.comparisonOptions.reserve(set->charts.size());
    const fs::path active(ctx_.chartPath);
    for (std::size_t i = 0; i < set->charts.size(); ++i) {
        const auto& entry = set->charts[i];
        const auto* parked = ctx_.files.ParkedEditor(entry.file);
        view.difficulties.push_back(entry.file == active
            ? ctx_.editor.Data().title : parked ? parked->Data().title : entry.metadata.title);
        view.difficultyIds.push_back(entry.metadata.difficultyId);
        view.comparisonOptions.push_back({
            entry.file,entry.metadata.title,entry.HasPayload(),
            entry.indexedFileSize,entry.indexedWriteTime,entry.gameplayRevision,
            entry.indexedContentFingerprint});
        if (!ctx_.chartPath.empty() &&
            entry.file == active)
            view.current = static_cast<int>(i);
    }
    return view;
}

void EditorSetController::UpdateViewSelection(EditorSetView& view) const {
    view.selected=-1;
    view.firstVisible=0;
    const int count=static_cast<int>(view.difficulties.size());
    if (count==0) return;
    if (!ctx_.ui.setSelectedId.empty()) {
        const auto at = std::find(view.difficultyIds.begin(), view.difficultyIds.end(),
                                  ctx_.ui.setSelectedId);
        if (at != view.difficultyIds.end())
            view.selected = static_cast<int>(at - view.difficultyIds.begin());
    }
    if (view.selected < 0 && !view.newDifficultyDraft)
        view.selected = ctx_.ui.setSelected < 0 ? std::max(0, view.current)
            : std::clamp(ctx_.ui.setSelected, 0, count - 1);
    view.firstVisible = std::clamp(ctx_.ui.setFirstVisible, 0,
                                   std::max(0, count - 5));
    if (ctx_.ui.setSelected < 0) {
        if (view.selected >= 0 && view.selected < view.firstVisible)
            view.firstVisible = view.selected;
        if (view.selected >= view.firstVisible + 5)
            view.firstVisible = view.selected - 4;
    }
}

bool EditorSetController::ApplyTempoMap(
    const std::vector<core::TempoMarker>& markers) {
    if (ctx_.files.HasDirtyParked()) {
        Notice("SAVE OR CLOSE UNSAVED COMPARISON CHARTS BEFORE CHANGING BPM",
               true);
        return false;
    }
    std::string error;
    if (!core::ValidTempoMap(markers, error)) {
        Notice(error, true);
        return false;
    }
    // Validate an isolated draft BEFORE touching the shared manifest:
    // no note timestamps or current editor history may be destroyed.
    core::ChartEditor validation;
    validation.Load(ctx_.editor.Data());
    if (ctx_.editor.HasSongDuration() &&
        !validation.SetSongDuration(ctx_.editor.SongDurationSeconds())) {
        Notice("INVALID AUDIO DURATION", true);
        return false;
    }
    if (!validation.SetTempoMap(markers)) {
        Notice("BPM CHANGE WOULD MERGE OR STRAND NOTES", true);
        return false;
    }
    const auto& songs = ctx_.library.Songs();
    const auto folder = ctx_.files.ActiveSetFolder();
    const auto it = std::find_if(songs.begin(), songs.end(),
        [&](const LibrarySong& song) {
            return song.managed && song.folder == folder;
        });
    const bool managed = it != songs.end();
    if (managed) {
        const int index = static_cast<int>(it - songs.begin());
        if (!ctx_.library.SetSongTempoMap(index, markers,
                                          &ctx_.editor.Data(), error)) {
            Notice(error, true);
            return false;
        }
    }
    const int oldTicks = ctx_.editor.Data().route.ticksPerBeat;
    if (!ctx_.editor.SetTempoMap(markers)) {
        Notice("UNEXPECTED EDITOR TEMPO PROJECTION FAILURE", true);
        return false;
    }
    if (ctx_.editor.Data().route.ticksPerBeat != oldTicks)
        ctx_.ui.rangeFirst = ctx_.ui.rangeLast = -1;
    ctx_.ui.draggingTimeline = false;
    ctx_.files.DropCleanParked();
    Notice(managed ? "TEMPO MAP UPDATED FOR SONG SET"
                   : "DRAFT TEMPO MAP UPDATED");
    return true;
}

bool EditorSetController::SyncSongTiming(EditorHistoryOperation operation) {
    const auto folder = ctx_.files.ActiveSetFolder();
    const auto& songs = ctx_.library.Songs();
    const auto it = std::find_if(songs.begin(), songs.end(),
        [&](const LibrarySong& song) {
            return song.managed && song.folder == folder;
        });
    if (it == songs.end()) return true;
    const auto tempo = core::EffectiveTempoMap(
        ctx_.editor.Data().route, ctx_.editor.Data().offsetSeconds);
    if (tempo == it->tempoMap) return true;
    if (ctx_.files.HasDirtyParked()) {
        const bool restored = operation == EditorHistoryOperation::Undo
            ? ctx_.editor.Redo() : ctx_.editor.Undo();
        Notice(restored
            ? "SAVE OR CLOSE UNSAVED COMPARISON CHARTS BEFORE CHANGING BPM"
            : "UNSAVED COMPARISON CHART BLOCKED BPM (UNDO FAILED)", true);
        return false;
    }
    std::string error;
    if (!ctx_.library.SetSongTempoMap(
            static_cast<int>(it - songs.begin()), tempo,
            &ctx_.editor.Data(), error)) {
        // A failed publish must leave the editor exactly as it was before
        // this action. Calling Undo() after the user's Undo would instead
        // roll back an unrelated older edit and corrupt the working state.
        const bool restored = operation == EditorHistoryOperation::Undo
            ? ctx_.editor.Redo() : ctx_.editor.Undo();
        Notice(restored ? error : error + " (EDITOR HISTORY RESTORE FAILED)",
               true);
        return false;
    }
    ctx_.ui.setSelected = -1;
    ctx_.files.DropCleanParked();
    Notice("SONG SET TEMPO MAP UPDATED");
    return true;
}

void EditorSetController::Notice(const std::string& message, bool failed) {
    ctx_.editorStatus = (failed ? "SET FAILED: " : "SET: ") + message;
    ctx_.ui.feedback = ctx_.editorStatus;
    ctx_.ui.feedbackError = failed;
}

bool EditorSetController::CommitMetadata(
    EditorSetField field, const std::string& rawValue,
    const std::string& expectedSetId) {
    if (field == EditorSetField::None) return false;
    const EditorSetView view = View();
    if (!view.managed || view.id != expectedSetId) {
        Notice("SONG SET CHANGED; REFRESH THE LIBRARY BEFORE EDITING", true);
        return false;
    }
    const auto& songs = ctx_.library.Songs();
    const auto it = std::find_if(songs.begin(), songs.end(),
        [&](const LibrarySong& set) {
            return set.managed && set.id == view.id &&
                   set.folder == ctx_.files.ActiveSetFolder();
        });
    if (it == songs.end()) {
        Notice("SONG SET NOT FOUND", true);
        return false;
    }
    std::string title = view.title;
    std::string artist = view.artist;
    std::string mapper = view.mapper;
    std::vector<std::string> tags = view.tags;
    const std::string value = TrimWhitespace(rawValue);
    switch (field) {
        case EditorSetField::Title: title = value; break;
        case EditorSetField::Artist: artist = value; break;
        case EditorSetField::Mapper: mapper = value; break;
        case EditorSetField::Tags:
            // A no-op edit must not split an existing legacy multiword tag.
            if(rawValue!=FormatSongSetTags(view.tags))tags=ParseSongSetTags(rawValue);
            break;
        case EditorSetField::None: return false;
    }
    std::string error;
    if (!ctx_.library.SetSongMetadata(
            static_cast<int>(it - songs.begin()),
            title, artist, mapper, tags, error)) {
        Notice(error, true);
        return false;
    }
    Notice("SONG SET METADATA SAVED");
    return true;
}

bool EditorSetController::FocusDifficulty(int index) {
    const EditorSetView view = View();
    if (index < 0 || index >= static_cast<int>(view.difficulties.size()) ||
        index >= static_cast<int>(view.comparisonOptions.size()))
        return false;
    const auto& id = view.difficultyIds[static_cast<std::size_t>(index)];
    const bool activate = ctx_.ui.setSelectedId == id;
    ctx_.ui.setSelectedId = id;
    ctx_.ui.setSelected = index;
    ctx_.ui.setupDraftSelected = false;
    if (activate) Request(EditorSetAction::Open);
    return true;
}

void EditorSetController::ClickDraft(double& now) {
    if (!ctx_.chartPath.empty()) return;
    const bool activate = ctx_.ui.setupDraftSelected;
    ctx_.ui.setSelectedId.clear();
    ctx_.ui.setSelected = -1;
    ctx_.ui.setupDraftSelected = true;
    if (activate) EnterChart(now);
}

bool EditorSetController::SelectDifficultyId(const std::string& id) {
    const auto view = View();
    const auto it = std::find(view.difficultyIds.begin(), view.difficultyIds.end(), id);
    return it != view.difficultyIds.end() &&
        FocusDifficulty(static_cast<int>(it - view.difficultyIds.begin()));
}

bool EditorSetController::CommitDifficultyTitle(const std::string& value, double& now) {
    const auto view = View();
    if (view.selected >= 0 && view.selected != view.current) {
        const auto file = view.comparisonOptions[static_cast<std::size_t>(view.selected)].file;
        std::string error;
        if (!ctx_.files.RenameInactiveDifficulty(file, value, error)) {
            Notice(error, true);
            return false;
        }
        Notice("DIFFICULTY NAME UPDATED");
        return true;
    }
    if (value == ctx_.editor.Data().title) return true;
    const bool persist = view.current >= 0 && !ctx_.editor.Dirty();
    if (!ctx_.editor.SetTitle(value)) {
        Notice("INVALID DIFFICULTY NAME", true);
        return false;
    }
    if (persist && !ctx_.files.Save(false, now)) {
        Notice("RENAME NOT SAVED - RETRY CTRL+S", true);
        return false;
    }
    Notice(persist ? "DIFFICULTY RENAMED" : "DIFFICULTY NAME CHANGED - CTRL+S TO SAVE");
    return true;
}

bool EditorSetController::EnterChart(double& now) {
    const auto view = View();
    if (view.selected >= 0) {
        Request(EditorSetAction::Open);
        return !HasPending() && ctx_.ui.tab == EditorTab::Route;
    }
    if (!ctx_.editor.HasSongDuration()) {
        Notice("ATTACH AUDIO FIRST", true);
        return false;
    }
    if (ctx_.files.ActiveSetFolder().empty()) {
        if (!ctx_.files.Save(false, now)) {
            Notice("CANNOT CREATE SONG SET - CHECK AUDIO AND TRY AGAIN", true);
            return false;
        }
        Notice("SONG SET CREATED");
    }
    ctx_.ui.tab = EditorTab::Route;
    ctx_.ui.comparisonPickerOpen = false;
    ctx_.ui.rateDropdownOpen = false;
    return true;
}

void EditorSetController::HandleControls(const EditorControls& input) {
    if (pending_) return;
    auto& ui = ctx_.ui;
    const Vector2 mouse = input.mouse;
    const bool clicked = input.mouseClick;
    if (ui.tab == EditorTab::Route) {
        if (ui.active != EditorField::None) return;
        if (input.compareAction == ComparePickerAction::Select &&
            ui.comparisonPickerOpen &&
            EditorComparisonIndex(View(),input.compareFile) >= 0 &&
            HasEditorComparison(ui,input.compareFile)) {
            ctx_.files.RequestCloseComparison(input.compareFile);
            return;
        }
        if (input.mouseClick && input.compareAction == ComparePickerAction::None) {
            const EditorSetView view = View();
            // A preview click changes focus; this frame must not also edit
            // the old chart. The top ruler and controls subsequently use
            // the newly focused ChartEditor and its independent history.
            if (!ui.comparisonPickerOpen) {
                const int count = 1 + static_cast<int>(ui.comparisonFiles.size());
                const int focusedSlot = std::clamp(ui.comparisonFocusedSlot, 0,
                                                    count - 1);
                for (int i = 0; i < count; ++i) {
                    if (i == focusedSlot ||
                        !detail::Hit(detail::ComparisonPreviewBounds(ui, count, i),
                                     input.mouse)) continue;
                    const int refIndex = ComparisonReferenceIndexForSlot(
                        i, focusedSlot);
                    const fs::path chosen = ui.comparisonFiles[
                        static_cast<std::size_t>(refIndex)];
                    std::string problem;
                    if (!ctx_.files.FocusChart(chosen, problem))
                        Notice(problem, true);
                    return;
                }
            } else if (!input.nativeChrome) {
                for (int row = 0; row < 5; ++row) {
                    if (!detail::Hit(detail::ComparePickerRow(ui, row),
                                     input.mouse)) continue;
                    const int index = ui.comparisonPickerFirst + row;
                    if (index < 0 ||
                        index >= static_cast<int>(view.comparisonOptions.size()))
                        break;
                    const fs::path file = view.comparisonOptions[
                        static_cast<std::size_t>(index)].file;
                    if (HasEditorComparison(ui, file)) {
                        ctx_.files.RequestCloseComparison(file);
                        return;
                    }
                    break;
                }
            }
        }
        HandleEditorComparisonControls(ui,FrameView(),input);
        return;
    }
    if (ui.tab != EditorTab::Set && ui.tab != EditorTab::Audio) return;
    if (ui.tab == EditorTab::Set && !input.nativeChrome) {
        const EditorSetField hovered = clicked
            ? detail::ClickedSetMetadataField(mouse)
            : EditorSetField::None;
        if (ui.editingSetField != EditorSetField::None) {
            if (input.escape) {
                ui.editingSetField = EditorSetField::None;
                ui.setFieldBuffer.clear();
                ui.editingSetId.clear();
                ui.feedback.clear();
                return;
            }
            if (input.backspace) {
                if (ui.setFieldReplaceOnType) ui.setFieldBuffer.clear();
                else core::utf8::PopBack(ui.setFieldBuffer);
                ui.setFieldReplaceOnType = false;
            }
            if (!input.typedUtf8.empty()) {
                std::string next = ui.setFieldReplaceOnType
                    ? "" : ui.setFieldBuffer;
                const bool tags=ui.editingSetField==EditorSetField::Tags;
                const auto limit=tags?kMaxSongTagEditorCharacters:kMaxSongMetadataCharacters;
                std::string incoming=input.typedUtf8;
                if(tags)for(auto& ch:incoming)if(ch=='\n'||ch=='\r'||ch=='\t')ch=' ';
                if (core::utf8::AppendLimited(next,incoming,limit,4*limit)) {
                    ui.setFieldBuffer = std::move(next);
                    ui.setFieldReplaceOnType = false;
                }
            }
            const bool commit = input.enter || input.tab ||
                (clicked && hovered != ui.editingSetField);
            if (!commit) return;
            if (!CommitMetadata(ui.editingSetField, ui.setFieldBuffer,
                                ui.editingSetId)) return;
            ui.editingSetField = EditorSetField::None;
            ui.setFieldBuffer.clear();
            ui.editingSetId.clear();
            if (hovered != EditorSetField::None) {
                const EditorSetView updated = View();
                ui.editingSetField = hovered;
                ui.setFieldBuffer = FieldValue(updated, hovered);
                ui.editingSetId = updated.id;
                ui.setFieldReplaceOnType = true;
            }
            return; // Never activate an unrelated button on focus loss.
        }
        if (hovered != EditorSetField::None) {
            const EditorSetView view = View();
            if (!view.managed) {
                Notice("SAVE THE SONG SET BEFORE EDITING ITS METADATA", true);
                return;
            }
            ui.editingSetField = hovered;
            ui.setFieldBuffer = FieldValue(view, hovered);
            ui.editingSetId = view.id;
            ui.setFieldReplaceOnType = true;
            ui.feedback.clear();
            return;
        }
    }
    if (input.previewMsValue) {
        int parsed = 0;
        if (!ParseSongPreviewMs(*input.previewMsValue, parsed)) {
            Notice("PREVIEW MUST BE WHOLE MS (0..3600000)", true);
            return;
        }
        EditorSetRequest request;
        request.action = EditorSetAction::SetPreviewExact;
        request.folder = ctx_.files.ActiveSetFolder();
        request.previewMs = parsed;
        Execute(request);
    }
    if ((ui.tab == EditorTab::Set || ui.tab == EditorTab::Audio) && !ui.editingSetPreview) {
        const auto& view=FrameView();
        const auto& data=ctx_.editor.Data();
        const auto fallback=(!view.managed || view.tempoMap.empty()) &&
            data.route.tempoMap.empty()?core::EffectiveTempoMap(data.route,data.offsetSeconds):
            std::vector<core::TempoMarker>{};
        const auto& tempo=view.managed && !view.tempoMap.empty()?view.tempoMap:
            (data.route.tempoMap.empty()?fallback:data.route.tempoMap);
        if (HandleTempoTable(ui, input, tempo, ctx_.editor,
                             [&](const std::vector<core::TempoMarker>& markers) {
                                 return ApplyTempoMap(markers);
                             })) {
            if (input.tempoValue) {
                ui.tempoEditingRow = -1;
                ui.tempoBuffer.clear();
            }
            return;
        }
    }
    if (ui.editingSetPreview) {
        if (input.escape) {
            ui.editingSetPreview = false;
            ui.setPreviewBuffer.clear();
            ui.feedback.clear();
            return;
        }
        if (input.backspace) {
            if (ui.setPreviewReplaceOnType) ui.setPreviewBuffer.clear();
            else if (!ui.setPreviewBuffer.empty()) ui.setPreviewBuffer.pop_back();
            ui.setPreviewReplaceOnType = false;
        }
        for (unsigned char ch : input.typedUtf8) {
            if (ui.setPreviewReplaceOnType) {
                ui.setPreviewBuffer.clear();
                ui.setPreviewReplaceOnType = false;
            }
            // Invalid pasted punctuation stays visible and fails validation.
            if (ui.setPreviewBuffer.size() < 24)
                ui.setPreviewBuffer.push_back(static_cast<char>(ch));
        }
        if (input.enter ||
            (clicked && !CheckCollisionPointRec(mouse, detail::kAudioPreviewMs))) {
            int parsed = 0;
            if (!ParseSongPreviewMs(ui.setPreviewBuffer, parsed)) {
                Notice("PREVIEW MUST BE WHOLE MS (0..3600000)", true);
                return;
            }
            EditorSetRequest request;
            request.action = EditorSetAction::SetPreviewExact;
            request.folder = ctx_.files.ActiveSetFolder();
            request.previewMs = parsed;
            if (!Execute(request)) return; // Keep the text for correction.
            ui.editingSetPreview = false;
            ui.setPreviewBuffer.clear();
            ui.setPreviewReplaceOnType = false;
            if (clicked && !input.nativeChrome)
                ui.tab = detail::ClickedTab(mouse, ui.tab);
        }
        return;
    }
    // Only a manually typed preview position is editable in AUDIO.
    if (ui.tab == EditorTab::Set || ui.tab == EditorTab::Audio) {
        if (!input.nativeChrome && clicked && ui.active == EditorField::None &&
            CheckCollisionPointRec(mouse, detail::kAudioPreviewMs)) {
            const EditorSetView view = View();
            if (!view.managed) {
                Notice("SAVE SONG FIRST (CTRL+S)", true);
                return;
            }
            ui.editingSetPreview = true;
            ui.setPreviewReplaceOnType = true;
            ui.setPreviewBuffer = std::to_string(view.previewStartMs);
            ui.feedback = "PREVIEW MS / CTRL+V PASTE / ENTER SAVE / ESC CANCEL";
            ui.feedbackError = false;
            return;
        }
        if (ui.tab == EditorTab::Audio) return;
    }
    if (input.nativeChrome) return;
    const auto& view=FrameView();
    const int count = static_cast<int>(view.difficulties.size());
    const float wheel = input.mouseWheel;
    if (wheel != 0.0f && count > 0 && detail::Hit(detail::kSetupDifficultyPanel, mouse)) {
        const int delta = wheel > 0.0f ? -1 : 1;
        ctx_.ui.setFirstVisible = std::clamp(
            view.firstVisible + delta, 0, std::max(0, count - 5));
    }
    if (!clicked) return;
    for (int row = 0; row < 5; ++row) {
        const int index = view.firstVisible + row;
        if (index >= count) break;
        if (CheckCollisionPointRec(mouse, detail::SetDifficultyRow(row))) {
            FocusDifficulty(index);
            return;
        }
    }
    const EditorSetAction action = detail::ClickedSetAction(mouse);
    if (action != EditorSetAction::None)
        Request(action);
}

void EditorSetController::Request(EditorSetAction action) {
    if (pending_ || action == EditorSetAction::None) return;
    const fs::path folder = ctx_.files.ActiveSetFolder();
    const LibrarySong* song = FindSet(ctx_.library, folder);
    EditorSetRequest request;
    request.action = action;
    request.folder = folder;
    if (action != EditorSetAction::Import &&
        action != EditorSetAction::Restore && !song) {
        Notice("SAVE YOUR SONG FIRST (CTRL+S) OR IMPORT A SONG SET", true);
        return;
    }
    if (song && (action == EditorSetAction::Open ||
                 action == EditorSetAction::Duplicate ||
                 action == EditorSetAction::DeleteDifficulty)) {
        const EditorSetView view = View();
        if (view.selected < 0 ||
            view.selected >= static_cast<int>(song->charts.size())) {
            Notice("SELECT A DIFFICULTY FIRST", true);
            return;
        }
        request.chart = song->charts[static_cast<std::size_t>(
            view.selected)].file;

    }
    const bool affectsCurrent = request.action == EditorSetAction::DeleteDifficulty &&
                                request.chart == fs::path(ctx_.chartPath);
    const auto* parked = ctx_.files.ParkedEditor(request.chart);
    const bool deletesUnsaved = action == EditorSetAction::DeleteDifficulty &&
        ((affectsCurrent && ctx_.editor.Dirty()) ||
         (parked && parked->Dirty()));
    const bool switching = action == EditorSetAction::Open &&
        request.chart != fs::path(ctx_.chartPath);
    request.discardsDraft = deletesUnsaved ||
        (ctx_.files.AnyDirty() &&
         (ReplacesDraft(action) || affectsCurrent || switching)) ||
        (action == EditorSetAction::Open && ctx_.files.HasDirtyParked());
    if (EditorSetNeedsConfirmation(request)) {
        pending_ = std::move(request);
        return;
    }
    Execute(request);
}

void EditorSetController::Confirm(bool approve, bool cancel, bool alternate) {
    if (!pending_) return;
    if (cancel) {
        pending_.reset();
        Notice("ACTION CANCELED; YOUR CHART IS UNCHANGED");
        return;
    }
    if (!approve && !alternate) return;
    if (alternate && pending_->action==EditorSetAction::ImportTaiko) {
        auto& style=pending_->taiko.style;
        switch (style) {
            case core::TaikoStyle::Musical: style=core::TaikoStyle::Flow; break;
            case core::TaikoStyle::Flow: style=core::TaikoStyle::Classic; break;
            case core::TaikoStyle::Classic: style=core::TaikoStyle::Musical; break;
        }
        return;
    }
    EditorSetRequest saved = std::move(*pending_);
    pending_.reset();
    Execute(saved);
}

void EditorSetController::ToggleTaikoGrid() {
    if (!pending_ || pending_->action!=EditorSetAction::ImportTaiko) return;
    auto& grid=pending_->taiko.grid;
    grid=grid==core::TaikoGrid::Automatic ? core::TaikoGrid::HalfSpeed : core::TaikoGrid::Automatic;
}

void EditorSetController::ToggleTaikoVariation() {
    if (!pending_ || pending_->action!=EditorSetAction::ImportTaiko ||
        pending_->taiko.style==core::TaikoStyle::Classic) return;
    auto& variation=pending_->taiko.variation;
    variation=variation==core::TaikoVariation::Transform ? core::TaikoVariation::Literal :
                                                           core::TaikoVariation::Transform;
}

bool EditorSetController::Execute(const EditorSetRequest& request) {
    const fs::path folder = request.folder;
    const LibrarySong* song = FindSet(ctx_.library, folder);
    std::string error;
    switch (request.action) {
        case EditorSetAction::OpenFolder: {
            if (!song) { error = "Song Set no longer exists."; break; }
            if (!OpenFolderInExplorer(folder, error)) break;
            Notice("SONG SET FOLDER OPENED");
            return true;
        }
        case EditorSetAction::SetPreviewExact:
        case EditorSetAction::AttachBackground:
        case EditorSetAction::RemoveBackground: {
            if (!song) { error = "Song Set no longer exists."; break; }
            const auto& all = ctx_.library.Songs();
            const auto it = std::find_if(all.begin(), all.end(),
                [&](const LibrarySong& candidate) {
                    return candidate.managed && candidate.folder == folder;
                });
            if (it == all.end()) {
                error = "Song Set no longer exists.";
                break;
            }
            const int index = static_cast<int>(std::distance(all.begin(), it));
            if (request.action == EditorSetAction::SetPreviewExact) {
                const int next = request.previewMs;
                if (!ctx_.library.SetPreviewStartMs(index, next, error)) break;
                Notice("PREVIEW FROM " + std::to_string(next) + " MS");
                return true;
            }
            if (request.action == EditorSetAction::RemoveBackground) {
                if (!ctx_.library.SetBackgroundImage(index, {}, error)) break;
                Notice("SONG BACKGROUND REMOVED");
                return true;
            }
            if (!pickers_.chooseBackground) {
                error = "Background file picker unavailable.";
                break;
            }
            const auto picked = pickers_.chooseBackground();
            if (picked.canceled) return true;
            if (picked.path.empty()) {
                error = picked.error.empty() ? "No image selected." : picked.error;
                break;
            }
            // Validate real decoded pixels BEFORE copying and publishing
            // the Song Set manifest. A valid header alone is not sufficient.
            Image candidate{};
            if (!DecodeImageAssetFile(fs::path(picked.path), candidate, error))
                break;
            UnloadImage(candidate);
            if (!ctx_.library.SetBackgroundImage(index, fs::path(picked.path), error))
                break;
            Notice("SONG BACKGROUND SAVED (ALL DIFFICULTIES)");
            return true;
        }
        case EditorSetAction::Open: {
            if (request.chart != fs::path(ctx_.chartPath) &&
                !ctx_.files.OpenFromLibrary(request.chart.wstring(), error)) break;
            ctx_.files.CloseAllComparisons();
            ctx_.ui.setSelected = -1;
            ctx_.ui.setSelectedId.clear();
            ctx_.ui.setupDraftSelected = false;
            ctx_.ui.tab = EditorTab::Route;
            Notice("DIFFICULTY OPENED - CTRL+S SAVES THIS CHART");
            return true;
        }
        case EditorSetAction::NewDifficulty: {
            if (!song) { error = "Song Set no longer exists."; break; }
            const fs::path audio = song->audioFile;
            if (!ctx_.files.NewDifficultyFromLibrary(
                    audio.wstring(), folder.wstring(), error)) break;
            ctx_.ui.tab = EditorTab::Set;
            ctx_.ui.setSelected = -1;
            ctx_.ui.active = EditorField::Title;
            ctx_.ui.buffer = ctx_.editor.Data().title;
            ctx_.ui.replaceOnType = true;
            Notice("NAME THE NEW DIFFICULTY, THEN OPEN CHART EDITOR");
            return true;
        }
        case EditorSetAction::Duplicate: {
            fs::path copied;
            if (!ctx_.library.DuplicateDifficulty(request.chart, copied, error)) break;
            if (!ctx_.files.OpenFromLibrary(copied.wstring(), error)) {
                Notice("COPY CREATED; OPEN FAILED: " + error, true);
                return false;
            }
            ctx_.ui.tab = EditorTab::Set;
            ctx_.ui.setSelected = -1;
            Notice("DIFFICULTY COPIED AND OPENED");
            return true;
        }
        case EditorSetAction::DeleteDifficulty: {
            const bool active = request.chart == fs::path(ctx_.chartPath);
            if (!ctx_.library.TrashDifficulty(request.chart, error)) break;
            ctx_.files.ForgetChart(request.chart);
            if (active) {
                const auto* updated = FindSet(ctx_.library, folder);
                if (updated && !updated->charts.empty()) {
                    const auto candidate = updated->charts.front().file;
                    if (!ctx_.files.OpenFromLibrary(candidate.wstring(), error)) {
                        // The deleted file cannot remain the active draft.
                        ctx_.files.NewDraft();
                        ctx_.ui.tab = EditorTab::Set;
                        Notice("DELETED; REOPEN NEXT DIFFICULTY: " + error, true);
                        return false;
                    }
                    ctx_.ui.tab = EditorTab::Set;
                } else {
                    ctx_.files.NewDraft();
                    ctx_.ui.tab = EditorTab::Set;
                }
            }
            ctx_.ui.setSelected = -1;
            ctx_.ui.setSelectedId.clear();
            Notice("DIFFICULTY MOVED TO TRASH - RESTORE LAST TO UNDO");
            return true;
        }
        case EditorSetAction::DeleteSongSet: {
            if (!ctx_.library.TrashSongSet(folder, error)) break;
            ctx_.files.NewDraft();
            ctx_.ui.tab = EditorTab::Set;
            Notice("SONG SET MOVED TO TRASH - RESTORE LAST TO UNDO");
            return true;
        }
        case EditorSetAction::Restore: {
            if (!ctx_.library.RestoreLastDeleted(error)) break;
            Notice("LAST DELETED ITEM RESTORED");
            return true;
        }
        case EditorSetAction::Publish: {
            if (!song || !publishAction_) {error="Online publication unavailable.";break;}
            if (ctx_.files.AnyDirty() || ctx_.chartPath.empty()) {
                error="Save all difficulties before publishing.";break;
            }
            publishAction_(folder,song->id,song->title);
            return true;
        }
        case EditorSetAction::Export: {
            if (!song) { error = "Song Set no longer exists."; break; }
            if (!pickers_.chooseExport) { error = "Export file dialog unavailable."; break; }
            const auto selected = pickers_.chooseExport(
                (song->folder.filename().wstring() + L".locuspack"));
            if (selected.canceled) return true;
            if (selected.path.empty()) {
                error = selected.error.empty() ? "No destination selected." : selected.error;
                break;
            }
            if (!ctx_.library.ExportPackage(folder, fs::path(selected.path), error))
                break;
            Notice(ctx_.editor.Dirty()
                ? "SAVED VERSION EXPORTED (UNSAVED EDITS EXCLUDED)"
                : "SONG SET EXPORTED");
            return true;
        }
        case EditorSetAction::Import: {
            if (!pickers_.chooseImport) { error="Import file dialog unavailable."; break; }
            const auto picked=pickers_.chooseImport();
            if (picked.canceled) return true;
            if (picked.paths.empty()) {
                error=picked.error.empty()?"No file selected.":picked.error; break;
            }
            EditorSetRequest next=request;
            next.importPaths=picked.paths;
            next.action=EditorSetAction::ImportTaiko;
            if (std::any_of(picked.paths.begin(),picked.paths.end(),IsOsuImport)) {
                pending_=std::move(next);
                return true;
            }
            return Execute(next);
        }
        case EditorSetAction::ImportTaiko: {
            std::optional<core::TaikoAudio> packAudio;
            const bool hadSet=song!=nullptr;
            const auto targetAudio=hadSet?song->audioFile:fs::path{};
            std::vector<fs::path> native;
            LibraryImportBatch batch;
            for (const auto& source:request.importPaths) {
                const auto ext=ImportExtension(source);
                if (!IsOsuImport(source)) { native.push_back(source); continue; }
                LibraryImportResult item;
                item.source=source;
                item.package=ext==L".osz" || !hadSet;
                if (item.package) {
                    item.indexed=ctx_.library.ImportOsuSet(source,request.taiko,item.installed,item.error);
                } else {
                    core::TaikoBeatmap map;
                    core::LoadedChart chart;
                    if (ReadOsuTaikoFile(source,map,item.error)) {
                        if (!packAudio) {
                            packAudio.emplace();
                            if (request.taiko.style==core::TaikoStyle::Musical)
                                *packAudio=AnalyzeInstalledTaikoAudio(targetAudio,request.importPaths.size()==1 ?
                                    map.notes.back().timeMs : 86400000);
                        }
                        if (core::ConvertOsuTaiko(map,request.taiko,chart,item.error,*packAudio))
                            item.indexed=ctx_.library.CreateDifficulty(targetAudio,chart,item.installed,item.error,folder);
                    }
                }
                batch.files.push_back(std::move(item));
            }
            if (!native.empty()) {
                auto ordinary=ctx_.library.ImportFiles(native,hadSet?folder:fs::path{});
                for (auto& item:ordinary.files) batch.files.push_back(std::move(item));
            }
            // Never discard a dirty workspace just to show an imported set.
            if (!ctx_.files.AnyDirty()) {
                for (const auto& item:batch.files) {
                    if (!item.indexed || (hadSet && !(item.package && IsOsuImport(item.source)))) continue;
                    auto candidate=item.installed;
                    if (item.package) {
                        const auto* set=FindSet(ctx_.library,item.installed);
                        if (!set || set->charts.empty()) continue;
                        candidate=set->charts.front().file;
                    }
                    if (ctx_.files.OpenFromLibrary(candidate.wstring(),error)) ctx_.ui.tab=EditorTab::Set;
                    else { Notice(batch.Summary()+"; OPEN FAILED: "+error,true); return false; }
                    break;
                }
            }
            for (const auto& item:batch.files) {
                if (!item.indexed) std::cerr<<"IMPORT: "<<item.source.u8string()<<": "<<item.error<<'\n';
                if (item.indexed && !item.package && IsOsuImport(item.source) && hadSet) {
                    int si=-1,di=-1;
                    if (ctx_.library.FindChart(item.installed,si,di) &&
                        ctx_.files.ActiveSetFolder()==folder) {
                        ctx_.ui.setSelectedId=ctx_.library.Songs()[si].charts[di].metadata.difficultyId;
                        ctx_.ui.setupDraftSelected=false;
                    }
                }
            }
            Notice(batch.Summary(),batch.ImportedCount()!=batch.files.size());
            return batch.ImportedCount()!=0;
        }
        case EditorSetAction::None:
            return false;
    }
    Notice(error.empty() ? "OPERATION FAILED" : error, true);
    return false;
}

} // namespace locus::app
