#include "ui/panels/LogPanel.h"

#include <algorithm>
#include <string>

namespace wolfi::ui {

namespace {

constexpr float kLeftPad = 12.0f;
constexpr float kTopPad = 14.0f;
constexpr float kTextSize = 16.0f;
constexpr float kLineSpacing = 8.0f;
constexpr float kLineHeight = kTextSize + kLineSpacing;
constexpr float kScrollSpeed = 3.0f * kLineHeight;
// Lines kept by the panel; matches the Logger's in-memory retention.
constexpr std::size_t kMaxLines = 5000;

constexpr render::Color kInfoColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr render::Color kWarningColor{1.0f, 0.85f, 0.25f, 1.0f};
constexpr render::Color kErrorColor{1.0f, 0.35f, 0.35f, 1.0f};
constexpr render::Color kSearchMatchColor{0.22f, 0.32f, 0.22f, 1.0f};
constexpr render::Color kSearchActiveColor{0.30f, 0.46f, 0.28f, 1.0f};

const render::Color& ColorFor(logging::LogLevel level)
{
  switch (level) {
    case logging::LogLevel::Warning:
      return kWarningColor;
    case logging::LogLevel::Error:
      return kErrorColor;
    case logging::LogLevel::Info:
      break;
  }
  return kInfoColor;
}

}  // namespace

LogPanel::LogPanel()
{
  _header.label = "Log";
  _PollLogger();
}

bool LogPanel::_PollLogger()
{
  std::vector<logging::LogEntry> entries;
  _nextSequence = logging::Logger::CopyEntriesSince(_nextSequence, entries);
  if (entries.empty()) {
    return false;
  }

  for (logging::LogEntry& entry : entries) {
    _lines.push_back(LogLine{entry.sequence, entry.level, std::move(entry.message)});
  }
  while (_lines.size() > kMaxLines) {
    _lines.pop_front();
    // Keep the visible lines in place when the oldest ones are dropped.
    if (!_followTail) {
      _scrollY = std::max(0.0f, _scrollY - kLineHeight);
    }
  }
  return true;
}

float LogPanel::_VisibleHeight() const
{
  return std::max(0.0f, GetContentHeight() - GetContentTop());
}

float LogPanel::_MaxScroll() const
{
  const float total = kTopPad + static_cast<float>(_lines.size()) * kLineHeight;
  return std::max(0.0f, total - _VisibleHeight());
}

void LogPanel::Draw()
{
  if (_PollLogger() && IsSearchOpen()) {
    InvalidateSearchResults();
  }
  if (_followTail) {
    _scrollY = _MaxScroll();
  }
  _scrollY = std::clamp(_scrollY, 0.0f, _MaxScroll());

  Panel::Draw();

  const float width = GetContentWidth();
  const float contentTop = GetContentTop();
  const float contentBottom = GetContentHeight();

  // Only visit lines that intersect the visible content area.
  const float firstOffset = std::max(0.0f, _scrollY - kTopPad);
  const auto first = static_cast<std::size_t>(firstOffset / kLineHeight);
  for (std::size_t index = first; index < _lines.size(); ++index) {
    const LogLine& line = _lines[index];
    const float y = contentTop + kTopPad + static_cast<float>(index) * kLineHeight - _scrollY;
    if (y - kLineSpacing * 0.5f >= contentBottom) {
      break;
    }
    if (y + kTextSize <= contentTop) {
      continue;
    }

    const std::string id = std::to_string(line.sequence);
    if (IsActiveSearchMatch(id)) {
      Draw(0.0f, y - kLineSpacing * 0.5f, width, kLineHeight, kSearchActiveColor);
    }
    else if (IsSearchMatch(id)) {
      Draw(0.0f, y - kLineSpacing * 0.5f, width, kLineHeight, kSearchMatchColor);
    }

    DrawText(line.text, kLeftPad, y, kTextSize, ColorFor(line.level));
  }

  DrawHeader();
}

void LogPanel::OnScroll(double yoffset)
{
  _scrollY = std::clamp(_scrollY - static_cast<float>(yoffset) * kScrollSpeed, 0.0f, _MaxScroll());
  _followTail = _scrollY >= _MaxScroll() - 0.5f;
}

void LogPanel::CollectSearchCandidates(std::vector<functions::SearchCandidate>& out)
{
  for (const LogLine& line : _lines) {
    // Line ids are their logger sequence numbers, which stay stable when old lines are dropped.
    out.push_back(functions::SearchCandidate{std::to_string(line.sequence), line.text});
  }
}

void LogPanel::RevealSearchMatch(const std::string& id)
{
  for (std::size_t index = 0; index < _lines.size(); ++index) {
    if (std::to_string(_lines[index].sequence) != id) {
      continue;
    }

    const float lineTop = kTopPad + static_cast<float>(index) * kLineHeight;
    const float lineBottom = lineTop + kLineHeight;
    if (lineTop < _scrollY) {
      _scrollY = lineTop;
    }
    else if (lineBottom > _scrollY + _VisibleHeight()) {
      _scrollY = lineBottom - _VisibleHeight();
    }
    _scrollY = std::clamp(_scrollY, 0.0f, _MaxScroll());
    _followTail = _scrollY >= _MaxScroll() - 0.5f;
    return;
  }
}

}  // namespace wolfi::ui
