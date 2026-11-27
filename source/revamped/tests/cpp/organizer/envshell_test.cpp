// MO2 Revamped: tests for envshell.cpp, the Windows context menu of the Data tab's files
// (not shipped). Real shell menus are only made and shown, for files in the temp folder:
// nothing is ever chosen in them. Everything that runs a command runs it on a fake
// IContextMenu. envshell.cpp is part of this source (the private parts are tested too).
// The menus open on the private desktop and are driven by keys posted to the test's own
// window from a Windows timer. Build and run: run.ps1 in this folder.
#include "testkit.h"
#include "testlog.h"

#include "env.h"

#include <format>
#include <log.h>
#include <utility.h>
#include <windowsx.h>

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QMainWindow>
#include <QStatusBar>

#define private public
#include "envshell.cpp"
#undef private

namespace
{
using env::ShellMenu;
using env::ShellMenuCollection;

// an IContextMenu that changes nothing: it records what it is asked
class FakeMenu : public IContextMenu3
{
public:
  // what QueryInterface gives
  bool has2 = false, has3 = false;
  HRESULT queryResult  = S_OK;
  HRESULT invokeResult = S_OK;
  HRESULT msgResult    = E_NOTIMPL;
  HRESULT msg2Result   = E_NOTIMPL;
  // GetCommandString: the result and text of the Unicode and the ANSI call
  HRESULT wideResult = S_OK, ansiResult = S_OK;
  std::wstring wideText = L"wide help";
  std::string ansiText  = "ansi help";

