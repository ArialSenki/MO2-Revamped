// MO2 Revamped: tests for nolvus.cpp (not shipped): finding Nolvus instances (the Dashboard's list, a MO2
// ini alone, folders that aren't installed, several roots), the link a Revamped instance keeps, creating
// that instance (profiles copied, ini written, every way it can fail), the archive folders, the checks
// before a program runs (the game, SKSE, the ENB, the profile's settings, the base folder, a Nolvus
// update), the question when something looks wrong and the answer remembered, copying the profiles
// again with the saves kept, and the two dialogs (answered by pressing buttons by their text). The
// Nolvus folder is made here in the temp folder; the global settings are moved there too; the instance
// manager and FluentContentDialog are stand-ins.
// Build and run: coverage.ps1 -Only organizer -OnlyTests nolvus_test
#include "nolvus.h"

#include "fluentdialogs.h"
#include "instancemanager.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingsutilities.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <filesystemutilities.h>
#include <utility.h>

#include <QApplication>
#include <QCryptographicHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <thread>

using namespace MOBase;

void setExceptionHandlers() {}

namespace
{
QString g_root;
QString g_fixtures;
QString g_nolvus;
QString g_portable;

bool g_noName   = false;
bool g_blockIni = false;
std::vector<QString> g_portablePaths;
}  // namespace

// ---- the instance manager: the few functions nolvus.cpp asks of it

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

QString InstanceManager::portableInstancesRootPath() const
{
  return g_portable;
}

QString InstanceManager::makeUniqueName(const QString& instanceName,
                                        const QString& parentDirectory) const
{
  if (g_noName) {
    return {};
  }
  QString name = MOBase::sanitizeFileName(instanceName);
  for (int n = 2; QFileInfo::exists(QDir(parentDirectory).filePath(name)); ++n) {
    name = MOBase::sanitizeFileName(instanceName) + QString(" (%1)").arg(n);
  }
  return name;
}

QString InstanceManager::iniPath(const QString& instanceDir) const
{
  if (g_blockIni) {
    // a folder where the ini should be: writing it fails
    QDir().mkpath(instanceDir + "/ModOrganizer.ini");
  }
  return instanceDir + "/ModOrganizer.ini";
}

std::vector<QString> InstanceManager::portableInstancePaths() const
{
  return g_portablePaths;
}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

// FluentContentDialog, without the Fluent pass (fluentdialogs.cpp isn't built here)
FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  m_text->setWordWrap(true);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool primary)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  if (primary && !m_hasDefault) {
    button->setDefault(true);
    m_hasDefault = true;
  }
  return button;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

namespace
{
using namespace Nolvus;

QString R()
{
  return g_nolvus;
}

QString inst(const QString& name = "Nolvus Awakening")
{
  return R() + "/Instances/" + name;
}

// the Dashboard's list: one installed, one that isn't, one with no name, and an option that isn't the ENB
const char* kXml = R"(<?xml version="1.0" encoding="utf-8"?>
<!-- the Dashboard asks not to change this file -->
<Instances>
  <Instance>
    <Name>Nolvus Awakening</Name>
    <Version>6.0.21</Version>
    <Settings>
      <InstallPath>@ROOT@/Instances/Nolvus Awakening</InstallPath>
      <ArchivePath></ArchivePath>
      <StockGame></StockGame>
      <Variant>Redux</Variant>
    </Settings>
    <Options>
      <Option><Name>Other</Name><Value>x</Value></Option>
      <Option><Name>AlternateENB</Name><Value>CABBAGE</Value></Option>
    </Options>
  </Instance>
  <Instance>
    <Name>Old Install</Name>
    <Settings>
      <InstallPath>@ROOT@/Instances/Old Install</InstallPath>
      <ArchivePath>@G@/old-archive</ArchivePath>
      <StockGame>@G@/old-stock</StockGame>
    </Settings>
  </Instance>
  <Instance>
    <Name>Ghost</Name>
  </Instance>
  <Instance>
    <Version>1</Version>
  </Instance>
</Instances>
)";

