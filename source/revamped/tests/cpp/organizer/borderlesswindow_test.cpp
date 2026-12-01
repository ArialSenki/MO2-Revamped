// MO2 Revamped: tests for the Run menu's borderless window (borderlesswindow.cpp) (not
// shipped): which games have it, the DLL for the games whose window MO2 changes, the
// [Display] keys written and put back, a size the screen can't show, the records the
// instances share, and the watcher that takes the frame off the game's window.
// borderlesswindow.cpp is part of this source, with stand-ins for the core, the profile,
// the settings and the game; the screen, its display modes, the clock and (for a game run
// as administrator) the style change are answered by the test where it says so. The
// "games" are copies of this exe that only show windows. The watcher looks at every window
// of its desktop, so those tests run only away from the user's one (coverage.ps1 runs
// this on a private desktop).
// Build and run: coverage.ps1 -Only organizer -OnlyTests borderlesswindow_test
#include "testkit.h"
#include "testlog.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <typeindex>
#include <vector>

#include <Windows.h>

// ---- what the test answers for Windows ------------------------------------------------

namespace seam
{
// a screen of this size at 0,0, in place of the real one
bool fakeScreen = false;
int screenW     = 1920;
int screenH     = 1080;
// the full screen modes of that screen
std::vector<std::pair<int, int>> modes;
std::atomic<ULONGLONG> later{0};
std::atomic<bool> refuseStyle{false};

BOOL monitorInfo(HMONITOR monitor, LPMONITORINFO info)
{
  if (fakeScreen) {
    info->rcMonitor = RECT{0, 0, screenW, screenH};
    info->rcWork    = info->rcMonitor;
    return TRUE;
  }
  return ::GetMonitorInfoW(monitor, info);
}

BOOL displayModes(LPCWSTR device, DWORD i, DEVMODEW* mode)
{
  if (fakeScreen) {
    if (i >= modes.size()) {
      return FALSE;
    }
    mode->dmPelsWidth  = modes[i].first;
    mode->dmPelsHeight = modes[i].second;
    return TRUE;
  }
  return ::EnumDisplaySettingsW(device, i, mode);
}

ULONGLONG ticks()
{
  return ::GetTickCount64() + later.load();
}

LONG_PTR setWindowLong(HWND window, int index, LONG_PTR value)
{
  if (refuseStyle.load()) {
    SetLastError(ERROR_ACCESS_DENIED);
    return 0;
  }
  return ::SetWindowLongPtrW(window, index, value);
}

// the thread the watcher waits on, and the messages posted to it that it hands on
std::atomic<DWORD> watcherThread{0};
std::atomic<int> dispatched{0};
constexpr UINT Stranger = WM_APP + 77;

UINT_PTR setTimer(HWND window, UINT_PTR id, UINT period, TIMERPROC function)
{
  watcherThread = ::GetCurrentThreadId();
  return ::SetTimer(window, id, period, function);
}

LRESULT dispatchMessage(const MSG* message)
{
  if (message->message == Stranger) {
    ++dispatched;
  }
  return ::DispatchMessageW(message);
}
}  // namespace seam

// ---- stand-ins for the program --------------------------------------------------------

#define ORGANIZERCORE_H
#define MO2_GAME_FEATURES_H
#define PROFILE_H
#define SETTINGS_H
#define IPLUGINGAME_H
#define UIBASE_GAMEFEATURES_SCRIPTEXTENDER

namespace MOBase
{
class IPluginGame
{
public:
  QString shortName;
  QString folder;
  QStringList inis;
  QString binary;
  QString gameShortName() const { return shortName; }
  QStringList iniFiles() const { return inis; }
  QDir gameDirectory() const { return QDir(folder); }
  QString binaryName() const { return binary; }
};

class ScriptExtender
{
public:
  QString loader;
  QString loaderName() const { return loader; }
};
}  // namespace MOBase

class GameFeatures
{
public:
  std::shared_ptr<MOBase::ScriptExtender> extender;
  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    return extender;
  }
};

class Settings
{
public:
  QString file;
  QString filename() const { return file; }
};

class GlobalSettings
{
public:
  static inline QString folder;
  static QString directory() { return folder; }
};

class Profile
{
public:
  QString folder;
  mutable QString asked;
  QString absoluteIniFilePath(const QString& name) const
  {
    asked = name;
    return folder + "/" + name;
  }
};

class OrganizerCore
{
public:
  MOBase::IPluginGame* game = nullptr;
  Profile* profile          = nullptr;
  GameFeatures features;
  Settings instance;
  MOBase::IPluginGame* managedGame() const { return game; }
  Profile* currentProfile() const { return profile; }
  const GameFeatures& gameFeatures() const { return features; }
  Settings& settings() { return instance; }
};

