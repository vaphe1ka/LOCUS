#include "app/song_library_internal.h"
#include "app/path_containment.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <system_error>
namespace locus::app {
namespace detail {
namespace fs = std::filesystem;
bool Inside(const fs::path& root, const fs::path& file) {
    return IsPathWithinDirectory(root, file);
}

std::uint64_t PathHash(const fs::path& path) {
    std::uint64_t value = 14695981039346656037ull;
    const std::string name = path.generic_u8string();
    for (unsigned char byte : name) {
        value ^= byte;
        value *= 1099511628211ull;
    }
    return value;
}

std::string HashText(const fs::path& path) {
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << PathHash(path);
    return stream.str();
}

std::string HashSetId(const std::string& id) {
    // Manifest IDs are untrusted data. Hash raw UTF-8 bytes rather than
    // interpreting an arbitrary ID as a filesystem path on Windows.
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : id) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(16) << hash;
    return stream.str();
}

std::string FilenamePart(std::string raw) {
    std::string output;
    for (unsigned char c : raw) {
        if (std::isalnum(c) && c < 128) output += static_cast<char>(c);
        else if (c == '-' || c == '_') output += static_cast<char>(c);
        else if (!output.empty() && output.back() != '-') output += '-';
        if (output.size() >= 45) break;
    }
    while (!output.empty() && output.back() == '-') output.pop_back();
    return output.empty() ? "song" : output;
}

std::string SongDisplayTitle(const fs::path& audio) {
    const auto name = audio.stem().u8string();
    return name.empty() ? std::string("Unknown song") : name;
}

void SortChartDifficulties(std::vector<LibraryChart>& charts) {
    std::sort(charts.begin(), charts.end(),
              [](const LibraryChart& a, const LibraryChart& b) {
                  if (a.difficulty.overall != b.difficulty.overall)
                      return a.difficulty.overall < b.difficulty.overall;
                  if (a.metadata.title != b.metadata.title)
                      return a.metadata.title < b.metadata.title;
                  return a.file < b.file;
              });
}


} // namespace detail
using namespace detail;
std::filesystem::path UserDataDirectory() {
#ifdef _WIN32
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (count > 1 && count < 32768) {
        std::wstring value(count, L'\0');
        const DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA",
                                                     value.data(), count);
        if (copied > 0 && copied < count) {
            value.resize(copied);
            return fs::path(value) / L"LOCUS";
        }
    }
#endif
    // Portable fallback if LOCALAPPDATA is unavailable.
    std::error_code ec;
    const auto dir = fs::current_path(ec);
    return (ec ? fs::path(".") : dir) / "LOCUS_Data";
}

bool SongLibrary::PublishScannedIndex(SongLibrary&& scanned) {
    if (root_ != scanned.root_ || onlineParent_!=scanned.onlineParent_) return false;
    songs_.swap(scanned.songs_);
    std::swap(lookup_,scanned.lookup_);
    lastRefreshStats_ = scanned.lastRefreshStats_;
    ++revision_;
    return true;
}

SongLibrary::CatalogLookup SongLibrary::BuildLookup(const std::vector<LibrarySong>& songs) {
    CatalogLookup lookup;
    std::size_t count=0;
    for (const auto& song:songs) count+=song.charts.size();
    lookup.chartCount=count;
    lookup.files.reserve(count);
    lookup.sets.reserve(songs.size());
    lookup.difficulties.resize(songs.size());
    for (std::size_t s=0;s<songs.size();++s) {
        const auto& song=songs[s];
        lookup.sets.emplace(song.id,static_cast<int>(s));
        auto& ids=lookup.difficulties[s];
        ids.reserve(song.charts.size());
        for (std::size_t c=0;c<song.charts.size();++c) {
            const auto& chart=song.charts[c];
            if(!chart.installed)lookup.files.emplace(chart.file,std::make_pair(static_cast<int>(s),static_cast<int>(c)));
            ids.emplace(chart.metadata.difficultyId,static_cast<int>(c));
        }
    }
    return lookup;
}

