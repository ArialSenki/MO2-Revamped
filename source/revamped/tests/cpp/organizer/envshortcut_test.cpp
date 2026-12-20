// MO2 Revamped: tests for envshortcut.cpp (not shipped): the shortcuts to programs and
// instances, the name used when another instance has the plain one, removing them and
// giving a renamed profile its new name. The Desktop and the Start menu are folders in
// the temp folder (env::setShortcutFolders), so no real shortcut is touched; the
// instances are real (instancemanager.cpp) with the program folder and the global
// settings in the temp folder.
// Build and run: coverage.ps1 -Only organizer -OnlyTests envshortcut_test
#include "envshortcut.h"

#include "executableslist.h"
#include "instancemanager.h"
#include "selfupdater.h"
#include "settings.h"
#include "testkit.h"
#include "testlog.h"

#include <utility.h>

#include <QApplication>
#include <QStandardPaths>

#include <atomic>
#include <thread>

#include <shellapi.h>
#include <shlobj.h>

void setExceptionHandlers() {}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
QString g_root, g_desktop, g_start;

// what a .lnk file holds
struct Link
{
  bool loaded = false;
  QString target, arguments, description, workingDirectory, icon;
};

Link readLink(const QString& path)
{
  Link result;
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&link)))) {
    return result;
  }
  IPersistFile* file = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) &&
      SUCCEEDED(file->Load(path.toStdWString().c_str(), STGM_READ))) {
    result.loaded = true;
    wchar_t buffer[4096] = {};
    link->GetPath(buffer, 4095, nullptr, SLGP_RAWPATH);
    result.target = QDir::fromNativeSeparators(QString::fromWCharArray(buffer));
    link->GetArguments(buffer, 4095);
    result.arguments = QString::fromWCharArray(buffer);
    link->GetDescription(buffer, 4095);
    result.description = QString::fromWCharArray(buffer);
    link->GetWorkingDirectory(buffer, 4095);
    result.workingDirectory = QDir::fromNativeSeparators(QString::fromWCharArray(buffer));
    int index = 0;
    link->GetIconLocation(buffer, 4095, &index);
    result.icon = QDir::fromNativeSeparators(QString::fromWCharArray(buffer));
  }
  if (file != nullptr) {
    file->Release();
  }
  link->Release();
  return result;
}

// a shortcut as someone else could have made it
void makeLink(const QString& path, const QString& target, const QString& arguments)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  env::Shortcut s;
  IShellLinkW* link = nullptr;
  CHECK(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&link))));
  if (link == nullptr) {
    return;
  }
  link->SetPath(QDir::toNativeSeparators(target).toStdWString().c_str());
  link->SetArguments(arguments.toStdWString().c_str());
  IPersistFile* file = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))) {
    CHECK(SUCCEEDED(file->Save(
        QDir::toNativeSeparators(path).toStdWString().c_str(), TRUE)));
    file->Release();
  }
  link->Release();
}

QStringList split(const QString& arguments)
{
  QStringList result;
  const std::wstring line = L"x " + arguments.toStdWString();
  int count               = 0;
  LPWSTR* argv            = ::CommandLineToArgvW(line.c_str(), &count);
  for (int a = 1; a < count; ++a) {
    result << QString::fromWCharArray(argv[a]);
  }
  ::LocalFree(argv);
  return result;
}

// closes the windows the shell opens by itself (a file that can't be deleted)
class NativeWatcher
{
public:
  NativeWatcher() : m_thread([this] {
    run();
  }) {}
  ~NativeWatcher()
  {
    m_stop = true;
    m_thread.join();
  }

private:
  static BOOL CALLBACK enumProc(HWND h, LPARAM)
  {
    wchar_t cls[32] = {};
    ::GetClassNameW(h, cls, 32);
    DWORD pid = 0;
    ::GetWindowThreadProcessId(h, &pid);
    if (pid == ::GetCurrentProcessId() && ::IsWindowVisible(h) &&
        (std::wcscmp(cls, L"#32770") == 0 ||
         std::wcscmp(cls, L"OperationStatusWindow") == 0)) {
      ::PostMessageW(h, WM_CLOSE, 0, 0);
      if (HWND cancel = ::GetDlgItem(h, IDCANCEL)) {
        ::PostMessageW(cancel, BM_CLICK, 0, 0);
      }
      ::Sleep(50);
    }
    return TRUE;
  }
  void run()
  {
    while (!m_stop) {
      ::EnumWindows(enumProc, 0);
      ::Sleep(15);
    }
  }
  std::atomic<bool> m_stop{false};
  std::thread m_thread;
};

// a file nobody else can open
struct Held
{
  HANDLE h;
  explicit Held(const QString& path)
      : h(::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                        GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr))
  {}
  ~Held() { ::CloseHandle(h); }
};