#define GetMonitorInfoW seam::monitorInfo
#define EnumDisplaySettingsW seam::displayModes
#define GetTickCount64 seam::ticks
#define SetWindowLongPtrW seam::setWindowLong
#define SetTimer seam::setTimer
#define DispatchMessageW seam::dispatchMessage

#include "borderlesswindow.cpp"

#undef SetTimer
#undef DispatchMessageW

#undef GetMonitorInfoW
#undef EnumDisplaySettingsW
#undef GetTickCount64
#undef SetWindowLongPtrW

namespace
{
// ---- the stand-in game: windows of every kind -----------------------------------------

constexpr UINT FrameAgain = WM_APP + 1;
constexpr DWORD GameStyle = WS_OVERLAPPEDWINDOW | WS_VISIBLE;

LRESULT CALLBACK gameProc(HWND window, UINT message, WPARAM w, LPARAM l)
{
  if (message == FrameAgain) {
    // the game sizes its window and gives it its frame back
    SetWindowLongPtrW(window, GWL_STYLE, GameStyle);
    SetWindowPos(window, nullptr, 40, 40, 800, 600, SWP_FRAMECHANGED | SWP_NOZORDER);
    return 0;
  }
  if (message == WM_CLOSE) {
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(window, message, w, l);
}

// --game <title prefix> <kind>: "frame" a framed main window among others that aren't it,
// "popup" one that has no frame
int runGame(const std::wstring& prefix, const std::wstring& kind)
{
  for (const wchar_t* name : {L"Mo2rTestGame", L"ConsoleWindowClass"}) {
    WNDCLASSW c{};
    c.lpfnWndProc   = gameProc;
    c.hInstance     = GetModuleHandleW(nullptr);
    c.lpszClassName = name;
    RegisterClassW(&c);
  }
  auto make = [&](const wchar_t* windowClass, const wchar_t* title, DWORD style, int w,
                  int h, HWND owner = nullptr) {
    return CreateWindowExW(0, windowClass, (prefix + title).c_str(), style, 30, 30, w, h,
                           owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  };
  if (kind == L"popup") {
    make(L"Mo2rTestGame", L"main", WS_POPUP | WS_VISIBLE, 640, 480);
  } else {
    make(L"ConsoleWindowClass", L"console", GameStyle, 900, 700);
    make(L"#32770", L"message", GameStyle, 900, 700);
    make(L"Mo2rTestGame", L"hidden", WS_OVERLAPPEDWINDOW, 900, 700);
    make(L"Mo2rTestGame", L"narrow", GameStyle, 200, 600);
    make(L"Mo2rTestGame", L"low", GameStyle, 600, 200);
    const HWND main = make(L"Mo2rTestGame", L"main", GameStyle, 800, 600);
    make(L"Mo2rTestGame", L"owned", GameStyle, 900, 700, main);
    // a control: events of a window that isn't a top-level one
    CreateWindowExW(0, L"STATIC", L"inside", WS_CHILD | WS_VISIBLE, 5, 5, 400, 300, main,
                    nullptr, GetModuleHandleW(nullptr), nullptr);
  }
  // left on its own, it still ends
  SetTimer(nullptr, 0, 60000, nullptr);
  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.hwnd == nullptr && message.message == WM_TIMER) {
      break;
    }
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  return 0;
}

bool waitFor(const std::function<bool()>& done, int ms = 8000)
{
  const ULONGLONG end = GetTickCount64() + ms;
  while (!done()) {
    if (GetTickCount64() > end) {
      return false;
    }
    Sleep(20);
  }
  return true;
}

struct Game
{
  std::wstring prefix;
  PROCESS_INFORMATION process{};
  bool started = false;

  Game(const QString& exe, const wchar_t* kind)
  {
    static int count = 0;
    prefix = L"mo2r-borderless-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
             std::to_wstring(++count) + L"-";
    std::wstring line = L"\"" + QDir::toNativeSeparators(exe).toStdWString() +
                        L"\" --game " + prefix + L" " + kind;
    STARTUPINFOW si{};
    si.cb   = sizeof(si);
    started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &process) != FALSE;
  }
  ~Game()
  {
    end();
    if (process.hProcess) {
      CloseHandle(process.hProcess);
      CloseHandle(process.hThread);
    }
  }
  HWND window(const wchar_t* title) const
  {
    return FindWindowW(nullptr, (prefix + title).c_str());
  }
  bool waitShown() const
  {
    return waitFor([&] {
      const HWND main = window(L"main");
      return main != nullptr && IsWindowVisible(main);
    });
  }
  bool framed(const wchar_t* title) const
  {
    return (GetWindowLongPtrW(window(title), GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
  }
  // the main window has no frame and covers its monitor
  bool borderless() const
  {
    const HWND main = window(L"main");
    if (main == nullptr) {
      return false;
    }
    const LONG_PTR style = GetWindowLongPtrW(main, GWL_STYLE);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(main, MONITOR_DEFAULTTONEAREST), &monitor);
    RECT r{};
    GetWindowRect(main, &r);
    return (style & (WS_CAPTION | WS_THICKFRAME)) == 0 && (style & WS_POPUP) != 0 &&
           EqualRect(&r, &monitor.rcMonitor);
  }
  void end()
  {
    if (started) {
      if (const HWND main = window(L"main")) {
        PostMessageW(main, WM_CLOSE, 0, 0);
      }
      if (WaitForSingleObject(process.hProcess, 8000) != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 1);
      }
      started = false;
    }
  }
};

// ---- prepareLaunch ----------------------------------------------------------------------

QString readKey(const QString& ini, const char* key)
{
  wchar_t buffer[256]{};
  GetPrivateProfileStringW(L"Display", QString(key).toStdWString().c_str(), L"(none)",
                           buffer, 256, ini.toStdWString().c_str());
  return QString::fromWCharArray(buffer);
}

void writeIniFile(const QString& path, const QStringList& lines)
{
  QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  QFile::remove(path);
  kit::write(path, ("[General]\r\nsLanguage=en\r\n[Display]\r\n" + lines.join("\r\n") +
                    "\r\n")
                       .toUtf8());
}

void setReadOnly(const QString& path, bool on)
{
  QFile::setPermissions(path, on ? QFileDevice::ReadOwner | QFileDevice::ReadUser
                                 : QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                       QFileDevice::ReadUser | QFileDevice::WriteUser);
}

// another program holds the file: it can be read, not written
struct Held
{
  HANDLE file;
  explicit Held(const QString& path)
      : file(CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                         GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr))
  {}
  ~Held() { CloseHandle(file); }
};

