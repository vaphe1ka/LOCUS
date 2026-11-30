#include "app/editor_import_job.h"
#include "app/osu_set_import.h"
#include <algorithm>
#include <chrono>
#include <exception>

namespace locus::app {
namespace fs=std::filesystem;
namespace {
std::wstring Extension(const fs::path& path) {
    auto ext=path.extension().wstring();
    for (auto& c:ext) if (c>=L'A' && c<=L'Z') c+=L'a'-L'A';
    return ext;
}
}
bool IsOsuImport(const fs::path& path) {
    const auto ext=Extension(path);
    return ext==L".osu" || ext==L".osz";
}

EditorImportJob::~EditorImportJob() {
    Cancel();
    if (worker_.valid()) try { (void)worker_.get(); } catch (...) {}
}
bool EditorImportJob::Start(const SongLibrary& current,ImportRequest request,std::string& error) {
    if (Busy() || request.paths.empty()) { error="Import already active or empty."; return false; }
    try {
        auto progress=std::make_shared<Progress>();
        progress->total=request.paths.size();
        // Copy only the compact catalog, never chart payloads or editor state.
        // Reuse cached ratings rather than reparse the entire library.
        auto index=std::make_unique<SongLibrary>(current);
        worker_=std::async(std::launch::async,&EditorImportJob::Run,
            std::move(index),std::move(request),progress);
        progress_=std::move(progress);
        return true;
    } catch (const std::exception& e) { error=e.what(); }
    catch (...) { error="Cannot start import."; }
    return false;
}
void EditorImportJob::Cancel() noexcept {
    if (progress_) progress_->cancel.store(true,std::memory_order_relaxed);
}
std::string EditorImportJob::Status() const {
    if (!progress_) return {};
    return std::to_string(progress_->completed.load(std::memory_order_relaxed))+" / "+
        std::to_string(progress_->total)+" files processed"+
        (progress_->cancel.load(std::memory_order_relaxed) ? " - cancel requested" : "");
}
std::optional<ImportOutcome> EditorImportJob::Poll() {
    if (!Busy() || worker_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return {};
    progress_.reset();
    try { return worker_.get(); }
    catch (...) { ImportOutcome result; result.error="Unexpected import worker failure."; return result; }
}
ImportOutcome EditorImportJob::Run(std::unique_ptr<SongLibrary> index,ImportRequest request,
                                  std::shared_ptr<Progress> progress) {
    ImportOutcome result;
    result.request=std::move(request);
    result.index=std::move(index);
    auto& library=*result.index;
    const auto& input=result.request;
    const auto stopped=[&]{return progress->cancel.load(std::memory_order_relaxed);};
    const bool hadSet=!input.targetSetId.empty();
    try {
        // Refresh on the worker before trusting the captured target identity.
        if (!library.Refresh(result.error,&progress->cancel)) {
            result.cancelled=stopped();
            return result;
        }
        if (hadSet) {
            const auto& songs=library.Songs();
            const auto found=std::find_if(songs.begin(),songs.end(),[&](const auto& song) {
                return song.managed && song.folder==input.targetSet && song.id==input.targetSetId &&
                    song.audioFile==input.targetAudio;
            });
            if (found==songs.end()) { result.error="The selected Song Set changed before import."; return result; }
        }
        std::optional<core::TaikoAudio> packAudio;
        std::vector<fs::path> native;
        for (const auto& source:input.paths) {
            if (stopped()) break;
            if (!IsOsuImport(source)) { native.push_back(source); continue; }
            LibraryImportResult item;
            item.source=source;
            item.package=Extension(source)==L".osz" || !hadSet;
            if (item.package) {
                item.indexed=library.ImportOsuSet(source,input.taiko,item.installed,item.error,&progress->cancel);
            } else {
                core::TaikoBeatmap map;
                core::LoadedChart chart;
                if (ReadOsuTaikoFile(source,map,item.error)) {
                    if (!packAudio) {
                        packAudio.emplace();
                        if (input.taiko.UsesAudio())
                            *packAudio=AnalyzeInstalledTaikoAudio(input.targetAudio,kTaikoFullTrackMs,&progress->cancel);
                    }
                    if (!stopped() && core::ConvertOsuTaiko(map,input.taiko,chart,item.error,*packAudio,&progress->cancel) && !stopped())
                        item.indexed=library.CreateDifficulty(input.targetAudio,chart,item.installed,item.error,input.targetSet);
                }
            }
            if (stopped() && !item.indexed && item.error.empty()) item.error="Import cancelled.";
            result.batch.files.push_back(std::move(item));
            ++progress->completed;
        }
        if (!native.empty() && !stopped()) {
            auto batch=library.ImportFiles(native,hadSet?input.targetSet:fs::path{},&progress->cancel);
            progress->completed.fetch_add(batch.files.size(),std::memory_order_relaxed);
            for (auto& item:batch.files) result.batch.files.push_back(std::move(item));
        }
    } catch (const std::exception& e) { result.error=e.what(); }
    catch (...) { result.error="Unexpected import failure."; }
    // Even on cancellation/failure, earlier transactions may have committed.
    // Reconcile once, without the cancellation token, before publication.
    std::string notice;
    result.catalogReady=library.Refresh(notice);
    if (!result.catalogReady) {
        if (!result.error.empty()) result.error+="; ";
        result.error+="Library refresh failed: "+notice;
    }
    result.cancelled=stopped();
    return result;
}
} // namespace locus::app
