#include "app/editor_file_actions.h"

#include "app/chart_editor_ui.h"
#include "app/chart_playback.h"
#include "app/chart_file.h"
#include "app/chart_file_fingerprint.h"
#include "app/chart_filename.h"
#include "app/editor_document.h"
#include "app/editor_comparison.h"
#include "app/local_music.h"
#include "app/menu_ui.h"
#include "app/library_selection.h"
#include "app/song_library.h"
#include "app/song_set_storage.h"
#include "app/path_containment.h"
#include "app/atomic_move.h"
#include "core/chart_editor.h"
#include "core/chart_json.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace locus::app {
namespace {
// A pattern is an editor-wide transfer buffer, not part of the document.
// Opening another difficulty must clear its selection and transient widgets,
// but not discard the pattern copied from the previous difficulty.
void ResetDocumentUi(EditorUiState& ui) {
    auto clipboard = std::move(ui.clipboard);
    const auto layout = ui.layout;
    const bool waveformVisible=ui.waveformVisible;
    ui = EditorUiState{};
    ui.clipboard = std::move(clipboard);
    ui.layout = layout;
    ui.waveformVisible=waveformVisible;
}
} // namespace

void EditorFileActions::NewDraft() {
    if (!newDifficultySet_.empty()) MarkWorkspaceViewChanged();
    newDifficultySet_.clear();
    newDifficultySetId_.clear();
    context_.preview.Stop();
    context_.music.Shutdown();
    context_.loadedAudioPath.clear();
    context_.editor.NewDraft();
    documentFingerprint_.reset();
    DiscardParked();
    ResetDocumentUi(context_.ui);
    context_.chartPath.clear();
    context_.audioPath.clear();
    context_.previewStartBeat = 0;
    context_.ui.tab = EditorTab::Set;
    context_.status = "SONG SETUP - ATTACH AUDIO TO BEGIN";
}

EditorFileActions::OpenRequest EditorFileActions::CaptureOpen(const std::wstring& file,EditorTab tab) const {
    OpenRequest request;
    request.file=file;
    request.tab=tab;
    request.catalogRevision=context_.library.Revision();
    request.diskEpoch=context_.library.DiskMutationEpoch();
    int song=-1,chart=-1;
    if (context_.library.FindChart(std::filesystem::path(file),song,chart))
        request.indexed=context_.library.Songs()[static_cast<std::size_t>(song)]
            .charts[static_cast<std::size_t>(chart)];
    return request;
}

EditorFileActions::OpenRequest EditorFileActions::CaptureAttach(const std::wstring& file) const {
    OpenRequest request;
    request.file=file;
    request.kind=OpenKind::AttachAudio;
    request.catalogRevision=context_.library.Revision();
    request.diskEpoch=context_.library.DiskMutationEpoch();
    const auto folder=ActiveSetFolder();
    if (!folder.empty()) {
        const auto& songs=context_.library.Songs();
        const auto song=std::find_if(songs.begin(),songs.end(),
            [&](const LibrarySong& current){return current.folder==folder;});
        if (song!=songs.end()) request.expectedAudio=song->audioFile;
    }
    return request;
}

std::optional<EditorFileActions::OpenRequest> EditorFileActions::CaptureNewDifficulty(
        const std::wstring& audio,const std::wstring& folder,bool focusTitle,std::string& error) const {
    const auto& songs=context_.library.Songs();
    const auto set=std::find_if(songs.begin(),songs.end(),[&](const LibrarySong& song) {
        return song.managed && song.folder==std::filesystem::path(folder);
    });
    if (set==songs.end()) { error="SONG SET NO LONGER EXISTS"; return {}; }
    OpenRequest request;
    request.kind=OpenKind::NewDifficulty;
    request.file=audio;
    request.expectedAudio=set->audioFile;
    request.folder=set->folder;
    request.setId=set->id;
    request.tempo=set->tempoMap.empty()?std::vector<core::TempoMarker>{{set->offsetMs,set->bpm}}:set->tempoMap;
    request.focusTitle=focusTitle;
    request.catalogRevision=context_.library.Revision();
    request.diskEpoch=context_.library.DiskMutationEpoch();
    return request;
}

EditorFileActions::OpenOutcome EditorFileActions::ReadOpen(OpenRequest request,const std::atomic_bool* stop) {
    OpenOutcome out;
    out.request=std::move(request);
    if (stop && stop->load(std::memory_order_relaxed)) return out;
    if (out.request.kind==OpenKind::FocusComparison) {
        const auto& indexed=out.request.indexed;
        if (!indexed || !indexed->CopyPayload(out.chart,out.error) ||
            !core::PrepareChartForSong(out.chart,out.request.duration,out.error)) return out;
        if (stop && stop->load(std::memory_order_relaxed)) return out;
        core::ChartEditor prepared;
        prepared.Load(out.chart);
        if (!prepared.SetSongDuration(out.request.duration)) {
            out.error="Comparison chart timeline exceeds the shared audio.";
            return out;
        }
        out.fingerprint=indexed->indexedContentFingerprint;
        out.preparedFocus=std::move(prepared);
        return out;
    }
    if (out.request.kind!=OpenKind::Chart) {
        if (!out.request.expectedAudio.empty()) {
            std::error_code ec;
            if (!std::filesystem::equivalent(std::filesystem::path(out.request.file),
                    out.request.expectedAudio,ec) || ec) {
                out.error="INSTALLED SETS USE ONE SHARED AUDIO FILE";
                return out;
            }
        }
        if (out.request.kind==OpenKind::NewDifficulty) {
            SongSetManifest manifest;
            if (!LoadSongSetManifest(out.request.folder/L"set.locus.json",manifest,out.error) ||
                manifest.id!=out.request.setId ||
                manifest.audioFile!=out.request.expectedAudio.filename().u8string() ||
                manifest.tempoMap!=out.request.tempo) {
                out.error="SONG SET CHANGED ON DISK; REFRESH LIBRARY";
                return out;
            }
        }
        out.audio=out.request.file;
    } else if (out.request.indexed) {
        const auto& indexed=*out.request.indexed;
        if (!indexed.CopyPayload(out.chart,out.error)) return out;
        out.fingerprint=indexed.indexedContentFingerprint;
        out.audio=indexed.audioFile.wstring();
    } else if (!OpenChartWithAudioPath(out.request.file,out.chart,out.audio,
                                      out.error,nullptr,&out.fingerprint)) return out;
    if (stop && stop->load(std::memory_order_relaxed)) return out;
    out.source=ReadEncodedMusic(out.audio,out.error,stop);
    return out;
}

