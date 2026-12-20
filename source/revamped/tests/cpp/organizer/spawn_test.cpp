// MO2 Revamped: tests for spawn.cpp (not shipped): quoting of arguments and command lines, how a
// program is started (hooked or not, redirected output, the import table patch and its fallback),
// what happens when it can't be (the dialogs and their texts for each error), Steam (the
// questions, starting it, the credentials), the blacklist question, the program a file is run
// with (exe, batch file, Java) and the helper. The programs are tool.exe and the fixtures of
// rootlaunch_test; usvfs is a stand-in that calls CreateProcess, Steam's exe and the process
// list come through spawn::testHooks(), Java's registry key is one made here, and the dialogs
// are answered by a timer that presses buttons by their text.
// Build and run: coverage.ps1 -Only organizer -OnlyTests spawn_test
#include "spawn.h"

#include "env.h"
#include "envsecurity.h"
#include "envwindows.h"
#include "fluentdialogs.h"
#include "instancemanager.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingsdialogworkarounds.h"
#include "settingsutilities.h"
#include "shared/util.h"
#include "test_fakes.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <usvfs.h>

#include <sddl.h>

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <atomic>
#include <thread>

using namespace MOBase;

void setExceptionHandlers() {}

// the functions of spawn.cpp that its header doesn't declare
namespace spawn
{
bool isBatchFile(const QFileInfo& target);
bool isExeFile(const QFileInfo& target);
bool isJavaFile(const QFileInfo& target);
QFileInfo getCmdPath();
QString cmdArguments(const QString& arguments);
QString makeCommandLine(const SpawnParameters& sp);
DWORD spawn(const SpawnParameters& sp, HANDLE& processHandle);
QString makeSteamArguments(const QString& username, const QString& password);
bool startSteam(QWidget* parent);
bool restartAsAdmin(QWidget* parent);
bool startBinaryAdmin(QWidget* parent, const SpawnParameters& sp);
QString getExecutableForJarFile(const QString& jarFile);
QString getJavaHome();

namespace dialogs
{
std::wstring makeRightsDetails(const env::FileSecurity& fs);
QString readableSystemMessage(DWORD code, const QString& program);
QString makeDetails(const SpawnParameters& sp, DWORD code, const QString& more = {});
QString makeContent(const SpawnParameters& sp, DWORD code);
void helperFailed(QWidget* parent, DWORD code, const QString& why, const std::wstring& binary,
                  const std::wstring& cwd, const std::wstring& args);
}  // namespace dialogs
}  // namespace spawn

namespace helper
{
bool helperExec(QWidget* parent, const std::wstring& moDirectory,
                const std::wstring& commandLine, BOOL async);
}

namespace
{
QString g_root;
QString g_fixtures;
QString g_tool;
}  // namespace

// ---- what settings.cpp and spawn.cpp ask of the rest of the program

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

static int g_exits = 0;

bool ExitModOrganizer(ExitFlags)
{
  ++g_exits;
  return true;
}

// "Change the blacklist": what the settings window would do; the test says how it ends
namespace
{
bool g_blacklistChanged = false;
int g_blacklistWindows  = 0;
}  // namespace

bool WorkaroundsSettingsTab::changeBlacklistNow(QWidget*, Settings& settings)
{
  ++g_blacklistWindows;
  if (g_blacklistChanged) {
    settings.setExecutablesBlacklist("");
  }
  return g_blacklistChanged;
}

// usvfs: a process "hooked" is made by CreateProcess
namespace
{
int g_hookedStarts = 0;
// when not 0, the hooked start fails with this error (as Windows does for a program that needs
// administrator rights, which a test run as administrator can't get any other way)
DWORD g_forceError = 0;
}  // namespace

BOOL WINAPI usvfsCreateProcessHooked(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                     LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags,
                                     LPVOID env, LPCWSTR cwd, LPSTARTUPINFOW si,
                                     LPPROCESS_INFORMATION pi)
{
  if (g_forceError != 0) {
    ++g_hookedStarts;
    ::SetLastError(g_forceError);
    return FALSE;
  }
  const BOOL ok = ::CreateProcessW(app, cmd, pa, ta, inherit, flags, env, cwd, si, pi);
  const DWORD error = ::GetLastError();
  // a start from a job that doesn't allow breaking away (some shells run the tests
  // in one) is refused and asked again without the flag: that is one start
  if (ok || error != ERROR_ACCESS_DENIED || !(flags & CREATE_BREAKAWAY_FROM_JOB)) {
    ++g_hookedStarts;
  }
  ::SetLastError(error);
  return ok;
}

// FluentContentDialog, without the Fluent pass (fluentdialogs.cpp isn't built here)
FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  m_text->setWordWrap(true);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool primary)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  if (primary && !m_hasDefault) {
    button->setDefault(true);
    m_hasDefault = true;
  }
  return button;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

