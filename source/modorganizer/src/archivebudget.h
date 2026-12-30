#pragma once
#include <QString>
#include <cstddef>

namespace Revamped {
// Include every selected output (a wizard can select a file more than once).
struct ExtractionBudget
{
  static constexpr quint64 limit = 128ULL << 30;
  static constexpr quint64 reserve = 512ULL << 20;
  // Give small, highly compressible assets room, then bound expansion by
  // the source size. Plain folders have no compressed size to compare with.
  static constexpr quint64 expansionFloor = 1ULL << 30;
  static constexpr quint64 expansionRatio = 4096;
  quint64 remaining;

  static constexpr quint64 expansionLimit(qint64 packedBytes)
  {
    // Test before multiplying, even for an exceptionally large input.
    if (packedBytes < 0 || quint64(packedBytes) >= limit / expansionRatio)
      return limit;
    return qMax(expansionFloor, quint64(packedBytes) * expansionRatio);
  }

  explicit ExtractionBudget(qint64 available, qint64 packedBytes = -1)
      : remaining(available > qint64(reserve)
                      ? qMin(expansionLimit(packedBytes), quint64(available) - reserve)
                      : 0) {}

  bool admit(quint64 size, quint64 copies)
  {
    if (!copies) return true;
    const auto cost = qMax<quint64>(4096, size);
    if (cost > remaining / copies) return false;
    remaining -= cost * copies;
    return true;
  }
};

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
