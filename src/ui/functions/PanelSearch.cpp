#include "ui/functions/PanelSearch.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <utility>

namespace wolfi::ui::functions {

void PanelSearch::Open()
{
  _open = true;
  _query.clear();
  _matches.clear();
  _matchSet.clear();
  _activeIndex = -1;
  _needsRefresh = false;
}

void PanelSearch::Close()
{
  _open = false;
  _query.clear();
  _matches.clear();
  _matchSet.clear();
  _activeIndex = -1;
  _needsRefresh = false;
}

bool PanelSearch::IsOpen() const
{
  return _open;
}

const std::string& PanelSearch::Query() const
{
  return _query;
}

bool PanelSearch::AppendCodepoint(unsigned int codepoint)
{
  if (!_open || codepoint < 0x20u || codepoint > 0x7Eu) {
    return false;
  }

  _query.push_back(static_cast<char>(codepoint));
  return true;
}

bool PanelSearch::Backspace()
{
  if (!_open || _query.empty()) {
    return false;
  }

  _query.pop_back();
  return true;
}

bool PanelSearch::SetMatches(std::vector<std::string> ids)
{
  _needsRefresh = false;

  const std::string previousActive = _activeIndex >= 0 ? _matches[static_cast<std::size_t>(_activeIndex)] :
                                                         std::string();

  _matches = std::move(ids);
  _matchSet.clear();
  _matchSet.insert(_matches.begin(), _matches.end());

  _activeIndex = _matches.empty() ? -1 : 0;
  if (!previousActive.empty()) {
    const auto it = std::find(_matches.begin(), _matches.end(), previousActive);
    if (it != _matches.end()) {
      _activeIndex = static_cast<int>(std::distance(_matches.begin(), it));
    }
  }

  const std::string* active = ActiveId();
  return (active != nullptr ? *active : std::string()) != previousActive;
}

bool PanelSearch::Next()
{
  if (_matches.empty()) {
    return false;
  }

  _activeIndex = (_activeIndex + 1) % static_cast<int>(_matches.size());
  return true;
}

bool PanelSearch::Previous()
{
  if (_matches.empty()) {
    return false;
  }

  const int count = static_cast<int>(_matches.size());
  _activeIndex = (_activeIndex - 1 + count) % count;
  return true;
}

const std::string* PanelSearch::ActiveId() const
{
  if (_activeIndex < 0 || _activeIndex >= static_cast<int>(_matches.size())) {
    return nullptr;
  }
  return &_matches[static_cast<std::size_t>(_activeIndex)];
}

bool PanelSearch::IsMatch(const std::string& id) const
{
  return _matchSet.find(id) != _matchSet.end();
}

bool PanelSearch::IsActive(const std::string& id) const
{
  const std::string* active = ActiveId();
  return active != nullptr && *active == id;
}

const std::unordered_set<std::string>& PanelSearch::MatchIds() const
{
  return _matchSet;
}

std::size_t PanelSearch::MatchCount() const
{
  return _matches.size();
}

int PanelSearch::ActiveIndex() const
{
  return _activeIndex;
}

void PanelSearch::Invalidate()
{
  if (_open) {
    _needsRefresh = true;
  }
}

bool PanelSearch::NeedsRefresh() const
{
  return _open && _needsRefresh;
}

SearchKeyResult PanelSearch::HandleKey(int key, int action, int mods)
{
  if (!_open) {
    return SearchKeyResult::Ignored;
  }
  if (action != GLFW_PRESS && action != GLFW_REPEAT) {
    return SearchKeyResult::Consumed;
  }

  switch (key) {
    case GLFW_KEY_ESCAPE:
      if (action != GLFW_PRESS) {
        return SearchKeyResult::Consumed;
      }
      Close();
      return SearchKeyResult::Closed;
    case GLFW_KEY_BACKSPACE:
      return Backspace() ? SearchKeyResult::QueryChanged : SearchKeyResult::Consumed;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER: {
      const bool moved = (mods & GLFW_MOD_SHIFT) != 0 ? Previous() : Next();
      return moved ? SearchKeyResult::ActiveChanged : SearchKeyResult::Consumed;
    }
    case GLFW_KEY_DOWN:
      return Next() ? SearchKeyResult::ActiveChanged : SearchKeyResult::Consumed;
    case GLFW_KEY_UP:
      return Previous() ? SearchKeyResult::ActiveChanged : SearchKeyResult::Consumed;
    default:
      return SearchKeyResult::Consumed;
  }
}

}  // namespace wolfi::ui::functions
