#pragma once

#include "ui/Panel.h"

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
    float x = 0.0f;
    float y = 0.0f;
    float width = 36.0f;
    float height = 30.0f;
    bool hovered = false;
  };

  void _Layout();
  void _DrawSlider();
  void _DrawTransportButton(const TransportButton& button);
  void _Execute(TransportAction action);
  [[nodiscard]] int _ButtonAt(float x, float y) const;
  [[nodiscard]] bool _SliderContains(float x, float y) const;
  void _SetFrameFromSlider(float x);
  [[nodiscard]] bool _PlaybackAvailable() const;
  [[nodiscard]] static std::string _FormatFrame(double frame);

  std::array<TransportButton, 5> _buttons;
  float _sliderX = 16.0f;
  float _sliderY = 48.0f;
  float _sliderWidth = 120.0f;
  float _sliderHeight = 20.0f;
  float _lastLocalX = -1.0f;
  float _lastLocalY = -1.0f;
  bool _draggingSlider = false;
};

}  // namespace wolfi::ui
