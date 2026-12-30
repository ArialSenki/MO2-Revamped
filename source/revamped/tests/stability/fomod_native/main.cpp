// Native FOMOD regression probe. Run only on a private Windows desktop named MO2_Pruebas.
// No input injection: Qt invokes local QAbstractButton::click() directly.
#include <algorithm>
#include <functional>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <QApplication>
#include <QAbstractButton>
#include <QDialog>
#include <QDirIterator>
#include <QFile>
#include <QLabel>
#include <QMovie>
#include <QPluginLoader>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>
#include <Windows.h>
#include <winternl.h>
#include "iplugininstallersimple.h"
#include "iinstallationmanager.h"

using namespace MOBase;
#include "doubles.h"

static void check(bool result, const QString& why) {
  if (!result) throw std::runtime_error(why.toStdString());
}

static void logLine(const QString& text) {
  std::fprintf(stdout, "%s\n", qUtf8Printable(text));
  std::fflush(stdout);
}

static void checkModule(QString name, QString expected) {
  HMODULE handle = GetModuleHandleW(name.toStdWString().c_str());
  wchar_t file[32768];
  auto size = handle ? GetModuleFileNameW(handle, file, 32768) : 0;
  check(size && size < 32768 && QFileInfo(QString::fromWCharArray(file, size)) == QFileInfo(expected),
        "wrong runtime module: " + name);
}

static bool privateDesktop() {
  WCHAR current[256]{}, visible[256]{};
  DWORD size = 0;
  auto desk = GetThreadDesktop(GetCurrentThreadId());
  if (!desk || !GetUserObjectInformationW(desk, UOI_NAME, current, sizeof(current), &size)
      || wcscmp(current, L"MO2_Pruebas") != 0) return false;
  auto input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (!input) return false;
  bool separated = GetUserObjectInformationW(input, UOI_NAME, visible, sizeof(visible), &size)
                && _wcsicmp(current, visible) != 0;
  CloseDesktop(input);
  return separated;
}

static QString safePath(const QString& dir, QString relative) {
  relative = QDir::fromNativeSeparators(relative);
  check(!relative.isEmpty() && !relative.contains(':') && !QDir::isAbsolutePath(relative)
        && QDir::cleanPath(relative) == relative && !relative.startsWith(".."),
        "unsafe relative path: " + relative);
  const auto path = dir + "/" + relative;
  check(QDir().mkpath(QFileInfo(path).path()), "mkdir: " + path);
  return path;
}

static void writeFile(const QString& name, const QByteArray& data) {
  QFile f(name);
  check(f.open(QIODevice::NewOnly | QIODevice::WriteOnly) && f.write(data) == data.size()
        && f.flush(), "write: " + name);
}

// The plugin clones and renames files. Retain the original path through the
// public clone() hook, equivalent to retaining an archive index per file.
struct Leaf final : FileTreeEntry {
  QString original;
  Leaf(std::shared_ptr<const IFileTree> p, QString n, QString source = {})
      : FileTreeEntry(p,n), original(source.isEmpty() ? path("/") : source) {}
  std::shared_ptr<FileTreeEntry> clone() const override {
    return std::make_shared<Leaf>(nullptr, name(), original);
  }
};

struct Tree final : IFileTree {
  Tree(std::shared_ptr<const IFileTree> p = nullptr, QString n = {})
      : FileTreeEntry(p,n), IFileTree() {}
  std::shared_ptr<IFileTree> makeDirectory(std::shared_ptr<const IFileTree> p, QString n) const override {
    return std::make_shared<Tree>(p,n);
  }
  std::shared_ptr<FileTreeEntry> makeFile(std::shared_ptr<const IFileTree> p, QString n) const override {
    return std::make_shared<Leaf>(p,n);
  }
  bool doPopulate(std::shared_ptr<const IFileTree>, std::vector<std::shared_ptr<FileTreeEntry>>&) const override {
    return true;
  }
  std::shared_ptr<IFileTree> doClone() const override {
    return std::make_shared<Tree>(nullptr, name());
  }
};

