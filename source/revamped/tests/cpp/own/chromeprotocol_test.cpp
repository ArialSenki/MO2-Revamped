// Only synthetic files in a unique directory. No browser or user profile.
#include "chromeprotocol.h"
#include "../organizer/testkit.h"
#include <QTemporaryDir>
#include <windows.h>

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QTemporaryDir root;
  if (!root.isValid()) {
    return 2;
  }
  const auto file = root.filePath("Local State");
  using nxm::ChromeFixResult;
  using nxm::enableChromeNxm;
  int prompts = 0;
  const auto yes = [&] { ++prompts; return true; };
  CHECK(enableChromeNxm(file, yes) == ChromeFixResult::Skipped);
  CHECK(!QFile::exists(file));
  for (const auto* bytes : {
           "{", "[]", "{}", R"({"protocol_handler":{"excluded_schemes":[]}})",
           R"({"protocol_handler":{"excluded_schemes":{"nxm":false}}})",
           R"({"protocol_handler":{"excluded_schemes":{"nxm":"unexpected"}}})"}) {
    kit::write(file, bytes);
    CHECK(enableChromeNxm(file, yes) == ChromeFixResult::Skipped);
    CHECK(kit::read(file) == bytes);
  }
  CHECK(prompts == 0);

  const QByteArray original = R"({"protocol_handler":{"excluded_schemes":{"nxm":true}}})";
  kit::write(file, original);
  CHECK(enableChromeNxm(file, [] { return false; }) == ChromeFixResult::Skipped);
  CHECK(kit::read(file) == original);

  // Closing the browser in response to the question wrote fresh preferences.
  CHECK(enableChromeNxm(file, [&] {
          kit::write(file, R"({"new":42,"protocol_handler":{"keep":7,"excluded_schemes":{"other":true,"nxm":true}}})");
          return true;
        }) == ChromeFixResult::Applied);
  auto state = QJsonDocument::fromJson(kit::read(file)).object();
  CHECK(state.value("new").toInt() == 42);
  auto handlers = state.value("protocol_handler").toObject();
  CHECK(handlers.value("keep").toInt() == 7);
  auto schemes = handlers.value("excluded_schemes").toObject();
  CHECK(schemes.value("other").toBool());
  CHECK(!schemes.value("nxm").toBool(true));
  CHECK(enableChromeNxm(file, yes) == ChromeFixResult::Skipped);
  CHECK(prompts == 0);

  kit::write(file, original);
  CHECK(enableChromeNxm(file, [&] {
          kit::write(file, "{");
          return true;
        }) == ChromeFixResult::Skipped);
  CHECK(kit::read(file) == "{");
  kit::write(file, original);
  CHECK(enableChromeNxm(file, [&] { return QFile::remove(file); }) == ChromeFixResult::Skipped);
  CHECK(!QFile::exists(file));

  // Reading is allowed but Windows must refuse the final replacement.
  kit::write(file, original);
  HANDLE held = CreateFileW(file.toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  if (held != INVALID_HANDLE_VALUE) {
    CHECK(enableChromeNxm(file, yes) == ChromeFixResult::Failed);
    CloseHandle(held);
    CHECK(kit::read(file) == original);
  }
  kit::write(file, R"({"protocol_handler":{"excluded_schemes":{}}})");
  CHECK(enableChromeNxm(file, yes) == ChromeFixResult::Applied);
  CHECK(!QJsonDocument::fromJson(kit::read(file)).object().value("protocol_handler")
             .toObject().value("excluded_schemes").toObject().value("nxm").toBool(true));
  return kit::finish("chromeprotocol_test");
}
