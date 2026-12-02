#include "app/song_library.h"
#include "app/atomic_move.h"
#include "app/local_identity.h"
#include "app/osu_source.h"
#include "app/osu_timing.h"
#include "app/package_validation.h"
#include "app/song_archive.h"
#include "app/song_set_storage.h"
#include "app/song_timing.h"
#include "core/utf8.h"
#include "core/music_file.h"
#include <algorithm>
#include <fstream>

namespace locus::app {
namespace fs=std::filesystem;
namespace {
bool Write(const fs::path& path,const std::string& bytes,std::string& error) {
    std::ofstream out(path,std::ios::binary | std::ios::trunc);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out) return true;
    error="Cannot write staged osu! import.";
    return false;
}
struct Stage {
    fs::path path;
    ~Stage() {
        if (path.empty()) return;
        std::error_code ec;
        fs::remove_all(path,ec);
    }
};

std::string AudioKey(std::string key) {
    for (auto& c:key) {
        if (c=='\\') c='/';
        else if (c>='A' && c<='Z') c+='a'-'A';
    }
    return key;
}
}

LibraryImportBatch SongLibrary::ImportOsuTiming(const fs::path& source,const std::atomic<bool>* cancel) {
    LibraryImportBatch batch;
    const auto reconcile=[&] {
        std::string notice;
        const bool current=Refresh(notice);
        for (auto& result:batch.files) {
            if (result.installed.empty()) continue;
            const auto found=std::find_if(Songs().begin(),Songs().end(),[&](const auto& song) {
                return song.folder==result.installed && song.charts.size()==1;
            });
            result.indexed=current && found!=Songs().end();
            if (!result.indexed) result.error="Draft saved, but library did not index it: "+notice;
        }
    };
    const auto failed=[&](std::string error) {
        if (!batch.files.empty()) reconcile();
        LibraryImportResult result;
        result.source=source;
        result.package=true;
        result.error=std::move(error);
        batch.files.push_back(std::move(result));
        return std::move(batch);
    };
    const auto stopped=[&]{ return cancel && cancel->load(std::memory_order_relaxed); };
    if (stopped()) return failed("Import cancelled.");
    OsuSource files;
    std::string error,bytes;
    if (!files.Open(source,error)) return failed(error);

    struct Draft { OsuTiming timing; std::string key,label; };
    std::vector<Draft> drafts;
    const bool archive=OsuSource::Extension(source)==".osz";
    for (std::size_t i=0;i<files.Charts().size();++i) {
        if (stopped()) return failed("Import cancelled.");
        OsuTiming timing;
        if (!files.ReadChart(i,bytes,error) || !ParseOsuTiming(bytes,timing,error)) return failed(error);
        const auto key=archive ? AudioKey(timing.audioFile) : timing.audioFile;
        const auto duplicate=std::find_if(drafts.begin(),drafts.end(),[&](const Draft& draft) {
            return draft.key==key && draft.timing.tempoMap==timing.tempoMap &&
                draft.timing.previewMs==timing.previewMs;
        });
        if (duplicate==drafts.end()) {
            const auto label=fs::u8path(files.Charts()[i]).stem().u8string();
            drafts.push_back({std::move(timing),key,label});
        }
    }
    std::error_code ec;
    fs::create_directories(root_,ec);
    if (ec) return failed("Cannot create Songs folder.");
    const auto root=fs::canonical(root_,ec);
    if (ec) return failed("Cannot access Songs folder.");
    const auto incoming=root.parent_path()/"Incoming";
    fs::create_directories(incoming,ec);
    if (ec) return failed("Cannot create staging folder.");

    std::uint64_t totalAudio=0;
    std::string cachedAudio,cachedKey;
    for (const auto& draft:drafts) {
        if (stopped()) return failed("Import cancelled.");
        const auto ext=OsuSource::Extension(fs::u8path(draft.timing.audioFile));
        if (core::DetectMusicFileType(ext)==core::MusicFileType::Unsupported)
            return failed("LOCUS supports WAV, MP3 and OGG Vorbis audio.");
        if (draft.key!=cachedKey) {
            if (!files.ReadAsset(draft.timing.audioFile,kMaxPackageAssetBytes,cachedAudio,error))
                return failed(error);
            cachedKey=draft.key;
        }
        totalAudio+=cachedAudio.size();
        if (totalAudio>kMaxPackageBytes) return failed("OSZ exceeds the installed audio budget.");

        SongSetManifest manifest;
        manifest.id=NewLocalId();
        manifest.title=drafts.size()>1 ? draft.label : source.stem().u8string();
        if (!core::utf8::ValidName(manifest.title,kMaxSongMetadataCharacters,kMaxSongMetadataBytes))
            manifest.title="Imported song";
        manifest.audioFile="audio"+ext;
        manifest.previewStartMs=draft.timing.previewMs;
        manifest.tempoMap=draft.timing.tempoMap;
        manifest.bpm=manifest.tempoMap.front().bpm;
        manifest.offsetMs=static_cast<int>(manifest.tempoMap.front().timeMs);

        const auto stagePath=incoming/("osu-"+manifest.id);
        if (!fs::create_directory(stagePath,ec) || ec) return failed("Cannot allocate staging folder.");
        Stage stage{stagePath};
        if (!Write(stage.path/manifest.audioFile,cachedAudio,error) ||
            !EncodeSongSetManifest(manifest,bytes,error) ||
            !Write(stage.path/"set.locus.json",bytes,error)) return failed(error);

        core::LoadedChart chart;
        chart.title="Draft";
        chart.audioPath=manifest.audioFile;
        chart.difficultyId=NewLocalId();
        chart.route.ticksPerBeat=48;
        chart.route.snapDivision=4;
        if (!ApplySongTiming(chart,manifest.tempoMap,error) ||
            !core::SerializeChartJson(chart,bytes,error) ||
            !Write(stage.path/(chart.difficultyId+".locus.json"),bytes,error)) return failed(error);
        ValidatedPackage checked;
        if (!ValidateStagedPackage(stage.path,checked,error)) return failed(error);

        const auto target=root/("osu-"+manifest.id);
        {
            FolderWriteLock lock;
            if (!lock.Acquire(root,error)) return failed(error);
            if (stopped()) return failed("Import cancelled.");
            MarkDiskMutation();
            if (!MovePathNoReplace(stage.path,target,ec)) return failed("Cannot install osu! draft: "+ec.message());
        }
        stage.path.clear();
        LibraryImportResult result;
        result.source=source;
        result.installed=target;
        result.package=true;
        batch.files.push_back(std::move(result));
    }
    reconcile();
    return batch;
}
} // namespace locus::app
