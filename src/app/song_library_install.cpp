#include "app/song_library.h"
#include "app/song_library_internal.h"
#include "app/chart_file.h"
#include "app/chart_filename.h"
#include "app/song_set_storage.h"
#include "app/song_timing.h"
#include "app/difficulty_identity.h"
#include "app/song_difficulty_import.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
namespace locus::app {
namespace fs = std::filesystem;
using namespace detail;
namespace {
// A newly created Song Set must never annex an existing pre-release
// folder or recovery files. The lock placeholder is the only permitted
// entry in a fresh directory after FolderWriteLock::Acquire.
bool EnsureFreshSongSetFolder(const fs::path& folder, std::string& error) {
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->path().filename() == L".locus-lock") continue;
        error = "Song Set folder already contains data but has no current manifest; "
                "existing files were not modified.";
        return false;
    }
    if (ec) {
        error = "Cannot inspect existing Song Set folder: " + ec.message();
        return false;
    }
    return true;
}

// A new Song Set is not published until the manifest exists. Abort only the
// audio and chart created by this operation; retain the folder lock placeholder
// and all unrelated files. Report cleanup failure explicitly for recovery.
void RollBackUnpublishedSet(const fs::path& audio, const fs::path& chart,
                            std::string& error) {
    std::error_code ec;
    if (!chart.empty()) {
        fs::remove(chart, ec);
        if (ec) error += " (chart rollback failed: " + ec.message() + ")";
    }
    ec.clear();
    if (!audio.empty()) {
        fs::remove(audio, ec);
        if (ec) error += " (audio rollback failed: " + ec.message() + ")";
    }
}
// The folder lock protects a consistent on-disk identity namespace. Validate
// from disk, not the possibly stale in-memory catalog (imports are rare).
bool DifficultyIdTaken(const fs::path& folder, const std::string& id,
                       const fs::path& except, bool& taken,
                       std::string& error) {
    taken = false;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end;
         it.increment(ec)) {
        const auto file = it->path();
        if (file == except || file.extension() != L".json" ||
            file.filename() == L"set.locus.json") continue;
        if (it->is_symlink(ec) || !it->is_regular_file(ec)) {
            if (ec) break;
            continue;
        }
        core::LoadedChart peer;
        std::wstring audio;
        std::string ignored;
        if (OpenChartWithAudioPath(file.wstring(), peer, audio, ignored) &&
            peer.difficultyId == id) {
            taken = true;
            break;
        }
    }
    if (ec) {
        error = "Cannot enumerate Song Set difficulty identities: " + ec.message();
        return false;
    }
    return true;
}
} // namespace
bool SongLibrary::ImportIntoSet(const fs::path& sourceChart,
                                 const fs::path& targetSet,
                                 fs::path& installedChart,
                                 std::string& error) {
    return ImportChart(sourceChart, targetSet, installedChart, error);
}

bool SongLibrary::DuplicateDifficulty(const fs::path& original,
                                      fs::path& copied, std::string& error) {
    CreatedDifficulty receipt;
    copied.clear();
    if (!DuplicateDifficultyOnDisk(original,receipt,error)) return false;
    copied=receipt.file;
    std::string notice;
    if (!Refresh(notice)) { error="Copy saved on disk; refresh failed: "+notice;return false; }
    int song=-1,index=-1;
    if (!FindChart(copied,song,index) ||
        songs_[static_cast<std::size_t>(song)].charts[static_cast<std::size_t>(index)].indexedContentFingerprint!=receipt.fingerprint ||
        songs_[static_cast<std::size_t>(song)].charts[static_cast<std::size_t>(index)].metadata.difficultyId!=receipt.difficultyId) {
        error="Copy saved on disk; its generation changed before indexing.";
        return false;
    }
    error.clear();
    return true;
}

bool SongLibrary::DuplicateDifficultyOnDisk(const fs::path& original,
                                            CreatedDifficulty& receipt,std::string& error) {
    receipt={};
    int song = -1, index = -1;
    if (!FindChart(original, song, index)) {
        error = "Difficulty is not in the library.";
        return false;
    }
    const auto& set = songs_[static_cast<std::size_t>(song)];
    const auto& selected = set.charts[static_cast<std::size_t>(index)];
    core::LoadedChart copy;
    if (!selected.CopyPayload(copy,error)) return false;
    copy.title += " Copy";
    return CreateDifficultyOnDisk(selected.audioFile,copy,receipt,error,set.folder,set.id);
}