using Entry = std::shared_ptr<const FileTreeEntry>;
struct Manager final : IInstallationManager {
  QString source, extraction;
  QStringList extracted;
  enum class Mode { Normal, Incomplete, Relative };
  Mode mode = Mode::Normal;
  int calls = 0;
  Manager(QString path, QString temp) : source(path), extraction(temp) {}
  QStringList getSupportedExtensions() const override { return {"zip"}; }
  QString extractFile(Entry, bool) override { throw std::logic_error("unexpected extractFile"); }
  QStringList extractFiles(const std::vector<Entry>& entries, bool) override {
    ++calls;
    if (mode == Mode::Incomplete) return {};
    if (mode == Mode::Relative) return {"fomod/ModuleConfig.xml"};
    QStringList paths;
    for (const auto& entry : entries) {
      auto relative = entry->path("/");
      auto dest = safePath(extraction, relative);
      check(QFile::copy(source + "/" + relative, dest), "extract: " + relative);
      extracted << relative;
      paths << dest;
    }
    logLine("plugin extraction: " + extracted.join(", "));
    return paths;
  }
  QString createFile(Entry) override { throw std::logic_error("unexpected createFile"); }
  IPluginInstaller::EInstallResult installArchive(GuessedValue<QString>&, const QString&, int) override {
    throw std::logic_error("unexpected installArchive");
  }
};

static void recognition(IPluginInstallerSimple& plugin) {
  auto probe = [&](const QStringList& files, bool expected) {
    auto tree = std::make_shared<Tree>();
    for (auto file : files) check(tree->addFile(file) != nullptr, file);
    check(plugin.isArchiveSupported(tree) == expected, "recognition: " + files.join(", "));
  };
  probe({}, false);
  probe({"fomod/info.xml"}, false);
  probe({"fomod/ModuleConfig.xml/spurious.txt"}, false);
  probe({"dir/fomod/ModuleConfig.xml", "unrelated.txt"}, false);
  probe({"FOMOD/moduleconfig.XML"}, true);
  probe({"folder/sub/fomod/ModuleConfig.xml", "folder/sub/asset"}, true);
  logLine("6 recognition probes OK");
}

static void saveTree(const IFileTree& tree, const QString& source, const QString& mod) {
  for (auto item : tree) {
    if (item->isDir()) {
      saveTree(*item->astree(), source, mod);
    } else {
      auto leaf = std::dynamic_pointer_cast<const Leaf>(item);
      check(leaf != nullptr, "missing original file");
      auto target = item->path("/");
      auto dest = safePath(mod, target);
      check(QFile::copy(source + "/" + leaf->original, dest), "copy: " + target);
      logLine("plugin selected " + target + " <- " + leaf->original);
    }
  }
}

struct DriveDialog {
  QStringList actions;
  QString failure;
  bool nested;
  bool wizard;
  bool animated = false;
  bool inspected = false;
  int ticks = 0;

