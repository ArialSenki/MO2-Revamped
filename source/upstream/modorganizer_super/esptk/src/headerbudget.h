#pragma once

#include "espexceptions.h"
#include <cstdint>
#include <istream>
#include <vector>

namespace ESP::detail
{
// Use the open binary stream, not the file path or a directory scan. The file
// may be much bigger than the first record, including on 32-bit builds.
inline void requireAvailable(std::istream& stream, uint32_t size)
{
  const auto start = stream.tellg();
  if (start == std::istream::pos_type(-1)) {
    throw InvalidRecordException("cannot locate record data");
  }
  stream.seekg(0, std::ios::end);
  const auto end = stream.tellg();
  stream.seekg(start);
  if (!stream || end == std::istream::pos_type(-1) || end - start < 0 ||
      static_cast<uint64_t>(end - start) < size) {
    throw InvalidRecordException("record exceeds available data");
  }
}

enum class HeaderField
{
  Skip,
  Metadata,
  Master
};

// Only the first TES3/TES4 record is a plugin header. Leave room for large
// ONAM override tables, but never allocate them when listing plugins.
class HeaderBudget
{
public:
  static constexpr uint32_t maxBytes      = 32 * 1024 * 1024;
  static constexpr uint32_t maxSubrecords = 16384;
  static constexpr uint32_t maxMetadata   = 256 * 1024;
  static constexpr uint32_t maxField      = 64 * 1024;
  static constexpr uint32_t maxMasters    = 4096;
  static constexpr uint32_t maxMasterName = 1024;

  explicit HeaderBudget(uint32_t bytes) : m_Remaining(bytes)
  {
    if (bytes > maxBytes) {
      throw InvalidRecordException("plugin header too large");
    }
  }

  bool empty() const { return m_Remaining == 0; }

  void consume(uint32_t bytes)
  {
    if (bytes > m_Remaining) {
      throw InvalidRecordException("sub-record exceeds plugin header");
    }
    m_Remaining -= bytes;
  }

  void beginSubrecord(uint32_t prefix)
  {
    if (++m_Subrecords > maxSubrecords) {
      throw InvalidRecordException("too many plugin header sub-records");
    }
    consume(prefix);
  }

  void payload(uint32_t bytes, HeaderField field)
  {
    consume(bytes);
    if (field == HeaderField::Skip) {
      return;
    }
    if (field == HeaderField::Master &&
        (bytes > maxMasterName || ++m_Masters > maxMasters)) {
      throw InvalidRecordException("plugin master list exceeds limit");
    }
    if (bytes > maxField || bytes > m_MetadataLeft) {
      throw InvalidRecordException("plugin metadata exceeds limit");
    }
    m_MetadataLeft -= bytes;
  }

private:
  uint32_t m_Remaining;
  uint32_t m_Subrecords   = 0;
  uint32_t m_Masters      = 0;
  uint32_t m_MetadataLeft = maxMetadata;
};

inline void readPayload(std::istream& stream, std::vector<uint8_t>& data, uint32_t size,
                        HeaderBudget* header, HeaderField field)
{
  if (header) {
    header->payload(size, field);
    if (field == HeaderField::Skip) {
      data.clear();
      stream.ignore(size);
      if (!stream || stream.gcount() != size) {
        throw InvalidRecordException("sub-record incomplete");
      }
      return;
    }
  } else {
    // Standalone reads have no enclosing record budget.
    requireAvailable(stream, size);
  }
  data.resize(size);
  if (size && !stream.read(reinterpret_cast<char*>(data.data()), size)) {
    throw InvalidRecordException("sub-record incomplete");
  }
}
}  // namespace ESP::detail