bool EditorFileActions::AdoptOpen(OpenOutcome out,std::string& error) {
    if (out.request.kind==OpenKind::FocusComparison) {
        if (!out.preparedFocus || context_.music.SourceRevision()!=out.request.audioRevision ||
            std::filesystem::path(context_.chartPath)!=out.request.previousFocus) {
            error=out.error.empty()?"Comparison preparation became stale.":std::move(out.error);
            return false;
        }
        return FocusChartPrepared(out.request.file,error,std::move(out.preparedFocus),out.fingerprint);
    }
    if (!out.source) {
        error=out.error.empty()?"Cannot prepare editor audio.":std::move(out.error);
        return false;
    }
    LocalMusic replacement(context_.music.Backend());
    replacement.SetVolume(context_.music.Volume());
    replacement.SetSpeed(context_.music.Speed(),0.0);
    if (!replacement.LoadPrepared(out.audio,std::move(out.source))) {
        error=replacement.Error();
        return false;
    }
    const double duration=replacement.DurationSeconds();
    if (out.request.kind==OpenKind::RestoreWorkspaceAudio) {
        if (context_.audioPath!=out.request.file ||
            std::filesystem::path(context_.chartPath)!=out.request.previousFocus ||
            (out.request.duration>0.0 && std::abs(duration-out.request.duration)>0.001)) {
            error="Workspace or original song duration changed; reattach audio explicitly.";
            return false;
        }
        // Do not load/reset the editor, including parked histories,
        // exact cursor, preview speed or comparison order.
        context_.preview.Stop();
        context_.music.SwapWith(replacement);
        context_.loadedAudioPath=context_.audioPath;
        context_.status="UNSAVED EDITOR WORKSPACE RESTORED";
        error.clear();
        return true;
    }
    if (out.request.kind==OpenKind::AttachAudio) {
        core::ChartEditor prepared=context_.editor;
        core::LoadedChart validated=prepared.Data();
        if (!prepared.SetSongDuration(duration) ||
            !core::PrepareChartForSong(validated,duration,error) ||
            !prepared.SetAudioPath(std::filesystem::path(out.audio).filename().u8string())) {
            if (error.empty()) error="CHART DOES NOT FIT SELECTED AUDIO";
            return false;
        }
        context_.preview.Stop();
        context_.music.SwapWith(replacement);
        context_.editor=std::move(prepared);
        context_.audioPath=out.audio;
        context_.loadedAudioPath=std::move(out.audio);
        context_.status="SONG LOADED - TIMELINE FITS THE WHOLE TRACK";
        error.clear();
        return true;
    }
    core::ChartEditor prepared;
    const bool newDifficulty=out.request.kind==OpenKind::NewDifficulty;
    if (newDifficulty) {
        if (!PrepareNewDifficultyDraft(prepared,duration,
                std::filesystem::path(out.audio).filename().u8string(),out.request.tempo,error))
            return false;
    } else {
        if (!core::PrepareChartForSong(out.chart,duration,error)) return false;
        prepared.Load(out.chart);
        if (!prepared.SetSongDuration(duration)) {
            error="Chart timeline is incompatible with its audio.";
            return false;
        }
    }
    // Only the owner thread publishes the new editor and audio together.
    context_.preview.Stop();
    context_.music.SwapWith(replacement);
    context_.editor=std::move(prepared);
    context_.chartPath=newDifficulty?std::wstring{}:std::move(out.request.file);
    context_.audioPath=out.audio;
    context_.loadedAudioPath=std::move(out.audio);
    if (newDifficulty) documentFingerprint_.reset();
    else documentFingerprint_=out.fingerprint;
    DiscardParked();
    newDifficultySet_=newDifficulty?out.request.folder.wstring():std::wstring{};
    newDifficultySetId_=newDifficulty?std::move(out.request.setId):std::string{};
    MarkWorkspaceViewChanged();
    ResetDocumentUi(context_.ui);
    context_.previewStartBeat=context_.editor.SelectedBeat();
    context_.ui.tab=out.request.tab;
    context_.ui.requestDifficultyTitleFocus=out.request.focusTitle;
    context_.status=newDifficulty?"NEW DIFFICULTY - CTRL+S TO ADD TO SONG SET":
        "CHART LOADED - EDIT AND CTRL+S";
    error.clear();
    return true;
}

bool EditorFileActions::OpenFromLibrary(const std::wstring& file,std::string& error) {
    if (Busy()) { error="Editor file operation in progress."; return false; }
    return AdoptOpen(ReadOpen(CaptureOpen(file,EditorTab::Set)),error);
}

void EditorFileActions::Open(double& now,std::string& error) {
    if (Busy()) return;
    context_.preview.Stop();
    const auto picked=pickers_.chooseChart();
    now=pickers_.now();
    if (picked.path.empty()) {
        if (!picked.canceled) context_.status="OPEN FAILED: "+picked.error;
        return;
    }
    if (!OpenFromLibrary(picked.path,error)) context_.status="OPEN FAILED: "+error;
}

bool EditorFileActions::RequestOpenFromLibrary(const std::wstring& file,EditorTab tab,std::string& error) {
    if (Busy()) { error="Editor file operation in progress."; return false; }
    return QueueOpen(CaptureOpen(file,tab),error);
}

bool EditorFileActions::QueueOpen(OpenRequest request,std::string& error) {
    if (Busy()) { error="Editor file operation in progress."; return false; }
    try {
        auto stop=std::make_shared<std::atomic_bool>(false);
        openJob_=std::async(std::launch::async,[request=std::move(request),stop]() mutable {
            return ReadOpen(std::move(request),stop.get());
        });
        openCancel_=std::move(stop);
        context_.status="PREPARING EDITOR AUDIO...";
        error.clear();
        return true;
    } catch (const std::exception& e) { error=e.what(); return false; }
}

void EditorFileActions::RequestOpen(double& now,std::string& error) {
    if (Busy()) return;
    context_.preview.Stop();
    const auto picked=pickers_.chooseChart();
    now=pickers_.now();
    if (picked.path.empty()) {
        if (!picked.canceled) context_.status="OPEN FAILED: "+picked.error;
        return;
    }
    if (!RequestOpenFromLibrary(picked.path,EditorTab::Set,error))
        context_.status="OPEN FAILED: "+error;
}

void EditorFileActions::CancelOpen() noexcept {
    if (openCancel_) openCancel_->store(true,std::memory_order_relaxed);
}