struct World
{
  QString root;
  MOBase::IPluginGame game;
  Profile profile;
  OrganizerCore core;

  explicit World(const char* shortName, const QString& name)
  {
    root = kit::scratch("borderless-" + name);
    QDir().mkpath(root + "/game");
    QDir().mkpath(root + "/profile");
    QDir().mkpath(root + "/global");
    GlobalSettings::folder = root + "/global";
    game.shortName         = shortName;
    game.folder            = root + "/game";
    game.binary            = "binary.exe";
    profile.folder         = root + "/profile";
    core.game              = &game;
    core.profile           = &profile;
    core.instance.file     = root + "/ModOrganizer.ini";
    seam::fakeScreen       = true;
    seam::screenW          = 1920;
    seam::screenH          = 1080;
    seam::modes            = {{1280, 720}, {1920, 1080}, {3840, 2160}};
    kit::logLines().clear();
  }

  QString ini(const char* name) const { return profile.folder + "/" + name; }
  QString store() const { return root + "/global/MO2-Revamped-Borderless.ini"; }
  QStringList records() const
  {
    QSettings s(store(), QSettings::IniFormat);
    s.beginGroup("BorderlessSaved");
    return s.childKeys();
  }
  bool launch(const QString& exe)
  {
    return BorderlessWindow::prepareLaunch(core, QFileInfo(root + "/game/" + exe));
  }
};

