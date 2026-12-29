// MO2 Revamped: tests for commandline.cpp (not shipped): the global options, every command
// (run, reload-plugin, download, refresh, crashdump, the internal launch), shortcuts, nxm
// links, Wabbajack lists and program names, what is forwarded to the MO2 that is open, and
// what runs once the core is there.
//
// commandline.cpp is part of this translation unit: the core (and its program runner) is a
// stand-in made here, so are the console, the notices and the messages to the first
// process; moshortcut.cpp, executableslist.cpp and uibase are real. `launch` reads the
// command line of its own process, so this exe runs itself for it, with tool.exe
// (fixtures/fake_tool.cpp) as the program. No windows but message boxes (private desktop).
// Build and run: coverage.ps1 -Only organizer -OnlyTests commandline_test
#define ORGANIZERCORE_H
#define MODORGANIZER_MOMULTIPROCESS_INCLUDED

#include "env.h"
#include "envdump.h"
#include "executableslist.h"
#include "moshortcut.h"

#include <utility.h>

#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <optional>
#include <stdexcept>

namespace fake
{
inline QStringList calls;
inline int runResult   = 0;
inline int runThrows   = 0;  // 1: while running
inline bool errorShown = false;  // the runner showed its own message
inline int downloadId  = 0;
}  // namespace fake

class MOApplication
{};

class MOMultiProcess
{
public:
  QStringList sent;
  void sendMessage(const QString& message) { sent << message; }
};

class UILocker
{
public:
  enum Reasons
  {
    NoReason = 0,
    LockUI,
    OutputRequired,
    PreventExit
  };
};

class ProcessRunner
{
public:
  enum Results
  {
    Running = 1,
    Completed,
    Cancelled,
    Error
  };
  enum WaitFlag
  {
    ForCommandLine = 4
  };

  ProcessRunner& setFromShortcut(const MOShortcut& s)
  {
    fake::calls << "shortcut " + s.toString();
    return *this;
  }
  ProcessRunner& setFromFileOrExecutable(const QString& name, const QStringList& args)
  {
    fake::calls << "fileOrExecutable " + name + " [" + args.join('|') + "]";
    return *this;
  }
  ProcessRunner& setFromExecutable(const Executable& exe)
  {
    fake::calls << "executable " + exe.title();
    return *this;
  }
  ProcessRunner& setFromFile(QWidget* parent, const QFileInfo& file)
  {
    fake::calls << QString("file %1 %2").arg(parent != nullptr).arg(file.filePath());
    return *this;
  }
  ProcessRunner& setArguments(const QString& arguments)
  {
    fake::calls << "arguments " + arguments;
    return *this;
  }
  ProcessRunner& setCurrentDirectory(const QString& directory)
  {
    fake::calls << "directory " + directory;
    return *this;
  }
  ProcessRunner& setWaitForCompletion(WaitFlag flag, UILocker::Reasons reason)
  {
    fake::calls << QString("wait %1 %2").arg(int(flag)).arg(int(reason));
    return *this;
  }
  Results run()
  {
    fake::calls << "run";
    if (fake::runThrows) {
      throw std::runtime_error("no such program");
    }
    return fake::runResult ? static_cast<Results>(fake::runResult) : Completed;
  }
  bool errorShown() const { return fake::errorShown; }
};

class PluginContainer
{
public:
  void reloadPlugin(const QString& path) { fake::calls << "reload " + path; }
};

class DownloadManager
{
public:
  int startDownloadURLs(const QStringList& urls)
  {
    fake::calls << "download " + urls.join(' ');
    return fake::downloadId;
  }
};

class OrganizerCore
{
public:
  ExecutablesList executables;
  PluginContainer plugins;
  DownloadManager downloads;

  ProcessRunner processRunner() { return {}; }
  ExecutablesList* executablesList() { return &executables; }
  PluginContainer& pluginContainer() { return plugins; }
  DownloadManager* downloadManager() { return &downloads; }
  void downloadRequestedNXM(const QString& url) { fake::calls << "nxm " + url; }
  void requestWabbajackList(const QString& path) { fake::calls << "wabbajack " + path; }
  void refresh() { fake::calls << "refresh"; }
};

#include "commandline.cpp"

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>

#include <iostream>
#include <map>
#include <sstream>

void setExceptionHandlers() {}

