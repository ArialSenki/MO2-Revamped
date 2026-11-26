// MO2 Revamped: shared bits of the organizer logic tests (not shipped): a CHECK macro, a
// pass/fail count, "--out <file>" (the test's output goes to that file, which
// coverage.ps1 reads when the test runs on the private desktop), a scratch folder under
// the temp folder and a few file helpers.
#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kit
{
inline int passed = 0;
inline int failed = 0;

inline void check(bool ok, const char* what, int line)
{
  // MO2R_TEST_TRACE=1 prints every line as it passes, to find where a crash is
  static const bool trace = std::getenv("MO2R_TEST_TRACE") != nullptr;
  if (trace) {
    std::fprintf(stderr, "check line %d\n", line);
  }
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}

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
  std::printf("%s: %d passed, %d failed\n", name, passed, failed);
  std::fflush(stdout);
  return failed == 0 ? 0 : 1;
}

// a fresh, empty scratch folder for this test
inline QString scratch(const QString& name)
{
  const QString dir = QDir::tempPath() + "/mo2r-orgtest-" + name;
  QDir(dir).removeRecursively();
  QDir().mkpath(dir);
  return dir;
}

inline void write(const QString& path, const QByteArray& data = "x")
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(data);
  }
}

inline QByteArray read(const QString& path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  return f.readAll();
}
}  // namespace kit

#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)