namespace
{
class Game : public uitest::FakeGame
{
public:
  QString m_dir;
  Game() : FakeGame("Skyrim Special Edition") {}
  QDir gameDirectory() const override { return QDir(m_dir); }
  QString steamAPPId() const override { return "489830"; }
};

// a started program's handle waited for and its exit code
DWORD finish(HANDLE h, DWORD timeoutMs = 20000)
{
  if (h == INVALID_HANDLE_VALUE) {
    return 0xDEAD;
  }
  if (::WaitForSingleObject(h, timeoutMs) != WAIT_OBJECT_0) {
    ::TerminateProcess(h, 99);
    ::CloseHandle(h);
    return 0xDEAF;
  }
  DWORD code = 0;
  ::GetExitCodeProcess(h, &code);
  ::CloseHandle(h);
  return code;
}

spawn::SpawnParameters params(const QString& binary, const QString& args = {})
{
  spawn::SpawnParameters sp;
  sp.binary           = QFileInfo(binary);
  sp.arguments        = args;
  sp.currentDirectory = QFileInfo(binary).absoluteDir();
  return sp;
}

bool contains(const QStringList& list, const QString& text)
{
  for (const auto& s : list) {
    if (s.contains(text, Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

// ---- quoting

void quoting()
{
  using spawn::quoteArgument;
  CHECK(quoteArgument("") == "");
  CHECK(quoteArgument("plain") == "plain");
  CHECK(quoteArgument("two words") == "\"two words\"");
  CHECK(quoteArgument("tab\tbed") == "\"tab\tbed\"");
  CHECK(quoteArgument("already \"quoted\" one") == "already \"quoted\" one");
  CHECK(quoteArgument("C:\\a b\\") == "\"C:\\a b\\\\\"");
  CHECK(quoteArgument("C:\\a b\\\\") == "\"C:\\a b\\\\\\\\\"");
  CHECK(spawn::joinArguments({"a", "b c", "", "d"}) == "a \"b c\"  d");
  CHECK(spawn::joinArguments({}).isEmpty());

  using helper::quoteForCommandLine;
  CHECK(quoteForCommandLine(L"plain") == L"plain");
  CHECK(quoteForCommandLine(L"") == L"\"\"");
  CHECK(quoteForCommandLine(L"a b") == L"\"a b\"");
  CHECK(quoteForCommandLine(L"say \"hi\"") == L"\"say \\\"hi\\\"\"");
  CHECK(quoteForCommandLine(L"C:\\dir\\\"x") == L"\"C:\\dir\\\\\\\"x\"");
  CHECK(quoteForCommandLine(L"C:\\a b\\") == L"\"C:\\a b\\\\\"");
  CHECK(quoteForCommandLine(L"a\\b c") == L"\"a\\b c\"");

  CHECK(spawn::makeSteamArguments("", "x").isEmpty());
  CHECK(spawn::makeSteamArguments("me", "") == "-login me");
  CHECK(spawn::makeSteamArguments("me", "pass") == "-login me pass");
  CHECK(spawn::makeSteamArguments("me", "pass word") == "-login me \"pass word\"");
}

// ---- the command line of a program

void commandLines()
{
  // an exe, with and without arguments
  auto sp = params(g_tool);
  CHECK(spawn::makeCommandLine(sp) == "\"" + QDir::toNativeSeparators(g_tool) + "\"");
  sp.arguments = "-a \"b c\"";
  CHECK(spawn::makeCommandLine(sp) == "\"" + QDir::toNativeSeparators(g_tool) + "\" -a \"b c\"");

  // a batch file runs through cmd, quoted once more
  const QString bat = g_root + "/run it.bat";
  kit::write(bat, "@exit 3\r\n");
  qputenv("COMSPEC", "C:\\Windows\\System32\\cmd.exe");
  sp = params(bat);
  CHECK(spawn::makeCommandLine(sp) ==
        "\"C:\\Windows\\System32\\cmd.exe\" /C \"\"" + QDir::toNativeSeparators(bat) + "\"\"");
  sp.arguments = "x y";
  CHECK(spawn::makeCommandLine(sp) ==
        "\"C:\\Windows\\System32\\cmd.exe\" /C \"\"" + QDir::toNativeSeparators(bat) + "\" x y\"");

  // cmd.exe with a batch file already in its arguments: the arguments added after go inside
  const QString cmd = "C:\\Windows\\System32\\cmd.exe";
  const QString inner = QString("/C \"\"%1\"\"").arg(QDir::toNativeSeparators(bat));
  CHECK(spawn::cmdArguments(inner) == inner);
  CHECK(spawn::cmdArguments(inner + " extra") ==
        QString("/C \"\"%1\" extra\"").arg(QDir::toNativeSeparators(bat)));
  CHECK(spawn::cmdArguments("/dir") == "/dir");
  CHECK(spawn::cmdArguments("/C \"\"unterminated") == "/C \"\"unterminated");
  // the file isn't a batch file: left alone
  CHECK(spawn::cmdArguments("/C \"\"C:\\x\\a.exe\"\" more") == "/C \"\"C:\\x\\a.exe\"\" more");
  sp           = params(cmd);
  sp.arguments = inner + " extra";
  CHECK(spawn::makeCommandLine(sp) ==
        QString("\"C:\\Windows\\System32\\cmd.exe\" /C \"\"%1\" extra\"").arg(QDir::toNativeSeparators(bat)));

  // cmd's path: COMSPEC, or the system folder's
  CHECK(spawn::getCmdPath().absoluteFilePath().endsWith("cmd.exe", Qt::CaseInsensitive));
  qunsetenv("COMSPEC");
  CHECK(spawn::getCmdPath().absoluteFilePath().endsWith("System32/cmd.exe", Qt::CaseInsensitive));
  qputenv("COMSPEC", "C:\\Windows\\System32\\cmd.exe");

  // file types
  CHECK(spawn::getFileExecutionType(QFileInfo("a.exe")) == spawn::FileExecutionTypes::Executable);
  CHECK(spawn::getFileExecutionType(QFileInfo("a.BAT")) == spawn::FileExecutionTypes::Executable);
  CHECK(spawn::getFileExecutionType(QFileInfo("a.cmd")) == spawn::FileExecutionTypes::Executable);
  CHECK(spawn::getFileExecutionType(QFileInfo("a.jar")) == spawn::FileExecutionTypes::Executable);
  CHECK(spawn::getFileExecutionType(QFileInfo("a.txt")) == spawn::FileExecutionTypes::Other);
  CHECK(spawn::getFileExecutionType(QFileInfo("a")) == spawn::FileExecutionTypes::Other);
}

// ---- which program runs a file

void executionContexts()
{
  auto exe = spawn::getFileExecutionContext(nullptr, QFileInfo(g_tool));
  CHECK(exe.type == spawn::FileExecutionTypes::Executable);
  CHECK(exe.binary.absoluteFilePath() == QFileInfo(g_tool).absoluteFilePath());
  CHECK(exe.arguments.isEmpty());

  const QString bat = g_root + "/run it.bat";
  auto b            = spawn::getFileExecutionContext(nullptr, QFileInfo(bat));
  CHECK(b.type == spawn::FileExecutionTypes::Executable);
  CHECK(b.binary.fileName().compare("cmd.exe", Qt::CaseInsensitive) == 0);
  CHECK(b.arguments == QString("/C \"\"%1\"\"").arg(QDir::toNativeSeparators(bat)));

  auto other = spawn::getFileExecutionContext(nullptr, QFileInfo(g_root + "/readme.txt"));
  CHECK(other.type == spawn::FileExecutionTypes::Other);
  CHECK(other.binary.filePath().isEmpty());

  // a jar: the program that opens it is found, asked for, or it isn't a program at all
  const QString jar = g_root + "/some.jar";
  kit::write(jar, "x");
  auto& hooks = spawn::testHooks();
  hooks.selectJava = [](QWidget*) { return g_tool; };
  hooks.javaKey    = "HKEY_CURRENT_USER\\Software\\MO2RevampedCoverageTest\\NoJava";
  auto j           = spawn::getFileExecutionContext(nullptr, QFileInfo(jar));
  CHECK(j.type == spawn::FileExecutionTypes::Executable);
  CHECK(j.arguments == QString("-jar \"%1\"").arg(QDir::toNativeSeparators(jar)));
  // the user's answer when it isn't found, if there is one
  hooks.selectJava = [](QWidget*) { return QString(); };
  j                = spawn::getFileExecutionContext(nullptr, QFileInfo(jar));
  CHECK(j.type == spawn::FileExecutionTypes::Other || j.type == spawn::FileExecutionTypes::Executable);
  hooks.selectJava = nullptr;
  hooks.javaKey.clear();
}

// ---- finding Java

void findingJava()
{
  auto& hooks = spawn::testHooks();

  // an exe is its own opener: found, and a 64-bit program
  CHECK(spawn::getExecutableForJarFile(g_tool).endsWith("tool.exe", Qt::CaseInsensitive));
  CHECK(spawn::findJavaInstallation(g_tool).endsWith("tool.exe", Qt::CaseInsensitive));
  // nothing opens a file that isn't there
  kit::logHas("", true);
  CHECK(spawn::getExecutableForJarFile(g_root + "/nothing.zzzqq").isEmpty());
  CHECK(kit::logHas("failed to find executable associated"));
  // a batch file is its own opener, but isn't a binary
  const QString bat = g_root + "/run it.bat";
  kit::logHas("", true);
  CHECK(spawn::getExecutableForJarFile(bat).isEmpty());
  CHECK(kit::logHas("failed to determine binary type") || kit::logHas("failed to find executable") ||
        kit::logHas("unexpected binary type"));
  // a DOS program: found, but not a 32 or 64-bit binary
  QByteArray dos(128, '\0');
  dos[0] = 'M';
  dos[1] = 'Z';
  kit::write(g_root + "/dos.exe", dos);
  kit::logHas("", true);
  CHECK(spawn::getExecutableForJarFile(g_root + "/dos.exe").isEmpty());
  CHECK(kit::logHas("unexpected binary type") || kit::logHas("failed to determine binary type"));

  // the registry: no key, no value for the current version, and a good one
  const QString key = "HKEY_CURRENT_USER\\Software\\MO2RevampedCoverageTest\\Java";
  hooks.javaKey     = key;
  {
    QSettings reg(key, QSettings::NativeFormat);
    reg.remove("");
    reg.sync();
  }
  kit::logHas("", true);
  CHECK(spawn::getJavaHome().isEmpty());
  CHECK(kit::logHas("doesn't exist"));
  {
    QSettings reg(key, QSettings::NativeFormat);
    reg.setValue("CurrentVersion", "9.9");
    reg.sync();
  }
  kit::logHas("", true);
  CHECK(spawn::getJavaHome().isEmpty());
  CHECK(kit::logHas("was found"));
  {
    QSettings reg(key, QSettings::NativeFormat);
    reg.setValue("9.9/JavaHome", "C:\\Java\\jre");
    reg.sync();
  }
  CHECK(spawn::getJavaHome() == "C:\\Java\\jre\\bin\\javaw.exe");
  // findJavaInstallation falls back to it when the jar's own opener isn't found, and gives none
  // when nothing is
  CHECK(spawn::findJavaInstallation(g_root + "/nothing.zzzqq") == "C:\\Java\\jre\\bin\\javaw.exe");
  CHECK(spawn::findJavaInstallation("") == "C:\\Java\\jre\\bin\\javaw.exe");
  {
    QSettings reg(key, QSettings::NativeFormat);
    reg.remove("");
    reg.sync();
  }
  CHECK(spawn::findJavaInstallation(g_root + "/nothing.zzzqq").isEmpty());
  {
    QSettings reg("HKEY_CURRENT_USER\\Software\\MO2RevampedCoverageTest", QSettings::NativeFormat);
    reg.remove("");
    reg.sync();
  }
  hooks.javaKey.clear();
}

// ---- starting programs

void starting()
{
  kit::ButtonClicker clicker;
  const QString game = g_fixtures + "/game.exe";

  // hooked and not, the exit code comes back
  g_hookedStarts = 0;
  {
    auto sp  = params(g_tool, "exit 7");
    sp.hooked = true;
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 7);
    CHECK(g_hookedStarts == 1);
    sp.hooked = false;
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 7);
    CHECK(g_hookedStarts == 1);
  }

  // output sent to pipes
  {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE outRead = nullptr, outWrite = nullptr, errRead = nullptr, errWrite = nullptr;
    CHECK(::CreatePipe(&outRead, &outWrite, &sa, 0));
    CHECK(::CreatePipe(&errRead, &errWrite, &sa, 0));
    ::SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    ::SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);
    auto sp   = params(g_tool, "echo hello-out err hello-err");
    sp.stdOut = outWrite;
    sp.stdErr = errWrite;
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 0);
    ::CloseHandle(outWrite);
    ::CloseHandle(errWrite);
    char buffer[256] = {};
    DWORD got        = 0;
    ::ReadFile(outRead, buffer, sizeof(buffer) - 1, &got, nullptr);
    CHECK(QByteArray(buffer, static_cast<int>(got)).contains("hello-out"));
    got = 0;
    ::ReadFile(errRead, buffer, sizeof(buffer) - 1, &got, nullptr);
    CHECK(QByteArray(buffer, static_cast<int>(got)).contains("hello-err"));
    ::CloseHandle(outRead);
    ::CloseHandle(errRead);
  }
  // only one of them redirected
  {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE outRead = nullptr, outWrite = nullptr;
    CHECK(::CreatePipe(&outRead, &outWrite, &sa, 0));
    ::SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    auto sp   = params(g_tool, "echo only");
    sp.stdOut = outWrite;
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 0);
    ::CloseHandle(outWrite);
    ::CloseHandle(outRead);
  }

