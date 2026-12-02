// MO2 Revamped: tests for the DLL a game loads to lose its frame (borderless/mo2r_borderless.cpp)
// (not shipped): which windows are a game's main window, the style and the place the window is
// held to, the hook that sees the game leave its message loop, the thread that cloaks a window
// the game no longer draws, and the log.
// mo2r_borderless.cpp is part of this source (so its functions are called directly, with real
// windows of this process and of a copy of this exe); the clock, the monitor, the screen's pixels
// and DWM's cloaking are answered by the test where it says so. Everything it does to windows
// happens on this desktop, so coverage.ps1 runs it on a private desktop. The log goes to a
// temp folder of the test (TMP is changed first).
// Build and run: coverage.ps1 -Only organizer -OnlyTests borderlessdll_test
#include "testkit.h"

#include <QDir>
#include <QFile>

#include <windows.h>

#include <dwmapi.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// ---- what the test answers for Windows ------------------------------------------------

namespace seam
{
std::atomic<LONG> clockOffset{0};
std::atomic<bool> monitorFails{false};
std::atomic<int> pixelMode{0};  // 0 black, 1 lit, 2 CLR_INVALID
std::atomic<bool> noScreen{false};
std::mutex cloakLock;
std::vector<std::pair<HWND, BOOL>> cloaks;

DWORD ticks()
{
  return ::GetTickCount() + static_cast<DWORD>(clockOffset.load());
}

BOOL monitorInfo(HMONITOR monitor, LPMONITORINFO info)
{
  if (monitorFails) {
    return FALSE;
  }
  return ::GetMonitorInfoW(monitor, info);
}

COLORREF pixel(HDC, int, int)
{
  switch (pixelMode.load()) {
  case 0:
    return RGB(0, 0, 0);
  case 1:
    return RGB(200, 200, 200);
  default:
    return CLR_INVALID;
  }
}

HDC screenDC(HWND window)
{
  return noScreen ? nullptr : ::GetDC(window);
}

HRESULT dwmSet(HWND window, DWORD attribute, LPCVOID value, DWORD size)
{
  if (attribute == DWMWA_CLOAK) {
    std::lock_guard<std::mutex> lock(cloakLock);
    cloaks.emplace_back(window, *static_cast<const BOOL*>(value));
  }
  return ::DwmSetWindowAttribute(window, attribute, value, size);
}
}  // namespace seam

#define GetTickCount seam::ticks
#define GetMonitorInfoW seam::monitorInfo
#define GetPixel seam::pixel
#define GetDC seam::screenDC
#define DwmSetWindowAttribute seam::dwmSet
#include "mo2r_borderless.cpp"
#undef GetTickCount
#undef GetMonitorInfoW
#undef GetPixel
#undef GetDC
#undef DwmSetWindowAttribute

