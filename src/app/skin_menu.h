#pragma once

#include "app/skin.h"
#include "app/viewport.h"
#include "raylib.h"

#include <filesystem>
#include <cstdint>
#include <string>
#include <vector>

namespace locus::app {

enum class SkinCommand {
    None, Load, Save, SaveAs, Reset, ActivateProfile, StoreProfile, RefreshProfiles,
    DeleteProfile, RestoreProfile, OpenProfilesFolder, LoadHitSound, ClearHitSound, PreviewHitSound
};
struct SkinProfileItem {
    std::filesystem::path path;
    std::string name;
};

struct SkinUi {
    int page = 3;               // 0 = path, 1 = player/HUD, 2 = colors, 3 = skins (first tab), 4 = audio
    int selectedColor = 1;
    bool dirty = false;
    bool editingName = false;
    bool nameSelectAll = false;
    std::string previousName;

    int editingNumberRow = -1;  // numeric field focused on current page
    bool numberSelectAll = false;
    std::string numberBuffer;   // don't change a live value until validated
    int draggingRow = -1;       // path/player sliders only
    int draggingColor = 0;      // 1=hue wheel, 2=saturation/value square
    float pickerHue = 0.0f;     // survives hue changes on grayscale colors
    bool editingHex = false, hexSelectAll = false;
    std::string hexBuffer;      // #RRGGBB or #RRGGBBAA
    std::vector<SkinProfileItem> profiles;
    std::uint64_t profilesRevision = 0;
    int selectedProfile = -1, profileOffset = 0;
    std::filesystem::path pendingDeleteProfile; // Captured file identity for confirmation.

    std::string notice = "COLOR WHEEL + HEX; SKINS IN PERSONAL PROFILES FOLDER";
    bool noticeError = false;
    Skin saved;                 // last applied profile, for cancel/back
};

// Only the actual route preview remains raylib-rendered inside a native RmlUi panel.
void DrawNativeSkinPreview(Font font, const Skin& skin, Rectangle physicalBounds);
// The native HSV widget uses the original SKINS color-wheel geometry,
// transformed to an RmlUi-owned rectangle. Both hit-testing and rendering
// share this transform and the existing SkinColorFromHsv model.
void DrawNativeSkinColorWheel(const Skin& skin, const SkinUi& ui,
                              Rectangle physicalBounds, Rectangle clipBounds);
ViewportTransform SkinColorWheelViewport(Rectangle physicalBounds) noexcept;
void BeginSkinColorDrag(Vector2 logicalMouse, Skin& skin, SkinUi& ui);
void UpdateSkinColorDrag(Vector2 logicalMouse, Skin& skin, SkinUi& ui);
SkinCommand SkinMenuClick(Vector2 mouse, Skin& skin, SkinUi& ui);

// Consumed keyboard input while the name or a number is being edited.
bool SkinMenuEditingText(const SkinUi& ui) noexcept;
void HandleSkinTextInput(Skin& skin, SkinUi& ui);
// Commit on blur as well as Enter; invalid input keeps focus and the old value.
bool FinishSkinTextInput(Skin& skin, SkinUi& ui, bool apply);
// Called every frame, even when no new click arrives.
void UpdateSkinSliderDrag(Vector2 mouse, bool leftHeld, Skin& skin, SkinUi& ui);

Rectangle SkinBackButton();
Rectangle SkinTabButton(int index);
Rectangle SkinActionButton(int index);
Rectangle SkinNumberInputRect(int page, int row);
Rectangle SkinSliderRect(int page, int row);
Rectangle SkinHexRect();
Rectangle SkinColorSquareRect();
Vector2 SkinColorWheelCenter();
Rectangle SkinProfileRow(int index);
Rectangle SkinProfileActionRect(int index);
Rectangle SkinProfilesFolderRect();
Rectangle SkinDeleteConfirmRect();
Rectangle SkinDeleteCancelRect();

} // namespace locus::app
