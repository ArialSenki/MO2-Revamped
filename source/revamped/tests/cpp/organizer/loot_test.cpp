// MO2 Revamped: tests for loot.cpp (not shipped): running LOOT against a fake host
// (loothost.h) whose lootcli is tool.exe (fixtures/fake_tool.cpp) printing what lootcli
// prints, through the real named pipe: the progress and log lines (also split in two
// reads, with a line that isn't lootcli's and a progress number that isn't one), the
// exit code, cancelling (while it runs and once it ended), the report file read in every
// shape it can have (missing, not json, not an object, plugins and messages of every kind,
// disabled plugins left out), the temporary report's removal, a start that fails, handles
// that cannot be waited on, the Markdown of a report, and putting the sorted load order in
// place. Everything is made in the temp folder; no real lootcli, LOOT or game is started.
// Build and run: coverage.ps1 -Only organizer -OnlyTests loot_test
#include "loot.h"

#include "spawn.h"
#include "testkit.h"
#include "testlog.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>

using namespace MOBase;

// not declared in loot.h
log::Levels levelFromLoot(lootcli::LogLevels level);

namespace
{
QString g_root;
QString g_tool;

// the fake host: what lootcli is, and what the settings and the plugin list say
struct Host : ILootHost
{
  enum class Mode
  {
    Run,          // tool.exe with toolArgs
    Fail,         // no process
    BadHandle,    // a handle nothing can wait on
    MutexHandle,  // a free mutex: waits fine, has no exit code
  };

  QString profile;
  QString report;
  QString game = "Skyrim Special Edition";
  QString gameDir;
  QString lang = "en";
  std::vector<QString> enabled;
  lootcli::LogLevels level = lootcli::LogLevels::Debug;

  Mode mode = Mode::Run;
  QStringList toolArgs;
  // runs when lootcli "starts", after Loot removed the old files
  std::function<void()> beforeStart;
  Loot* loot         = nullptr;
  bool cancelOnStart = false;

  int prepared = 0;
  QString lastArguments;
  QString lastBinary;
  QString lastDirectory;
  bool lastHooked = false;

  QString profilePath() const override { return profile; }
  QString reportPath() const override { return report; }
  void prepareVFS() override { ++prepared; }
  std::vector<QString> enabledPlugins() const override { return enabled; }
  lootcli::LogLevels lootLogLevel() const override { return level; }
  QString language() const override { return lang; }
  QString lootGameName() const override { return game; }
  QString gameDirectory() const override { return gameDir; }

  HANDLE startLootcli(QWidget*, const spawn::SpawnParameters& sp) override
  {
    lastArguments = sp.arguments;
    lastBinary    = sp.binary.filePath();
    lastDirectory = sp.currentDirectory.path();
    lastHooked    = sp.hooked;

    if (beforeStart) {
      beforeStart();
    }
    if (cancelOnStart && loot) {
      loot->cancel();
    }

    switch (mode) {
    case Mode::Fail:
      return INVALID_HANDLE_VALUE;
    case Mode::BadHandle:
      return reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(0xFFFFF0));
    case Mode::MutexHandle:
      return ::CreateMutexW(nullptr, FALSE, nullptr);
    case Mode::Run:
      break;
    }

    std::wstring line = L"\"" + QDir::toNativeSeparators(g_tool).toStdWString() + L"\"";
    for (const auto& a : toolArgs) {
      line += L" \"" + a.toStdWString() + L"\"";
    }

    STARTUPINFOW si = {};
    si.cb           = sizeof(si);
    si.dwFlags      = STARTF_USESTDHANDLES;
    si.hStdOutput   = sp.stdOut;
    si.hStdInput    = INVALID_HANDLE_VALUE;
    si.hStdError    = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION pi = {};
    if (!::CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                          nullptr, nullptr, &si, &pi)) {
      return INVALID_HANDLE_VALUE;
    }
    ::CloseHandle(pi.hThread);
    return pi.hProcess;
  }
};

