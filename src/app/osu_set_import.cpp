#include "app/osu_set_import.h"
#include "app/song_library.h"
#include "app/taiko_audio.h"
#include "app/song_archive.h"
#include "app/image_asset_file.h"
#include "app/song_set_storage.h"
#include "app/song_timing.h"
#include "app/package_validation.h"
#include "app/atomic_move.h"
#include "app/local_identity.h"
#include "core/utf8.h"
#include "core/taiko_guide_index.h"
#include <miniz.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <utility>

namespace locus::app {
namespace fs=std::filesystem;
namespace {
bool Fail(std::string& error,const std::string& message) { error=message; return false; }
bool Read(const fs::path& path,std::uint64_t limit,std::string& out,std::string& error) {
    std::error_code ec;
    const auto size=fs::file_size(path,ec);
    if (ec || size==0 || size>limit) return Fail(error,"Invalid or oversized osu! input.");
    std::ifstream in(path,std::ios::binary);
    out.resize(static_cast<std::size_t>(size));
    if (!in.read(out.data(),static_cast<std::streamsize>(out.size())) ||
        in.peek()!=std::char_traits<char>::eof()) return Fail(error,"Cannot read osu! input.");
    return true;
}
bool Write(const fs::path& path,const std::string& bytes,std::string& error) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    out.close();
    return out ? true : Fail(error,"Cannot write staged osu! asset.");
}
std::string Lower(std::string text) {
    for (auto& c:text) if (c>='A' && c<='Z') c+='a'-'A';
    return text;
}
std::string AssetKey(std::string name) {
    std::replace(name.begin(),name.end(),'\\','/');
    return Lower(std::move(name));
}
bool SafeLooseAsset(const std::string& name) {
    return !name.empty() && name!="." && name!=".." && name.find_first_of("/\\:") == name.npos &&
        name.find('\0')==name.npos;
}
struct Stage {
    fs::path path;
    ~Stage() { if (!path.empty()) {std::error_code ec;fs::remove_all(path,ec);} }
};
struct Zip {
    mz_zip_archive archive{};
    std::ifstream input;
    bool opened=false;
    std::map<std::string,mz_uint> entries;
    ~Zip() { if (opened) mz_zip_reader_end(&archive); }
    static size_t ReadAt(void* opaque,mz_uint64 offset,void* buffer,size_t size) {
        auto& in=*static_cast<std::ifstream*>(opaque);
        in.clear();
        in.seekg(static_cast<std::streamoff>(offset));
        if (!in) return 0;
        in.read(static_cast<char*>(buffer),static_cast<std::streamsize>(size));
        return static_cast<size_t>(in.gcount());
    }
    bool Open(const fs::path& path,std::string& error) {
        std::error_code ec;
        const auto size=fs::file_size(path,ec);
        if (ec || size==0 || size>kMaxPackageBytes)
            return Fail(error,"Invalid or oversized OSZ archive.");
        input.open(path,std::ios::binary);
        if (!input) return Fail(error,"Cannot open OSZ archive.");
        archive.m_pRead=ReadAt;
        archive.m_pIO_opaque=&input;
        opened=mz_zip_reader_init(&archive,size,0)!=0;
        if (!opened) return Fail(error,"Invalid OSZ ZIP archive.");
        const auto count=mz_zip_reader_get_num_files(&archive);
        if (count>4096) return Fail(error,"OSZ has too many entries.");
        for (mz_uint i=0;i<count;++i) {
            if (mz_zip_reader_is_file_a_directory(&archive,i)) continue;
            const auto length=mz_zip_reader_get_filename(&archive,i,nullptr,0);
            if (length<2 || length>4096) return Fail(error,"Invalid OSZ entry name.");
            std::string name(length,'\0');
            if (mz_zip_reader_get_filename(&archive,i,name.data(),length)!=length)
                return Fail(error,"Cannot read OSZ entry name.");
            name.pop_back();
            if (name.find('\0')!=name.npos || !core::utf8::Valid(name))
                return Fail(error,"Invalid OSZ entry name.");
            if (!entries.emplace(AssetKey(name),i).second)
                return Fail(error,"Ambiguous OSZ entry names.");
        }
        return true;
    }
    bool Extract(mz_uint i,std::uint64_t limit,std::string& out,std::string& error) {
        mz_zip_archive_file_stat info{};
        if (!mz_zip_reader_file_stat(&archive,i,&info) || info.m_uncomp_size==0 ||
            info.m_uncomp_size>limit) return Fail(error,"Invalid or oversized OSZ entry.");
        out.resize(static_cast<std::size_t>(info.m_uncomp_size));
        if (!mz_zip_reader_extract_to_mem(&archive,i,out.data(),out.size(),0))
            return Fail(error,"Cannot decompress or verify OSZ entry.");
        return true;
    }
    bool Asset(const std::string& name,std::uint64_t limit,std::string& out,std::string& error) {
        const auto it=entries.find(AssetKey(name));
        if (it==entries.end()) return Fail(error,"OSZ is missing referenced asset: "+name);
        return Extract(it->second,limit,out,error);
    }
};
std::string Name(std::string value) {
    return core::utf8::ValidName(value,kMaxSongMetadataCharacters,kMaxSongMetadataBytes)?value:std::string{};
}
}
bool ReadOsuTaikoFile(const fs::path& path,core::TaikoBeatmap& map,std::string& error) {
    std::string bytes;
    return Read(path,core::kMaxTaikoFileBytes,bytes,error) && core::ParseOsuTaiko(bytes,map,error);
}

