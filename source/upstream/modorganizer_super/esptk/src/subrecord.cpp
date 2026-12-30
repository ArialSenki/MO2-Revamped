#include "subrecord.h"
#include "espexceptions.h"
#include <cstring>
#include "esptypes.h"
#include "headerbudget.h"
#include <boost/assign.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>

using namespace boost::assign;

ESP::SubRecord::SubRecord() : m_Type(TYPE_UNKNOWN), m_Data() {}

bool ESP::SubRecord::readFrom(std::istream& stream, uint32_t sizeOverride,
                              detail::HeaderBudget* header)
{
  static std::unordered_map<std::string, EType> s_TypeMap =
      map_list_of("HEDR", TYPE_HEDR)("CNAM", TYPE_CNAM)("MAST", TYPE_MAST)(
          "ONAM", TYPE_ONAM)("SNAM", TYPE_SNAM);

  if (header) {
    header->beginSubrecord(6);  // tag and 16-bit length
  }
  char typeString[5]{};
  if (!stream.read(typeString, 4)) {
    if (!header && stream.gcount() == 0) {
      return false;
    } else {
      throw ESP::InvalidRecordException("sub-record incomplete (unknown type)");
    }
  }
  // XXXX extends the length of exactly one following field.
  const bool extended = memcmp(typeString, "XXXX", 4) == 0;
  if (extended) {
    if (readType<uint16_t>(stream) != 4 || !stream) {
      throw ESP::InvalidRecordException(
          "XXXX record is supposed to be 4 bytes in size");
    }
    if (header) {
      header->consume(4);
      header->beginSubrecord(6);
    }
    sizeOverride = readType<uint32_t>(stream);
    if (!stream.read(typeString, 4) || memcmp(typeString, "XXXX", 4) == 0) {
      throw ESP::InvalidRecordException("invalid extended sub-record");
    }
  }

  const auto iter   = s_TypeMap.find(std::string(typeString));
  m_Type            = iter != s_TypeMap.end() ? iter->second : TYPE_UNKNOWN;
  uint32_t dataSize = readType<uint16_t>(stream);
  if (extended || sizeOverride != 0UL) {
    dataSize = sizeOverride;
  }
  if (!stream) {
    throw ESP::InvalidRecordException("sub-record size incomplete");
  }
  auto field = detail::HeaderField::Skip;
  if (m_Type == TYPE_MAST) {
    field = detail::HeaderField::Master;
  } else if (m_Type == TYPE_HEDR || m_Type == TYPE_CNAM || m_Type == TYPE_SNAM) {
    field = detail::HeaderField::Metadata;
  }
  detail::readPayload(stream, m_Data, dataSize, header, field);
  return true;
}
