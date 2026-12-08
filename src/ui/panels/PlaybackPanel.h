#pragma once

#include "geometry/Bounds.h"
#include "ui/Panel.h"
#include "ui/elements/slider/Slider.h"

#include <array>

namespace wolfi::ui {

class PlaybackPanel : public Panel {
 public:
  enum class TransportAction { First, Previous, PlayPause, Next, Last };

  PlaybackPanel();

  using Panel::Draw;

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::Playback; }
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  bool OnMouseButton(int button, int action, int mods) override;

 protected:
  // The transport controls contain nothing to search for.
  [[nodiscard]] bool SupportsSearch() const override
  {
    return false;
  }

 private:
  struct TransportButton {
    TransportAction action = TransportAction::PlayPause;
    Bounds bounds{0.0f, 0.0f, 36.0f, 30.0f};
    bool hovered = false;
  };

  void _Layout();
  // Copies the playback range and current frame into the slider.
  void _SyncSlider();
  void _DrawTransportButton(const TransportButton& button);
  void _Execute(TransportAction action);
  [[nodiscard]] int _ButtonAt(float x, float y) const;
  [[nodiscard]] bool _PlaybackAvailable() const;
  [[nodiscard]] static std::string _FormatFrame(double frame);

  std::array<TransportButton, 5> _buttons;
  Slider _slider;
};

}  // namespace wolfi::ui
