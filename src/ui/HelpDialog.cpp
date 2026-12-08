#include "ui/HelpDialog.h"

#include "app/BuildInfo.h"
#include "render/DrawCommands.h"
#include "ui/DialogStyle.h"
#include "ui/Icons.h"
#include "ui/KeyboardShortcuts.h"
#include "ui/Panel.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace wolfi::ui {

using namespace dialog_style;

namespace {

constexpr float kShortcutsWidth = 560.0f;
constexpr float kColumnHeaderHeight = 24.0f;
// Fraction of the dialog width at which the Shortcut column starts.
constexpr float kShortcutColumn = 0.58f;

constexpr float kAboutWidth = 320.0f;
constexpr float kAboutIconSize = 112.0f;
constexpr float kAboutPadding = 20.0f;
constexpr float kAboutRowHeight = 24.0f;
constexpr float kAboutRowGap = 8.0f;
constexpr float kAboutNameTextSize = 20.0f;
constexpr float kAboutBodyHeight = kAboutIconSize + 2.0f * (kAboutPadding + kAboutRowHeight + kAboutRowGap);
constexpr std::string_view kCopyright = "\xC2\xA9 2026 by Whazabi";

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// ShortcutsDialog

std::string_view ShortcutsDialog::_Title() const
{
  return "Keyboard Shortcuts";
}

float ShortcutsDialog::_PreferredWidth() const
{
  return kShortcutsWidth;
}

float ShortcutsDialog::_ContentHeight() const
{
  float height = 0.0f;
  for (const ShortcutSection& section : GetKeyboardShortcuts()) {
    height += kSectionHeight + kRowHeight * static_cast<float>(section.entries.size());
  }
  return height;
}

float ShortcutsDialog::_HeaderHeight() const
{
  return kColumnHeaderHeight;
}

void ShortcutsDialog::_DrawHeader(Panel& panel, const Bounds& header) const
{
  const float textY = CenteredTextY(header.y, header.height, kTextSize);
  panel.DrawText("Action", header.x + kTextPadding, textY, kTextSize, kDimTextColor);
  panel.DrawText("Shortcut", header.x + header.width * kShortcutColumn, textY, kTextSize, kDimTextColor);
  panel.Draw(header.x, header.y + header.height - 1.0f, header.width, 1.0f, kBorderColor);
}

void ShortcutsDialog::_DrawBody(Panel& panel) const
{
  const Bounds body = _BodyBounds();
  const float actionX = body.x + kTextPadding;
  const float shortcutX = body.x + body.width * kShortcutColumn;

  float rowY = _ContentTop();
  for (const ShortcutSection& section : GetKeyboardShortcuts()) {
    if (_IsInBody(rowY, kSectionHeight)) {
      panel.Draw(body.x, rowY, body.width, kSectionHeight, kSectionBackground);
      panel.DrawText(section.title, actionX, CenteredTextY(rowY, kSectionHeight, kTextSize), kTextSize, kTextColor);
    }
    rowY += kSectionHeight;

    for (std::size_t index = 0; index < section.entries.size(); ++index) {
      const ShortcutEntry& entry = section.entries[index];
      if (_IsInBody(rowY, kRowHeight)) {
        if (index % 2 == 1) {
          panel.Draw(body.x, rowY, body.width, kRowHeight, kStripeBackground);
        }
        const float textY = CenteredTextY(rowY, kRowHeight, kTextSize);
        panel.DrawText(entry.action, actionX + kRowIndent, textY, kTextSize, kTextColor);
        panel.DrawText(entry.keys, shortcutX, textY, kTextSize, kTextColor);
      }
      rowY += kRowHeight;
    }
  }
}

// ---------------------------------------------------------------------------------------------------------------
// AboutDialog

std::string_view AboutDialog::_Title() const
{
  return "About";
}

float AboutDialog::_PreferredWidth() const
{
  return kAboutWidth;
}

float AboutDialog::_ContentHeight() const
{
  return kAboutBodyHeight;
}

float AboutDialog::_BottomPadding() const
{
  return 0.0f;
}

void AboutDialog::_DrawBody(Panel& panel) const
{
  static const std::string nameAndVersion = std::string(app::kEditorName) + ' ' + app::kEditorVersion;
  static const auto iconPath = IconPath("app_icon.svg");
  const Bounds body = _BodyBounds();
  const float contentWidth = body.width - 2.0f * kTextPadding;
  const float scale = std::min({1.0f, contentWidth / kAboutIconSize, body.height / kAboutBodyHeight});
  if (scale <= 0.0f) {
    return;
  }

  const float centerX = body.x + body.width * 0.5f;
  const float contentY = body.y + (body.height - kAboutBodyHeight * scale) * 0.5f;
  const float iconY = contentY + kAboutPadding * scale;
  const float iconSize = kAboutIconSize * scale;
  panel.DrawImage(iconPath, centerX - iconSize * 0.5f, iconY, iconSize, iconSize);

  const auto drawCentered = [&](std::string_view text, float rowY, float textSize, const render::Color& color) {
    const float rowHeight = kAboutRowHeight * scale;
    textSize *= scale;
    float width = panel.MeasureTextWidth(text, textSize);
    if (width > contentWidth) {
      textSize *= contentWidth / width;
      width = contentWidth;
    }
    panel.DrawText(text, centerX - width * 0.5f, CenteredTextY(rowY, rowHeight, textSize), textSize, color);
  };
  const float nameY = iconY + iconSize + kAboutRowGap * scale;
  drawCentered(nameAndVersion, nameY, kAboutNameTextSize, kTextColor);
  const float copyrightY = nameY + (kAboutRowHeight + kAboutRowGap) * scale;
  drawCentered(kCopyright, copyrightY, kTextSize, kDimTextColor);
}

}  // namespace wolfi::ui