namespace
{
const wchar_t* const WideClass = L"Mo2rDllTestWide";
const wchar_t* const AnsiClass = L"Mo2rDllTestAnsi";
const wchar_t* const ForeignTitle = L"Mo2rDllForeignWindow";

QString logFolder;

QString logText()
{
  return QString::fromLocal8Bit(kit::read(logFolder + "/MO2 Revamped borderless.log"));
}

bool waitFor(const std::function<bool()>& done, int ms = 4000)
{
  for (int waited = 0; waited < ms; waited += 10) {
    if (done()) {
      return true;
    }
    Sleep(10);
  }
  return done();
}

void pump()
{
  MSG message;
  while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
}

RECT rectOf(HWND window)
{
  RECT r{};
  GetWindowRect(window, &r);
  return r;
}

bool same(const RECT& a, const RECT& b)
{
  return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

HWND wide(DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE, DWORD exStyle = 0,
          const wchar_t* className = WideClass, HWND parent = nullptr, int x = 100, int y = 100,
          int w = 400, int h = 300)
{
  return CreateWindowExW(exStyle, className, L"Mo2r test window", style, x, y, w, h, parent,
                         nullptr, GetModuleHandleW(nullptr), nullptr);
}

// the DLL's state back to what a process that has just loaded it has, once the thread it started
// has ended (its window is gone)
void reset()
{
  if (g_messageHook != nullptr) {
    UnhookWindowsHookEx(g_messageHook);
  }
  g_messageHook = nullptr;
  g_main        = nullptr;
  g_original    = nullptr;
  g_unicode     = false;
  g_hidden      = false;
  g_cloaked     = 0;
  seam::monitorFails = false;
  seam::pixelMode    = 0;
  seam::noScreen     = false;
  Sleep(120);
}

void destroy(HWND window)
{
  if (IsWindow(window)) {
    DestroyWindow(window);
  }
  pump();
  reset();
}

// a window of another process: a copy of this exe that shows a framed window
struct Foreign
{
  PROCESS_INFORMATION process{};
  HWND window = nullptr;

  Foreign()
  {
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(exe) + L"\" --foreign";
    STARTUPINFOW info{};
    info.cb = sizeof(info);
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                       &info, &process)) {
      waitFor([&] {
        window = FindWindowW(nullptr, ForeignTitle);
        return window != nullptr;
      });
    }
  }
  ~Foreign()
  {
    if (process.hProcess == nullptr) {
      return;
    }
    if (window != nullptr) {
      PostMessageW(window, WM_CLOSE, 0, 0);
    }
    if (WaitForSingleObject(process.hProcess, 5000) != WAIT_OBJECT_0) {
      TerminateProcess(process.hProcess, 1);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  }
};

LRESULT CALLBACK plainProcWide(HWND window, UINT message, WPARAM w, LPARAM l)
{
  return DefWindowProcW(window, message, w, l);
}

LRESULT CALLBACK plainProcAnsi(HWND window, UINT message, WPARAM w, LPARAM l)
{
  return DefWindowProcA(window, message, w, l);
}

// ---- which windows are the game's main one ----

void testIsMainWindow()
{
  HWND main = wide();
  CHECK(main != nullptr);
  CHECK(isMainWindow(main));

  HWND child = wide(WS_CHILD | WS_VISIBLE, 0, WideClass, main, 5, 5, 100, 100);
  CHECK(child != nullptr && !isMainWindow(child));
  HWND owned = wide(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, WideClass, main);
  CHECK(owned != nullptr && !isMainWindow(owned));
  HWND popup = wide(WS_POPUP | WS_VISIBLE);
  CHECK(popup != nullptr && !isMainWindow(popup));

  // the classes of Windows' own helper windows
  for (const wchar_t* name : {L"#32770", L"ConsoleWindowClass", L"IME", L"MSCTFIME UI"}) {
    WNDCLASSW c{};
    c.lpfnWndProc   = plainProcWide;
    c.hInstance     = GetModuleHandleW(nullptr);
    c.lpszClassName = name;
    RegisterClassW(&c);
    HWND other = wide(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, name);
    CHECK(other != nullptr);
    if (other != nullptr) {
      CHECK(!isMainWindow(other));
      DestroyWindow(other);
    }
  }
  DestroyWindow(owned);
  DestroyWindow(main);
  DestroyWindow(popup);
  pump();
}

// ---- the style and place of a window the DLL took over ----

void testWindowHeldToTheMonitor()
{
  seam::clockOffset = 0;
  HWND window = wide(WS_OVERLAPPEDWINDOW | WS_VISIBLE, WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE);
  CHECK(window != nullptr);
  takeOver(window);
  CHECK(g_main == window && g_unicode && g_original != nullptr && g_messageHook != nullptr);
  CHECK(logText().contains("took over the game's window: no frame"));
  CHECK(logText().contains("exit hook on"));

  const LONG style = GetWindowLongW(window, GWL_STYLE);
  CHECK((style & FrameStyles) == 0 && (style & WS_POPUP) != 0);
  CHECK((GetWindowLongW(window, GWL_EXSTYLE) & FrameExStyles) == 0);
  const RECT monitor = monitorRect(window);
  CHECK(same(rectOf(window), monitor));

  // the game moves it and sizes it: it stays on the monitor
  SetWindowPos(window, nullptr, 5, 5, 50, 50, SWP_NOZORDER | SWP_NOACTIVATE);
  CHECK(same(rectOf(window), monitor));
  SetWindowPos(window, nullptr, 9, 9, 60, 60, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
  CHECK(same(rectOf(window), monitor));
  SetWindowPos(window, nullptr, 9, 9, 60, 60, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
  CHECK(same(rectOf(window), monitor));

  // and it asks for a frame back
  SetWindowLongW(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
  SetWindowLongW(window, GWL_EXSTYLE, WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_TOOLWINDOW);
  CHECK((GetWindowLongW(window, GWL_STYLE) & FrameStyles) == 0);
  const LONG ex = GetWindowLongW(window, GWL_EXSTYLE);
  CHECK((ex & FrameExStyles) == 0 && (ex & WS_EX_TOOLWINDOW) != 0);

  // a style change that is neither the style nor the extended style: left alone
  STYLESTRUCT other{1, 2};
  SendMessageW(window, WM_STYLECHANGING, static_cast<WPARAM>(GWLP_USERDATA),
               reinterpret_cast<LPARAM>(&other));
  CHECK(other.styleNew == 2);

  // a window the game hides to exit stays where it is, and so does a minimized one
  g_hidden = true;
  SetWindowPos(window, nullptr, 7, 7, 70, 70, SWP_NOZORDER | SWP_NOACTIVATE);
  CHECK(rectOf(window).left == 7 && rectOf(window).top == 7);
  g_hidden = false;
  SetWindowPos(window, nullptr, -32000, -32000, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
  CHECK(rectOf(window).left == -32000);
  SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
  ShowWindow(window, SW_MINIMIZE);
  CHECK(IsIconic(window));
  WINDOWPOS asked{};
  asked.x  = 11;
  asked.y  = 12;
  asked.cx = 13;
  asked.cy = 14;
  SendMessageW(window, WM_WINDOWPOSCHANGING, 0, reinterpret_cast<LPARAM>(&asked));
  CHECK(asked.x == 11 && asked.cx == 13);
  ShowWindow(window, SW_RESTORE);
  CHECK(!IsIconic(window));

  // the message hook of the thread sees what the game's loop takes
  seam::clockOffset = 5000;
  PostMessageW(window, WM_APP + 1, 0, 0);
  pump();
  CHECK(static_cast<LONG>(seam::ticks()) - g_lastPump < 1000);
  MSG peek;
  PostMessageW(window, WM_APP + 2, 0, 0);
  CHECK(PeekMessageW(&peek, nullptr, WM_APP + 2, WM_APP + 2, PM_NOREMOVE));
  pump();

  // the game leaves its loop: WM_QUIT hides the window once
  PostQuitMessage(0);
  MSG quit{};
  while (PeekMessageW(&quit, nullptr, 0, 0, PM_REMOVE) && quit.message != WM_QUIT) {
  }
  CHECK(quit.message == WM_QUIT);
  CHECK(g_hidden && !IsWindowVisible(window));
  CHECK(logText().contains("WM_QUIT: the game is closing"));

  // closing and destroying are logged and still reach the window
  SendMessageW(window, WM_CLOSE, 0, 0);
  CHECK(logText().contains("WM_CLOSE") && logText().contains("WM_DESTROY"));
  CHECK(!IsWindow(window));
  pump();
  reset();
  seam::clockOffset = 0;
}

void testAnsiWindow()
{
  WNDCLASSA c{};
  c.lpfnWndProc   = plainProcAnsi;
  c.hInstance     = GetModuleHandleW(nullptr);
  c.lpszClassName = "Mo2rDllTestAnsi";
  RegisterClassA(&c);
  HWND window = CreateWindowExA(0, "Mo2rDllTestAnsi", "ansi", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                50, 50, 300, 200, nullptr, nullptr, GetModuleHandleW(nullptr),
                                nullptr);
  CHECK(window != nullptr && !IsWindowUnicode(window));
  takeOver(window);
  CHECK(g_main == window && !g_unicode && g_original != nullptr);
  CHECK((GetWindowLongW(window, GWL_STYLE) & WS_CAPTION) != WS_CAPTION);
  SetWindowPos(window, nullptr, 3, 3, 30, 30, SWP_NOZORDER | SWP_NOACTIVATE);
  CHECK(same(rectOf(window), monitorRect(window)));
  SendMessageA(window, WM_CLOSE, 0, 0);
  CHECK(!IsWindow(window));
  pump();
  reset();
}

void testMonitorLookupFails()
{
  HWND window = wide();
  seam::monitorFails = true;
  const RECT r = monitorRect(window);
  CHECK(r.left == 0 && r.top == 0 && r.right == GetSystemMetrics(SM_CXSCREEN) &&
        r.bottom == GetSystemMetrics(SM_CYSCREEN));
  seam::monitorFails = false;
  const RECT real = monitorRect(window);
  CHECK(real.right > real.left && real.bottom > real.top);
  destroy(window);
}

// ---- a window the DLL isn't allowed to change ----

void testForeignWindow()
{
  Foreign foreign;
  CHECK(foreign.window != nullptr);
  if (foreign.window == nullptr) {
    return;
  }
  CHECK(isMainWindow(foreign.window));
  takeOver(foreign.window);
  CHECK(g_main == nullptr && g_original == nullptr);
  CHECK(logText().contains("could not subclass the game's window"));
  reset();
}

// ---- the creation hook's callback ----

void CALLBACK noEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {}

void testOnCreate()
{
  HWINEVENTHOOK hook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_CREATE, nullptr, &noEvent,
                                       GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
  CHECK(hook != nullptr);
  g_createHook = hook;

  HWND window = wide();
  HWND popup  = wide(WS_POPUP | WS_VISIBLE);

  // a window already taken over, nothing, other objects and events of its children: ignored
  g_main = window;
  onCreate(nullptr, 0, popup, OBJID_WINDOW, CHILDID_SELF, 0, 0);
  CHECK(g_main == window);
  g_main = nullptr;
  onCreate(nullptr, 0, nullptr, OBJID_WINDOW, CHILDID_SELF, 0, 0);
  onCreate(nullptr, 0, window, OBJID_CLIENT, CHILDID_SELF, 0, 0);
  onCreate(nullptr, 0, window, OBJID_WINDOW, 1, 0, 0);
  // a window that isn't a main one
  onCreate(nullptr, 0, popup, OBJID_WINDOW, CHILDID_SELF, 0, 0);
  CHECK(g_main == nullptr && g_createHook == hook);

  // a main window of another process: the take over fails, the hook stays
  {
    Foreign foreign;
    CHECK(foreign.window != nullptr);
    if (foreign.window != nullptr) {
      onCreate(nullptr, 0, foreign.window, OBJID_WINDOW, CHILDID_SELF, 0, 0);
      CHECK(g_main == nullptr && g_createHook == hook);
    }
  }
  reset();

  // the game's main window: taken over, and the hook is no longer needed
  onCreate(nullptr, 0, window, OBJID_WINDOW, CHILDID_SELF, 0, 0);
  CHECK(g_main == window && g_createHook == nullptr);
  destroy(window);
  DestroyWindow(popup);
  pump();

  // a main window taken over with no hook handle to remove
  HWND second = wide();
  g_createHook = nullptr;
  onCreate(nullptr, 0, second, OBJID_WINDOW, CHILDID_SELF, 0, 0);
  CHECK(g_main == second);
  destroy(second);
}

// ---- the message hook, called with what it can get ----

void testMessageHookDirectly()
{
  HWND window = wide();
  MSG quit{};
  quit.message = WM_QUIT;
  MSG other{};
  other.message = WM_NULL;

  messageHook(-1, PM_REMOVE, reinterpret_cast<LPARAM>(&quit));  // not for this hook
  g_main = window;
  messageHook(HC_ACTION, PM_NOREMOVE, reinterpret_cast<LPARAM>(&quit));
  messageHook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&other));
  CHECK(!g_hidden && IsWindowVisible(window));
  g_main = nullptr;
  messageHook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&quit));
  CHECK(!g_hidden);
  g_main   = window;
  g_hidden = true;
  messageHook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&quit));
  CHECK(IsWindowVisible(window));
  g_hidden = false;
  messageHook(HC_ACTION, PM_REMOVE, reinterpret_cast<LPARAM>(&quit));
  CHECK(g_hidden && !IsWindowVisible(window));
  destroy(window);
}

