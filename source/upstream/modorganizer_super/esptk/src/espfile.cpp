#include "espfile.h"
#include "espexceptions.h"
#include "subrecord.h"
#include "subrecordtext.h"
#include "tes3subrecord.h"
#include <bitset>
#include <cstring>
#include <sstream>
#include <utility>

ESP::File::File(const std::string& fileName)
{
  m_File.open(fileName, std::fstream::in | std::fstream::binary);
  init();
}

ESP::File::File(const std::wstring& fileName)
{
  m_File.open(fileName, std::fstream::in | std::fstream::binary);
  init();
}

class membuf : public std::basic_streambuf<char>
{
public:
  membuf(const char* start, size_t size)
  {
    // baad me! this is intended for an istream only so we're not modifying
    char* startMod = const_cast<char*>(start);
    setg(startMod, startMod, startMod + size);
  }
};

void ESP::File::init()
{
  if (!m_File.is_open()) {
    throw ESP::InvalidFileException("file not found");
  }
  m_File.exceptions(std::ios_base::badbit);

  uint8_t type[4];
  if (!m_File.read(reinterpret_cast<char*>(type), 4)) {
    throw ESP::InvalidFileException("file incomplete");
  }
  if (memcmp(type, "TES3", 4) == 0) {
    ESP::TES3Record rec;
    rec.readFrom(m_File);

    while (!m_File.eof() && !m_File.fail()) {
      ESP::TES3SubRecord subRec;
      bool success   = subRec.readFrom(m_File);
      if (success) {
        if (subRec.type() != TES3SubRecord::TYPE_UNKNOWN) {
          switch (subRec.type()) {
          case TES3SubRecord::TYPE_HEDR:
            if (subRec.data().size() != sizeof(m_TES3Header)) {
              printf("invalid header size\n");
              m_Header.version    = 0.0f;
              m_Header.numRecords = 1;  // prevent this esp appear like a dummy
              break;
            }
            memcpy(&m_TES3Header, subRec.data().data(), sizeof(m_TES3Header));
            m_Header.version    = m_TES3Header.version;
            m_Header.numRecords = m_TES3Header.numRecords;
            m_Author = detail::fieldText(m_TES3Header.author, sizeof(m_TES3Header.author));
            m_Description = detail::fieldText(m_TES3Header.description,
                                              sizeof(m_TES3Header.description));
            break;
          case TES3SubRecord::TYPE_MAST: {
            auto name = detail::fieldText(subRec.data().data(), subRec.data().size());
            if (!name.empty()) {
              m_Masters.insert(std::move(name));
            }
            break;
          }
          }
        }
      }
    }
  } else if (memcmp(type, "TES4", 4) == 0) {
    m_File.seekg(0);

    m_MainRecord = readRecord();

    const std::vector<uint8_t>& data = m_MainRecord.data();
    if (data.empty()) {
      throw InvalidRecordException("empty TES4 header");
    }
    membuf buf(reinterpret_cast<const char*>(data.data()), data.size());

    std::istream stream(&buf);
    while (!stream.eof() && !stream.fail()) {
      SubRecord rec;
      bool success = rec.readFrom(stream);
      if (success) {
        if (rec.type() != SubRecord::TYPE_UNKNOWN) {
          switch (rec.type()) {
          case SubRecord::TYPE_HEDR:
            onHEDR(rec);
            break;
          case SubRecord::TYPE_MAST:
            onMAST(rec);
            break;
          case SubRecord::TYPE_CNAM:
            onCNAM(rec);
            break;
          case SubRecord::TYPE_SNAM:
            onSNAM(rec);
            break;
          }
        }
      }
    }
  } else {
    throw ESP::InvalidFileException("invalid file type");
  }
}

void ESP::File::onHEDR(const SubRecord& rec)
{
  if (rec.data().size() != sizeof(m_Header)) {
    printf("invalid header size\n");
    m_Header.version    = 0.0f;
    m_Header.numRecords = 1;  // prevent this esp appear like a dummy
  } else {
    memcpy(&m_Header, &rec.data()[0], sizeof(m_Header));
  }
}

void ESP::File::onMAST(const SubRecord& rec)
{
  auto name = detail::fieldText(rec.data().data(), rec.data().size());
  if (!name.empty()) {
    m_Masters.insert(std::move(name));
  }
}

void ESP::File::onCNAM(const SubRecord& rec)
{
  m_Author = detail::fieldText(rec.data().data(), rec.data().size());
}

void ESP::File::onSNAM(const SubRecord& rec)
{
  m_Description = detail::fieldText(rec.data().data(), rec.data().size());
}

ESP::Record ESP::File::readRecord()
{
  ESP::Record rec;
  rec.readFrom(m_File);
  return rec;
}

bool ESP::File::isMaster() const
{
  return m_MainRecord.flagSet(Record::FLAG_MASTER);
}

bool ESP::File::isLight(bool overlaySupport) const
{
  if (overlaySupport) {
    return m_MainRecord.flagSet(Record::FLAG_LIGHT_ALTERNATE);
  } else {
    return m_MainRecord.flagSet(Record::FLAG_LIGHT);
  }
}

bool ESP::File::isMedium() const
{
  return m_MainRecord.flagSet(Record::FLAG_MEDIUM);
}

bool ESP::File::isDummy() const
{
  return m_Header.numRecords == 0;
}