Executable program(const QString& title, bool ownIcon)
{
  Executable e;
  e.title(title).binaryInfo(QFileInfo(g_root + "/tools/tool.exe"));
  if (ownIcon) {
    e.flags(Executable::UseApplicationIcon);
  }
  return e;
}

QString self()
{
  return QFileInfo(qApp->applicationFilePath()).absoluteFilePath();
}

// ---------------------------------------------------------------------------------

void names()
{
  using env::Shortcut;
  CHECK(env::toString(Shortcut::None) == "none");
  CHECK(env::toString(Shortcut::Desktop) == "desktop");
  CHECK(env::toString(Shortcut::StartMenu) == "start menu");
  CHECK(env::toString(static_cast<Shortcut::Locations>(9)) == "? (9)");
}

void plain()
{
  using env::Shortcut;
  const QString target = g_root + "/tools/tool.exe";
  kit::write(target);
  kit::write(g_root + "/tools/icon.ico");

  Shortcut empty;
  kit::logHas("", true);
  CHECK(!empty.add(Shortcut::Desktop));
  CHECK(kit::logHas("shortcut: target is empty"));
  empty.target(target);
  CHECK(!empty.add(Shortcut::Desktop));
  CHECK(kit::logHas("shortcut name is empty"));
  CHECK(!empty.exists(Shortcut::Desktop));
  CHECK(!empty.remove(Shortcut::Desktop));

  Shortcut s;
  s.name("My: Tool?")
      .target(QDir::toNativeSeparators(target))
      .arguments("-a \"b c\"")
      .description("Runs it")
      .icon(QDir::toNativeSeparators(g_root + "/tools/icon.ico"), 0)
      .workingDirectory(QDir::toNativeSeparators(g_root + "/tools"));
  CHECK(!s.exists(Shortcut::Desktop));
  CHECK(s.toggle(Shortcut::Desktop));
  CHECK(s.exists(Shortcut::Desktop));
  CHECK(!s.exists(Shortcut::StartMenu));
  // characters a file name can't have are left out
  const QString path = g_desktop + "/My Tool.lnk";
  CHECK(QFileInfo::exists(path));
  const Link link = readLink(path);
  CHECK(link.loaded);
  CHECK(link.target.compare(target, Qt::CaseInsensitive) == 0);
  CHECK(link.arguments == "-a \"b c\"");
  CHECK(link.description == "Runs it");
  CHECK(link.workingDirectory.compare(g_root + "/tools", Qt::CaseInsensitive) == 0);
  CHECK(link.icon.endsWith("icon.ico"));
  CHECK(s.toggle(Shortcut::Desktop));
  CHECK(!QFileInfo::exists(path));
  kit::logHas("", true);
  CHECK(!s.remove(Shortcut::Desktop));
  CHECK(kit::logHas("file not found"));
  CHECK(s.add(Shortcut::StartMenu));
  CHECK(QFileInfo::exists(g_start + "/My Tool.lnk"));
  CHECK(s.remove(Shortcut::StartMenu));

  // only what is given
  Shortcut bare;
  bare.name("Bare").target(QDir::toNativeSeparators(target));
  CHECK(bare.add(Shortcut::Desktop));
  CHECK(readLink(g_desktop + "/Bare.lnk").description.isEmpty());

  // no such place
  kit::logHas("", true);
  CHECK(!bare.add(Shortcut::None));
  CHECK(kit::logHas("bad location"));
  CHECK(!bare.exists(Shortcut::None));
  CHECK(!bare.remove(Shortcut::None));

  // one that can't be deleted stays
  {
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(g_desktop + "/Bare.lnk").toStdWString().c_str(),
        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    NativeWatcher watcher;
    kit::logHas("", true);
    CHECK(!bare.remove(Shortcut::Desktop));
    CHECK(kit::logHas("failed to remove shortcut"));
    ::CloseHandle(held);
  }
  CHECK(bare.remove(Shortcut::Desktop));

  // Windows refuses a target this long, and a folder that isn't there
  Shortcut tooLong;
  tooLong.name("Long").target(QString(40000, QChar('x')));
  kit::logHas("", true);
  CHECK(!tooLong.add(Shortcut::Desktop));
  CHECK(kit::logHas("shortcut file was not saved"));
  env::setShortcutFolders(
      [] {
        return g_root + "/gone/desktop";
      },
      {});
  kit::logHas("", true);
  kit::write(g_root + "/gone", "a file, not a folder");
  CHECK(!bare.add(Shortcut::Desktop));
  CHECK(kit::logHas("failed to save link"));

  // Windows can't say where the folders are
  const auto fails = []() -> QString {
    throw std::runtime_error("no folder");
  };
  env::setShortcutFolders(fails, fails);
  CHECK(!bare.exists(Shortcut::Desktop));
  CHECK(!bare.add(Shortcut::StartMenu));
  env::setShortcutFolders(
      [] {
        return g_desktop;
      },
      [] {
        return g_start;
      });
}

