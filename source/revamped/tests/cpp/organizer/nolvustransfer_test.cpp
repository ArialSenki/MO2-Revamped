// MO2 Revamped: tests for nolvustransfer.cpp (not shipped): turning a Nolvus install into a normal
// instance by moving, copying or keeping its folders in place (and for a linked instance), with
// the archives left, moved or copied; the sizes it measures, the checks before anything is done,
// every way a transfer fails and is put back (a link, a locked file, no room, a folder that can't be
// read, a cancel, an ini that can't be written), the record it keeps, undoing a finished or an
// interrupted transfer (and what an undo refuses to touch), the record after a rename, and the
// wizard (a stand-in for FluentContentDialog, driven by a timer). The Nolvus folders are made here
// in the temp folder, the program's own folder is a folder there too
// (InstanceManager::setApplicationDirectory), the real instancemanager.cpp and nolvus.cpp run.
// Build and run: coverage.ps1 -Only organizer -OnlyTests nolvustransfer_test
#include "nolvustransfer.h"

#include "../fault_seam.h"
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
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <winioctl.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

using namespace MOBase;
using namespace Nolvus;

void setExceptionHandlers() {}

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

namespace Nolvus
{
// not in nolvustransfer.h
QString badDataFolder(const TransferSource& source, const QString& data);
}  // namespace Nolvus

namespace
{
QString g_root;
QString g_app;
int g_count = 0;

bool has(const std::string& text)
{
  return kit::logHas(text, false);
}

QString clean(const QString& p)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(p));
}

bool exists(const QString& p)
{
  return QFileInfo::exists(p);
}

// a folder that was removed may still show for a moment while a virus scanner holds it
bool goneSoon(const QString& p)
{
  for (int i = 0; i < 60 && QFileInfo::exists(p); ++i) {
    QThread::msleep(50);
  }
  return !QFileInfo::exists(p);
}

// ---- a Nolvus install made in the temp folder

struct Fx
{
  QString base, root, inst, mods, overwrite, profiles, stock, tools, archives, mo2;
  InstanceInfo info;
  QString archiveA;  // the archive ModA says it was installed from
};

const char* kXml = R"(<?xml version="1.0" encoding="utf-8"?>
<Instances>
  <Instance>
    <Name>Other Install</Name>
    <Settings>
      <InstallPath>@O@</InstallPath>
    </Settings>
  </Instance>
  <Instance>
    <Name>Nolvus Awakening</Name>
    <Version>6.0.21</Version>
    <Settings>
      <InstallPath>@I@</InstallPath>
      <ArchivePath>@A@</ArchivePath>
      <StockGame></StockGame>
      <Variant>Redux</Variant>
    </Settings>
    <Options>
      <Option><Name>AlternateENB</Name><Value>CABBAGE</Value></Option>
    </Options>
  </Instance>
</Instances>
)";

// the pieces a scenario can leave out
struct Parts
{
  bool archives = true;
  bool profiles = true;
  bool tools    = true;
  bool stock    = true;
  bool overwrite = true;
};

Fx build(const Parts& parts = {})
{
  Fx f;
  f.base = g_root + "/s" + QString::number(++g_count);
  QDir(f.base).removeRecursively();
  f.root      = f.base + "/Nolvus";
  f.inst      = f.root + "/Instances/Nolvus Awakening";
  f.mods      = f.inst + "/MODS/mods";
  f.overwrite = f.inst + "/MODS/overwrite";
  f.profiles  = f.inst + "/MODS/profiles";
  f.stock     = f.inst + "/STOCK GAME";
  f.tools     = f.inst + "/TOOLS";
  f.archives  = f.root + "/Instances/ARCHIVE";
  f.mo2       = f.inst + "/MO2";
  f.archiveA  = f.archives + "/NiceMod-1234-1-2-3-1700000000.7z";

  QString xml = QString::fromUtf8(kXml);
  xml.replace("@I@", f.inst);
  xml.replace("@O@", f.root + "/Instances/Other Install");
  kit::write(f.root + "/Instances/Other Install/MO2/ModOrganizer.ini", "[General]\n");
  xml.replace("@A@", parts.archives ? f.archives : QString());
  kit::write(f.root + "/Instances/InstancesData.xml", xml.toUtf8());
  kit::write(f.mo2 + "/ModOrganizer.ini",
             QString("[General]\ngameName=Skyrim Special Edition\ngame_edition=Steam\n"
                     "selected_profile=@ByteArray(Default)\n\n"
                     "[Settings]\nlanguage=en\nstyle=Light\ncompact_downloads=true\nbase_directory=\n\n"
                     "[customExecutables]\nsize=2\n1\\title=Skyrim\n1\\binary=%1/SkyrimSE.exe\n"
                     "2\\title=Tool\n2\\binary=%2/tool.exe\n\n"
                     "[Plugins]\nsome\\key=%3/x\nsized=@Size(3 4)\n\n[pluginBlacklist]\n1=Bad\n")
                 .arg(f.stock, f.tools, f.mods)
                 .toUtf8());
  kit::write(f.mods + "/ModA/a.txt", "aaaa");
  kit::write(f.mods + "/ModA/sub/deep.txt", "deep");
  kit::write(f.mods + "/ModA/meta.ini",
             QString("[General]\ninstallationFile=%1\n").arg(f.archiveA).toUtf8());
  kit::write(f.mods + "/ModB/b.txt", "bb");
  kit::write(f.mods + "/ModB/meta.ini", "[General]\ninstallationFile=C:/somewhere/else.7z\n");
  kit::write(f.mods + "/ModC/c.txt", "c");
  QDir().mkpath(f.mods + "/Sep_separator");
  if (parts.overwrite) {
    kit::write(f.overwrite + "/ow.txt", "ow");
  }
  if (parts.profiles) {
    kit::write(f.profiles + "/Default/modlist.txt", "+ModA\r\n");
    kit::write(f.profiles + "/Default/saves/a.ess", "save-a");
    kit::write(f.profiles + "/Other/modlist.txt", "+ModB\r\n");
    kit::write(f.profiles + "/Other/saves/b.ess", "save-b");
    kit::write(f.profiles + "/Other/plugins.txt", "x.esp\r\n");
  }
  if (parts.stock) {
    kit::write(f.stock + "/SkyrimSE.exe", "exe");
    kit::write(f.stock + "/Data/x.esm", "esm");
  }
  if (parts.tools) {
    kit::write(f.tools + "/tool.exe", "tool");
  }
  if (parts.archives) {
    kit::write(f.archiveA, "archive-one");
    kit::write(f.archiveA + ".meta", "[General]\nmodID=1\n");
    kit::write(f.archives + "/sub/NiceMod-1234-1-2-3-1700000000.7z", "archive-dup");
    kit::write(f.archives + "/Plain Archive.zip", "plain");
  }

  GlobalSettings::setValue("Nolvus/defaultRoot", f.root);
  GlobalSettings::setValue("Nolvus/roots", QVariant());
  for (const auto& i : findInstances(f.root)) {
    if (i.name == "Nolvus Awakening") {
      f.info = i;
    }
  }
  CHECK(f.info.name == "Nolvus Awakening");
  QDir(g_app + "/PortableInstances").removeRecursively();
  return f;
}

TransferSource source(const Fx& f, const QString& linked = {})
{
  TransferSource s;
  s.info           = f.info;
  s.linkedInstance = linked;
  return s;
}

struct Result
{
  bool failed = false;
  QString error, dir, step;
  std::uint64_t done = 0, total = 0;
};

Result run(const TransferSource& s, const TransferOptions& o,
           const std::function<void(TransferProgress&)>& watcher = nullptr)
{
  TransferProgress p;
  std::atomic_bool stop{false};
  std::thread watch;
  if (watcher) {
    watch = std::thread([&] {
      watcher(p);
    });
  }
  runTransfer(s, o, p);
  stop = true;
  if (watch.joinable()) {
    watch.join();
  }
  Result r;
  r.failed = p.failed;
  CHECK(p.finished);
  std::scoped_lock lock(p.mutex);
  r.error = p.error;
  r.dir   = p.instanceDir;
  r.step  = p.step;
  r.done  = p.done;
  r.total = p.total;
  return r;
}

TransferOptions opts(TransferOptions::Mode mode, TransferOptions::Archives archives =
                                                      TransferOptions::Archives::Leave,
                     bool keepSaves = true)
{
  TransferOptions o;
  o.mode     = mode;
  o.archives = archives;
  o.keepSaves = keepSaves;
  return o;
}

using Mode     = TransferOptions::Mode;
using Archives = TransferOptions::Archives;

QString instDir(const Fx& f)
{
  return clean(InstanceManager::singleton().portableInstancesRootPath() + "/" + f.info.name);
}

QString iniOf(const QString& dir)
{
  return dir + "/ModOrganizer.ini";
}

QStringList manifestOps(const QString& dir, const QString& file = "nolvus-transfer.jsonl")
{
  QStringList ops;
  QFile f(dir + "/" + file);
  if (f.open(QIODevice::ReadOnly)) {
    while (!f.atEnd()) {
      ops << QJsonDocument::fromJson(f.readLine().trimmed()).object().value("op").toString();
    }
  }
  return ops;
}

// a file nobody else may open
HANDLE lockFile(const QString& path)
{
  return ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ, 0,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void unlock(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    ::CloseHandle(h);
  }
}

// a file as big as a disk, without taking room
void makeSparse(const QString& path, qint64 size)
{
  QDir().mkpath(QFileInfo(path).path());
  HANDLE h = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                           GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD bytes = 0;
  ::DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &bytes, nullptr);
  LARGE_INTEGER li;
  li.QuadPart = size;
  ::SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
  ::SetEndOfFile(h);
  ::CloseHandle(h);
}

bool makeJunction(const QString& link, const QString& target)
{
  QProcess p;
  p.start("cmd.exe", {"/c", "mklink", "/J", QDir::toNativeSeparators(link),
                      QDir::toNativeSeparators(target)});
  p.waitForFinished(20000);
  return p.exitCode() == 0 && QFileInfo(link).isDir();
}

// ---- helpers

