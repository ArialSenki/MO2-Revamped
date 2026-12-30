// Build with esptk/src on the include path and link esptk.
// These fixtures use tiny streams and counters, never a plugin on disk.
#include "headerbudget.h"
#include "record.h"
#include "subrecord.h"
#include "subrecordtext.h"
#include "tes3record.h"
#include "tes3subrecord.h"

#include <iostream>
#include <sstream>
#include <string>

namespace
{
int checks = 0;
int failed = 0;

void check(bool ok, const char* message)
{
  ++checks;
  if (!ok) {
    ++failed;
    std::cerr << "Failed: " << message << '\n';
  }
}

template <class Function>
void rejects(Function attempt, const char* message)
{
  try {
    attempt();
    check(false, message);
  } catch (const ESP::InvalidRecordException&) {
    check(true, message);
  }
}

template <class Integer>
std::string bytes(Integer value)
{
  return std::string(reinterpret_cast<const char*>(&value), sizeof(value));
}

using ESP::detail::HeaderBudget;
using ESP::detail::HeaderField;

void testBudget()
{
  // Test exact limits and one byte/entry over without allocating large fields.
  HeaderBudget full(HeaderBudget::maxBytes);
  full.payload(HeaderBudget::maxBytes, HeaderField::Skip);
  check(full.empty(), "header size boundary");
  rejects([] { (void)HeaderBudget(HeaderBudget::maxBytes + 1); },
          "over header size limit");

  HeaderBudget meta(HeaderBudget::maxBytes);
  for (uint32_t i = 0; i < HeaderBudget::maxMetadata / HeaderBudget::maxField; ++i) {
    meta.payload(HeaderBudget::maxField, HeaderField::Metadata);
  }
  rejects([&] { meta.payload(1, HeaderField::Metadata); }, "aggregate metadata");
  HeaderBudget field(HeaderBudget::maxBytes);
  rejects([&] { field.payload(HeaderBudget::maxField + 1, HeaderField::Metadata); },
          "individual metadata field");

  HeaderBudget names(HeaderBudget::maxBytes);
  names.payload(HeaderBudget::maxMasterName, HeaderField::Master);
  rejects([&] { names.payload(HeaderBudget::maxMasterName + 1, HeaderField::Master); },
          "master name limit");
  HeaderBudget masters(HeaderBudget::maxBytes);
  for (uint32_t i = 0; i < HeaderBudget::maxMasters; ++i) {
    masters.payload(1, HeaderField::Master);
  }
  rejects([&] { masters.payload(1, HeaderField::Master); }, "master count");
  HeaderBudget entries(HeaderBudget::maxBytes);
  for (uint32_t i = 0; i < HeaderBudget::maxSubrecords; ++i) {
    entries.beginSubrecord(6);
  }
  rejects([&] { entries.beginSubrecord(6); }, "sub-record count");
}

void testRecordSizes()
{
  const auto payload = "HEDR" + bytes<uint16_t>(0);
  for (bool oblivion : {false, true}) {
    const auto body = std::string(oblivion ? 12 : 16, '\0') + payload;
    std::istringstream input("TES4" + bytes<uint32_t>(6) + body);
    ESP::Record record;
    check(record.readFrom(input) && record.data().size() == payload.size() &&
              record.data().front() == 'H',
          oblivion ? "20-byte TES4 header" : "24-byte TES4 header");
    std::istringstream shortInput("TES4" + bytes<uint32_t>(7) + body);
    ESP::Record shortRecord;
    rejects([&] { shortRecord.readFrom(shortInput); }, "short TES4 record");
    check(shortRecord.data().empty(), "reject before resizing TES4 data");
  }
  ESP::TES3Record record;
  const auto body = std::string(8, '\0') + "HEDR" + bytes<uint32_t>(0);
  std::istringstream input(bytes<uint32_t>(8) + body);
  check(record.readFrom(input) && record.dataSize() == 8 && input.peek() == 'H',
        "TES3 length follows tag");
  std::istringstream shortInput(bytes<uint32_t>(9) + body);
  rejects([&] { record.readFrom(shortInput); }, "short TES3 record");
}

void testHeaderFields()
{
  const auto extended = "XXXX" + bytes<uint16_t>(4) + bytes<uint32_t>(3);
  const auto text     = "CNAM" + bytes<uint16_t>(3) + "abc";
  const auto onam     = extended + "ONAM" + bytes<uint16_t>(0) + "xyz";
  std::istringstream input(onam + text + "NEXT");
  HeaderBudget budget(static_cast<uint32_t>(onam.size() + text.size()));
  ESP::SubRecord rec;
  check(rec.readFrom(input, 0, &budget) && rec.type() == ESP::SubRecord::TYPE_ONAM &&
            rec.data().empty(),
        "skip extended ONAM without copying");
  check(rec.readFrom(input, 0, &budget) && rec.data().size() == 3 && budget.empty() &&
            input.peek() == 'N',
        "read following text and leave next record untouched");
  std::istringstream sized(extended + "SNAM" + bytes<uint16_t>(0) + "abc");
  HeaderBudget sizedBudget(19);
  check(rec.readFrom(sized, 0, &sizedBudget) && sizedBudget.empty() &&
            rec.data().size() == 3,
        "extended text length");
  std::istringstream nested(extended + extended + text);
  rejects([&] { rec.readFrom(nested); }, "repeated extended length");

  std::istringstream shortText("SNAM" + bytes<uint16_t>(4) + "abc");
  ESP::SubRecord unseen;
  rejects([&] { unseen.readFrom(shortText); }, "short standalone text");
  check(unseen.data().empty(), "reject before resizing standalone text");
  std::istringstream crosses(text + "NEXT");
  HeaderBudget smaller(8);
  rejects([&] { unseen.readFrom(crosses, 0, &smaller); }, "text crosses header");
  check(unseen.data().empty() && crosses.peek() == 'a', "no cross-header read");
  std::istringstream shortPrefix(extended + text);
  HeaderBudget prefix(15);
  rejects([&] { rec.readFrom(shortPrefix, 0, &prefix); }, "extended prefix boundary");

  const auto unknown = "OTHR" + bytes<uint32_t>(2) + "xy";
  const auto master  = "MAST" + bytes<uint32_t>(3) + "mod";
  std::istringstream tes3(unknown + master + "NEXT");
  HeaderBudget legacy(static_cast<uint32_t>(unknown.size() + master.size()));
  ESP::TES3SubRecord tes3rec;
  check(tes3rec.readFrom(tes3, 0, &legacy) && tes3rec.data().empty(),
        "skip unknown TES3 field");
  check(tes3rec.readFrom(tes3, 0, &legacy) && tes3rec.data().size() == 3 &&
            legacy.empty() && tes3.peek() == 'N',
        "TES3 master and next-record boundary");
  std::istringstream shortMaster("MAST" + bytes<uint32_t>(4) + "mod");
  ESP::TES3SubRecord fresh;
  rejects([&] { fresh.readFrom(shortMaster); }, "short standalone TES3 field");
  check(fresh.data().empty(), "reject before resizing standalone TES3 field");
  std::istringstream tooLong(master + "NEXT");
  HeaderBudget tail(10);
  rejects([&] { fresh.readFrom(tooLong, 0, &tail); }, "TES3 master crosses header");
}

template <class Subrecord, class Length>
void testSubrecord(const char* type)
{
  Subrecord record;
  for (const std::string& contents :
       {std::string("Sample"), std::string("Text\0rest", 9), std::string()}) {
    // Reuse a single record so an empty result cannot retain earlier text.
    std::string encoded(type);
    const auto length = static_cast<Length>(contents.size());
    encoded.append(reinterpret_cast<const char*>(&length), sizeof(length));
    std::istringstream input(encoded + contents);
    check(record.readFrom(input), type);
    const auto& data = record.data();
    check(data.size() == contents.size(), type);
    check(ESP::detail::fieldText(data.data(), data.size()) ==
              contents.substr(0, contents.find('\0')), type);
  }
}
}  // namespace

int main()
{
  testBudget();
  testRecordSizes();
  testHeaderFields();
  using ESP::detail::fieldText;
  check(fieldText(nullptr, 0).empty(), "empty span");
  const char fixed[] = "AlphaBeta";
  check(fieldText(fixed, 5) == "Alpha", "end of field");
  check(fieldText(fixed, sizeof(fixed)) == "AlphaBeta", "final NUL");
  check(fieldText("\0rest", 5).empty(), "first NUL");
  check(fieldText("\xC3\xB1", 2) == "\xC3\xB1", "UTF-8 bytes");
  for (const int width : {32, 256}) {
    const std::string full(width, 'A');
    check(fieldText(full.data(), full.size()) == full, "TES3 fixed-width field");
  }
  for (const char* type : {"CNAM", "SNAM", "MAST"}) {
    testSubrecord<ESP::SubRecord, uint16_t>(type);
  }
  testSubrecord<ESP::TES3SubRecord, uint32_t>("MAST");
  ESP::Record record;
  std::istringstream input(std::string("DATA") + std::string(20, '\0'));
  check(record.readFrom(input) && record.data().empty(), "empty record data");
  std::cout << checks - failed << '/' << checks << " esptk metadata checks passed\n";
  return failed != 0;
}
