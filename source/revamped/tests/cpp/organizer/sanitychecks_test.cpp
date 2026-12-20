// MO2 Revamped: tests for sanitychecks.cpp (not shipped): files Windows marked as downloaded
// from the Internet, programs files missing from MO2's folder, DLLs known to cause trouble and
// folders Windows protects. The test's own folder stands for MO2's (it has one of its own,
// coverage.ps1), with files and their Zone.Identifier streams made there; the system folders
// are only compared by name, nothing is read or written in them.
// Build and run: coverage.ps1 -Only organizer -OnlyTests sanitychecks_test
#include "sanitychecks.h"

#include "env.h"
#include "envmodule.h"
#include "modinfo_testgame.h"
#include "settings.h"
#include "testkit.h"
#include "testlog.h"

#include <utility.h>

#include <QApplication>
#include <QStandardPaths>

#include <shlobj.h>

using namespace MOBase;

void setExceptionHandlers() {}

namespace
{
QString g_app;

// a program file in MO2's folder, with what Windows noted about where it came from
void file(const QString& name, const QByteArray& zone = QByteArray())
{
  const QString path = g_app + "/" + name;
  QFile::remove(path);
  kit::write(path);
  if (!zone.isNull()) {
    QFile stream(path + ":Zone.Identifier");
    CHECK(stream.open(QIODevice::WriteOnly));
    stream.write(zone);
  }
}

QByteArray zone(const char* id)
{
  return QByteArray("[ZoneTransfer]\r\nZoneId=") + id + "\r\n";
}

int count(const std::string& part)
{
  int result = 0;
  for (const auto& line : kit::logLines()) {
    if (line.find(part) != std::string::npos) {
      ++result;
    }
  }
  return result;
}

const QStringList Needed{"helper.exe",          "nxmhandler.exe",
                         "usvfs_proxy_x64.exe", "usvfs_proxy_x86.exe",
                         "usvfs_x64.dll",       "usvfs_x86.dll",
                         "loot/libloot.dll",    "loot/lootcli.exe"};

void clean()
{
  for (const char* dir : {"dlls", "loot", "NCC", "platforms", "plugins"}) {
    QDir(g_app + "/" + dir).removeRecursively();
  }
  for (const QString& name : QDir(g_app).entryList(QDir::Files)) {
    if (!name.startsWith("sanitychecks_test.") && name != "Qt6Core.dll") {
      QFile::remove(g_app + "/" + name);
    }
  }
}

void environment()
{
  const env::Environment e;
  clean();

  // everything there and nothing blocked
  for (const QString& name : Needed) {
    file(name);
  }
  kit::logLines().clear();
  sanity::checkEnvironment(e);
  CHECK(count("seems to be missing") == 0);
  CHECK(count("file is blocked") == 0);
  CHECK(count("optional executable directory") == 4);  // all but loot

  // files from the Internet and from untrusted places are blocked, the rest aren't
  file("internet.dll", zone("3"));
  file("untrusted.exe", zone("4"));
  file("dlls/blocked.dll", zone("3"));
  file("mine.dll", zone("0"));
  file("intranet.dll", zone("1"));
  file("trusted.dll", zone("2"));
  file("nozone.dll", zone("-1"));
  file("unknown.dll", zone("7"));
  file("nokey.dll", "[ZoneTransfer]\r\nReferrerUrl=x\r\n");
  file("empty.dll", zone("@Invalid()"));
  file("text.dll", zone("internet"));
  file("notaprogram.txt", zone("3"));
  QDir().mkpath(g_app + "/plugins");  // nothing in it
  QFile::remove(g_app + "/helper.exe");
  QFile::remove(g_app + "/loot/lootcli.exe");
  kit::logLines().clear();
  sanity::checkEnvironment(e);
  CHECK(count("file is blocked") == 3);
  CHECK(count("internet.dll': file is blocked (Internet (3))") == 1);
  CHECK(count("untrusted.exe': file is blocked (Untrusted (4))") == 1);
  CHECK(count("zone id is MyComputer (0), which is fine") == 1);
  CHECK(count("zone id is Intranet (1)") == 1);
  CHECK(count("zone id is Trusted (2)") == 1);
  CHECK(count("zone id is NoZone (-1)") == 1);
  CHECK(count("zone id is Unknown zone (7)") == 1);
  CHECK(count("key 'ZoneTransfer/ZoneId' not found") == 1);
  CHECK(count("is null") == 1);
  CHECK(count("is not an int") == 1);
  CHECK(count("plugins' is empty") == 1);
  CHECK(count("helper.exe' seems to be missing") == 1);
  CHECK(count("lootcli.exe' seems to be missing") == 1);
  CHECK(count("seems to be missing") == 2);
  CHECK(count("problems were found") == 1);
  clean();
}

void modules()
{
  const auto check = [](const QString& name) {
    kit::logLines().clear();
    return sanity::checkIncompatibleModule(env::Module("C:/Tools/" + name, 0));
  };
  CHECK(check("kernel32.dll") == 0);
  CHECK(check("NahimicOSD.dll") == 1);
  CHECK(count("Nahimic (also known as SonicSuite") == 1);
  CHECK(count("C:/Tools/NahimicOSD.dll") >= 1);
  CHECK(check("RTSSHooks64.dll") == 1);
  CHECK(count("RivaTuner Statistics Server is loaded") == 1);
  for (const char* name :
       {"cassiniXosd.dll", "ADevProps2.dll", "ss2osd.dll", "SSAudioOSD.dll",
        "SpecialK64.dll", "CorsairOSDHook.x64.dll", "gtii-osd64-vk.dll", "EasyHook64.dll",
        "k_fps64.dll", "fw1fontwrapper.dll", "gfxhook64.dll"}) {
    CHECK(check(name) == 1);
  }
  CHECK(check("MacType64.dll") == 1);
  CHECK(count("Mactype is loaded. This program is known to cause issues") == 1);
  CHECK(check("epclient64.dll") == 1);
  CHECK(count("Citrix ICA Client is loaded") == 1);
}

QString known(const KNOWNFOLDERID& id)
{
  return getOptionalKnownFolder(id);
}

void paths(Settings& settings)
{
  const QString temp = kit::scratch("sanity");

  class Placed : public Game
  {
  public:
    QString m_dir;
    QDir gameDirectory() const override { return QDir(m_dir); }
  } placed;

  settings.paths().setBase(temp + "/instance");
  placed.m_dir = temp + "/game";
  kit::logLines().clear();
  const int clear = sanity::checkPaths(placed, settings);
  CHECK(count("is not supported") == 0);

  // a game from the Microsoft Store
  for (const char* store : {"C:/XboxGames/WindowsApps/Game",
                            "C:/Program Files/ModifiableWindowsApps/Game"}) {
    placed.m_dir = store;
    kit::logLines().clear();
    CHECK(sanity::checkPaths(placed, settings) >= clear + 1);
    CHECK(count("Games installed through the Microsoft Store") == 1);
  }

  // the game and the instance in folders Windows protects
  const QString programs  = known(FOLDERID_ProgramFiles);
  const QString documents = known(FOLDERID_Documents);
  CHECK(!programs.isEmpty() && !documents.isEmpty());
  placed.m_dir = programs + "/Some Game";
  kit::logLines().clear();
  CHECK(sanity::checkPaths(placed, settings) == clear + 1);
  CHECK(count("the game is in Program Files") == 1);
  placed.m_dir = temp + "/game";
  settings.paths().setBase(documents + "/mo2r-no-such-instance");
  kit::logLines().clear();
  CHECK(sanity::checkPaths(placed, settings) == clear + 1);
  // the folders inside the base aren't told one by one
  CHECK(count("the instance base directory is in Documents") +
            count("the instance base directory is in OneDrive") ==
        1);
  CHECK(count("the mods directory") == 0);
  // one of them elsewhere, protected on its own
  settings.paths().setBase(temp + "/instance");
  settings.paths().setDownloads(programs + "/downloads");
  kit::logLines().clear();
  CHECK(sanity::checkPaths(placed, settings) == clear + 1);
  CHECK(count("the downloads directory is in Program Files") == 1);
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("sanitychecks_test");
  g_app = QCoreApplication::applicationDirPath();
  // the folder this test deletes files from must be one made for it
  if (QDir(g_app).dirName() != "sanitychecks") {
    std::printf("run it from a folder named sanitychecks\n");
    return 1;
  }
  Settings settings(kit::scratch("sanity-settings") + "/ModOrganizer.ini", true);

  std::printf("-- environment\n");
  environment();
  std::printf("-- modules\n");
  modules();
  std::printf("-- paths\n");
  paths(settings);
  return kit::finish("sanitychecks_test");
}
