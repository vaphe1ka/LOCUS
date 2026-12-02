#include "app/chart_file.h"
#include "app/chart_file_fingerprint.h"

#include "app/local_file_io.h"
#include "app/path_containment.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace locus::app {

bool OpenChartWithAudioPath(const std::filesystem::path& chartFile,
                            core::LoadedChart& chart,
                            std::filesystem::path& absoluteAudioPath,
                            std::string& error,
                            const std::uint64_t* expectedFingerprint,
                            std::uint64_t* actualFingerprint,
                            std::size_t* actualBytes) {
    if (actualBytes) *actualBytes = 0;
    std::vector<std::uint8_t> bytes;
#ifdef _WIN32
    if (!ReadLocalFileBytes(chartFile.native(), bytes, error, kMaxChartFileBytes)) {
        error = "Chart file: " + error;
        return false;
    }
#else
    std::ifstream input(chartFile,std::ios::binary | std::ios::ate);
    const auto size=input.tellg();
    if (size<=0 || size>static_cast<std::streamoff>(kMaxChartFileBytes)) {
        error="Chart file is inaccessible, empty or exceeds 8 MiB.";
        return false;
    }
    bytes.resize(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(size)) ||
        input.peek()!=std::char_traits<char>::eof()) {
        error="Cannot read chart file.";
        return false;
    }
#endif
    if (actualBytes) *actualBytes = bytes.size();
    const std::string_view contents(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    if (expectedFingerprint || actualFingerprint) {
        const auto fingerprint = ChartContentFingerprint(contents);
        if (actualFingerprint) *actualFingerprint = fingerprint;
        if (expectedFingerprint && fingerprint != *expectedFingerprint) {
            error = "Difficulty changed on disk; refresh the library.";
            return false;
        }
    }
    core::LoadedChart parsed;
    if (!core::ParseChartJson(contents,parsed,error)) {
        return false;
    }

    std::error_code status;
    const auto root = std::filesystem::canonical(
        chartFile.parent_path(), status);
    if (status) {
        error = "Chart directory could not be accessed.";
        return false;
    }
    const auto resolved = std::filesystem::canonical(
        root / std::filesystem::u8path(parsed.audioPath), status);
    if (status) {
        error = "audioPath: referenced song does not exist or cannot be accessed";
        return false;
    }
    if (!IsPathWithinDirectory(root, resolved)) {
        error = "audioPath: resolved file escapes the chart folder";
        return false;
    }
    if (!std::filesystem::is_regular_file(resolved, status) || status) {
        error = "audioPath: referenced song is not a regular file";
        return false;
    }
    chart = std::move(parsed);
    absoluteAudioPath = resolved;
    error.clear();
    return true;
}

bool OpenChartWithAudioPath(const std::wstring& chartFile, core::LoadedChart& chart,
                           std::wstring& absoluteAudioPath, std::string& error,
                           const std::uint64_t* expectedFingerprint,
                           std::uint64_t* actualFingerprint, std::size_t* actualBytes) {
    std::filesystem::path audio;
    if (!OpenChartWithAudioPath(std::filesystem::path(chartFile),chart,audio,error,
                               expectedFingerprint,actualFingerprint,actualBytes)) return false;
    absoluteAudioPath=audio.wstring();
    return true;
}

} // namespace locus::app
