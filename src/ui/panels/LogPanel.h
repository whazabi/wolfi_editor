#pragma once

#include "logging/Logger.h"
#include "ui/Panel.h"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace wolfi::ui {

class LogPanel : public Panel {
 public:
  using Panel::Panel;

  LogPanel();

  using Panel::Draw;

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::Log; }
  void Draw() override;
  void OnScroll(double yoffset) override;

 protected:
  void CollectSearchCandidates(std::vector<functions::SearchCandidate>& out) override;
  void RevealSearchMatch(const std::string& id) override;

 private:
  struct LogLine {
    std::uint64_t sequence = 0;
    logging::LogLevel level = logging::LogLevel::Info;
    std::string text;
  };

  // Pulls new entries from the Logger. Returns true when lines were added.
  bool _PollLogger();
  [[nodiscard]] float _VisibleHeight() const;
  [[nodiscard]] float _MaxScroll() const;

  std::deque<LogLine> _lines;
  std::uint64_t _nextSequence = 0;
  float _scrollY = 0.0f;
  // Keeps the view pinned to the newest line until the user scrolls up.
  bool _followTail = true;
};

}  // namespace wolfi::ui
