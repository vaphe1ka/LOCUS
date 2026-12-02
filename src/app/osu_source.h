#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace locus::app {

// Bounded access to loose osu! maps or OSZ entries. Entry names are lookups
// inside the source archive and never become output paths.
class OsuSource {
public:
    static constexpr std::size_t MaxChartBytes = 16 * 1024 * 1024;
    OsuSource();
    ~OsuSource();
    bool Open(const std::filesystem::path& path, std::string& error);
    const std::vector<std::string>& Charts() const noexcept { return charts_; }
    bool ReadChart(std::size_t index, std::string& bytes, std::string& error) const;
    bool ReadAsset(const std::string& name, std::uint64_t limit,
                   std::string& bytes, std::string& error) const;
    static std::string Extension(const std::filesystem::path& path);
private:
    struct Zip;
    std::unique_ptr<Zip> zip_;
    std::filesystem::path path_;
    std::vector<std::string> charts_;
};

} // namespace locus::app