void testGames()
{
  World w("SkyrimSE", "games");
  struct Case
  {
    const char* name;
    const char* ini;
    const char* exe;
    bool native;
  };
  const Case cases[] = {
      {"SkyrimSE", "skyrimprefs.ini", "SkyrimSE.exe", true},
      {"EnderalSE", "enderalprefs.ini", "SkyrimSE.exe", true},
      {"Fallout4", "fallout4prefs.ini", "Fallout4.exe", true},
      {"Skyrim", "skyrimprefs.ini", "TESV.exe", false},
      {"Enderal", "enderalprefs.ini", "TESV.exe", false},
      {"Fallout3", "falloutprefs.ini", "Fallout3.exe", false},
      {"FalloutNV", "falloutprefs.ini", "FalloutNV.exe", false},
      {"TTW", "falloutprefs.ini", "FalloutNV.exe", false},
      {"Oblivion", "oblivion.ini", "Oblivion.exe", false},
      {"Nehrim", "oblivion.ini", "Oblivion.exe", false},
  };
  const QString dll = QCoreApplication::applicationDirPath() +
                      "/borderless/mo2r_borderless.dll";
  QFile::remove(dll);
  for (const Case& c : cases) {
    w.game.shortName = c.name;
    CHECK(BorderlessWindow::supported(&w.game));
    w.profile.asked.clear();
    w.launch("launcher.exe");
    CHECK(w.profile.asked == c.ini);

    // without MO2's DLL the border comes off from outside
    kit::logLines().clear();
    CHECK(!BorderlessWindow::forcedLibrary(&w.game).has_value());
    CHECK(kit::logHas("is missing") == !c.native);
    kit::write(dll);
    const auto library = BorderlessWindow::forcedLibrary(&w.game);
    CHECK(library.has_value() == !c.native);
    if (library) {
      CHECK(library->first == c.exe);
      CHECK(library->second == QDir::toNativeSeparators(dll));
    }
    QFile::remove(dll);
  }

  // the game's own spelling of the INI
  w.game.shortName = "SkyrimSE";
  w.game.inis      = {"Skyrim.ini", "SkyrimPrefs.ini"};
  w.launch("launcher.exe");
  CHECK(w.profile.asked == "SkyrimPrefs.ini");

  w.game.shortName = "Starfield";
  CHECK(!BorderlessWindow::supported(&w.game));
  CHECK(!BorderlessWindow::supported(nullptr));
  CHECK(!BorderlessWindow::forcedLibrary(&w.game).has_value());
  CHECK(!BorderlessWindow::forcedLibrary(nullptr).has_value());
  w.profile.asked.clear();
  CHECK(!w.launch("Starfield.exe"));
  CHECK(w.profile.asked.isEmpty());
  w.core.game = nullptr;
  CHECK(!w.launch("SkyrimSE.exe"));
  w.core.game      = &w.game;
  w.game.shortName = "SkyrimSE";
  w.core.profile   = nullptr;
  CHECK(!w.launch("SkyrimSE.exe"));
}

void testOption()
{
  World w("SkyrimSE", "option");
  CHECK(!BorderlessWindow::enabled(w.core));
  BorderlessWindow::setEnabled(w.core, true);
  CHECK(kit::logHas("borderless window on"));
  CHECK(BorderlessWindow::enabled(w.core));
  BorderlessWindow::setEnabled(w.core, false);
  CHECK(kit::logHas("borderless window off"));
  CHECK(!BorderlessWindow::enabled(w.core));
}

// a game that does it itself: the keys, then the values from before
void testNative()
{
  World w("SkyrimSE", "native");
  const QString ini = w.ini("skyrimprefs.ini");
  BorderlessWindow::setEnabled(w.core, true);

  // the first start: the game writes its own INI
  CHECK(!w.launch("SkyrimSE.exe"));
  CHECK(kit::logHas("isn't there yet"));
  CHECK(!QFileInfo::exists(ini));
  kit::write(ini, "");
  CHECK(!w.launch("SkyrimSE.exe"));
  CHECK(kit::logHas("isn't there yet"));
  CHECK(QFileInfo(ini).size() == 0);

  writeIniFile(ini, {"bFull Screen=1", "iSize W=1280", "iSize H=720", "iAdapter=0"});
  // not the game: its launcher, a tool, or the game's name somewhere else
  CHECK(!w.launch("SkyrimSELauncher.exe"));
  CHECK(!BorderlessWindow::prepareLaunch(w.core,
                                         QFileInfo(w.root + "/tools/SkyrimSE.exe")));
  CHECK(readKey(ini, "bFull Screen") == "1");
  CHECK(w.records().isEmpty());

  CHECK(!w.launch("skyrimse.EXE"));
  CHECK(kit::logHas("set to 1920x1080, borderless"));
  CHECK(readKey(ini, "bFull Screen") == "0");
  CHECK(readKey(ini, "iSize W") == "1920");
  CHECK(readKey(ini, "iSize H") == "1080");
  CHECK(readKey(ini, "bBorderless") == "1");
  CHECK(readKey(ini, "iLocation X") == "(none)");
  CHECK(readKey(ini, "iAdapter") == "0");
  CHECK(w.records().size() == 1);

  // again: the values from before are still the ones kept
  CHECK(!w.launch("SkyrimSE.exe"));
  CHECK(w.records().size() == 1);

  BorderlessWindow::setEnabled(w.core, false);
  CHECK(!w.launch("SkyrimSE.exe"));
  CHECK(kit::logHas("has its display settings back"));
  CHECK(readKey(ini, "bFull Screen") == "1");
  CHECK(readKey(ini, "iSize W") == "1280");
  CHECK(readKey(ini, "iSize H") == "720");
  // a key the INI didn't have is gone again
  CHECK(readKey(ini, "bBorderless") == "(none)");
  CHECK(readKey(ini, "iAdapter") == "0");
  CHECK(w.records().isEmpty());
}