bool SongLibrary::CreateDifficulty(const fs::path& sourceAudio,
                                   const core::LoadedChart& chart,
                                   fs::path& installedChart,
                                   std::string& error,
                                   const fs::path& targetSet) {
    CreatedDifficulty receipt;
    installedChart.clear();
    if (!CreateDifficultyOnDisk(sourceAudio,chart,receipt,error,targetSet)) return false;
    installedChart=receipt.file;
    std::string notice;
    if (!Refresh(notice)) {
        error="Difficulty saved on disk, but library refresh failed: "+notice;
        return false;
    }
    int song=-1,difficulty=-1;
    if (!FindChart(installedChart,song,difficulty)) {
        error="Difficulty saved on disk, but library index omitted it: "+notice;
        return false;
    }
    const auto& indexed=Songs()[static_cast<std::size_t>(song)].charts[static_cast<std::size_t>(difficulty)];
    if (!indexed.indexedFingerprintValid || indexed.indexedContentFingerprint!=receipt.fingerprint ||
        indexed.metadata.difficultyId!=receipt.difficultyId) {
        error="Difficulty saved on disk, but its generation changed before indexing.";
        return false;
    }
    error.clear();
    return true;
}

bool SongLibrary::CreateDifficultyOnDisk(const fs::path& sourceAudio,
        const core::LoadedChart& chart,CreatedDifficulty& receipt,
        std::string& error,const fs::path& targetSet,const std::string& expectedSetId) {
    MarkDiskMutation();
    receipt={};
    if (!expectedSetId.empty() && targetSet.empty()) {
        error="Expected Song Set identity requires an explicit target.";
        return false;
    }
    std::error_code ec;
    const fs::path source = fs::canonical(sourceAudio, ec);
    if (ec || !fs::is_regular_file(source, ec)) {
        error = "Cannot read the selected song audio.";
        return false;
    }
    fs::create_directories(root_, ec);
    if (ec) { error = "Cannot create the song library."; return false; }
    const fs::path root = fs::canonical(root_, ec);
    if (ec) { error = "Cannot access the song library."; return false; }
    FolderWriteLock libraryLock;
    if (!libraryLock.Acquire(root, error)) return false;
    fs::path folder;
    if (targetSet.empty()) {
        folder = root / (FilenamePart(source.stem().u8string()) + "-" +
                         HashText(source));
        fs::create_directories(folder, ec);
        if (ec) { error = "Cannot create the Song Set folder."; return false; }
    } else {
        folder = fs::canonical(targetSet, ec);
        if (ec || !Inside(root, folder)) {
            error = "Selected Song Set is outside the installed library.";
            return false;
        }
    }
    fs::path result;
    {
        FolderWriteLock lock;
        if (!lock.Acquire(folder, error)) return false;
        const fs::path manifestFile = folder / L"set.locus.json";
        const bool exists = fs::exists(manifestFile, ec);
        if (ec) { error = "Cannot inspect Song Set metadata."; return false; }
        SongSetManifest metadata;
        if (exists) {
            if (!LoadSongSetManifest(manifestFile, metadata, error)) return false;
        } else {
            if (!targetSet.empty()) {
                error = "The selected folder has no managed Song Set.";
                return false;
            }
            if (!EnsureFreshSongSetFolder(folder, error)) return false;
            metadata.id = HashText(source) + HashText(folder);
            metadata.title = SongDisplayTitle(source);
            metadata.artist.clear();
            metadata.audioFile = source.filename().u8string();
            metadata.bpm = chart.route.bpm;
            metadata.offsetMs = static_cast<int>(std::llround(
                chart.offsetSeconds * 1000.0));
            metadata.tempoMap = chart.route.tempoMap.empty()
                ? std::vector<core::TempoMarker>{{*metadata.offsetMs, *metadata.bpm}}
                : chart.route.tempoMap;
        }
        // Editor drafts and Save As target the exact Song Set that was
        // opened, not any replacement manifest occupying the same folder.
        // Never silently reproject a stale authored draft onto new timing.
        if (!expectedSetId.empty() && (!exists || metadata.id!=expectedSetId ||
            metadata.tempoMap!=core::EffectiveTempoMap(chart.route,chart.offsetSeconds))) {
            error="Song Set identity or timing changed; reopen before saving a new difficulty.";
            return false;
        }
        core::LoadedChart installed = chart;
        // Each newly authored/duplicated difficulty gets its own identity,
        // regardless of the source draft or selected displayed title.
        for (int attempt = 0; attempt < 8; ++attempt) {
            installed.difficultyId = NewDifficultyId();
            bool used = false;
            if (!DifficultyIdTaken(folder, installed.difficultyId, {},
                                   used, error)) return false;
            if (!used) break;
            if (attempt == 7) {
                error = "Cannot allocate a unique difficulty identity.";
                return false;
            }
        }
        if (!ApplySongTiming(installed, metadata.tempoMap, error)) return false;
        const fs::path audio = folder / fs::u8path(metadata.audioFile);
        if (!InstallSharedSongAudio(source, audio, error)) return false;

        const fs::path suggestion = SuggestedChartFileName(chart.title);
        // Never overwrite another difficulty, even when titles are the same.
        result = folder / suggestion;
        const std::wstring stem = suggestion.stem().wstring();
        for (int suffix = 2; fs::exists(result, ec) && suffix <= 10000; ++suffix) {
            result = folder / (stem + L"-" + std::to_wstring(suffix) +
                               L".locus.json");
        }
        if (ec || fs::exists(result, ec)) {
            error = "Cannot allocate a unique difficulty filename.";
            if (!exists) RollBackUnpublishedSet(audio, {}, error);
            return false;
        }
        std::uint64_t fingerprint=0;
        if (!SaveChartWithAudioPath(result.wstring(), audio.wstring(),
                                    installed, error, true,
                                    ChartWriteMode::CreateNew,&fingerprint)) {
            if (!exists) RollBackUnpublishedSet(audio, {}, error);
            return false;
        }
        if (!exists && !WriteNewSongSetManifest(manifestFile, metadata, error)) {
            RollBackUnpublishedSet(audio, result, error);
            return false;
        }
        receipt={std::move(result),fingerprint,std::move(installed.difficultyId)};
    }
    error.clear();
    return true;
}