struct Run
{
  bool started  = false;
  bool finished = false;
  bool result   = false;
  std::vector<std::pair<log::Levels, QString>> logs;
  std::vector<lootcli::Progress> progress;
  QString output;
  Loot::Report report;
  std::vector<QString> errors, warnings;
  qint64 ms = 0;

  bool logged(const QString& text) const
  {
    for (const auto& l : logs) {
      if (l.second.contains(text)) {
        return true;
      }
    }
    return false;
  }
};

bool has(const std::string& text)
{
  return kit::logHas(text, false);
}

Host makeHost(const QString& name)
{
  Host h;
  h.profile = g_root + "/" + name + "/profile";
  h.report  = g_root + "/" + name + "/lootreport.json";
  h.gameDir = g_root + "/" + name + "/game";
  QDir().mkpath(h.profile);
  return h;
}

// runs Loot until it finishes; `during` runs once it started
Run runLoot(Host& h, bool didUpdate = false,
            const std::function<void(Loot&)>& during = nullptr)
{
  Run r;
  kit::logLines().clear();
  std::mutex mutex;
  std::atomic<bool> done{false};
  QElapsedTimer timer;
  timer.start();

  {
    Loot loot(h);
    h.loot = &loot;

    QObject ctx;
    QObject::connect(
        &loot, &Loot::log, &ctx,
        [&](log::Levels lv, const QString& s) {
          std::lock_guard g(mutex);
          r.logs.emplace_back(lv, s);
        },
        Qt::DirectConnection);
    QObject::connect(
        &loot, &Loot::progress, &ctx,
        [&](lootcli::Progress p) {
          std::lock_guard g(mutex);
          r.progress.push_back(p);
        },
        Qt::DirectConnection);
    QObject::connect(
        &loot, &Loot::output, &ctx,
        [&](const QString& s) {
          std::lock_guard g(mutex);
          r.output += s;
        },
        Qt::DirectConnection);
    QObject::connect(
        &loot, &Loot::finished, &ctx,
        [&] {
          done = true;
        },
        Qt::DirectConnection);

    r.started = loot.start(nullptr, didUpdate);
    if (r.started) {
      if (during) {
        during(loot);
      }
      while (!done && timer.elapsed() < 30000) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
      }
      r.finished = done;
      r.result   = loot.result();
      r.report   = loot.report();
      r.errors   = loot.errors();
      r.warnings = loot.warnings();
      CHECK(loot.outPath() == h.report);
    }
    h.loot = nullptr;
  }
  r.ms = timer.elapsed();
  return r;
}

QByteArray json(const QJsonValue& v)
{
  if (v.isArray()) {
    return QJsonDocument(v.toArray()).toJson();
  }
  return QJsonDocument(v.toObject()).toJson();
}

QJsonObject msg(const QString& type, const QString& text)
{
  return QJsonObject{{"type", type}, {"text", text}};
}

// ---- pieces that need no process

void levels()
{
  using LC = lootcli::LogLevels;
  CHECK(levelFromLoot(LC::Trace) == log::Debug);
  CHECK(levelFromLoot(LC::Debug) == log::Debug);
  CHECK(levelFromLoot(LC::Info) == log::Info);
  CHECK(levelFromLoot(LC::Warning) == log::Warning);
  CHECK(levelFromLoot(LC::Error) == log::Error);
  CHECK(levelFromLoot(static_cast<LC>(99)) == log::Info);
}