SongLibrary SongLibrary::SnapshotSet(int songIndex) const {
    SongLibrary snapshot(root_,onlineParent_);
    if (songIndex>=0 && static_cast<std::size_t>(songIndex)<songs_.size()) {
        snapshot.songs_.push_back(songs_[static_cast<std::size_t>(songIndex)]);
        snapshot.lookup_=BuildLookup(snapshot.songs_);
    }
    return snapshot;
}

bool SongLibrary::PublishSetUpdate(SongLibrary&& snapshot,std::uint64_t revision,
                                   std::uint64_t diskEpoch) {
    if (revision_!=revision || diskMutationEpoch_!=diskEpoch ||
        snapshot.root_!=root_ || snapshot.songs_.size()!=1) return false;
    auto& updated=snapshot.songs_.front();
    const auto at=lookup_.sets.find(updated.id);
    if (at==lookup_.sets.end()) return false;
    const auto index=static_cast<std::size_t>(at->second);
    const auto& current=songs_[index];
    if (!current.managed || !updated.managed || current.folder!=updated.folder ||
        current.audioFile!=updated.audioFile || current.charts.size()!=updated.charts.size())
        return false;
    // The operation may reorder ratings but cannot add, replace or remove
    // file identities. Check exact original bytes before replacing records.
    for (const auto& chart:updated.charts) {
        const auto found=lookup_.files.find(chart.file);
        if (found==lookup_.files.end() || found->second.first!=at->second) return false;
        const auto& prior=current.charts[static_cast<std::size_t>(found->second.second)];
        if (prior.metadata.difficultyId!=chart.metadata.difficultyId ||
            prior.indexedFingerprintValid!=chart.indexedFingerprintValid ||
            prior.indexedContentFingerprint!=chart.indexedContentFingerprint ||
            prior.indexedFileSize!=chart.indexedFileSize ||
            prior.indexedWriteTime!=chart.indexedWriteTime ||
            prior.audioFile!=chart.audioFile) return false;
    }
    // SnapshotSet uses the same lookup constructor and the setters do not
    // alter membership. Reject a malformed snapshot before at() updates.
    if (snapshot.lookup_.files.size()!=updated.charts.size()) return false;
    songs_[index]=std::move(updated);
    UpdateSongPositions(at->second);
    MarkDiskMutation();
    ++revision_;
    return true;
}

void SongLibrary::UpdateSongPositions(int songIndex) {
    // Shared timing edits may reorder only this set's existing charts.
    // Updating known keys needs no allocation or catalog-wide rebuild.
    const auto index=static_cast<std::size_t>(songIndex);
    const auto& charts=songs_[index].charts;
    auto& ids=lookup_.difficulties[index];
    for (std::size_t c=0;c<charts.size();++c) {
        lookup_.files.at(charts[c].file).second=static_cast<int>(c);
        ids.at(charts[c].metadata.difficultyId)=static_cast<int>(c);
    }
}

std::size_t SongLibrary::ChartCount() const noexcept {
    return lookup_.chartCount;
}

bool SongLibrary::FindChart(const fs::path& path,int& songIndex,int& chartIndex) const {
    const auto found=lookup_.files.find(path);
    if (found==lookup_.files.end()) return false;
    songIndex=found->second.first;
    chartIndex=found->second.second;
    return true;
}

bool SongLibrary::FindChartById(const std::string& songSetId,const std::string& difficultyId,
                                int& songIndex,int& chartIndex) const {
    const auto set=lookup_.sets.find(songSetId);
    if (set==lookup_.sets.end()) return false;
    const auto& ids=lookup_.difficulties[static_cast<std::size_t>(set->second)];
    const auto chart=ids.find(difficultyId);
    if (chart==ids.end()) return false;
    songIndex=set->second;
    chartIndex=chart->second;
    return true;
}

} // namespace locus::app