void buildNolvus()
{
  QDir(R()).removeRecursively();
  QString xml = QString::fromUtf8(kXml);
  xml.replace("@ROOT@", R());
  xml.replace("@G@", g_root);
  kit::write(R() + "/Instances/InstancesData.xml", xml.toUtf8());

  const QString i = inst();
  kit::write(i + "/MO2/ModOrganizer.ini",
             QString("[General]\ngameName=Skyrim Special Edition\ngame_edition=Steam\n"
                     "selected_profile=@ByteArray(Default)\ngamePath=@ByteArray(%1/STOCK GAME)\n\n"
                     "[Settings]\nlanguage=en\nstyle=Light\ncompact_downloads=true\n"
                     "base_directory=\n\n[customExecutables]\nsize=1\n1\\title=Skyrim\n\n"
                     "[Plugins]\nsome\\key=1\n\n[pluginBlacklist]\n1=Bad\n")
                 .arg(i)
                 .toUtf8());
  kit::write(i + "/MODS/mods/ModA/a.txt", "a");
  kit::write(i + "/MODS/mods/ModB/b.txt", "b");
  QDir().mkpath(i + "/MODS/mods/Sep_separator");
  kit::write(i + "/MODS/profiles/Default/modlist.txt", "+ModA\r\n");
  kit::write(i + "/MODS/profiles/Default/settings.ini", "[General]\nLocalSaves=true\nLocalSettings=true\n");
  kit::write(i + "/MODS/profiles/Default/saves/nolvus.ess", "save");
  kit::write(i + "/MODS/profiles/Other/modlist.txt", "+ModB\r\n");
  QDir().mkpath(R() + "/Instances/ARCHIVE");
  kit::write(i + "/STOCK GAME/skse64_1_5_97.dll", "x");
  QFile::copy(g_fixtures + "/skyrim.exe", i + "/STOCK GAME/SkyrimSE.exe");

  // an install the Dashboard's list doesn't name, with a base folder of its own
  const QString old = inst("Old Install");
  kit::write(old + "/MO2/ModOrganizer.ini",
             QString("[General]\nselected_profile=Plain\n\n[Settings]\nbase_directory=%1/elsewhere\n")
                 .arg(g_root)
                 .toUtf8());
  QDir().mkpath(g_root + "/elsewhere/mods/OneMod");
  // another the list doesn't name, with a bare ini: its stock game is the folder's own
  kit::write(inst("Third Install") + "/MO2/ModOrganizer.ini", "[General]\n");
  // a folder with no MO2 in it
  QDir().mkpath(inst("Empty Folder"));
}

// ---- the folders Nolvus is looked for in

void rootsAndLooks()
{
  // no setting: the Dashboard's own folder
  GlobalSettings::setValue("Nolvus/defaultRoot", QVariant());
  GlobalSettings::setValue("Nolvus/roots", QVariant());
  CHECK(defaultRoot() == "C:/Nolvus");
  GlobalSettings::setValue("Nolvus/defaultRoot", "  " + g_root + "/not-nolvus ");
  CHECK(defaultRoot() == QDir::cleanPath(g_root + "/not-nolvus"));
  GlobalSettings::setValue("Nolvus/defaultRoot", R());
  CHECK(defaultRoot() == QDir::cleanPath(R()));
  CHECK(roots() == QStringList{QDir::cleanPath(R())});

  // added ones: not the default again, not twice, not empty
  addRoot(g_root + "/second");
  addRoot(g_root + "/SECOND");
  addRoot(R());
  addRoot("   ");
  CHECK(roots().size() == 2);
  CHECK(roots()[1] == QDir::cleanPath(g_root + "/second"));
  GlobalSettings::setValue("Nolvus/roots", QStringList{"", g_root + "/second", g_root + "/second", g_root + "/third"});
  CHECK(roots().size() == 3);   // the default, second, third

  // does a folder hold Nolvus
  CHECK(looksLikeRoot(R()));
  CHECK(!looksLikeRoot(g_root + "/nothing-here"));
  QDir().mkpath(g_root + "/other/Instances/X");
  CHECK(!looksLikeRoot(g_root + "/other"));
  kit::write(g_root + "/other/Instances/X/MO2/ModOrganizer.ini", "[General]\n");
  CHECK(looksLikeRoot(g_root + "/other"));
}

// ---- finding instances

void finding()
{
  kit::logHas("", true);
  auto list = findInstances(R());
  CHECK(list.size() == 3);   // Ghost isn't installed, Empty Folder has no MO2
  if (list.size() != 3) {
    return;
  }
  const auto& a = list[0];
  CHECK(a.name == "Nolvus Awakening");
  CHECK(a.version == "6.0.21");
  CHECK(a.variant == "Redux");
  CHECK(a.enb == "CABBAGE");
  CHECK(a.root == QDir::cleanPath(R()));
  CHECK(a.installPath == QDir::cleanPath(inst()));
  CHECK(a.mo2Path == QDir::cleanPath(inst() + "/MO2"));
  CHECK(a.modsPath == QDir::cleanPath(inst() + "/MODS"));   // base_directory is empty in the ini
  CHECK(a.profile == "Default");
  CHECK(a.stockGame == QDir::cleanPath(inst() + "/STOCK GAME"));
  CHECK(a.archivePath == QDir::cleanPath(R() + "/Instances/ARCHIVE"));
  CHECK(a.modCount == 2);   // the separator isn't a mod
  CHECK(a.linkedInstance.isEmpty());

  const auto& b = list[1];
  CHECK(b.name == "Old Install");
  CHECK(b.modsPath == QDir::cleanPath(g_root + "/elsewhere"));
  CHECK(b.modCount == 1);
  CHECK(b.profile == "Plain");
  CHECK(b.stockGame == QDir::cleanPath(g_root + "/old-stock"));   // the Dashboard's list names it
  CHECK(b.archivePath == QDir::cleanPath(g_root + "/old-archive"));
  const auto& c = list[2];
  CHECK(c.name == "Third Install");
  CHECK(c.stockGame == QDir::cleanPath(inst("Third Install") + "/STOCK GAME"));   // no gamePath in its ini
  CHECK(c.modsPath == QDir::cleanPath(inst("Third Install") + "/MODS"));

  // a linked instance
  const QString linked = g_root + "/portable/Linked";
  kit::write(linked + "/ModOrganizer.ini",
             QString("[Nolvus]\ninstallPath=%1\n").arg(inst()).toUtf8());
  kit::write(g_root + "/portable/Other/ModOrganizer.ini", "[Nolvus]\ninstallPath=C:/elsewhere\n");
  kit::write(g_root + "/portable/Plain/ModOrganizer.ini", "[General]\n");
  g_portablePaths = {g_root + "/portable/Other", g_root + "/portable/Plain", linked};
  list            = findInstances(R());
  CHECK(list.size() == 3 && list[0].linkedInstance == linked);
  g_portablePaths.clear();

  // an unreadable Dashboard file: said in the log, and the install is found from its folder
  kit::write(R() + "/Instances/InstancesData.xml", "<Instances><Instance><Name>Half");
  kit::logHas("", true);
  list = findInstances(R());
  CHECK(kit::logHas("can't read"));
  CHECK(list.size() == 3);
  // and no file at all
  QFile::remove(R() + "/Instances/InstancesData.xml");
  list = findInstances(R());
  CHECK(list.size() == 3 && list[0].name == "Nolvus Awakening");
  // a folder that isn't Nolvus
  CHECK(findInstances(g_root + "/nothing-here").empty());
  buildNolvus();

  // every known folder, each install once even when two folders name it; a folder that isn't there is skipped
  GlobalSettings::setValue("Nolvus/roots", QStringList{R() + "/", g_root + "/missing", g_root + "/other"});
  auto all = findInstances();
  CHECK(all.size() == 4);   // three here, one in "other"
  GlobalSettings::setValue("Nolvus/roots", QVariant());
}

