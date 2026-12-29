// Build with esptk/src on the include path and link subrecord.cpp,
// tes3subrecord.cpp and record.cpp. These fixtures never write a plugin.
#include "record.h"
#include "subrecord.h"
#include "subrecordtext.h"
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

template <class Subrecord, class Length>
void testSubrecord(const char* type)
{
  Subrecord record;
  for (const std::string& contents :
       {std::string("Sample"), std::string("Text\0rest", 9), std::string()}) {
    // Reuse a single record so an empty result cannot retain earlier text.
    std::string bytes(type);
    const auto length = static_cast<Length>(contents.size());
    bytes.append(reinterpret_cast<const char*>(&length), sizeof(length));
    std::istringstream input(bytes + contents);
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
