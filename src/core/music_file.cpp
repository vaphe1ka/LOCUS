#include "core/music_file.h"

namespace locus::core {
namespace {
template<class Char>
bool EndsWithAsciiIgnoreCase(std::basic_string_view<Char> path, std::string_view suffix) noexcept {
    if (path.size()<suffix.size()) return false;
    const auto ending=path.substr(path.size()-suffix.size());
    for (std::size_t i=0;i<suffix.size();++i) {
        Char value=ending[i];
        if (value>='A' && value<='Z') value+=('a'-'A');
        if (value!=suffix[i]) return false;
    }
    return true;
}
template<class Char>
MusicFileType Detect(std::basic_string_view<Char> path) noexcept {
    if (EndsWithAsciiIgnoreCase(path,".wav")) return MusicFileType::Wav;
    if (EndsWithAsciiIgnoreCase(path,".mp3")) return MusicFileType::Mp3;
    if (EndsWithAsciiIgnoreCase(path,".ogg")) return MusicFileType::Ogg;
    return MusicFileType::Unsupported;
}
} // namespace

MusicFileType DetectMusicFileType(std::wstring_view path) noexcept { return Detect(path); }
MusicFileType DetectMusicFileType(std::string_view path) noexcept { return Detect(path); }
const char* MusicFileExtension(MusicFileType type) noexcept {
    switch (type) {
        case MusicFileType::Wav: return ".wav";
        case MusicFileType::Mp3: return ".mp3";
        case MusicFileType::Ogg: return ".ogg";
        default: return "";
    }
}
} // namespace locus::core