void markdown()
{
  // messages
  CHECK((Loot::Message{log::Error, "bad"}.toMarkdown()) == "**Error**: bad");
  CHECK((Loot::Message{log::Warning, "hmm"}.toMarkdown()) == "**Warning**: hmm");
  CHECK((Loot::Message{log::Info, "fyi"}.toMarkdown()) == "fyi");
  CHECK((Loot::Message{log::Debug, "dbg"}.toMarkdown()) == "dbg");

  // the dirty and clean records
  Loot::Dirty clean;
  CHECK(clean.toString(true) == "Verified clean by ?");
  clean.cleaningUtility = "TES5Edit";
  CHECK(clean.toString(true) == "Verified clean by TES5Edit");
  CHECK(clean.toMarkdown(true) == "Verified clean by TES5Edit");
  CHECK(clean.toMarkdown(false).startsWith("TES5Edit found 0 ITM"));

  // both types go through queued signals, so they are registered with Qt
  CHECK(qMetaTypeId<lootcli::Progress>() != 0);
  CHECK(qMetaTypeId<MOBase::log::Levels>() != 0);

  // stats
  Loot::Stats st;
  st.time           = 1234;
  st.lootcliVersion = "1.8";
  st.lootVersion    = "0.2";
  CHECK(st.toMarkdown() == "`stats: 1.23s, lootcli 1.8, loot 0.2`");

  // a plugin with nothing to say, then with everything
  Loot::Plugin p;
  p.name = "A.esp";
  CHECK(p.toMarkdown().isEmpty());

  p.incompatibilities = {{"x.esp", "X Mod"}, {"y.esp", ""}};
  p.missingMasters    = {"m1.esm", "m2.esm"};
  p.messages          = {{log::Warning, "careful"}, {log::Info, "ok"}};
  Loot::Dirty d;
  d.cleaningUtility = "SSEEdit";
  d.itm             = 3;
  d.info            = "see page";
  p.dirty           = {d};
  const QString md  = p.toMarkdown();
  CHECK(md.startsWith("#### A.esp\n"));
  CHECK(md.contains(" - **Incompatibilities: X Mod, y.esp**\n"));
  CHECK(md.contains(" - **Missing masters: m1.esm, m2.esm**\n"));
  CHECK(md.contains(" - **Warning**: careful\n"));
  CHECK(md.contains(" - ok\n"));
  CHECK(md.contains("SSEEdit found 3 ITM"));
  CHECK(md.contains("see page"));

  // a report that failed: with no errors, with errors and warnings
  Loot::Report r;
  CHECK(r.toMarkdown().startsWith("## LOOT couldn't sort the plugins\n"));
  CHECK(r.toMarkdown().contains("No errors were reported."));
  r.errors   = {"e1"};
  r.warnings = {"w1"};
  CHECK(!r.toMarkdown().contains("No errors were reported."));
  CHECK(r.toMarkdown().contains("### Errors:\n - e1\n"));
  CHECK(r.toMarkdown().contains("### Warnings:\n - w1\n"));
  r.errors.clear();
  CHECK(r.toMarkdown().contains("### Warnings:\n - w1\n"));
  CHECK(!r.toMarkdown().contains("### Errors:"));

  // one that worked: nothing to report, then messages and plugins (one with nothing to say)
  Loot::Report ok;
  ok.okay = true;
  CHECK(ok.toMarkdown().contains("**No messages.**"));
  CHECK(!ok.toMarkdown().contains("couldn't sort"));
  ok.messages = {{log::Info, "general"}};
  ok.plugins  = {p, Loot::Plugin{"Quiet.esp"}};
  const QString okMd = ok.toMarkdown();
  CHECK(okMd.contains("### General messages\n - general\n"));
  CHECK(okMd.contains("### Plugins\n"));
  CHECK(okMd.contains("#### A.esp"));
  CHECK(!okMd.contains("Quiet.esp"));
  CHECK(!okMd.contains("No messages."));
  ok.messages.clear();
  CHECK(ok.toMarkdown().contains("### Plugins\n"));
  CHECK(!ok.toMarkdown().contains("General messages"));
  ok.plugins = {Loot::Plugin{"Quiet.esp"}};
  CHECK(ok.toMarkdown().contains("### Plugins\n"));

  // Keep the template's emphasis and list structure without reinterpreting
  // punctuation or placeholders in the report's fields.
  Loot::Plugin patch;
  patch.name              = "Patch [AE].esp";
  patch.incompatibilities = {{"One.esp", "**Optional**"}, {"Two_[SE].esm", ""}};
  patch.missingMasters    = {"Core_1.esm"};
  patch.messages          = {{log::Info, "Check [details](https://example.org/faq)"}};
  Loot::Dirty record;
  record.cleaningUtility = "Tool_2 %2";
  record.info            = "Read https://example.org/guide";
  record.itm             = 4;
  patch.dirty            = {record};
  const QString patchMd = patch.toMarkdown();
  CHECK(patchMd.startsWith("#### Patch \\[AE\\].esp\n"));
  CHECK(patchMd.contains("**Incompatibilities: \\*\\*Optional\\*\\*, Two\\_\\[SE\\].esm**"));
  CHECK(patchMd.contains("**Missing masters: Core\\_1.esm**"));
  CHECK(patchMd.contains("Check \\[details\\](<https://example.org/faq>)"));
  CHECK(patchMd.contains("Tool\\_2 %2 found 4 ITM"));
  CHECK(patchMd.contains("Read <https://example.org/guide>"));
  CHECK(record.toString(false).contains("Tool_2 %2 found 4 ITM"));
  CHECK(record.toMarkdown(true) == "Verified clean by Tool\\_2 %2");
  r.errors   = {"Patch [AE].esp"};
  r.warnings = {"A_B_C"};
  CHECK(r.toMarkdown().contains("### Errors:\n - Patch \\[AE\\].esp\n"));
  CHECK(r.toMarkdown().contains("### Warnings:\n - A\\_B\\_C\n"));
  st.lootcliVersion = "1.8 %3";
  CHECK(st.toMarkdown() == "`stats: 1.23s, lootcli 1.8 %3, loot 0.2`");
}

