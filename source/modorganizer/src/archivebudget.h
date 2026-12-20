#pragma once
#include <QString>
#include <cstddef>

namespace Revamped {
struct ArchiveBudget
{
  static constexpr size_t entries = 250000;
  static constexpr qsizetype bytes = 32 * 1024 * 1024;
  static constexpr qsizetype components = 64;
  static constexpr qsizetype pathLength = 4096;
  size_t remaining = entries;
  qsizetype space = bytes;

  bool admit(const QString& name)
  {
    if (!remaining || name.isEmpty() || name.size() > pathLength ||
        name.count('/') + name.count('\\') >= components)
      return false;
    const auto cost = name.toUtf8().size();
    if (cost > space) return false;
    --remaining;
    space -= cost;
    return true;
  }
};
}
