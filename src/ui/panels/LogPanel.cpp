#include "ui/panels/LogPanel.h"

#include <string>

namespace wolfi::ui {

namespace {

constexpr float kLeftPad = 12.0f;
constexpr float kLineSpacing = 8.0f;
constexpr render::Color kSearchMatchColor{0.22f, 0.32f, 0.22f, 1.0f};
constexpr render::Color kSearchActiveColor{0.30f, 0.46f, 0.28f, 1.0f};

}  // namespace

LogPanel::LogPanel()
{
  _header.label = "Log";
  _lines = {
      LogLine{"Vulkan dynamic rendering online", 20.0f, render::Color{0.86f, 0.88f, 0.92f, 1.0f}},
      LogLine{"> MSDF test text rendering", 16.0f, render::Color{0.60f, 0.86f, 0.64f, 1.0f}},
  };
}

void LogPanel::Draw()
{
  Panel::Draw();

  const float width = GetContentWidth();
  float y = GetContentTop() + 14.0f;
  for (std::size_t index = 0; index < _lines.size(); ++index) {
    const LogLine& line = _lines[index];
    // Line ids are their indices, matching CollectSearchCandidates.
    const std::string id = std::to_string(index);
    if (IsActiveSearchMatch(id)) {
      Draw(0.0f, y - kLineSpacing * 0.5f, width, line.size + kLineSpacing, kSearchActiveColor);
    }
    else if (IsSearchMatch(id)) {
      Draw(0.0f, y - kLineSpacing * 0.5f, width, line.size + kLineSpacing, kSearchMatchColor);
    }

    DrawText(line.text, kLeftPad, y, line.size, line.color);
    y += line.size + kLineSpacing;
  }

  DrawHeader();
}

void LogPanel::CollectSearchCandidates(std::vector<functions::SearchCandidate>& out)
{
  for (std::size_t index = 0; index < _lines.size(); ++index) {
    out.push_back(functions::SearchCandidate{std::to_string(index), _lines[index].text});
  }
}

}  // namespace wolfi::ui
