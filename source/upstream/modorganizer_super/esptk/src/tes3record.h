#ifndef TES3_RECORD_H
#define TES3_RECORD_H

#include <cstdint>
#include <istream>
#include <vector>

namespace ESP
{

/**
 * @brief record storage class without record-specific information
 */
class TES3Record
{
public:
  TES3Record();

  bool readFrom(std::istream& stream);
  uint32_t dataSize() const { return m_Header.dataSize; }

private:
  // The caller has already consumed the four-byte TES3 tag.
  struct Header
  {
    uint32_t dataSize;
    uint32_t unknown;
    uint32_t flags;
  } m_Header;
};

}  // namespace ESP

#endif  // TES3_RECORD_H
