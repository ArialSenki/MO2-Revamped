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
#include "logger.cpp"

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
  CHECK(gameForDownloadLink("nxm://skyrimse/mods/1/files/1\n").isEmpty());
  CHECK(gameForDownloadLink("nxm://skyrimse/mods/1/files/1?part=one\ttwo").isEmpty());
  QTemporaryDir root;
  if (!root.isValid()) {
    return 2;
  }
  associationFile = root.filePath("mock-association.ini");
  const auto exeA = root.filePath("Instance A/ModOrganizer.exe");
  const auto exeB = root.filePath("Instance B/ModOrganizer.exe");
  const auto args = QStringLiteral("-i \"My instance\"");

  {
    const auto path = root.filePath("synthetic.log");
    NxmHandler::LoggerInit(path);
    NxmHandler::logHandler(QtInfoMsg, QMessageLogContext(),
        QStringLiteral("Request nxm://skyrimse/mods/1/files/1?key=example\r\n"
                       "Label\u2028value\t100%"));
    NxmHandler::LoggerDeinit();
    const auto logged = kit::read(path);
    CHECK(logged.contains("Request [URL]"));
    CHECK(logged.contains("Label value 100%"));
    CHECK(!logged.contains("example"));
    CHECK(!logged.contains("nxm://"));
    CHECK(logged.count('\n') == 1 && logged.count('\r') == 1);
    CHECK(!logged.contains('\t') && !logged.contains("\xe2\x80\xa8"));
  }

  {
    const auto dir = root.filePath("preference");
    const auto ini = dir + "/nxmhandler.ini";
    const auto fallback = root.filePath("Other.exe");
    kit::write(exeB, "placeholder");
    kit::write(fallback, "placeholder");
    CHECK(!QFileInfo::exists(exeA));
    HandlerStorage initial(dir);
    initial.registerHandler({"other"}, fallback, "", false, false);
    initial.registerHandler({"skyrimse"}, exeB, "", false, false);
    initial.registerHandler({"SkyrimSpecialEdition"}, exeA, args, true, false);
    CHECK(initial.saveStore());
    // A read-only dispatch must not even reserialize an older INI.
    {
      QSettings marker(ini, QSettings::IniFormat);
      marker.setValue("handlers/1/fixture", "untouched");
      marker.sync();
    }
    const auto original = kit::read(ini);
    CHECK(original.contains("untouched"));
    {
      HandlerStorage loaded(dir);
      CHECK(loaded.handlers().size() == 3);
      CHECK(loaded.getHandler("SkyrimSE") == QStringList({exeA, args}));
      CHECK(loaded.getHandler("skyrimspecialedition") == QStringList({exeA, args}));
      CHECK(loaded.getHandler("unknown") == QStringList({fallback, ""}));
    }
    CHECK(kit::read(ini) == original);
    HandlerStorage other(dir);
    CHECK(other.registerInstance({"skyrimse", "skyrimspecialedition"}, exeB, false));
    CHECK(other.getHandler("skyrimse") == QStringList({exeA, args}));
    CHECK(kit::read(ini) == original);
    CHECK(!other.registerForLink("skyrimse", {"fallout3"}, exeB, args));
    CHECK(!other.registerForLink("skyrimse", {"skyrimse"}, exeA, args));
    CHECK(!other.registerForLink("skyrimse", {"other"}, fallback, args));
    CHECK(other.getHandler("skyrimse") == QStringList({exeA, args}));
    CHECK(kit::read(ini) == original);
    CHECK(other.registerForLink("skyrimspecialedition", {"skyrimse"}, exeB, args));
    HandlerStorage chosen(dir);
    CHECK(chosen.getHandler("skyrimse") == QStringList({exeB, args}));
    CHECK(chosen.handlers().size() == 3);
    CHECK(chosen.registerInstance({"skyrimse"}, exeA, true));
    CHECK(HandlerStorage(dir).getHandler("skyrimse") == QStringList({exeA, args}));
  }

  {
    const auto dir = root.filePath("automatic");
    HandlerStorage automatic(dir);
    CHECK(automatic.registerInstance({"skyrimse"}, exeA, false));
    CHECK(automatic.registerInstance({"newvegas"}, exeB, false));
    CHECK(automatic.registerInstance({"falloutnv"}, exeB, false));
    CHECK(automatic.registerInstance({"morrowind"}, QDir::toNativeSeparators(exeA), false));
    HandlerStorage saved(dir);
    CHECK(saved.handlers().size() == 2);
    CHECK(saved.handlers().front().executable == exeA);
    CHECK(saved.getHandler("falloutnv").value(0) == exeB);
    CHECK(saved.getHandler("morrowind").value(0) == exeA);
  }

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