void helpers()
{
  std::printf("-- helpers\n");
  const Fx f = build();

  // the folder a new instance gets, a free name each time; the linked one is its own
  const QString d = transferInstanceDir(source(f));
  CHECK(d == instDir(f));
  QDir().mkpath(d);
  CHECK(transferInstanceDir(source(f)) == d + " (2)");
  CHECK(transferInstanceDir(source(f, g_root + "\\linked\\One")) == clean(g_root + "/linked/One"));
  QDir(d).removeRecursively();

  // volumes: the same, the target not made yet, another drive, nothing
  CHECK(sameVolume(f.base, f.base + "/not/made/yet"));
  CHECK(!sameVolume(f.base, QString()));
  CHECK(!sameVolume(QString(), f.base));
  const QString other = [&] {
    for (const QFileInfo& drive : QDir::drives()) {
      if (!f.base.startsWith(drive.path().left(2), Qt::CaseInsensitive) &&
          drive.path().left(2) != "A:" && drive.path().left(2) != "B:" && QDir(drive.path()).exists()) {
        return drive.path().left(2);
      }
    }
    return QString();
  }();
  if (!other.isEmpty()) {
    CHECK(!sameVolume(f.base, other + "/not/made/yet"));
  }
  CHECK(freeSpace(f.base) > 0);
  CHECK(freeSpace(f.base + "/not/made/yet") > 0);
  freeSpace("Q:/does/not/exist");  // no such drive: nothing to ask

  // the sizes of what a transfer takes
  std::atomic_bool cancel{false};
  const TransferSizes s = measureTransfer(source(f), cancel);
  CHECK(s.mods > 20);
  CHECK(s.overwrite == 2);
  CHECK(s.profiles > 0 && s.saves == 6 + 6);
  CHECK(s.stockGame == 3 + 3);
  CHECK(s.tools == 4);
  CHECK(s.archives > 0);
  CHECK(s.files > 0);
  // a linked instance keeps its profiles: none are measured
  const TransferSizes l = measureTransfer(source(f, g_root + "/anything"), cancel);
  CHECK(l.profiles == 0 && l.saves == 0 && l.mods == s.mods);
  // cancelled at once
  cancel = true;
  const TransferSizes c = measureTransfer(source(f), cancel);
  CHECK(c.mods == 0 && c.files == 0);
  // an install that lacks most of it
  const Fx bare = build({false, false, false, false, false});
  std::atomic_bool none{false};
  const TransferSizes b = measureTransfer(source(bare), none);
  CHECK(b.overwrite == 0 && b.profiles == 0 && b.stockGame == 0 && b.tools == 0 && b.archives == 0);
}

void dataFolders()
{
  std::printf("-- badDataFolder\n");
  const Fx f = build();
  const auto s = source(f);
  auto& m      = InstanceManager::singleton();

  CHECK(!badDataFolder(s, QString()).isEmpty());
  CHECK(!badDataFolder(s, "relative/path").isEmpty());
  CHECK(badDataFolder(s, g_root + "/fine/data").isEmpty());
  // inside Nolvus' folders, or the install itself
  CHECK(badDataFolder(s, f.inst + "/MODS/new").contains("can't be inside"));
  CHECK(badDataFolder(s, f.stock).contains("can't be inside"));
  CHECK(badDataFolder(s, f.archives + "/x").contains("can't be inside"));
  CHECK(badDataFolder(s, f.root).contains("can't be inside"));
  // a drive, and the user's own folder or one around it: an undo wouldn't take them
  CHECK(badDataFolder(s, f.base.left(3)).contains("full path"));
  CHECK(badDataFolder(s, QDir::homePath()).contains("full path"));
  CHECK(badDataFolder(s, QFileInfo(QDir::homePath()).path()).contains("full path"));
  // inside the program's own folder, except where instances belong
  const QString program = QCoreApplication::applicationDirPath();
  CHECK(badDataFolder(s, program + "/data").contains("can't be inside"));
  m.setApplicationDirectory(program);
  CHECK(badDataFolder(s, program + "/PortableInstances/Mine").isEmpty());
  CHECK(!badDataFolder(s, program + "/PortableInstances").isEmpty());
  CHECK(!badDataFolder(s, program + "/Other").isEmpty());
  m.setApplicationDirectory(g_app);
  // an install with no stock game or archives named: nothing to be inside
  TransferSource bare = s;
  bare.info.stockGame.clear();
  bare.info.archivePath.clear();
  CHECK(badDataFolder(bare, g_root + "/fine/data").isEmpty());
}

// ---- a transfer that works

void checkTreeCopied(const Fx& f, const QString& data, bool saves)
{
  CHECK(exists(data + "/mods/ModA/a.txt") && exists(data + "/mods/ModA/sub/deep.txt"));
  CHECK(exists(data + "/mods/ModC/c.txt"));
  CHECK(exists(data + "/overwrite/ow.txt"));
  CHECK(exists(data + "/Stock Game/SkyrimSE.exe") && exists(data + "/Stock Game/Data/x.esm"));
  CHECK(exists(data + "/Tools/tool.exe"));
  CHECK(exists(data + "/profiles/Default/modlist.txt"));
  CHECK(exists(data + "/profiles/Other/plugins.txt"));
  CHECK(exists(data + "/profiles/Default/saves/a.ess") == saves);
  CHECK(exists(data + "/profiles/Other/saves/b.ess") == saves);
  (void)f;
}

void copying()
{
  std::printf("-- copy\n");
  {
    // copy, the archives left, the saves brought
    const Fx f = build();
    TransferOptions o = opts(Mode::Copy);
    o.registerNxm     = true;
    const Result r    = run(source(f), o);
    CHECK(!r.failed);
    const QString dir = instDir(f);
    CHECK(r.dir == dir);
    checkTreeCopied(f, dir, true);
    // Nolvus is as it was
    CHECK(exists(f.mods + "/ModA/a.txt") && exists(f.profiles + "/Default/saves/a.ess"));
    CHECK(exists(dir + "/webcache") && exists(dir + "/downloads"));
    CHECK(manifestOps(dir).contains("finished"));
    CHECK(manifestOps(dir).first() == "begin");

    QSettings ini(iniOf(dir), QSettings::IniFormat);
    CHECK(ini.value("gameName").toString() == "Skyrim Special Edition");
    CHECK(ini.value("game_edition").toString() == "Steam");
    CHECK(ini.value("selected_profile").toByteArray() == "Default");
    CHECK(ini.value("first_start").toBool() == false);
    CHECK(clean(QString::fromUtf8(ini.value("gamePath").toByteArray())) == clean(dir + "/Stock Game"));
    CHECK(clean(ini.value("Settings/base_directory").toString()) == clean(dir));
    CHECK(clean(ini.value("Settings/download_directory").toString()) == clean(dir + "/downloads"));
    CHECK(clean(ini.value("Settings/cache_directory").toString()) == clean(dir + "/webcache"));
    CHECK(ini.value("Settings/compact_downloads").toBool());
    CHECK(ini.value("Settings/revamped_theme_choice_prompt_completed").toBool());
    // the programs follow the folders
    CHECK(clean(ini.value("customExecutables/1/binary").toString()) == clean(dir + "/Stock Game/SkyrimSE.exe"));
    CHECK(clean(ini.value("customExecutables/2/binary").toString()) == clean(dir + "/Tools/tool.exe"));
    CHECK(clean(ini.value("Plugins/some/key").toString()) == clean(dir + "/mods/x"));
    CHECK(ini.value("pluginBlacklist/1").toString() == "Bad");
    CHECK(ini.value("Plugins/sized").toSize() == QSize(3, 4));  // a value that isn't text is carried as it is
    CHECK(ini.value("Nolvus/transferred").toBool());
    CHECK(ini.value("Nolvus/transferMode").toString() == "copy");
    CHECK(ini.value("Nolvus/registerNxm").toBool());
    CHECK(ini.value("Nolvus/name").toString() == "Nolvus Awakening");
    CHECK(ini.value("Nolvus/variant").toString() == "Redux");
    CHECK(ini.value("Nolvus/archivePath").toString() == f.info.archivePath);  // left: kept read-only
    CHECK(!canUndoTransfer(dir));
    CHECK(readLink(iniOf(dir)).transferred);
    CHECK(interruptedTransfers().empty());
    // a second transfer of the same install makes another instance
    const Result again = run(source(f), opts(Mode::Copy));
    CHECK(!again.failed && again.dir == dir + " (2)");
  }
  {
    // copy, the saves left behind, and into a data folder of its own
    const Fx f = build();
    TransferOptions o = opts(Mode::Copy, Archives::Leave, false);
    o.dataDir         = g_root + "/data-" + QString::number(g_count);
    const Result r    = run(source(f), o);
    CHECK(!r.failed);
    checkTreeCopied(f, o.dataDir, false);
    QSettings ini(iniOf(instDir(f)), QSettings::IniFormat);
    CHECK(clean(ini.value("Settings/base_directory").toString()) == clean(o.dataDir));
    CHECK(clean(QString::fromUtf8(ini.value("gamePath").toByteArray())) == clean(o.dataDir + "/Stock Game"));
    CHECK(!ini.value("Nolvus/registerNxm").toBool());
  }
  {
    // copy, the archives copied: as the downloads, with a .meta of their own
    const Fx f = build();
    const Result r = run(source(f), opts(Mode::Copy, Archives::Copy));
    CHECK(!r.failed);
    const QString dir = instDir(f);
    const QString dl  = dir + "/downloads";
    checkTreeCopied(f, dir, true);
    const QStringList names = QDir(dl).entryList(QDir::Files, QDir::Name);
    CHECK(names.size() == 6);  // three archives and their .meta
    CHECK(names.contains("Plain Archive.zip") && names.contains("Plain Archive.zip.meta"));
    int nice = 0;
    for (const QString& n : names) {
      if (n.startsWith("NiceMod-1234-1-2-3-1700000000") && !n.endsWith(".meta")) {
        ++nice;
      }
    }
    CHECK(nice == 2);
    CHECK(names.contains("NiceMod-1234-1-2-3-1700000000 (2).7z"));
    // the Nolvus .meta isn't copied; the new ones say what the archive is
    QSettings plain(dl + "/Plain Archive.zip.meta", QSettings::IniFormat);
    CHECK(plain.value("name").toString() == "Plain Archive");
    CHECK(plain.value("modID").toInt() == 0);
    CHECK(!plain.contains("version"));
    CHECK(plain.value("sourceList").toString() == "Nolvus Awakening");
    CHECK(plain.value("repository").toString() == "Nexus");
    QSettings nexus(dl + "/NiceMod-1234-1-2-3-1700000000.7z.meta", QSettings::IniFormat);
    QSettings nexus2(dl + "/NiceMod-1234-1-2-3-1700000000 (2).7z.meta", QSettings::IniFormat);
    CHECK(nexus.value("modID").toInt() == 1234 || nexus2.value("modID").toInt() == 1234);
    CHECK(nexus.value("version").toString() == "1.2.3" || nexus2.value("version").toString() == "1.2.3");
    // the mod that came from it is marked installed; its own meta.ini stays as it is (copied archives)
    CHECK(nexus.value("installed").toBool() != nexus2.value("installed").toBool());
    QSettings meta(dir + "/mods/ModA/meta.ini", QSettings::IniFormat);
    CHECK(meta.value("installationFile").toString() == f.archiveA);
    QSettings ini(iniOf(dir), QSettings::IniFormat);
    CHECK(ini.value("Nolvus/archivePath").toString().isEmpty());
    CHECK(exists(f.archiveA));
  }
  {
    // an install with only some of the folders
    const Fx f = build({false, false, false, false, false});
    const Result r = run(source(f), opts(Mode::Copy));
    CHECK(!r.failed);
    CHECK(exists(instDir(f) + "/mods/ModA/a.txt"));
    CHECK(!exists(instDir(f) + "/profiles") && !exists(instDir(f) + "/Stock Game"));
  }
}