void programs()
{
  using env::Shortcut;
  auto& instances = InstanceManager::singleton();

  // the portable instance beside the program, and a named one
  instances.overrideInstance("");
  const Executable tool = program("Edit: it", true);
  Shortcut portable(tool);
  CHECK(portable.add(Shortcut::Desktop));
  const QString plainPath = g_desktop + "/Edit it.lnk";
  const Link first        = readLink(plainPath);
  CHECK(first.arguments == "\"moshortcut://:Edit: it\"");
  CHECK(first.target.compare(self(), Qt::CaseInsensitive) == 0);
  CHECK(first.description == "Run Edit: it with ModOrganizer");
  CHECK(first.icon.endsWith("tool.exe"));
  CHECK(first.workingDirectory.compare(qApp->applicationDirPath(),
                                       Qt::CaseInsensitive) == 0);
  // again: the same one
  CHECK(portable.exists(Shortcut::Desktop));

  // another instance with the same program: its own name, neither replaces the other
  instances.overrideInstance("portable/Other");
  const Executable same = program("Edit: it", false);
  Shortcut other(same);
  CHECK(!other.exists(Shortcut::Desktop));
  CHECK(other.add(Shortcut::Desktop));
  const QString otherPath = g_desktop + "/Edit it (Other).lnk";
  CHECK(QFileInfo::exists(otherPath));
  CHECK(readLink(otherPath).arguments == "\"moshortcut://portable/Other:Edit: it\"");
  CHECK(readLink(plainPath).arguments == first.arguments);
  // its own name is kept even when the plain one is free again
  CHECK(portable.remove(Shortcut::Desktop));
  CHECK(other.exists(Shortcut::Desktop));
  CHECK(other.remove(Shortcut::Desktop));
  CHECK(!QFileInfo::exists(otherPath));
  // a plain link that isn't one of MO2's is replaced as before
  makeLink(plainPath, self(), "--help");
  CHECK(other.exists(Shortcut::Desktop));
  CHECK(other.add(Shortcut::Desktop));
  CHECK(readLink(plainPath).arguments.contains("moshortcut://portable/Other:"));
  CHECK(other.remove(Shortcut::Desktop));

  // an "(Other)" name that holds no readable link isn't taken for this instance's
  QDir().mkpath(otherPath);
  CHECK(!other.exists(Shortcut::Desktop));
  CHECK(QDir().rmdir(otherPath));

  // instances' own shortcuts
  env::Shortcut root = env::instanceShortcut(Instance(g_root + "/app", true));
  CHECK(root.add(Shortcut::StartMenu));
  const Link rootLink = readLink(g_start + "/Mod Organizer - Portable.lnk");
  CHECK(rootLink.arguments == "-i \"portable/\"");
  CHECK(rootLink.description == "Open the Portable instance in Mod Organizer");
  env::Shortcut global = env::instanceShortcut(Instance(g_root + "/global/Skyrim", false));
  CHECK(global.add(Shortcut::StartMenu));
  CHECK(readLink(g_start + "/Mod Organizer - Skyrim.lnk").arguments == "-i \"Skyrim\"");
  instances.clearOverrides();
}

