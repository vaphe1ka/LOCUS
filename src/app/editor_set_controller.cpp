#include "app/editor_set_controller.h"

#include "app/chart_editor_layout.h"
#include "app/editor_comparison.h"
#include "app/editor_tempo_controls.h"
#include "app/editor_file_actions.h"
#include "app/image_asset_decode.h"
#include "app/menu_ui.h"
#include "app/library_selection.h"
#include "app/open_folder.h"
#include "app/song_library.h"
#include "app/song_set_storage.h"
#include "core/chart_editor.h"
#include "core/osu_taiko.h"

#include <algorithm>
#include <chrono>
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
           request.action == EditorSetAction::DeleteSongSet ||
           request.action == EditorSetAction::WithdrawOnline ||
           request.action == EditorSetAction::RestoreOnline ||
           request.action == EditorSetAction::Publish;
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
    if (rebuild || cache.selectedId!=ui.setSelectedId) {
        UpdateViewSelection(cache.view);
        cache.selectedId=ui.setSelectedId;
    }
    cache.view.publicationStatus=publicationStatus_;
    cache.view.publicationIdentity=publicationIdentity_;
    cache.view.publicationButton=publicationButton_;
    cache.view.publicationEnabled=publicationEnabled_;
    cache.view.publicationQueueAction=publicationQueueAction_;
    cache.view.visibilityEnabled=visibilityEnabled_;
    cache.view.visibilityButton=visibilityButton_;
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
    view.captureComparison=[library=&ctx_.library,folder](
            const fs::path& file)->EditorSetView::ComparisonReader {
        int song=-1,chart=-1;
        if (!library->FindChart(file,song,chart) ||
            library->Songs()[static_cast<std::size_t>(song)].folder!=folder) return {};
        const auto record=library->Songs()[static_cast<std::size_t>(song)].charts[
            static_cast<std::size_t>(chart)];
        return [record](core::LoadedChart& result,std::string& error) {
            return record.CopyPayload(result,error);
        };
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
    const int count=static_cast<int>(view.difficulties.size());
    if (count==0) return;
    if (!ctx_.ui.setSelectedId.empty()) {
        const auto at = std::find(view.difficultyIds.begin(), view.difficultyIds.end(),
                                  ctx_.ui.setSelectedId);
        if (at != view.difficultyIds.end())
            view.selected = static_cast<int>(at - view.difficultyIds.begin());
    }
    if(view.selected<0 && !view.newDifficultyDraft)
        view.selected=std::max(0,view.current);
}

bool EditorSetController::ApplyTempoMap(const std::vector<core::TempoMarker>& markers) {
    if (MutationBusy() || ImportBusy() || ctx_.files.Busy()) return false;
    if (ctx_.files.HasDirtyParked()) {
        Notice("SAVE OR CLOSE UNSAVED COMPARISON CHARTS BEFORE CHANGING BPM",true);
        return false;
    }
    std::string error;
    if (!core::ValidTempoMap(markers,error)) { Notice(error,true); return false; }
    const auto& songs=ctx_.library.Songs();
    const auto folder=ctx_.files.ActiveSetFolder();
    const auto it=std::find_if(songs.begin(),songs.end(),[&](const auto& song) {
        return song.managed && song.folder==folder;
    });
    if (it==songs.end()) {
        // A purely local draft has no shared disk transaction.
        const int oldTicks=ctx_.editor.Data().route.ticksPerBeat;
        if (!ctx_.editor.SetTempoMap(markers)) {
            Notice("BPM CHANGE WOULD MERGE OR STRAND NOTES",true);
            return false;
        }
        if (ctx_.editor.Data().route.ticksPerBeat!=oldTicks)
            ctx_.ui.rangeFirst=ctx_.ui.rangeLast=-1;
        ctx_.ui.draggingTimeline=false;
        ctx_.files.DropCleanParked();
        Notice("DRAFT TEMPO MAP UPDATED");
        return true;
    }
    if (it->tempoMap==markers &&
        core::EffectiveTempoMap(ctx_.editor.Data().route,ctx_.editor.Data().offsetSeconds)==markers)
        return true;
    // The full authored payload is captured once. Validate its reprojection
    // and every installed difficulty on the worker before writing the manifest.
    auto draft=ctx_.editor.Data();
    const double duration=ctx_.editor.HasSongDuration()?ctx_.editor.SongDurationSeconds():0.0;
    if (!StartMutation(static_cast<int>(it-songs.begin()),
        [draft=std::move(draft),markers,duration](SongLibrary& snapshot,std::string& error) {
            core::ChartEditor validation;
            validation.Load(draft);
            if (duration>0.0 && !validation.SetSongDuration(duration)) {
                error="INVALID AUDIO DURATION"; return false;
            }
            if (!validation.SetTempoMap(markers)) {
                error="BPM CHANGE WOULD MERGE OR STRAND NOTES"; return false;
            }
            return snapshot.SetSongTempoMap(0,markers,&draft,error);
        },"TEMPO MAP UPDATED FOR SONG SET")) return false;
    mutationTempo_=markers;
    return true;
}