// ---- the helpers other code shares

void helpers()
{
  CHECK(cleanPath("  C:\\a\\b\\..\\c  ") == "C:/a/c");
  CHECK(cleanPath("   ").isEmpty());
  CHECK(samePaths("C:/A/b", "c:\\a\\B\\"));
  CHECK(!samePaths("", ""));
  CHECK(!samePaths("C:/a", "C:/b"));
  CHECK(label("", "") == "Nolvus");
  CHECK(label("6.0", "") == "Nolvus 6.0");
  CHECK(label("", "Redux") == QString("Nolvus ") + QChar(0xb7) + " Redux" ||
        label("", "Redux").endsWith("Redux"));
  CHECK(label("6.0", "Redux").contains("6.0") && label("6.0", "Redux").endsWith("Redux"));

  // a value written as a byte array or as text
  QSettings s(g_root + "/helpers.ini", QSettings::IniFormat);
  s.setValue("bytes", QByteArray("text"));
  s.setValue("plain", "words");
  CHECK(iniValue(s, "bytes") == "text");
  CHECK(iniValue(s, "plain") == "words");
  CHECK(iniValue(s, "missing").isEmpty());

  // a group copied
  QSettings from(g_root + "/from.ini", QSettings::IniFormat);
  from.setValue("Plugins/a", 1);
  from.setValue("Plugins/b", 2);
  from.setValue("Other/c", 3);
  QSettings to(g_root + "/to.ini", QSettings::IniFormat);
  copyIniGroup(from, to, "Plugins");
  CHECK(to.value("Plugins/a") == 1 && to.value("Plugins/b") == 2 && !to.contains("Other/c"));

  // what a new instance carries over from Nolvus' MO2: the version and the interface settings, not
  // its folders, theme or log level; what the instance has already stays
  QSettings source(g_root + "/carry-from.ini", QSettings::IniFormat);
  source.setValue("version", "2.5.2");
  source.setValue("Settings/compact_downloads", true);
  source.setValue("Settings/base_directory", "C:/x");
  source.setValue("Settings/STYLE", "Dark");
  source.setValue("Settings/language", "en");
  source.setValue("General/ignored", 1);
  QSettings ini(g_root + "/carry-to.ini", QSettings::IniFormat);
  ini.setValue("Settings/language", "fr");
  writeCarriedSettings(source, ini);
  CHECK(ini.value("version") == "2.5.2");
  CHECK(ini.value("Settings/compact_downloads") == true);
  CHECK(!ini.contains("Settings/base_directory"));
  CHECK(!ini.contains("Settings/STYLE"));
  CHECK(ini.value("Settings/language") == "fr");
  CHECK(!ini.contains("General/ignored"));
  CHECK(ini.value("Settings/revamped_theme_choice_prompt_completed") == true);
  // a source with no version
  QSettings bare(g_root + "/bare.ini", QSettings::IniFormat);
  QSettings out(g_root + "/bare-out.ini", QSettings::IniFormat);
  writeCarriedSettings(bare, out);
  CHECK(!out.contains("version"));
}

// ---- making the linked instance