bool SongLibrary::Import(const fs::path& sourceChart,
                         fs::path& installedChart, std::string& error) {
    return ImportChart(sourceChart, {}, installedChart, error);
}

bool SongLibrary::ImportChart(const fs::path& sourceChart,
                              const fs::path& targetSet,
                              fs::path& installedChart, std::string& error) {
    LibraryImportBatch batch;
    batch.files.push_back({sourceChart,{},false,false,{}});
    auto& item=batch.files.front();
    if (ImportChartOnDisk(sourceChart,targetSet,item.installed,item.error))
        VerifyImports(batch,{{}});
    installedChart=std::move(item.installed);
    error=std::move(item.error);
    return item.indexed;
}

bool SongLibrary::ImportChartOnDisk(const fs::path& sourceChart,
                                   const fs::path& targetSet,
                                   fs::path& installedChart, std::string& error) {
    MarkDiskMutation();
    installedChart.clear(); // Assigned only after a confirmed disk commit.
    core::LoadedChart source;
    std::wstring audio;
    if (!OpenChartWithAudioPath(sourceChart.wstring(), source, audio, error))
        return false;
    std::error_code ec;
    fs::create_directories(root_, ec);
    if (ec) { error = "Cannot create Songs folder: " + ec.message(); return false; }
    const auto root = fs::canonical(root_, ec);
    if (ec) { error = "Cannot access Songs folder."; return false; }
    FolderWriteLock libraryLock;
    if (!libraryLock.Acquire(root, error)) return false;
    const auto actualChart = fs::canonical(sourceChart, ec);
    if (ec) { error = "Cannot resolve source chart path."; return false; }
    if (targetSet.empty() && Inside(root, actualChart)) {
        installedChart = actualChart;
        error.clear();
        return true;
    }

    const auto sourceAudio = fs::canonical(fs::path(audio), ec);
    if (ec || !fs::is_regular_file(sourceAudio, ec)) {
        error = "Cannot access song audio for importing.";
        return false;
    }
    auto folder = root /
        (FilenamePart(sourceAudio.stem().u8string()) + "-" + HashText(sourceAudio));
    if (!targetSet.empty()) {
        folder = fs::canonical(targetSet, ec);
        if (ec || !Inside(root, folder)) {
            error = "Selected Song Set is outside the installed library.";
            return false;
        }
    } else {
        // If the source carries a manifest, resolve its set identity first.
        // Otherwise a persistent difficulty ID can identify its installed
        // owner even after the source was moved or renamed.
        SongSetManifest sourceSet;
        std::string ignored;
        const bool hasSet = LoadSongSetManifest(actualChart.parent_path() /
            L"set.locus.json", sourceSet, ignored);
        fs::path owner;
        if (hasSet || !source.difficultyId.empty()) {
            for (fs::recursive_directory_iterator it(root, ec), end;
                 !ec && it != end; it.increment(ec)) {
                if (it->path().filename() == L".locus-history" &&
                    it->is_directory(ec) && !ec) {
                    it.disable_recursion_pending();
                    continue;
                }
                const auto path = it->path();
                if (path.filename() != L"set.locus.json" || it->is_symlink(ec))
                    continue;
                SongSetManifest candidate;
                if (!LoadSongSetManifest(path, candidate, ignored)) continue;
                bool matches = hasSet && candidate.id == sourceSet.id;
                if (!hasSet) {
                    const auto candidateAudio = path.parent_path() / fs::u8path(candidate.audioFile);
                    std::vector<InstalledDifficulty> entries;
                    if (!ReadInstalledDifficulties(path.parent_path(), candidateAudio, entries, error))
                        return false;
                    matches = std::any_of(entries.begin(), entries.end(),
                        [&](const InstalledDifficulty& entry) {
                            return entry.chart.difficultyId == source.difficultyId;
                        });
                }
                if (!matches) continue;
                if (!owner.empty() && owner != path.parent_path()) {
                    error = "Imported identity matches multiple Song Sets; select a target Set.";
                    return false;
                }
                owner = path.parent_path();
            }
            if (ec) { error = "Cannot inspect installed Song Set identities."; return false; }
        }
        if (!owner.empty()) folder = owner;
    }
    fs::create_directories(folder, ec);
    if (ec) { error = "Cannot create song folder: " + ec.message(); return false; }

    FolderWriteLock lock;
    if (!lock.Acquire(folder, error)) return false;

    const fs::path manifestPath = folder / L"set.locus.json";
    const bool existingSet = fs::exists(manifestPath, ec);
    if (ec) { error = "Cannot inspect Song Set metadata."; return false; }
    fs::path destinationAudio;
    SongSetManifest metadata;
    if (existingSet) {
        if (!LoadSongSetManifest(manifestPath, metadata, error)) return false;
    } else {
        if (!targetSet.empty()) {
            error = "The selected folder has no managed Song Set.";
            return false;
        }
        if (!EnsureFreshSongSetFolder(folder, error)) return false;
        metadata.id = HashText(sourceAudio) + HashText(folder);
        metadata.title = SongDisplayTitle(sourceAudio);
        metadata.artist.clear();
        metadata.audioFile = sourceAudio.filename().u8string();
        metadata.bpm = source.route.bpm;
        metadata.offsetMs = static_cast<int>(std::llround(
            source.offsetSeconds * 1000.0));
        metadata.tempoMap = source.route.tempoMap.empty()
            ? std::vector<core::TempoMarker>{{*metadata.offsetMs, *metadata.bpm}}
            : source.route.tempoMap;
    }
    destinationAudio = folder / fs::u8path(metadata.audioFile);
    if (existingSet) {
        bool identical = false;
        if (!SameFileBytes(sourceAudio, destinationAudio, identical, error)) return false;
        if (!identical) {
            error = "This Song Set already has different audio. Import was stopped "
                    "to protect other difficulties.";
            return false;
        }
    } else if (!InstallSharedSongAudio(sourceAudio, destinationAudio, error)) return false;

    std::vector<InstalledDifficulty> existing;
    if (!ReadInstalledDifficulties(folder, destinationAudio, existing, error)) {
        if (!existingSet) RollBackUnpublishedSet(destinationAudio, {}, error);
        return false;
    }
    const std::string difficulty = FilenamePart(actualChart.stem().u8string());
    const auto preferred = folder /
        (difficulty + "-" + HashText(actualChart) + ".locus.json");
    fs::path destinationChart;
    std::vector<DifficultyImportWrite> writes;
    if (!PrepareDifficultyImport(folder, metadata, existing, preferred,
            source, false, writes, destinationChart, error) ||
        !PublishDifficultyImports(writes, error)) {
        if (!existingSet) RollBackUnpublishedSet(destinationAudio, {}, error);
        return false;
    }
    // Metadata is the last commit point. Roll back owned files if publication
    // fails; do not strand an unindexed, unusable, manifestless Song Set.
    if (!existingSet &&
        !WriteNewSongSetManifest(manifestPath, metadata, error)) {
        RollBackUnpublishedSet(destinationAudio, destinationChart, error);
        return false;
    }
    installedChart = destinationChart;
    error.clear();
    return true;
}

} // namespace locus::app