bool EditorSetController::SyncSongTiming(EditorHistoryOperation operation) {
    if (MutationBusy() || ImportBusy() || ctx_.files.Busy()) return false;
    const auto folder=ctx_.files.ActiveSetFolder();
    const auto& songs=ctx_.library.Songs();
    const auto it=std::find_if(songs.begin(),songs.end(),[&](const auto& song) {
        return song.managed && song.folder==folder;
    });
    if (it==songs.end()) return true;
    const auto tempo=core::EffectiveTempoMap(ctx_.editor.Data().route,ctx_.editor.Data().offsetSeconds);
    if (tempo==it->tempoMap) return true;
    const auto reverse=[&] {
        return operation==EditorHistoryOperation::Undo?ctx_.editor.Redo():ctx_.editor.Undo();
    };
    if (ctx_.files.HasDirtyParked()) {
        Notice(reverse()?"SAVE OR CLOSE UNSAVED COMPARISON CHARTS BEFORE CHANGING BPM":
            "UNSAVED COMPARISON CHART BLOCKED BPM (UNDO FAILED)",true);
        return false;
    }
    auto draft=ctx_.editor.Data();
    if (!StartMutation(static_cast<int>(it-songs.begin()),
        [draft=std::move(draft),tempo](SongLibrary& snapshot,std::string& error) {
            return snapshot.SetSongTempoMap(0,tempo,&draft,error);
        },"SONG SET TEMPO MAP UPDATED")) {
        if (!reverse()) Notice("EDITOR HISTORY RESTORE FAILED",true);
        return false;
    }
    mutationTempo_=tempo;
    mutationHistory_=operation;
    return true;
}

bool EditorSetController::FinishTempoMutation(bool committed,std::string& error) {
    if (!mutationTempo_) return true;
    auto tempo=std::move(*mutationTempo_);
    mutationTempo_.reset();
    const auto history=mutationHistory_;
    mutationHistory_.reset();
    if (!committed) {
        if (history) {
            const bool restored=*history==EditorHistoryOperation::Undo?
                ctx_.editor.Redo():ctx_.editor.Undo();
            if (!restored) error+=" (EDITOR HISTORY RESTORE FAILED)";
        }
        return true;
    }
    if (!history) {
        const int oldTicks=ctx_.editor.Data().route.ticksPerBeat;
        if (!ctx_.editor.SetTempoMap(tempo)) {
            error="TEMPO SAVED ON DISK; EDITOR PROJECTION FAILED; REOPEN CHART";
            return false;
        }
        if (ctx_.editor.Data().route.ticksPerBeat!=oldTicks)
            ctx_.ui.rangeFirst=ctx_.ui.rangeLast=-1;
    }
    ctx_.ui.draggingTimeline=false;
    ctx_.files.DropCleanParked();
    return true;
}

void EditorSetController::Notice(const std::string& message, bool failed) {
    ctx_.editorStatus = (failed ? "SET FAILED: " : "SET: ") + message;
    ctx_.ui.feedback = ctx_.editorStatus;
    ctx_.ui.feedbackError = failed;
}