void creating()
{
  kit::ButtonClicker clicker;
  auto info = findInstances(R())[0];
  g_portable = g_root + "/portable-root";
  QDir().mkpath(g_portable);

  // asked once what it will do
  clicker.answers = {"Make the instance"};
  CHECK(confirmLink(nullptr, info));
  CHECK(!clicker.labelTexts.empty() && clicker.labelTexts.back().contains("Nolvus Awakening"));
  clicker.answers = {"Cancel"};
  CHECK(!confirmLink(nullptr, info));
  clicker.answers = {};
  CHECK(!confirmLink(nullptr, info));

  // the instance
  QString error;
  const QString dir = createLinkedInstance(info, &error);
  CHECK(!dir.isEmpty() && error.isEmpty());
  CHECK(dir == QDir::cleanPath(g_portable + "/Nolvus Awakening"));
  CHECK(QFileInfo(dir + "/profiles/Default/modlist.txt").isFile());
  CHECK(QFileInfo(dir + "/profiles/Default/saves/nolvus.ess").isFile());
  CHECK(QFileInfo(dir + "/downloads").isDir() && QFileInfo(dir + "/webcache").isDir());
  {
    QSettings ini(dir + "/ModOrganizer.ini", QSettings::IniFormat);
    CHECK(ini.value("gameName") == "Skyrim Special Edition");
    CHECK(ini.value("game_edition") == "Steam");
    CHECK(ini.value("first_start") == false);
    CHECK(ini.value("Settings/base_directory") == info.modsPath);
    CHECK(ini.value("Settings/profiles_directory") == dir + "/profiles");
    CHECK(ini.value("Settings/compact_downloads") == true);
    CHECK(!ini.contains("Settings/style"));
    CHECK(ini.value("Nolvus/installPath") == info.installPath);
    CHECK(ini.value("Nolvus/name") == "Nolvus Awakening");
    CHECK(ini.value("Nolvus/enb") == "CABBAGE");
    CHECK(ini.value("customExecutables/size") == 1);
    CHECK(ini.value("Plugins/some/key") == 1);
    CHECK(ini.value("pluginBlacklist/1") == "Bad");
    CHECK(ini.value("selected_profile").toString() == "Default");
  }
  // the link it left
  const auto link = readLink(dir + "/ModOrganizer.ini");
  CHECK(link.valid && link.name == "Nolvus Awakening" && link.version == "6.0.21" && link.variant == "Redux");
  CHECK(link.installPath == info.installPath && link.modsPath == info.modsPath && link.mo2Path == info.mo2Path);
  CHECK(link.stockGame == info.stockGame && link.archivePath == info.archivePath && link.root == info.root);
  CHECK(link.linkedAt.isValid() && link.sourceProfileTime.isValid());
  CHECK(!link.transferred && !link.registerNxm);
  CHECK(isLinked(dir + "/ModOrganizer.ini"));
  CHECK(skipsNxmRegistration(dir + "/ModOrganizer.ini"));
  // nothing under Nolvus changed
  CHECK(QFileInfo(info.mo2Path + "/ModOrganizer.ini").isFile());

  // a second one gets another folder; no error pointer is fine
  const QString second = createLinkedInstance(info, nullptr);
  CHECK(second == QDir::cleanPath(g_portable + "/Nolvus Awakening (2)"));

  // the ini of Nolvus has no game name: the usual one; no profile, no edition
  auto bare = info;
  bare.profile.clear();
  bare.name = "Bare";
  const QString bareIni = bare.mo2Path + "/ModOrganizer.ini";
  const QByteArray keep = kit::read(bareIni);
  kit::write(bareIni, "[General]\n");
  const QString bareDir = createLinkedInstance(bare, &error);
  CHECK(!bareDir.isEmpty());
  {
    QSettings ini(bareDir + "/ModOrganizer.ini", QSettings::IniFormat);
    CHECK(ini.value("gameName") == "Skyrim Special Edition");
    CHECK(!ini.contains("selected_profile"));
    CHECK(!ini.contains("game_edition"));
  }
  kit::write(bareIni, keep);

  // no free name
  g_noName = true;
  CHECK(createLinkedInstance(info, &error).isEmpty());
  CHECK(error.contains("No free folder name"));
  g_noName = false;
  // the instances folder is a file
  const QString saved = g_portable;
  g_portable          = g_root + "/a-file";
  kit::write(g_portable, "x");
  CHECK(createLinkedInstance(info, &error).isEmpty());
  CHECK(error.contains("Can't create"));
  g_portable = saved;
  // Nolvus' profiles aren't there
  auto noProfiles       = info;
  noProfiles.modsPath   = g_root + "/no-mods";
  noProfiles.name       = "NoProfiles";
  CHECK(createLinkedInstance(noProfiles, &error).isEmpty());
  CHECK(error.contains("profiles folder isn't there"));
  CHECK(!QFileInfo::exists(g_portable + "/NoProfiles"));   // what was made is removed
  // the ini can't be written
  g_blockIni = true;
  auto blocked = info;
  blocked.name = "Blocked";
  CHECK(createLinkedInstance(blocked, &error).isEmpty());
  CHECK(error.contains("Can't write"));
  CHECK(!QFileInfo::exists(g_portable + "/Blocked"));
  g_blockIni = false;

  // a link in Nolvus' profiles is left out; a file that can't be copied fails the whole
  QDir().mkpath(g_root + "/link-target");
  {
    QProcess mklink;
    mklink.start("cmd.exe", {"/c", "mklink", "/J", QDir::toNativeSeparators(info.modsPath + "/profiles/Default/linked"),
                             QDir::toNativeSeparators(g_root + "/link-target")});
    mklink.waitForFinished(20000);
  }
  kit::logHas("", true);
  auto withLink = info;
  withLink.name = "WithLink";
  const QString linkDir = createLinkedInstance(withLink, &error);
  CHECK(!linkDir.isEmpty());
  CHECK(kit::logHas("not copying the link"));
  CHECK(!QFileInfo::exists(linkDir + "/profiles/Default/linked"));
  QDir(info.modsPath + "/profiles/Default/linked").removeRecursively();
  QFile::remove(info.modsPath + "/profiles/Default/linked");
  {
    const QString lockedFile = info.modsPath + "/profiles/Other/locked.txt";
    kit::write(lockedFile, "x");
    HANDLE hold = ::CreateFileW(QDir::toNativeSeparators(lockedFile).toStdWString().c_str(), GENERIC_READ, 0,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    auto locked = info;
    locked.name = "Locked";
    CHECK(createLinkedInstance(locked, &error).isEmpty());
    CHECK(error.contains("Can't copy"));
    if (hold != INVALID_HANDLE_VALUE) {
      ::CloseHandle(hold);
    }
    QFile::remove(lockedFile);
  }
  // a folder that can't be made inside the copy: a file where a profile's folder goes is not
  // possible here, so a target under a file stands for it
  QString copyError;
  kit::write(g_root + "/blocker", "x");
  // (copyTree is internal; the failure is the one of the profiles folder given as a file)
  kit::write(g_root + "/fake-mods/profiles", "not a folder");
  auto fileProfiles    = info;
  fileProfiles.modsPath = g_root + "/fake-mods";
  fileProfiles.name     = "FileProfiles";
  CHECK(createLinkedInstance(fileProfiles, &error).isEmpty());
  CHECK(error.contains("profiles folder isn't there"));
}

// ---- the archive folders

void archives()
{
  const QString dir = g_root + "/portable-root/Nolvus Awakening";
  auto sources      = archiveSources(dir + "/ModOrganizer.ini");
  CHECK(sources.size() == 1);   // the Dashboard's archive folder; its download cache isn't there
  CHECK(sources[0].first == QDir::cleanPath(R() + "/Instances/ARCHIVE"));
  CHECK(sources[0].second.contains("Nolvus archives"));

  // and the Dashboard's download cache, when it has files
  QDir().mkpath(R() + "/Cache/Downloads");
  CHECK(archiveSources(dir + "/ModOrganizer.ini").size() == 1);
  kit::write(R() + "/Cache/Downloads/x.7z", "x");
  CHECK(archiveSources(dir + "/ModOrganizer.ini").size() == 2);
  // no archive folder given, no root
  QSettings ini(dir + "/ModOrganizer.ini", QSettings::IniFormat);
  ini.setValue("Nolvus/archivePath", "");
  ini.setValue("Nolvus/root", "");
  ini.sync();
  CHECK(archiveSources(dir + "/ModOrganizer.ini").empty());
  // not a linked instance
  CHECK(archiveSources(g_root + "/nothing.ini").empty());
  CHECK(archiveSources(g_root + "/helpers.ini").empty());
}

// ---- the checks before a program runs

void warnings()
{
  const auto info   = findInstances(R())[0];
  const QString ini = g_root + "/check.ini";
  auto stock        = info.stockGame;

  auto write = [&](const QString& gamePath, const QString& base) {
    kit::write(ini, QString("[General]\ngamePath=@ByteArray(%1)\n\n[Settings]\nbase_directory=@ByteArray(%2)\n")
                        .arg(gamePath, base)
                        .toUtf8());
  };
  auto linkFor = [&] {
    Link l;
    l.valid       = true;
    l.stockGame   = info.stockGame;
    l.modsPath    = info.modsPath;
    l.enb         = "";
    l.name        = info.name;
    return l;
  };
  auto has = [](const QStringList& list, const QString& text) {
    for (const auto& s : list) {
      if (s.contains(text)) {
        return true;
      }
    }
    return false;
  };

  // a link that isn't one
  CHECK(preRunWarnings(Link(), ini, "", "").isEmpty());

  // all as Nolvus left it
  write(stock, info.modsPath);
  auto w = preRunWarnings(linkFor(), ini, info.modsPath + "/profiles/Default", "C:/x/SKSE.exe");
  for (const auto& x : w) {
    std::printf("  warning: %s\n", qPrintable(x));
  }
  CHECK(w.isEmpty());

  // the game is another folder, with no exe in it
  write(g_root + "/other-game", info.modsPath);
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(has(w, "not in the stock game"));
  CHECK(has(w, "SkyrimSE.exe isn't in"));
  // no game path at all: said to differ from the stock game, whose exe is then looked for
  write("", info.modsPath);
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(has(w, "not in the stock game") && !has(w, "SkyrimSE.exe isn't in"));
  // a link with no stock game named, and no game path
  {
    auto l = linkFor();
    l.stockGame.clear();
    w = preRunWarnings(l, ini, "", "");
    CHECK(has(w, "SkyrimSE.exe isn't in"));
  }
  write(stock, info.modsPath);

  // SKSE: none, for another game version, for this one; the version from the file's own resource
  QFile::remove(stock + "/skse64_1_5_97.dll");
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(has(w, "SKSE isn't in the stock game"));
  kit::write(stock + "/skse64_1_6_1170.dll", "x");
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(has(w, "is version 1.5.97.0, but SKSE") || has(w, "version 1.5.97"));
  kit::write(stock + "/skse64_1_5_97.dll", "x");
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(w.isEmpty());
  QFile::remove(stock + "/SkyrimSE.exe");
  QFile::copy(g_fixtures + "/skyrim_fileonly.exe", stock + "/SkyrimSE.exe");
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(w.isEmpty());
  QFile::remove(stock + "/SkyrimSE.exe");
  QFile::copy(g_fixtures + "/tool.exe", stock + "/SkyrimSE.exe");   // no version at all
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(has(w, "but SKSE in the stock game is for"));
  QFile::remove(stock + "/SkyrimSE.exe");
  QFile::copy(g_fixtures + "/skyrim.exe", stock + "/SkyrimSE.exe");

  // the ENB the list was installed with
  auto l = linkFor();
  l.enb  = "CABBAGE";
  w      = preRunWarnings(l, ini, "", "");
  CHECK(has(w, "CABBAGE ENB was chosen"));
  CHECK(has(w, "enbseries.ini") && has(w, "enblocal.ini") && has(w, "enbseries\\") && has(w, "d3d11.dll"));
  kit::write(stock + "/enbseries.ini", "x");
  kit::write(stock + "/enblocal.ini", "x");
  QDir().mkpath(stock + "/enbseries");
  kit::write(stock + "/dxgi.dll", "x");
  w = preRunWarnings(l, ini, "", "");
  CHECK(!has(w, "ENB"));
  for (const char* none : {"NONE", "none", "False", "  ", ""}) {
    l.enb = none;
    QFile::remove(stock + "/enbseries.ini");
    CHECK(!has(preRunWarnings(l, ini, "", ""), "ENB"));
    kit::write(stock + "/enbseries.ini", "x");
  }

  // the settings Nolvus sets on its profile
  const QString profile = g_root + "/profile-check";
  kit::write(profile + "/settings.ini",
             "[General]\nLocalSaves=false\nLocalSettings=false\nAutomaticArchiveInvalidation=true\n");
  w = preRunWarnings(linkFor(), ini, profile, "");
  CHECK(has(w, "own saves") && has(w, "own game INI files") && has(w, "archive invalidation"));
  kit::write(profile + "/settings.ini", "[General]\nLocalSaves=true\n");
  CHECK(preRunWarnings(linkFor(), ini, profile, "").isEmpty());

  // the base folder
  write(stock, g_root + "/another-base");
  w = preRunWarnings(linkFor(), ini, "", "");
  CHECK(has(w, "The base directory is"));
  write(stock, info.modsPath);

  // the game started without SKSE
  CHECK(has(preRunWarnings(linkFor(), ini, "", "C:/g/SkyrimSE.exe"), "starts the game without SKSE"));
  CHECK(has(preRunWarnings(linkFor(), ini, "", "C:/g/skyrimselauncher.EXE"), "starts the game without SKSE"));

  // a Nolvus update changed the profiles after they were copied
  auto updated              = linkFor();
  updated.sourceProfileTime = QDateTime::currentDateTime().addDays(-3);
  w                         = preRunWarnings(updated, ini, "", "");
  CHECK(has(w, "Nolvus' profiles changed on"));
  updated.transferred = true;   // a transferred instance has its own
  CHECK(!has(preRunWarnings(updated, ini, "", ""), "profiles changed"));
  updated.transferred       = false;
  updated.sourceProfileTime = QDateTime();   // never recorded
  CHECK(!has(preRunWarnings(updated, ini, "", ""), "profiles changed"));
  updated.sourceProfileTime = QDateTime::currentDateTime().addDays(3);   // newer than anything in Nolvus
  CHECK(!has(preRunWarnings(updated, ini, "", ""), "profiles changed"));
  updated.modsPath = g_root + "/no-such-mods";   // nothing to compare with
  updated.sourceProfileTime = QDateTime::currentDateTime().addDays(-3);
  CHECK(!has(preRunWarnings(updated, ini, "", ""), "profiles changed"));
}

// ---- asking before a program runs

void asking()
{
  kit::ButtonClicker clicker;
  const QString dir = g_root + "/portable-root/Nolvus Awakening";
  const QString ini = dir + "/ModOrganizer.ini";
  const QString profileDir = dir + "/profiles/Default";
  // put the instance back as it was made
  QSettings s(ini, QSettings::IniFormat);
  s.setValue("Nolvus/archivePath", R() + "/Instances/ARCHIVE");
  s.setValue("Nolvus/root", R());
  s.sync();
  const QString game = inst() + "/STOCK GAME";
  QFile::remove(game + "/enbseries.ini");
  QFile::remove(game + "/enblocal.ini");
  QFile::remove(game + "/dxgi.dll");
  QDir(game + "/enbseries").removeRecursively();

  // not a Nolvus instance, or nothing wrong: no question
  CHECK(confirmLaunch(nullptr, g_root + "/nothing.ini", profileDir, "C:/x/a.exe"));
  QSettings tuned(ini, QSettings::IniFormat);
  tuned.setValue("Nolvus/enb", "");
  tuned.sync();
  CHECK(confirmLaunch(nullptr, ini, profileDir, "C:/x/SKSE.exe"));
  CHECK(clicker.titles.empty());

  // the game started without SKSE: the question; cancel, run, run and don't ask again
  clicker.answers = {"Cancel"};
  kit::logHas("", true);
  CHECK(!confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSE.exe"));
  CHECK(kit::logHas("Nolvus check:"));
  CHECK(!clicker.titles.empty() && clicker.titles.back() == "Nolvus checks");
  CHECK(clicker.labelTexts.back().contains("starts the game without SKSE"));
  clicker.answers = {"Run anyway"};
  CHECK(confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSE.exe"));
  const auto asked = clicker.titles.size();
  clicker.answers  = {"Run anyway"};
  clicker.tick     = "Don't show these again";
  CHECK(confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSE.exe"));
  clicker.tick.clear();
  CHECK(clicker.titles.size() == asked + 1);
  // the same warnings again: not asked
  CHECK(confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSE.exe"));
  CHECK(clicker.titles.size() == asked + 1);
  // other warnings: asked again
  clicker.answers = {"Cancel"};
  CHECK(!confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSELauncher.exe"));
  CHECK(clicker.titles.size() == asked + 2);
  // a dialog closed with the cross
  clicker.answers = {};
  CHECK(!confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSELauncher.exe"));
}

// ---- runs arriving while the question is open (forwarded to an open MO2)

void askingAgain()
{
  const QString dir = g_root + "/portable-root/Nolvus Awakening";
  const QString ini = dir + "/ModOrganizer.ini";
  const QString profileDir = dir + "/profiles/Default";
  const auto checksWindows = [] {
    int n = 0;
    for (QWidget* w : QApplication::topLevelWidgets()) {
      n += w->isVisible() && w->objectName() == "NolvusChecksDialog" ? 1 : 0;
    }
    return n;
  };

  // asking() left the warnings of SkyrimSE.exe dismissed for good, not these
  const QString launcher = "C:/x/SkyrimSELauncher.exe";

  for (const char* answer : {"Cancel", "Run anyway"}) {
    int nested = 0, windows = 0;
    bool started = false;
    kit::logHas("", true);
    QTimer::singleShot(0, [&] {
      // if a second window opens, close it so the test ends and fails
      QTimer closer;
      QObject::connect(&closer, &QTimer::timeout, [&] {
        if (checksWindows() > 1) {
          windows = checksWindows();
          qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject();
        }
      });
      closer.start(50);
      for (int i = 0; i < 2; ++i) {
        started |= confirmLaunch(nullptr, ini, profileDir, launcher);
        ++nested;
      }
      // a run that needs no question isn't held back
      CHECK(confirmLaunch(nullptr, ini, profileDir, "C:/x/SkyrimSE.exe"));
      closer.stop();
      windows = std::max(windows, checksWindows());
      for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w->isVisible() && w->objectName() == "NolvusChecksDialog") {
          for (auto* b : w->findChildren<QPushButton*>()) {
            if (b->text() == answer) {
              b->click();
              return;
            }
          }
        }
      }
    });
    const bool first = confirmLaunch(nullptr, ini, profileDir, launcher);
    CHECK(first == (QString(answer) == "Run anyway"));
    CHECK(nested == 2);
    CHECK(!started);
    CHECK(windows == 1);
    CHECK(kit::logHas("still wait for an answer"));
  }

  // answered: the next run asks again
  kit::ButtonClicker clicker;
  clicker.answers = {"Run anyway"};
  CHECK(confirmLaunch(nullptr, ini, profileDir, launcher));
  CHECK(clicker.titles.size() == 1);
}

// ---- copying Nolvus' profiles again

void refreshing()
{
  const QString dir = g_root + "/portable-root/Nolvus Awakening";
  const QString ini = dir + "/ModOrganizer.ini";
  const auto info   = findInstances(R())[0];
  QString error;

  CHECK(!refreshProfiles(g_root + "/nothing.ini", &error));
  CHECK(error.contains("isn't linked"));
  CHECK(!refreshProfiles(g_root + "/nothing.ini", nullptr));

  // the user's own saves in the copy; Nolvus changed a profile
  kit::write(dir + "/profiles/Default/saves/mine.ess", "mine");
  kit::write(dir + "/profiles/Default/own.txt", "own");
  kit::write(info.modsPath + "/profiles/Default/modlist.txt", "+ModA\r\n+ModB\r\n");
  kit::write(info.modsPath + "/profiles/New/modlist.txt", "+ModA\r\n");
  CHECK(refreshProfiles(ini, &error));
  CHECK(QString::fromUtf8(kit::read(dir + "/profiles/Default/modlist.txt")).contains("ModB"));
  CHECK(QFileInfo(dir + "/profiles/New/modlist.txt").isFile());
  CHECK(!QFileInfo::exists(dir + "/profiles/Default/own.txt"));
  CHECK(QFileInfo(dir + "/profiles/Default/saves/mine.ess").isFile());      // the saves made here stay in use
  CHECK(QFileInfo(dir + "/profiles/Default/saves (Nolvus)/nolvus.ess").isFile());   // Nolvus' own beside them
  CHECK(!QDir(dir).entryList({"profiles-backup-*"}, QDir::Dirs).isEmpty());
  CHECK(readLink(ini).sourceProfileTime.isValid());

  // a second copy in the same moment gets a backup name of its own
  CHECK(refreshProfiles(ini, &error));
  CHECK(QDir(dir).entryList({"profiles-backup-*"}, QDir::Dirs).size() == 2);

  // a profile that has no saves folder in either; and none in the copy
  QDir(dir + "/profiles/New").removeRecursively();
  CHECK(refreshProfiles(ini, &error));

  // Nolvus' profile already has a folder for the saves of Nolvus' own: the saves made here can't be
  // put back (said in the log) and stay in the previous copy
  kit::write(info.modsPath + "/profiles/Default/saves (Nolvus)/x.ess", "x");
  kit::logHas("", true);
  CHECK(refreshProfiles(ini, &error));
  CHECK(kit::logHas("stayed in"));
  QDir(info.modsPath + "/profiles/Default/saves (Nolvus)").removeRecursively();

  // the folder for the profiles can't be made (it is under a file): nothing is copied, and the
  // copy that was moved aside can't be put back, which the error says
  kit::write(g_root + "/a-file-for-profiles", "x");
  {
    QSettings broken(ini, QSettings::IniFormat);
    broken.setValue("Settings/profiles_directory", g_root + "/a-file-for-profiles/sub");
    broken.sync();
  }
  CHECK(!refreshProfiles(ini, &error));
  CHECK(error.contains("Can't create"));
  CHECK(error.contains("Your profiles are in"));
  {
    QSettings broken(ini, QSettings::IniFormat);
    broken.setValue("Settings/profiles_directory", dir + "/profiles");
    broken.sync();
  }
  CHECK(refreshProfiles(ini, &error));

  // the profiles folder is named in the ini, or isn't
  QSettings s(ini, QSettings::IniFormat);
  s.setValue("Settings/profiles_directory", g_root + "/custom-profiles");
  s.sync();
  CHECK(refreshProfiles(ini, &error));
  CHECK(QFileInfo(g_root + "/custom-profiles/Default/modlist.txt").isFile());
  s.setValue("Settings/profiles_directory", "");
  s.sync();
  CHECK(refreshProfiles(ini, &error));

  // a file of the copy is open: it can't be moved aside
  {
    const QString open = dir + "/profiles/Default/open.txt";
    kit::write(open, "x");
    HANDLE hold = ::CreateFileW(QDir::toNativeSeparators(open).toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(!refreshProfiles(ini, &error));
    CHECK(error.contains("Can't move"));
    if (hold != INVALID_HANDLE_VALUE) {
      ::CloseHandle(hold);
    }
    QFile::remove(open);
  }

  // Nolvus' profiles are gone: the copy is put back as it was
  QDir().rename(info.modsPath + "/profiles", info.modsPath + "/profiles-away");
  kit::write(dir + "/profiles/Default/kept.txt", "kept");
  CHECK(!refreshProfiles(ini, &error));
  CHECK(error.contains("profiles folder isn't there"));
  CHECK(QFileInfo(dir + "/profiles/Default/kept.txt").isFile());
  QDir().rename(info.modsPath + "/profiles-away", info.modsPath + "/profiles");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("nolvus_test");
  g_root = kit::scratch("nolvus");
  for (int i = 1; i + 2 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      g_fixtures = QString::fromLocal8Bit(argv[i + 2]);
    }
  }
  if (!QFileInfo::exists(g_fixtures + "/skyrim.exe")) {
    std::printf("skyrim.exe not found in %s\n", qPrintable(g_fixtures));
    return 2;
  }
  g_nolvus = g_root + "/Nolvus";
  // a portable folder keeps the global settings in it, so a run starts with none
  kit::write(g_root + "/appdir/portable.txt", "x");
  GlobalSettings::setApplicationDirectory(g_root + "/appdir");
  buildNolvus();

  std::printf("-- rootsAndLooks\n");
  rootsAndLooks();
  std::printf("-- finding\n");
  finding();
  std::printf("-- helpers\n");
  helpers();
  std::printf("-- creating\n");
  creating();
  std::printf("-- archives\n");
  archives();
  std::printf("-- warnings\n");
  warnings();
  std::printf("-- asking\n");
  asking();
  askingAgain();
  std::printf("-- refreshing\n");
  refreshing();
  return kit::finish("nolvus_test");
}