// the script extender and the plugin's own program start the game too
void testStartsTheGame()
{
  World w("Oblivion", "starts");
  const QString ini = w.ini("oblivion.ini");
  writeIniFile(ini, {"iSize W=800", "iSize H=600"});
  BorderlessWindow::setEnabled(w.core, true);

  CHECK(!w.launch("OblivionLauncher.exe"));
  CHECK(!w.launch("obse_loader.exe"));
  CHECK(w.launch("Oblivion.exe"));
  CHECK(w.launch("binary.exe"));
  w.core.features.extender         = std::make_shared<MOBase::ScriptExtender>();
  w.core.features.extender->loader = "obse_loader.exe";
  CHECK(w.launch("OBSE_Loader.exe"));
  w.game.binary.clear();
  w.core.features.extender->loader.clear();
  CHECK(!w.launch("obse_loader.exe"));
  CHECK(w.launch("Oblivion.exe"));
}

// a game MO2 takes the frame off: a window of the screen's size at its corner
void testForced()
{
  World w("FalloutNV", "forced");
  const QString ini = w.ini("falloutprefs.ini");
  writeIniFile(ini, {"bFull Screen=1", "iSize W=1280", "iSize H=720", "iLocation X=100"});
  BorderlessWindow::setEnabled(w.core, true);

  CHECK(w.launch("FalloutNV.exe"));
  CHECK(kit::logHas("set to 1920x1080, windowed"));
  CHECK(readKey(ini, "bFull Screen") == "0");
  CHECK(readKey(ini, "iSize W") == "1920");
  CHECK(readKey(ini, "iSize H") == "1080");
  CHECK(readKey(ini, "iLocation X") == "0");
  CHECK(readKey(ini, "iLocation Y") == "0");
  CHECK(readKey(ini, "bBorderless") == "(none)");

  BorderlessWindow::setEnabled(w.core, false);
  CHECK(!w.launch("FalloutNV.exe"));
  CHECK(readKey(ini, "bFull Screen") == "1");
  CHECK(readKey(ini, "iLocation X") == "100");
  CHECK(readKey(ini, "iLocation Y") == "(none)");
}

void testCantWrite()
{
  World w("FalloutNV", "cantwrite");
  const QString ini = w.ini("falloutprefs.ini");
  writeIniFile(ini, {"bFull Screen=1", "iSize W=1280", "iSize H=720"});
  BorderlessWindow::setEnabled(w.core, true);

  setReadOnly(ini, true);
  CHECK(!w.launch("FalloutNV.exe"));
  CHECK(kit::logHas("is read-only"));
  CHECK(readKey(ini, "bFull Screen") == "1");
  CHECK(w.records().isEmpty());
  setReadOnly(ini, false);

  {
    Held held(ini);
    CHECK(!w.launch("FalloutNV.exe"));
    CHECK(kit::logHas("can't write bFull Screen"));
  }
  CHECK(readKey(ini, "bFull Screen") == "1");
  CHECK(w.launch("FalloutNV.exe"));

  // turned off while the INI can't be written: kept for the next start
  BorderlessWindow::setEnabled(w.core, false);
  {
    Held held(ini);
    CHECK(!w.launch("FalloutNV.exe"));
    CHECK(kit::logHas("can't write"));
  }
  CHECK(readKey(ini, "bFull Screen") == "0");
  CHECK(w.records().size() == 1);
  CHECK(!w.launch("FalloutNV.exe"));
  CHECK(readKey(ini, "bFull Screen") == "1");
  CHECK(w.records().isEmpty());
}