bool EditorSetController::StartMutation(int index,SetWrite write,std::string success,bool readOnly) {
    if (MutationBusy() || ImportBusy() || ctx_.files.Busy() || pending_) return false;
    try {
        auto snapshot=ctx_.library.SnapshotSet(index);
        if (snapshot.Songs().size()!=1 || !snapshot.Songs().front().managed) {
            Notice("SONG SET NO LONGER EXISTS",true);
            return false;
        }
        if (!readOnly) ctx_.library.MarkDiskMutation();
        mutationReadOnly_=readOnly;
        mutationRevision_=ctx_.library.Revision();
        mutationEpoch_=ctx_.library.DiskMutationEpoch();
        mutationSuccess_=std::move(success);
        mutationTempo_.reset();
        mutationHistory_.reset();
        mutation_=std::async(std::launch::async,
            [snapshot=std::move(snapshot),write=std::move(write)]() mutable {
                MutationOutcome result{std::move(snapshot)};
                try { result.committed=write(result.snapshot,result.error); }
                catch (const std::exception& e) { result.error=e.what(); }
                catch (...) { result.error="Unexpected Song Set write failure."; }
                return result;
            });
        Notice(readOnly?"EXPORTING SAVED SONG SET...":"UPDATING SONG SET...");
        return true;
    } catch (const std::exception& e) { Notice(e.what(),true); }
    return false;
}

bool EditorSetController::StartStructuralMutation(const EditorSetRequest& request,int songIndex) {
    if (MutationBusy() || ImportBusy() || ctx_.files.Busy() || pending_) return false;
    try {
        auto snapshot=ctx_.library.SnapshotSet(songIndex);
        if (request.action!=EditorSetAction::Restore &&
            (snapshot.Songs().size()!=1 || !snapshot.Songs().front().managed)) {
            Notice("SONG SET NO LONGER EXISTS",true);
            return false;
        }
        ctx_.library.MarkDiskMutation();
        mutationRevision_=ctx_.library.Revision();
        mutationEpoch_=ctx_.library.DiskMutationEpoch();
        mutationReadOnly_=false;
        mutationTempo_.reset();
        mutationHistory_.reset();
        mutation_=std::async(std::launch::async,[snapshot=std::move(snapshot),request]() mutable {
            MutationOutcome result{std::move(snapshot)};
            result.structural=request;
            auto& library=result.snapshot;
            try {
                switch (request.action) {
                    case EditorSetAction::Duplicate:
                        result.committed=library.DuplicateDifficultyOnDisk(request.chart,result.created,result.error);
                        break;
                    case EditorSetAction::DeleteDifficulty:
                        result.committed=library.TrashDifficultyOnDisk(request.chart,result.error);
                        break;
                    case EditorSetAction::DeleteSongSet:
                        result.committed=library.TrashSongSetOnDisk(request.folder,result.error);
                        break;
                    case EditorSetAction::Restore:
                        result.committed=library.RestoreLastDeletedOnDisk(result.error);
                        break;
                    default: result.error="Invalid structural operation.";return result;
                }
                if (!result.committed) return result;
                // Start with the derived persistent cache, not a full copy
                // of the UI catalog or a one-set index missing other sets.
                SongLibrary scanned(library.Root());
                std::string notice;
                if (!scanned.Refresh(notice,nullptr,true)) {
                    result.error="OPERATION COMMITTED; LIBRARY RESCAN FAILED: "+notice;
                    return result;
                }
                result.catalogReady=true;
                if (request.action==EditorSetAction::Duplicate) {
                    int s=-1,c=-1;
                    if (!scanned.FindChart(result.created.file,s,c) ||
                        scanned.Songs()[s].charts[c].metadata.difficultyId!=result.created.difficultyId ||
                        scanned.Songs()[s].charts[c].indexedContentFingerprint!=result.created.fingerprint)
                        result.error="COPY CREATED; ITS GENERATION CHANGED BEFORE INDEXING";
                }
                result.snapshot=std::move(scanned);
            } catch (const std::exception& e) { result.error=e.what(); }
            catch (...) { result.error="Unexpected library operation failure."; }
            return result;
        });
        Notice("UPDATING SONG LIBRARY...");
        return true;
    } catch (const std::exception& e) { Notice(e.what(),true); }
    return false;
}

