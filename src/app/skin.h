#pragma once

#include "app/movement_speed.h"
#include "raylib.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace locus::app {

// A skin describes presentation only. Never serialize it into a song/chart.
inline constexpr float kDefaultReverseCapScale = 2.0f;

class HitSoundAsset;

struct Skin {
    std::string name = "Default";
    float lookaheadMs = 800.0f; // original song-time preview, independent of practice rate
    float backgroundDim = 65.0f; // Gameplay artwork darkening, percent
    float pathWidth = 6.0f;      // pixels near the player
    float outlineScale = 1.8f;
    float fadePower = 1.0f;      // 1 = classic LOCUS falloff
    float pathOpacity = 1.0f;
    float junctionRadius = 9.5f;
    bool junctionGlow = true;
    // 180-degree junction semicircle, measured relative to the junction radius.
    // Zero suppresses it; colour and glow are shared with the junction.
    float reverseCapScale = kDefaultReverseCapScale;

    float playerRadius = 12.5f;
    float baseSpeedPxPerSecond = kDefaultBaseSpeed; // all headings
    float cameraLagMs = 180.0f; // zero disables the camera follower
    bool playerGlow = true;
    float hitFlashScale = 1.0f;
    bool showHud = true;
    float hitErrorLength = 144.0f; // logical HUD pixels
    std::shared_ptr<const HitSoundAsset> hitSound,missSound; // independent immutable samples
    bool showHitErrorBar = false; // optional, bottom-center timing feedback

    Color background{21, 23, 33, 255};
    Color trajectory{255, 70, 84, 255};
    Color outline{49, 13, 24, 245};
    Color junction{255, 63, 72, 255};
    Color player{255, 140, 149, 255};
    Color playerCore{245, 253, 255, 255};
    Color hudBackground{22, 26, 37, 255};
    Color hudText{231, 237, 243, 255};
    Color hitFlash{255, 233, 174, 235};
    Color fieldBorder{245, 248, 252, 255}; // Thin square gameplay border.

    Color hitErrorColor{231,237,243,255};
    unsigned char BackgroundVeil() const noexcept {
        return static_cast<unsigned char>(std::lround(std::clamp(backgroundDim,0.0f,100.0f)*255.0/100.0));
    }
    bool Valid(std::string& error) const;
};

// Stable names and indices used by the interactive color editor.
constexpr int kSkinColorCount = 11;
const char* SkinColorLabel(int index) noexcept;
Color& SkinColor(Skin& skin, int index) noexcept;
const Color& SkinColor(const Skin& skin, int index) noexcept;

std::string SerializeSkin(const Skin& skin);
bool ParseSkin(std::string_view json, Skin& result, std::string& error);
// Startup may use a default if the active skin file was never created.
 // Explicit user-selected files must pass allowMissing=false so a missing
 // file is an error and cannot silently replace a draft with defaults.
bool LoadSkin(const std::filesystem::path& file, Skin& result,
              std::string& error, bool allowMissing = true);
bool SaveSkin(const std::filesystem::path& file, const Skin& skin, std::string& error);

} // namespace locus::app