void testSeveralInis()
{
  World w("FalloutNV", "several");
  const QString first  = w.ini("falloutprefs.ini");
  const QString second = w.root + "/second/falloutprefs.ini";
  const QString third  = w.root + "/third/falloutprefs.ini";
  const QStringList own{"bFull Screen=1", "iSize W=1280", "iSize H=720"};
  writeIniFile(first, own);
  BorderlessWindow::setEnabled(w.core, true);
  CHECK(w.launch("FalloutNV.exe"));

  // a profile that took a copy of the changed INI has the first one's own values
  writeIniFile(second, {"bFull Screen=0", "iSize W=1920", "iSize H=1080", "iLocation X=0",
                        "iLocation Y=0"});
  w.profile.folder = w.root + "/second";
  CHECK(w.launch("FalloutNV.exe"));
  // one with values of its own keeps those
  writeIniFile(third, {"bFull Screen=0", "iSize W=800", "iSize H=600"});
  w.profile.folder = w.root + "/third";
  CHECK(w.launch("FalloutNV.exe"));
  CHECK(w.records().size() == 3);

  // another game's record stays when this one's option goes off
  {
    QSettings s(w.store(), QSettings::IniFormat);
    s.setValue("BorderlessSaved/other",
               QStringList{w.root + "/other/oblivion.ini", "iSize W=1"});
    s.setValue("BorderlessSaved/gone",
               QStringList{w.root + "/gone/falloutprefs.ini", "iSize W=1"});
  }
  BorderlessWindow::setEnabled(w.core, false);
  CHECK(!w.launch("FalloutNV.exe"));
  CHECK(readKey(first, "iSize W") == "1280" && readKey(first, "bFull Screen") == "1");
  CHECK(readKey(second, "iSize W") == "1280" && readKey(second, "bFull Screen") == "1");
  CHECK(readKey(second, "iLocation X") == "(none)");
  CHECK(readKey(third, "iSize W") == "800" && readKey(third, "bFull Screen") == "0");
  // the record of an INI that is gone goes too
  CHECK(w.records() == QStringList{"other"});
  CHECK(!QFileInfo::exists(w.root + "/gone/falloutprefs.ini"));
}

// records an earlier build kept, in the instance or without some key
void testOlderRecords()
{
  World w("FalloutNV", "older");
  const QString ini = w.ini("falloutprefs.ini");
  writeIniFile(ini, {"bFull Screen=0", "iSize W=1920", "iSize H=1080", "iLocation X=7"});
  BorderlessWindow::setEnabled(w.core, true);
  const QString key = savedKey(ini);
  {
    QSettings s(w.core.instance.file, QSettings::IniFormat);
    s.setValue("BorderlessSaved/" + key,
               QStringList{ini, "bFull Screen=1", "iSize W=1280", "iSize H=720"});
    s.setValue("BorderlessSaved/kept", QStringList{w.root + "/a/oblivion.ini"});
    QSettings shared(w.store(), QSettings::IniFormat);
    shared.setValue("BorderlessSaved/kept", QStringList{w.root + "/b/oblivion.ini"});
  }
  CHECK(w.launch("FalloutNV.exe"));
  {
    QSettings s(w.core.instance.file, QSettings::IniFormat);
    CHECK(!s.childGroups().contains("BorderlessSaved"));
    CHECK(s.value("Settings/borderless_window").toBool());
    QSettings shared(w.store(), QSettings::IniFormat);
    // the shared record wins
    CHECK(shared.value("BorderlessSaved/kept").toStringList() ==
          QStringList{w.root + "/b/oblivion.ini"});
    const QStringList record = shared.value("BorderlessSaved/" + key).toStringList();
    CHECK(record.value(2) == "iSize W=1280");
    CHECK(record.contains("iLocation X=7"));
    CHECK(record.size() == 6);
  }
  BorderlessWindow::setEnabled(w.core, false);
  CHECK(!w.launch("FalloutNV.exe"));
  CHECK(readKey(ini, "iSize W") == "1280");
  CHECK(readKey(ini, "iLocation X") == "7");
  CHECK(readKey(ini, "iLocation Y") == "(none)");
}