bool EditorSetController::FinishStructuralMutation(MutationOutcome result) {
    const auto request=std::move(*result.structural);
    const bool current=ctx_.library.Revision()==mutationRevision_ &&
        ctx_.library.DiskMutationEpoch()==mutationEpoch_;
    const auto bookmark=CaptureLibrarySelection(ctx_.library,ctx_.libraryUi);
    ctx_.library.MarkDiskMutation();
    if (!result.committed) {
        Notice(result.error.empty()?"LIBRARY OPERATION FAILED":result.error,true);
        return false;
    }
    const bool adopted=current && result.catalogReady &&
        ctx_.library.PublishScannedIndex(std::move(result.snapshot));
    if (adopted)
        RestoreLibrarySelection(ctx_.library,ctx_.libraryUi,bookmark,ctx_.libraryUi.notice,ctx_.menuStatus);
    std::string error;
    if (request.action==EditorSetAction::DeleteSongSet) {
        ctx_.files.NewDraft();
    } else if (request.action==EditorSetAction::DeleteDifficulty) {
        const bool active=request.chart==fs::path(ctx_.chartPath);
        ctx_.files.ForgetChart(request.chart);
        ctx_.ui.setSelectedId.clear();
        if (active) {
            // The deleted document must not be offered as a writable
            // draft, even if the post-commit scan/open fails or is cancelled.
            ctx_.files.NewDraft();
            if (adopted) {
                const auto* set=FindSet(ctx_.library,request.folder);
                if (set && !set->charts.empty() &&
                    !ctx_.files.RequestOpenFromLibrary(set->charts.front().file.wstring(),EditorTab::Set,error))
                    result.error="DELETED; OPEN FAILED: "+error;
            }
        }
    } else if (request.action==EditorSetAction::Duplicate && adopted && result.error.empty()) {
        if (!ctx_.files.RequestOpenFromLibrary(result.created.file.wstring(),EditorTab::Set,error))
            result.error="COPY CREATED; OPEN FAILED: "+error;
    }
    if (!adopted) {
        Notice(result.error.empty()?"OPERATION COMMITTED; RESCANNING LIBRARY":result.error,true);
        return true;
    }
    if (!result.error.empty()) { Notice(result.error,true);return false; }
    switch (request.action) {
        case EditorSetAction::Duplicate: Notice("DIFFICULTY COPIED");break;
        case EditorSetAction::DeleteDifficulty: Notice("DIFFICULTY MOVED TO TRASH - RESTORE LAST TO UNDO");break;
        case EditorSetAction::DeleteSongSet: Notice("SONG SET MOVED TO TRASH - RESTORE LAST TO UNDO");break;
        case EditorSetAction::Restore: Notice("LAST DELETED ITEM RESTORED");break;
        default: break;
    }
    return false;
}

