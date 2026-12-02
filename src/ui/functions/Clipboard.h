#pragma once

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/stage.h>

#include <cstddef>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace wolfi::ui::functions {

// Number of scene changes the clipboard keeps for undo.
inline constexpr size_t kClipBoardSize = 15;

// Undo/redo history of scene changes.
//
// Each entry stores a snapshot of the stage's edit target layer (the root layer) taken before the change.
// Scene content is brought in by reference, so the edit layer only contains the editor's own opinions
// (imports, transforms, deletions) and snapshots stay small. Restoring a snapshot reverts any kind of
// edit without per-operation inverse logic. Selection lives in the session layer and is not affected.
//
// Usage: wrap a scene modification in BeginChange()/CommitChange() (or Record()).
class Clipboard {
 public:
  explicit Clipboard(size_t capacity = kClipBoardSize);

  // Switches to a new stage and clears the history.
  void SetStage(pxr::UsdStageRefPtr stage);
  void Clear();

  // Captures the edit layer before a change. Ignored while another change is pending.
  void BeginChange(std::string label);
  // Stores the pending change if the edit layer was actually modified. Clears the redo history.
  void CommitChange();
  void CancelChange();
  [[nodiscard]] bool HasPendingChange() const;
  // BeginChange(), run `change`, then CommitChange() if it returns true, CancelChange() otherwise.
  bool Record(std::string label, const std::function<bool()>& change);

  // Return true when the stage was modified.
  bool Undo();
  bool Redo();
  [[nodiscard]] bool CanUndo() const;
  [[nodiscard]] bool CanRedo() const;
  [[nodiscard]] size_t GetCapacity() const;
  // Labels of the undoable changes, newest first.
  [[nodiscard]] std::vector<std::string> GetUndoLabels() const;
  [[nodiscard]] std::vector<std::string> GetRedoLabels() const;

 private:
  struct Entry {
    std::string label;
    pxr::SdfLayerHandle layer;
    pxr::SdfLayerRefPtr snapshot;
  };

  [[nodiscard]] pxr::SdfLayerHandle _EditLayer() const;
  [[nodiscard]] static pxr::SdfLayerRefPtr _Capture(const pxr::SdfLayerHandle& layer);
  static void _Restore(const pxr::SdfLayerHandle& layer, const pxr::SdfLayerRefPtr& snapshot);
  void _Push(std::deque<Entry>& stack, Entry entry) const;
  bool _Step(std::deque<Entry>& from, std::deque<Entry>& to, const char* action);

  size_t _capacity;
  pxr::UsdStageRefPtr _stage;
  std::deque<Entry> _undo;
  std::deque<Entry> _redo;
  std::optional<Entry> _pending;
};

}  // namespace wolfi::ui::functions