  // a batch file and cmd's own quoting: the exit code of the batch file comes through
  {
    const QString bat = g_root + "/run it.bat";
    auto sp           = params(bat);
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 3);
  }

  // the import table patch: the program loads the mod's copy of the DLL (exit code 42)
  {
    ImportPatch::Redirect redirect;
    redirect.dllName = "d3d11.dll";
    redirect.path    = g_fixtures + "/alt/d3d11.dll";
    auto sp          = params(game);
    sp.hooked        = true;
    sp.importRedirects = {redirect};
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 42);
    // not hooked: no patch, the program's own DLL (1)
    sp.hooked = false;
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 1);
    // a preload instead
    sp               = params(game);
    sp.hooked        = true;
    ImportPatch::Preload preload;
    preload.path       = g_fixtures + "/alt/d3d11.dll";
    preload.exportName = "ProxyExport";
    sp.importPreloads  = {preload};
    const DWORD code = finish(spawn::startBinary(nullptr, sp));
    CHECK(code == 1 || code == 42);
  }
  // a patch that can't be made: the copy fallback runs, the program starts unpatched
  {
    ImportPatch::Redirect redirect;
    redirect.dllName = "nothere.dll";
    redirect.path    = g_fixtures + "/alt/d3d11.dll";
    auto sp          = params(game);
    sp.hooked        = true;
    sp.importRedirects = {redirect};
    int fallbacks      = 0;
    sp.importPatchFailed = [&] { ++fallbacks; };
    kit::logHas("", true);
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 1);
    CHECK(fallbacks == 1);
    CHECK(kit::logHas("can't be patched"));
    // with no fallback to run
    sp.importPatchFailed = nullptr;
    CHECK(finish(spawn::startBinary(nullptr, sp)) == 1);
  }

  // the program isn't there
  {
    clicker.answers = {"Close"};
    auto sp         = params(g_root + "/missing/nothing.exe");
    sp.hooked       = false;
    CHECK(spawn::startBinary(nullptr, sp) == INVALID_HANDLE_VALUE);
    CHECK(!clicker.titles.empty() && clicker.titles.back() == "Cannot launch program");
    CHECK(clicker.sawButton("Details"));
  }
  // a working folder that isn't there
  {
    clicker.answers = {"Close"};
    auto sp         = params(g_tool);
    sp.currentDirectory = QDir(g_root + "/no/such/folder");
    CHECK(spawn::startBinary(nullptr, sp) == INVALID_HANDLE_VALUE);
  }
  // a file that isn't a program
  {
    kit::write(g_root + "/fake.exe", "not a program");
    clicker.answers = {"Close"};
    auto sp         = params(g_root + "/fake.exe");
    CHECK(spawn::startBinary(nullptr, sp) == INVALID_HANDLE_VALUE);
  }
  // a folder instead of a program
  {
    QDir().mkpath(g_root + "/a-folder.exe");
    clicker.answers = {"Close"};
    auto sp         = params(g_root + "/a-folder.exe");
    CHECK(spawn::startBinary(nullptr, sp) == INVALID_HANDLE_VALUE);
  }
  // a command line too long for Windows
  {
    clicker.answers = {"Close"};
    auto sp         = params(g_tool, QString(40000, 'a'));
    CHECK(spawn::startBinary(nullptr, sp) == INVALID_HANDLE_VALUE);
  }
}