bool EditorSetController::PollMutation() {
    if (!MutationBusy() ||
        mutation_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return false;
    try {
        auto result=mutation_.get();
        if (result.structural) return FinishStructuralMutation(std::move(result));
        if (mutationReadOnly_) {
            Notice(result.committed?mutationSuccess_:result.error.empty()?"EXPORT FAILED":result.error,
                !result.committed);
            return false; // export cannot mutate catalog or authored drafts
        }
        const bool editorReady=FinishTempoMutation(result.committed,result.error);
        if (!result.committed) {
            ctx_.library.MarkDiskMutation();
            Notice(result.error.empty()?"SONG SET WRITE FAILED":result.error,true);
            return false;
        }
        const auto bookmark=CaptureLibrarySelection(ctx_.library,ctx_.libraryUi);
        if (!ctx_.library.PublishSetUpdate(std::move(result.snapshot),mutationRevision_,mutationEpoch_)) {
            ctx_.library.MarkDiskMutation();
            Notice("SONG SET SAVED ON DISK; RESCANNING CHANGED LIBRARY",true);
            return true;
        }
        RestoreLibrarySelection(ctx_.library,ctx_.libraryUi,bookmark,ctx_.libraryUi.notice,ctx_.menuStatus);
        Notice(editorReady?mutationSuccess_:result.error,!editorReady);
        return false;
    } catch (const std::exception& e) {
        ctx_.library.MarkDiskMutation();
        std::string error=e.what();
        FinishTempoMutation(false,error);
        Notice(error,true);
    } catch (...) {
        ctx_.library.MarkDiskMutation();
        std::string error="UNEXPECTED SONG SET WORKER FAILURE";
        FinishTempoMutation(false,error);
        Notice(error,true);
    }
    return true;
}

bool EditorSetController::CommitMetadata(
    EditorSetField field, const std::string& rawValue,
    const std::string& expectedSetId) {
    if (field==EditorSetField::None || MutationBusy() || ImportBusy() || ctx_.files.Busy()) return false;
    const auto& view=FrameView();
    if (!view.managed || view.id != expectedSetId) {
        Notice("SONG SET CHANGED; REFRESH THE LIBRARY BEFORE EDITING", true);
        return false;
    }
    const auto& songs = ctx_.library.Songs();
    const auto folder=ctx_.files.ActiveSetFolder();
    const auto it = std::find_if(songs.begin(), songs.end(),
        [&](const LibrarySong& set) {
            return set.managed && set.id == view.id && set.folder==folder;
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
    return StartMutation(static_cast<int>(it-songs.begin()),
        [title=std::move(title),artist=std::move(artist),mapper=std::move(mapper),tags=std::move(tags)]
        (SongLibrary& snapshot,std::string& error) {
            return snapshot.SetSongMetadata(0,title,artist,mapper,tags,error);
        },"SONG SET METADATA SAVED");
}

bool EditorSetController::SelectDifficultyId(const std::string& id) {
    if(id.empty()) return false;
    const auto& view=FrameView();
    if(std::find(view.difficultyIds.begin(),view.difficultyIds.end(),id)==view.difficultyIds.end())
        return false;
    const bool activate=ctx_.ui.setSelectedId==id;
    ctx_.ui.setSelectedId=id;
    ctx_.ui.setupDraftSelected=false;
    if(activate) Request(EditorSetAction::Open);
    return true;
}

void EditorSetController::ClickDraft(double& now) {
    if (!ctx_.chartPath.empty()) return;
    const bool activate = ctx_.ui.setupDraftSelected;
    ctx_.ui.setSelectedId.clear();
    ctx_.ui.setupDraftSelected = true;
    if (activate) EnterChart(now);
}

bool EditorSetController::CommitDifficultyTitle(const std::string& value, double& now) {
    const auto& view=FrameView();
    if (view.selected >= 0 && view.selected != view.current) {
        const auto file = view.comparisonOptions[static_cast<std::size_t>(view.selected)].file;
        std::string error;
        if (!ctx_.files.RequestRenameInactive(file,value,error)) {
            Notice(error, true);
            return false;
        }
        Notice(ctx_.files.Saving()?"SAVING DIFFICULTY NAME":"DIFFICULTY NAME UPDATED");
        return true;
    }
    if (value == ctx_.editor.Data().title) return true;
    const bool persist = view.current >= 0 && !ctx_.editor.Dirty();
    if (!ctx_.editor.SetTitle(value)) {
        Notice("INVALID DIFFICULTY NAME", true);
        return false;
    }
    if (persist && !ctx_.files.RequestSave(false,now)) {
        Notice("RENAME NOT SAVED - RETRY CTRL+S",true);
        return false;
    }
    Notice(persist?"SAVING DIFFICULTY NAME":"DIFFICULTY NAME CHANGED - CTRL+S TO SAVE");
    return true;
}

bool EditorSetController::EnterChart(double& now) {
    const auto& view=FrameView();
    if (view.selected >= 0) {
        Request(EditorSetAction::Open);
        return !HasPending() && (ctx_.files.Loading() || ctx_.ui.tab==EditorTab::Route);
    }
    if (!ctx_.editor.HasSongDuration()) {
        Notice("ATTACH AUDIO FIRST", true);
        return false;
    }
    if (ctx_.files.ActiveSetFolder().empty()) {
        if (!ctx_.files.RequestSave(false,now,EditorTab::Route)) {
            Notice("CANNOT CREATE SONG SET - CHECK AUDIO AND TRY AGAIN",true);
            return false;
        }
        Notice("CREATING SONG SET");
        return true; // switch tabs only when the worker commit succeeds
    }
    ctx_.ui.tab = EditorTab::Route;
    ctx_.ui.comparisonPickerOpen = false;
    return true;
}

void EditorSetController::HandleControls(const EditorControls& input) {
    if (pending_ || MutationBusy() || ctx_.files.Busy()) return;
    auto& ui = ctx_.ui;
    if (ui.tab == EditorTab::Route) {
        if (input.compareAction == ComparePickerAction::Select &&
            ui.comparisonPickerOpen &&
            EditorComparisonIndex(FrameView(),input.compareFile) >= 0 &&
            HasEditorComparison(ui,input.compareFile)) {
            ctx_.files.RequestCloseComparison(input.compareFile);
            return;
        }
        if (input.mouseClick && input.compareAction == ComparePickerAction::None) {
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
                    if (!ctx_.files.RequestFocusChart(chosen,problem))
                        Notice(problem, true);
                    return;
                }
            }
        }
        HandleEditorComparisonControls(ui,FrameView(),input);
        return;
    }
    if (ui.tab != EditorTab::Set) return;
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
        return;
    }
    if (input.tempoValue || input.tempoAdd || input.tempoRemove) {
        const auto& view=FrameView();
        const auto& data=ctx_.editor.Data();
        const auto fallback=(!view.managed || view.tempoMap.empty()) &&
            data.route.tempoMap.empty()?core::EffectiveTempoMap(data.route,data.offsetSeconds):
            std::vector<core::TempoMarker>{};
        const auto& tempo=view.managed && !view.tempoMap.empty()?view.tempoMap:
            (data.route.tempoMap.empty()?fallback:data.route.tempoMap);
        HandleTempoTable(ui,input,tempo,ctx_.editor,
            [&](const std::vector<core::TempoMarker>& markers) {
                return ApplyTempoMap(markers);
            });
    }
}