// ---- runs

void successfulRun()
{
  std::printf("-- success\n");
  Host h = makeHost("success");
  h.enabled = {"ENABLED.esp", "Second.esm"};
  h.toolArgs = {"binary",
                "echo", "[progress] 1",
                "echo", "[progress] 5",
                "echo", "[progress] abc",
                "echo", "[progress] 99999999999999",
                "echo", "[info] about to sort",
                "echo", "[debug] a detail",
                "echo", "[trace] a trace",
                "echo", "[warning] watch out",
                "echo", "[error] it hurts",
                "echo", "this is not lootcli's",
                "put", "[info] split ",
                "sleep", "300",
                "echo", "in two",
                "echo", "[progress] 8"};
  h.beforeStart = [&] {
    QJsonArray plugins;
    plugins.append(QJsonObject{
        {"name", "Enabled.esp"},
        {"incompatibilities",
         QJsonArray{QJsonObject{{"name", "a.esp"}, {"displayName", "A Mod"}},
                    QJsonObject{{"name", ""}}, "not an object"}},
        {"messages", QJsonArray{msg("info", "plugin note"), msg("warn", "plugin warning"),
                                msg("error", "plugin error"), msg("strange", "odd"),
                                msg("info", ""), 5}},
        {"dirty", QJsonArray{QJsonObject{{"crc", 123},
                                         {"itm", 2},
                                         {"deletedReferences", 3},
                                         {"deletedNavmesh", 4},
                                         {"cleaningUtility", "SSEEdit"},
                                         {"info", "extra"}},
                             "bad"}},
        {"clean", QJsonArray{QJsonObject{{"crc", 456}, {"cleaningUtility", "TES5Edit"}}}},
        {"missingMasters", QJsonArray{"m.esm", 4, ""}},
        {"loadsArchive", true},
        {"isMaster", true},
        {"isLightMaster", true}});
    plugins.append(QJsonObject{{"name", "Disabled.esp"}, {"isMaster", true}});
    plugins.append(QJsonObject{{"name", "Second.esm"}});
    plugins.append(QJsonObject{{"nothing", 1}});
    plugins.append(QJsonObject{});
    plugins.append(7);
    QJsonObject root{{"messages", QJsonArray{msg("info", "general")}},
                     {"plugins", plugins},
                     {"stats", QJsonObject{{"time", 1500},
                                           {"lootcliVersion", "1.8"},
                                           {"lootVersion", "0.2"}}}};
    kit::write(h.report, json(root));
    kit::write(h.profile + "/loadorder.loot.txt", "Sorted.esp\n");
  };
  // the old files that a run leaves
  kit::write(h.report, "old");
  kit::write(h.profile + "/loadorder.loot.txt", "stale");

  const Run r = runLoot(h);
  CHECK(r.started && r.finished);
  CHECK(r.result);
  CHECK(h.prepared == 1);
  CHECK(h.lastHooked);
  CHECK(h.lastBinary.endsWith("/loot/lootcli.exe"));
  CHECK(h.lastDirectory.endsWith("/loot"));
  CHECK(h.lastArguments.contains("--game Skyrim Special Edition"));
  CHECK(h.lastArguments.contains(QString("--gamePath \"%1\"").arg(h.gameDir)));
  CHECK(h.lastArguments.contains(QString("--pluginListPath \"%1/loadorder.txt\"").arg(h.profile)));
  CHECK(h.lastArguments.contains(
      QString("--pluginListOutputPath \"%1/loadorder.loot.txt\"").arg(h.profile)));
  CHECK(h.lastArguments.contains("--logLevel debug"));
  CHECK(h.lastArguments.contains(QString("--out \"%1\"").arg(h.report)));
  CHECK(h.lastArguments.contains("--language en"));
  CHECK(!h.lastArguments.contains("--skipUpdateMasterlist"));

  // the progress, in order, and the lines that weren't
  CHECK(r.progress.size() == 3);
  if (r.progress.size() == 3) {
    CHECK(r.progress[0] == lootcli::Progress::CheckingMasterlistExistence);
    CHECK(r.progress[1] == lootcli::Progress::SortingPlugins);
    CHECK(r.progress[2] == lootcli::Progress::Done);
  }
  CHECK(r.output.contains("[info] about to sort"));
  CHECK(r.errors == std::vector<QString>{"it hurts"});
  CHECK(r.warnings == std::vector<QString>{"watch out"});
  CHECK(r.logged("a detail"));
  CHECK(r.logged("about to sort"));
  CHECK(r.logged("split in two"));
  CHECK(has("unrecognised loot output: 'this is not lootcli's"));
  CHECK(has("unrecognised loot output: '[progress] abc"));
  CHECK(has("unrecognised loot output: '[progress] 99999999999999"));

  // the report
  CHECK(r.report.okay);
  CHECK(r.report.errors == r.errors);
  CHECK(r.report.warnings == r.warnings);
  CHECK(r.report.messages.size() == 1);
  CHECK(r.report.stats.time == 1500);
  CHECK(r.report.stats.lootcliVersion == "1.8");
  CHECK(r.report.stats.lootVersion == "0.2");
  CHECK(r.report.plugins.size() == 2);  // Disabled.esp and the empty ones are left out
  if (r.report.plugins.size() == 2) {
    const auto& p = r.report.plugins[0];
    CHECK(p.name == "Enabled.esp");
    CHECK(p.incompatibilities.size() == 1 && p.incompatibilities[0].name == "a.esp" &&
          p.incompatibilities[0].displayName == "A Mod");
    CHECK(p.messages.size() == 4);  // the empty text and the number are dropped
    if (p.messages.size() == 4) {
      CHECK(p.messages[0].type == log::Info && p.messages[0].text == "plugin note");
      CHECK(p.messages[1].type == log::Warning);
      CHECK(p.messages[2].type == log::Error);
      CHECK(p.messages[3].type == log::Info && p.messages[3].text == "odd");
    }
    CHECK(p.dirty.size() == 1 && p.dirty[0].crc == 123 && p.dirty[0].itm == 2 &&
          p.dirty[0].deletedReferences == 3 && p.dirty[0].deletedNavmesh == 4 &&
          p.dirty[0].cleaningUtility == "SSEEdit" && p.dirty[0].info == "extra");
    CHECK(p.clean.size() == 1 && p.clean[0].crc == 456 &&
          p.clean[0].cleaningUtility == "TES5Edit");
    CHECK((p.missingMasters == std::vector<QString>{"m.esm"}));
    CHECK(p.loadsArchive && p.isMaster && p.isLightMaster);
    const auto& q = r.report.plugins[1];
    CHECK(q.name == "Second.esm");
    CHECK(q.incompatibilities.empty() && q.messages.empty() && q.dirty.empty() &&
          q.clean.empty() && q.missingMasters.empty());
    CHECK(!q.loadsArchive && !q.isMaster && !q.isLightMaster);
  }
  CHECK(has("unknown message type 'strange'"));
  // the report is gone with Loot, and the sorted list is left for finishLootRun
  CHECK(!QFileInfo::exists(h.report));
  CHECK(kit::read(h.profile + "/loadorder.loot.txt") == "Sorted.esp\n");
  kit::logLines().clear();
}

