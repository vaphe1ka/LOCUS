#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace locus::app {

// Shared boundary for disk-backed images. Song backgrounds use it now and
// future skin textures can use it without knowing about Song Sets.
inline bool SafeImageFilename(std::string_view name) noexcept {
    if (name.empty() || name == "." || name == ".." || name.size() > 255)
        return false;
    for (unsigned char c : name)
        if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':')
            return false;
    const auto dot = name.find_last_of('.');
    if (dot == std::string_view::npos) return false;
    std::string extension(name.substr(dot));
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".png" || extension == ".jpg" || extension == ".jpeg";
}

inline constexpr std::uintmax_t kMaxImageAssetBytes = 24ULL * 1024ULL * 1024ULL;

// Sniff a supported image signature without trusting a foreign filename.
// This is identification only: the staged file still needs validation.
inline std::string_view ImageAssetExtension(std::string_view bytes) noexcept {
    if (bytes.size()>=24 && bytes.substr(0,8)=="\x89PNG\r\n\x1a\n" &&
        bytes.substr(12,4)=="IHDR") return ".png";
    if (bytes.size()>=3 && bytes.substr(0,3)=="\xff\xd8\xff") return ".jpg";
    return {};
}

// Check the dimensions in the actual encoded buffer before invoking a
// decoder. JPEG dimensions reside in a SOF marker, not necessarily in the
// first 24 bytes. Stop at SOS; never scan compressed entropy-coded data.
inline bool SupportedImageDimensions(std::string_view bytes) noexcept {
    const auto byte=[&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    const auto be16=[&](std::size_t i) { return (unsigned(byte(i))<<8)|byte(i+1); };
    const auto valid=[](unsigned w,unsigned h) { return w && h && w<=8192 && h<=8192; };
    const auto format=ImageAssetExtension(bytes);
    if (format==".png") {
        const auto be32=[&](std::size_t i) {
            return (std::uint32_t(byte(i))<<24)|(std::uint32_t(byte(i+1))<<16)|
                   (std::uint32_t(byte(i+2))<<8)|byte(i+3);
        };
        return valid(be32(16),be32(20));
    }
    if (format!=".jpg") return false;
    std::size_t at=2;
    while (at<bytes.size()) {
        if (byte(at++)!=0xff) return false;
        while (at<bytes.size() && byte(at)==0xff) ++at;
        if (at==bytes.size()) return false;
        const auto marker=byte(at++);
        if (marker==0xda || marker==0xd9 || marker==0 || marker==0xd8) return false;
        if (marker==1 || (marker>=0xd0 && marker<=0xd7)) continue;
        if (bytes.size()-at<2) return false;
        const auto length=be16(at);
        if (length<2 || length>bytes.size()-at) return false;
        if (marker>=0xc0 && marker<=0xcf && marker!=0xc4 && marker!=0xc8 && marker!=0xcc)
            return length>=8 && valid(be16(at+5),be16(at+3));
        at+=length;
    }
    return false;
}

inline bool ValidateImageAssetFile(const std::filesystem::path& path,
                                   std::string& error) {
    if (!SafeImageFilename(path.filename().u8string())) {
        error = "Image must be a PNG/JPEG with a safe filename.";
        return false;
    }
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size < 24 || size > kMaxImageAssetBytes) {
        error = "Image is missing, empty or larger than 24 MiB.";
        return false;
    }
    std::ifstream stream(path, std::ios::binary);
    std::array<unsigned char, 24> bytes{};
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
        error = "Cannot read image header.";
        return false;
    }
    const auto signature=ImageAssetExtension(std::string_view(
        reinterpret_cast<const char*>(bytes.data()),bytes.size()));
    const bool png=signature==".png";
    const bool jpeg=signature==".jpg";
    std::string ext = path.extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c){return static_cast<char>(std::tolower(c));});
    if ((ext == ".png" && png) ||
        ((ext == ".jpg" || ext == ".jpeg") && jpeg)) {
        if (png) {
            const auto get32 = [&](int offset) {
                return (static_cast<std::uint32_t>(bytes[offset]) << 24) |
                       (static_cast<std::uint32_t>(bytes[offset+1]) << 16) |
                       (static_cast<std::uint32_t>(bytes[offset+2]) << 8) |
                        static_cast<std::uint32_t>(bytes[offset+3]);
            };
            if (!get32(16) || !get32(20) ||
                get32(16) > 8192 || get32(20) > 8192) {
                error = "Image dimensions must be between 1 and 8192.";
                return false;
            }
            // A file with only a PNG header is not an importable image.
            // IEND must be the final, complete PNG chunk.
            if (size < 45) {
                error = "PNG image data is incomplete.";
                return false;
            }
            std::array<unsigned char, 12> end{};
            stream.seekg(-static_cast<std::streamoff>(end.size()), std::ios::end);
            if (!stream.read(reinterpret_cast<char*>(end.data()), end.size()) ||
                end != std::array<unsigned char, 12>{
                    0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82}) {
                error = "PNG is truncated or missing its IEND chunk.";
                return false;
            }
        } else {
            // A bare JPEG SOI marker does not mean the image was imported.
            std::array<unsigned char, 2> end{};
            stream.seekg(-static_cast<std::streamoff>(end.size()), std::ios::end);
            if (!stream.read(reinterpret_cast<char*>(end.data()), end.size()) ||
                end[0] != 0xff || end[1] != 0xd9) {
                error = "JPEG is truncated or missing its EOI marker.";
                return false;
            }
        }
        error.clear();
        return true;
    }
    error = "Image file signature does not match its extension.";
    return false;
}

} // namespace locus::app