void moving()
{
  std::printf("-- move\n");
  {
    // move, the archives moved: the folders are renamed, the mods' records say where the archive is now
    const Fx f = build();
    const Result r = run(source(f), opts(Mode::Move, Archives::Move, false));
    CHECK(!r.failed);
    const QString dir = instDir(f);
    CHECK(!exists(f.mods) && !exists(f.overwrite) && !exists(f.stock) && !exists(f.tools));
    checkTreeCopied(f, dir, false);
    // the saves stayed behind
    CHECK(exists(f.profiles + "/Default/saves/a.ess") && exists(f.profiles + "/Other/saves/b.ess"));
    CHECK(!exists(f.profiles + "/Default/modlist.txt"));
    CHECK(!exists(f.archiveA));
    CHECK(exists(dir + "/downloads/Plain Archive.zip"));
    QSettings meta(dir + "/mods/ModA/meta.ini", QSettings::IniFormat);
    const QString now = meta.value("installationFile").toString();
    CHECK(now.startsWith("NiceMod-1234-1-2-3-1700000000") && exists(dir + "/downloads/" + now));
    CHECK(canUndoTransfer(dir));
    CHECK(interruptedTransfers().empty());
    QSettings ini(iniOf(dir), QSettings::IniFormat);
    CHECK(ini.value("Nolvus/transferMode").toString() == "move");

    // undone: everything where it was, the instance no longer one
    QString error;
    CHECK(undoTransfer(dir, &error, nullptr));
    CHECK(error.isEmpty());
    CHECK(exists(f.mods + "/ModA/a.txt") && exists(f.overwrite + "/ow.txt") && exists(f.stock + "/Data/x.esm"));
    CHECK(exists(f.tools + "/tool.exe") && exists(f.profiles + "/Default/modlist.txt"));
    CHECK(exists(f.archiveA) && exists(f.archives + "/Plain Archive.zip"));
    QSettings back(f.mods + "/ModA/meta.ini", QSettings::IniFormat);
    CHECK(back.value("installationFile").toString() == f.archiveA);
    CHECK(!exists(iniOf(dir)) && exists(iniOf(dir) + ".transfer-undone"));
    CHECK(!canUndoTransfer(dir));
    CHECK(manifestOps(dir).contains("undone"));
  }
  {
    // move, the saves taken along, the archives left: the install keeps its own place
    const Fx f = build();
    const Result r = run(source(f), opts(Mode::Move));
    CHECK(!r.failed);
    CHECK(exists(instDir(f) + "/profiles/Default/saves/a.ess"));
    CHECK(exists(f.archiveA));
  }
}

void inPlace()
{
  std::printf("-- in place\n");
  const Fx f = build();
  const Result r = run(source(f), opts(Mode::InPlace));
  CHECK(!r.failed);
  const QString dir = instDir(f);
  CHECK(exists(f.mods + "/ModA/a.txt"));
  CHECK(!exists(dir + "/mods"));
  QSettings ini(iniOf(dir), QSettings::IniFormat);
  CHECK(clean(ini.value("Settings/base_directory").toString()) == clean(f.inst + "/MODS"));
  CHECK(clean(QString::fromUtf8(ini.value("gamePath").toByteArray())) == clean(f.stock));
  CHECK(clean(ini.value("Settings/download_directory").toString()) == clean(dir + "/downloads"));
  CHECK(ini.value("Nolvus/transferMode").toString() == "inplace");
  CHECK(clean(ini.value("customExecutables/1/binary").toString()) == clean(f.stock + "/SkyrimSE.exe"));
  CHECK(!canUndoTransfer(dir));

  // with the archives copied, and the mods' records read in place
  const Fx g = build();
  const Result r2 = run(source(g), opts(Mode::InPlace, Archives::Copy));
  CHECK(!r2.failed);
  CHECK(exists(instDir(g) + "/downloads/Plain Archive.zip"));
  CHECK(exists(g.archiveA));
  // ...and moved
  const Fx h = build();
  const Result r3 = run(source(h), opts(Mode::InPlace, Archives::Move));
  CHECK(!r3.failed);
  CHECK(!exists(h.archiveA));
  QSettings meta(h.mods + "/ModA/meta.ini", QSettings::IniFormat);
  CHECK(meta.value("installationFile").toString().startsWith("NiceMod-1234"));
}

// ---- a linked instance becoming a normal one

QString makeLinked(const Fx& f)
{
  const QString dir = instDir(f);
  kit::write(iniOf(dir),
             QString("[General]\ngameName=Skyrim Special Edition\nselected_profile=@ByteArray(Mine)\n\n"
                     "[Settings]\nbase_directory=%1\nprofiles_directory=%2/profiles\n\n"
                     "[customExecutables]\nsize=1\n1\\title=Skyrim\n1\\binary=%3/SkyrimSE.exe\n\n"
                     "[Nolvus]\ninstallPath=%4\nroot=%5\nname=Nolvus Awakening\n")
                 .arg(f.inst + "/MODS", dir, f.stock, f.inst, f.root)
                 .toUtf8());
  kit::write(dir + "/profiles/Mine/modlist.txt", "+ModA\r\n");
  return dir;
}

void linked()
{
  std::printf("-- linked\n");
  {
    const Fx f        = build();
    const QString dir = makeLinked(f);
    const Result r    = run(source(f, dir), opts(Mode::Move, Archives::Leave));
    CHECK(!r.failed);
    CHECK(r.dir == dir);
    CHECK(exists(iniOf(dir) + ".linked-backup"));
    CHECK(exists(dir + "/mods/ModA/a.txt"));
    // its own profiles stay, Nolvus' aren't taken
    CHECK(exists(dir + "/profiles/Mine/modlist.txt"));
    CHECK(!exists(dir + "/profiles/Default"));
    CHECK(exists(f.profiles + "/Default/modlist.txt"));
    QSettings ini(iniOf(dir), QSettings::IniFormat);
    CHECK(clean(ini.value("customExecutables/1/binary").toString()) == clean(dir + "/Stock Game/SkyrimSE.exe"));
    CHECK(ini.value("selected_profile").toByteArray() == "Mine");
    CHECK(clean(ini.value("Settings/profiles_directory").toString()) == clean(dir + "/profiles"));
    CHECK(manifestOps(dir).first() == "begin");
    CHECK(canUndoTransfer(dir));

    // undone: a linked instance is restored, not turned off
    QString error;
    CHECK(undoTransfer(dir, &error, nullptr));
    CHECK(exists(f.mods + "/ModA/a.txt"));
    QSettings back(iniOf(dir), QSettings::IniFormat);
    CHECK(clean(back.value("Settings/base_directory").toString()) == clean(f.inst + "/MODS"));
    CHECK(!back.value("Nolvus/transferred").toBool());
    CHECK(exists(iniOf(dir)));
    // run again: the record of the first one is kept beside the new one
    const Result again = run(source(f, dir), opts(Mode::Copy));
    CHECK(!again.failed);
    int old = 0;
    for (const QString& n : QDir(dir).entryList({"nolvus-transfer-*.jsonl"})) {
      (void)n;
      ++old;
    }
    CHECK(old == 1);
  }
  {
    // a linked instance with no ini to keep a copy of
    const Fx f        = build();
    const QString dir = instDir(f);
    QDir().mkpath(dir);
    const Result r = run(source(f, dir), opts(Mode::Copy));
    CHECK(r.failed && r.error.contains("Can't write"));
    CHECK(!exists(dir + "/nolvus-transfer.jsonl"));
    // a record that can neither be moved aside nor written to
    const QString dir2 = dir + " two";
    kit::write(iniOf(dir2), "[General]\n");
    kit::write(dir2 + "/nolvus-transfer.jsonl", "{\"op\":\"begin\"}\n");
    HANDLE held = lockFile(dir2 + "/nolvus-transfer.jsonl");
    const Result r2 = run(source(f, dir2), opts(Mode::Copy));
    unlock(held);
    CHECK(r2.failed && r2.error.contains("Can't write"));
  }
}

// ---- the record