void renaming()
{
  QDir(g_desktop).removeRecursively();
  QDir(g_start).removeRecursively();
  QDir().mkpath(g_desktop);
  QDir().mkpath(g_start);
  const QString app = self();
  // another copy of MO2: the same file name elsewhere
  const QString elsewhere = g_root + "/other-mo2/" + QFileInfo(app).fileName();
  kit::write(elsewhere);

  const auto desk = [](const QString& name) {
    return g_desktop + "/" + name + ".lnk";
  };
  makeLink(desk("spaced"), app, "-i Skyrim -p Old -- \"C:\\a b\\\\\" \"say \\\"hi\\\"\" \"\"");
  makeLink(desk("equals"), app, "--instance=skyrim --profile=old");
  makeLink(desk("joined"), app, "-pOld moshortcut://Skyrim:Tool");
  makeLink(desk("theirs"), app, "-i Fallout -p Old");
  makeLink(desk("their program"), app, "-p Old moshortcut://Fallout:Tool");
  makeLink(desk("other profile"), app, "-i Skyrim -p Older");
  makeLink(desk("no profile"), app, "-i Skyrim");
  makeLink(desk("no value"), app, "-i Skyrim -p");
  makeLink(desk("no arguments"), app, "");
  makeLink(desk("another program"), g_root + "/tools/tool.exe", "-i Skyrim -p Old");
  makeLink(desk("unsure"), elsewhere, "-p Old");
  kit::write(desk("broken"), "not a shortcut");
  // folders of the desktop aren't searched, the Start menu's are
  makeLink(g_desktop + "/folder/deep.lnk", app, "-i Skyrim -p Old");
  makeLink(g_start + "/folder/deep.lnk", app, "-i Skyrim -p Old");
  makeLink(g_start + "/locked.lnk", app, "-i Skyrim -p Old");
  CHECK(::SetFileAttributesW(
      QDir::toNativeSeparators(g_start + "/locked.lnk").toStdWString().c_str(),
      FILE_ATTRIBUTE_READONLY));

  const Instance skyrim(g_root + "/global/Skyrim", false);
  const auto result = env::renameProfileInShortcuts(skyrim, "Old", "New name");
  const auto names  = [](const QStringList& paths) {
    QStringList out;
    for (const QString& p : paths) {
      out << QFileInfo(p).completeBaseName();
    }
    out.sort();
    return out;
  };
  CHECK(names(result.updated) == QStringList({"deep", "equals", "joined", "spaced"}));
  CHECK(names(result.failed) == QStringList{"locked"});
  CHECK(names(result.unsure) == QStringList{"unsure"});
  CHECK(split(readLink(desk("spaced")).arguments) ==
        QStringList({"-i", "Skyrim", "-p", "New name", "--", "C:\\a b\\", "say \"hi\"",
                     ""}));
  CHECK(split(readLink(desk("equals")).arguments) ==
        QStringList({"--instance=skyrim", "--profile=New name"}));
  CHECK(split(readLink(desk("joined")).arguments) ==
        QStringList({"-pNew name", "moshortcut://Skyrim:Tool"}));
  CHECK(readLink(desk("theirs")).arguments == "-i Fallout -p Old");
  CHECK(readLink(desk("unsure")).arguments == "-p Old");
  CHECK(readLink(g_desktop + "/folder/deep.lnk").arguments == "-i Skyrim -p Old");
  ::SetFileAttributesW(
      QDir::toNativeSeparators(g_start + "/locked.lnk").toStdWString().c_str(),
      FILE_ATTRIBUTE_NORMAL);

  // the portable instance beside the program: this program's links without an
  // instance are its own; another copy's stay unsure
  makeLink(desk("beside"), app, "-p Old");
  const Instance beside(g_root + "/app", true);
  const auto own = env::renameProfileInShortcuts(beside, "Old", "Mine");
  CHECK(names(own.updated) == QStringList{"beside"});
  CHECK(names(own.unsure) == QStringList{"unsure"});
  CHECK(readLink(desk("beside")).arguments == "-p Mine");
  // named by the command line's name
  makeLink(desk("by id"), app, "-i portable/ -p Mine");
  CHECK(names(env::renameProfileInShortcuts(beside, "mine", "Third").updated) ==
        QStringList({"beside", "by id"}));

  // folders that aren't known, or none at all
  env::setShortcutFolders(
      []() -> QString {
        throw std::runtime_error("no desktop");
      },
      []() -> QString {
        throw std::runtime_error("no start menu");
      });
  CHECK(env::renameProfileInShortcuts(skyrim, "Third", "x").updated.isEmpty());
  env::setShortcutFolders(
      [] {
        return QString();
      },
      [] {
        return QString();
      });
  CHECK(env::renameProfileInShortcuts(skyrim, "Third", "x").updated.isEmpty());
  // a link another program holds can't be read: left alone, the others still change
  env::setShortcutFolders(
      [] {
        return g_desktop;
      },
      [] {
        return g_start;
      });
  {
    Held held(desk("beside"));
    CHECK(names(env::renameProfileInShortcuts(beside, "Third", "x").updated) ==
          QStringList{"by id"});
  }
  CHECK(readLink(desk("beside")).arguments == "-p Third");
}

}  // namespace

int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  kit::redirect(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("envshortcut_test");
  g_root    = kit::scratch("envshortcut");
  g_desktop = g_root + "/desktop";
  g_start   = g_root + "/startmenu";
  QDir().mkpath(g_desktop);
  QDir().mkpath(g_start);
  QDir().mkpath(g_root + "/global/Skyrim");
  // the program folder holds a portable instance, and a named one beside it
  kit::write(g_root + "/app/ModOrganizer.ini", "[General]\n");
  kit::write(g_root + "/app/PortableInstances/Other/ModOrganizer.ini", "[General]\n");
  InstanceManager::setApplicationDirectory(g_root + "/app");
  GlobalSettings::setApplicationDirectory(g_root + "/app");
  env::setShortcutFolders(
      [] {
        return g_desktop;
      },
      [] {
        return g_start;
      });

  names();
  plain();
  programs();
  renaming();
  return kit::finish("envshortcut_test");
}
