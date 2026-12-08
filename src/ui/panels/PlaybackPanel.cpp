#include "ui/panels/PlaybackPanel.h"

#include "scene/PlaybackState.h"
#include "ui/Icons.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <string_view>

namespace wolfi::ui {
namespace {

constexpr float kContentPad = 16.0f;
constexpr float kSliderTop = 52.0f;
constexpr float kSliderHeight = 18.0f;
constexpr float kButtonSize = 34.0f;
constexpr float kButtonGap = 10.0f;
constexpr float kButtonTopGap = 22.0f;
constexpr float kIconSize = 18.0f;
constexpr render::Color kButtonColor{0.18f, 0.20f, 0.26f, 1.0f};
constexpr render::Color kButtonHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kHoverBorder{0.55f, 0.65f, 0.85f, 1.0f};
constexpr render::Color kTextColor{0.88f, 0.91f, 0.96f, 1.0f};
constexpr render::Color kDimText{0.50f, 0.56f, 0.66f, 1.0f};
constexpr render::Color kDisabledIcon{0.42f, 0.46f, 0.54f, 1.0f};

std::string_view IconFileFor(PlaybackPanel::TransportAction action, bool playing)
{
  switch (action) {
    case PlaybackPanel::TransportAction::First:
      return "transport_first.svg";
    case PlaybackPanel::TransportAction::Previous:
      return "transport_previous.svg";
    case PlaybackPanel::TransportAction::PlayPause:
      return playing ? "transport_pause.svg" : "transport_play.svg";
    case PlaybackPanel::TransportAction::Next:
      return "transport_next.svg";
    case PlaybackPanel::TransportAction::Last:
      return "transport_last.svg";
  }
  return {};
}

}  // namespace

PlaybackPanel::PlaybackPanel()
{
  _header.label = "Playback";
  _buttons = {{
      {TransportAction::First},
      {TransportAction::Previous},
      {TransportAction::PlayPause},
      {TransportAction::Next},
      {TransportAction::Last},
  }};
  _slider.onChange = [this](double frame) {
    if (_PlaybackAvailable()) {
      _playbackState->SetCurrentFrame(frame);
    }
  };
}

void PlaybackPanel::Draw()
{
  Panel::Draw();
  _Layout();

  const bool hasPlayback = _PlaybackAvailable();
  const double startFrame = _playbackState ? _playbackState->GetStartFrame() : 0.0;
  const double endFrame = _playbackState ? _playbackState->GetEndFrame() : 0.0;
  const double currentFrame = _playbackState ? _playbackState->GetCurrentFrame() : 0.0;
  const double fps = _playbackState ? _playbackState->GetFramesPerSecond() : 30.0;

  std::ostringstream label;
  label << "Frame " << _FormatFrame(currentFrame) << " / " << _FormatFrame(endFrame) << "   " << _FormatFrame(fps)
        << " fps";
  const render::Color labelColor = hasPlayback ? kTextColor : kDimText;
  DrawText(label.str(), kContentPad, _header.size + 12.0f, 13.0f, labelColor);

  if (startFrame != 0.0) {
    DrawText("Start " + _FormatFrame(startFrame), kContentPad, _slider.GetBounds().y + 24.0f, 11.0f, kDimText);
  }

  _SyncSlider();
  _slider.Draw(*this);
  for (const TransportButton& button : _buttons) {
    _DrawTransportButton(button);
  }

  DrawHeader();
}

void PlaybackPanel::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);

  _Layout();
  for (TransportButton& button : _buttons) {
    button.hovered = button.bounds.Contains(GetCursorLocalX(), GetCursorLocalY());
  }

  _SyncSlider();
  _slider.OnCursorPos(GetCursorLocalX(), GetCursorLocalY());
}

