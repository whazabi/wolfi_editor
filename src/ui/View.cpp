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

const Panel* View::GetPanel() const
{
  return _panel.get();
}

const View* View::GetChild(ViewChildSlot slot) const
{
  return slot == ViewChildSlot::First ? _firstChild.get() : _secondChild.get();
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

bool View::Split(SplitDirection direction, float ratio)
{
  if (!IsLeaf() || direction == SplitDirection::None) {
    return false;
  }

  _splitDirection = direction;
  _splitRatio = _NormalizeSplitRatio(ratio);
  _panel.reset();
  _firstChild = std::make_unique<View>();
  _secondChild = std::make_unique<View>();
  return true;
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

bool View::ReplaceChild(ViewChildSlot slot, std::unique_ptr<View> child)
{
  if (IsLeaf() || child == nullptr) {
    return false;
  }

  if (slot == ViewChildSlot::First) {
    _firstChild = std::move(child);
  }
  else {
    _secondChild = std::move(child);
  }

  _EnsureSplitInvariant();
  return true;
}

std::unique_ptr<View> View::ReleaseChild(ViewChildSlot slot)
{
  if (IsLeaf()) {
    return nullptr;
  }

  std::unique_ptr<View> releasedChild;
  if (slot == ViewChildSlot::First) {
    releasedChild = std::move(_firstChild);
  }
  else {
    releasedChild = std::move(_secondChild);
  }

  return releasedChild;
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
