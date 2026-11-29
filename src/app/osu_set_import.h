#pragma once
#include "core/osu_taiko.h"
#include <filesystem>
namespace locus::app {
bool ReadOsuTaikoFile(const std::filesystem::path& path, core::TaikoBeatmap& map,
                      std::string& error);
}