  void tick() {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (++ticks > 200 || !privateDesktop()) {
      std::fprintf(stderr, "timeout or desktop mismatch\n");
      std::fflush(stderr);
      std::_Exit(8);
    }
    if (!dialog) return;
    try {
      check(dialog->objectName() == "FomodInstallerDialog",
            "unexpected dialog: " + dialog->objectName());
      check(!actions.isEmpty(), "dialog did not close");
      if (!inspected && !wizard) {
        auto choices = dialog->findChildren<QAbstractButton*>("choice");
        check(choices.size() == 2, "wrong number of choices");
        check(choices[0]->property("optionName").toString() == "Green", "expected Green first");
        for (auto* b : choices)
          check(b->isChecked() == (b->property("optionName").toString() == "Green"), "default choice");
        bool preview = false;
        for (auto* label : dialog->findChildren<QLabel*>()) {
          if (!label->inherits("ScaleLabel") || !label->isVisible()) continue;
          if (animated) {
            auto* movie = label->movie();
            check(movie && movie->state() == QMovie::Running, "preview is not playing");
            if (movie->currentFrameNumber() < 1) {
              check(ticks < 60, "preview never reached the second GIF frame");
              return;
            }
            logLine("second GIF frame: " + movie->fileName());
          } else {
            auto pixmap = label->pixmap();
            check(!pixmap.isNull(), "empty preview");
            logLine(QString("ScaleLabel visible %1x%2").arg(pixmap.width()).arg(pixmap.height()));
          }
          preview = true;
        }
        check(preview == (nested || animated), "preview visibility mismatch");
        inspected = true;
      }
      auto action = actions.takeFirst();
      for (auto* b : dialog->findChildren<QAbstractButton*>()) {
        if (action == "NoBack" && b->isVisible() && b->text() == "Back") {
          check(!b->isEnabled(), "Back enabled on the first visible step");
          logLine("Back disabled on first visible step");
          return;
        }
        if (!b->isVisible() || !b->isEnabled() || b->text() != action) continue;
        logLine("Qt click " + action);
        const bool choice = b->objectName() == "choice";
        b->click();
        if (choice) check(b->isChecked(), "selection did not stick");
        return;
      }
      check(false, "button unavailable: " + action);
    } catch (const std::exception& e) {
      if (failure.isEmpty()) failure = QString::fromUtf8(e.what());
      dialog->reject();
    }
  }
};

// Incomplete extraction means cancellation. A relative path returned for a
// complete extraction must be rejected before attempting to open a dialog.
static void failedExtractions(IPluginInstallerSimple& plugin, Organizer& org) {
  using Mode = Manager::Mode;
  for (auto mode : {Mode::Incomplete, Mode::Relative}) {
    Manager manager(org.root + "/source/FomodRoot", {});
    manager.mode = mode;
    plugin.setInstallationManager(&manager);
    plugin.onInstallationStart(org.downloadsPath() + "/FomodRoot.zip", false, nullptr);
    std::shared_ptr<IFileTree> tree = std::make_shared<Tree>();
    check(tree->addFile("fomod/ModuleConfig.xml") && plugin.isArchiveSupported(tree),
          "extraction fixture");
    auto original = tree;
    GuessedValue<QString> guessed("Extraction test", GUESS_USER);
    QString version;
    int id = -1;
    DriveDialog watchdog{{}, {}, false, false};
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&]{ watchdog.tick(); });
    timer.start(50);
    auto result = plugin.install(guessed, tree, version, id);
    timer.stop();
    const auto expected = mode == Mode::Incomplete ? IPluginInstaller::RESULT_CANCELED
                                                   : IPluginInstaller::RESULT_FAILED;
    check(watchdog.failure.isEmpty() && result == expected && manager.calls == 1 &&
          original == tree && version.isEmpty() && id == -1 && org.lookups == 0,
          "extraction failure changed the tree, returned wrong status or opened a dialog");
    plugin.onInstallationEnd(result, nullptr);
    plugin.setInstallationManager(nullptr);
    logLine(mode == Mode::Incomplete ? "incomplete extraction: canceled" :
                                       "relative extraction: rejected");
  }
}

