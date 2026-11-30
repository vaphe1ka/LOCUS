#pragma once
#include "core/osu_taiko.h"
#include <filesystem>
namespace locus::app {
inline constexpr std::int64_t kTaikoFullTrackMs=86400000;
core::TaikoAudio AnalyzeInstalledTaikoAudio(const std::filesystem::path& path,
                                           std::int64_t throughMs,const std::atomic<bool>* cancelled = nullptr);
bool ReadOsuTaikoFile(const std::filesystem::path& path, core::TaikoBeatmap& map,
                      std::string& error);
}
