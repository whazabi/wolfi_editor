#pragma once

#include "Panel.h"

#include <array>
#include <memory>
#include <vector>

namespace wolfi::ui {

enum class SplitDirection { Horizontal, Vertical, None };

// This class will recursively store the structure of the views in the window.
class View {
 public:
  View();
  ~View() = default;
  View(View&&) noexcept = default;
  View& operator=(View&&) noexcept = default;

  [[nodiscard]] bool IsLeaf() const;
  [[nodiscard]] SplitDirection GetSplitDirection() const;
  [[nodiscard]] float GetSplitRatio() const;
  [[nodiscard]] Panel* GetPanel();
  [[nodiscard]] const Panel* GetPanel() const;
  [[nodiscard]] bool ContainsPoint(double cursorX, double cursorY) const;
  [[nodiscard]] View* FindViewAt(double cursorX, double cursorY);
  [[nodiscard]] const View* FindViewAt(double cursorX, double cursorY) const;
  [[nodiscard]] View* FindSplitAt(double cursorX, double cursorY, double hitThickness = 6.0);
  [[nodiscard]] const VkRect2D& GetBounds() const;

  std::vector<Panel*> GetActivePanels();
  void CollectActivePanels(std::vector<Panel*>& out);
  void CollectActivePanels(std::vector<const Panel*>& out) const;
  void UpdateLayout(const VkRect2D& bounds);
  std::array<View*, 2> Split(SplitDirection direction, float ratio = 0.5f);
  bool CollapseToLeaf();
  bool CollapseToFirstChild();
  bool InsertViewAtSplitBorderPreferLargerSide();
  bool SetSplitRatio(float ratio);
  bool SetPanel(std::unique_ptr<Panel> panel);
  void SwapWith(View& other) noexcept;

 private:
  static float _NormalizeSplitRatio(float ratio);
  void _EnsureSplitInvariant();

  VkRect2D _bounds{};
  std::unique_ptr<ui::Panel> _panel = nullptr;
  SplitDirection _splitDirection = SplitDirection::None;
  float _splitRatio = 0.5f;  // Ratio for splitting the view (0.0 to 1.0)
  std::unique_ptr<View> _firstChild;
  std::unique_ptr<View> _secondChild;
};
}  // namespace wolfi::ui
