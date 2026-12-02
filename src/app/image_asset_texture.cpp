#include "app/image_asset_texture.h"
#include "app/image_asset_decode.h"
#include <chrono>
#include <utility>

namespace locus::app {
ImageAssetTexture::~ImageAssetTexture() { Shutdown(); }

void ImageAssetTexture::ReleaseTexture() noexcept {
    if (Ready() && IsWindowReady()) UnloadTexture(texture_);
    texture_={};
}

bool ImageAssetTexture::Sync(const std::filesystem::path& imagePath,
                             std::string& error) {
    if(preview_){preview_.reset();ReleaseTexture();loadError_.clear();}
    if (imagePath!=requested_) {
        ++generation_;
        requested_=imagePath;
        pending_=!imagePath.empty();
        loadError_.clear();
        // Never show artwork belonging to a different chart.
        ReleaseTexture();
    }
    if (reader_.valid() && reader_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        std::unique_ptr<Decoded> decoded;
        const bool current=readingGeneration_==generation_;
        try { decoded=reader_.get(); }
        catch (...) { if (current) loadError_="Background decoding worker failed."; }
        if (current) {
            pending_=false;
            if (decoded && decoded->error.empty() && IsImageValid(decoded->image)) {
                // All GPU work stays on the window thread.
                if (IsWindowReady()) texture_=LoadTextureFromImage(decoded->image);
                if (IsTextureValid(texture_)) SetTextureFilter(texture_,TEXTURE_FILTER_BILINEAR);
                else { texture_={}; loadError_="Cannot upload background image to the GPU."; }
            } else if (decoded) {
                loadError_=decoded->error.empty()?"Cannot decode background image.":std::move(decoded->error);
            }
        }
        // Obsolete decoded pixels are freed by their owning result.
    }
    if (pending_ && !reader_.valid()) {
        try {
            readingGeneration_=generation_;
            reader_=std::async(std::launch::async,[path=requested_] {
                auto result=std::make_unique<Decoded>();
                DecodeImageAssetFile(path,result->image,result->error);
                return result;
            });
        } catch (...) {
            pending_=false;
            loadError_="Cannot start background decoding worker.";
        }
    }
    error=loadError_;
    return error.empty();
}

bool ImageAssetTexture::SyncPreview(std::shared_ptr<const Image> pixels,std::string& error) {
    if(!pixels)return Sync({},error);
    if(pixels==preview_){error=loadError_;return error.empty();}
    (void)Sync({},error);
    ++generation_;
    preview_=std::move(pixels);
    ReleaseTexture();
    loadError_.clear();
    if(IsWindowReady()&&IsImageValid(*preview_))texture_=LoadTextureFromImage(*preview_);
    if(IsTextureValid(texture_))SetTextureFilter(texture_,TEXTURE_FILTER_BILINEAR);
    else {texture_={};loadError_="Cannot upload preview artwork to the GPU.";}
    error=loadError_;return error.empty();
}
void ImageAssetTexture::DrawCover(int targetWidth, int targetHeight,
                                   unsigned char darkenOpacity) const {
    if (!Ready() || targetWidth <= 0 || targetHeight <= 0) return;
    const auto crop = ComputeImageCoverCrop(
        static_cast<float>(texture_.width), static_cast<float>(texture_.height),
        static_cast<float>(targetWidth), static_cast<float>(targetHeight));
    DrawTexturePro(texture_, {crop.x, crop.y, crop.width, crop.height},
                   {0.0f, 0.0f, static_cast<float>(targetWidth),
                    static_cast<float>(targetHeight)},
                   {0.0f, 0.0f}, 0.0f, WHITE);
    DrawRectangle(0, 0, targetWidth, targetHeight,
                  Color{0, 0, 0, darkenOpacity});
}

void ImageAssetTexture::Shutdown() {
    ++generation_;
    pending_=false;
    if (reader_.valid()) { try { (void)reader_.get(); } catch (...) {} }
    ReleaseTexture();
    requested_.clear();preview_.reset();
    loadError_.clear();
}
} // namespace locus::app
