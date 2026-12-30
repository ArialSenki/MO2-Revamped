#include "espfile.h"
#include "espexceptions.h"
#include "headerbudget.h"
#include "subrecord.h"
#include "subrecordtext.h"
#include "tes3subrecord.h"
#include <cstdio>
#include <cstring>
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

void ESP::File::init()
{
  if (!m_File.is_open()) {
    throw ESP::InvalidFileException("file not found");
  }
  m_File.exceptions(std::ios_base::badbit);

  char type[4];
  if (!m_File.read(type, 4)) {
    throw ESP::InvalidFileException("file incomplete");
  }
  bool hasHeader = false;
  if (memcmp(type, "TES3", 4) == 0) {
    TES3Record rec;
    if (!rec.readFrom(m_File)) {
      throw InvalidRecordException("TES3 record incomplete");
    }

    // Only the first record contains metadata. In particular, do not treat
    // later game records as header sub-records.
    detail::HeaderBudget budget(rec.dataSize());
    while (!budget.empty()) {
      TES3SubRecord subRec;
      subRec.readFrom(m_File, 0, &budget);
      switch (subRec.type()) {
      case TES3SubRecord::TYPE_HEDR:
        hasHeader = true;
        if (subRec.data().size() != sizeof(m_TES3Header)) {
          m_Header.version    = 0.0f;
          m_Header.numRecords = 1;  // prevent this esp appearing like a dummy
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
      default:
        break;
      }
    }
  } else if (memcmp(type, "TES4", 4) == 0) {
    m_File.seekg(0);
    if (!m_MainRecord.readHeader(m_File) ||
        memcmp(m_MainRecord.m_Header.type, "TES4", 4) != 0) {
      throw InvalidRecordException("TES4 record incomplete");
    }
    // Parse in place so the full header and a second copy of its largest
    // sub-record are never resident at the same time.
    detail::HeaderBudget budget(m_MainRecord.m_Header.dataSize);
    while (!budget.empty()) {
      SubRecord rec;
      rec.readFrom(m_File, 0, &budget);
      switch (rec.type()) {
      case SubRecord::TYPE_HEDR:
        hasHeader = true;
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
      default:
        break;
      }
    }
  } else {
    throw ESP::InvalidFileException("invalid file type");
  }
  if (!hasHeader) {
    throw InvalidRecordException("missing HEDR sub-record");
  }
}

void ESP::File::onHEDR(const SubRecord& rec)
{
  if (rec.data().size() != sizeof(m_Header)) {
    std::printf("invalid header size\n");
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