void argumentsAndSettings()
{
  std::printf("-- arguments\n");
  Host h  = makeHost("args");
  h.level = lootcli::LogLevels::Warning;
  h.lang  = "es";
  h.toolArgs = {"exit", "0"};
  const Run r = runLoot(h, true);
  CHECK(r.started && r.finished && r.result);
  CHECK(h.lastArguments.contains("--skipUpdateMasterlist"));
  CHECK(h.lastArguments.contains("--logLevel warning"));
  CHECK(h.lastArguments.contains("--language es"));
  // no report file: the run worked, the report says why it is empty
  CHECK(r.report.okay);
  CHECK(r.report.plugins.empty() && r.report.messages.empty());
  CHECK(r.logged("failed to open file"));
}

void exitCode()
{
  std::printf("-- exit code\n");
  Host h = makeHost("exit");
  h.toolArgs = {"binary", "echo", "[error] it broke", "exit", "3"};
  h.beforeStart = [&] { kit::write(h.report, "{}"); };
  const Run r = runLoot(h);
  CHECK(r.started && r.finished);
  CHECK(!r.result);
  CHECK(r.logged("LOOT stopped with error code 0x3"));
  CHECK(!r.report.okay);
  CHECK(r.report.plugins.empty());  // the report file isn't read after a failure
  CHECK(r.report.errors == std::vector<QString>{"it broke"});
  CHECK(r.report.toMarkdown().contains("### Errors:"));
}

