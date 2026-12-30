#pragma once

#include <Windows.h>
#include <cstddef>
#include <string_view>

// Keep in sync with Revamped::ArchiveBudget in the editor. The archive DLL
// has no Qt dependency. Paths use UTF-16 code units, the total uses UTF-8 bytes.
class ArchiveItemBudget
{
public:
  static constexpr std::size_t entries    = 250000;
  static constexpr std::size_t bytes      = 32 * 1024 * 1024;
  static constexpr std::size_t components = 64;
  static constexpr std::size_t pathLength = 4096;

  static constexpr bool acceptsCount(std::size_t count) { return count <= entries; }

  bool admit(std::wstring_view name, bool directory)
  {
    // ArchiveFileTree removes one trailing directory separator before charging.
    if (directory && !name.empty() && separator(name.back())) {
      name.remove_suffix(1);
    }
    if (name.empty() || name.size() > pathLength) {
      return false;
    }
    std::size_t depth = 1;
    for (wchar_t ch : name) {
      if (separator(ch) && ++depth > components) {
        return false;
      }
    }
    const int cost = ::WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(),
                                           static_cast<int>(name.size()), nullptr,
                                           0, nullptr, nullptr);
    if (cost <= 0 || static_cast<std::size_t>(cost) > m_Remaining) {
      return false;
    }
    m_Remaining -= static_cast<std::size_t>(cost);
    return true;
  }

private:
  static bool separator(wchar_t ch) { return ch == L'/' || ch == L'\\'; }

  std::size_t m_Remaining = bytes;
};