core::TaikoAudio AnalyzeInstalledTaikoAudio(const fs::path& path,std::int64_t throughMs) {
    // A missing analysis must never prevent chart-only conversion.
    std::string bytes,error;
    if (!Read(path,kMaxPackageAssetBytes,bytes,error)) return {};
    return AnalyzeTaikoAudio(bytes,core::DetectMusicFileType(path.extension().wstring()),throughMs);
}

bool SongLibrary::ImportOsuSet(const fs::path& source,const core::TaikoOptions& options,
                               fs::path& installedSet,std::string& error) {
    installedSet.clear();
    const bool archive=Lower(source.extension().u8string())==".osz";
    Zip zip;
    std::vector<core::TaikoBeatmap> maps;
    std::uint64_t mapBytes=0;
    if (archive) {
        if (!zip.Open(source,error)) return false;
        for (const auto& entry:zip.entries) {
            if (entry.first.size()<4 || entry.first.substr(entry.first.size()-4)!=".osu") continue;
            std::string data;
            if (!zip.Extract(entry.second,core::kMaxTaikoFileBytes,data,error)) return false;
            mapBytes+=data.size();
            if (mapBytes>kMaxPackageBytes || maps.size()>=kMaxPackageEntries-3)
                return Fail(error,"OSZ exceeds map budget.");
            core::TaikoBeatmap map;
            if (!core::ParseOsuTaiko(data,map,error)) {
                if (error=="Select a native osu!taiko (Mode: 1) map.") continue;
                return false;
            }
            maps.push_back(std::move(map));
        }
    } else {
        core::TaikoBeatmap map;
        if (!ReadOsuTaikoFile(source,map,error)) return false;
        maps.push_back(std::move(map));
    }
    if (maps.empty()) return Fail(error,"No native osu!taiko difficulties in this set.");
    const auto& first=maps.front();
    if (first.audioFile.empty()) return Fail(error,"osu! map has no AudioFilename.");
    for (const auto& map:maps)
        if (AssetKey(map.audioFile)!=AssetKey(first.audioFile))
            return Fail(error,"osu! difficulties use different audio files.");
    const auto audioExt=Lower(fs::u8path(first.audioFile).extension().u8string());
    if (core::DetectMusicFileType(audioExt)==core::MusicFileType::Unsupported)
        return Fail(error,"LOCUS supports WAV, MP3 and OGG Vorbis audio.");
    SongSetManifest manifest;
    manifest.id=NewLocalId();
    manifest.title=Name(first.songTitle);
    if (manifest.title.empty()) manifest.title=Name(source.stem().u8string());
    if (manifest.title.empty()) manifest.title="Imported osu! set";
    manifest.artist=Name(first.artist);
    manifest.mapper=Name(first.creator);
    auto tags=ParseSongSetTags(first.tags);
    if (ValidSongSetTags(tags)) manifest.tags=std::move(tags);
    manifest.previewStartMs=std::clamp(first.previewMs,0,kMaxSongPreviewStartMs);
    manifest.audioFile="audio"+audioExt;
    for (const auto& marker:first.timing) {
        const core::TempoMarker m{static_cast<std::int64_t>(std::llround(marker.startMs)),60000.0/marker.beatMs};
        if (!manifest.tempoMap.empty() && manifest.tempoMap.back().timeMs==m.timeMs)
            manifest.tempoMap.back()=m;
        else manifest.tempoMap.push_back(m);
    }
    if (!core::ValidTempoMap(manifest.tempoMap,error)) return false;
    manifest.bpm=manifest.tempoMap.front().bpm;
    manifest.offsetMs=static_cast<int>(manifest.tempoMap.front().timeMs);
    std::error_code ec;
    fs::create_directories(root_,ec);
    if (ec) return Fail(error,"Cannot create Songs folder.");
    const auto root=fs::canonical(root_,ec);
    if (ec) return Fail(error,"Cannot access Songs folder.");
    const auto incoming=root.parent_path()/"Incoming";
    fs::create_directories(incoming,ec);
    if (ec) return Fail(error,"Cannot create staging folder.");
    Stage stage;
    const auto stagePath=incoming/("osu-"+manifest.id);
    if (!fs::create_directory(stagePath,ec) || ec) return Fail(error,"Cannot allocate osu! staging folder.");
    stage.path=stagePath;
    auto asset=[&](const std::string& name,std::uint64_t limit,std::string& data) {
        if (archive) return zip.Asset(name,limit,data,error);
        if (!SafeLooseAsset(name)) return Fail(error,"Unsafe loose osu! asset path.");
        const auto file=source.parent_path()/fs::u8path(name);
        if (fs::is_symlink(file,ec) || ec) return Fail(error,"Unsafe loose osu! asset.");
        return Read(file,limit,data,error);
    };
    std::string bytes;
    if (!asset(first.audioFile,kMaxPackageAssetBytes,bytes) ||
        !Write(stage.path/manifest.audioFile,bytes,error)) return false;
    core::TaikoAudio audio;
    if (options.UsesAudio()) {
        std::int64_t last=0;
        for (const auto& map:maps) last=std::max(last,map.notes.back().timeMs);
        audio=AnalyzeTaikoAudio(bytes,core::DetectMusicFileType(fs::u8path(manifest.audioFile).extension().wstring()),last);
    }
    bytes.clear();
    for (const auto& map:maps) {
        if (map.backgroundFile.empty()) continue;
        const auto ext=Lower(fs::u8path(map.backgroundFile).extension().u8string());
        if (ext!=".jpg" && ext!=".jpeg" && ext!=".png") continue;
        if (!asset(map.backgroundFile,kMaxImageAssetBytes,bytes)) return false;
        // osu! sets can contain PNG data with a JPEG filename (or vice
        // versa). Canonicalize only at the foreign import boundary.
        const auto actual=ImageAssetExtension(bytes);
        if (actual.empty()) return Fail(error,"Unsupported osu! background image data.");
        manifest.backgroundFile="background"+std::string(actual);
        const auto background=stage.path/manifest.backgroundFile;
        if (!Write(background,bytes,error) ||
            !ValidateImageAssetFile(background,error)) return false;
        break;
    }
    bytes.clear();
    if (!EncodeSongSetManifest(manifest,bytes,error) ||
        !Write(stage.path/"set.locus.json",bytes,error)) return false;
    // Keep the original metadata/timing authority above. Generate sparse
    // charts first; each contributes newly introduced hits to the family.
    // Stable ordering retains the archive's deterministic tie breaking.
    std::stable_sort(maps.begin(),maps.end(),[](const auto& a,const auto& b) {
        return a.notes.size()<b.notes.size();
    });
    const bool guideEnabled=maps.size()>1 && options.style!=core::TaikoStyle::Classic &&
        options.weights.Percent(core::TaikoWeight::Guide)>0;
    core::TaikoGuideIndex family;
    for (const auto& map:maps) {
        core::LoadedChart chart;
        const auto guide=guideEnabled ? family.Match(map.notes) : core::TaikoGuide{};
        if (!core::ConvertOsuTaiko(map,options,chart,error,audio,guide)) return false;
        if (guideEnabled && &map!=&maps.back()) {
            for (std::size_t i=0;i<map.notes.size();++i)
                family.Remember(map.notes[i],chart.route.turns[i].direction);
        }
        chart.difficultyId=NewLocalId();
        chart.audioPath=manifest.audioFile;
        if (!ApplySongTiming(chart,manifest.tempoMap,error) ||
            !core::SerializeChartJson(chart,bytes,error)) return false;
        if (!Write(stage.path/(chart.difficultyId+".locus.json"),bytes,error)) return false;
    }
    ValidatedPackage validated;
    if (!ValidateStagedPackage(stage.path,validated,error)) return false;
    const auto target=root/("osu-"+manifest.id);
    {
        FolderWriteLock lock;
        if (!lock.Acquire(root,error)) return false;
        MarkDiskMutation();
        MovePathNoReplace(stage.path,target,ec);
        if (ec) return Fail(error,"Cannot publish converted osu! set: "+ec.message());
    }
    stage.path.clear();
    installedSet=target;
    std::string notice;
    if (!Refresh(notice)) return Fail(error,"Set saved, but library refresh failed: "+notice);
    const auto found=std::find_if(songs_.begin(),songs_.end(),[&](const auto& s){return s.folder==target;});
    if (found==songs_.end() || found->charts.size()!=maps.size())
        return Fail(error,"Set saved, but not all difficulties were indexed: "+notice);
    error.clear();
    return true;
}
}