// ---------------------------------------------------------------- stand-ins

namespace
{
int g_consoles = 0;
bool g_dumpWorks = true;
env::CoreDumpTypes g_dumpType = env::CoreDumpTypes::None;
bool g_logsToStdout           = false;
QStringList g_notices;
bool g_haveInstance = true;
}  // namespace

namespace env
{
Console::Console() : m_hasConsole(false), m_in(nullptr), m_out(nullptr), m_err(nullptr)
{
  ++g_consoles;
}

Console::~Console() {}

CoreDumpTypes coreDumpTypeFromString(const std::string& s)
{
  return s == "full" ? CoreDumpTypes::Full : CoreDumpTypes::Mini;
}

bool coredumpOther(CoreDumpTypes type)
{
  g_dumpType = type;
  return g_dumpWorks;
}
}  // namespace env

void logToStdout(bool on)
{
  g_logsToStdout = on;
}

void MessageDialog::showMessage(const QString& text, QWidget*, bool bringToFront)
{
  g_notices << QString("%1 %2").arg(text).arg(bringToFront);
}

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

std::unique_ptr<Instance> InstanceManager::currentInstance() const
{
  if (!g_haveInstance) {
    return nullptr;
  }
  return std::make_unique<Instance>("C:/instances/Games", false);
}

Instance::Instance(QString dir, bool portable, QString profileName)
    : m_dir(std::move(dir)), m_portable(portable), m_plugin(nullptr),
      m_profile(std::move(profileName))
{}

QString Instance::displayName() const
{
  return "My Games";
}

QString Instance::instanceIdentifier() const
{
  return "Games";
}

// --restore-deploy: the instance's INI and its deploy folder
bool g_readable = true;

bool Instance::readFromIni()
{
  return g_readable;
}

QString Instance::baseDirectory() const
{
  return m_dir;
}

void InstanceManager::overrideInstance(const QString& instanceName)
{
  fake::calls << "instance " + instanceName;
}

namespace Deploy
{
// what each state's restore answers
std::map<QString, Result> g_states;

QStringList pendingStates(const QString& base)
{
  fake::calls << "pending " + base;
  QStringList states;
  for (const auto& [state, result] : g_states) {
    states << state;
  }
  return states;
}

Result restore(const QString& stateDir, bool)
{
  fake::calls << "restore " + stateDir;
  return g_states.at(stateDir);
}
}  // namespace Deploy

namespace Wabbajack
{
bool isListFile(const QString& path)
{
  return path.endsWith(".wabbajack", Qt::CaseInsensitive);
}
}  // namespace Wabbajack

namespace spawn
{
QString quoteArgument(const QString& argument)
{
  return argument.contains(' ') ? "\"" + argument + "\"" : argument;
}
}  // namespace spawn

bool isNxmLink(const QString& link)
{
  return link.startsWith("nxm://", Qt::CaseInsensitive);
}

