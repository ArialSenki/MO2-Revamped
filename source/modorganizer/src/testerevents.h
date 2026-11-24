#pragma once

// MO2 Revamped: Tester mode. While a tester has it on (Help > Help test MO2
// Revamped), MO2 writes one JSON line per feature it used and how it went into
// <the folder of MO2-Revamped-Global.ini>/Tester/events.jsonl; the Tester mode
// plugin (plugins/mo2_revamped_tester) shows them as a checklist per game and
// puts them, anonymized, into the test report. Nothing is sent anywhere.
//
// Off (the default) every call returns after reading one atomic flag. This
// file needs only Qt Core, so its unit test builds it alone.

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <cstdint>

namespace TesterEvents
{

enum class Result
{
  Ok,
  Failed,
  Warning,
  Info
};

// whether a test session is on
bool active() noexcept;
void setActive(bool on);

// the folder events.jsonl goes into; empty: nothing is written
void setDirectory(const QString& directory);
QString directory();
QString eventsFile();
QString previousEventsFile();

// the managed game's short name ("SkyrimSE"), the game of the events that
// don't name one
void setGame(const QString& shortName);
QString game();

// one event: a feature id ("install.fomod"), its outcome, a short detail and
// how long it took in ms (-1: not timed); game empty: the managed game's
void record(const QString& feature, Result result, const QString& detail = {},
            qint64 ms = -1, const QString& game = {});

// a timer by name for features that start and end in different functions
// (the directory refresh): begin() does nothing while off, and elapsed() is -1
// for a timer never begun
void begin(const char* key);
qint64 elapsed(const char* key);

// an error of MO2's log: "log.error", or "python.exception" for a Python
// traceback; each message once per run
void recordLogError(const std::string& message);

// --- the pure parts, for the unit test -----------------------------------

const char* resultName(Result result) noexcept;

// the feature id of an installer plugin: "install.fomod", "install.bain", ...
QString installerFeature(const QString& installerName);

// how a program's exit code reads: 0 ok, an NTSTATUS error (0xC0000005 and
// the like) a crash, anything else a warning; detail says which
Result exitCodeResult(std::uint32_t exitCode, QString* detail);

// the JSON line of an event (with its trailing newline)
QByteArray formatLine(const QDateTime& utc, const QString& feature,
                      const QString& game, Result result, const QString& detail,
                      qint64 ms);

// whether one more event of this feature and outcome may be written in this
// run: the frequent ones (a refresh, a mod enabled) only the first times,
// problems more often, everything up to a total
bool admit(const QString& feature, Result result);
void resetCountsForTest();

// the size events.jsonl may reach before it becomes events.previous.jsonl
constexpr qint64 MaxFileSize = 8 * 1024 * 1024;
constexpr int MaxDetail      = 300;

}  // namespace TesterEvents