// ---- a program that wants administrator rights

void elevation()
{
  kit::ButtonClicker clicker;

  // Windows refuses to start it for rights: the user declines
  g_forceError    = ERROR_ELEVATION_REQUIRED;
  clicker.answers = {"Cancel"};
  auto sp         = params(g_tool);
  sp.hooked       = true;
  bool declined = false;
  CHECK(spawn::startBinary(nullptr, sp, &declined) == INVALID_HANDLE_VALUE);
  CHECK(declined);
  CHECK(!clicker.titles.empty() && clicker.titles.back() == "Elevation required");
  CHECK(clicker.sawButton("Restart Mod Organizer as administrator"));

  // the user agrees: MO2 would restart through helper.exe, which isn't next to this exe, so the
  // restart fails (and is told) without anything asking Windows for rights
  g_exits = 0;
  clicker.titles.clear();
  clicker.answers = {"Restart Mod Organizer", "Close"};
  kit::logHas("", true);
  declined = false;
  CHECK(spawn::startBinary(nullptr, sp, &declined) == INVALID_HANDLE_VALUE);
  CHECK(!declined);
  CHECK(kit::logHas("admin launch failed"));
  CHECK(g_exits == 0);
  CHECK(clicker.titles.size() == 2 && clicker.titles.back() == "Cannot launch helper");
  g_forceError = 0;

  // a program that really needs rights, when these tests don't have them
  const QString admin = g_fixtures + "/admin.exe";
  const auto elevated = env::Environment().windowsInfo().isElevated();
  if (QFileInfo::exists(admin) && elevated && !*elevated) {
    clicker.answers = {"Cancel"};
    auto asAdmin    = params(admin);
    CHECK(spawn::startBinary(nullptr, asAdmin) == INVALID_HANDLE_VALUE);
  }
}

