// MO2 Revamped: tests for Tester mode's event recorder (testerevents.cpp):
// the installer ids, how exit codes read, the JSON line, the per-run caps,
// that nothing is written while it is off, and the Python tracebacks.
// Build and run: run.ps1 in this folder.
//   testerevents_test <work folder>
#include "testerevents.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <cstdio>

#include <windows.h>

using namespace TesterEvents;

namespace
{
int g_passed = 0;
int g_failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++g_passed;
  } else {
    ++g_failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}
#define CHECK(x) check((x), #x, __LINE__)

QList<QJsonObject> readEvents(const QString& file)
{
  QList<QJsonObject> out;
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly)) {
    return out;
  }
  for (const QByteArray& line : f.readAll().split('\n')) {
    if (!line.trimmed().isEmpty()) {
      out.append(QJsonDocument::fromJson(line).object());
    }
  }
  return out;
}
}  // namespace

int main(int argc, char** argv)
{
  if (argc < 2) {
    std::printf("usage: testerevents_test <work folder>\n");
    return 2;
  }
  const QString work = QString::fromLocal8Bit(argv[1]);
  QDir(work).removeRecursively();
  QDir().mkpath(work);

  // installer names as the plugins give them
  CHECK(installerFeature("Fomod Installer") == "install.fomod");
  CHECK(installerFeature("Fomod Installer C#") == "install.fomod");
  CHECK(installerFeature("BAIN Installer") == "install.bain");
  CHECK(installerFeature("BAIN Wizard Installer") == "install.bain_wizard");
  CHECK(installerFeature("Simple Installer") == "install.quick");
  CHECK(installerFeature("Manual Installer") == "install.manual");
  CHECK(installerFeature("Bundle Installer") == "install.bundle");
  CHECK(installerFeature("Omod Installer") == "install.omod");
  CHECK(installerFeature("Elden Ring Archive Layout Installer") == "install.er_organizer");
  CHECK(installerFeature("Something New") == "install.other");

  // exit codes
  QString detail;
  CHECK(exitCodeResult(0, &detail) == Result::Ok);
  CHECK(exitCodeResult(0xC0000005u, &detail) == Result::Failed);
  CHECK(detail.contains("0xC0000005"));
  CHECK(exitCodeResult(0xC0000409u, nullptr) == Result::Failed);
  CHECK(exitCodeResult(0xE06D7363u, nullptr) == Result::Failed);
  CHECK(exitCodeResult(1, &detail) == Result::Warning);
  CHECK(detail.startsWith("exit code 1 "));

  // the line: one object, the detail on one line and shortened
  {
    const QDateTime t = QDateTime::fromString("2026-11-24T10:00:00.250Z", Qt::ISODateWithMs);
    const QByteArray line =
        formatLine(t, "install.fomod", "SkyrimSE", Result::Ok,
                   "a\nb\r\n" + QString(400, QLatin1Char('x')), 1234);
    CHECK(line.endsWith('\n'));
    CHECK(line.count('\n') == 1);
    const QJsonObject o = QJsonDocument::fromJson(line).object();
    CHECK(o.value("feature").toString() == "install.fomod");
    CHECK(o.value("game").toString() == "SkyrimSE");
    CHECK(o.value("result").toString() == "ok");
    CHECK(o.value("source").toString() == "mo2");
    CHECK(o.value("ms").toInteger() == 1234);
    CHECK(o.value("time").toString().startsWith("2026-11-24T10:00:00.250"));
    CHECK(o.value("detail").toString().size() == MaxDetail);
    CHECK(o.value("detail").toString().startsWith("a b"));
    const QJsonObject untimed = QJsonDocument::fromJson(
        formatLine(t, "theme.change", "", Result::Info, "", -1)).object();
    CHECK(!untimed.contains("ms"));
    CHECK(!untimed.contains("detail"));
  }

  // caps: 25 of a working feature per run, 100 of its problems
  {
    resetCountsForTest();
    int ok = 0;
    for (int i = 0; i < 60; ++i) {
      ok += admit("vfs.refresh", Result::Ok) ? 1 : 0;
    }
    CHECK(ok == 25);
    int bad = 0;
    for (int i = 0; i < 150; ++i) {
      bad += admit("vfs.refresh", Result::Failed) ? 1 : 0;
    }
    CHECK(bad == 100);
    CHECK(admit("install.fomod", Result::Ok));
    resetCountsForTest();
  }

  // nothing written while off
  setDirectory(work);
  setGame("SkyrimSE");
  setActive(false);
  record("install.fomod", Result::Ok, "off");
  CHECK(!QFile::exists(eventsFile()));
  begin("t");
  CHECK(elapsed("t") == -1);

  // on: written, with the managed game or the one given
  setActive(true);
  record("install.fomod", Result::Ok, "on", 10);
  record("instance.create", Result::Ok, "made", -1, "Starfield");
  {
    const auto events = readEvents(eventsFile());
    CHECK(events.size() == 2);
    if (events.size() == 2) {
      CHECK(events[0].value("game").toString() == "SkyrimSE");
      CHECK(events[0].value("detail").toString() == "on");
      CHECK(events[1].value("game").toString() == "Starfield");
    }
  }
  begin("t");
  CHECK(elapsed("t") >= 0);
  CHECK(elapsed("t") == -1);

  // a Python traceback written a piece at a time is one event: the exception
  QFile::remove(eventsFile());
  resetCountsForTest();
  recordLogError("Traceback (most recent call last):");
  recordLogError("  File \"plugin.py\", line 3, in f");
  recordLogError("    raise KeyError('x')");
  recordLogError("KeyError: 'x'");
  recordLogError("couldn't open the file");
  recordLogError("couldn't open the file");  // the same error once per run
  recordLogError("Traceback (most recent call last):\n  File \"a.py\"\nValueError: bad\n");
  {
    const auto events = readEvents(eventsFile());
    CHECK(events.size() == 3);
    if (events.size() == 3) {
      CHECK(events[0].value("feature").toString() == "python.exception");
      CHECK(events[0].value("detail").toString() == "KeyError: 'x'");
      CHECK(events[0].value("result").toString() == "failed");
      CHECK(events[1].value("feature").toString() == "log.error");
      CHECK(events[2].value("feature").toString() == "python.exception");
      CHECK(events[2].value("detail").toString() == "ValueError: bad");
    }
  }
  // pybind11's "At:" frames and empty pieces are no events of their own
  QFile::remove(eventsFile());
  resetCountsForTest();
  recordLogError("failed to initialize plugin x.py: ModuleNotFoundError: No module named 'y'");
  recordLogError("");
  recordLogError("At:");
  recordLogError("  D:/plugins/x.py(11): <module>");
  recordLogError("another error after the frames");
  {
    const auto events = readEvents(eventsFile());
    CHECK(events.size() == 2);
    if (events.size() == 2) {
      CHECK(events[1].value("detail").toString() == "another error after the frames");
    }
  }
  // the folder's files and the game, as set
  CHECK(previousEventsFile() == QDir(directory()).filePath("events.previous.jsonl"));
  setGame("Fallout4");
  CHECK(game() == "Fallout4");

  // a warning is written as one
  QFile::remove(eventsFile());
  resetCountsForTest();
  record("vfs.refresh", Result::Warning, "careful");
  {
    const auto events = readEvents(eventsFile());
    CHECK(events.size() == 1 && events[0].value("result").toString() == "warning");
  }

  // no folder to write to: nothing is, and nothing is counted
  setDirectory(QString());
  CHECK(eventsFile().isEmpty() && previousEventsFile().isEmpty());
  record("vfs.refresh", Result::Ok, "nowhere");
  setDirectory(work);

  // an events file someone else holds open without sharing: the event is lost, not the program
  {
    QFile::remove(eventsFile());
    { QFile f(eventsFile()); CHECK(f.open(QIODevice::WriteOnly)); }
    HANDLE held = ::CreateFileW(QDir::toNativeSeparators(eventsFile()).toStdWString().c_str(),
                                GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                                nullptr);
    resetCountsForTest();
    record("vfs.refresh", Result::Ok, "held");
    if (held != INVALID_HANDLE_VALUE) {
      ::CloseHandle(held);
    }
    CHECK(readEvents(eventsFile()).isEmpty());
  }

  // a file over the size limit is set aside as the previous one
  {
    QFile::remove(eventsFile());
    QFile::remove(previousEventsFile());
    QFile big(eventsFile());
    CHECK(big.open(QIODevice::WriteOnly) && big.resize(MaxFileSize + 1));
    big.close();
    resetCountsForTest();
    record("vfs.refresh", Result::Ok, "rotated");
    CHECK(QFileInfo(previousEventsFile()).size() == MaxFileSize + 1);
    const auto events = readEvents(eventsFile());
    CHECK(events.size() == 1 && events[0].value("detail").toString() == "rotated");
    QFile::remove(previousEventsFile());
  }

  // more events than a run may write: the rest are dropped
  {
    QFile::remove(eventsFile());
    resetCountsForTest();
    for (int i = 0; i < 3100; ++i) {
      record(QString("many.%1").arg(i / 20), Result::Ok, "x");
    }
    CHECK(readEvents(eventsFile()).size() == 3000);
  }

  // log errors while the tester events are off
  setActive(false);
  recordLogError("an error while off");
  CHECK(readEvents(eventsFile()).size() == 3000);

  std::printf("testerevents_test: %d passed, %d failed\n", g_passed, g_failed);
  return g_failed == 0 ? 0 : 1;
}