// ---- the thread that cloaks a window the game no longer draws ----

HANDLE startWatch()
{
  return CreateThread(nullptr, 0, &exitWatch, nullptr, 0, nullptr);
}

size_t cloakCount()
{
  std::lock_guard<std::mutex> lock(seam::cloakLock);
  return seam::cloaks.size();
}

void testExitWatch()
{
  // no window: it ends at once
  g_main = nullptr;
  HANDLE thread = startWatch();
  CHECK(WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0);
  CloseHandle(thread);

  seam::clockOffset = 0;
  HWND window       = wide();
  g_main            = window;
  g_takenOver       = static_cast<LONG>(seam::ticks());
  g_lastPump        = static_cast<LONG>(seam::ticks()) - 5000;
  g_cloaked         = 0;
  seam::pixelMode   = 0;
  {
    std::lock_guard<std::mutex> lock(seam::cloakLock);
    seam::cloaks.clear();
  }
  thread = startWatch();

  // the first 45 s the game takes no messages and nothing is cloaked
  Sleep(250);
  CHECK(cloakCount() == 0 && g_cloaked == 0);

  // later: silent and black: cloaked
  seam::clockOffset = 60000;
  g_lastPump        = static_cast<LONG>(seam::ticks()) - 5000;
  CHECK(waitFor([] { return g_cloaked == 1; }));
  CHECK(logText().contains("window cloaked"));
  {
    std::lock_guard<std::mutex> lock(seam::cloakLock);
    CHECK(!seam::cloaks.empty() && seam::cloaks.front().first == window &&
          seam::cloaks.front().second == TRUE);
  }
  // a pause in the messages that is short of the exit's: stays cloaked
  g_lastPump = static_cast<LONG>(seam::ticks()) - 200;
  Sleep(120);
  CHECK(g_cloaked == 1);
  // the game takes messages again: shown
  CHECK(waitFor([] {
    seam::pixelMode = 1;  // lit from now on: only the messages matter to showing it again
    g_lastPump      = static_cast<LONG>(seam::ticks());
    return g_cloaked == 0;
  }));
  CHECK(logText().contains("the game takes messages again"));
  {
    std::lock_guard<std::mutex> lock(seam::cloakLock);
    CHECK(seam::cloaks.back().second == FALSE);
  }

  // silent but the screen isn't black (or can't be read): not cloaked
  for (int mode : {1, 2}) {
    seam::pixelMode = mode;
    g_lastPump      = static_cast<LONG>(seam::ticks()) - 5000;
    Sleep(150);
    CHECK(g_cloaked == 0);
  }
  seam::pixelMode = 0;
  seam::noScreen  = true;
  g_lastPump      = static_cast<LONG>(seam::ticks()) - 5000;
  Sleep(150);
  CHECK(g_cloaked == 0);
  seam::noScreen = false;

  // the window goes: the thread ends
  DestroyWindow(window);
  CHECK(WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0);
  CloseHandle(thread);
  seam::clockOffset = 0;
  pump();
  reset();
}

