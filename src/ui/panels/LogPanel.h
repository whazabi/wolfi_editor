#pragma once

#include "ui/Panel.h"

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

 protected:
  void CollectSearchCandidates(std::vector<functions::SearchCandidate>& out) override;

 private:
  struct LogLine {
    std::string text;
    float size = 16.0f;
    render::Color color{0.86f, 0.88f, 0.92f, 1.0f};
  };

  std::vector<LogLine> _lines;
};

}  // namespace wolfi::ui
