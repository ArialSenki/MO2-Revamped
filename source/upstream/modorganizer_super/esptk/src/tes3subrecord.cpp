#include "tes3subrecord.h"
#include "espexceptions.h"
#include <cstring>
#include "esptypes.h"
#include "headerbudget.h"
#include <boost/assign.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>

using namespace boost::assign;

ESP::TES3SubRecord::TES3SubRecord() : m_Type(TYPE_UNKNOWN), m_Data() {}

bool ESP::TES3SubRecord::readFrom(std::istream& stream, uint32_t sizeOverride,
                                  detail::HeaderBudget* header)
{
  static std::unordered_map<std::string, EType> s_TypeMap =
      map_list_of("HEDR", TYPE_HEDR)("MAST", TYPE_MAST)("DATA", TYPE_DATA);

  if (header) {
    header->beginSubrecord(8);  // tag and 32-bit length
  }
  char typeString[5]{};
  if (!stream.read(typeString, 4)) {
    if (!header && stream.gcount() == 0) {
      return false;
    } else {
      throw ESP::InvalidRecordException("sub-record incomplete (unknown type)");
    }
  }
  const auto iter   = s_TypeMap.find(std::string(typeString));
  m_Type            = iter != s_TypeMap.end() ? iter->second : TYPE_UNKNOWN;
  uint32_t dataSize = readType<uint32_t>(stream);

  if (sizeOverride != 0UL) {
    dataSize = sizeOverride;
  }
  if (!stream) {
    throw ESP::InvalidRecordException("sub-record size incomplete");
  }
  auto field = detail::HeaderField::Skip;
  if (m_Type == TYPE_MAST) {
    field = detail::HeaderField::Master;
  } else if (m_Type == TYPE_HEDR) {
    field = detail::HeaderField::Metadata;
  }
  detail::readPayload(stream, m_Data, dataSize, header, field);
  return true;
}