// ---- the log ----

void testLogCantBeWritten()
{
  const QString before = logText();
  const QString missing = logFolder + "/no/such/folder/";
  SetEnvironmentVariableW(L"TMP", reinterpret_cast<const wchar_t*>(
                                       QDir::toNativeSeparators(missing).utf16()));
  log("never written %d", 1);
  SetEnvironmentVariableW(L"TMP", reinterpret_cast<const wchar_t*>(
                                       QDir::toNativeSeparators(logFolder + "/").utf16()));
  CHECK(logText() == before);
  log("written %s %d", "again", 2);
  CHECK(logText().contains("written again 2"));
}

// ---- the DLL loaded: its thread hooks window creation, DllMain only starts it on attach ----

// the thread that holds the hook: it ends with WM_QUIT, after handing on a message
void testHookThread()
{
  DWORD id      = 0;
  HANDLE thread = CreateThread(nullptr, 0, &hookThread, nullptr, 0, &id);
  CHECK(thread != nullptr);
  CHECK(waitFor([] { return logText().contains("loaded; creation hook off"); }));
  CHECK(g_createHook == nullptr);
  bool posted = false;
  CHECK(waitFor([&] {
    posted = PostThreadMessageW(id, WM_APP + 3, 0, 0) != FALSE;
    return posted;
  }));
  PostThreadMessageW(id, WM_QUIT, 0, 0);
  CHECK(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0);
  CloseHandle(thread);
}