void cancelling()
{
  std::printf("-- cancel\n");
  {
    // while lootcli runs: it is ended, and a second request does nothing
    Host h     = makeHost("cancel1");
    h.toolArgs = {"sleep", "20000"};
    const Run r = runLoot(h, false, [](Loot& loot) {
      QThread::msleep(300);
      loot.cancel();
      loot.cancel();
    });
    CHECK(r.started && r.finished);
    CHECK(!r.result);
    CHECK(r.ms < 15000);
    CHECK(has("loot received cancel request"));
    CHECK(has("lootcli terminated"));
  }
  {
    // asked just as lootcli ends: it counts as cancelled
    Host h        = makeHost("cancel2");
    h.toolArgs    = {"exit", "0"};
    h.cancelOnStart = true;
    const Run r   = runLoot(h);
    CHECK(r.started && r.finished);
    CHECK(!r.result);
    CHECK(!r.logged("LOOT stopped"));
    CHECK(!r.report.okay);
  }
}

void startFailures()
{
  std::printf("-- start failures\n");
  {
    Host h  = makeHost("nostart");
    h.mode  = Host::Mode::Fail;
    const Run r = runLoot(h);
    CHECK(!r.started);
    CHECK(h.prepared == 1);
  }
  {
    // lootcli can't be started: the user is told (a signal Loot emits itself)
    Host h = makeHost("nostart2");
    h.mode = Host::Mode::Fail;
    std::vector<QString> told;
    {
      Loot loot(h);
      QObject ctx;
      QObject::connect(&loot, &Loot::log, &ctx, [&](log::Levels lv, const QString& s) {
        if (lv == log::Error) {
          told.push_back(s);
        }
      });
      CHECK(!loot.start(nullptr, false));
    }
    CHECK(told.size() == 1 && told[0] == "failed to start loot");
  }
  {
    // a Loot that owns its host (the one the running program makes)
    Host h = makeHost("owned");
    h.mode = Host::Mode::Fail;
    Loot loot(std::make_unique<Host>(h));
    CHECK(!loot.start(nullptr, false));
    CHECK(loot.outPath() == h.report);
  }
  {
    // a process that can't be waited on
    Host h = makeHost("badhandle");
    h.mode = Host::Mode::BadHandle;
    const Run r = runLoot(h);
    CHECK(r.started && r.finished);
    CHECK(!r.result);
    CHECK(has("failed to wait on loot process"));
  }
  {
    // a handle that is signalled at once (a free mutex) and has no exit code
    Host h = makeHost("noexitcode");
    h.mode = Host::Mode::MutexHandle;
    const Run r = runLoot(h);
    CHECK(r.started && r.finished);
    CHECK(!r.result);
    CHECK(has("failed to get exit code for loot"));
  }
}

