#pragma once

#include <cstddef>
#include <string>
#include <unordered_set>
#include <vector>

namespace wolfi::ui::functions {

enum class SearchKeyResult { Ignored, Consumed, QueryChanged, ActiveChanged, Closed };

// Search state of one panel: the query, the ids of the matching items and the active match.
// Holds no drawing code; see SearchBar for the view.
class PanelSearch {
 public:
  void Open();
  void Close();
  [[nodiscard]] bool IsOpen() const;

  [[nodiscard]] const std::string& Query() const;
  // Appends a typed character. Only printable ASCII is accepted, matching the font atlas.
  bool AppendCodepoint(unsigned int codepoint);
  bool Backspace();

  // Replaces the matches. Keeps the active match if it still matches, otherwise activates the first one.
  // Returns true when the active match changed.
  bool SetMatches(std::vector<std::string> ids);
  bool Next();
  bool Previous();

  [[nodiscard]] const std::string* ActiveId() const;
  [[nodiscard]] bool IsMatch(const std::string& id) const;
  [[nodiscard]] bool IsActive(const std::string& id) const;
  [[nodiscard]] const std::unordered_set<std::string>& MatchIds() const;
  [[nodiscard]] std::size_t MatchCount() const;
  [[nodiscard]] int ActiveIndex() const;

  // Marks the results stale, e.g. after the searched data changed.
  void Invalidate();
  [[nodiscard]] bool NeedsRefresh() const;

  // Handles a key event while the search is open. Every key is consumed so panel shortcuts don't fire.
  SearchKeyResult HandleKey(int key, int action, int mods);

 private:
  std::string _query;
  std::vector<std::string> _matches;
  std::unordered_set<std::string> _matchSet;
  int _activeIndex = -1;
  bool _open = false;
  bool _needsRefresh = false;
};

}  // namespace wolfi::ui::functions
