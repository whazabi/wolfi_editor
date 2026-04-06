#include "View.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wolfi::ui {
namespace {

constexpr float kDefaultSplitRatio = 0.5f;
constexpr float kMinSplitRatio = 0.05f;
constexpr float kMaxSplitRatio = 0.95f;

int ComputePrimaryExtent(int extent, float ratio)
{
  const int safeExtent = std::max(extent, 0);
  return std::clamp(static_cast<int>(std::lround(static_cast<float>(safeExtent) * ratio)), 0, safeExtent);
}

}  // namespace

View::View() : _panel(std::make_unique<Panel>()) {}

std::vector<Panel*> View::GetActivePanels()
{
  std::vector<Panel*> panels;
  CollectActivePanels(panels);
  return panels;
}

bool View::IsLeaf() const
{
  return _splitDirection == SplitDirection::None;
}

SplitDirection View::GetSplitDirection() const
{
  return _splitDirection;
}

float View::GetSplitRatio() const
{
  return _splitRatio;
}

Panel* View::GetPanel()
{
  return _panel.get();
}

const Panel* View::GetPanel() const
{
  return _panel.get();
}

bool View::ContainsPoint(double cursorX, double cursorY) const
{
  const PanelBounds bounds = IsLeaf() && _panel != nullptr ? _panel->GetBounds() : PanelBounds{};

  return cursorX >= static_cast<double>(bounds.x) && cursorY >= static_cast<double>(bounds.y) &&
         cursorX < static_cast<double>(bounds.x + bounds.width) &&
         cursorY < static_cast<double>(bounds.y + bounds.height);
}

View* View::FindViewAt(double cursorX, double cursorY)
{
  if (IsLeaf()) {
    return ContainsPoint(cursorX, cursorY) ? this : nullptr;
  }

  if (_firstChild != nullptr) {
    if (View* hit = _firstChild->FindViewAt(cursorX, cursorY); hit != nullptr) {
      return hit;
    }
  }

  if (_secondChild != nullptr) {
    if (View* hit = _secondChild->FindViewAt(cursorX, cursorY); hit != nullptr) {
      return hit;
    }
  }

  return nullptr;
}

const View* View::FindViewAt(double cursorX, double cursorY) const
{
  if (IsLeaf()) {
    return ContainsPoint(cursorX, cursorY) ? this : nullptr;
  }

  if (_firstChild != nullptr) {
    if (const View* hit = _firstChild->FindViewAt(cursorX, cursorY); hit != nullptr) {
      return hit;
    }
  }

  if (_secondChild != nullptr) {
    if (const View* hit = _secondChild->FindViewAt(cursorX, cursorY); hit != nullptr) {
      return hit;
    }
  }

  return nullptr;
}

void View::CollectActivePanels(std::vector<Panel*>& out)
{
  if (IsLeaf()) {
    if (_panel == nullptr) {
      _panel = std::make_unique<Panel>();
    }

    out.push_back(_panel.get());
    return;
  }

  if (_firstChild != nullptr) {
    _firstChild->CollectActivePanels(out);
  }

  if (_secondChild != nullptr) {
    _secondChild->CollectActivePanels(out);
  }
}

void View::CollectActivePanels(std::vector<const Panel*>& out) const
{
  if (IsLeaf()) {
    if (_panel != nullptr) {
      out.push_back(_panel.get());
    }

    return;
  }

  if (_firstChild != nullptr) {
    _firstChild->CollectActivePanels(out);
  }

  if (_secondChild != nullptr) {
    _secondChild->CollectActivePanels(out);
  }
}

void View::UpdateLayout(const PanelBounds& bounds)
{
  if (IsLeaf()) {
    if (_panel == nullptr) {
      _panel = std::make_unique<Panel>();
    }

    _panel->SetBounds(bounds);
    return;
  }

  _EnsureSplitInvariant();

  if (_splitDirection == SplitDirection::Vertical) {
    const int firstWidth = ComputePrimaryExtent(bounds.width, _splitRatio);
    const int secondWidth = std::max(bounds.width - firstWidth, 0);

    _firstChild->UpdateLayout(PanelBounds{bounds.x, bounds.y, firstWidth, bounds.height});
    _secondChild->UpdateLayout(PanelBounds{bounds.x + firstWidth, bounds.y, secondWidth, bounds.height});
    return;
  }

  const int firstHeight = ComputePrimaryExtent(bounds.height, _splitRatio);
  const int secondHeight = std::max(bounds.height - firstHeight, 0);

  _firstChild->UpdateLayout(PanelBounds{bounds.x, bounds.y, bounds.width, firstHeight});
  _secondChild->UpdateLayout(PanelBounds{bounds.x, bounds.y + firstHeight, bounds.width, secondHeight});
}

std::array<View*, 2> View::Split(SplitDirection direction, float ratio)
{
  if (!IsLeaf() || direction == SplitDirection::None) {
    return {nullptr, nullptr};
  }

  _splitDirection = direction;
  _splitRatio = _NormalizeSplitRatio(ratio);
  _panel.reset();
  _firstChild = std::make_unique<View>();
  _secondChild = std::make_unique<View>();
  return {_firstChild.get(), _secondChild.get()};
}

bool View::CollapseToLeaf()
{
  _splitDirection = SplitDirection::None;
  _splitRatio = kDefaultSplitRatio;
  _firstChild.reset();
  _secondChild.reset();

  if (_panel == nullptr) {
    _panel = std::make_unique<Panel>();
  }

  return true;
}

bool View::SetSplitRatio(float ratio)
{
  if (IsLeaf()) {
    return false;
  }

  _splitRatio = _NormalizeSplitRatio(ratio);
  return true;
}

void View::SwapWith(View& other) noexcept
{
  using std::swap;

  swap(_panel, other._panel);
  swap(_splitDirection, other._splitDirection);
  swap(_splitRatio, other._splitRatio);
  swap(_firstChild, other._firstChild);
  swap(_secondChild, other._secondChild);
}

float View::_NormalizeSplitRatio(float ratio)
{
  if (!std::isfinite(ratio)) {
    return kDefaultSplitRatio;
  }

  return std::clamp(ratio, kMinSplitRatio, kMaxSplitRatio);
}

void View::_EnsureSplitInvariant()
{
  if (IsLeaf()) {
    return;
  }

  _panel.reset();
  _splitRatio = _NormalizeSplitRatio(_splitRatio);

  if (_firstChild == nullptr) {
    _firstChild = std::make_unique<View>();
  }

  if (_secondChild == nullptr) {
    _secondChild = std::make_unique<View>();
  }
}

}  // namespace wolfi::ui