void reportFiles()
{
  std::printf("-- report files\n");
  // not json
  {
    Host h = makeHost("notjson");
    h.enabled = {"a.esp"};
    h.toolArgs = {"exit", "0"};
    h.beforeStart = [&] { kit::write(h.report, "this is { not json"); };
    const Run r = runLoot(h);
    CHECK(r.finished && r.result);
    CHECK(r.logged("invalid json"));
    CHECK(r.report.okay && r.report.plugins.empty());
  }
  // json, but an array: the exception is caught in the thread and the run still ends
  {
    Host h = makeHost("array");
    h.toolArgs = {"exit", "0"};
    h.beforeStart = [&] { kit::write(h.report, "[1, 2]"); };
    const Run r = runLoot(h);
    CHECK(r.finished);
    CHECK(has("root is an array, not an object"));
    CHECK(has("unhandled exception in loot thread"));
  }
  // an empty object: stats missing, plugins and messages optional
  {
    Host h = makeHost("empty");
    h.toolArgs = {"exit", "0"};
    h.beforeStart = [&] { kit::write(h.report, "{}"); };
    const Run r = runLoot(h);
    CHECK(r.finished && r.result && r.report.okay);
    CHECK(r.report.plugins.empty() && r.report.messages.empty());
    CHECK(has("property 'stats' is missing"));
  }
  // wrong types everywhere: each is warned about and skipped
  {
    Host h = makeHost("wrongtypes");
    h.enabled = {"a.esp"};
    h.toolArgs = {"exit", "0"};
    h.beforeStart = [&] {
      QJsonObject root{{"messages", "no"},
                       {"plugins", QJsonArray{QJsonObject{{"name", 5}},
                                              QJsonObject{{"name", "a.esp"},
                                                          {"incompatibilities", 1},
                                                          {"messages", "x"},
                                                          {"dirty", false},
                                                          {"clean", QJsonArray{3}},
                                                          {"missingMasters", "x"},
                                                          {"loadsArchive", "yes"}}}},
                       {"stats", "none"}};
      kit::write(h.report, json(root));
    };
    const Run r = runLoot(h);
    CHECK(r.finished && r.result);
    CHECK(r.report.plugins.size() == 1);
    if (r.report.plugins.size() == 1) {
      const auto& p = r.report.plugins[0];
      CHECK(p.incompatibilities.empty() && p.messages.empty() && p.missingMasters.empty());
      CHECK(!p.loadsArchive);
      // a record that isn't an object says nothing: it isn't kept
      CHECK(p.clean.empty());
    }
    CHECK(has("'messages' is a a string, not a"));
  }
  kit::logLines().clear();
}

