#include "testerevents.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <atomic>
#include <mutex>

#include <Windows.h>

namespace TesterEvents
{

namespace
{
std::atomic<bool> g_active{false};

// the rest is read and written under this lock: events come from the UI
// thread, the installer's and the refresher's threads and the log callback
std::mutex g_mutex;
QString g_directory;
QString g_game;
QHash<QString, int> g_counts;
int g_total = 0;
QHash<QByteArray, qint64> g_timers;
QSet<uint> g_loggedErrors;
bool g_inTraceback = false;
bool g_inFrames    = false;

// "D:/x/plugin.py(11): <module>", a frame of pybind11's "At:" list
bool isFrameLine(const QString& text)
{
  static const QRegularExpression frame(QStringLiteral(R"(\(\d+\):\s*\S)"));
  return frame.match(text).hasMatch() && !text.contains(QLatin1String("Error"));
}

// per run: a feature that works is shown once in the checklist, so its tenth
// refresh adds nothing; problems are what the report is for
constexpr int MaxOkPerFeature      = 25;
constexpr int MaxProblemPerFeature = 100;
constexpr int MaxTotal             = 3000;
constexpr int MaxLoggedErrors      = 300;

QString shortened(QString text)
{
  text.replace(QLatin1Char('\r'), QLatin1Char(' '));
  text.replace(QLatin1Char('\n'), QLatin1Char(' '));
  text = text.trimmed();
  if (text.size() > MaxDetail) {
    text = text.left(MaxDetail - 1) + QChar(0x2026);
  }
  return text;
}

// appended with FILE_APPEND_DATA: the Python side appends to the same file,
// and an append this way is one write at the end, never interleaved with theirs
void appendLine(const QString& file, const QString& previous, const QByteArray& line)
{
  const std::wstring path = QDir::toNativeSeparators(file).toStdWString();

  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) {
    const qint64 size =
        (static_cast<qint64>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (size + line.size() > MaxFileSize) {
      ::MoveFileExW(path.c_str(),
                    QDir::toNativeSeparators(previous).toStdWString().c_str(),
                    MOVEFILE_REPLACE_EXISTING);
    }
  }

  HANDLE h = ::CreateFileW(path.c_str(), FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD written = 0;
  ::WriteFile(h, line.constData(), static_cast<DWORD>(line.size()), &written, nullptr);
  ::CloseHandle(h);
}
}  // namespace

bool active() noexcept
{
  return g_active.load(std::memory_order_relaxed);
}

void setActive(bool on)
{
  {
    std::scoped_lock lock(g_mutex);
    // a new session counts from zero
    if (on && !g_active.load()) {
      g_counts.clear();
      g_total = 0;
      g_loggedErrors.clear();
      g_timers.clear();
    }
  }
  g_active.store(on);
}

void setDirectory(const QString& directory)
{
  std::scoped_lock lock(g_mutex);
  g_directory = directory;
}

QString directory()
{
  std::scoped_lock lock(g_mutex);
  return g_directory;
}

QString eventsFile()
{
  const QString dir = directory();
  return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("events.jsonl"));
}

QString previousEventsFile()
{
  const QString dir = directory();
  return dir.isEmpty() ? QString()
                       : QDir(dir).filePath(QStringLiteral("events.previous.jsonl"));
}

void setGame(const QString& shortName)
{
  std::scoped_lock lock(g_mutex);
  g_game = shortName;
}

QString game()
{
  std::scoped_lock lock(g_mutex);
  return g_game;
}

const char* resultName(Result result) noexcept
{
  switch (result) {
  case Result::Ok:
    return "ok";
  case Result::Failed:
    return "failed";
  case Result::Warning:
    return "warning";
  case Result::Info:
  default:
    return "info";
  }
}

QString installerFeature(const QString& installerName)
{
  const QString n = installerName.toLower();
  if (n.contains(QLatin1String("fomod"))) {
    return QStringLiteral("install.fomod");
  }
  if (n.contains(QLatin1String("wizard"))) {
    return QStringLiteral("install.bain_wizard");
  }
  if (n.contains(QLatin1String("bain"))) {
    return QStringLiteral("install.bain");
  }
  if (n.contains(QLatin1String("elden ring")) || n.contains(QLatin1String("archive layout"))) {
    return QStringLiteral("install.er_organizer");
  }
  if (n.contains(QLatin1String("simple")) || n.contains(QLatin1String("quick"))) {
    return QStringLiteral("install.quick");
  }
  if (n.contains(QLatin1String("manual"))) {
    return QStringLiteral("install.manual");
  }
  if (n.contains(QLatin1String("bundle"))) {
    return QStringLiteral("install.bundle");
  }
  if (n.contains(QLatin1String("omod"))) {
    return QStringLiteral("install.omod");
  }
  return QStringLiteral("install.other");
}

Result exitCodeResult(std::uint32_t exitCode, QString* detail)
{
  if (exitCode == 0) {
    if (detail) {
      *detail = QStringLiteral("exit code 0");
    }
    return Result::Ok;
  }
  const QString hex =
      QStringLiteral("0x%1").arg(exitCode, 8, 16, QLatin1Char('0')).toUpper().replace(
          QLatin1String("0X"), QLatin1String("0x"));
  // NTSTATUS errors: an access violation (0xC0000005), a stack overflow
  // (0xC00000FD), a heap corruption (0xC0000374), a fail fast (0xC0000409)
  if ((exitCode & 0xC0000000u) == 0xC0000000u) {
    if (detail) {
      *detail = QStringLiteral("crashed, exit code %1").arg(hex);
    }
    return Result::Failed;
  }
  // terminated from the lock window or the task manager
  if (detail) {
    *detail = QStringLiteral("exit code %1 (%2)").arg(exitCode).arg(hex);
  }
  return Result::Warning;
}

QByteArray formatLine(const QDateTime& utc, const QString& feature, const QString& game,
                      Result result, const QString& detail, qint64 ms)
{
  QJsonObject o;
  o.insert(QStringLiteral("time"), utc.toUTC().toString(Qt::ISODateWithMs));
  o.insert(QStringLiteral("source"), QStringLiteral("mo2"));
  o.insert(QStringLiteral("feature"), feature);
  o.insert(QStringLiteral("game"), game);
  o.insert(QStringLiteral("result"), QString::fromLatin1(resultName(result)));
  if (!detail.isEmpty()) {
    o.insert(QStringLiteral("detail"), shortened(detail));
  }
  if (ms >= 0) {
    o.insert(QStringLiteral("ms"), ms);
  }
  return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

bool admit(const QString& feature, Result result)
{
  const bool problem = result == Result::Failed || result == Result::Warning;
  if (g_total >= MaxTotal) {
    return false;
  }
  int& count = g_counts[feature + (problem ? QStringLiteral("|p") : QStringLiteral("|o"))];
  if (count >= (problem ? MaxProblemPerFeature : MaxOkPerFeature)) {
    return false;
  }
  ++count;
  ++g_total;
  return true;
}

void resetCountsForTest()
{
  std::scoped_lock lock(g_mutex);
  g_counts.clear();
  g_total = 0;
  g_loggedErrors.clear();
  g_inTraceback = false;
  g_inFrames    = false;
}

void record(const QString& feature, Result result, const QString& detail, qint64 ms,
            const QString& gameName)
{
  // an event can't start another one (a log error while one is written)
  thread_local bool recording = false;
  if (!active() || recording) {
    return;
  }
  recording = true;
  struct Done
  {
    bool& flag;
    ~Done() { flag = false; }
  } done{recording};

  QString file;
  QString previous;
  QByteArray line;
  {
    std::scoped_lock lock(g_mutex);
    if (g_directory.isEmpty() || !admit(feature, result)) {
      return;
    }
    file     = QDir(g_directory).filePath(QStringLiteral("events.jsonl"));
    previous = QDir(g_directory).filePath(QStringLiteral("events.previous.jsonl"));
    line     = formatLine(QDateTime::currentDateTimeUtc(), feature,
                          gameName.isEmpty() ? g_game : gameName, result, detail, ms);
  }
  static std::mutex fileMutex;
  std::scoped_lock lock(fileMutex);
  QDir().mkpath(QFileInfo(file).absolutePath());
  appendLine(file, previous, line);
}

void begin(const char* key)
{
  if (!active()) {
    return;
  }
  std::scoped_lock lock(g_mutex);
  g_timers.insert(QByteArray(key), QDateTime::currentMSecsSinceEpoch());
}

qint64 elapsed(const char* key)
{
  std::scoped_lock lock(g_mutex);
  auto it = g_timers.find(QByteArray(key));
  if (it == g_timers.end()) {
    return -1;
  }
  const qint64 ms = QDateTime::currentMSecsSinceEpoch() - it.value();
  g_timers.erase(it);
  return ms;
}

void recordLogError(const std::string& message)
{
  if (!active()) {
    return;
  }
  const QString text = QString::fromStdString(message);
  QString feature    = QStringLiteral("log.error");
  QString detail;
  {
    std::scoped_lock lock(g_mutex);
    // plugin_python writes a traceback to the log a piece at a time: its
    // header, the indented frames, then the exception itself, which is the
    // event
    if (text.contains(QLatin1String("Traceback (most recent call last)"))) {
      const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
      QString last;
      for (const auto& l : lines) {
        if (!l.trimmed().isEmpty() && !l.startsWith(QLatin1Char(' ')) &&
            !l.startsWith(QLatin1String("Traceback"))) {
          last = l;
        }
      }
      if (last.isEmpty()) {
        g_inTraceback = true;
        return;
      }
      detail = last;
      feature = QStringLiteral("python.exception");
    } else if (text.trimmed().isEmpty()) {
      return;
    } else if (text.trimmed() == QLatin1String("At:")) {
      // pybind11's exception text: "At:" and then a line per frame
      // ("plugin.py(11): <module>"), after the error it already logged
      g_inFrames = true;
      return;
    } else if (g_inFrames && isFrameLine(text)) {
      return;
    } else if (g_inTraceback) {
      if (text.startsWith(QLatin1Char(' ')) || text.trimmed().isEmpty()) {
        return;
      }
      g_inTraceback = false;
      feature       = QStringLiteral("python.exception");
      detail        = text;
    } else {
      g_inFrames = false;
      detail     = text;
    }
    const uint key = qHash(feature + detail.left(200));
    if (g_loggedErrors.contains(key) || g_loggedErrors.size() >= MaxLoggedErrors) {
      return;
    }
    g_loggedErrors.insert(key);
  }
  record(feature, Result::Failed, detail);
}

}  // namespace TesterEvents