namespace
{
QString g_root;
QString g_fixtures;

// what is written to std::cout and std::cerr while it lives, and an empty line to read
struct Streams
{
  std::ostringstream out, err;
  std::wostringstream werr;
  std::wistringstream in{L"\n"};
  std::streambuf* oldOut  = std::cout.rdbuf(out.rdbuf());
  std::streambuf* oldErr  = std::cerr.rdbuf(err.rdbuf());
  std::wstreambuf* oldWe  = std::wcerr.rdbuf(werr.rdbuf());
  std::wstreambuf* oldWin = std::wcin.rdbuf(in.rdbuf());
  ~Streams()
  {
    std::cout.rdbuf(oldOut);
    std::cerr.rdbuf(oldErr);
    std::wcerr.rdbuf(oldWe);
    std::wcin.rdbuf(oldWin);
  }
  bool outHas(const char* text) const
  {
    return out.str().find(text) != std::string::npos;
  }
  bool errHas(const char* text) const
  {
    return err.str().find(text) != std::string::npos;
  }
};

void reset()
{
  fake::calls.clear();
  fake::runResult  = 0;
  fake::runThrows  = 0;
  fake::errorShown = false;
  fake::downloadId = 0;
  g_notices.clear();
  g_consoles     = 0;
  g_logsToStdout = false;
  g_haveInstance = true;
}

std::optional<int> process(cl::CommandLine& line, const QString& arguments)
{
  return line.process(QString("ModOrganizer.exe " + arguments).toStdWString());
}

void formatting()
{
  CHECK(cl::pad_right("ab", 4, '.') == "ab..");
  CHECK(cl::pad_right("abcd", 2, '.') == "abcd");
  CHECK(cl::table({{"a", "one"}, {"long", "two"}}, 2, 1) ==
        "  a     one\n  long  two");
  CHECK(cl::table({}, 2, 1).empty());
}

void options()
{
  reset();
  cl::CommandLine line;
  Streams s;
  CHECK(!process(line, ""));
  CHECK(!line.pick() && !line.multiple() && !line.profile() && !line.instance());
  CHECK(!line.executable() && !line.shortcut().isValid() && line.untouched().isEmpty());
  CHECK(!line.process(L""));
  line.clear();

  CHECK(!process(line, "--pick --multiple --logs -p \"Hard mode\" -i Games"));
  CHECK(line.pick() && line.multiple());
  CHECK(line.profile() == "Hard mode");
  CHECK(line.instance() == "Games");
  // --logs also without a command
  CHECK(g_logsToStdout);
  line.clear();
  CHECK(!line.pick() && !line.profile() && !line.instance());

  // the general help
  cl::CommandLine help;
  CHECK(process(help, "--help") == 0);
  CHECK(s.outHas("Usage:") && s.outHas("Commands:") && s.outHas("reload-plugin"));
  CHECK(s.outHas("--multiple") && s.outHas("Multiple processes"));
  CHECK(!s.outHas("(internal, do not use)"));
  CHECK(g_consoles == 1);

  // an unknown option, an option without its value
  cl::CommandLine unknown;
  CHECK(process(unknown, "--bleh") == 1);
  CHECK(s.errHas("Unrecognized option --bleh"));
  cl::CommandLine broken;
  CHECK(process(broken, "-p") == 1);
  CHECK(s.errHas("Usage:"));

  // the help of a command, and what it does wrong
  cl::CommandLine run;
  s.out.str("");
  CHECK(process(run, "run --help") == 0);
  CHECK(s.outHas("run [options] NAME") && s.outHas("virtual filesystem"));
  CHECK(s.outHas("Command options:") && !s.outHas("Multiple processes"));
  cl::CommandLine reload;
  s.out.str("");
  CHECK(process(reload, "reload-plugin --help") == 0);
  CHECK(s.outHas("reload-plugin PLUGIN"));
  cl::CommandLine noName;
  s.err.str("");
  CHECK(process(noName, "run") == 1);
  CHECK(s.errHas("NAME") && s.errHas("run [options] NAME"));
}

void targets()
{
  OrganizerCore core;
  Streams s;

  // a shortcut, with its instance over -i
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "-i Other \"moshortcut://Games:The Game\" extra"));
    CHECK(line.shortcut().isValid());
    CHECK(line.instance() == "Games");
    CHECK(line.untouched() == QStringList{"extra"});
    MOMultiProcess multi;
    CHECK(line.forwardToPrimary(multi));
    CHECK(multi.sent == QStringList{"moshortcut://Games:The Game"});
    CHECK(line.runPostOrganizer(core) == 0);
    CHECK(fake::calls == (QStringList{"shortcut moshortcut://Games:The Game", "wait 4 3",
                                      "run"}));
    fake::runThrows = 1;
    CHECK(line.runPostOrganizer(core) == 1);
    line.clear();
    CHECK(!line.shortcut().isValid());
  }
  // one that names no program only chooses the instance
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "moshortcut://Games:"));
    CHECK(!line.runPostOrganizer(core));
    CHECK(fake::calls.isEmpty());
  }
  // a link, which survives a restart
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "nxm://game/mods/1/files/2?key=secret"));
    CHECK(!line.executable());
    MOMultiProcess multi;
    CHECK(line.forwardToPrimary(multi));
    CHECK(multi.sent == QStringList{"nxm://game/mods/1/files/2?key=secret"});
    kit::logLines().clear();
    line.clear();
    CHECK(!line.runPostOrganizer(core));
    CHECK(fake::calls == QStringList{"nxm nxm://game/mods/1/files/2?key=secret"});
    CHECK(!kit::logHas("secret"));
  }
  // a Wabbajack list, as a full path
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "My.wabbajack"));
    MOMultiProcess multi;
    CHECK(line.forwardToPrimary(multi));
    const QString full = QFileInfo("My.wabbajack").absoluteFilePath();
    CHECK(multi.sent == QStringList{full});
    CHECK(!line.runPostOrganizer(core));
    CHECK(fake::calls == QStringList{"wabbajack " + full});
  }
  // a program and its arguments, quoted again where needed
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "SKSE -forceloadgame \"C:\\My Mods\\a.esp\""));
    CHECK(line.executable() == "SKSE");
    CHECK(line.untouched() ==
          (QStringList{"-forceloadgame", "C:\\My Mods\\a.esp"}));
    MOMultiProcess multi;
    CHECK(!line.forwardToPrimary(multi));  // programs aren't forwarded
    CHECK(multi.sent.isEmpty());
    CHECK(line.runPostOrganizer(core) == 0);
    CHECK(fake::calls ==
          (QStringList{"fileOrExecutable SKSE [-forceloadgame|\"C:\\My Mods\\a.esp\"]",
                       "wait 4 3", "run"}));
    kit::DialogCloser dialogs;
    fake::runThrows = 1;
    CHECK(line.runPostOrganizer(core) == 1);
    CHECK(!dialogs.texts.empty() && dialogs.texts[0].contains("no such program"));
  }
  // nothing at all
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, ""));
    MOMultiProcess multi;
    CHECK(!line.forwardToPrimary(multi));
    CHECK(!line.runPostOrganizer(core));
    CHECK(!line.runPostMultiProcess(multi));
    MOApplication app;
    CHECK(!line.runPostApplication(app));
    CHECK(fake::calls.isEmpty());
  }
  // -i alone says which instance is current
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "-i"));
    MOApplication app;
    s.out.str("");
    CHECK(line.runPostApplication(app) == 0);
    CHECK(s.outHas("My Games"));
    g_haveInstance = false;
    s.out.str("");
    CHECK(line.runPostApplication(app) == 0);
    CHECK(s.outHas("no instance configured"));
  }
}