bool PlaybackPanel::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return true;
  }

  if (button != GLFW_MOUSE_BUTTON_LEFT) {
    return false;
  }

  _Layout();
  _SyncSlider();
  if (action == GLFW_RELEASE) {
    const bool wasDragging = _slider.IsDragging();
    _slider.OnMouseButton(button, action);
    return wasDragging;
  }

  if (action != GLFW_PRESS) {
    return false;
  }

  if (_slider.Contains(GetCursorLocalX(), GetCursorLocalY())) {
    _slider.OnMouseButton(button, action);
    return true;
  }

  const int buttonIndex = _ButtonAt(GetCursorLocalX(), GetCursorLocalY());
  if (buttonIndex >= 0) {
    _Execute(_buttons[static_cast<size_t>(buttonIndex)].action);
    return true;
  }
  return false;
}

void PlaybackPanel::_Layout()
{
  const float width = GetContentWidth();
  _slider.SetBounds({kContentPad, kSliderTop, std::max(0.0f, width - kContentPad * 2.0f), kSliderHeight});
  const Bounds& slider = _slider.GetBounds();

  const float totalButtonWidth =
      kButtonSize * static_cast<float>(_buttons.size()) + kButtonGap * static_cast<float>(_buttons.size() - 1);
  float buttonX = std::max(kContentPad, (width - totalButtonWidth) * 0.5f);
  const float buttonY = slider.y + slider.height + kButtonTopGap;

  for (TransportButton& button : _buttons) {
    button.bounds = {buttonX, buttonY, kButtonSize, kButtonSize};
    buttonX += kButtonSize + kButtonGap;
  }
}

void PlaybackPanel::_SyncSlider()
{
  _slider.enabled = _PlaybackAvailable();
  _slider.minimum = _playbackState ? _playbackState->GetStartFrame() : 0.0;
  _slider.maximum = _playbackState ? _playbackState->GetEndFrame() : 0.0;
  _slider.value = _playbackState ? _playbackState->GetCurrentFrame() : 0.0;
}

void PlaybackPanel::_DrawTransportButton(const TransportButton& button)
{
  const bool enabled = _PlaybackAvailable();
  const bool playing = _playbackState && _playbackState->IsPlaying();
  const render::Color background = button.hovered && enabled ? kButtonHover : kButtonColor;
  const render::Color border = button.hovered && enabled ? kHoverBorder : kBorderColor;
  constexpr float kBorder = 2.0f;

  const Bounds& bounds = button.bounds;
  Draw(bounds, background);
  DrawBorder(bounds, kBorder, border);

  const std::string_view iconFile = IconFileFor(button.action, playing);
  if (!iconFile.empty()) {
    DrawImage(IconPath(iconFile),
              bounds.x + (bounds.width - kIconSize) * 0.5f,
              bounds.y + (bounds.height - kIconSize) * 0.5f,
              kIconSize,
              kIconSize,
              enabled ? kTextColor : kDisabledIcon);
  }
}

void PlaybackPanel::_Execute(TransportAction action)
{
  if (!_PlaybackAvailable()) {
    return;
  }

  switch (action) {
    case TransportAction::First:
      _playbackState->GoToStart();
      break;
    case TransportAction::Previous:
      _playbackState->StepFrames(-1);
      break;
    case TransportAction::PlayPause:
      _playbackState->TogglePlaying();
      break;
    case TransportAction::Next:
      _playbackState->StepFrames(1);
      break;
    case TransportAction::Last:
      _playbackState->GoToEnd();
      break;
  }
}

int PlaybackPanel::_ButtonAt(float x, float y) const
{
  for (size_t index = 0; index < _buttons.size(); ++index) {
    const TransportButton& button = _buttons[index];
    if (button.bounds.Contains(x, y)) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

bool PlaybackPanel::_PlaybackAvailable() const
{
  return _playbackState != nullptr && _playbackState->HasRange();
}

std::string PlaybackPanel::_FormatFrame(double frame)
{
  std::ostringstream out;
  if (std::abs(frame - std::round(frame)) < 0.001) {
    out << static_cast<long long>(std::llround(frame));
  }
  else {
    out.setf(std::ios::fixed, std::ios::floatfield);
    out.precision(2);
    out << frame;
  }
  return out.str();
}

}  // namespace wolfi::ui
