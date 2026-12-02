#include "ui/functions/Search.h"

#include <algorithm>

namespace wolfi::ui::functions {

namespace {

char ToLowerAscii(char c)
{
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

}  // namespace

bool MatchesQuery(std::string_view text, std::string_view query)
{
  if (query.empty() || query.size() > text.size()) {
    return false;
  }

  const auto it = std::search(text.begin(), text.end(), query.begin(), query.end(), [](char lhs, char rhs) {
    return ToLowerAscii(lhs) == ToLowerAscii(rhs);
  });
  return it != text.end();
}

}  // namespace wolfi::ui::functions
