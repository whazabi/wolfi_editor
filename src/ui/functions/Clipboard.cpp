#include "ui/functions/Clipboard.h"

#include "logging/Logger.h"

#include <pxr/usd/sdf/changeBlock.h>

#include <algorithm>
#include <utility>

namespace wolfi::ui::functions {
namespace {

std::string ExportLayer(const pxr::SdfLayerHandle& layer)
{
  std::string text;
  if (layer != nullptr) {
    layer->ExportToString(&text);
  }
  return text;
}

}  // namespace

Clipboard::Clipboard(size_t capacity) : _capacity(std::max<size_t>(capacity, 1)) {}

void Clipboard::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = std::move(stage);
  Clear();
}

void Clipboard::Clear()
{
  _undo.clear();
  _redo.clear();
  _pending.reset();
}

void Clipboard::BeginChange(std::string label)
{
  if (_pending.has_value()) {
    return;
  }

  const pxr::SdfLayerHandle layer = _EditLayer();
  if (layer == nullptr) {
    return;
  }
  _pending = Entry{std::move(label), layer, _Capture(layer)};
}

void Clipboard::CommitChange()
{
  if (!_pending.has_value()) {
    return;
  }

  Entry entry = std::move(*_pending);
  _pending.reset();
  if (entry.layer == nullptr || entry.snapshot == nullptr) {
    return;
  }
  // Skip changes that left the layer untouched (e.g. a click on the gizmo without dragging).
  if (ExportLayer(entry.layer) == ExportLayer(entry.snapshot)) {
    return;
  }

  _Push(_undo, std::move(entry));
  _redo.clear();
}

void Clipboard::CancelChange()
{
  _pending.reset();
}

bool Clipboard::HasPendingChange() const
{
  return _pending.has_value();
}

bool Clipboard::Record(std::string label, const std::function<bool()>& change)
{
  const bool ownsChange = !_pending.has_value();
  if (ownsChange) {
    BeginChange(std::move(label));
  }

  const bool changed = change ? change() : false;
  if (ownsChange) {
    if (changed) {
      CommitChange();
    }
    else {
      CancelChange();
    }
  }
  return changed;
}

bool Clipboard::Undo()
{
  return _Step(_undo, _redo, "Undo");
}

bool Clipboard::Redo()
{
  return _Step(_redo, _undo, "Redo");
}

bool Clipboard::CanUndo() const
{
  return !_undo.empty();
}

bool Clipboard::CanRedo() const
{
  return !_redo.empty();
}

size_t Clipboard::GetCapacity() const
{
  return _capacity;
}

std::vector<std::string> Clipboard::GetUndoLabels() const
{
  std::vector<std::string> labels;
  labels.reserve(_undo.size());
  for (auto it = _undo.rbegin(); it != _undo.rend(); ++it) {
    labels.push_back(it->label);
  }
  return labels;
}

std::vector<std::string> Clipboard::GetRedoLabels() const
{
  std::vector<std::string> labels;
  labels.reserve(_redo.size());
  for (auto it = _redo.rbegin(); it != _redo.rend(); ++it) {
    labels.push_back(it->label);
  }
  return labels;
}

pxr::SdfLayerHandle Clipboard::_EditLayer() const
{
  if (_stage == nullptr) {
    return {};
  }
  return _stage->GetEditTarget().GetLayer();
}

pxr::SdfLayerRefPtr Clipboard::_Capture(const pxr::SdfLayerHandle& layer)
{
  if (layer == nullptr) {
    return {};
  }
  pxr::SdfLayerRefPtr snapshot = pxr::SdfLayer::CreateAnonymous("wolfi_clipboard");
  snapshot->TransferContent(layer);
  return snapshot;
}

void Clipboard::_Restore(const pxr::SdfLayerHandle& layer, const pxr::SdfLayerRefPtr& snapshot)
{
  if (layer == nullptr || snapshot == nullptr) {
    return;
  }
  pxr::SdfChangeBlock changeBlock;
  layer->TransferContent(snapshot);
}

void Clipboard::_Push(std::deque<Entry>& stack, Entry entry) const
{
  stack.push_back(std::move(entry));
  while (stack.size() > _capacity) {
    stack.pop_front();
  }
}

bool Clipboard::_Step(std::deque<Entry>& from, std::deque<Entry>& to, const char* action)
{
  // A change in progress (e.g. an active gizmo drag) is finished first so it can be undone as a whole.
  CommitChange();

  while (!from.empty()) {
    Entry entry = std::move(from.back());
    from.pop_back();
    if (entry.layer == nullptr || entry.snapshot == nullptr) {
      continue;  // layer expired; drop the stale entry
    }

    // Keep the current state so the step can be reverted in the opposite direction.
    _Push(to, Entry{entry.label, entry.layer, _Capture(entry.layer)});
    _Restore(entry.layer, entry.snapshot);
    wolfi::logging::Logger::Log(std::string(action) + ": " + entry.label);
    return true;
  }

  wolfi::logging::Logger::Log(std::string(action) + ": nothing to " + (&from == &_undo ? "undo" : "redo"));
  return false;
}

}  // namespace wolfi::ui::functions
