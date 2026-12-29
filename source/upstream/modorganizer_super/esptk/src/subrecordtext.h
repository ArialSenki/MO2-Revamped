#pragma once

#include <algorithm>
#include <cstddef>
#include <string>

namespace ESP::detail
{
// TES text can fill a field completely. If present, a NUL ends the text
// before any padding. Never let a C-string conversion read the next field.
inline std::string fieldText(const void* data, std::size_t length)
{
  if (length == 0) {
    return {};
  }
  const auto* first = static_cast<const char*>(data);
  return std::string(first, std::find(first, first + length, '\0'));
}
}  // namespace ESP::detail
