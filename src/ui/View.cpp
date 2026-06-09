#include "View.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wolfi::ui {
namespace {

constexpr float kDefaultSplitRatio = 0.5f;
constexpr float kMinSplitRatio = 0.05f;
constexpr float kMaxSplitRatio = 0.95f;

uint32_t ComputePrimaryExtent(uint32_t extent, float ratio)
{
  return std::clamp(static_cast<uint32_t>(std::lround(static_cast<float>(extent) * ratio)), 0u, extent);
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
  const VkRect2D bounds = IsLeaf() && _panel != nullptr ? _panel->GetBounds() : VkRect2D{};

  return cursorX >= static_cast<double>(bounds.offset.x) && cursorY >= static_cast<double>(bounds.offset.y) &&
         cursorX < static_cast<double>(bounds.offset.x) + static_cast<double>(bounds.extent.width) &&
         cursorY < static_cast<double>(bounds.offset.y) + static_cast<double>(bounds.extent.height);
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

const VkRect2D& View::GetBounds() const
{
  return _bounds;
}

View* View::FindSplitAt(double cursorX, double cursorY, double hitThickness)
{
  if (IsLeaf()) {
    return nullptr;
  }

  // Check children first so the innermost (deepest) split wins.
  if (_firstChild != nullptr) {
    if (View* hit = _firstChild->FindSplitAt(cursorX, cursorY, hitThickness); hit != nullptr) {
      return hit;
    }
  }
  if (_secondChild != nullptr) {
    if (View* hit = _secondChild->FindSplitAt(cursorX, cursorY, hitThickness); hit != nullptr) {
      return hit;
    }
  }

  // Check whether the cursor is near this node's own split line.
  const double x0 = static_cast<double>(_bounds.offset.x);
  const double y0 = static_cast<double>(_bounds.offset.y);
  const double w = static_cast<double>(_bounds.extent.width);
  const double h = static_cast<double>(_bounds.extent.height);
  const double half = hitThickness * 0.5;

  if (_splitDirection == SplitDirection::Vertical) {
    const double splitX = x0 + w * static_cast<double>(_splitRatio);
    if (cursorX >= splitX - half && cursorX < splitX + half && cursorY >= y0 && cursorY < y0 + h) {
      return this;
    }
  }
  else {
    const double splitY = y0 + h * static_cast<double>(_splitRatio);
    if (cursorY >= splitY - half && cursorY < splitY + half && cursorX >= x0 && cursorX < x0 + w) {
      return this;
    }
  }

  return nullptr;
}

void View::UpdateLayout(const VkRect2D& bounds)
{
  _bounds = bounds;

  if (IsLeaf()) {
    if (_panel == nullptr) {
      _panel = std::make_unique<Panel>();
    }

    _panel->SetBounds(bounds);
    return;
  }

  _EnsureSplitInvariant();

  if (_splitDirection == SplitDirection::Vertical) {
    const uint32_t firstWidth = ComputePrimaryExtent(bounds.extent.width, _splitRatio);
    const uint32_t secondWidth = bounds.extent.width - firstWidth;

    _firstChild->UpdateLayout(VkRect2D{{bounds.offset.x, bounds.offset.y}, {firstWidth, bounds.extent.height}});
    _secondChild->UpdateLayout(VkRect2D{
        {bounds.offset.x + static_cast<int32_t>(firstWidth), bounds.offset.y},
        {secondWidth, bounds.extent.height},
    });
    return;
  }

  const uint32_t firstHeight = ComputePrimaryExtent(bounds.extent.height, _splitRatio);
  const uint32_t secondHeight = bounds.extent.height - firstHeight;

  _firstChild->UpdateLayout(VkRect2D{{bounds.offset.x, bounds.offset.y}, {bounds.extent.width, firstHeight}});
  _secondChild->UpdateLayout(VkRect2D{
      {bounds.offset.x, bounds.offset.y + static_cast<int32_t>(firstHeight)},
      {bounds.extent.width, secondHeight},
  });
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

bool View::CollapseToFirstChild()
{
  if (IsLeaf() || _firstChild == nullptr) {
    return false;
  }

  std::unique_ptr<View> keptChild = std::move(_firstChild);
  _secondChild.reset();

  _panel = std::move(keptChild->_panel);
  _splitDirection = keptChild->_splitDirection;
  _splitRatio = keptChild->_splitRatio;
  _firstChild = std::move(keptChild->_firstChild);
  _secondChild = std::move(keptChild->_secondChild);
  return true;
}

bool View::InsertViewAtSplitBorderPreferLargerSide()
{
  if (IsLeaf() || _splitDirection == SplitDirection::None || _firstChild == nullptr || _secondChild == nullptr) {
    return false;
  }

  const bool splitFirstChild =
      _splitDirection == SplitDirection::Vertical ? _firstChild->GetBounds().extent.width > _secondChild->GetBounds().extent.width :
                                                    _firstChild->GetBounds().extent.height > _secondChild->GetBounds().extent.height;

  std::unique_ptr<View>& targetChild = splitFirstChild ? _firstChild : _secondChild;
  auto wrapped = std::make_unique<View>();
  wrapped->_splitDirection = _splitDirection;
  wrapped->_splitRatio = kDefaultSplitRatio;
  wrapped->_panel.reset();

  if (splitFirstChild) {
    wrapped->_firstChild = std::move(targetChild);
    wrapped->_secondChild = std::make_unique<View>();
  }
  else {
    wrapped->_firstChild = std::make_unique<View>();
    wrapped->_secondChild = std::move(targetChild);
  }

  targetChild = std::move(wrapped);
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

bool View::SetPanel(std::unique_ptr<Panel> panel)
{
  if (!IsLeaf()) {
    return false;
  }

  if (panel == nullptr) {
    panel = std::make_unique<Panel>();
  }

  panel->SetBounds(_bounds);
  _panel = std::move(panel);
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
