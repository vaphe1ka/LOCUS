#pragma once

#include "app/image_cover_geometry.h"
#include "raylib.h"

#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <string>

namespace locus::app {

// Reusable GPU image resource. No Song Set or gameplay dependencies. Requires
// explicit Shutdown while raylib's window/graphics context is still alive.
class ImageAssetTexture {
public:
    ImageAssetTexture() = default;
    ~ImageAssetTexture();
    ImageAssetTexture(const ImageAssetTexture&) = delete;
    ImageAssetTexture& operator=(const ImageAssetTexture&) = delete;

    bool Sync(const std::filesystem::path& imagePath, std::string& error);
    bool SyncPreview(std::shared_ptr<const Image> pixels,std::string& error);
    void DrawCover(int targetWidth, int targetHeight,
                   unsigned char darkenOpacity) const;
    void DrawCover(Rectangle target,unsigned char darkenOpacity) const;
    void Shutdown();
    // Pending is independent of GPU readiness; useful for loading views/tests.
    bool Pending() const noexcept { return pending_; }
    bool Ready() const noexcept { return texture_.id != 0; }
private:
    struct Decoded {
        Image image{};
        std::string error;
        ~Decoded() { if (image.data) UnloadImage(image); }
    };
    void ReleaseTexture() noexcept;
    std::future<std::unique_ptr<Decoded>> reader_;
    std::uint64_t generation_=0, readingGeneration_=0;
    bool pending_=false;
    Texture2D texture_{};
    std::filesystem::path requested_;
    std::shared_ptr<const Image> preview_;
    std::string loadError_;
};
} // namespace locus::app
