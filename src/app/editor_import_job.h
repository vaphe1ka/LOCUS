#pragma once
#include "app/song_library.h"
#include <future>
#include <memory>
#include <optional>

namespace locus::app {

bool IsOsuImport(const std::filesystem::path& path);

// All input values are owned by the job. No editor, GPU, audio output,
// live library references or UI callbacks are available to the worker.
struct ImportRequest {
    std::vector<std::filesystem::path> paths;
    std::filesystem::path targetSet, targetAudio;
    std::string targetSetId;
    core::TaikoOptions taiko;
};
struct ImportOutcome {
    ImportRequest request;
    LibraryImportBatch batch;
    std::unique_ptr<SongLibrary> index;
    bool catalogReady=false, cancelled=false;
    std::string error;
};

class EditorImportJob {
public:
    ~EditorImportJob();
    bool Start(const SongLibrary& current,ImportRequest request,std::string& error);
    bool Busy() const noexcept { return worker_.valid(); }
    void Cancel() noexcept;
    std::string Status() const;
    // Nonblocking. Only the main thread may publish the returned index.
    std::optional<ImportOutcome> Poll();
private:
    struct Progress {
        std::atomic<bool> cancel{false};
        std::atomic<std::size_t> completed{0};
        std::size_t total=0;
    };
    static ImportOutcome Run(std::unique_ptr<SongLibrary> index,ImportRequest request,
                             std::shared_ptr<Progress> progress);
    std::shared_ptr<Progress> progress_;
    std::future<ImportOutcome> worker_;
};

} // namespace locus::app