void commands()
{
  OrganizerCore core;
  Executable skse("SKSE");
  skse.binaryInfo(QFileInfo("C:/game/skse64_loader.exe"));
  core.executables.setExecutable(skse);
  Streams s;
  MOMultiProcess multi;
  MOApplication app;

  // run a file: a relative path is from the folder MO2 was started in
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "--logs run tools\\x.exe -a \"-one -two\" -c work"));
    CHECK(g_logsToStdout);
    CHECK(line.forwardToPrimary(multi));
    CHECK(multi.sent.back() == QString::fromWCharArray(GetCommandLineW()));
    CHECK(!line.runPostApplication(app));
    CHECK(!line.runPostMultiProcess(multi));
    CHECK(line.runPostOrganizer(core) == 0);
    const QString start = QDir::currentPath();
    CHECK(fake::calls.size() == 5);
    CHECK(QDir::fromNativeSeparators(fake::calls[0]) ==
          "file 0 " + QDir::fromNativeSeparators(
                          QDir(start).absoluteFilePath("tools\\x.exe")));
    CHECK(fake::calls[1] == "arguments -one -two");
    CHECK(fake::calls[2] == "directory " + QDir(start).absoluteFilePath("work"));
    CHECK(fake::calls[3] == "wait 4 3" && fake::calls[4] == "run");
  }
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "run C:\\tools\\x.exe"));
    CHECK(line.runPostOrganizer(core) == 0);
    CHECK(QDir::fromNativeSeparators(fake::calls[0]) == "file 0 C:/tools/x.exe");
  }
  // run a configured program, by its name in any case
  for (const char* name : {"SKSE", "skse"}) {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, QString("run -e %1").arg(name)));
    CHECK(line.runPostOrganizer(core) == 0);
    CHECK(fake::calls[0] == "executable SKSE");
  }
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "run -e LOOT"));
    kit::DialogCloser dialogs;
    CHECK(line.runPostOrganizer(core) == 1);
    CHECK(fake::calls.isEmpty());
    CHECK(!dialogs.texts.empty() && dialogs.texts[0].contains("'LOOT'") &&
          dialogs.texts[0].contains("My Games"));
  }
  // it doesn't start
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "run x.exe"));
    kit::DialogCloser dialogs;
    fake::runResult = ProcessRunner::Error;
    CHECK(line.runPostOrganizer(core) == 1);
    CHECK(dialogs.texts.size() == 1);
    fake::runThrows = 1;
    CHECK(line.runPostOrganizer(core) == 1);
    CHECK(dialogs.texts.size() == 2 && dialogs.texts[1].contains("no such program"));
  }
  // it doesn't start and the runner already said why (a program whose file is
  // gone): no second message for the same failure
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "run -e SKSE"));
    kit::DialogCloser dialogs;
    fake::runResult  = ProcessRunner::Error;
    fake::errorShown = true;
    CHECK(line.runPostOrganizer(core) == 1);
    CHECK(dialogs.texts.empty());
  }
  // cancelled in a question before the start (a script extender for another
  // version): ends quietly
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "run -e SKSE"));
    kit::DialogCloser dialogs;
    fake::runResult = ProcessRunner::Cancelled;
    CHECK(line.runPostOrganizer(core) == 0);
    CHECK(dialogs.texts.empty());
  }
  // reload a plugin
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "reload-plugin tool.py"));
    CHECK(line.forwardToPrimary(multi));
    CHECK(!line.runPostOrganizer(core));
    CHECK(fake::calls.size() == 1 &&
          fake::calls[0] ==
              "reload " +
                  QDir(qApp->applicationDirPath() + "/plugins").absoluteFilePath("tool.py"));
  }
  // download a file, over https only
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "download http://example.invalid/a.7z"));
    CHECK(line.forwardToPrimary(multi));
    kit::DialogCloser dialogs;
    CHECK(line.runPostOrganizer(core) == 1);
    CHECK(fake::calls.isEmpty() && dialogs.texts.size() == 1);
  }
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "download https://example.invalid/a.7z"));
    CHECK(!line.runPostOrganizer(core));
    CHECK(fake::calls == QStringList{"download https://example.invalid/a.7z"});
    CHECK(g_notices == QStringList{"Download started 0"});
    fake::downloadId = -1;
    g_notices.clear();
    CHECK(!line.runPostOrganizer(core));
    CHECK(g_notices.isEmpty());
  }
  // refresh
  {
    reset();
    cl::CommandLine line;
    CHECK(!process(line, "refresh"));
    CHECK(line.forwardToPrimary(multi));
    CHECK(!line.runPostApplication(app));
    CHECK(!line.runPostOrganizer(core));
    CHECK(fake::calls == QStringList{"refresh"});
  }
  // a crash dump of another MO2, right away
  {
    reset();
    cl::CommandLine line;
    g_dumpWorks = true;
    CHECK(process(line, "crashdump") == 0);
    CHECK(g_dumpType == env::CoreDumpTypes::Mini);
    CHECK(s.werr.str().find(L"Press enter") != std::wstring::npos);
    CHECK(s.werr.str().find(L"was not written") == std::wstring::npos);
    // it does nothing at the later steps, and isn't forwarded
    CHECK(!line.runPostMultiProcess(multi));
    CHECK(!line.runPostOrganizer(core));
    CHECK(!line.forwardToPrimary(multi));
    s.in.clear();
    s.in.str(L"\n");
    cl::CommandLine full;
    g_dumpWorks = false;
    CHECK(process(full, "crashdump --type full") == 1);
    CHECK(g_dumpType == env::CoreDumpTypes::Full);
    CHECK(s.werr.str().find(L"was not written") != std::wstring::npos);
  }
  // launch needs a folder and a program
  {
    reset();
    cl::CommandLine line;
    CHECK(process(line, "launch C:\\only-a-folder") == 1);
    CHECK(process(line, "launch") == 1);
  }
}