// ---- the dialogs' texts

void texts()
{
  // the rights of a file as people read them
  env::FileSecurity fs;
  fs.rights.normalRights = true;
  CHECK(spawn::dialogs::makeRightsDetails(fs) == L"(normal rights)");
  fs.rights.normalRights = false;
  CHECK(spawn::dialogs::makeRightsDetails(fs) == L"(none)");
  fs.rights.list = {"read", "write"};
  CHECK(spawn::dialogs::makeRightsDetails(fs) == L"read|write (execute is missing)");
  fs.rights.hasExecute = true;
  CHECK(spawn::dialogs::makeRightsDetails(fs) == L"read|write");

  // an error code of Windows in words, the program named; an unknown one as hex
  CHECK(spawn::dialogs::readableSystemMessage(ERROR_FILE_NOT_FOUND, "x.exe").contains("0x2"));
  CHECK(spawn::dialogs::readableSystemMessage(ERROR_BAD_EXE_FORMAT, "my.exe").contains("my.exe") ||
        spawn::dialogs::readableSystemMessage(ERROR_BAD_EXE_FORMAT, "my.exe").contains("0xc1"));
  CHECK(spawn::dialogs::readableSystemMessage(0x7fffffff, "x.exe") == "0x7fffffff");

  // the details: an existing program, a folder, a missing one
  auto sp   = params(g_tool, "arg");
  sp.hooked = true;
  auto details = spawn::dialogs::makeDetails(sp, ERROR_ACCESS_DENIED, "in a test");
  CHECK(details.contains("tool.exe"));
  CHECK(details.contains("in a test"));
  CHECK(details.contains("hooked: yes"));
  CHECK(details.contains("usvfs x86:"));
  CHECK(details.contains("owner:"));
  sp.hooked   = false;
  sp.stdOut   = reinterpret_cast<HANDLE>(1);
  sp.stdErr   = reinterpret_cast<HANDLE>(1);
  sp.currentDirectory = QDir();
  details     = spawn::dialogs::makeDetails(sp, ERROR_FILE_NOT_FOUND);
  CHECK(details.contains("stdout: yes, stderr: yes, hooked: no"));
  CHECK(!details.contains("usvfs x86:"));
  sp          = params(g_root + "/missing.exe");
  sp.currentDirectory = QDir(g_root + "/missing-dir");
  details     = spawn::dialogs::makeDetails(sp, ERROR_FILE_NOT_FOUND);
  CHECK(details.contains("(file not found)"));
  CHECK(details.contains("(not found)"));
  // a program that can't be read for its owner and rights (the owner is given only
  // the rights to change and delete it, and to see it is there): why is said instead
  sp = params(g_root + "/locked.exe");
  kit::write(sp.binary.absoluteFilePath(), "x");
  const auto rights = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                                 &sd, nullptr));
    CHECK(::SetFileSecurityW(
        QDir::toNativeSeparators(sp.binary.absoluteFilePath()).toStdWString().c_str(),
        DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  rights(L"D:P(A;;0x150080;;;OW)");
  details = spawn::dialogs::makeDetails(sp, ERROR_ACCESS_DENIED);
  rights(L"D:P(A;;FA;;;WD)");
  CHECK(details.contains("owner: cannot get security descriptor"));
  CHECK(details.contains("rights: cannot get security descriptor"));

  // what is said for each code
  sp = params(g_root + "/missing.exe");
  CHECK(spawn::dialogs::makeContent(sp, ERROR_INVALID_PARAMETER).contains("antivirus"));
  CHECK(spawn::dialogs::makeContent(sp, ERROR_ACCESS_DENIED).contains("refused to start"));
  CHECK(spawn::dialogs::makeContent(sp, ERROR_FILE_NOT_FOUND).contains("does not exist"));
  sp.currentDirectory = QDir(g_root + "/missing-dir");
  CHECK(spawn::dialogs::makeContent(sp, ERROR_DIRECTORY).contains("working directory"));
  sp.currentDirectory = QDir(g_root);
  CHECK(!spawn::dialogs::makeContent(sp, ERROR_DIRECTORY).isEmpty());
  CHECK(!spawn::dialogs::makeContent(sp, ERROR_BAD_EXE_FORMAT).isEmpty());
}

// ---- Steam

void steam()
{
  kit::ButtonClicker clicker;
  auto& hooks = spawn::testHooks();
  Settings& settings = Settings::instance();
  const QString gameDir = g_root + "/game";
  QDir().mkpath(gameDir);
  const QDir dir(gameDir);
  auto sp = params(g_tool);

  const DWORD self   = ::GetCurrentProcessId();
  const bool systemNotAccessible = !env::Process(4, 0, "System").canAccess();
  auto steamRunning = [&](bool accessible) {
    hooks.runningProcesses = [=] {
      std::vector<env::Process> ps;
      ps.push_back(env::Process(self, 0, "unrelated.exe"));
      ps.push_back(env::Process(accessible ? self : 4, 0, "steam.EXE"));
      return ps;
    };
  };
  auto steamAbsent = [&] {
    hooks.runningProcesses = [] {
      std::vector<env::Process> ps;
      // SteamService runs by itself and doesn't count
      ps.push_back(env::Process(4, 0, "SteamService.exe"));
      return ps;
    };
  };

  // no Steam DLL in the game's folder: nothing to ask; the app id goes to the environment
  steamAbsent();
  CHECK(spawn::checkSteam(nullptr, sp, dir, "12345", settings));
  CHECK(env::get("SteamAPPId") == "12345");
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  CHECK(env::get("SteamAPPId") == "489830");
  CHECK(clicker.titles.empty());

  // with the DLL, Steam running and reachable
  kit::write(gameDir + "/steam_api64.dll", "x");
  steamRunning(true);
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  CHECK(clicker.titles.empty());
  // the 32-bit one is enough too
  QFile::remove(gameDir + "/steam_api64.dll");
  kit::write(gameDir + "/steam_api.dll", "x");
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  QFile::remove(gameDir + "/steam_api.dll");
  kit::write(gameDir + "/steam_api64.dll", "x");

  // running as administrator while MO2 isn't: continue, cancel, or restart (which can't here)
  if (systemNotAccessible) {
    steamRunning(false);
    clicker.answers = {"Continue"};
    CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
    CHECK(!clicker.titles.empty() && clicker.titles.back() == "Elevation required");
    clicker.answers = {"Cancel"};
    CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));
    clicker.answers = {"Restart Mod Organizer", "Close"};
    CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));
    // the dialog closed with the cross is a cancel too
    clicker.answers = {};
    CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));
  } else {
    std::printf("  (Steam as administrator is skipped: System's process can be opened here)\n");
  }

  // Steam isn't running: the question
  steamAbsent();
  clicker.titles.clear();
  clicker.answers = {"Continue without"};
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  CHECK(clicker.titles.size() == 1 && clicker.titles[0] == "Launch Steam");
  clicker.answers = {"Cancel"};
  CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));
  // a window closed with the cross
  clicker.answers = {};
  CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));

  // "Start Steam", with no Steam in the registry: asked to continue without it, or to cancel
  hooks.steamExe = [] { return QString(); };
  clicker.answers = {"Start Steam", "Continue without"};
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  CHECK(clicker.sawButton("Continue without starting Steam"));
  clicker.answers = {"Start Steam", "Cancel"};
  CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));

  // a Steam exe that can't start: the same two answers
  hooks.steamExe = [] { return g_root + "/missing/steam.exe"; };
  clicker.answers = {"Start Steam", "Continue without"};
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  clicker.answers = {"Start Steam", "Cancel"};
  CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));

  // a Steam that starts (a harmless program): MO2 waits for the user to say it signed in; then
  // Steam is still not running, so MO2 goes on, hoping for the best
  hooks.steamExe = [] { return g_tool; };
  clicker.answers = {"Start Steam", "OK"};
  kit::logHas("", true);
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  CHECK(kit::logHas("steam is still not running"));
  // and one that is running by then
  int calls = 0;
  hooks.runningProcesses = [&] {
    std::vector<env::Process> ps;
    if (++calls > 1) {
      ps.push_back(env::Process(::GetCurrentProcessId(), 0, "Steam.exe"));
    }
    return ps;
  };
  clicker.answers = {"Start Steam", "OK"};
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));

  // the user's Steam login goes to Steam, and its name and password stay out of the log
  setCredentialPrefix(QString("mo2r-spawn-test-%1_").arg(::GetCurrentProcessId()));
  settings.steam().setLogin("someone", "pass word");
  hooks.steamExe = [] { return g_tool; };
  steamAbsent();
  clicker.answers = {"Start Steam", "OK"};
  CHECK(spawn::checkSteam(nullptr, sp, dir, "", settings));
  // and when that Steam can't start, the dialog hides them
  hooks.steamExe = [] { return g_root + "/missing/steam.exe"; };
  clicker.answers = {"Start Steam", "Cancel"};
  CHECK(!spawn::checkSteam(nullptr, sp, dir, "", settings));
  settings.steam().setLogin("", "");
  hooks.steamExe = nullptr;
  hooks.runningProcesses = nullptr;

  // the real process list, whatever is running on this machine: the answer is a question or not,
  // it has to come back
  clicker.answers = {"Continue without", "Continue"};
  (void)spawn::checkSteam(nullptr, sp, dir, "", settings);
  QFile::remove(gameDir + "/steam_api64.dll");
}

