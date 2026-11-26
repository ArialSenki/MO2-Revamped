// MO2 Revamped: shared bits of the uibase unit tests (not shipped).
// A CHECK macro, a pass/fail count and a non-zero exit on failure, as the
// other standalone tests in source/revamped/tests do. Build and run them with
// run.ps1 in this folder.
//
// Every test takes an optional "--out <file>": its output then goes to that
// file, which run.ps1 reads when the test runs on the private desktop.
#pragma once

#include <windows.h>

#include <QDir>
#include <QFileInfo>
#include <QString>

#include <atomic>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace uitest
{
inline int passed   = 0;
inline int failures = 0;

inline void redirect(int argc, char** argv)
{
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      FILE* f = nullptr;
      freopen_s(&f, argv[i + 1], "w", stdout);
      std::setvbuf(stdout, nullptr, _IONBF, 0);
    }
  }
}

inline int finish(const char* name)
{
  std::printf("%s: %d passed, %d failed\n", name, passed, failures);
  std::fflush(stdout);
  return failures == 0 ? 0 : 1;
}

inline std::string show(const QString& s)
{
  return s.toStdString();
}

// the folder of the test exe (run.ps1's output folder)
inline QString exeDir()
{
  wchar_t path[MAX_PATH * 4] = {};
  GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  return QFileInfo(QString::fromWCharArray(path)).absolutePath();
}

// a fresh folder next to the test exe for the files a test writes
inline QString scratchDir(const QString& name)
{
  QDir dir(exeDir() + "/work/" + name);
  dir.removeRecursively();
  QDir().mkpath(dir.path());
  return dir.path();
}

// Dismisses (and records) the Windows message boxes this process opens on its desktop, as
// reportError() does when there is no QApplication: the call blocks until somebody clicks OK.
// Each box is recorded as "title|text". Only for tests on the private desktop.
class BoxWatcher
{
public:
  BoxWatcher() : m_stop(false), m_thread([this] { run(); }) {}
  ~BoxWatcher() { stop(); }

  void stop()
  {
    m_stop = true;
    if (m_thread.joinable()) {
      m_thread.join();
    }
  }

  std::vector<QString> boxes()
  {
    std::lock_guard<std::mutex> g(m_mutex);
    return m_boxes;
  }

  int count() { return static_cast<int>(boxes().size()); }

  // true when some box contained the text
  bool saw(const QString& text)
  {
    for (const QString& b : boxes()) {
      if (b.contains(text)) {
        return true;
      }
    }
    return false;
  }

private:
  static BOOL CALLBACK enumProc(HWND h, LPARAM lp)
  {
    auto* self = reinterpret_cast<BoxWatcher*>(lp);
    wchar_t cls[32] = {};
    ::GetClassNameW(h, cls, 32);
    DWORD pid = 0;
    ::GetWindowThreadProcessId(h, &pid);
    if (std::wcscmp(cls, L"#32770") == 0 && pid == ::GetCurrentProcessId() &&
        ::IsWindowVisible(h)) {
      wchar_t title[256] = {};
      wchar_t text[4096] = {};
      ::GetWindowTextW(h, title, 256);
      ::GetDlgItemTextW(h, 0xFFFF, text, 4096);
      {
        std::lock_guard<std::mutex> g(self->m_mutex);
        self->m_boxes.push_back(QString::fromWCharArray(title) + "|" +
                                QString::fromWCharArray(text));
      }
      // the OK button's click (a WM_COMMAND posted to the box is ignored)
      HWND ok = ::GetDlgItem(h, IDOK);
      ::PostMessageW(ok != nullptr ? ok : h, ok != nullptr ? BM_CLICK : WM_CLOSE, 0, 0);
      ::Sleep(50);
    }
    return TRUE;
  }

  void run()
  {
    while (!m_stop) {
      ::EnumWindows(enumProc, reinterpret_cast<LPARAM>(this));
      ::Sleep(15);
    }
  }

  std::atomic<bool> m_stop;
  std::mutex m_mutex;
  std::vector<QString> m_boxes;
  std::thread m_thread;
};
}  // namespace uitest

#define CHECK(x)                                                                       \
  do {                                                                                 \
    if (x) {                                                                           \
      ++uitest::passed;                                                                \
    } else {                                                                           \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                         \
      ++uitest::failures;                                                              \
    }                                                                                  \
  } while (0)

// QString comparison that prints both sides on failure
#define CHECK_STR(a, b)                                                                \
  do {                                                                                 \
    const QString check_a_ = (a);                                                      \
    const QString check_b_ = (b);                                                      \
    if (check_a_ == check_b_) {                                                        \
      ++uitest::passed;                                                                \
    } else {                                                                           \
      std::printf("FAIL %s:%d: %s == %s\n  got \"%s\"\n  expected \"%s\"\n", __FILE__, \
                  __LINE__, #a, #b, check_a_.toUtf8().constData(),                     \
                  check_b_.toUtf8().constData());                                      \
      ++uitest::failures;                                                              \
    }                                                                                  \
  } while (0)
