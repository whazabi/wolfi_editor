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
constexpr render::Color kTrackColor{0.18f, 0.21f, 0.28f, 1.0f};
constexpr render::Color kTrackDisabled{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kFillColor{0.34f, 0.52f, 0.80f, 1.0f};
constexpr render::Color kKnobColor{0.80f, 0.88f, 1.0f, 1.0f};
constexpr render::Color kButtonColor{0.18f, 0.20f, 0.26f, 1.0f};
constexpr render::Color kButtonHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kHoverBorder{0.55f, 0.65f, 0.85f, 1.0f};
constexpr render::Color kTextColor{0.88f, 0.91f, 0.96f, 1.0f};
constexpr render::Color kDimText{0.50f, 0.56f, 0.66f, 1.0f};
constexpr render::Color kDisabledIcon{0.42f, 0.46f, 0.54f, 1.0f};

float Clamp01(float value)
{
  return std::clamp(value, 0.0f, 1.0f);
}

bool Contains(float x, float y, float rx, float ry, float rw, float rh)
{
  return x >= rx && x <= rx + rw && y >= ry && y <= ry + rh;
}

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
    DrawText("Start " + _FormatFrame(startFrame), kContentPad, _sliderY + 24.0f, 11.0f, kDimText);
  }

  _DrawSlider();
  for (const TransportButton& button : _buttons) {
    _DrawTransportButton(button);
  }

  DrawHeader();
}

void PlaybackPanel::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);

  const float scale = std::max(GetContentScale(), 1.0f);
  _lastLocalX = (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale;
  _lastLocalY = (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale;

  _Layout();
  for (TransportButton& button : _buttons) {
    button.hovered = Contains(_lastLocalX, _lastLocalY, button.x, button.y, button.width, button.height);
  }

  if (_draggingSlider) {
    _SetFrameFromSlider(_lastLocalX);
  }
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
  if (action == GLFW_RELEASE) {
    const bool wasDragging = _draggingSlider;
    _draggingSlider = false;
    return wasDragging;
  }

  if (action != GLFW_PRESS) {
    return false;
  }

  if (_SliderContains(_lastLocalX, _lastLocalY)) {
    _draggingSlider = true;
    _SetFrameFromSlider(_lastLocalX);
    return true;
  }

  const int buttonIndex = _ButtonAt(_lastLocalX, _lastLocalY);
  if (buttonIndex >= 0) {
    _Execute(_buttons[static_cast<size_t>(buttonIndex)].action);
    return true;
  }
  return false;
}

void PlaybackPanel::_Layout()
{
  const float width = GetContentWidth();
  _sliderX = kContentPad;
  _sliderY = kSliderTop;
  _sliderWidth = std::max(0.0f, width - kContentPad * 2.0f);
  _sliderHeight = kSliderHeight;

  const float totalButtonWidth =
      kButtonSize * static_cast<float>(_buttons.size()) + kButtonGap * static_cast<float>(_buttons.size() - 1);
  float buttonX = std::max(kContentPad, (width - totalButtonWidth) * 0.5f);
  const float buttonY = _sliderY + _sliderHeight + kButtonTopGap;

  for (TransportButton& button : _buttons) {
    button.x = buttonX;
    button.y = buttonY;
    button.width = kButtonSize;
    button.height = kButtonSize;
    buttonX += kButtonSize + kButtonGap;
  }
}

void PlaybackPanel::_DrawSlider()
{
  const bool hasPlayback = _PlaybackAvailable();
  const double startFrame = _playbackState ? _playbackState->GetStartFrame() : 0.0;
  const double endFrame = _playbackState ? _playbackState->GetEndFrame() : 0.0;
  const double currentFrame = _playbackState ? _playbackState->GetCurrentFrame() : 0.0;
  const double range = std::max(0.0, endFrame - startFrame);
  const float t = range > 0.0 ? Clamp01(static_cast<float>((currentFrame - startFrame) / range)) : 0.0f;
  const float knobX = _sliderX + _sliderWidth * t;
  const float trackY = _sliderY + (_sliderHeight - 6.0f) * 0.5f;

  Draw(_sliderX, trackY, _sliderWidth, 6.0f, hasPlayback ? kTrackColor : kTrackDisabled);
  Draw(_sliderX, trackY, _sliderWidth * t, 6.0f, hasPlayback ? kFillColor : kTrackDisabled);
  Draw(std::clamp(knobX - 4.0f, _sliderX, _sliderX + std::max(0.0f, _sliderWidth - 8.0f)),
       _sliderY,
       8.0f,
       _sliderHeight,
       hasPlayback ? kKnobColor : kDisabledIcon);
}

void PlaybackPanel::_DrawTransportButton(const TransportButton& button)
{
  const bool enabled = _PlaybackAvailable();
  const bool playing = _playbackState && _playbackState->IsPlaying();
  const render::Color background = button.hovered && enabled ? kButtonHover : kButtonColor;
  const render::Color border = button.hovered && enabled ? kHoverBorder : kBorderColor;
  constexpr float kBorder = 2.0f;

  Draw(button.x, button.y, button.width, button.height, background);
  Draw(button.x, button.y, button.width, kBorder, border);
  Draw(button.x, button.y + button.height - kBorder, button.width, kBorder, border);
  Draw(button.x, button.y, kBorder, button.height, border);
  Draw(button.x + button.width - kBorder, button.y, kBorder, button.height, border);

  const std::string_view iconFile = IconFileFor(button.action, playing);
  if (!iconFile.empty()) {
    DrawImage(IconPath(iconFile),
              button.x + (button.width - kIconSize) * 0.5f,
              button.y + (button.height - kIconSize) * 0.5f,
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
    if (Contains(x, y, button.x, button.y, button.width, button.height)) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

bool PlaybackPanel::_SliderContains(float x, float y) const
{
  return _PlaybackAvailable() && Contains(x, y, _sliderX, _sliderY - 4.0f, _sliderWidth, _sliderHeight + 8.0f);
}

void PlaybackPanel::_SetFrameFromSlider(float x)
{
  if (!_PlaybackAvailable()) {
    return;
  }

  const double startFrame = _playbackState->GetStartFrame();
  const double endFrame = _playbackState->GetEndFrame();
  const float t = _sliderWidth > 0.0f ? Clamp01((x - _sliderX) / _sliderWidth) : 0.0f;
  _playbackState->SetCurrentFrame(startFrame + (endFrame - startFrame) * static_cast<double>(t));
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