// The manager serves valid XML padded with whitespace. Crossing a byte limit
// must not silently parse a prefix or trigger the encoding retries on disk.
static void xmlLimits(IPluginInstallerSimple& plugin, Organizer& org) {
  constexpr qsizetype moduleLimit = 16 * 1024 * 1024;
  constexpr qsizetype infoLimit = 4 * 1024 * 1024;
  const QByteArray config = "<config><requiredInstallFiles>"
      "<file source=\"base.txt\" destination=\"data/base.txt\"/>"
      "</requiredInstallFiles></config>";
  const QByteArray info = "<fomod><Version>3.7.11</Version></fomod>";
  auto probe = [&](const QString& name, const QByteArray& module, const QByteArray& details,
                   bool accepted, const QString& expectedVersion) {
    QTemporaryDir tmp(org.root + "/xml-XXXXXX");
    check(tmp.isValid(), "temporary XML fixture");
    Manager manager(tmp.filePath("input"), tmp.filePath("extracted"));
    writeFile(safePath(manager.source, "fomod/ModuleConfig.xml"), module);
    writeFile(safePath(manager.source, "fomod/info.xml"), details);
    std::shared_ptr<IFileTree> tree = std::make_shared<Tree>();
    for (auto file : {"fomod/ModuleConfig.xml", "fomod/info.xml", "base.txt"})
      check(tree->addFile(file) != nullptr, file);
    auto original = tree;
    plugin.setInstallationManager(&manager);
    plugin.onInstallationStart(tmp.filePath("probe.zip"), false, nullptr);
    GuessedValue<QString> guessed(name, GUESS_USER);
    QString version;
    int id = -1;
    DriveDialog watchdog{{}, {}, false, false};
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&]{ watchdog.tick(); });
    qApp->setProperty("mo2r.fomodPreset", QStringLiteral("{\"options\":[]}"));
    timer.start(50);
    const auto result = plugin.install(guessed, tree, version, id);
    timer.stop();
    const auto expected = accepted ? IPluginInstaller::RESULT_SUCCESS
                                   : IPluginInstaller::RESULT_FAILED;
    check(watchdog.failure.isEmpty() && result == expected && manager.calls == 1 &&
          (tree != original) == accepted && version == expectedVersion && id == -1,
          "XML probe: " + name);
    if (accepted)
      check(tree->exists("data/base.txt", FileTreeEntry::FILE), "XML selection: " + name);
    Mod mod;
    plugin.onInstallationEnd(result, accepted ? &mod : nullptr);
    plugin.setInstallationManager(nullptr);
    logLine("XML OK: " + name);
  };
  probe("oversized module", config.leftJustified(moduleLimit + 1), info, false, {});
  probe("module at limit, oversized optional info", config.leftJustified(moduleLimit),
        info.leftJustified(infoLimit + 1), true, {});
  probe("encoding retry on one line, info at limit",
        "<?xml version=\"1.0\" encoding=\"invalid-test\"?>" + config,
        info.leftJustified(infoLimit), true, "3.7.11");
}

static void exercise(IPluginInstallerSimple& plugin, Organizer& org, QString archive,
                     QString name, QStringList actions, bool cancel = false) {
  logLine("begin " + name);
  const bool nested = archive == "FomodNested";
  Manager manager(org.root + "/source/" + archive, org.root + "/temp/" + name);
  plugin.setInstallationManager(&manager);
  const auto zip = org.downloadsPath() + "/" + archive + ".zip";
  check(QFileInfo::exists(zip), zip);
  plugin.onInstallationStart(zip, false, nullptr);
  std::shared_ptr<IFileTree> tree = std::make_shared<Tree>();
  QDirIterator it(manager.source, QDir::Files, QDirIterator::Subdirectories);
  while (it.hasNext()) {
    QString file = QDir(manager.source).relativeFilePath(it.next());
    check(tree->addFile(file) != nullptr, "addFile: " + file);
  }
  check(plugin.isArchiveSupported(tree), "archive not recognized");
  const auto before = tree;
  auto lookups = org.lookups;
  GuessedValue<QString> guessed(name, GUESS_USER);
  QString version;
  int id = -1;
  const bool animated = archive.startsWith("Animated");
  DriveDialog driver{actions, {}, nested, archive == "Wizard" || archive == "History", animated};
  QTimer timer;
  QObject::connect(&timer, &QTimer::timeout, [&]{ driver.tick(); });
  timer.start(50);
  auto result = plugin.install(guessed, tree, version, id);
  timer.stop();
  check(driver.failure.isEmpty(), driver.failure);
  check(driver.actions.isEmpty(), "dialog not exercised");
  const int expectedFiles = nested ? 3 : (animated ? 2 : 1);
  check(manager.calls == 1 && manager.extracted.size() == expectedFiles, "extraction");
  check(result == (cancel ? IPluginInstaller::RESULT_CANCELED : IPluginInstaller::RESULT_SUCCESS),
        "unexpected result: " + QString::number(static_cast<int>(result)));
  check(org.lookups == lookups + (cancel ? 0 : 1), "unexpected settings lookups");
  check((before == tree) == cancel, "unexpected tree identity");
  auto folder = org.modsPath() + "/" + name;
  check(!QFileInfo::exists(folder), "mod already exists");
  if (cancel) {
    plugin.onInstallationEnd(result, nullptr);
    logLine("cancel OK; original tree retained");
  } else {
    check(static_cast<const QString&>(guessed) == name, "mod name changed");
    if (nested) check(version == "3.7.11", "unexpected version: " + version);
    Mod mod;
    plugin.onInstallationEnd(result, &mod);
    saveTree(*tree, manager.source, folder);
    writeFile(folder + "/meta.ini", ("[General]\nversion=" + version + "\n").toUtf8());
    QFile profile(org.profilePath() + "/modlist.txt");
    auto line = ("+" + name + "\n").toUtf8();
    check(profile.open(QIODevice::WriteOnly | QIODevice::Append) && profile.write(line) == line.size(),
          "modlist write");
    logLine("success " + name + " version=" + version);
  }
  plugin.setInstallationManager(nullptr);
}