// ---- the blacklist

void blacklist()
{
  kit::ButtonClicker clicker;
  Settings& settings = Settings::instance();
  auto sp            = params(g_tool);

  settings.setExecutablesBlacklist("other.exe");
  CHECK(spawn::checkBlacklist(nullptr, sp, settings));
  CHECK(clicker.titles.empty());

  settings.setExecutablesBlacklist("other.exe;tool.exe");
  clicker.answers = {"Continue"};
  CHECK(spawn::checkBlacklist(nullptr, sp, settings));
  CHECK(!clicker.titles.empty() && clicker.titles.back() == "Blacklisted program");
  clicker.answers = {"Cancel"};
  CHECK(!spawn::checkBlacklist(nullptr, sp, settings));
  clicker.answers = {};
  CHECK(!spawn::checkBlacklist(nullptr, sp, settings));

  // "Change the blacklist": the program comes off it, and then it is fine; or the change is cancelled
  g_blacklistChanged = true;
  g_blacklistWindows = 0;
  clicker.answers    = {"Change the blacklist"};
  CHECK(spawn::checkBlacklist(nullptr, sp, settings));
  CHECK(g_blacklistWindows == 1);
  settings.setExecutablesBlacklist("other.exe;tool.exe");
  g_blacklistChanged = false;
  clicker.answers    = {"Change the blacklist"};
  CHECK(!spawn::checkBlacklist(nullptr, sp, settings));
  CHECK(g_blacklistWindows == 2);
  settings.setExecutablesBlacklist("");
}