  std::vector<int> verbs;
  DWORD lastMask = 0;
  int msgs = 0, msgs2 = 0;
  std::vector<UINT> helpFlags;
  ULONG refs = 1;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
  {
    if ((iid == IID_IContextMenu2 && has2) || (iid == IID_IContextMenu3 && has3)) {
      *out = static_cast<IContextMenu3*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  // the tests keep the object: it is never deleted by its users
  ULONG STDMETHODCALLTYPE Release() override { return --refs; }

  HRESULT STDMETHODCALLTYPE QueryContextMenu(HMENU menu, UINT, UINT first, UINT,
                                             UINT) override
  {
    if (SUCCEEDED(queryResult)) {
      AppendMenuW(menu, MF_STRING, first + 3, L"fake command");
    }
    return queryResult;
  }
  HRESULT STDMETHODCALLTYPE InvokeCommand(CMINVOKECOMMANDINFO* info) override
  {
    verbs.push_back(static_cast<int>(reinterpret_cast<ULONG_PTR>(info->lpVerb)));
    lastMask = info->fMask;
    return invokeResult;
  }
  HRESULT STDMETHODCALLTYPE GetCommandString(UINT_PTR, UINT flags, UINT*, LPSTR out,
                                             UINT cch) override
  {
    helpFlags.push_back(flags);
    if (flags & GCS_UNICODE) {
      if (!wideText.empty()) {
        lstrcpynW(reinterpret_cast<LPWSTR>(out), wideText.c_str(), cch);
      }
      return wideResult;
    }
    if (!ansiText.empty()) {
      // as the buggy handlers the caller guards against: one character past cch
      const size_t n = std::min<size_t>(ansiText.size(), cch);
      std::memcpy(out, ansiText.data(), n);
      out[n] = '\0';
    }
    return ansiResult;
  }
  HRESULT STDMETHODCALLTYPE HandleMenuMsg(UINT, WPARAM, LPARAM) override
  {
    ++msgs;
    return msgResult;
  }
  HRESULT STDMETHODCALLTYPE HandleMenuMsg2(UINT, WPARAM, LPARAM, LRESULT*) override
  {
    ++msgs2;
    return msg2Result;
  }
};

// gives a ShellMenu a ready menu with commands of the fake, without asking the shell
void rig(ShellMenu& m, FakeMenu& fake, std::vector<int> commands = {3})
{
  HMENU h = CreatePopupMenu();
  for (int c : commands) {
    AppendMenuW(h, MF_STRING, env::QCM_FIRST + c, L"command");
  }
  m.m_menu.reset(h);
  fake.AddRef();
  m.m_cm.reset(&fake);
}

std::wstring itemText(HMENU menu, int position)
{
  wchar_t text[512] = {};
  GetMenuStringW(menu, position, text, 512, MF_BYPOSITION);
  return text;
}

// posts the keys to the window of the open menu, one every few ticks of a timer
// that the menu's own message loop dispatches; ends the menu if it stays open
struct MenuDriver
{
  static inline MenuDriver* current = nullptr;
  HWND target                      = nullptr;
  std::vector<UINT> keys;
  // run before the key of this index is posted
  std::map<size_t, std::function<void()>> before;
  size_t next = 0;
  int ticks   = 0;
  UINT_PTR id = 0;

  MenuDriver(HWND window, std::vector<UINT> k) : target(window), keys(std::move(k))
  {
    current = this;
    id      = SetTimer(nullptr, 0, 60, &MenuDriver::tick);
  }
  ~MenuDriver()
  {
    KillTimer(nullptr, id);
    current = nullptr;
  }

  static void CALLBACK tick(HWND, UINT, UINT_PTR, DWORD)
  {
    MenuDriver* d = current;
    if (d == nullptr) {
      return;
    }
    if (d->next < d->keys.size()) {
      if (auto it = d->before.find(d->next); it != d->before.end()) {
        it->second();
      }
      PostMessageW(d->target, WM_KEYDOWN, d->keys[d->next], 0);
      ++d->next;
    } else if (++d->ticks > 8) {
      EndMenu();
    }
  }
};

void commandString()
{
  FakeMenu fake;
  wchar_t buffer[64] = {};
  auto ask           = [&](UINT flags, UINT cch) {
    return env::IContextMenu_GetCommandString(&fake, 1, flags, nullptr, buffer, cch);
  };

  CHECK(ask(GCS_HELPTEXTA, 64) == E_INVALIDARG);
  CHECK(ask(GCS_HELPTEXTW, 1) == E_FAIL);
  CHECK(ask(GCS_HELPTEXTW, 64) == S_OK);
  CHECK(std::wstring(buffer) == L"wide help");

  // a handler that says yes and writes nothing: the ANSI text is asked for
  fake.wideText.clear();
  fake.helpFlags.clear();
  CHECK(ask(GCS_HELPTEXTW, 64) == S_OK);
  CHECK(std::wstring(buffer) == L"ansi help");
  CHECK(fake.helpFlags.size() == 2);
  CHECK((fake.helpFlags[1] & GCS_UNICODE) == 0);

  // neither writes anything
  fake.ansiText.clear();
  CHECK(ask(GCS_HELPTEXTW, 64) == E_NOTIMPL);

  fake.wideResult = E_FAIL;
  fake.ansiResult = E_ACCESSDENIED;
  CHECK(ask(GCS_HELPTEXTW, 64) == E_ACCESSDENIED);

  // an ANSI text that fills the buffer and one more can't be converted
  fake.ansiResult = S_OK;
  fake.ansiText   = std::string(80, 'a');
  CHECK(ask(GCS_HELPTEXTW, 16) == E_FAIL);
}

void filter()
{
  int calls = 0;
  env::WndProcFilter f([&](HWND, UINT m, WPARAM, LPARAM, LRESULT* out) {
    ++calls;
    *out = 42;
    return m == WM_USER;
  });
  CHECK(!f.nativeEventFilter("windows_generic_MSG", nullptr, nullptr));
  CHECK(calls == 0);
  MSG msg{};
  msg.message   = WM_USER;
  qintptr result = 0;
  CHECK(f.nativeEventFilter("windows_generic_MSG", &msg, &result));
  CHECK(result == 42);
  msg.message = WM_NULL;
  CHECK(!f.nativeEventFilter("windows_generic_MSG", &msg, nullptr));
  CHECK(calls == 2);
}

void messages()
{
  QMainWindow mw;
  mw.statusBar();
  CHECK(env::getHWND(nullptr) == nullptr);
  CHECK(env::getHWND(&mw) != nullptr);

  FakeMenu fake;
  ShellMenu m(&mw);
  rig(m, fake);
  LRESULT out = 7;

  // the pointed command's help goes to the status bar
  const WPARAM select = MAKEWPARAM(env::QCM_FIRST + 3, 0);
  CHECK(m.wndProc(nullptr, WM_MENUSELECT, select, 0, &out));
  CHECK(mw.statusBar()->currentMessage() == "wide help");
  fake.wideResult = E_FAIL;
  fake.ansiResult = E_FAIL;
  CHECK(m.wndProc(nullptr, WM_MENUSELECT, select, 0, &out));
  CHECK(mw.statusBar()->currentMessage() == "No help available.");

  // an item that isn't a command of the shell's
  mw.statusBar()->showMessage("kept");
  CHECK(m.wndProc(nullptr, WM_MENUSELECT, MAKEWPARAM(0, 0), 0, &out));
  CHECK(m.wndProc(nullptr, WM_MENUSELECT, MAKEWPARAM(0x900, 0), 0, &out));
  CHECK(mw.statusBar()->currentMessage() == "kept");

  // without a window there is nowhere to say it
  ShellMenu alone(nullptr);
  rig(alone, fake);
  CHECK(alone.wndProc(nullptr, WM_MENUSELECT, select, 0, &out));

  // owner-drawn items: IContextMenu3 first, then IContextMenu2
  CHECK(!m.wndProc(nullptr, WM_MEASUREITEM, 0, 0, &out));
  fake.AddRef();
  m.m_cm3.reset(&fake);
  fake.AddRef();
  m.m_cm2.reset(&fake);
  fake.msg2Result = S_OK;
  CHECK(m.wndProc(nullptr, WM_MEASUREITEM, 0, 0, &out));
  CHECK(fake.msgs2 == 1 && fake.msgs == 0);
  fake.msg2Result = E_NOTIMPL;
  fake.msgResult  = S_OK;
  out             = 7;
  CHECK(m.wndProc(nullptr, WM_DRAWITEM, 0, 0, &out));
  CHECK(out == 0 && fake.msgs == 1);
  CHECK(m.wndProc(nullptr, WM_DRAWITEM, 0, 0, nullptr));
  fake.msgResult = E_NOTIMPL;
  CHECK(!m.wndProc(nullptr, WM_DRAWITEM, 0, 0, &out));
}

void shellMenus()
{
  const QString dir = kit::scratch("envshell");
  kit::write(dir + "/one.txt", "one");
  kit::write(dir + "/two.txt", "two");
  kit::write(dir + "/sub/other.txt", "other");

  // no files: no menu, and nothing to show
  ShellMenu none(nullptr);
  CHECK(none.fileCount() == 0);
  kit::logLines().clear();
  CHECK(none.getMenu() == nullptr);
  CHECK(kit::logHas("no files given"));
  none.exec({1, 1});

  // the shell's menu of real files, made and never used
  ShellMenu real(nullptr);
  real.addFile(QFileInfo(dir + "/one.txt"));
  real.addFile(QFileInfo(dir + "/two.txt"));
  CHECK(real.fileCount() == 2);
  kit::logLines().clear();
  HMENU h = real.getMenu();
  CHECK(h != nullptr);
  CHECK(GetMenuItemCount(h) > 1);
  CHECK(!kit::logHas("can't create shell menu"));
  CHECK(real.getMenu() == h);   // made once
  CHECK(real.m_cm != nullptr);

  // files of two folders
  ShellMenu mixed(nullptr);
  mixed.addFile(QFileInfo(dir + "/one.txt"));
  mixed.addFile(QFileInfo(dir + "/sub/other.txt"));
  h = mixed.getMenu();
  CHECK(h != nullptr && GetMenuItemCount(h) == 1);
  CHECK(itemText(h, 0) == L"Selected files must be in the same directory");
  CHECK((GetMenuState(h, 0, MF_BYPOSITION) & MF_DISABLED) != 0);

  // a file that isn't there
  ShellMenu missing(nullptr);
  missing.addFile(QFileInfo(dir + "/missing.txt"));
  kit::logLines().clear();
  h = missing.getMenu();
  CHECK(h != nullptr && itemText(h, 0) == L"No menu available");
  CHECK(kit::logHas("can't create shell menu for '"));

  // one that is and one that isn't: what was made for the first is freed
  ShellMenu half(nullptr);
  half.addFile(QFileInfo(dir + "/one.txt"));
  half.addFile(QFileInfo(dir + "/missing.txt"));
  kit::logLines().clear();
  h = half.getMenu();
  CHECK(h != nullptr && itemText(h, 0) == L"No menu available");
  CHECK(kit::logHas("can't create shell menu for 2 files"));
}

// shell objects that refuse
struct RefusingUnknown
{
  static HRESULT query(void** out)
  {
    *out = nullptr;
    return E_NOINTERFACE;
  }
};

class FakeItem : public IShellItem
{
public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override
  {
    return RefusingUnknown::query(out);
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE BindToHandler(IBindCtx*, REFGUID, REFIID, void**) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE GetParent(IShellItem**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetDisplayName(SIGDN, LPWSTR*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetAttributes(SFGAOF, SFGAOF*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Compare(IShellItem*, SICHINTF, int*) override
  {
    return E_NOTIMPL;
  }
};

class FakeIdList : public IPersistIDList
{
public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override
  {
    return RefusingUnknown::query(out);
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE GetClassID(CLSID*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SetIDList(PCIDLIST_ABSOLUTE) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetIDList(PIDLIST_ABSOLUTE*) override { return E_FAIL; }
};

class FakeArray : public IShellItemArray
{
public:
  // what BindToHandler gives; null: it refuses
  FakeMenu* menu = nullptr;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override
  {
    return RefusingUnknown::query(out);
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE BindToHandler(IBindCtx*, REFGUID, REFIID, void** out) override
  {
    if (menu == nullptr) {
      return E_ACCESSDENIED;
    }
    menu->AddRef();
    *out = static_cast<IContextMenu*>(menu);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPropertyStore(GETPROPERTYSTOREFLAGS, REFIID,
                                             void**) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE GetPropertyDescriptionList(REFPROPERTYKEY, REFIID,
                                                       void**) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE GetAttributes(SIATTRIBFLAGS, SFGAOF, SFGAOF*) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE GetCount(DWORD*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetItemAt(DWORD, IShellItem**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE EnumItems(IEnumShellItems**) override { return E_NOTIMPL; }
};

template <class F>
bool failsWith(F f, const char* text)
{
  try {
    f();
  } catch (env::MenuFailed& e) {
    return std::string(e.what()).find(text) != std::string::npos;
  }
  return false;
}

void refusals()
{
  FakeArray array;
  FakeMenu plain, extended;
  ShellMenu m(nullptr);   // releases the fakes first

  std::vector<LPCITEMIDLIST> empty;
  empty.reserve(1);
  CHECK(failsWith([&] { m.createItemArray(empty); },
                  "SHCreateShellItemArrayFromIDLists failed"));

  CHECK(failsWith([&] { m.createContextMenu(&array); }, "BindToHandler failed"));

  // a handler with and without the extended interfaces
  array.menu = &plain;
  m.createContextMenu(&array);
  CHECK(m.m_cm != nullptr && m.m_cm2 == nullptr && m.m_cm3 == nullptr);
  extended.has2 = extended.has3 = true;
  array.menu = &extended;
  m.createContextMenu(&array);
  CHECK(m.m_cm2 != nullptr && m.m_cm3 != nullptr);

  extended.queryResult = E_FAIL;
  CHECK(failsWith([&] { m.createPopupMenu(&extended); }, "QueryContextMenu failed"));
  CHECK(m.m_menu == nullptr);
  extended.queryResult = S_OK;
  m.createPopupMenu(&extended);
  CHECK(m.m_menu != nullptr);

  CHECK(failsWith([&] { m.createShellItem(L"C:\\mo2r-no-such-item\\x"); },
                  "SHCreateItemFromParsingName failed"));
  FakeItem item;
  CHECK(failsWith([&] { m.getPersistIDList(&item); },
                  "QueryInterface IID_IPersistIDList failed"));
  FakeIdList idList;
  CHECK(failsWith([&] { m.getIDList(&idList); }, "GetIDList failed"));
}

void invoking()
{
  QMainWindow mw;
  FakeMenu fake;
  ShellMenu m(&mw);
  rig(m, fake);

  // Shift and Ctrl held (this thread's key state only) go with the command
  BYTE saved[256] = {}, keys[256] = {};
  GetKeyboardState(saved);
  std::memcpy(keys, saved, sizeof(keys));
  keys[VK_SHIFT] = keys[VK_LSHIFT] = 0;
  keys[VK_CONTROL] = keys[VK_LCONTROL] = 0;
  SetKeyboardState(keys);
  m.invoke({3, 4}, 3);
  CHECK(fake.verbs == std::vector<int>{3});
  CHECK((fake.lastMask & (CMIC_MASK_SHIFT_DOWN | CMIC_MASK_CONTROL_DOWN)) == 0);
  keys[VK_SHIFT] = keys[VK_LSHIFT] = 0x80;
  keys[VK_CONTROL] = keys[VK_LCONTROL] = 0x80;
  SetKeyboardState(keys);
  m.invoke({3, 4}, 3);
  CHECK((fake.lastMask & CMIC_MASK_SHIFT_DOWN) != 0);
  CHECK((fake.lastMask & CMIC_MASK_CONTROL_DOWN) != 0);
  SetKeyboardState(saved);

  fake.invokeResult = E_FAIL;
  CHECK(failsWith([&] { m.invoke({0, 0}, 5); }, "InvokeCommand failed, verb=5"));
}

void showing()
{
  QMainWindow mw;
  mw.statusBar();
  mw.resize(400, 300);
  mw.show();
  QApplication::processEvents();
  const HWND hwnd = env::getHWND(&mw);

  FakeMenu fake;
  ShellMenu m(&mw);
  m.addFile(QFileInfo("C:/mo2r-no-such-file.txt"));
  rig(m, fake);

  // closed without a choice
  {
    mw.statusBar()->showMessage("before");
    MenuDriver d(hwnd, {VK_ESCAPE});
    m.exec({50, 50});
    CHECK(d.next == 1);
    CHECK(fake.verbs.empty());
    CHECK(mw.statusBar()->currentMessage().isEmpty());
  }
  // the first command chosen
  {
    MenuDriver d(hwnd, {VK_DOWN, VK_RETURN});
    m.exec({50, 50});
    CHECK(fake.verbs == std::vector<int>{3});
  }
  // a command that fails is logged, for one file and for several
  fake.invokeResult = E_FAIL;
  {
    kit::logLines().clear();
    MenuDriver d(hwnd, {VK_DOWN, VK_RETURN});
    m.exec({50, 50});
    CHECK(kit::logHas("can't exec shell menu for '"));
  }
  m.addFile(QFileInfo("C:/mo2r-no-such-file-2.txt"));
  {
    kit::logLines().clear();
    MenuDriver d(hwnd, {VK_DOWN, VK_RETURN});
    m.exec({50, 50});
    CHECK(kit::logHas("can't exec shell menu for 2 files"));
  }

  // without a window Windows shows no menu
  FakeMenu other;
  ShellMenu alone(nullptr);
  rig(alone, other);
  alone.exec({50, 50});
  CHECK(other.verbs.empty());

  // the shell's own menu opens and is closed again
  const QString dir = kit::scratch("envshell-show");
  kit::write(dir + "/shown.txt", "shown");
  ShellMenu real(&mw);
  real.addFile(QFileInfo(dir + "/shown.txt"));
  {
    MenuDriver d(hwnd, {VK_DOWN, VK_ESCAPE});
    real.exec({50, 50});
    CHECK(d.next == 2);
  }
  CHECK(kit::read(dir + "/shown.txt") == "shown");
}

void collection()
{
  QMainWindow mw;
  mw.statusBar();
  mw.resize(400, 300);
  mw.show();
  QApplication::processEvents();
  const HWND hwnd = env::getHWND(&mw);

  FakeMenu first, second;
  ShellMenuCollection mc(&mw);
  mc.addDetails("2 files selected");
  {
    ShellMenu a(&mw);
    rig(a, first, {3, 4});
    mc.add("first origin", std::move(a));
    ShellMenu b(&mw);
    rig(b, second, {7});
    mc.add("second origin", std::move(b));
    // an origin whose file was gone: a menu without files
    mc.add("empty origin", ShellMenu(&mw));
  }
  const HMENU subFirst  = mc.m_menus[0].menu.m_menu.get();
  const HMENU subSecond = mc.m_menus[1].menu.m_menu.get();

  // down past the details into the first origin, whose second command is chosen
  {
    MenuDriver d(hwnd, {VK_DOWN, VK_DOWN, VK_RIGHT, VK_DOWN, VK_RETURN});
    mc.exec({60, 60});
    CHECK(d.next == 5);
    CHECK(first.verbs == std::vector<int>{4});
    CHECK(second.verbs.empty());
  }
  // the merged menu is freed, the origins' menus stay theirs
  CHECK(IsMenu(subFirst));
  CHECK(IsMenu(subSecond));

  // into the first, out, into the second: its command runs on its own handler
  first.verbs.clear();
  mc.m_active = nullptr;
  {
    kit::logLines().clear();
    MenuDriver d(hwnd, {VK_DOWN, VK_DOWN, VK_RIGHT, VK_LEFT, VK_DOWN, VK_RIGHT,
                        VK_RETURN});
    mc.exec({60, 60});
    CHECK(second.verbs == std::vector<int>{7});
    CHECK(first.verbs.empty());
    CHECK(kit::logHas("SMC: switching to second origin", false));
    CHECK(kit::logHas("SMC: invoking 7 on second origin"));
  }

  // a command with no origin to run it on
  second.verbs.clear();
  mc.m_active = nullptr;
  {
    kit::logLines().clear();
    MenuDriver d(hwnd, {VK_DOWN, VK_DOWN, VK_RIGHT, VK_RETURN});
    d.before[3] = [&] {
      mc.m_active = nullptr;
    };
    mc.exec({60, 60});
    CHECK(first.verbs.empty() && second.verbs.empty());
    CHECK(kit::logHas("selected without active submenu"));
  }

  // closed without a choice, again and again: no menu handle is left behind
  const auto close = [&] {
    MenuDriver d(hwnd, {VK_ESCAPE});
    mc.exec({60, 60});
  };
  close();
  const DWORD before = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
  for (int i = 0; i < 10; ++i) {
    close();
  }
  const DWORD after = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
  CHECK(after < before + 5);

  // messages with no origin pointed at are left to Windows
  ShellMenuCollection idle(nullptr);
  LRESULT out = 0;
  CHECK(!idle.wndProc(nullptr, WM_DRAWITEM, 0, 0, &out));
}

// Windows' limit of menus per process, reached on purpose and given back
void outOfMenus()
{
  std::vector<HMENU> all;
  all.reserve(20000);
  for (HMENU h = CreatePopupMenu(); h != nullptr && all.size() < 20000;
       h       = CreatePopupMenu()) {
    all.push_back(h);
  }
  const bool full = all.size() < 20000;
  CHECK(full);
  if (full) {
    ShellMenu m(nullptr);
    kit::logLines().clear();
    CHECK(m.createDummyMenu("the reason") == nullptr);
    CHECK(kit::logHas("the reason", false));
    CHECK(kit::logHas("creating the dummy menu failed: CreatePopupMenu failed"));
    FakeMenu fake;
    CHECK(failsWith([&] { m.createPopupMenu(&fake); }, "CreatePopupMenu failed"));
    ShellMenuCollection mc(nullptr);
    mc.exec({0, 0});
    CHECK(kit::logHas("CreatePopupMenu for merged menus failed"));
  }
  for (HMENU h : all) {
    DestroyMenu(h);
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("envshell_test");
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  commandString();
  filter();
  messages();
  shellMenus();
  refusals();
  invoking();
  showing();
  collection();
  outOfMenus();

  if (SUCCEEDED(com)) {
    CoUninitialize();
  }
  return kit::finish("envshell_test");
}