int main(int argc, char** argv) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
  if (!privateDesktop() || argc != 3) return 7;
  try {
    QString run = QString::fromLocal8Bit(argv[1]);
    QString suite = QString::fromLocal8Bit(argv[2]);
    check(QRegularExpression("^run[0-9]+$").match(run).hasMatch(), "run folder invalid");
    check(suite == "smoke" || suite == "navigation", "suite invalid");
    auto base = QDir::currentPath();
    check(QFileInfo::exists(base + "/" + run + "/" + suite + ".initial"),
          "unexpected cwd or fixture");
    QString runtime = QDir::fromNativeSeparators(qEnvironmentVariable("MO2_FOMOD_RUNTIME"));
    check(QDir::isAbsolutePath(runtime), "MO2_FOMOD_RUNTIME must be absolute");
    checkModule("uibase.dll", runtime + "/uibase.dll");
    for (QString name : {"Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll"})
      checkModule(name, runtime + "/dlls/" + name);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    logLine("MO2_Pruebas, Qt " + QString(qVersion()) + ", " + run + "/" + suite);
    Organizer organizer;
    organizer.root = base + "/" + run + "/" + suite;
    check(!QFileInfo::exists(organizer.root + "/temp"), "expected fresh instance");
    QString dll = suite == "smoke" ? "plugins" : "revamped-fomod";
    QPluginLoader loader(runtime + "/" + dll + "/installer_fomod.dll");
    auto* plugin = qobject_cast<IPluginInstallerSimple*>(loader.instance());
    check(plugin != nullptr, loader.errorString());
    logLine(loader.fileName());
    check(plugin->init(&organizer) && plugin->name() == "Fomod Installer", "init");
    check(plugin->priority() == 110 && !plugin->isManualInstaller(), "priority");
    organizer.prefer = false;
    check(plugin->priority() == 90, "priority toggle");
    recognition(*plugin);
    if (suite == "smoke") {
      failedExtractions(*plugin, organizer);
      xmlLimits(*plugin, organizer);
      exercise(*plugin, organizer, "FomodRoot", "FomodRoot", {"Install"});
      exercise(*plugin, organizer, "FomodNested", "FomodNested", {"Install"});
      exercise(*plugin, organizer, "AnimatedLower", "AnimatedLower", {"Cancel"}, true);
      exercise(*plugin, organizer, "AnimatedUpper", "AnimatedUpper", {"Cancel"}, true);
    } else {
      exercise(*plugin, organizer, "Wizard", "Navigation Cancel",
               {"Blue", "Next", "Gold", "Cancel"}, true);
      exercise(*plugin, organizer, "Wizard", "Navigation Finish",
               {"Blue", "Next", "Gold", "Back", "Red", "Next", "Silver", "Install"});
      exercise(*plugin, organizer, "History", "History Finish",
               {"NoBack", "Blue", "Next", "Gold", "Back", "NoBack", "Red",
                "Next", "Silver", "Install"});
    }
    check(privateDesktop(), "private desktop changed");
    logLine("PASS " + suite);
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL %s\n", e.what());
    return 1;
  }
}