void EditorSetController::Request(EditorSetAction action) {
    // Queue controls operate on the saved immutable archive, never the
    // current editor draft or its dirty/save status.
    if(action==EditorSetAction::Publish&&publicationQueueAction_){
        if(publicationEnabled_&&publishAction_)publishAction_({},{},{});
        return;
    }
    if (pending_ || MutationBusy() || ctx_.files.Busy() || action==EditorSetAction::None) return;
    const fs::path folder = ctx_.files.ActiveSetFolder();
    const LibrarySong* song = FindSet(ctx_.library, folder);
    EditorSetRequest request;
    request.action = action;
    request.folder = folder;
    if(action==EditorSetAction::WithdrawOnline||action==EditorSetAction::RestoreOnline){
        if(!song||!visibilityEnabled_||!visibilityAction_||
            (action==EditorSetAction::RestoreOnline)!=(visibilityButton_=="RESTORE ONLINE"))return;
        request.visibilityRevision=visibilityRevision_;request.setId=song->id;
        pending_=std::move(request);return;
    }
    if (action != EditorSetAction::Import &&
        action != EditorSetAction::Restore && !song) {
        Notice("SAVE YOUR SONG FIRST (CTRL+S) OR IMPORT A SONG SET", true);
        return;
    }
    if(action==EditorSetAction::Publish){
        if(!song||!publicationEnabled_||!publishAction_)return;
        if(ctx_.files.AnyDirty()||ctx_.chartPath.empty()){
            Notice("SAVE ALL DIFFICULTIES BEFORE PUBLISHING",true);return;
        }
        request.setId=song->id;request.visibilityRevision=visibilityRevision_;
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
        const auto& selected=song->charts[static_cast<std::size_t>(view.selected)];
        request.chart=selected.file;
        request.setId=song->id;
        request.difficultyId=selected.metadata.difficultyId;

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

void EditorSetController::Confirm(bool approve, bool cancel) {
    if (!pending_) return;
    if (ImportBusy()) { if (cancel) import_.Cancel(); return; }
    if (cancel) {
        pending_.reset();
        Notice("ACTION CANCELED; YOUR CHART IS UNCHANGED");
        return;
    }
    if (!approve) return;
    if (pending_->action==EditorSetAction::ImportTaiko) lastTaiko_=pending_->taiko;
    EditorSetRequest saved = std::move(*pending_);
    pending_.reset();
    if (!saved.difficultyId.empty()) {
        int song=-1,chart=-1;
        if (!ctx_.library.FindChartById(saved.setId,saved.difficultyId,song,chart)) {
            Notice("SELECTED DIFFICULTY NO LONGER EXISTS",true);
            return;
        }
        const auto& set=ctx_.library.Songs()[static_cast<std::size_t>(song)];
        saved.folder=set.folder;
        saved.chart=set.charts[static_cast<std::size_t>(chart)].file;
    }
    Execute(saved);
}

void EditorSetController::EditTaiko(TaikoEdit edit) {
    if (!ImportBusy() && pending_ && pending_->action==EditorSetAction::ImportTaiko)
        pending_->tuning.Apply(pending_->taiko,edit);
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
                return StartMutation(index,[next](SongLibrary& snapshot,std::string& error) {
                    return snapshot.SetPreviewStartMs(0,next,error);
                },"PREVIEW FROM "+std::to_string(next)+" MS");
            }
            if (request.action == EditorSetAction::RemoveBackground) {
                return StartMutation(index,[](SongLibrary& snapshot,std::string& error) {
                    return snapshot.SetBackgroundImage(0,{},error);
                },"SONG BACKGROUND REMOVED");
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
            return StartMutation(index,[path=fs::path(picked.path)](SongLibrary& snapshot,std::string& error) {
                Image candidate{};
                if (!DecodeImageAssetFile(path,candidate,error)) return false;
                UnloadImage(candidate);
                return snapshot.SetBackgroundImage(0,path,error);
            },"SONG BACKGROUND SAVED (ALL DIFFICULTIES)");
        }
        case EditorSetAction::Open: {
            if (request.chart!=fs::path(ctx_.chartPath)) {
                if (!ctx_.files.RequestOpenFromLibrary(request.chart.wstring(),EditorTab::Route,error)) break;
                Notice("PREPARING DIFFICULTY");
                return true; // worker adoption clears old comparison state
            }
            ctx_.files.CloseAllComparisons();
            ctx_.ui.setSelectedId.clear();
            ctx_.ui.setupDraftSelected = false;
            ctx_.ui.tab = EditorTab::Route;
            Notice("DIFFICULTY OPENED - CTRL+S SAVES THIS CHART");
            return true;
        }
        case EditorSetAction::NewDifficulty: {
            if (!song) { error = "Song Set no longer exists."; break; }
            const fs::path audio = song->audioFile;
            if (!ctx_.files.RequestNewDifficulty(
                    audio.wstring(),folder.wstring(),true,error)) break;
            Notice("PREPARING NEW DIFFICULTY");
            return true;
        }
        case EditorSetAction::Duplicate:
        case EditorSetAction::DeleteDifficulty:
        case EditorSetAction::DeleteSongSet:
        case EditorSetAction::Restore: {
            const auto& all=ctx_.library.Songs();
            return StartStructuralMutation(request,song?static_cast<int>(song-all.data()):-1);
        }
        case EditorSetAction::WithdrawOnline:
        case EditorSetAction::RestoreOnline: {
            if(!song||song->id!=request.setId||!visibilityAction_||
                !visibilityAction_(request.visibilityRevision,request.action==EditorSetAction::WithdrawOnline)){
                error="Online set changed or worker busy; check status and try again.";break;
            }
            return true;
        }
        case EditorSetAction::Publish: {
            if (!song || !publishAction_ || !publicationEnabled_ || song->id!=request.setId ||
                request.visibilityRevision!=visibilityRevision_) {
                error="Online set changed or publication unavailable; review and confirm again.";break;
            }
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
            const auto& all=ctx_.library.Songs();
            const auto index=static_cast<int>(song-all.data());
            return StartMutation(index,[folder,archive=fs::path(selected.path)](SongLibrary& snapshot,std::string& error) {
                return snapshot.ExportPackage(folder,archive,error);
            },ctx_.files.AnyDirty()?"SAVED VERSION EXPORTED (UNSAVED EDITS EXCLUDED)":
                "SONG SET EXPORTED",true);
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
            next.taiko=lastTaiko_;
            next.action=EditorSetAction::ImportTaiko;
            if (std::any_of(picked.paths.begin(),picked.paths.end(),IsOsuImport)) {
                pending_=std::move(next);
                return true;
            }
            return Execute(next);
        }
        case EditorSetAction::ImportTaiko: {
            ImportRequest input;
            input.paths=request.importPaths;
            input.taiko=request.taiko;
            if (song) {
                input.targetSet=folder;
                input.targetSetId=song->id;
                input.targetAudio=song->audioFile;
            }
            if (!import_.Start(ctx_.library,std::move(input),error)) break;
            // Invalidate any scan launched before the disk worker.
            ctx_.library.MarkDiskMutation();
            importCatalogRevision_=ctx_.library.Revision();
            importDiskEpoch_=ctx_.library.DiskMutationEpoch();
            pending_=request;
            pending_->importRunning=true;
            pending_->importStatus=import_.Status();
            return true;
        }
        case EditorSetAction::None:
            return false;
    }
    Notice(error.empty() ? "OPERATION FAILED" : error, true);
    return false;
}

