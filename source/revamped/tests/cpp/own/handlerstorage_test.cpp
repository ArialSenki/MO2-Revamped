// Two simultaneous instance registrations may start with the same handler list.
// Compile the actual storage code, redirecting its two registry accesses to a
// synthetic INI. No proxy is registered with Windows and no program is started.
// Run with coverage.ps1 -Only own -OnlyTests handlerstorage_test
#include "downloadlink.h"
#include "handlerstorage.h"
#include "../organizer/testkit.h"

#include <QCoreApplication>
#include <QLockFile>
#include <QRegularExpression>
#include <QTemporaryDir>

namespace
{
QString associationFile;

class FixtureSettings : public QSettings
{
public:
  FixtureSettings(const QString& path, Format format)
      : QSettings(format == NativeFormat ? associationFile : path, IniFormat)
  {}
};
}  // namespace

#define QSettings FixtureSettings
#include "handlerstorage.cpp"
#undef QSettings

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  using NxmHandler::gameForDownloadLink;
  CHECK(gameForDownloadLink("nxm://SkyrimSE/mods/4/files/10?key=example") == "skyrimse");
  CHECK(gameForDownloadLink("nxm://FalloutNV/collections/abc-23/revisions/3/") == "falloutnv");
  CHECK(gameForDownloadLink("nxm://skyrimse/collections/abc/revisions/0").isEmpty());
  CHECK(gameForDownloadLink("nxm://skyrimse/collections/abc").isEmpty());
  CHECK(gameForDownloadLink("https://skyrimse/mods/1/files/1").isEmpty());
  CHECK(gameForDownloadLink("nxm://skyrimse/mods/1/files/0").isEmpty());
  QTemporaryDir root;
  if (!root.isValid()) {
    return 2;
  }
  associationFile = root.filePath("mock-association.ini");
  const auto exeA = root.filePath("Instance A/ModOrganizer.exe");
  const auto exeB = root.filePath("Instance B/ModOrganizer.exe");
  const auto args = QStringLiteral("-i \"My instance\"");

  for (const bool shared : {true, false}) {
    const auto dir = root.filePath(shared ? "shared" : "separate");
    const auto ini = dir + "/nxmhandler.ini";
    const auto target = shared ? exeA : exeB;

    // First registration must also work if the folder does not yet exist.
    CHECK(!QFileInfo::exists(dir));
    HandlerStorage first(dir);
    HandlerStorage second(dir);
    CHECK(first.registerInstance({"skyrimse", "skyrimspecialedition"}, exeA));
    CHECK(second.registerInstance({"falloutnv", "newvegas"}, target));
    HandlerStorage saved(dir);
    CHECK(saved.getHandler("SkyrimSpecialEdition") == QStringList({exeA, ""}));
    CHECK(saved.getHandler("newvegas") == QStringList({target, ""}));
    CHECK(saved.handlers().size() == (shared ? 1 : 2));
    CHECK(!QFileInfo::exists(ini + ".registration.lock"));

    // A user edit made after the second snapshot must survive re-registration.
    saved.registerHandler({"skyrimse"}, exeA, args, true, false);
    CHECK(saved.saveStore());
    CHECK(second.registerInstance({"skyrimse"}, exeA));
    HandlerStorage afterEdit(dir);
    CHECK(afterEdit.getHandler("skyrimspecialedition") == QStringList({exeA, args}));
    CHECK(afterEdit.getHandler("falloutnv") ==
          QStringList({target, shared ? args : QString()}));
    const auto entries = afterEdit.handlers();
    CHECK(!entries.empty() && entries.front().games.count("skyrimse") == 1);

    // Keep an explicit edit that clears the arguments too.
    afterEdit.registerHandler({"skyrimse"}, exeA, "", true, false);
    CHECK(afterEdit.saveStore());
    CHECK(first.registerInstance({"skyrimse"}, exeA));
    CHECK(first.getHandler("skyrimse") == QStringList({exeA, ""}));
  }

  const auto blocked = root.filePath("not-a-directory");
  kit::write(blocked, "original");
  HandlerStorage invalid(blocked);
  CHECK(!invalid.registerInstance({"skyrimse"}, exeA));
  CHECK(kit::read(blocked) == "original");
  return kit::finish("handlerstorage_test");
}