void testDllMain()
{
  HMODULE self = GetModuleHandleW(nullptr);
  CHECK(DllMain(self, DLL_THREAD_ATTACH, nullptr) == TRUE);
  CHECK(DllMain(self, DLL_PROCESS_DETACH, nullptr) == TRUE);
  CHECK(DllMain(self, DLL_PROCESS_ATTACH, nullptr) == TRUE);
  CHECK(g_module == self);
  CHECK(waitFor([] { return logText().contains("loaded; creation hook"); }));
}

// a copy of this exe as a game: one framed window until it is closed
int runForeign()
{
  WNDCLASSW c{};
  c.lpfnWndProc   = plainProcWide;
  c.hInstance     = GetModuleHandleW(nullptr);
  c.lpszClassName = WideClass;
  RegisterClassW(&c);
  const HWND window = CreateWindowExW(0, WideClass, ForeignTitle, WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      40, 40, 300, 200, nullptr, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
  if (window == nullptr) {
    return 1;
  }
  SetTimer(nullptr, 0, 60000, nullptr);  // left on its own, it still ends
  MSG message;
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.hwnd == nullptr && message.message == WM_TIMER) {
      break;
    }
    TranslateMessage(&message);
    DispatchMessageW(&message);
    if (!IsWindow(window)) {
      break;
    }
  }
  return 0;
}
}  // namespace

int wmain(int argc, wchar_t** argv)
{
  if (argc == 2 && wcscmp(argv[1], L"--foreign") == 0) {
    return runForeign();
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

  logFolder = kit::scratch("borderlessdll");
  SetEnvironmentVariableW(L"TMP", reinterpret_cast<const wchar_t*>(
                                       QDir::toNativeSeparators(logFolder + "/").utf16()));

  for (const wchar_t* name : {WideClass}) {
    WNDCLASSW c{};
    c.lpfnWndProc   = plainProcWide;
    c.hInstance     = GetModuleHandleW(nullptr);
    c.lpszClassName = name;
    RegisterClassW(&c);
  }

  testIsMainWindow();
  testWindowHeldToTheMonitor();
  testAnsiWindow();
  testMonitorLookupFails();
  testForeignWindow();
  testOnCreate();
  testMessageHookDirectly();
  testExitWatch();
  testLogCantBeWritten();
  testHookThread();
  testDllMain();

  return kit::finish("borderlessdll_test");
}