void EditorSetController::CancelPending() noexcept {
    if (ImportBusy()) import_.Cancel();
    else pending_.reset();
}

bool EditorSetController::PollImport() {
    if (!ImportBusy()) return false;
    auto outcome=import_.Poll();
    if (!outcome) {
        if (pending_) pending_->importStatus=import_.Status();
        return false;
    }
    pending_.reset();
    // Only the main thread owns the live catalog. The modal excludes all
    // other in-process writes; invalidate older background scans once more.
    const bool unchanged=ctx_.library.Revision()==importCatalogRevision_ &&
        ctx_.library.DiskMutationEpoch()==importDiskEpoch_;
    const auto bookmark=CaptureLibrarySelection(ctx_.library,ctx_.libraryUi);
    ctx_.library.MarkDiskMutation();
    if (!unchanged || !outcome->catalogReady || !outcome->index ||
        !ctx_.library.PublishScannedIndex(std::move(*outcome->index))) {
        Notice(!unchanged ? "IMPORT FINISHED - RESCANNING CHANGED LIBRARY" :
            outcome->error.empty() ? "IMPORT CANCELLED OR INDEX UNAVAILABLE" : outcome->error,true);
        return true;
    }
    RestoreLibrarySelection(ctx_.library,ctx_.libraryUi,bookmark,ctx_.libraryUi.notice,ctx_.menuStatus);
    auto& batch=outcome->batch;
    const bool hadSet=!outcome->request.targetSetId.empty();
    const auto& folder=outcome->request.targetSet;
    std::string error;
    // Never discard a dirty workspace just to show an imported set.
    if (!outcome->cancelled && !ctx_.files.AnyDirty()) {
        for (const auto& item:batch.files) {
            if (!item.indexed || (hadSet && !(item.package && IsOsuImport(item.source)))) continue;
            auto candidate=item.installed;
            if (item.package) {
                const auto* set=FindSet(ctx_.library,item.installed);
                if (!set || set->charts.empty()) continue;
                candidate=set->charts.front().file;
            }
            if (!ctx_.files.RequestOpenFromLibrary(candidate.wstring(),EditorTab::Set,error)) {
                Notice(batch.Summary()+"; OPEN FAILED: "+error,true);
                return false;
            }
            break;
        }
    }
    for (const auto& item:batch.files) {
        if (!item.indexed) std::cerr<<"IMPORT: "<<item.source.u8string()<<": "<<item.error<<'\n';
        if (item.indexed && !item.package && IsOsuImport(item.source) && hadSet) {
            int si=-1,di=-1;
            if (!outcome->cancelled && ctx_.library.FindChart(item.installed,si,di) &&
                ctx_.files.ActiveSetFolder()==folder) {
                ctx_.ui.setSelectedId=ctx_.library.Songs()[si].charts[di].metadata.difficultyId;
                ctx_.ui.setupDraftSelected=false;
            }
        }
    }

    auto summary=batch.Summary();
    if (outcome->cancelled) summary+="; CANCELLED - COMPLETED FILES KEPT";
    if (!outcome->error.empty()) summary+="; "+outcome->error;
    Notice(summary,outcome->cancelled || !outcome->error.empty() ||
        batch.ImportedCount()!=batch.files.size());
    return false;
}

} // namespace locus::app
