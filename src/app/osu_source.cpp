#include "app/osu_source.h"
#include "app/song_archive.h"
#include "core/utf8.h"
#include <miniz.h>
#include <algorithm>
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
}
struct OsuSource::Zip {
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

OsuSource::OsuSource() = default;
OsuSource::~OsuSource() = default;

std::string OsuSource::Extension(const fs::path& path) {
    return Lower(path.extension().u8string());
}

bool OsuSource::Open(const fs::path& path,std::string& error) {
    charts_.clear();
    zip_.reset();
    path_=path;
    if (Extension(path)==".osu") {
        charts_.push_back(path.filename().u8string());
    } else if (Extension(path)==".osz") {
        auto zip=std::make_unique<Zip>();
        if (!zip->Open(path,error)) return false;
        std::uint64_t total=0;
        for (const auto& entry:zip->entries) {
            if (entry.first.size()<4 || entry.first.substr(entry.first.size()-4)!=".osu") continue;
            mz_zip_archive_file_stat info{};
            if (!mz_zip_reader_file_stat(&zip->archive,entry.second,&info) ||
                info.m_uncomp_size>MaxChartBytes || charts_.size()>=kMaxPackageEntries-3 ||
                (total+=info.m_uncomp_size)>kMaxPackageBytes)
                return Fail(error,"OSZ exceeds map budget.");
            charts_.push_back(entry.first);
        }
        zip_=std::move(zip);
    } else return Fail(error,"Expected an OSU or OSZ file.");
    if (charts_.empty()) return Fail(error,"No osu! maps in the archive.");
    error.clear();
    return true;
}

bool OsuSource::ReadChart(std::size_t index,std::string& bytes,std::string& error) const {
    if (index>=charts_.size()) return Fail(error,"Source difficulty is out of range.");
    return zip_ ? zip_->Asset(charts_[index],MaxChartBytes,bytes,error) :
        Read(path_,MaxChartBytes,bytes,error);
}

bool OsuSource::ReadAsset(const std::string& name,std::uint64_t limit,
                          std::string& bytes,std::string& error) const {
    if (zip_) return zip_->Asset(name,limit,bytes,error);
    if (!SafeLooseAsset(name)) return Fail(error,"Unsafe loose osu! asset path.");
    const auto file=path_.parent_path()/fs::u8path(name);
    std::error_code ec;
    if (fs::is_symlink(file,ec) || ec) return Fail(error,"Unsafe loose osu! asset.");
    return Read(file,limit,bytes,error);
}

} // namespace locus::app
