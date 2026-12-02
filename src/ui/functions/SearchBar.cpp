#include "ui/functions/SearchBar.h"

#include "render/DrawCommands.h"
#include "ui/Panel.h"
#include "ui/functions/PanelSearch.h"

#include <algorithm>
#include <string>

namespace wolfi::ui::functions {

namespace {

constexpr float kBorder = 1.0f;
constexpr float kPadding = 6.0f;
constexpr float kFieldInset = 3.0f;
constexpr float kTextSize = 13.0f;
// The renderer has no text measurement yet, so widths are estimated per character.
constexpr float kCharWidth = 6.5f;
constexpr float kCloseSize = 18.0f;

constexpr render::Color kStripBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kFieldBackground{0.09f, 0.10f, 0.13f, 1.0f};
constexpr render::Color kFieldBorder{0.40f, 0.50f, 0.68f, 1.0f};
constexpr render::Color kStripBorder{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};
constexpr render::Color kPlaceholderColor{0.45f, 0.50f, 0.58f, 1.0f};
constexpr render::Color kCounterColor{0.65f, 0.72f, 0.85f, 1.0f};
constexpr render::Color kNoMatchColor{0.90f, 0.55f, 0.50f, 1.0f};
constexpr render::Color kCloseHover{0.24f, 0.28f, 0.36f, 1.0f};

}  // namespace

void SearchBar::Layout(float y, float width)
{
  _y = y;
  _width = std::max(0.0f, width);
}

void SearchBar::Draw(Panel& panel, const PanelSearch& search) const
{
  panel.Draw(0.0f, _y, _width, kHeight, kStripBackground);
  panel.Draw(0.0f, _y + kHeight - kBorder, _width, kBorder, kStripBorder);

  const float closeX = _CloseX();
  const float fieldX = kPadding;
  const float fieldY = _y + kFieldInset;
  const float fieldHeight = kHeight - 2.0f * kFieldInset;

  // Counter text ("2 / 5" or "No matches") sits left of the close button.
  std::string counter;
  render::Color counterColor = kCounterColor;
  if (!search.Query().empty()) {
    if (search.MatchCount() == 0) {
      counter = "No matches";
      counterColor = kNoMatchColor;
    }
    else {
      counter = std::to_string(search.ActiveIndex() + 1) + " / " + std::to_string(search.MatchCount());
    }
  }
  const float counterWidth = static_cast<float>(counter.size()) * kCharWidth;
  const float fieldWidth = std::max(0.0f,
                                    closeX - kPadding - fieldX - (counter.empty() ? 0.0f : counterWidth + kPadding));

  panel.Draw(fieldX, fieldY, fieldWidth, fieldHeight, kFieldBackground);
  panel.Draw(fieldX, fieldY, fieldWidth, kBorder, kFieldBorder);
  panel.Draw(fieldX, fieldY + fieldHeight - kBorder, fieldWidth, kBorder, kFieldBorder);
  panel.Draw(fieldX, fieldY, kBorder, fieldHeight, kFieldBorder);
  panel.Draw(fieldX + fieldWidth - kBorder, fieldY, kBorder, fieldHeight, kFieldBorder);

  const float textY = _y + (kHeight - kTextSize) * 0.5f;
  const float textX = fieldX + kPadding;
  if (search.Query().empty()) {
    panel.DrawText("Search...", textX, textY, kTextSize, kPlaceholderColor);
    panel.Draw(textX - 1.0f, fieldY + 4.0f, 1.0f, fieldHeight - 8.0f, kTextColor);
  }
  else {
    // Show the tail of long queries so the caret stays visible.
    const std::size_t maxChars = static_cast<std::size_t>(std::max(1.0f, (fieldWidth - 2.0f * kPadding) / kCharWidth));
    const std::string& query = search.Query();
    const std::string visible = query.size() > maxChars ? query.substr(query.size() - maxChars) : query;
    panel.DrawText(visible, textX, textY, kTextSize, kTextColor);
    const float caretX = textX + static_cast<float>(visible.size()) * kCharWidth + 1.0f;
    panel.Draw(caretX, fieldY + 4.0f, 1.0f, fieldHeight - 8.0f, kTextColor);
  }

  if (!counter.empty()) {
    panel.DrawText(counter, closeX - kPadding - counterWidth, textY, kTextSize, counterColor);
  }

  const float closeY = _y + (kHeight - kCloseSize) * 0.5f;
  if (_closeHovered) {
    panel.Draw(closeX, closeY, kCloseSize, kCloseSize, kCloseHover);
  }
  panel.DrawText("x", closeX + (kCloseSize - kCharWidth) * 0.5f, textY, kTextSize, kTextColor);
}

void SearchBar::OnCursorPos(float cursorX, float cursorY)
{
  _closeHovered = HitClose(cursorX, cursorY);
}

bool SearchBar::Contains(float cursorX, float cursorY) const
{
  return cursorX >= 0.0f && cursorX <= _width && cursorY >= _y && cursorY <= _y + kHeight;
}

bool SearchBar::HitClose(float cursorX, float cursorY) const
{
  const float closeX = _CloseX();
  const float closeY = _y + (kHeight - kCloseSize) * 0.5f;
  return cursorX >= closeX && cursorX <= closeX + kCloseSize && cursorY >= closeY && cursorY <= closeY + kCloseSize;
}

float SearchBar::_CloseX() const
{
  return std::max(0.0f, _width - kPadding - kCloseSize);
}

}  // namespace wolfi::ui::functions