// a size the screen can't show, with the option off and for the launcher too
void testFitToScreen()
{
  World w("FalloutNV", "fit");
  const QString ini = w.ini("falloutprefs.ini");

  // nothing to fit
  CHECK(!w.launch("FalloutNVLauncher.exe"));
  CHECK(!QFileInfo::exists(ini));
  kit::write(ini, "");
  w.launch("FalloutNVLauncher.exe");
  CHECK(QFileInfo(ini).size() == 0);

  const auto sizeAfter = [&](const char* full, const char* width, const char* height) {
    writeIniFile(ini, {QString("bFull Screen=") + full, QString("iSize W=") + width,
                       QString("iSize H=") + height});
    w.launch("FalloutNVLauncher.exe");
    return readKey(ini, "iSize W") + "x" + readKey(ini, "iSize H");
  };
  CHECK(sizeAfter("0", "2560", "1440") == "1920x1080");
  CHECK(kit::logHas("it is now 1920x1080"));
  CHECK(sizeAfter("0", "1920", "1200") == "1920x1080");
  CHECK(sizeAfter("0", "1920", "1080") == "1920x1080");
  CHECK(sizeAfter("0", "1000", "700") == "1000x700");
  // full screen: a mode the screen has stays, also a larger one
  CHECK(sizeAfter("1", "3840", "2160") == "3840x2160");
  CHECK(sizeAfter("1", "1280", "720") == "1280x720");
  CHECK(sizeAfter("1", "1000", "700") == "1920x1080");
  // what isn't a size is the game's business
  CHECK(sizeAfter("0", "wide", "1440") == "widex1440");
  CHECK(sizeAfter("0", "2560", "") == "2560x");
  CHECK(sizeAfter("0", "0", "1440") == "0x1440");
  CHECK(sizeAfter("0", "2560", "-1") == "2560x-1");
  // no screen to speak of
  seam::screenW = 0;
  CHECK(sizeAfter("0", "2560", "1440") == "2560x1440");
  seam::screenW = 1920;
  seam::screenH = 0;
  CHECK(sizeAfter("0", "2560", "1440") == "2560x1440");
  seam::screenH = 1080;

  writeIniFile(ini, {"iSize W=2560", "iSize H=1440"});
  setReadOnly(ini, true);
  kit::logLines().clear();
  w.launch("FalloutNVLauncher.exe");
  CHECK(kit::logHas("and it is read-only"));
  CHECK(readKey(ini, "iSize W") == "2560");
  setReadOnly(ini, false);
  {
    Held held(ini);
    kit::logLines().clear();
    w.launch("FalloutNVLauncher.exe");
    CHECK(!kit::logHas("it is now"));
  }
  CHECK(readKey(ini, "iSize W") == "2560");

  // the real screen and its modes
  seam::fakeScreen = false;
  CHECK(sizeAfter("0", "30000", "20000") != "30000x20000");
  CHECK(sizeAfter("1", "30000", "20000") != "30000x20000");
  const QString real = QString("%1x%2")
                           .arg(GetSystemMetrics(SM_CXSCREEN))
                           .arg(GetSystemMetrics(SM_CYSCREEN));
  CHECK(sizeAfter("0", "30000", "20000") == real);
}

// the values put back are from a larger screen than the one there now
void testRestoredSizeFits()
{
  World w("FalloutNV", "restorefit");
  const QString ini = w.ini("falloutprefs.ini");
  seam::screenW = 2560;
  seam::screenH = 1440;
  writeIniFile(ini, {"bFull Screen=0", "iSize W=2560", "iSize H=1440"});
  BorderlessWindow::setEnabled(w.core, true);
  CHECK(w.launch("FalloutNV.exe"));

  seam::screenW = 1920;
  seam::screenH = 1080;
  BorderlessWindow::setEnabled(w.core, false);
  CHECK(!w.launch("FalloutNV.exe"));
  CHECK(readKey(ini, "iSize W") == "1920");
  CHECK(readKey(ini, "iSize H") == "1080");
  CHECK(w.records().isEmpty());
}

// ---- the watcher --------------------------------------------------------------------------

bool onUsersDesktop()
{
  wchar_t name[256]{};
  DWORD needed = 0;
  if (!GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name,
                                 sizeof(name), &needed)) {
    return true;
  }
  return _wcsicmp(name, L"Default") == 0;
}

// the watcher's thread leaves within a tick of the game's end
void letTheWatcherEnd()
{
  Sleep(1500);
}