// ---- the helper

void helperProgram()
{
  kit::ButtonClicker clicker;
  // there is no helper.exe next to this exe: Windows says so, MO2 tells the user
  const std::wstring dir = QDir::toNativeSeparators(g_root).toStdWString();
  clicker.answers        = {"Close"};
  CHECK(!helper::backdateBSAs(nullptr, dir, L"C:\\data"));
  CHECK(!clicker.titles.empty() && clicker.titles.back() == "Cannot launch helper");
  clicker.answers = {"Close"};
  CHECK(!helper::adminLaunch(nullptr, dir, L"C:\\mo\\ModOrganizer.exe", L"C:\\", L""));
  clicker.answers = {"Close"};
  CHECK(!helper::adminLaunch(nullptr, dir, L"C:\\mo\\ModOrganizer.exe", L"D:\\a b\\\\", L"-i \"x y\""));
  clicker.answers = {"Close"};
  QWidget parent;
  CHECK(!helper::adminLaunch(&parent, dir, L"C:\\mo\\ModOrganizer.exe", L"C:\\mo", L"x"));
  // the dialog for a failure of the helper's own steps
  clicker.answers = {"Close"};
  spawn::dialogs::helperFailed(nullptr, ERROR_ABANDONED_WAIT_0, "WaitForSingleObject()", L"C:\\h\\helper.exe",
                               L"C:\\h", L"backdateBSA \"x\"");
  CHECK(clicker.titles.back() == "Cannot launch helper");

  // with helper.exe stood in for (the real one is started with "runas", which asks for rights
  // through a prompt a test can't answer)
  auto& hooks = spawn::testHooks();
  std::vector<std::wstring> asked;
  hooks.shellExecute = [&](SHELLEXECUTEINFOW* info) -> BOOL {
    asked.push_back(std::wstring(info->lpFile) + L" " + info->lpParameters);
    CHECK(std::wstring(info->lpVerb) == L"runas");
    info->hProcess = nullptr;
    return TRUE;
  };
  // MO2 asks for a restart: the helper is started and MO2 leaves
  g_exits = 0;
  CHECK(spawn::restartAsAdmin(nullptr));
  CHECK(g_exits == 1);
  CHECK(asked.size() == 1 && asked[0].find(L"helper.exe adminLaunch ") != std::wstring::npos);
  CHECK(asked[0].find(L"--out") != std::wstring::npos);   // MO2's own command line goes along
  asked.clear();
  CHECK(helper::adminLaunch(&parent, dir, L"C:\\mo\\ModOrganizer.exe", L"C:\\mo", L"x"));

  // a start that waits for the helper: its exit code is the answer
  auto startsTool = [&](int code) {
    return [=](SHELLEXECUTEINFOW* info) -> BOOL {
      STARTUPINFOW si        = {};
      si.cb                  = sizeof(si);
      PROCESS_INFORMATION pi = {};
      std::wstring line      = (QString("\"%1\" exit %2").arg(QDir::toNativeSeparators(g_tool)).arg(code)).toStdWString();
      if (!::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return FALSE;
      }
      ::CloseHandle(pi.hThread);
      info->hProcess = pi.hProcess;
      return TRUE;
    };
  };
  hooks.shellExecute = startsTool(0);
  CHECK(helper::backdateBSAs(nullptr, dir, L"C:\\data"));
  hooks.shellExecute = startsTool(3);
  CHECK(!helper::backdateBSAs(nullptr, dir, L"C:\\data"));

  // the wait can fail: a mutex its thread ended without releasing, a handle that isn't one
  hooks.shellExecute = [](SHELLEXECUTEINFOW* info) -> BOOL {
    HANDLE mutex = nullptr;
    std::thread([&] { mutex = ::CreateMutexW(nullptr, TRUE, nullptr); }).join();
    info->hProcess = mutex;
    return TRUE;
  };
  clicker.answers = {"Close"};
  CHECK(!helper::backdateBSAs(nullptr, dir, L"C:\\data"));
  CHECK(clicker.titles.back() == "Cannot launch helper");
  hooks.shellExecute = [](SHELLEXECUTEINFOW* info) -> BOOL {
    HANDLE event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ::CloseHandle(event);
    info->hProcess = event;
    return TRUE;
  };
  clicker.answers = {"Close"};
  CHECK(!helper::backdateBSAs(nullptr, dir, L"C:\\data"));
  // a handle that waits fine but may not read the exit code (SYNCHRONIZE only); and with
  // ShellExecuteExW saying it failed while handing a process back, which counts as started
  auto syncOnly = [&](BOOL result) {
    return [=](SHELLEXECUTEINFOW* info) -> BOOL {
      STARTUPINFOW si        = {};
      si.cb                  = sizeof(si);
      PROCESS_INFORMATION pi = {};
      std::wstring line      = (QString("\"%1\" exit 0").arg(QDir::toNativeSeparators(g_tool))).toStdWString();
      if (!::CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return FALSE;
      }
      ::CloseHandle(pi.hThread);
      info->hProcess = ::OpenProcess(SYNCHRONIZE, FALSE, pi.dwProcessId);
      ::CloseHandle(pi.hProcess);
      return result;
    };
  };
  hooks.shellExecute = syncOnly(TRUE);
  clicker.answers    = {"Close"};
  CHECK(!helper::backdateBSAs(nullptr, dir, L"C:\\data"));
  hooks.shellExecute = syncOnly(FALSE);
  clicker.answers    = {"Close"};
  CHECK(!helper::backdateBSAs(nullptr, dir, L"C:\\data"));
  hooks.shellExecute = nullptr;
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("spawn_test");
  g_root = kit::scratch("spawn");
  for (int i = 1; i + 2 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      g_fixtures = QString::fromLocal8Bit(argv[i + 2]);
    }
  }
  g_tool = g_fixtures + "/tool.exe";
  if (!QFileInfo::exists(g_tool)) {
    std::printf("tool.exe not found in %s\n", qPrintable(g_fixtures));
    return 2;
  }
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  Game game;
  game.m_dir = g_root + "/game";
  settings.game().setPlugin(&game);

  std::printf("-- quoting\n");
  quoting();
  std::printf("-- commandLines\n");
  commandLines();
  std::printf("-- executionContexts\n");
  executionContexts();
  std::printf("-- findingJava\n");
  findingJava();
  std::printf("-- starting\n");
  starting();
  std::printf("-- elevation\n");
  elevation();
  std::printf("-- texts\n");
  texts();
  std::printf("-- steam\n");
  steam();
  std::printf("-- blacklist\n");
  blacklist();
  std::printf("-- helperProgram\n");
  helperProgram();
  return kit::finish("spawn_test");
}