void records()
{
  std::printf("-- records\n");
  const Fx f = build();
  auto& m    = InstanceManager::singleton();
  const QString root = m.portableInstancesRootPath();

  // a transfer that never finished is found; finished, undone, empty and written-out ones are not
  auto manifest = [&](const QString& name, const QStringList& ops) {
    QByteArray text;
    for (const QString& op : ops) {
      text += "{\"op\":\"" + op.toUtf8() + "\"}\n";
    }
    kit::write(root + "/" + name + "/nolvus-transfer.jsonl", text);
  };
  manifest("Unfinished", {"begin", "mkdir", "move"});
  manifest("Finished", {"begin", "finished"});
  manifest("Undone", {"begin", "undone"});
  QDir().mkpath(root + "/NoRecord");
  manifest("Written", {"begin", "mkdir"});
  kit::write(iniOf(root + "/Written"), "[Nolvus]\ninstallPath=C:/x\ntransferred=true\n");
  const auto list = interruptedTransfers();
  CHECK(list.size() == 1 && list[0] == clean(root + "/Unfinished"));

  // a rename: the paths in the record follow the folder
  const QString oldDir = root + "/Old name";
  kit::write(oldDir + "/nolvus-transfer.jsonl",
             QString("{\"op\":\"begin\",\"from\":\"C:/Nolvus/x\",\"to\":\"%1\"}\n"
                     "{\"op\":\"move\",\"from\":\"C:/Nolvus/mods\",\"to\":\"%1/mods\"}\n"
                     "{\"op\":\"mkdir\",\"to\":\"%2/elsewhere\"}\n")
                 .arg(oldDir, g_root)
                 .toUtf8());
  const QString newDir = root + "/New name";
  QDir().rename(oldDir, newDir);
  retargetTransfer(oldDir, newDir);
  QFile file(newDir + "/nolvus-transfer.jsonl");
  CHECK(file.open(QIODevice::ReadOnly));
  const QString text = QString::fromUtf8(file.readAll());
  file.close();
  CHECK(text.contains(clean(newDir) + "/mods"));
  CHECK(!text.contains(clean(oldDir)));
  CHECK(text.contains("C:/Nolvus/mods"));
  CHECK(text.contains(g_root + "/elsewhere") || text.contains(clean(g_root) + "/elsewhere"));
  // no record: nothing happens
  retargetTransfer(root + "/a", root + "/b");
  // a record that can't be written again
  const QString locked = root + "/Locked record";
  kit::write(locked + "/nolvus-transfer.jsonl", "{\"op\":\"begin\",\"to\":\"x\"}\n");
  const std::wstring wide = QDir::toNativeSeparators(locked + "/nolvus-transfer.jsonl").toStdWString();
  ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_READONLY);
  retargetTransfer(root + "/Before", locked);
  CHECK(has("can't update the record"));
  ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_NORMAL);
  kit::logLines().clear();
  (void)f;
}

// ---- a transfer that can't start

// a drive that isn't the scratch folder's, or empty
QString otherDrive(const QString& scratchPath)
{
  for (const QFileInfo& drive : QDir::drives()) {
    const QString letter = drive.path().left(2);
    if (!scratchPath.startsWith(letter, Qt::CaseInsensitive) && letter != "A:" && letter != "B:" &&
        QDir(drive.path()).exists()) {
      return letter;
    }
  }
  return {};
}

void refusals()
{
  std::printf("-- refusals\n");
  const Fx f   = build();
  const auto s = source(f);

  // the instance's folder is there: another name is taken
  QDir().mkpath(instDir(f));
  Result r = run(s, opts(Mode::Copy));
  CHECK(!r.failed && r.dir == instDir(f) + " (2)");
  QDir(instDir(f)).removeRecursively();
  QDir(instDir(f) + " (2)").removeRecursively();

  // a data folder that isn't allowed, or has one of the folders already
  TransferOptions o = opts(Mode::Copy);
  o.dataDir         = f.inst + "/MODS/new";
  r                 = run(s, o);
  CHECK(r.failed && r.error.contains("can't be inside"));
  o.dataDir = g_root + "/taken-" + QString::number(g_count);
  QDir().mkpath(o.dataDir + "/mods");
  r = run(s, o);
  CHECK(r.failed && r.error.contains("already exists"));
  CHECK(goneSoon(instDir(f)));

  // a move to another drive would copy everything; so would archives moved there
  const QString other = otherDrive(f.base);
  if (!other.isEmpty()) {
    TransferOptions m = opts(Mode::Move);
    m.dataDir         = other + "/mo2r-never-made-" + QString::number(g_count);
    r                 = run(s, m);
    CHECK(r.failed && r.error.contains("different drives"));
    TransferOptions a = opts(Mode::Copy, Archives::Move);
    a.dataDir         = m.dataDir;
    r                 = run(s, a);
    CHECK(r.failed && r.error.contains("archives are on another drive"));
    CHECK(!exists(m.dataDir));
  }

  // the instance's folder can't be made: a file is where PortableInstances should be
  QDir(g_app + "/PortableInstances").removeRecursively();
  kit::write(g_app + "/PortableInstances", "a file");
  r = run(s, opts(Mode::Copy));
  CHECK(r.failed && r.error.contains("Can't create"));
  QFile::remove(g_app + "/PortableInstances");
}

// ---- a transfer that fails and is put back

