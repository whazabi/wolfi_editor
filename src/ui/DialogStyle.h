#pragma once

#include "render/DrawCommands.h"

// Layout and colors shared by the modal dialogs (Help, Preferences) so they look alike.
namespace wolfi::ui::dialog_style {

inline constexpr float kMargin = 24.0f;
inline constexpr float kTitleHeight = 32.0f;
inline constexpr float kSectionHeight = 26.0f;
inline constexpr float kRowHeight = 22.0f;
inline constexpr float kBottomPadding = 8.0f;
inline constexpr float kBorder = 2.0f;
inline constexpr float kTextPadding = 12.0f;
inline constexpr float kRowIndent = 12.0f;
inline constexpr float kTitleTextSize = 15.0f;
inline constexpr float kTextSize = 14.0f;
inline constexpr float kCloseSize = 24.0f;
inline constexpr float kScrollStep = 40.0f;
inline constexpr float kScrollbarWidth = 4.0f;

inline constexpr render::Color kBackdrop{0.0f, 0.0f, 0.0f, 0.45f};
inline constexpr render::Color kBackground{0.13f, 0.15f, 0.20f, 1.0f};
inline constexpr render::Color kTitleBackground{0.15f, 0.18f, 0.23f, 1.0f};
inline constexpr render::Color kSectionBackground{0.19f, 0.23f, 0.30f, 1.0f};
inline constexpr render::Color kStripeBackground{0.15f, 0.17f, 0.22f, 1.0f};
inline constexpr render::Color kBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
inline constexpr render::Color kHover{0.24f, 0.28f, 0.36f, 1.0f};
inline constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};
inline constexpr render::Color kDimTextColor{0.62f, 0.67f, 0.75f, 1.0f};
inline constexpr render::Color kScrollbarColor{0.40f, 0.46f, 0.56f, 1.0f};

// Y at which text of the given size is vertically centered in a row.
[[nodiscard]] inline float CenteredTextY(float rowY, float rowHeight, float textSize)
{
  return rowY + (rowHeight - textSize) * 0.5f;
}

}  // namespace wolfi::ui::dialog_style
