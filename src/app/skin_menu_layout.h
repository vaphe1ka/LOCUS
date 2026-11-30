#pragma once

#include "app/skin_controls.h"
#include "app/skin_menu.h"
#include "raylib.h"

namespace locus::app::skin_detail {

// Shared hue/SV canvas geometry; other controls are owned by RmlUi.
constexpr float kWheelInner = 64.0f;
constexpr float kWheelOuter = 84.0f;
constexpr float kPi = 3.14159265358979323846f;

} // namespace locus::app::skin_detail
