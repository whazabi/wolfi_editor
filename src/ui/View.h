#pragma once

#include "Panel.h"

#include <memory>
#include <vector>

namespace wolfi::ui {

enum class SplitDirection { Horizontal, Vertical, None };
enum class ViewChildSlot { First, Second };

// This class will recursively store the structure of the views in the window.
class View {
 public:
  View();
  ~View() = default;

  [[nodiscard]] bool IsLeaf() const;
  [[nodiscard]] SplitDirection GetSplitDirection() const;
  [[nodiscard]] float GetSplitRatio() const;
  [[nodiscard]] const Panel* GetPanel() const;
  [[nodiscard]] const View* GetChild(ViewChildSlot slot) const;

  std::vector<Panel*> GetActivePanels();
  void CollectActivePanels(std::vector<Panel*>& out);
  void CollectActivePanels(std::vector<const Panel*>& out) const;
  void UpdateLayout(const PanelBounds& bounds);
  bool Split(SplitDirection direction, float ratio = 0.5f);
  bool CollapseToLeaf();
  bool SetSplitRatio(float ratio);
  bool ReplaceChild(ViewChildSlot slot, std::unique_ptr<View> child);
  std::unique_ptr<View> ReleaseChild(ViewChildSlot slot);
  void SwapWith(View& other) noexcept;

 private:
  static float _NormalizeSplitRatio(float ratio);
  void _EnsureSplitInvariant();

  std::unique_ptr<ui::Panel> _panel = nullptr;
  SplitDirection _splitDirection = SplitDirection::None;
  float _splitRatio = 0.5f;  // Ratio for splitting the view (0.0 to 1.0)
  std::unique_ptr<View> _firstChild;
  std::unique_ptr<View> _secondChild;
};
}  // namespace wolfi::ui