void reportRemoval()
{
  std::printf("-- report removal\n");
  // the temporary report that can't be removed is reported, not fatal
  Host h     = makeHost("locked");
  h.toolArgs = {"exit", "0"};
  HANDLE lock = INVALID_HANDLE_VALUE;
  h.beforeStart = [&] {
    kit::write(h.report, "{}");
    lock = ::CreateFileW(QDir::toNativeSeparators(h.report).toStdWString().c_str(),
                         GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                         nullptr);
  };
  // the file is read while locked: opening it fails, which is reported too
  Run r;
  {
    r = runLoot(h);
  }
  CHECK(r.finished);
  CHECK(lock != INVALID_HANDLE_VALUE);
  CHECK(has("failed to remove temporary loot json report"));
  if (lock != INVALID_HANDLE_VALUE) {
    ::CloseHandle(lock);
  }
  QFile::remove(h.report);
  kit::logLines().clear();
}

void slowOutput()
{
  std::printf("-- slow output\n");
  // output after a long silence: the read that was pending times out, then completes
  Host h     = makeHost("slow");
  h.toolArgs = {"binary", "echo", "[info] first", "sleep", "1300", "echo", "[info] second",
                "sleep", "700"};
  h.beforeStart = [&] { kit::write(h.report, "{}"); };
  const Run r = runLoot(h);
  CHECK(r.finished && r.result);
  CHECK(r.logged("first") && r.logged("second"));
}

void lastLines()
{
  std::printf("-- last lines\n");
  // lines written one after the other just before lootcli ends: all of them are read, also
  // those that arrive after the read that was waiting
  for (int i = 0; i < 5; ++i) {
    Host h     = makeHost(QString("last%1").arg(i));
    h.toolArgs = {"binary", "sleep", "400", "echo", "[info] one", "sleep", QString::number(130 + 10 * i),
                  "echo", "[error] two",
                  "echo", "[error] three", "echo", "[progress] 8"};
    h.beforeStart = [&] { kit::write(h.report, "{}"); };
    const Run r   = runLoot(h);
    CHECK(r.finished && r.result);
    CHECK((r.errors == std::vector<QString>{"two", "three"}));
    CHECK(r.progress.size() == 1);
  }
}

// ---- finishLootRun

void finishing()
{
  std::printf("-- finishing\n");
  Host h  = makeHost("finish");
  const QString sorted = h.profile + "/loadorder.loot.txt";
  const QString target = h.profile + "/loadorder.txt";

  // LOOT worked: the sorted order replaces the old one
  kit::write(target, "old");
  kit::write(sorted, "new");
  CHECK(finishLootRun(h, true));
  CHECK(kit::read(target) == "new");
  CHECK(!QFileInfo::exists(sorted));

  // it worked but wrote no list: the order stays
  CHECK(finishLootRun(h, true));
  CHECK(kit::read(target) == "new");

  // LOOT failed: the order isn't touched and the sorted file is removed
  kit::write(sorted, "partial");
  CHECK(!finishLootRun(h, false));
  CHECK(kit::read(target) == "new");
  CHECK(!QFileInfo::exists(sorted));

  // it worked, but the order can't be put in place (the target is a folder)
  QFile::remove(target);
  QDir().mkpath(target + "/inner");
  kit::write(target + "/inner/x", "x");
  kit::write(sorted, "new");
  CHECK(!finishLootRun(h, true));
  CHECK(has("can't replace"));
  CHECK(!QFileInfo::exists(sorted));
  CHECK(lootSortedLoadOrderPath(h) == sorted);
  QDir(target).removeRecursively();
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  kit::captureLog("loot_test");
  QString fixtures;
  for (int i = 1; i + 2 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      fixtures = QString::fromLocal8Bit(argv[i + 2]);
    }
  }
  g_tool = fixtures + "/tool.exe";
  if (!QFileInfo::exists(g_tool)) {
    std::printf("tool.exe not found in %s\n", qPrintable(fixtures));
    return 2;
  }
  g_root = kit::scratch("loot");

  std::printf("-- levels\n");
  levels();
  std::printf("-- markdown\n");
  markdown();
  successfulRun();
  argumentsAndSettings();
  exitCode();
  cancelling();
  startFailures();
  reportFiles();
  reportRemoval();
  slowOutput();
  lastLines();
  finishing();
  return kit::finish("loot_test");
}