// runs this exe with a command line and gives its exit code
DWORD runSelf(const QString& arguments)
{
  wchar_t exe[MAX_PATH * 2] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
  std::wstring line =
      (QString("\"%1\" %2").arg(QString::fromWCharArray(exe), arguments)).toStdWString();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                      &si, &pi)) {
    return 0xFFFFFFFF;
  }
  WaitForSingleObject(pi.hProcess, 60000);
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code;
}

// the launch command, as the programs in the VFS call it: the program's folder, then its
// command line as it stands
// --restore-deploy: what a deployment left is given back with no window, and said
void restoreDeploy()
{
  const auto run = [](const QString& arguments, int code, const auto& look) {
    cl::CommandLine line;
    CHECK(!process(line, arguments));
    MOApplication app;
    Streams s;
    const auto r = line.runPostApplication(app);
    CHECK(r && *r == code);
    look(s);
  };
  reset();
  Deploy::g_states.clear();
  run("--restore-deploy", 0, [](const Streams& s) {
    CHECK(s.outHas("nothing is deployed for"));
  });
  CHECK(fake::calls.size() == 1 && fake::calls[0].endsWith("/deploy"));

  // the instance named with -i; what comes back, with a file kept twice
  reset();
  Deploy::Result good;
  good.ok        = true;
  good.returned  = 2;
  good.removed   = 5;
  good.captured  = 1;
  good.conflicts = {"C:/game/a.dll.mo2r-original"};
  Deploy::g_states = {{"C:/games/deploy/one", good}};
  run("-i \"My Skyrim\" --restore-deploy", 0, [](const Streams& s) {
    CHECK(s.outHas("C:\\games\\deploy\\one: given back (2 of the user's restored, 5 "
                   "deployed files removed, 1 moved to Overwrite, 1 conflicts)"));
    CHECK(s.outHas("kept both: C:\\game\\a.dll.mo2r-original"));
  });
  CHECK(fake::calls.contains("instance My Skyrim"));
  CHECK(fake::calls.contains("restore C:/games/deploy/one"));

  // one still in use, one that can't be: the others are given back all the same
  reset();
  Deploy::Result broken;
  broken.error     = "the journal can't be read";
  Deploy::g_states = {{"C:/d/a", Deploy::Result{}}, {"C:/d/b", broken}, {"C:/d/c", good}};
  run("--restore-deploy", 1, [](const Streams& s) {
    CHECK(s.outHas("a: not given back: files still in use"));
    CHECK(s.outHas("b: not given back: the journal can't be read"));
    CHECK(s.outHas("c: given back"));
  });
  Deploy::g_states.clear();

  // no instance, or one whose INI can't be read
  reset();
  g_haveInstance = false;
  run("--restore-deploy", 1, [](const Streams& s) {
    CHECK(s.errHas("no instance configured"));
  });
  reset();
  g_readable = false;
  run("--restore-deploy", 1, [](const Streams& s) {
    CHECK(s.errHas("no instance configured"));
  });
  g_readable = true;
}