void rollbacks()
{
  std::printf("-- rollbacks\n");
  const QString portable = g_app + "/PortableInstances";
  auto cleanAfter        = [&](const Fx& f, bool instanceGone = true) {
    CHECK(!instanceGone || goneSoon(instDir(f)));
    (void)f;
  };

  {
    // a folder that is a link can't be moved, only copied
    const Fx f = build();
    QDir().rename(f.mods, f.base + "/real-mods");
    CHECK(makeJunction(f.mods, f.base + "/real-mods"));
    const Result r = run(source(f), opts(Mode::Move));
    CHECK(r.failed && r.error.contains("is a link to another folder"));
    cleanAfter(f);
    CHECK(exists(f.overwrite + "/ow.txt") && exists(f.base + "/real-mods/ModA/a.txt"));
    // ...which a copy does, through the link
    const Result c = run(source(f), opts(Mode::Copy));
    CHECK(!c.failed && exists(instDir(f) + "/mods/ModA/a.txt"));
  }
  {
    // cancelled before anything is moved, or while the files are listed
    const Fx f = build();
    Result r   = run(source(f), opts(Mode::Move), [](TransferProgress& p) {
      p.cancel = true;
    });
    CHECK(r.failed && r.error == "Cancelled.");
    cleanAfter(f);
    CHECK(exists(f.mods + "/ModA/a.txt"));
    const Fx g = build();
    r          = run(source(g), opts(Mode::Copy), [](TransferProgress& p) {
      p.cancel = true;
    });
    CHECK(r.failed && r.error == "Cancelled.");
    cleanAfter(g);
  }
  {
    // cancelled while the files are copied: the copies are removed again
    const Fx f = build();
    for (int i = 0; i < 2500; ++i) {
      kit::write(f.mods + "/Bulk/" + QString::number(i % 25) + "/f" + QString::number(i) + ".txt",
                 "0123456789");
    }
    const Result r = run(source(f), opts(Mode::Copy), [](TransferProgress& p) {
      for (int i = 0; i < 20000; ++i) {
        {
          std::scoped_lock lock(p.mutex);
          if (p.step.startsWith("Copying")) {
            break;
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      p.cancel = true;
    });
    CHECK(r.failed);
    CHECK(r.error == "Cancelled." || r.error.contains("Can't copy"));
    cleanAfter(f);
    CHECK(exists(f.mods + "/Bulk/3/f3.txt"));
  }
  {
    // a file that can't be read: the copy stops and the copies go
    const Fx f = build();
    HANDLE held = lockFile(f.mods + "/ModB/b.txt");
    const Result r = run(source(f), opts(Mode::Copy));
    unlock(held);
    CHECK(r.failed && r.error.contains("Can't copy"));
    cleanAfter(f);
  }
  {
    // more than the disk holds
    const Fx f = build();
    makeSparse(f.mods + "/ModC/huge.bin", 3ll * 1024 * 1024 * 1024 * 1024);
    const Result r = run(source(f), opts(Mode::Copy));
    CHECK(r.failed && r.error.contains("Not enough free space"));
    cleanAfter(f);
    // the archives alone
    const Fx g = build();
    makeSparse(g.archives + "/huge.bin", 3ll * 1024 * 1024 * 1024 * 1024);
    const Result a = run(source(g), opts(Mode::Copy, Archives::Copy));
    CHECK(a.failed && a.error.contains("Not enough free space"));
    cleanAfter(g);
  }
  {
    // a folder that can't be read: a copy wouldn't be complete
    const Fx f = build();
    const QString secret = f.mods + "/ModC/secret";
    QDir().mkpath(secret);
    kit::write(secret + "/x.txt", "x");
    QProcess::execute("icacls", {QDir::toNativeSeparators(secret), "/deny", "*S-1-1-0:(RD,X)"});
    const Result r = run(source(f), opts(Mode::Copy));
    QProcess::execute("icacls", {QDir::toNativeSeparators(secret), "/remove:d", "*S-1-1-0"});
    CHECK(r.failed && r.error.contains("couldn't be read"));
    cleanAfter(f);
    // the archives' folder too
    const Fx g = build();
    const QString hidden = g.archives + "/hidden";
    kit::write(hidden + "/a.7z", "x");
    QProcess::execute("icacls", {QDir::toNativeSeparators(hidden), "/deny", "*S-1-1-0:(RD,X)"});
    const Result a = run(source(g), opts(Mode::InPlace, Archives::Copy));
    QProcess::execute("icacls", {QDir::toNativeSeparators(hidden), "/remove:d", "*S-1-1-0"});
    CHECK(a.failed && a.error.contains("couldn't be read"));
  }
  {
    // the archives: cancelled before they are moved, one that can't be moved (the ones moved already go back)
    const Fx f = build();
    Result r   = run(source(f), opts(Mode::InPlace, Archives::Move), [](TransferProgress& p) {
      p.cancel = true;
    });
    CHECK(r.failed && r.error == "Cancelled.");
    CHECK(exists(f.archiveA));
    const Fx g = build();
    for (int i = 0; i < 30; ++i) {
      kit::write(g.archives + "/a" + QString::number(i) + ".7z", "x");
    }
    kit::write(g.archives + "/zzz-held.7z", "held");
    HANDLE held = lockFile(g.archives + "/zzz-held.7z");
    r = run(source(g), opts(Mode::InPlace, Archives::Move));
    unlock(held);
    CHECK(r.failed && r.error.contains("Can't move"));
    CHECK(exists(g.archiveA) && exists(g.archives + "/Plain Archive.zip") && exists(g.archives + "/a3.7z"));
    CHECK(has("moved"));
    kit::logLines().clear();
  }
  {
    // the archives copied, and cancelled meanwhile
    const Fx f = build();
    for (int i = 0; i < 2500; ++i) {
      kit::write(f.archives + "/bulk/a" + QString::number(i) + ".7z", "0123456789");
    }
    const Result r = run(source(f), opts(Mode::InPlace, Archives::Copy), [](TransferProgress& p) {
      for (int i = 0; i < 20000; ++i) {
        {
          std::scoped_lock lock(p.mutex);
          if (p.step.startsWith("Copying")) {
            break;
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      p.cancel = true;
    });
    CHECK(r.failed);
    CHECK(r.error == "Cancelled." || r.error.contains("Can't copy"));
  }
  {
    // the settings can't be written (a linked instance's ini is read-only): the copies go, and the
    // settings are put back as far as they can be; a copy that is held stays and is said so
    const Fx f        = build();
    const QString dir = makeLinked(f);
    const std::wstring wide = QDir::toNativeSeparators(iniOf(dir)).toStdWString();
    ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_READONLY);
    HANDLE held = INVALID_HANDLE_VALUE;
    const Result r = run(source(f, dir), opts(Mode::Copy), [&](TransferProgress& p) {
      for (int i = 0; i < 20000; ++i) {
        {
          std::scoped_lock lock(p.mutex);
          if (p.step.startsWith("Writing the instance")) {
            break;
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      held = lockFile(dir + "/mods/ModC/c.txt");
    });
    ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK(r.failed);
    CHECK(r.error.contains("Can't write"));
    CHECK(r.error.contains("couldn't be put back"));
    CHECK(r.error.contains("Couldn't remove") || r.error.contains("Couldn't restore"));
    CHECK(has("Nolvus transfer undo:"));
    unlock(held);
    kit::logLines().clear();
    QDir(dir + "/mods").removeRecursively();
  }
  (void)portable;
}

// ---- undoing

void writeRecord(const QString& dir, const QJsonArray& entries)
{
  QByteArray text;
  for (const auto& e : entries) {
    text += QJsonDocument(e.toObject()).toJson(QJsonDocument::Compact) + "\n";
  }
  QDir().mkpath(dir);
  kit::write(dir + "/nolvus-transfer.jsonl", text);
}

QJsonObject entry(const QString& op, const QString& from = {}, const QString& to = {})
{
  QJsonObject o{{"op", op}};
  if (!from.isEmpty()) {
    o["from"] = from;
  }
  if (!to.isEmpty()) {
    o["to"] = to;
  }
  return o;
}

void undoing()
{
  std::printf("-- undo\n");
  auto& m = InstanceManager::singleton();

  {
    // the instance in use can't be changed; no transfer, nothing to undo
    const Fx f = build();
    run(source(f), opts(Mode::Move));
    const QString dir = instDir(f);
    m.setCurrentInstance(Instance(dir, true));
    QString error;
    CHECK(!undoTransfer(dir, &error, nullptr));
    CHECK(error.contains("in use"));
    CHECK(!undoTransfer(dir, nullptr, nullptr));
    m.clearCurrentInstance();
    const QString empty = g_app + "/PortableInstances/NothingHere";
    QDir().mkpath(empty);
    CHECK(!undoTransfer(empty, &error, nullptr));
    CHECK(error.contains("no transfer to undo"));
  }
  {
    // a record that names places a transfer wouldn't use: left alone, and said
    const Fx f        = build();
    const QString dir = g_app + "/PortableInstances/Forged";
    const QString outside = g_root + "/outside";
    kit::write(outside + "/x.txt", "x");
    kit::write(dir + "/ModOrganizer.ini", "[Settings]\nbase_directory=" + dir.toUtf8() + "\n");
    writeRecord(dir, {entry("begin", f.info.installPath, dir),
                      entry("move", outside + "/x.txt", dir + "/x.txt"),
                      entry("move", f.mods + "/ModA", outside + "/ModA"),
                      entry("copy", {}, outside + "/copy"),
                      entry("mkdir", {}, "C:/"),
                      entry("ini", outside + "/a", outside + "/b"),
                      entry("meta", {}, dir + "/mods/ModA/not-meta.txt"),
                      entry("finished")});
    QString error;
    CHECK(!undoTransfer(dir, &error, nullptr));
    CHECK(error.contains("was left alone"));
    CHECK(exists(outside + "/x.txt"));
    CHECK(manifestOps(dir).contains("undo-partial"));
    CHECK(canUndoTransfer(dir));
    CHECK(has("isn't a place this transfer could have used"));
    kit::logLines().clear();
  }
  {
    // what can't be put back: both places exist, neither does, the way back is blocked
    const Fx f        = build();
    run(source(f), opts(Mode::Copy));
    const QString dir = instDir(f);
    // pretend a move of the mods happened, and then the Dashboard made them again
    QDir().mkpath(dir + "/moved/ModX");
    QDir().mkpath(dir + "/moved/ModY");
    QDir().mkpath(dir + "/moved/ModZ");
    kit::write(f.mods + "/Blocked", "a file where the folder should go back to");
    QDir().mkpath(f.base + "/Nolvus/Instances/Nolvus Awakening/MODS/mods2");
    writeRecord(dir, {entry("begin", f.info.installPath, dir),
                      entry("move", f.mods + "/ModA", dir + "/moved/ModX"),
                      entry("move", f.mods + "/Gone", dir + "/moved/NotThere"),
                      entry("move", f.mods + "/Blocked/ModZ", dir + "/moved/ModZ"),
                      entry("meta", {}, dir + "/mods/ModA/meta.ini"),
                      entry("meta", {}, dir + "/mods/ModC/meta.ini"),
                      entry("finished")});
    // a meta.ini that can't be written
    const std::wstring wide = QDir::toNativeSeparators(dir + "/mods/ModA/meta.ini").toStdWString();
    ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_READONLY);
    QString error;
    CHECK(!undoTransfer(dir, &error, nullptr));
    ::SetFileAttributesW(wide.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK(error.contains("exists again"));
    CHECK(error.contains("isn't where the transfer put it"));
    CHECK(error.contains("is still in"));
    CHECK(error.contains("Couldn't restore"));
    CHECK(exists(dir + "/moved/ModX"));
  }
  {
    // an interrupted transfer: everything it made goes (to the Recycle Bin, as an undo the user asked for)
    const Fx f        = build();
    const QString dir = g_app + "/PortableInstances/Interrupted";
    QDir().mkpath(dir + "/ModTiny");
    kit::write(dir + "/ModTiny/t.txt", "t");
    QDir().mkpath(dir + "/emptyfolder");
    writeRecord(dir, {entry("begin", f.info.installPath, dir), entry("mkdir", {}, dir),
                      entry("mkdir", {}, dir + "/emptyfolder"), entry("copy", f.mods + "/ModA", dir + "/ModTiny")});
    CHECK(interruptedTransfers().size() == 1);
    QString error;
    CHECK(undoTransfer(dir, &error, nullptr));
    CHECK(!exists(dir));
    CHECK(interruptedTransfers().empty());
  }
  {
    // a linked instance's interrupted transfer: its settings back from the backup, the instance stays;
    // a record with no first line falls back on the backup file
    const Fx f        = build();
    const QString dir = makeLinked(f);
    kit::write(iniOf(dir) + ".linked-backup", "[Settings]\nbase_directory=restored\n");
    writeRecord(dir, {entry("ini", iniOf(dir) + ".linked-backup", iniOf(dir)), entry("mkdir", {}, dir + "/downloads")});
    QDir().mkpath(dir + "/downloads");
    QString error;
    CHECK(undoTransfer(dir, &error, nullptr));
    QSettings back(iniOf(dir), QSettings::IniFormat);
    CHECK(back.value("Settings/base_directory").toString() == "restored");
    CHECK(exists(dir));
    CHECK(!exists(dir + "/downloads"));
    // the backup is gone: the settings can't be put back
    QFile::remove(iniOf(dir) + ".linked-backup");
    QJsonObject begin = entry("begin", f.info.installPath, dir);
    begin["linked"]   = true;
    writeRecord(dir, {begin, entry("ini", iniOf(dir) + ".linked-backup", iniOf(dir))});
    CHECK(!undoTransfer(dir, &error, nullptr));
    CHECK(error.contains("Couldn't restore"));
  }
}

// the record can't be written from the n-th line on: whatever was done is put back
void recordFailures()
{
  std::printf("-- record failures\n");
  struct Config
  {
    const char* name;
    Mode mode;
    Archives archives;
    bool keepSaves;
    bool linked;
    bool ownData = false;
  };
  const Config configs[] = {
      {"move", Mode::Move, Archives::Move, true, false},
      {"copy", Mode::Copy, Archives::Copy, true, false},
      {"in place, archives moved", Mode::InPlace, Archives::Move, true, false},
      {"linked move", Mode::Move, Archives::Move, true, true},
      {"copy into a data folder", Mode::Copy, Archives::Leave, true, false, true},
      {"move, saves left", Mode::Move, Archives::Leave, false, false},
  };
  for (const Config& c : configs) {
    int n = 0;
    for (; n < 120; ++n) {
      const Fx f        = build();
      const QString dir = c.linked ? makeLinked(f) : QString();
      failTransferRecordWritesFrom(n);
      TransferOptions o = opts(c.mode, c.archives, c.keepSaves);
      if (c.ownData) {
        o.dataDir = g_root + "/failing-data-" + QString::number(g_count);
      }
      const Result r = run(source(f, dir), o);
      failTransferRecordWritesFrom(-1);
      if (!r.failed) {
        break;
      }
      CHECK(r.error.contains("Can't write"));
      if (!c.linked) {
        CHECK(goneSoon(instDir(f)));
      }
      // what was moved is where it was
      if (!r.error.contains("couldn't be put back") && c.mode == Mode::Move) {
        CHECK(exists(f.mods + "/ModA/a.txt") && exists(f.stock + "/SkyrimSE.exe"));
      }
    }
    std::printf("   %s: %d record lines\n", c.name, n);
    CHECK(n > 6 && n < 120);
  }
}

// a linked instance whose transfer is cancelled has its settings put back
void linkedCancel()
{
  std::printf("-- linked cancel\n");
  const Fx f        = build();
  const QString dir = makeLinked(f);
  const QByteArray before = kit::read(iniOf(dir));
  const Result r = run(source(f, dir), opts(Mode::Move), [](TransferProgress& p) {
    p.cancel = true;
  });
  CHECK(r.failed && r.error == "Cancelled.");
  CHECK(kit::read(iniOf(dir)) == before);
  CHECK(!exists(iniOf(dir) + ".linked-backup"));
  CHECK(!exists(dir + "/nolvus-transfer.jsonl"));
  CHECK(exists(f.mods + "/ModA/a.txt"));
}

// as if MO2 had closed right before the instance's settings were written
void cutOff(const QString& dir)
{
  QByteArray cut;
  for (const QByteArray& line : kit::read(dir + "/nolvus-transfer.jsonl").split('\n')) {
    if (!line.isEmpty() && !line.contains("\"finished\"")) {
      cut += line + "\n";
    }
  }
  kit::write(dir + "/nolvus-transfer.jsonl", cut);
  QFile::remove(iniOf(dir));
}

// transfers into a data folder that isn't the instance's: cut off, they go back whole;
// also those of an older version, which kept the folder only in the record
void dataElsewhere()
{
  std::printf("-- data elsewhere\n");
  const auto atNolvus = [](const Fx& f) {
    return exists(f.mods + "/ModA/a.txt") && exists(f.overwrite + "/ow.txt") &&
           exists(f.stock + "/Data/x.esm") && exists(f.tools + "/tool.exe") &&
           exists(f.profiles + "/Default/modlist.txt") &&
           exists(f.profiles + "/Other/saves/b.ess") && exists(f.archiveA) &&
           exists(f.archives + "/sub/NiceMod-1234-1-2-3-1700000000.7z") &&
           exists(f.archives + "/Plain Archive.zip") &&
           QSettings(f.mods + "/ModA/meta.ini", QSettings::IniFormat)
                   .value("installationFile")
                   .toString() == f.archiveA;
  };
  struct Config
  {
    Mode mode;
    Archives archives;
    bool keepSaves;
  };
  for (const bool older : {false, true}) {
    for (const Config& c : {Config{Mode::Move, Archives::Move, true},
                            Config{Mode::Move, Archives::Move, false},
                            Config{Mode::Copy, Archives::Copy, true},
                            Config{Mode::InPlace, Archives::Move, true}}) {
      const Fx f        = build();
      TransferOptions o = opts(c.mode, c.archives, c.keepSaves);
      o.dataDir         = g_root + "/elsewhere-" + QString::number(g_count);
      const QString dir = instDir(f);
      CHECK(!run(source(f), o).failed);
      cutOff(dir);
      if (older) {
        GlobalSettings::remove("Nolvus/transferPlaces");
      }
      CHECK(interruptedTransfers().size() == 1);
      QString error;
      CHECK(undoTransfer(dir, &error, nullptr));
      if (!error.isEmpty()) {
        std::printf("   %s\n", qUtf8Printable(error));
      }
      CHECK(atNolvus(f));
      CHECK(goneSoon(o.dataDir));
      CHECK(interruptedTransfers().empty());
    }
  }
  {
    // an older version's copy with something of the user's in it: left alone, and said
    const Fx f        = build();
    TransferOptions o = opts(Mode::Copy, Archives::Copy);
    o.dataDir         = g_root + "/elsewhere-" + QString::number(g_count);
    const QString dir = instDir(f);
    CHECK(!run(source(f), o).failed);
    cutOff(dir);
    GlobalSettings::remove("Nolvus/transferPlaces");
    kit::write(o.dataDir + "/mods/Theirs/x.txt", "theirs");
    QDir(o.dataDir + "/overwrite").removeRecursively();  // cut off before it was copied
    kit::write(o.dataDir + "/downloads/Plain Archive.zip", "longer than the archive was");
    QString error;
    CHECK(!undoTransfer(dir, &error, nullptr));
    CHECK(error.contains("was left alone"));
    CHECK(kit::read(o.dataDir + "/mods/Theirs/x.txt") == "theirs");
    CHECK(exists(o.dataDir + "/mods/ModA/a.txt"));
    CHECK(exists(o.dataDir + "/downloads/Plain Archive.zip"));
    CHECK(!exists(o.dataDir + "/Tools"));
  }
  {
    // renamed, with the data in the instance's folder
    const Fx f        = build();
    TransferOptions o = opts(Mode::Move);
    CHECK(!run(source(f), o).failed);
    const QString renamed = instDir(f) + " renamed";
    CHECK(QDir().rename(instDir(f), renamed));
    retargetTransfer(instDir(f), renamed);
    cutOff(renamed);
    QString error;
    CHECK(undoTransfer(renamed, &error, nullptr));
    CHECK(atNolvus(f));
  }
  {
    // the same with the data elsewhere: the place kept follows the instance
    const Fx f        = build();
    TransferOptions o = opts(Mode::Move);
    o.dataDir         = g_root + "/elsewhere-" + QString::number(g_count);
    CHECK(!run(source(f), o).failed);
    const QString renamed = instDir(f) + " renamed";
    CHECK(QDir().rename(instDir(f), renamed));
    retargetTransfer(instDir(f), renamed);
    cutOff(renamed);
    QString error;
    CHECK(undoTransfer(renamed, &error, nullptr));
    CHECK(atNolvus(f));
  }
  {
    // a linked instance, undone while a file is in use: its settings go on naming the
    // folders until the rest is back, and the next try ends it
    const Fx f           = build();
    const QString dir    = makeLinked(f);
    const QByteArray ini = kit::read(iniOf(dir));
    TransferOptions o    = opts(Mode::Move);
    o.dataDir            = g_root + "/elsewhere-" + QString::number(g_count);
    CHECK(!run(source(f, dir), o).failed);
    HANDLE held = lockFile(o.dataDir + "/mods/ModA/a.txt");
    QString error;
    CHECK(!undoTransfer(dir, &error, nullptr));
    unlock(held);
    CHECK(error.contains("is still in"));
    CHECK(readLink(iniOf(dir)).transferred);
    CHECK(exists(o.dataDir + "/mods/ModA/a.txt") && exists(f.stock + "/SkyrimSE.exe"));
    GlobalSettings::remove("Nolvus/transferPlaces");  // the settings are enough
    error.clear();
    CHECK(undoTransfer(dir, &error, nullptr));
    CHECK(atNolvus(f));
    CHECK(kit::read(iniOf(dir)) == ini);
  }
}

// a linked instance's downloads stay its own
void linkedDownloads()
{
  std::printf("-- linked downloads\n");
  const auto downloads = [](const QString& dir) {
    return clean(QSettings(iniOf(dir), QSettings::IniFormat)
                     .value("Settings/download_directory")
                     .toString());
  };
  const auto setDownloads = [](const QString& dir, const QString& to) {
    QSettings(iniOf(dir), QSettings::IniFormat).setValue("Settings/download_directory", to);
  };
  {
    // its own folder, with the data elsewhere; the archives join it, and go back
    const Fx f        = build();
    const QString dir = makeLinked(f);
    const QString own = g_root + "/own-downloads-" + QString::number(g_count);
    kit::write(own + "/Mine.7z", "mine");
    setDownloads(dir, own);
    TransferOptions o = opts(Mode::Copy, Archives::Move);
    o.dataDir         = g_root + "/elsewhere-" + QString::number(g_count);
    CHECK(!run(source(f, dir), o).failed);
    CHECK(downloads(dir) == clean(own));
    CHECK(kit::read(own + "/Mine.7z") == "mine" && exists(own + "/Plain Archive.zip"));
    CHECK(!exists(o.dataDir + "/downloads"));
    // undone: the archives are back; the folders copied stay, and are named
    QString error;
    QStringList left;
    CHECK(undoTransfer(dir, &error, nullptr, &left));
    CHECK(exists(f.archives + "/Plain Archive.zip") && kit::read(own + "/Mine.7z") == "mine");
    CHECK(left.size() == 4 && left.contains(QDir::toNativeSeparators(o.dataDir + "/mods")));
    CHECK(downloads(dir) == clean(own));
  }
  {
    // the default one, which the settings don't name: kept when it is there
    const Fx f        = build();
    const QString dir = makeLinked(f);
    kit::write(f.inst + "/MODS/downloads/Mine.7z", "mine");
    CHECK(!run(source(f, dir), opts(Mode::Move)).failed);
    CHECK(downloads(dir) == clean(f.inst + "/MODS/downloads"));
    CHECK(exists(f.inst + "/MODS/downloads/Mine.7z"));
  }
  {
    // Nolvus' archives themselves are its downloads: nothing to take along
    const Fx f        = build();
    const QString dir = makeLinked(f);
    QSettings(iniOf(dir), QSettings::IniFormat).remove("Settings/base_directory");
    setDownloads(dir, f.archives);
    CHECK(!run(source(f, dir), opts(Mode::Copy, Archives::Move)).failed);
    CHECK(downloads(dir) == clean(f.archives) && exists(f.archiveA));
    CHECK(QDir(f.archives).entryList(QDir::Files).size() == 3);
    CHECK(QSettings(iniOf(dir), QSettings::IniFormat).value("Nolvus/archivePath").toString() ==
          f.info.archivePath);
  }
}

// a copy that took the archives along, undone: the folders it copied are named
void copyUndone()
{
  std::printf("-- copy undone\n");
  for (const bool keepSaves : {true, false}) {
    const Fx f        = build();
    const QString dir = instDir(f);
    CHECK(!run(source(f), opts(Mode::Copy, Archives::Move, keepSaves)).failed);
    CHECK(canUndoTransfer(dir));
    QString error;
    QStringList left;
    CHECK(undoTransfer(dir, &error, nullptr, &left));
    CHECK(exists(f.archiveA));
    left.sort();
    QStringList want;
    for (const char* name : {"mods", "overwrite", "profiles", "Stock Game", "Tools"}) {
      want << QDir::toNativeSeparators(dir + "/" + name);
    }
    want.sort();
    CHECK(left == want);
  }
}

// a record that opens and can't be read (another program holds part of it): nothing
// hangs, nothing is done from a part of it and it isn't written over
void unreadableRecord()
{
  std::printf("-- unreadable record\n");
  const Fx f = build();
  {
    // a transfer that fails and can't read its record back: nothing is removed
    failTransferRecordWritesFrom(4);
    Result r;
    {
      faultseam::HangGuard guard("a rollback whose record can't be read", 120000);
      faultseam::FailReads reads(L"Qt6Core.dll", L"nolvus-transfer.jsonl");
      r = run(source(f), opts(Mode::Move));
      CHECK(reads.failed() > 0);
    }
    failTransferRecordWritesFrom(-1);
    CHECK(r.failed && r.error.contains("can't be read"));
    CHECK(exists(instDir(f) + "/nolvus-transfer.jsonl"));
    CHECK(exists(instDir(f)));
  }
  const QString dir    = instDir(f);
  const QString record = dir + "/nolvus-transfer.jsonl";
  const QByteArray was = kit::read(record);
  {
    faultseam::HangGuard guard("reading a transfer record that can't be read");
    faultseam::LockedBytes held(QDir::toNativeSeparators(record).toStdWString());
    CHECK(held.locked());
    // listed as not ended, so the user hears of it
    const auto list = interruptedTransfers();
    CHECK(std::find(list.begin(), list.end(), clean(dir)) != list.end());
    CHECK(!canUndoTransfer(dir));
    QString error;
    CHECK(!undoTransfer(dir, &error, nullptr));
    CHECK(error.contains("can't be read"));
    retargetTransfer(g_root + "/Somewhere else", dir);
    CHECK(has("can't be read"));
  }
  CHECK(kit::read(record) == was);
  kit::logLines().clear();
  // free again: put back as usual
  QString error;
  CHECK(undoTransfer(dir, &error, nullptr));
  CHECK(exists(f.mods + "/ModA/a.txt"));
}

// what another program or a failing disk does in the middle of a transfer: nothing of the
// user's is lost
void interference()
{
  std::printf("-- interference\n");
  using Open = faultseam::FailImport<HANDLE, LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES,
                                     DWORD, DWORD, HANDLE>;
  {
    // the record can't be made in the new folder: the folder goes, nothing was moved
    const Fx f = build();
    Result r;
    {
      Open opens("CreateFileW", L"Qt6Core.dll", INVALID_HANDLE_VALUE, ERROR_DISK_FULL,
                 [](LPCWSTR name, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD,
                    HANDLE) { return faultseam::nameHas(name, L"nolvus-transfer.jsonl"); });
      r = run(source(f), opts(Mode::Move));
      CHECK(opens.failed() > 0);
    }
    CHECK(r.failed && r.error.contains("Can't write"));
    CHECK(!exists(instDir(f)));
    CHECK(exists(f.mods + "/ModA/a.txt"));
  }
  {
    // another program makes the instance's folder right after its name was found free:
    // refused, nothing moved, and that folder is left alone
    const Fx f = build();
    const QString inst  = instDir(f);
    const std::wstring wanted = QDir::toNativeSeparators(inst).toStdWString();
    bool made = false;
    Result r;
    {
      faultseam::FailImport<BOOL, LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID> looks(
          "GetFileAttributesExW", L"Qt6Core.dll", FALSE, ERROR_FILE_NOT_FOUND,
          [&](LPCWSTR name, GET_FILEEX_INFO_LEVELS, LPVOID) {
            const std::wstring n = name != nullptr ? name : L"";
            if (made || n.size() < wanted.size() ||
                _wcsicmp(n.c_str() + n.size() - wanted.size(), wanted.c_str()) != 0) {
              return false;
            }
            made = true;  // free when asked, taken a moment later
            ::CreateDirectoryW(wanted.c_str(), nullptr);
            kit::write(inst + "/theirs.txt", "theirs");
            return true;
          });
      r = run(source(f), opts(Mode::Move));
    }
    CHECK(made && r.failed && r.error.contains("already exists"));
    CHECK(exists(f.mods + "/ModA/a.txt"));
    CHECK(kit::read(inst + "/theirs.txt") == "theirs");
    QDir(inst).removeRecursively();
  }
  {
    // a copy that fails partway: another program made a link in our copy and holds a
    // file of it. The link alone goes (what it points to stays), the held file is said
    // and kept, and the record stays for another try
    const Fx f = build();
    const QString inst    = instDir(f);
    const QString outside = g_root + "/outside-" + QString::number(g_count);
    kit::write(outside + "/precious.txt", "keep");
    HANDLE held = INVALID_HANDLE_VALUE;
    bool made   = false;
    Result r;
    {
      faultseam::FailImport<BOOL, HANDLE> flushes(
          "FlushFileBuffers", nullptr, FALSE, ERROR_DISK_FULL, [&](HANDLE) {
            if (made || !exists(inst + "/mods/ModA/a.txt")) {
              return false;
            }
            made = true;
            CHECK(makeJunction(inst + "/mods/ModA/link", outside));
            held = ::CreateFileW(
                QDir::toNativeSeparators(inst + "/mods/ModA/a.txt").toStdWString().c_str(),
                GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            return true;  // this line of the record isn't on the disk: the transfer stops
          });
      r = run(source(f), opts(Mode::Copy));
    }
    CHECK(made && held != INVALID_HANDLE_VALUE);
    CHECK(r.failed && r.error.contains("Couldn't remove"));
    CHECK(kit::read(outside + "/precious.txt") == "keep");
    CHECK(!QFileInfo(inst + "/mods/ModA/link").exists() &&
          !QFileInfo(inst + "/mods/ModA/link").isJunction());
    CHECK(exists(inst + "/nolvus-transfer.jsonl"));
    CHECK(exists(f.mods + "/ModA/a.txt"));
    if (held != INVALID_HANDLE_VALUE) {
      ::CloseHandle(held);
    }
    if (!QFileInfo(inst + "/mods/ModA/link").isJunction()) {
      QDir(inst).removeRecursively();
    }
  }
  {
    // an undo the user asked for, and the shell can't remove our copies: said, kept
    const Fx f        = build();
    const QString dir = g_app + "/PortableInstances/ShellRefuses";
    kit::write(dir + "/ModTiny/t.txt", "t");
    writeRecord(dir, {entry("begin", f.info.installPath, dir), entry("mkdir", {}, dir),
                      entry("copy", f.mods + "/ModA", dir + "/ModTiny")});
    QString error;
    {
      faultseam::FailImport<int, SHFILEOPSTRUCTW*> shell("SHFileOperationW", nullptr,
                                                         ERROR_ACCESS_DENIED, 0);
      CHECK(!undoTransfer(dir, &error, nullptr));
      CHECK(shell.failed() > 0);
    }
    CHECK(error.contains("Couldn't remove"));
    CHECK(kit::read(dir + "/ModTiny/t.txt") == "t");
    CHECK(exists(f.mods + "/ModA/a.txt"));
    QDir(dir).removeRecursively();
  }
}

// a data folder that already has downloads: names are kept apart, an existing .meta is left alone
void existingDownloads()
{
  std::printf("-- existing downloads\n");
  const Fx f        = build();
  const QString data = g_root + "/predata-" + QString::number(g_count);
  kit::write(data + "/downloads/Plain Archive.zip", "already here");
  kit::write(data + "/downloads/NiceMod-1234-1-2-3-1700000000.7z.meta", "[General]\nmodID=7\n");
  TransferOptions o = opts(Mode::Copy, Archives::Copy);
  o.dataDir         = data;
  const Result r    = run(source(f), o);
  CHECK(!r.failed);
  CHECK(kit::read(data + "/downloads/Plain Archive.zip") == "already here");
  CHECK(exists(data + "/downloads/Plain Archive (2).zip"));
  QSettings kept(data + "/downloads/NiceMod-1234-1-2-3-1700000000.7z.meta", QSettings::IniFormat);
  CHECK(kept.value("modID").toInt() == 7);
}

// ---- the wizard

// presses the wizard's buttons: one step of `steps` for each tick the dialog is up (a step returns
// true when done), then the last button; answers the boxes it opens
struct Driver
{
  std::vector<std::function<bool(FluentContentDialog&)>> steps;
  bool transfer = true;       // the last button: Transfer, or Cancel
  bool cancelProgress = false;  // press Cancel on the progress window
  std::vector<QString> messages;
  QString lastStatus, lastSizes;
  int shown = 0, progressSeen = 0;
  bool cancelled = false;
  QTimer timer;
  QElapsedTimer waited;
  size_t step = 0;

  Driver()
  {
    waited.start();
    QObject::connect(&timer, &QTimer::timeout, &timer, [this] {
      tick();
    });
    timer.start(20);
  }

  static QPushButton* button(QWidget* w, const QString& text)
  {
    for (auto* b : w->findChildren<QPushButton*>()) {
      if (b->text().contains(text, Qt::CaseInsensitive)) {
        return b;
      }
    }
    return nullptr;
  }

  void tick()
  {
    QWidget* w = QApplication::activeModalWidget();
    if (!w) {
      return;
    }
    if (auto* dlg = dynamic_cast<FluentContentDialog*>(w)) {
      ++shown;
      if (waited.elapsed() > 60000) {
        dlg->reject();
        return;
      }
      if (step < steps.size()) {
        if (steps[step](*dlg)) {
          ++step;
        }
        return;
      }
      if (auto* b = button(dlg, transfer ? "Transfer" : "Cancel")) {
        if (!b->isEnabled()) {
          return;  // the sizes are still measured
        }
        b->click();
      } else {
        dlg->reject();
      }
      return;
    }
    if (auto* box = qobject_cast<QMessageBox*>(w)) {
      messages.push_back(box->text());
      if (auto* ok = box->button(QMessageBox::Ok)) {
        ok->click();
      } else {
        box->close();
      }
      return;
    }
    if (auto* pd = qobject_cast<QProgressDialog*>(w)) {
      ++progressSeen;
      if (cancelProgress && !cancelled) {
        if (auto* b = button(pd, "Cancel")) {
          cancelled = true;
          b->click();
        }
      }
      return;
    }
    w->close();
  }
};

template <class T>
T* find(QWidget& w, const char* name)
{
  return w.findChild<T*>(QString::fromLatin1(name));
}

bool measured(FluentContentDialog& d)
{
  return find<QLabel>(d, "nolvusTransferSizes")->text().startsWith("Mods");
}

QString status(FluentContentDialog& d)
{
  return find<QLabel>(d, "nolvusTransferStatus")->text();
}

void wizard()
{
  std::printf("-- wizard\n");
  {
    // the choices and what they say, then a copy of the folders into the default place
    const Fx f = build();
    Driver driver;
    QString folder;
    driver.steps.push_back(measured);
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(find<QLineEdit>(d, "nolvusTransferFolder")->isEnabled());
      CHECK(status(d).contains("Needs") && status(d).contains("After a copy"));
      // move: on the same drive
      find<QRadioButton>(d, "nolvusTransferMode0")->click();
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(status(d).contains("Same drive") && status(d).contains("After a move"));
      // the archives follow the mode (a move takes them along)
      CHECK(find<QComboBox>(d, "nolvusTransferArchives")->currentData().toInt() ==
            static_cast<int>(Archives::Move));
      find<QRadioButton>(d, "nolvusTransferMode2")->click();
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(!find<QLineEdit>(d, "nolvusTransferFolder")->isEnabled());
      CHECK(status(d).contains("same folders"));
      CHECK(find<QComboBox>(d, "nolvusTransferArchives")->currentData().toInt() ==
            static_cast<int>(Archives::Leave));
      find<QRadioButton>(d, "nolvusTransferMode1")->click();
      return true;
    });
    // a folder that can't be used, one that has folders already, and the one beside Nolvus
    driver.steps.push_back([&](FluentContentDialog& d) {
      find<QLineEdit>(d, "nolvusTransferFolder")->setText("not/absolute");
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(status(d).contains("full path"));
      CHECK(!Driver::button(&d, "Transfer")->isEnabled());
      QDir().mkpath(g_root + "/wiz-taken/mods");
      find<QLineEdit>(d, "nolvusTransferFolder")->setText(QDir::toNativeSeparators(g_root + "/wiz-taken"));
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(status(d).contains("already has a"));
      kit::write(g_root + "/wiz-taken2/profiles/x", "x");
      find<QLineEdit>(d, "nolvusTransferFolder")->setText(QDir::toNativeSeparators(g_root + "/wiz-taken2"));
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(status(d).contains("profiles"));
      Driver::button(&d, "Use a folder on Nolvus")->click();
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      folder = find<QLineEdit>(d, "nolvusTransferFolder")->text();
      CHECK(clean(folder).contains("MO2 Revamped data/Nolvus Awakening"));
      // a data folder inside Nolvus's own, then the default one
      find<QLineEdit>(d, "nolvusTransferFolder")->setText(QDir::toNativeSeparators(f.stock + "/data"));
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(status(d).contains("can't be inside"));
      find<QLineEdit>(d, "nolvusTransferFolder")->setText(QDir::toNativeSeparators(g_root + "/wiz-data"));
      // the archives picked by hand: the mode no longer changes them
      auto* archives = find<QComboBox>(d, "nolvusTransferArchives");
      archives->setCurrentIndex(archives->findData(static_cast<int>(Archives::Copy)));
      emit archives->activated(archives->currentIndex());
      find<QCheckBox>(d, "nolvusTransferNxm")->setChecked(true);
      find<QRadioButton>(d, "nolvusTransferMode0")->click();
      return true;
    });
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(find<QComboBox>(d, "nolvusTransferArchives")->currentData().toInt() ==
            static_cast<int>(Archives::Copy));
      find<QRadioButton>(d, "nolvusTransferMode1")->click();
      return true;
    });
    const QString dir = runTransferWizard(nullptr, source(f));
    CHECK(driver.step >= driver.steps.size());
    CHECK(dir == instDir(f));
    CHECK(exists(g_root + "/wiz-data/mods/ModA/a.txt"));
    CHECK(exists(g_root + "/wiz-data/downloads/Plain Archive.zip"));
    QSettings ini(iniOf(dir), QSettings::IniFormat);
    CHECK(ini.value("Nolvus/registerNxm").toBool());
    CHECK(driver.messages.size() == 1 && driver.messages[0].contains("is now a normal instance"));
  }
  {
    // Browse: the folder chosen gets the instance's name under it; the chooser closed
    // without one changes nothing (Qt's own chooser, which a test can answer)
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const Fx f = build();
    Driver driver;
    driver.transfer = false;
    const QString chosen = g_root + "/wiz-browsed";
    QDir().mkpath(chosen);
    int answered = 0;
    const auto browse = [&](FluentContentDialog& d, bool accept) {
      QTimer::singleShot(200, &d, [&, accept] {
        if (auto* chooser = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
          ++answered;
          chooser->setDirectory(chosen);
          // no name typed: the folder shown is the one chosen
          for (auto* name : chooser->findChildren<QLineEdit*>()) {
            name->clear();
          }
          static_cast<QDialog*>(chooser)->done(accept ? QDialog::Accepted
                                                      : QDialog::Rejected);
        }
      });
      Driver::button(&d, "Browse")->click();
    };
    driver.steps.push_back(measured);
    driver.steps.push_back([&](FluentContentDialog& d) {
      auto* folder        = find<QLineEdit>(d, "nolvusTransferFolder");
      const QString before = folder->text();
      browse(d, false);
      CHECK(folder->text() == before);
      browse(d, true);
      CHECK(clean(folder->text()) == clean(chosen + "/Nolvus Awakening"));
      return true;
    });
    CHECK(runTransferWizard(nullptr, source(f)).isEmpty());
    CHECK(answered == 2);
    CHECK(goneSoon(instDir(f)));
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, false);
  }
  {
    // the wizard that is cancelled
    const Fx f = build();
    Driver driver;
    driver.transfer = false;
    const QString dir = runTransferWizard(nullptr, source(f));
    CHECK(dir.isEmpty());
    CHECK(goneSoon(instDir(f)));
  }
  {
    // a linked instance: no saves question; a move needs the same drive as Nolvus, an in-place keeps folders;
    // the transfer fails (the instance has no ini to copy), and the user is told
    const Fx f = build();
    Driver driver;
    driver.steps.push_back(measured);
    driver.steps.push_back([&](FluentContentDialog& d) {
      bool savesAsked = false;
      for (auto* c : d.findChildren<QCheckBox*>()) {
        savesAsked |= c->text().contains("saves") && !c->isHidden();
      }
      CHECK(!savesAsked);
      find<QRadioButton>(d, "nolvusTransferMode2")->click();
      return true;
    });
    const QString linked = instDir(f);
    QDir().mkpath(linked);
    const QString dir = runTransferWizard(nullptr, source(f, linked));
    CHECK(dir.isEmpty());
    CHECK(driver.messages.size() == 1 && driver.messages[0].contains("didn't finish"));
  }
  {
    // no archives named: the combo stays disabled, and the plain flow with a move
    const Fx f = build({false, true, true, true, true});
    Driver driver;
    driver.steps.push_back(measured);
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(!find<QComboBox>(d, "nolvusTransferArchives")->isEnabled());
      find<QRadioButton>(d, "nolvusTransferMode0")->click();
      return true;
    });
    const QString dir = runTransferWizard(nullptr, source(f));
    CHECK(dir == instDir(f));
    CHECK(!exists(f.mods));
    CHECK(driver.messages.size() == 1);
  }
  {
    // not enough room for a copy (a file as big as three disks), then a cancelled wizard
    const Fx f = build();
    makeSparse(f.mods + "/ModC/huge.bin", 3ll * 1024 * 1024 * 1024 * 1024);
    Driver driver;
    driver.transfer = false;
    driver.steps.push_back(measured);
    driver.steps.push_back([&](FluentContentDialog& d) {
      CHECK(status(d).contains("Not enough free space"));
      CHECK(!Driver::button(&d, "Transfer")->isEnabled());
      return true;
    });
    CHECK(runTransferWizard(nullptr, source(f)).isEmpty());
  }
  {
    // archives moved to another drive than the downloads
    const QString other = otherDrive(g_root);
    if (!other.isEmpty()) {
      const Fx f = build();
      Driver driver;
      driver.transfer = false;
      driver.steps.push_back(measured);
      driver.steps.push_back([&](FluentContentDialog& d) {
        find<QLineEdit>(d, "nolvusTransferFolder")->setText(other + "/mo2r-never-made");
        return true;
      });
      driver.steps.push_back([&](FluentContentDialog& d) {
        auto* archives = find<QComboBox>(d, "nolvusTransferArchives");
        archives->setCurrentIndex(archives->findData(static_cast<int>(Archives::Move)));
        return true;
      });
      driver.steps.push_back([&](FluentContentDialog& d) {
        CHECK(status(d).contains("archives are on another drive"));
        find<QRadioButton>(d, "nolvusTransferMode0")->click();
        return true;
      });
      driver.steps.push_back([&](FluentContentDialog& d) {
        CHECK(status(d).contains("isn't on the same drive"));
        return true;
      });
      CHECK(runTransferWizard(nullptr, source(f)).isEmpty());
    }
  }
  {
    // the progress window's Cancel puts everything back
    const Fx f = build();
    for (int i = 0; i < 4000; ++i) {
      kit::write(f.mods + "/Bulk/" + QString::number(i % 40) + "/f" + QString::number(i) + ".txt",
                 QByteArray(2000, 'x'));
    }
    Driver driver;
    driver.cancelProgress = true;
    driver.steps.push_back(measured);
    const QString dir = runTransferWizard(nullptr, source(f));
    CHECK(dir.isEmpty());
    CHECK(driver.messages.size() == 1 && driver.messages[0].contains("didn't finish"));
    CHECK(goneSoon(instDir(f)));
  }
  {
    // big files: the progress shows sizes and a time left
    const Fx f = build();
    for (int i = 0; i < 5; ++i) {
      kit::write(f.mods + "/ModC/big" + QString::number(i) + ".bin", QByteArray(64 * 1024 * 1024, 'a' + i));
    }
    Driver driver;
    driver.steps.push_back(measured);
    const QString dir = runTransferWizard(nullptr, source(f));
    CHECK(dir == instDir(f));
    QDir(f.base).removeRecursively();
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("nolvustransfer_test");
  g_root = kit::scratch("nolvustransfer");
  g_app  = g_root + "/app";
  QDir().mkpath(g_app);
  // a portable folder keeps the global settings in it
  kit::write(g_app + "/portable.txt", "x");
  InstanceManager::setApplicationDirectory(g_app);
  GlobalSettings::setApplicationDirectory(g_app);

  // MO2R_NT_ONLY=recordFailures,wizard runs some of the scenarios
  const char* only = std::getenv("MO2R_NT_ONLY");
  auto want        = [&](const char* name) {
    return only == nullptr || std::strstr(only, name) != nullptr;
  };
  struct Scenario
  {
    const char* name;
    void (*run)();
  };
  const Scenario scenarios[] = {
      {"helpers", helpers},     {"dataFolders", dataFolders}, {"copying", copying},
      {"moving", moving},       {"inPlace", inPlace},         {"linked", linked},
      {"records", records},     {"refusals", refusals},       {"rollbacks", rollbacks},
      {"recordFailures", recordFailures}, {"linkedCancel", linkedCancel},
      {"existingDownloads", existingDownloads}, {"undoing", undoing},
      {"dataElsewhere", dataElsewhere}, {"linkedDownloads", linkedDownloads},
      {"copyUndone", copyUndone},
      {"unreadableRecord", unreadableRecord}, {"interference", interference},
      {"wizard", wizard}};
  for (const auto& sc : scenarios) {
    if (want(sc.name)) {
      sc.run();
    }
  }
  return kit::finish("nolvustransfer_test");
}
