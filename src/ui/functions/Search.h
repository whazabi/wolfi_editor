#pragma once

#include <string>
#include <string_view>

namespace wolfi::ui::functions {

// One searchable item a panel exposes. `id` identifies the item inside the panel (e.g. a prim path),
// `label` is the text the query is matched against by default (e.g. the prim name).
struct SearchCandidate {
  std::string id;
  std::string label;
};

// Case-insensitive (ASCII) substring match. An empty query matches nothing.
[[nodiscard]] bool MatchesQuery(std::string_view text, std::string_view query);

}  // namespace wolfi::ui::functions