void EditorFileActions::PollOpen() {
    if (!Loading() || openJob_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
    const bool cancelled=openCancel_ && openCancel_->load(std::memory_order_relaxed);
    openCancel_.reset();
    try {
        auto out=openJob_.get();
        if (cancelled || out.request.catalogRevision!=context_.library.Revision() ||
            out.request.diskEpoch!=context_.library.DiskMutationEpoch()) {
            context_.status="OPEN CANCELLED - PREVIOUS DOCUMENT RETAINED";
            return;
        }
        std::string error;
        const auto kind=out.request.kind;
        if (!AdoptOpen(std::move(out),error))
            context_.status=(kind==OpenKind::RestoreWorkspaceAudio?"EDITOR AUDIO RESTORE FAILED: ":
                kind==OpenKind::AttachAudio?"SONG FAILED: ":"OPEN FAILED: ")+error;
    } catch (const std::exception& e) { context_.status=std::string("OPEN FAILED: ")+e.what(); }
    catch (...) { context_.status="OPEN FAILED: UNEXPECTED WORKER FAILURE"; }
}

void EditorFileActions::AttachAudio(double& now) {
    if (Busy()) return;
    context_.preview.Stop();
    const auto picked=pickers_.chooseAudio();
    now=pickers_.now();
    if (picked.path.empty()) {
        if (!picked.canceled) context_.status="SONG PICKER FAILED: "+picked.error;
        return;
    }
    std::string error;
    if (!AdoptOpen(ReadOpen(CaptureAttach(picked.path)),error))
        context_.status="SONG FAILED: "+error;
}

void EditorFileActions::RequestAttachAudio(double& now) {
    if (Busy()) return;
    context_.preview.Stop();
    const auto picked=pickers_.chooseAudio();
    now=pickers_.now();
    if (picked.path.empty()) {
        if (!picked.canceled) context_.status="SONG PICKER FAILED: "+picked.error;
        return;
    }
    std::string error;
    if (!QueueOpen(CaptureAttach(picked.path),error))
        context_.status="SONG FAILED: "+error;
}

bool EditorFileActions::NewDifficultyFromLibrary(const std::wstring& audio,
        const std::wstring& folder,std::string& error) {
    if (Busy()) { error="Editor file operation in progress."; return false; }
    auto request=CaptureNewDifficulty(audio,folder,false,error);
    return request && AdoptOpen(ReadOpen(std::move(*request)),error);
}

bool EditorFileActions::RequestNewDifficulty(const std::wstring& audio,
        const std::wstring& folder,bool focusTitle,std::string& error) {
    if (Busy()) { error="Editor file operation in progress."; return false; }
    auto request=CaptureNewDifficulty(audio,folder,focusTitle,error);
    return request && QueueOpen(std::move(*request),error);
}

std::filesystem::path EditorFileActions::ActiveSetFolder() const {
    if (!newDifficultySet_.empty())
        return std::filesystem::path(newDifficultySet_);
    int song = -1, chart = -1;
    if (!context_.chartPath.empty() &&
        context_.library.FindChart(
            std::filesystem::path(context_.chartPath), song, chart) &&
        song >= 0 &&
        song < static_cast<int>(context_.library.Songs().size()) &&
        context_.library.Songs()[static_cast<std::size_t>(song)].managed)
        return context_.library.Songs()[static_cast<std::size_t>(song)].folder;
    return {};
}

std::optional<EditorFileActions::SaveRequest> EditorFileActions::CaptureSave(bool saveAs,double now) {
    if (Busy()) return {};
    if (context_.audioPath!=context_.loadedAudioPath) {
        context_.status="SAVE FAILED: REOPEN THIS CHART TO RESTORE ITS AUDIO";
        return {};
    }
    if (!context_.music.Ready() || context_.audioPath.empty()) {
        context_.status="SAVE FAILED: ATTACH AUDIO FIRST";
        return {};
    }
    if (context_.preview.Playing()) context_.preview.Pause(now);
    SaveRequest request;
    request.chart=context_.editor.Data();
    request.duration=context_.music.DurationSeconds();
    request.current=context_.chartPath;
    request.sourceAudio=context_.audioPath;
    request.targetSet=newDifficultySet_;
    request.expectedTargetSetId=newDifficultySetId_;
    request.fingerprint=documentFingerprint_;
    request.saveAs=saveAs;
    int song=-1,chart=-1;
    if (!request.current.empty() && context_.library.FindChart(request.current,song,chart))
        request.installed=context_.library.Songs()[static_cast<std::size_t>(song)]
            .charts[static_cast<std::size_t>(chart)];
    // Invalidate any in-flight scan before the first possible disk write.
    context_.library.MarkDiskMutation();
    return request;
}

EditorFileActions::SaveOutcome EditorFileActions::WriteSave(SaveRequest request,SongLibrary& index,bool refresh) {
    namespace fs=std::filesystem;
    SaveOutcome out;
    if (request.renameOnly) return WriteInactiveRename(std::move(request),index,refresh);
    auto& checked=request.chart;
    std::string error;
    if (!core::PrepareChartForSong(checked,request.duration,error)) {
        out.status="SAVE FAILED: "+error;
        return out;
    }
    const auto& current=request.current;
    auto& installed=request.installed;
    // A previous write may have committed while index publication failed.
    // Re-resolve on disk, never reinterpret an installed chart as a new one.
    if (!installed && !current.empty() && IsPathWithinDirectory(index.Root(),current)) {
        std::error_code ec;
        const bool managed=fs::is_regular_file(current,ec) && !ec &&
            fs::is_regular_file(current.parent_path()/L"set.locus.json",ec) && !ec;
        if (managed) {
            if (!index.Refresh(error,nullptr,true)) {
                out.status="SAVE DEFERRED: CHART EXISTS ON DISK; LIBRARY RESCAN FAILED: "+error;
                return out;
            }
            int song=-1,chart=-1;
            if (!index.FindChart(current,song,chart)) {
                out.status="SAVE DEFERRED: CHART EXISTS ON DISK BUT IS NOT INDEXED";
                return out;
            }
            installed=index.Songs()[static_cast<std::size_t>(song)].charts[static_cast<std::size_t>(chart)];
        } else if (!request.saveAs) {
            out.status="SAVE FAILED: INSTALLED CHART OR SONG SET IS MISSING; REOPEN OR SAVE A COPY";
            return out;
        }
    }
    if (installed) {
        std::error_code ec;
        if (!fs::equivalent(request.sourceAudio,installed->audioFile,ec) || ec) {
            out.status="SAVE FAILED: SONG SET USES A DIFFERENT SHARED AUDIO";
            return out;
        }
    }
    if (installed && !request.saveAs) {
        {
            FolderWriteLock rootLock,setLock;
            if (!rootLock.Acquire(index.Root(),error) ||
                !setLock.Acquire(current.parent_path(),error)) {
                out.status="SAVE FAILED: "+error;
                return out;
            }
            std::uint64_t actual=0;
            SongSetManifest manifest;
            if (!request.fingerprint || !ChartFileFingerprint(current,actual) ||
                actual!=*request.fingerprint || installed->metadata.difficultyId!=checked.difficultyId ||
                !LoadSongSetManifest(current.parent_path()/L"set.locus.json",manifest,error) ||
                manifest.id!=installed->songSetId ||
                manifest.audioFile!=installed->audioFile.filename().u8string() ||
                manifest.tempoMap!=core::EffectiveTempoMap(checked.route,checked.offsetSeconds)) {
                out.status="SAVE FAILED: CHART OR SONG SET CHANGED ON DISK; REOPEN OR SAVE A COPY";
                return out;
            }
            std::error_code ec;
            auto destination=current;
            if (checked.title!=installed->metadata.title) {
                destination=RenamedChartFilePath(current,checked.title,ec);
                if (ec || destination.empty()) {
                    out.status="SAVE FAILED: CANNOT ALLOCATE CHART FILENAME";
                    return out;
                }
            }
            const bool moved=destination!=current;
            if (moved) {
                MovePathNoReplace(current,destination,ec);
                if (ec) {
                    out.status="SAVE FAILED: CANNOT RENAME CHART: "+ec.message();
                    return out;
                }
            }
            std::uint64_t fingerprint=0;
            if (!SaveChartWithAudioPath(destination.wstring(),request.sourceAudio.wstring(),
                    checked,error,true,ChartWriteMode::Replace,&fingerprint)) {
                if (moved) {
                    std::error_code rollback;
                    MovePathNoReplace(destination,current,rollback);
                    if (rollback) {
                        // The original file moved but was not overwritten.
                        // Preserve its new location and the document baseline.
                        out.destination=destination;
                        out.fingerprint=request.fingerprint;
                        error+=" (rename rollback failed: "+rollback.message()+")";
                    }
                }
                out.status="SAVE FAILED: "+error;
                return out;
            }
            out.destination=destination;
            out.fingerprint=fingerprint;
            core::LoadedChart reopened;
            if (!OpenChartWithAudioPath(destination.wstring(),reopened,out.audio,error,&fingerprint) ||
                !core::PrepareChartForSong(reopened,request.duration,error)) {
                out.status="CHART SAVED ON DISK; REOPEN FAILED: "+error;
                return out;
            }
            out.saved=std::move(reopened);
        } // release locks before catalog scanning
        out.indexed=!refresh || index.Refresh(error,nullptr,true);
    } else {
        const auto target=!request.targetSet.empty()?request.targetSet:
            installed?current.parent_path():fs::path{};
        CreatedDifficulty receipt;
        const auto expectedId=!request.expectedTargetSetId.empty()?request.expectedTargetSetId:
            installed?installed->songSetId:std::string{};
        if (!index.CreateDifficultyOnDisk(request.sourceAudio,checked,receipt,error,target,expectedId)) {
            out.status="SAVE FAILED: "+error;
            return out;
        }
        out.destination=std::move(receipt.file);
        out.fingerprint=receipt.fingerprint;
        // Never adopt bytes from a second writer as our own saved draft.
        core::LoadedChart reopened;
        if (!OpenChartWithAudioPath(out.destination.wstring(),reopened,out.audio,error,&receipt.fingerprint) ||
            reopened.difficultyId!=receipt.difficultyId ||
            !core::PrepareChartForSong(reopened,request.duration,error)) {
            out.status="CHART SAVED ON DISK; REOPEN FAILED: "+error;
            return out;
        }
        out.saved=std::move(reopened);
        out.indexed=!refresh || index.Refresh(error,nullptr,true);
    }
    if (!out.indexed)
        out.status="CHART SAVED ON DISK; LIBRARY RESCAN FAILED: "+error+" - RETRY CTRL+S";
    else if (refresh && !VerifySavedIndex(out,index))
        out.status="CHART SAVED ON DISK; INDEXED GENERATION CHANGED; REOPEN OR SAVE A COPY";
    return out;
}

bool EditorFileActions::VerifySavedIndex(const SaveOutcome& out,const SongLibrary& index) {
    if (!out.saved || !out.fingerprint || out.destination.empty()) return false;
    int song=-1,chart=-1;
    if (!index.FindChart(out.destination,song,chart)) return false;
    const auto& indexed=index.Songs()[static_cast<std::size_t>(song)].charts[static_cast<std::size_t>(chart)];
    return indexed.indexedFingerprintValid && indexed.indexedContentFingerprint==*out.fingerprint &&
        indexed.metadata.difficultyId==out.saved->difficultyId;
}

bool EditorFileActions::ApplySave(SaveOutcome out) {
    // All mutable editor, transport and catalog state belongs to this thread.
    context_.library.MarkDiskMutation();
    if (!out.destination.empty()) {
        context_.chartPath=out.destination.wstring();
        documentFingerprint_=out.fingerprint;
    }
    if (out.saved) {
        context_.editor.ApplySavedChart(std::move(*out.saved));
        context_.audioPath=out.audio;
        context_.loadedAudioPath=out.audio;
        if (!newDifficultySet_.empty()) MarkWorkspaceViewChanged();
        newDifficultySet_.clear();
        newDifficultySetId_.clear();
    }
    if (!out.status.empty()) {
        context_.status=std::move(out.status);
        return false;
    }
    int s=-1,c=-1;
    if (context_.library.FindChart(out.destination,s,c)) {
        context_.libraryUi.selectedSong=s+1;
        context_.libraryUi.selectedChart=c;
    }
    context_.libraryUi.notice="SONG SET SAVED";
    context_.menuStatus="LIBRARY: "+std::to_string(context_.library.Songs().size())+
        " SONGS / "+std::to_string(context_.library.ChartCount())+" CHARTS";
    context_.status="SAVED IN SONG LIBRARY - CTRL+S UPDATE / CTRL+SHIFT+S COPY";
    return true;
}

bool EditorFileActions::Save(bool saveAs,double& now) {
    try {
        auto request=CaptureSave(saveAs,now);
        if (!request) return false;
        const bool saved=ApplySave(WriteSave(std::move(*request),context_.library));
        if (saved) now=pickers_.now();
        return saved;
    } catch (const std::exception& e) {
        context_.status=std::string("SAVE FAILED: ")+e.what();
        return false;
    }
}

bool EditorFileActions::QueueSave(SaveBatch requests) {
    if (Busy() || requests.empty()) return false;
    try {
        saveCompletion_.reset();
        saveSuccessTab_.reset();
        saveJob_=std::async(std::launch::async,
            [requests=std::move(requests),root=context_.library.Root(),onlineParent=context_.library.OnlineParent()]() mutable {
                BatchSaveOutcome batch;
                auto index=std::make_unique<SongLibrary>(root,onlineParent);
                bool diskChanged=false;
                batch.writes.reserve(requests.size());
                for (auto& entry:requests) {
                    const auto path=std::move(entry.first);
                    try {
                        auto out=WriteSave(std::move(entry.second),*index,false);
                        diskChanged|=!out.destination.empty();
                        const bool success=out.status.empty();
                        batch.writes.emplace_back(path,std::move(out));
                        if (!success) break;
                    } catch (const std::exception& e) {
                        batch.error=std::string("SAVE FAILED: ")+e.what();
                        break;
                    } catch (...) {
                        batch.error="SAVE FAILED: UNEXPECTED DISK FAILURE";
                        break;
                    }
                }
                // Installed charts need only one scan after the entire
                // batch, even when a later write failed. Publish partial
                // successes as a coherent index, never discard their IDs.
                if (diskChanged) {
                    try {
                        std::string notice;
                        if (index->Refresh(notice,nullptr,true)) {
                            for (auto& entry:batch.writes)
                                if (entry.second.status.empty() && !VerifySavedIndex(entry.second,*index))
                                    entry.second.status="CHART SAVED ON DISK; INDEXED GENERATION CHANGED; REOPEN OR SAVE A COPY";
                            batch.index=std::move(index);
                        } else if (batch.error.empty())
                            batch.error="CHART SAVED ON DISK; LIBRARY RESCAN FAILED: "+notice;
                    } catch (const std::exception& e) {
                        if (batch.error.empty())
                            batch.error=std::string("CHART SAVED ON DISK; LIBRARY RESCAN FAILED: ")+e.what();
                    }
                }
                return batch;
            });
        context_.status="SAVING CHARTS...";
        return true;
    } catch (const std::exception& e) {
        context_.status=std::string("SAVE FAILED: ")+e.what();
        return false;
    }
}

bool EditorFileActions::RequestSave(bool saveAs,double now,std::optional<EditorTab> tabAfterSave) {
    try {
        auto request=CaptureSave(saveAs,now);
        if (!request) return false;
        SaveBatch requests;
        requests.emplace_back(std::filesystem::path{},std::move(*request));
        if (!QueueSave(std::move(requests))) return false;
        saveSuccessTab_=tabAfterSave;
        return true;
    } catch (const std::exception& e) {
        context_.status=std::string("SAVE FAILED: ")+e.what();
        return false;
    }
}

bool EditorFileActions::RequestSaveAll(double now) {
    if (Busy()) return false;
    try {
        SaveBatch requests;
        if (context_.editor.Dirty()) {
            auto request=CaptureSave(false,now);
            if (!request) return false;
            requests.emplace_back(std::filesystem::path{},std::move(*request));
        }
        for (const auto& entry:parked_) {
            if (!entry.second.editor.Dirty()) continue;
            auto request=CaptureParkedSave(entry.first,now);
            if (!request) return false;
            requests.emplace_back(entry.first,std::move(*request));
        }
        return QueueSave(std::move(requests));
    } catch (const std::exception& e) {
        context_.status=std::string("SAVE FAILED: ")+e.what();
        return false;
    }
}

bool EditorFileActions::RequestSaveComparison(double now) {
    if (Busy() || pendingClose_.empty()) return false;
    try {
        auto request=CaptureParkedSave(pendingClose_,now);
        if (!request) return false;
        SaveBatch requests;
        requests.emplace_back(pendingClose_,std::move(*request));
        return QueueSave(std::move(requests));
    } catch (const std::exception& e) {
        context_.status=std::string("SAVE FAILED: ")+e.what();
        return false;
    }
}

void EditorFileActions::PollSave() {
    if (!Saving() || saveJob_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
    bool success=true;
    try {
        auto batch=saveJob_.get();
        context_.library.MarkDiskMutation();
        if (batch.index) {
            const auto bookmark=CaptureLibrarySelection(context_.library,context_.libraryUi);
            if (!context_.library.PublishScannedIndex(std::move(*batch.index))) {
                batch.error="CHART SAVED ON DISK; LIBRARY RESCAN FAILED";
            } else {
                RestoreLibrarySelection(context_.library,context_.libraryUi,bookmark,
                    "LIBRARY: "+std::to_string(context_.library.Songs().size())+
                    " SONGS / "+std::to_string(context_.library.ChartCount())+" CHARTS",
                    context_.menuStatus);
            }
        }
        for (auto& entry:batch.writes) {
            const bool saved=entry.second.inactiveRename?
                ApplyInactiveRename(entry.first,std::move(entry.second)):
                entry.first.empty()?ApplySave(std::move(entry.second)):
                ApplyParkedSave(entry.first,std::move(entry.second));
            success&=saved;
        }
        if (!batch.error.empty()) {
            context_.status=std::move(batch.error);
            success=false;
        }
    } catch (const std::exception& e) {
        context_.library.MarkDiskMutation();
        context_.status=std::string("SAVE FAILED: ")+e.what();
        success=false;
    } catch (...) {
        context_.library.MarkDiskMutation();
        context_.status="SAVE FAILED: UNEXPECTED WORKER FAILURE";
        success=false;
    }
    if (success && saveSuccessTab_) {
        context_.ui.tab=*saveSuccessTab_;
        context_.ui.comparisonPickerOpen=false;
    }
    saveSuccessTab_.reset();
    saveCompletion_=success;
}

std::optional<EditorFileActions::SaveRequest> EditorFileActions::CaptureInactiveRename(
        const std::filesystem::path& file,const std::string& title,std::string& error) {
    namespace fs=std::filesystem;
    int s=-1,c=-1;
    if (Busy() || file==fs::path(context_.chartPath) ||
        !context_.library.FindChart(file,s,c) || file.parent_path()!=ActiveSetFolder()) {
        error="Selected difficulty no longer belongs to this Song Set.";
        return {};
    }
    const auto& indexed=context_.library.Songs()[static_cast<std::size_t>(s)]
        .charts[static_cast<std::size_t>(c)];
    auto parked=parked_.find(file);
    if (parked!=parked_.end() && parked->second.editor.Dirty()) {
        auto& draft=parked->second.editor;
        if (draft.Data().title==title || draft.SetTitle(title)) {
            MarkWorkspaceViewChanged();
            error.clear(); // a dirty draft remains unsaved
        } else error="Invalid difficulty name.";
        return {};
    }
    if (indexed.metadata.title==title) { error.clear();return {}; }
    if (!indexed.indexedFingerprintValid) { error="Difficulty is not indexed.";return {}; }
    SaveRequest request;
    request.current=file;
    request.installed=indexed;
    request.fingerprint=parked!=parked_.end()?parked->second.documentFingerprint:
        std::optional<std::uint64_t>{indexed.indexedContentFingerprint};
    request.renameOnly=title;
    context_.library.MarkDiskMutation();
    error.clear();
    return request;
}

EditorFileActions::SaveOutcome EditorFileActions::WriteInactiveRename(
        SaveRequest request,SongLibrary& index,bool refresh) {
    SaveOutcome out;
    out.inactiveRename=true;
    std::string error;
    core::LoadedChart stored;
    std::wstring audio;
    const auto& file=request.current;
    const auto& indexed=*request.installed;
    {
        FolderWriteLock rootLock,setLock;
        SongSetManifest manifest;
        if (!rootLock.Acquire(index.Root(),error) ||
            !setLock.Acquire(file.parent_path(),error) ||
            !LoadSongSetManifest(file.parent_path()/L"set.locus.json",manifest,error) ||
            manifest.id!=indexed.songSetId ||
            manifest.audioFile!=indexed.audioFile.filename().u8string() ||
            !request.fingerprint ||
            !OpenChartWithAudioPath(file.wstring(),stored,audio,error,&*request.fingerprint) ||
            stored.difficultyId!=indexed.metadata.difficultyId) {
            out.status="SAVE FAILED: "+(error.empty()?"Difficulty or set changed on disk.":error);
            return out;
        }
        core::ChartEditor validation;
        validation.Load(stored);
        if (!validation.SetTitle(*request.renameOnly)) {
            out.status="SAVE FAILED: Invalid difficulty name.";
            return out;
        }
        stored.title=validation.Data().title;
        std::uint64_t fingerprint=0;
        // Inactive rename deliberately keeps the existing filename, ID
        // and authored data; do not adopt stale shared timing into bytes.
        if (!SaveChartWithAudioPath(file.wstring(),audio,stored,error,true,
                ChartWriteMode::Replace,&fingerprint)) {
            out.status="SAVE FAILED: "+error;
            return out;
        }
        out.destination=file;
        out.fingerprint=fingerprint;
        out.saved=std::move(stored);
        out.audio=std::move(audio);
    }
    out.indexed=!refresh || index.Refresh(error,nullptr,true);
    if (!out.indexed || (refresh && !VerifySavedIndex(out,index)))
        out.status="CHART SAVED ON DISK; LIBRARY RESCAN FAILED: "+error;
    return out;
}

bool EditorFileActions::ApplyInactiveRename(const std::filesystem::path& file,SaveOutcome out) {
    if (!out.destination.empty()) {
        if (parked_.erase(file)) MarkWorkspaceViewChanged();
    }
    context_.status=out.status.empty()?"DIFFICULTY NAME UPDATED":std::move(out.status);
    return out.indexed && context_.status=="DIFFICULTY NAME UPDATED";
}

bool EditorFileActions::RequestRenameInactive(const std::filesystem::path& file,
        const std::string& title,std::string& error) {
    try {
        auto request=CaptureInactiveRename(file,title,error);
        if (!request) return error.empty();
        SaveBatch batch;
        batch.emplace_back(file,std::move(*request));
        if (QueueSave(std::move(batch))) return true;
        error=context_.status;
        return false;
    } catch (const std::exception& e) { error=e.what();return false; }
}

bool EditorFileActions::RenameInactiveDifficulty(const std::filesystem::path& file,
        const std::string& title,std::string& error) {
    auto request=CaptureInactiveRename(file,title,error);
    if (!request) return error.empty();
    const auto bookmark=CaptureLibrarySelection(context_.library,context_.libraryUi);
    const auto revision=context_.library.Revision();
    auto out=WriteInactiveRename(std::move(*request),context_.library,true);
    if (context_.library.Revision()!=revision)
        RestoreLibrarySelection(context_.library,context_.libraryUi,bookmark,
            context_.libraryUi.notice,context_.menuStatus);
    const bool success=ApplyInactiveRename(file,std::move(out));
    if (!success) error=context_.status;
    return success;
}

bool EditorFileActions::RequestRestoreWorkspaceAudio(std::string& error) {
    if (Busy()) { error="Editor file operation in progress.";return false; }
    if (context_.audioPath.empty()) {
        error="Editor has no associated song audio.";
        return false;
    }
    if (context_.music.Ready() && context_.audioPath==context_.loadedAudioPath) {
        context_.status="UNSAVED EDITOR WORKSPACE RESTORED";
        error.clear();
        return true;
    }
    OpenRequest request;
    request.kind=OpenKind::RestoreWorkspaceAudio;
    request.file=context_.audioPath;
    request.previousFocus=context_.chartPath;
    request.catalogRevision=context_.library.Revision();
    request.diskEpoch=context_.library.DiskMutationEpoch();
    request.duration=context_.editor.HasSongDuration()?context_.editor.SongDurationSeconds():0.0;
    // The decoder belongs to the last gameplay selection, not this draft.
    // On cancellation/failure do not allow Preview or TEST on wrong audio.
    if (context_.audioPath!=context_.loadedAudioPath) {
        context_.preview.Stop();
        context_.music.Shutdown();
        context_.loadedAudioPath.clear();
    }
    return QueueOpen(std::move(request),error);
}

void EditorFileActions::CloseAllComparisons() noexcept {
    DiscardParked();
    context_.ui.comparisonFiles.clear();
    context_.ui.comparisonFocusedSlot = 0;
    context_.ui.comparisonPickerOpen = false;
}

void EditorFileActions::DiscardParked() noexcept {
    if (!parked_.empty()) MarkWorkspaceViewChanged();
    parked_.clear();
    pendingClose_.clear();
}

const core::ChartEditor* EditorFileActions::ParkedEditor(
    const std::filesystem::path& file) const {
    const auto it = parked_.find(file);
    return it == parked_.end() ? nullptr : &it->second.editor;
}

bool EditorFileActions::AnyDirty() const noexcept {
    if (context_.editor.Dirty()) return true;
    for (const auto& entry : parked_)
        if (entry.second.editor.Dirty()) return true;
    return false;
}

bool EditorFileActions::RequestFocusChart(const std::filesystem::path& file,std::string& error) {
    if (Busy()) { error="Editor file operation in progress.";return false; }
    if (file==std::filesystem::path(context_.chartPath) || parked_.find(file)!=parked_.end())
        return FocusChart(file,error);
    auto request=CaptureOpen(file,EditorTab::Route);
    EditorComparisonFocusOrder order;
    if (!request.indexed || !context_.music.Ready() ||
        context_.audioPath!=context_.loadedAudioPath ||
        file.parent_path()!=ActiveSetFolder() ||
        !PlanEditorComparisonFocus(context_.ui,context_.chartPath,file,order)) {
        error="Comparison requires an available difficulty in the current Song Set.";
        return false;
    }
    request.kind=OpenKind::FocusComparison;
    request.previousFocus=context_.chartPath;
    request.audioRevision=context_.music.SourceRevision();
    request.duration=context_.music.DurationSeconds();
    return QueueOpen(std::move(request),error);
}

bool EditorFileActions::FocusChart(const std::filesystem::path& file,std::string& error) {
    if (Busy()) { error="Editor file operation in progress.";return false; }
    return FocusChartPrepared(file,error,{},{});
}

bool EditorFileActions::FocusChartPrepared(const std::filesystem::path& file,
        std::string& error,std::optional<core::ChartEditor> prepared,
        std::optional<std::uint64_t> fingerprint) {
    namespace fs = std::filesystem;
    const fs::path current(context_.chartPath);
    if (file.empty() || current.empty()) {
        error = "Save the new difficulty before switching focus.";
        return false;
    }
    if (current == file) { error.clear(); return true; }

    // Switching edit focus is NOT a seek. Sample the one shared song-time
    // cursor before swapping documents; neither a parked cursor nor a
    // freshly loaded chart's default beat may reset the viewport to zero.
    const double songSeconds = context_.preview.Playing()
        ? context_.preview.AudioSeconds(pickers_.now())
        : std::isfinite(context_.ui.focusSongSeconds)
            ? context_.ui.focusSongSeconds
            : context_.editor.AudioSecondsAtBeat(context_.editor.SelectedBeat());
    const int timelineZoom = context_.ui.timelineZoomIndex;
    const bool waveformVisible=context_.ui.waveformVisible;
    const auto layout = context_.ui.layout;

    // Comparison editing shares exactly one decoder and one Song Set.
    int fromSong = -1, fromChart = -1, toSong = -1, toChart = -1;
    if (!context_.library.FindChart(current, fromSong, fromChart) ||
        !context_.library.FindChart(file, toSong, toChart) ||
        fromSong < 0 || fromSong != toSong) {
        error = "Comparison editing requires difficulties in one installed Song Set.";
        return false;
    }

    EditorComparisonFocusOrder order;
    if (!PlanEditorComparisonFocus(context_.ui, current, file, order)) {
        error = "MAX THREE OPEN CHARTS - CLOSE A REFERENCE FIRST";
        return false;
    }

    const auto& set = context_.library.Songs()[
        static_cast<std::size_t>(toSong)];
    std::error_code ec;
    if (!context_.music.Ready() || context_.audioPath.empty() ||
        context_.audioPath != context_.loadedAudioPath ||
        !fs::equivalent(fs::path(context_.audioPath), set.audioFile, ec) ||
        ec) {
        error = "Comparison charts must use the already loaded Song Set audio.";
        return false;
    }

    // Never abandon a dirty editor until the target has been fully validated.
    ParkedDocument target;
    const auto existing = parked_.find(file);
    if (existing == parked_.end()) {
        // The library has parsed and validated every difficulty. Preparing
        // the target against the already decoded duration avoids loading the
        // SAME MP3 on every focus click or restarting the audio device.
        const auto& indexed=set.charts[static_cast<std::size_t>(toChart)];
        if (prepared) {
            if (!fingerprint || *fingerprint!=indexed.indexedContentFingerprint) {
                error="Comparison generation changed.";return false;
            }
            target.editor=std::move(*prepared);
        } else {
            core::LoadedChart candidate;
            if (!indexed.CopyPayload(candidate,error) ||
                !core::PrepareChartForSong(candidate,context_.music.DurationSeconds(),error))
                return false;
            target.editor.Load(candidate);
            if (!target.editor.SetSongDuration(context_.music.DurationSeconds())) {
                error="Comparison chart timeline exceeds the shared audio.";
                return false;
            }
        }
        target.chartPath = file.wstring();
        target.audioPath = context_.audioPath;
        target.loadedAudioPath = context_.loadedAudioPath;
        target.previewBeat = target.editor.SelectedBeat();
        target.documentFingerprint=set.charts[static_cast<std::size_t>(toChart)].indexedContentFingerprint;
    } else {
        target = std::move(existing->second);
        parked_.erase(existing);
    }

    // Select the corresponding song time in the destination tick grid
    // (which may have a different resolution). Retain the exact timestamp
    // separately for the idle ruler, overview and time display.
    const int targetTick = EditorFocusTickAtSeconds(target.editor, songSeconds);
    target.editor.SelectBeat(targetTick);
    target.previewBeat = targetTick;

    ParkedDocument old;
    old.editor = std::move(context_.editor);
    old.ui = std::move(context_.ui);
    old.ui.layout = {}; // geometry belongs to the live workspace, not parked charts
    old.chartPath = std::move(context_.chartPath);
    old.audioPath = std::move(context_.audioPath);
    old.loadedAudioPath = std::move(context_.loadedAudioPath);
    old.previewBeat = context_.previewStartBeat;
    old.documentFingerprint=documentFingerprint_;
    old.newDifficultySet = std::move(newDifficultySet_);
    old.newDifficultySetId=std::move(newDifficultySetId_);

    // Clipboard and comparison membership are workspace-level values.
    auto clipboard = std::move(old.ui.clipboard);
    parked_.insert_or_assign(current,std::move(old));
    MarkWorkspaceViewChanged();
    context_.editor = std::move(target.editor);
    context_.ui = std::move(target.ui);
    context_.ui.layout = layout;
    context_.ui.focusSongSeconds = songSeconds;
    context_.ui.timelineZoomIndex = timelineZoom;
    context_.ui.waveformVisible=waveformVisible;
    context_.ui.draggingTimeline = false;
    context_.ui.draggingSongOverview = false;
    context_.chartPath = std::move(target.chartPath);
    context_.audioPath = std::move(target.audioPath);
    context_.loadedAudioPath = std::move(target.loadedAudioPath);
    context_.previewStartBeat = target.previewBeat;
    documentFingerprint_=target.documentFingerprint;
    newDifficultySet_ = std::move(target.newDifficultySet);
    newDifficultySetId_=std::move(target.newDifficultySetId);
    context_.ui.clipboard = std::move(clipboard);
    context_.ui.comparisonFiles = std::move(order.references);
    context_.ui.comparisonFocusedSlot = order.focusedSlot;
    context_.ui.comparisonPickerOpen = false;
    context_.ui.tab = EditorTab::Route;
    context_.status = "FOCUS: " + context_.editor.Data().title +
        (context_.editor.Dirty() ? " (UNSAVED)" : "") +
        " - CTRL+S SAVES THIS CHART";
    error.clear();
    return true;
}

bool EditorFileActions::HasDirtyParked() const noexcept {
    for (const auto& entry : parked_)
        if (entry.second.editor.Dirty()) return true;
    return false;
}

void EditorFileActions::DropCleanParked() noexcept {
    // A Song Set BPM/offset change invalidates the grid projections in
    // cached drafts. Unsaved parked editors must be handled before publish.
    for (auto it = parked_.begin(); it != parked_.end();) {
        if (!it->second.editor.Dirty()) {
            it=parked_.erase(it);
            MarkWorkspaceViewChanged();
        } else ++it;
    }
}

void EditorFileActions::ForgetChart(
    const std::filesystem::path& file) noexcept {
    if (parked_.erase(file)) MarkWorkspaceViewChanged();
    auto& comparisons = context_.ui.comparisonFiles;
    const auto found = std::find(comparisons.begin(), comparisons.end(), file);
    if (found != comparisons.end()) {
        if (found - comparisons.begin() < context_.ui.comparisonFocusedSlot)
            --context_.ui.comparisonFocusedSlot;
        comparisons.erase(found);
    }
    if (pendingClose_ == file) pendingClose_.clear();
}

bool EditorFileActions::RequestCloseComparison(
    const std::filesystem::path& file) {
    const auto found = std::find(context_.ui.comparisonFiles.begin(),
        context_.ui.comparisonFiles.end(), file);
    if (found == context_.ui.comparisonFiles.end() || !pendingClose_.empty())
        return false;
    const auto parked = parked_.find(file);
    if (parked != parked_.end() && parked->second.editor.Dirty()) {
        pendingClose_ = file;
        return false;
    }
    if (parked_.erase(file)) MarkWorkspaceViewChanged();
    if (found - context_.ui.comparisonFiles.begin() <
        context_.ui.comparisonFocusedSlot)
        --context_.ui.comparisonFocusedSlot;
    context_.ui.comparisonFiles.erase(found);
    return true;
}

std::optional<EditorFileActions::SaveRequest> EditorFileActions::CaptureParkedSave(
        const std::filesystem::path& file,double now) {
    if (Busy()) return {};
    const auto parked=parked_.find(file);
    if (parked==parked_.end()) {
        context_.status="SAVE FAILED: COMPARISON DOCUMENT NO LONGER OPEN";
        return {};
    }
    const auto& document=parked->second;
    if (!context_.music.Ready() || context_.audioPath!=context_.loadedAudioPath ||
        document.audioPath!=context_.audioPath || document.loadedAudioPath!=document.audioPath) {
        context_.status="SAVE FAILED: RESTORE SHARED SONG AUDIO FIRST";
        return {};
    }
    int song=-1,chart=-1;
    if (!context_.library.FindChart(file,song,chart)) {
        context_.status="SAVE FAILED: COMPARISON CHART NO LONGER INDEXED";
        return {};
    }
    if (context_.preview.Playing()) context_.preview.Pause(now);
    SaveRequest request;
    request.chart=document.editor.Data();
    request.current=file;
    request.sourceAudio=document.audioPath;
    request.fingerprint=document.documentFingerprint;
    request.duration=context_.music.DurationSeconds();
    request.installed=context_.library.Songs()[static_cast<std::size_t>(song)]
        .charts[static_cast<std::size_t>(chart)];
    context_.library.MarkDiskMutation();
    return request;
}

bool EditorFileActions::ApplyParkedSave(const std::filesystem::path& file,
        SaveOutcome out,std::filesystem::path* updatedFile) {
    context_.library.MarkDiskMutation();
    auto it=parked_.find(file);
    if (it==parked_.end()) {
        context_.status="SAVE FAILED: COMPARISON DOCUMENT NO LONGER OPEN";
        return false;
    }
    const auto destination=out.destination.empty()?file:out.destination;
    auto& document=it->second;
    if (!out.destination.empty()) {
        document.chartPath=destination.wstring();
        document.documentFingerprint=out.fingerprint;
    }
    if (out.saved) {
        document.editor.ApplySavedChart(std::move(*out.saved));
        document.audioPath=out.audio;
        document.loadedAudioPath=out.audio;
    }
    if (destination!=file) {
        // The workspace references the actual committed filename, not the
        // old display title. Preserve the active pane, cursor and history.
        auto node=parked_.extract(it);
        node.key()=destination;
        parked_.insert(std::move(node));
        for (auto& reference:context_.ui.comparisonFiles)
            if (reference==file) reference=destination;
        if (pendingClose_==file) pendingClose_=destination;
    }
    MarkWorkspaceViewChanged();
    if (updatedFile) *updatedFile=destination;
    if (!out.status.empty()) {
        context_.status=std::move(out.status);
        return false;
    }
    // Never change library selection to an inactive pane.
    context_.status="COMPARISON CHART SAVED";
    return true;
}

bool EditorFileActions::SaveParked(const std::filesystem::path& file,
                                   double& now,std::filesystem::path* updatedFile) {
    try {
        auto request=CaptureParkedSave(file,now);
        if (!request) return false;
        const auto bookmark=CaptureLibrarySelection(context_.library,context_.libraryUi);
        const auto revision=context_.library.Revision();
        auto outcome=WriteSave(std::move(*request),context_.library);
        if (context_.library.Revision()!=revision)
            RestoreLibrarySelection(context_.library,context_.libraryUi,bookmark,
                "LIBRARY: "+std::to_string(context_.library.Songs().size())+
                " SONGS / "+std::to_string(context_.library.ChartCount())+" CHARTS",
                context_.menuStatus);
        const bool saved=ApplyParkedSave(file,std::move(outcome),updatedFile);
        if (saved) now=pickers_.now();
        return saved;
    } catch (const std::exception& e) {
        context_.status=std::string("SAVE FAILED: ")+e.what();
        return false;
    }
}

bool EditorFileActions::ResolveClose(bool save, bool discard, double& now) {
    if (pendingClose_.empty()) return false;
    const auto file = pendingClose_;
    const bool pickerWasOpen = context_.ui.comparisonPickerOpen;
    if (!save && !discard) {
        pendingClose_.clear();
        return true;
    }
    std::filesystem::path savedPath = file;
    if (save && !SaveParked(file, now, &savedPath))
        return false; // Leave dialog open if writing to disk failed.
    const auto removeReference = [&](const std::filesystem::path& candidate) {
        auto& references = context_.ui.comparisonFiles;
        const auto found = std::find(references.begin(), references.end(),
                                     candidate);
        if (found != references.end()) {
            if (found - references.begin() < context_.ui.comparisonFocusedSlot)
                --context_.ui.comparisonFocusedSlot;
            references.erase(found);
        }
        if (parked_.erase(candidate)) MarkWorkspaceViewChanged();
    };
    removeReference(file);
    removeReference(savedPath);
    pendingClose_.clear();
    context_.ui.comparisonPickerOpen = pickerWasOpen;
    context_.status = save ? "CHART SAVED AND CLOSED"
                           : "CHART CLOSED WITHOUT SAVING";
    return true;
}

bool EditorFileActions::SaveAll(double& now) {
    // Ordinary Ctrl+S writes ONLY the focused document. Batch save is used
    // solely when the user explicitly chooses Save in a leave/quit dialog.
    if (context_.editor.Dirty() && !Save(false, now)) return false;
    std::vector<std::filesystem::path> dirty;
    for (const auto& entry : parked_)
        if (entry.second.editor.Dirty()) dirty.push_back(entry.first);
    for (const auto& file : dirty)
        if (parked_.count(file) && !SaveParked(file, now)) return false;
    return !AnyDirty();
}

} // namespace locus::app
