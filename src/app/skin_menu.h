#pragma once

#include "app/skin.h"
#include "app/viewport.h"
#include "raylib.h"

#include <algorithm>
#include <filesystem>
#include <cstdint>
#include <string>
#include <optional>
#include <vector>

namespace locus::app {

enum class SkinCommand {
    None, Load, Save, SaveAs, Reset, ActivateProfile, StoreProfile, RefreshProfiles,
    DeleteProfile, RestoreProfile, OpenProfilesFolder, LoadHitSound, ClearHitSound, PreviewHitSound,
    LoadMissSound, ClearMissSound, PreviewMissSound
};
struct SkinProfileItem {
    std::filesystem::path path;
    std::string name;
};

// Transport controls are transient, never part of a saved skin.
struct SkinPreviewUi {
    bool available=false,paused=false,dragging=false,toggleRequested=false;
    double seconds=0.0,duration=0.0,dragFraction=0.0;
    std::optional<double> seekFraction;
    std::string status="PREPARING AUTOPLAY";
    double Fraction() const noexcept {
        // The presenter synchronizes once after mouse release, before the
        // session consumes the seek. Keep the requested position authoritative
        // across that handoff instead of briefly displaying the old cursor.
        if (dragging) return std::clamp(dragFraction,0.0,1.0);
        if (seekFraction) return std::clamp(*seekFraction,0.0,1.0);
        return duration>0.0 ? std::clamp(seconds/duration,0.0,1.0) : 0.0;
    }
    double DisplaySeconds() const noexcept {
        return dragging || seekFraction ? Fraction()*duration : seconds;
    }
};
class SkinPreviewSession;
class ImageAssetTexture;
struct PathRibbonWorkspace;

struct SkinUi {
    SkinPreviewUi preview;
    int page = 3;               // 0 = path, 1 = player/HUD, 2 = colors, 3 = skins (first tab), 4 = audio
    int selectedColor = 1;
    bool dirty = false;
    int draggingRow = -1;       // path/player sliders only
    int draggingColor = 0;      // 1=hue wheel, 2=saturation/value square
    float pickerHue = 0.0f;     // survives hue changes on grayscale colors
    std::vector<SkinProfileItem> profiles;
    std::uint64_t profilesRevision = 0;
    int selectedProfile = -1;
    std::filesystem::path pendingDeleteProfile; // Captured file identity for confirmation.

    std::string notice = "COLOR WHEEL + HEX; SKINS IN PERSONAL PROFILES FOLDER";
    bool noticeError = false;
    Skin saved;                 // last applied profile, for cancel/back
};

// Only the actual route preview remains raylib-rendered inside a native RmlUi panel.
void DrawNativeSkinPreview(Font font,const Skin& skin,Rectangle physicalBounds,
    const SkinPreviewSession& session,PathRibbonWorkspace& ribbon,double now,
    const ImageAssetTexture* background);
// The native HSV widget uses the original SKINS color-wheel geometry,
// transformed to an RmlUi-owned rectangle. Both hit-testing and rendering
// share this transform and the existing SkinColorFromHsv model.
void DrawNativeSkinColorWheel(const Skin& skin, const SkinUi& ui,
                              Rectangle physicalBounds, Rectangle clipBounds);
ViewportTransform SkinColorWheelViewport(Rectangle physicalBounds) noexcept;
void BeginSkinColorDrag(Vector2 logicalMouse, Skin& skin, SkinUi& ui);
void UpdateSkinColorDrag(Vector2 logicalMouse, Skin& skin, SkinUi& ui);
Rectangle SkinColorSquareRect();
Vector2 SkinColorWheelCenter();
} // namespace locus::app