void testWatcher()
{
  // it looks at every window of its desktop: not on the one in front of the user
  const bool away = !onUsersDesktop();
  CHECK(away);
  if (!away) {
    return;
  }
  const QString folder = kit::scratch("borderless-game");
  const QString exe    = folder + "/Oblivion.exe";
  CHECK(QFile::copy(QCoreApplication::applicationFilePath(), exe));
  seam::fakeScreen = false;

  MOBase::IPluginGame game;
  game.shortName = "Oblivion";
  MOBase::IPluginGame native;
  native.shortName = "SkyrimSE";

  // no watcher for the games that do it themselves, nor without a game
  BorderlessWindow::watchGameWindow(nullptr);
  BorderlessWindow::watchGameWindow(&native);

  // another program's window, there all along: it is never touched
  const QString otherExe = folder + "/Other.exe";
  CHECK(QFile::copy(QCoreApplication::applicationFilePath(), otherExe));
  Game other(otherExe, L"frame");
  CHECK(other.waitShown());

  // the window shows after the watcher started
  kit::logLines().clear();
  BorderlessWindow::watchGameWindow(&game);
  // a second start while it waits uses the same watcher
  BorderlessWindow::watchGameWindow(&game);
  Sleep(300);
  {
    Game child(exe, L"frame");
    CHECK(child.started);
    CHECK(child.waitShown());
    CHECK(waitFor([&] { return child.borderless(); }));
    // the others keep their frames
    Sleep(1200);
    for (const wchar_t* title :
         {L"console", L"message", L"hidden", L"narrow", L"low", L"owned"}) {
      CHECK(child.window(title) != nullptr);
      CHECK(child.framed(title));
    }
    CHECK(other.framed(L"main"));
    // the game puts the frame back: it comes off again
    for (int i = 0; i < 2; ++i) {
      PostMessageW(child.window(L"main"), FrameAgain, 0, 0);
      Sleep(50);
      CHECK(waitFor([&] { return child.borderless(); }));
    }
    child.end();
  }
  letTheWatcherEnd();

  // the game is there before the watcher
  {
    Game child(exe, L"frame");
    CHECK(child.waitShown());
    Sleep(300);
    CHECK(child.framed(L"main"));
    kit::logLines().clear();
    BorderlessWindow::watchGameWindow(&game);
    CHECK(waitFor([&] { return child.borderless(); }));
    Sleep(1200);
    // ends without anything keeping its process around
    PostMessageW(child.window(L"main"), WM_CLOSE, 0, 0);
    WaitForSingleObject(child.process.hProcess, 8000);
    CloseHandle(child.process.hProcess);
    CloseHandle(child.process.hThread);
    child.process = {};
    child.started = false;
  }
  letTheWatcherEnd();
  CHECK(kit::logHas("the game's window has no border"));

  // a window that never had a frame
  {
    Game child(exe, L"popup");
    CHECK(child.waitShown());
    BorderlessWindow::watchGameWindow(&game);
    CHECK(waitFor([] { return kit::logHas("the game's window has no border", false); }));
    RECT r{};
    GetWindowRect(child.window(L"main"), &r);
    CHECK(r.right - r.left == 640 && r.bottom - r.top == 480);
    child.end();
  }
  letTheWatcherEnd();

  // a game run as administrator: Windows refuses, and the watcher says so and ends
  {
    Game child(exe, L"frame");
    CHECK(child.waitShown());
    seam::refuseStyle = true;
    kit::logLines().clear();
    BorderlessWindow::watchGameWindow(&game);
    CHECK(waitFor([] { return kit::logHas("run as administrator", false); }));
    CHECK(child.framed(L"main"));
    seam::refuseStyle = false;
    Sleep(1200);
    CHECK(child.framed(L"main"));
    // a later launch gets a watcher again
    BorderlessWindow::watchGameWindow(&game);
    CHECK(waitFor([&] { return child.borderless(); }));
    child.end();
  }
  letTheWatcherEnd();

  // the window never shows: three minutes, then the watcher gives up
  kit::logLines().clear();
  seam::watcherThread = 0;
  BorderlessWindow::watchGameWindow(&game);
  Sleep(1200);
  CHECK(!kit::logHas("didn't show", false));
  // a message another program posts to the watcher is handed on, and it goes on waiting
  CHECK(seam::watcherThread != 0);
  CHECK(::PostThreadMessageW(seam::watcherThread, seam::Stranger, 0, 0));
  CHECK(waitFor([] { return seam::dispatched == 1; }));
  CHECK(!kit::logHas("didn't show", false));
  seam::later = 181000;
  CHECK(waitFor([] { return kit::logHas("the game's window didn't show", false); }));
  letTheWatcherEnd();
  seam::later = 0;
  {
    Game child(exe, L"frame");
    CHECK(child.waitShown());
    Sleep(1200);
    // nobody watches any more
    CHECK(child.framed(L"main"));
    child.end();
  }
}
}  // namespace

int wmain(int argc, wchar_t** argv)
{
  if (argc == 4 && wcscmp(argv[1], L"--game") == 0) {
    return runGame(argv[2], argv[3]);
  }

  std::vector<std::string> narrow;
  std::vector<char*> args;
  for (int i = 0; i < argc; ++i) {
    narrow.push_back(QString::fromWCharArray(argv[i]).toLocal8Bit().toStdString());
  }
  for (auto& a : narrow) {
    args.push_back(a.data());
  }
  kit::redirect(argc, args.data());
  QCoreApplication app(argc, args.data());
  kit::captureLog("borderlesswindow_test");
  // the watcher's thread logs while this one reads the lines: they never move
  kit::logLines().reserve(10000);

  testGames();
  testOption();
  testNative();
  testStartsTheGame();
  testForced();
  testCantWrite();
  testSeveralInis();
  testOlderRecords();
  testFitToScreen();
  testRestoredSizeFits();
  testWatcher();

  return kit::finish("borderlesswindow_test");
}
