#include "record.h"
#include "espexceptions.h"
#include "headerbudget.h"
#include <cstring>

ESP::Record::Record() : m_Header(), m_Data(), m_OblivionStyle(false) {}

bool ESP::Record::flagSet(ESP::Record::EFlag flag) const
{
  return (m_Header.flags & flag) != 0;
}

bool ESP::Record::readHeader(std::istream& stream)
{
  if (!stream.read(reinterpret_cast<char*>(&m_Header), sizeof(Header))) {
    if (stream.gcount() == 0) {
      return false;
    } else {
      throw ESP::InvalidRecordException("record incomplete");
    }
  }

  char buf[4];
  if (!stream.read(buf, 4)) {
    throw ESP::InvalidRecordException("record incomplete");
  }
  if (memcmp(buf, "HEDR", 4) == 0) {
    m_OblivionStyle = true;
    stream.seekg(-4, std::istream::cur);
  }  // skyrim has some version data here I don't know how to interpret anyway

  ESP::detail::requireAvailable(stream, m_Header.dataSize);
  return true;
}

bool ESP::Record::readFrom(std::istream& stream)
{
  if (!readHeader(stream)) {
    return false;
  }
  if (memcmp(m_Header.type, "TES4", 4) == 0 &&
      m_Header.dataSize > detail::HeaderBudget::maxBytes) {
    throw InvalidRecordException("plugin header too large");
  }
  m_Data.resize(m_Header.dataSize);
  if (!m_Data.empty()) {
    stream.read(reinterpret_cast<char*>(m_Data.data()), m_Header.dataSize);
  }
  if (!stream) {
    throw ESP::InvalidRecordException("record incomplete");
  }
  return true;
}