void launch()
{
  const QString tool = QDir::toNativeSeparators(g_fixtures + "/tool.exe");
  const QString work = QDir::toNativeSeparators(g_root + "/work folder");
  QDir().mkpath(work);
  CHECK(runSelf(QString("launch \"%1\" \"%2\" exit 7").arg(work, tool)) == 7);
  // started in that folder, with its command line as it was
  const QString report = QDir::toNativeSeparators(g_root + "/launched.txt");
  CHECK(runSelf(QString("launch \"%1\" cmd.exe /c cd > \"%2\"").arg(work, report)) == 0);
  CHECK(QString::fromLocal8Bit(kit::read(report)).trimmed().compare(work,
                                                                    Qt::CaseInsensitive) ==
        0);
  // unquoted arguments, and one with a quote escaped inside
  CHECK(runSelf(QString("launch %1 %2 echo \"a \\\" b\" exit 3")
                    .arg(QDir::toNativeSeparators(g_root), tool)) == 3);
  CHECK(runSelf(QString("launch \"a \\\" b\" %1 exit 3").arg(tool)) == DWORD(-1));
  // a program that isn't there
  CHECK(runSelf(QString("launch \"%1\" \"%1\\none.exe\"").arg(work)) == DWORD(-1));
}
}  // namespace

int main(int argc, char** argv)
{
  // a child of launch(): only the command line's own work
  int wargc    = 0;
  LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &wargc);
  if (wargc > 1 && wcscmp(wide[1], L"launch") == 0) {
    cl::CommandLine line;
    const auto r = line.process(GetCommandLineW());
    return r.value_or(1000);
  }

  QApplication app(argc, argv);
  kit::redirect(argc, argv);
  // "--out <log> <the fixtures' folder>"
  g_fixtures = QString::fromLocal8Bit(argc > 3 ? argv[3] : "");
  g_root     = kit::scratch("commandline");
  kit::captureLog("commandline_test");

  formatting();
  options();
  targets();
  commands();
  restoreDeploy();
  launch();
  return kit::finish("commandline_test");
}
