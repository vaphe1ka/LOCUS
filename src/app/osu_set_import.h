#pragma once
#include "core/osu_taiko.h"
#include <filesystem>
namespace locus::app {
core::TaikoAudio AnalyzeInstalledTaikoAudio(const std::filesystem::path& path,
                                           std::int64_t throughMs);
bool ReadOsuTaikoFile(const std::filesystem::path& path, core::TaikoBeatmap& map,
                      std::string& error);
}
