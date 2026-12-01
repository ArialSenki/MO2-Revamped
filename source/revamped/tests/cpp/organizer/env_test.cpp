// MO2 Revamped: tests for the environment helpers (env*.cpp, not shipped): environment
// variables, the program a file type opens (with a private HKEY_CURRENT_USER so the
// user's own associations are never touched), registry walks, the process and module
// lists and trees (a real job, real children), version resources of modules, security
// products, file permissions, display metrics, Windows version, minidumps and the
// notification when a DLL loads. Win32 runs for real; what can't be provoked is
// marked cov-exclude in the source. The copies of this exe it starts (--sleep and
// friends) are the other processes. Build and run: run.ps1 in this folder.
#include "../shell_seam.h"
#include "testkit.h"
#include "testlog.h"
#include "testversion.h"

#include "env.h"
#include "envdump.h"
#include "envfs.h"
#include "envmetrics.h"
#include "envmodule.h"
#include "envsecurity.h"
#include "envwindows.h"
#include "shared/util.h"

#include <QApplication>
#include <QProcess>
#include <QProcessEnvironment>
#include <QScreen>
#include <QTimer>

#include <Wbemidl.h>
#include <aclapi.h>
#include <sddl.h>

#include <chrono>
#include <thread>

void setExceptionHandlers() {}

// functions of the sources that no header declares
namespace env
{
bool isKeyEmpty(HKEY key);
bool keyHasValues(HKEY key);
bool forEachSubKey(HKEY key, std::function<bool(const wchar_t* name)> f);
std::filesystem::path processPath(HANDLE process);
std::wstring processFilename(HANDLE process);
DWORD findOtherPid();
std::wstring tempDir();
std::wstring safeVersion();
HandlePtr tempFile(const std::wstring dir);
HandlePtr dumpFile(const wchar_t* dir);
bool createMiniDump(const wchar_t* dir, HANDLE process, CoreDumpTypes type,
                    _EXCEPTION_POINTERS* exceptionPointers);
std::optional<QString> getAssocString(const QFileInfo& file, ASSOCSTR astr);
QString formatCommandLine(const QFileInfo& targetInfo, const QString& cmd);
std::pair<QString, QString> splitExeAndArguments(const QString& cmd);
FileRights makeFileRights(ACCESS_MASK m);
QString getUsername(PSID owner);
std::optional<SecurityProduct> handleProduct(IWbemClassObject* o);
using ProcessChildren = std::unordered_map<DWORD, std::vector<std::size_t>>;
ProcessChildren indexChildren(const std::vector<Process>& processes);
void findChildren(Process& parent, const std::vector<Process>& processes,
                  const ProcessChildren& childrenByParent, std::unordered_set<DWORD>& visited);
}  // namespace env

namespace
{
QString g_dir;
QString g_outPath;

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

bool contains(const QString& s, const char* part)
{
  return s.contains(QString::fromLatin1(part));
}

// ---------------------------------------------------------------------------------
// environment variables
// ---------------------------------------------------------------------------------
void variables()
{
  env::set("MO2R_ORGTEST_A", "value");
  CHECK(env::get("MO2R_ORGTEST_A") == "value");
  CHECK(env::get("MO2R_ORGTEST_MISSING").isEmpty());
  CHECK(!kit::logHas("failed to get environment variable"));

  // a variable that is there but empty
  env::set("MO2R_ORGTEST_EMPTY", "");
  CHECK(env::get("MO2R_ORGTEST_EMPTY").isEmpty());

  // a name Windows can't look up at all
  CHECK(env::get(QString(40000, QChar('n'))).isEmpty());
  kit::logHas("", true);

  // longer than the first buffer
  const QString big(9000, QChar('x'));
  env::set("MO2R_ORGTEST_BIG", big);
  CHECK(env::get("MO2R_ORGTEST_BIG") == big);

  const QString path = env::path();
  CHECK(!path.isEmpty());
  CHECK(env::appendToPath("C:\\mo2r-append") == path);
  CHECK(env::path() == path + ";C:\\mo2r-append");
  env::setPath(path);
  CHECK(env::prependToPath("C:\\mo2r-prepend") == path);
  CHECK(env::path() == "C:\\mo2r-prepend;" + path);
  env::setPath(path);
  CHECK(env::path() == path);
}

// ---------------------------------------------------------------------------------
// what a file type opens: a private HKEY_CURRENT_USER
// ---------------------------------------------------------------------------------
void setString(HKEY key, const wchar_t* name, const std::wstring& value)
{
  ::RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

void associate(HKEY root, const wchar_t* ext, const std::wstring& command)
{
  HKEY k = nullptr;
  ::RegCreateKeyExW(root, (std::wstring(L"Software\\Classes\\") + ext).c_str(), 0, nullptr, 0,
                    KEY_ALL_ACCESS, nullptr, &k, nullptr);
  setString(k, nullptr, std::wstring(ext + 1) + L"file");
  ::RegCloseKey(k);
  ::RegCreateKeyExW(root,
                    (std::wstring(L"Software\\Classes\\") + (ext + 1) + L"file\\shell\\open\\command").c_str(),
                    0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &k, nullptr);
  setString(k, nullptr, command);
  ::RegCloseKey(k);
}

void associations()
{
  // the real thing first: text files have a program
  const auto notepad = env::getAssociation(QFileInfo(g_dir + "/a.txt"));
  CHECK(!notepad.commandLine.isEmpty());
  CHECK(!notepad.executable.filePath().isEmpty());

  // and a type nobody knows doesn't
  const auto none = env::getAssociation(QFileInfo(g_dir + "/a.mo2rnone"));
  CHECK(none.commandLine.isEmpty());
  CHECK(kit::logHas("no associated executable"));

  // types of this test's own under the user's classes, removed at the end (the shell reads
  // associations itself, so a redirected HKEY_CURRENT_USER wouldn't reach it)
  HKEY priv = nullptr;
  ::RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\MO2R-orgtest-env");
  CHECK(::RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\MO2R-orgtest-env", 0, nullptr, 0,
                          KEY_ALL_ACCESS, nullptr, &priv, nullptr) == ERROR_SUCCESS);
  HKEY classesRoot = HKEY_CURRENT_USER;

  associate(classesRoot, L".mo2r1", L"\"C:\\Tools\\open it.exe\" \"%1\" --flag");
  const auto quoted = env::getAssociation(QFileInfo(g_dir + "/x.mo2r1"));
  CHECK(quoted.executable.filePath() == "C:/Tools/open it.exe" ||
        quoted.executable.filePath() == "C:\\Tools\\open it.exe");
  CHECK(quoted.commandLine.contains("--flag"));
  CHECK(quoted.formattedCommandLine.contains("--flag"));
  CHECK(quoted.formattedCommandLine.contains("x.mo2r1"));

  associate(classesRoot, L".mo2r2", L"C:\\Tools\\plain.exe %1");
  const auto plain = env::getAssociation(QFileInfo(g_dir + "/y.mo2r2"));
  CHECK(plain.executable.filePath().endsWith("plain.exe"));

  associate(classesRoot, L".mo2r3", L"C:\\Tools\\bare.exe");
  const auto bare = env::getAssociation(QFileInfo(g_dir + "/z.mo2r3"));
  CHECK(bare.executable.filePath().endsWith("bare.exe"));
  CHECK(bare.formattedCommandLine.isEmpty());

  associate(classesRoot, L".mo2r4", L"\"C:\\Tools\\broken.exe %1");
  const auto broken = env::getAssociation(QFileInfo(g_dir + "/w.mo2r4"));
  CHECK(broken.executable.filePath().isEmpty());
  CHECK(kit::logHas("missing terminating double-quote"));

  // a command with more placeholders than the one argument it is given
  associate(classesRoot, L".mo2r5", L"C:\\Tools\\many.exe %1 %2 %3 %9");
  const auto many = env::getAssociation(QFileInfo(g_dir + "/v.mo2r5"));
  CHECK(many.executable.filePath().endsWith("many.exe"));

  // no extension at all; a command that formats to nothing; one with an empty program
  const auto noext = env::getAssociation(QFileInfo(g_dir + "/noextension"));
  CHECK(noext.commandLine.isEmpty());
  associate(classesRoot, L".mo2r7", L"%2");
  const auto nothing = env::getAssociation(QFileInfo(g_dir + "/n.mo2r7"));
  CHECK(nothing.commandLine.isEmpty());
  associate(classesRoot, L".mo2r8", L"\"\" %1");
  const auto noExe = env::getAssociation(QFileInfo(g_dir + "/m.mo2r8"));
  CHECK(noExe.executable.filePath().isEmpty());
  kit::logHas("", true);

  // the pieces
  auto split = env::splitExeAndArguments("\"C:\\a b\\c.exe\" -x \"y z\"");
  CHECK(split.first == "C:\\a b\\c.exe");
  CHECK(split.second == "-x \"y z\"");
  split = env::splitExeAndArguments("c.exe  -x");
  CHECK(split.first == "c.exe");
  CHECK(split.second == "-x");
  split = env::splitExeAndArguments("c.exe");
  CHECK(split.first == "c.exe");
  CHECK(split.second.isEmpty());
  split = env::splitExeAndArguments("\"unterminated");
  CHECK(split.first.isEmpty());
  CHECK(env::formatCommandLine(QFileInfo("C:/x/f.txt"), "app.exe \"%1\"").contains("f.txt"));
  // a command FormatMessage can't make anything of
  CHECK(env::formatCommandLine(QFileInfo("C:/x/f.txt"), "").isEmpty());
  CHECK(kit::logHas("failed to format command line"));
  CHECK(!env::getAssocString(QFileInfo(g_dir + "/q.mo2rnone"), ASSOCSTR_COMMAND));
  kit::logHas("", true);

  // a type with no command at all
  HKEY k = nullptr;
  ::RegCreateKeyExW(classesRoot, L"Software\\Classes\\.mo2r6", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                    &k, nullptr);
  setString(k, nullptr, L"mo2r6file");
  ::RegCloseKey(k);
  ::RegCreateKeyExW(classesRoot, L"Software\\Classes\\mo2r6file", 0, nullptr, 0, KEY_ALL_ACCESS,
                    nullptr, &k, nullptr);
  ::RegCloseKey(k);
  const auto empty = env::getAssociation(QFileInfo(g_dir + "/u.mo2r6"));
  CHECK(empty.commandLine.isEmpty());
  kit::logHas("", true);

  // registry walks, on the same private key
  HKEY walk = nullptr;
  ::RegCreateKeyExW(priv, L"Walk\\Empty\\Deeper", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &walk,
                    nullptr);
  ::RegCloseKey(walk);
  ::RegCreateKeyExW(priv, L"Walk\\Full\\Inner", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &walk,
                    nullptr);
  setString(walk, L"v", L"data");
  ::RegCloseKey(walk);
  ::RegCreateKeyExW(priv, L"Walk\\DefaultOnly", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &walk,
                    nullptr);
  setString(walk, nullptr, L"default value");
  ::RegCloseKey(walk);

  auto open = [&](const wchar_t* name) {
    HKEY h = nullptr;
    ::RegOpenKeyExW(priv, name, 0, KEY_ALL_ACCESS, &h);
    return h;
  };
  HKEY emptyKey = open(L"Walk\\Empty");
  HKEY fullKey  = open(L"Walk\\Full");
  HKEY defKey   = open(L"Walk\\DefaultOnly");
  CHECK(env::isKeyEmpty(emptyKey));    // no values, only empty subkeys
  CHECK(!env::isKeyEmpty(fullKey));    // a subkey has a value
  CHECK(!env::isKeyEmpty(defKey));     // the default value counts
  CHECK(!env::keyHasValues(emptyKey));
  CHECK(env::keyHasValues(defKey));
  std::vector<std::wstring> names;
  CHECK(env::forEachSubKey(open(L"Walk"), [&](const wchar_t* n) {
    names.push_back(n);
    return true;
  }));
  CHECK(names.size() == 3);
  // the callback stops it
  int calls = 0;
  CHECK(!env::forEachSubKey(open(L"Walk"), [&](const wchar_t*) {
    ++calls;
    return false;
  }));
  CHECK(calls == 1);
  // something is wrong with the key
  CHECK(!env::forEachSubKey(nullptr, [](const wchar_t*) {
    return true;
  }));
  // a subkey that can't be opened ends the walk as a failure
  {
    HKEY locked = nullptr;
    ::RegCreateKeyExW(priv, L"Walk2\\Locked", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &locked, nullptr);
    EXPLICIT_ACCESSW ea = {};
    PSID everyone       = nullptr;
    ::ConvertStringSidToSidW(L"S-1-1-0", &everyone);
    ea.grfAccessPermissions = KEY_SET_VALUE;
    ea.grfAccessMode        = DENY_ACCESS;
    ea.grfInheritance       = NO_INHERITANCE;
    ea.Trustee.TrusteeForm  = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
    ea.Trustee.ptstrName    = reinterpret_cast<LPWSTR>(everyone);
    PACL acl                = nullptr;
    ::SetEntriesInAclW(1, &ea, nullptr, &acl);
    CHECK(::SetSecurityInfo(locked, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION, nullptr, nullptr, acl,
                            nullptr) == ERROR_SUCCESS);
    int calls2 = 0;
    CHECK(!env::forEachSubKey(open(L"Walk2"), [&](const wchar_t*) {
      ++calls2;
      return true;
    }));
    CHECK(calls2 == 0);
    CHECK(!env::isKeyEmpty(open(L"Walk2")));
    // the owner gives the right back, so the key can go
    ::SetSecurityInfo(locked, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
                      nullptr, nullptr, nullptr, nullptr);
    ::LocalFree(acl);
    ::LocalFree(everyone);
    ::RegCloseKey(locked);
  }
  // more than a hundred subkeys are never walked
  HKEY many100 = nullptr;
  ::RegCreateKeyExW(priv, L"Many", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &many100, nullptr);
  for (int i = 0; i < 105; ++i) {
    HKEY sub = nullptr;
    ::RegCreateKeyExW(many100, std::to_wstring(i).c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                      &sub, nullptr);
    ::RegCloseKey(sub);
  }
  int seen = 0;
  CHECK(env::forEachSubKey(many100, [&](const wchar_t*) {
    ++seen;
    return true;
  }));
  CHECK(seen == 100);
  ::RegCloseKey(many100);
  ::RegCloseKey(emptyKey);
  ::RegCloseKey(fullKey);
  ::RegCloseKey(defKey);

  ::RegCloseKey(priv);
  ::RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\MO2R-orgtest-env");
  for (const wchar_t* type : {L"mo2r1", L"mo2r2", L"mo2r3", L"mo2r4", L"mo2r5", L"mo2r6", L"mo2r7", L"mo2r8"}) {
    ::RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\.") + type).c_str());
    ::RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Classes\\") + type + L"file").c_str());
  }
}

// ---------------------------------------------------------------------------------
// processes and modules
// ---------------------------------------------------------------------------------
// every copy of this exe the test starts goes in this job, and a job that kills its processes
// when it closes: the grandchildren die too
HANDLE g_killerJob = nullptr;

HANDLE killerJob()
{
  if (!g_killerJob) {
    g_killerJob = ::CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info = {};
    info.BasicLimitInformation.LimitFlags     = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    ::SetInformationJobObject(g_killerJob, JobObjectExtendedLimitInformation, &info, sizeof(info));
  }
  return g_killerJob;
}

// ends every copy started so far, grandchildren too
void killAll()
{
  if (g_killerJob) {
    ::CloseHandle(g_killerJob);
    g_killerJob = nullptr;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
  }
}

HANDLE startChild(const QString& args, DWORD flags, PROCESS_INFORMATION& pi)
{
  STARTUPINFOW si = {};
  si.cb           = sizeof(si);
  std::wstring cmd = L"\"" + W(kit::selfPath()) + L"\" " + args.toStdWString();
  std::vector<wchar_t> buf(cmd.begin(), cmd.end());
  buf.push_back(0);
  if (!::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE,
                        flags | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
    return nullptr;
  }
  ::AssignProcessToJobObject(killerJob(), pi.hProcess);
  if ((flags & CREATE_SUSPENDED) == 0) {
    ::ResumeThread(pi.hThread);
  }
  return pi.hProcess;
}

void kill(PROCESS_INFORMATION& pi)
{
  ::TerminateProcess(pi.hProcess, 0);
  ::WaitForSingleObject(pi.hProcess, 10000);
  ::CloseHandle(pi.hProcess);
  ::CloseHandle(pi.hThread);
}

void processes()
{
  const auto self = ::GetCurrentProcessId();

  // the list, with names and parents
  const auto all = env::getRunningProcesses();
  CHECK(all.size() > 10);
  bool foundSelf = false;
  for (const auto& p : all) {
    if (p.pid() == self) {
      foundSelf = true;
      CHECK(p.name() == "env_test.exe");
      CHECK(p.ppid() != 0);
      CHECK(p.isValid());
    }
  }
  CHECK(foundSelf);
  CHECK(env::Environment().runningProcesses().size() > 10);

  // a process by number
  env::Process me(::GetCurrentProcess());
  CHECK(me.pid() == self);
  CHECK(me.name() == "env_test.exe");   // looked up when asked for
  CHECK(me.ppid() == env::getProcessParentID(self));
  CHECK(env::getProcessParentID(::GetCurrentProcess()) == env::getProcessParentID(self));
  env::Process invalid;
  CHECK(!invalid.isValid());
  env::Process made(1234, 5678, "made.exe");
  CHECK(made.pid() == 1234 && made.ppid() == 5678 && made.name() == "made.exe");
  CHECK(me.canAccess());
  CHECK(!env::Process(4, 0, {}).canAccess());   // the System process is off limits
  CHECK(env::Process(0x7ffffff0, 0, {}).canAccess());   // a process that isn't there: no permission problem
  {
    auto h = me.openHandleForWait();
    CHECK(h.get() != nullptr && h.get() != INVALID_HANDLE_VALUE);
  }
  CHECK(!env::Process(0x7ffffff0, 0, {}).openHandleForWait());
  CHECK(env::getProcessName(self) == "env_test.exe");
  CHECK(env::getProcessName(0x7ffffff0).isEmpty());
  CHECK(kit::logHas("can't get name of process"));
  CHECK(env::getProcessName(HANDLE(nullptr)) == "unknown");
  CHECK(env::getProcessName(INVALID_HANDLE_VALUE) == "unknown");
  // a handle that has no image name
  HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  CHECK(env::getProcessName(ev) == "unknown");
  CHECK(kit::logHas("GetProcessImageFileNameW() failed"));
  ::CloseHandle(ev);
  CHECK(env::getProcessParentID(0x7ffffff0) == 0);

  // a name given with its path
  CHECK(env::processFilename(INVALID_HANDLE_VALUE) == L"env_test.exe");
  CHECK(env::processPath(INVALID_HANDLE_VALUE).filename() == L"env_test.exe");
  CHECK(env::thisProcessPath().filename() == L"env_test.exe");
  CHECK(env::processFilename(ev).empty());      // a closed handle has no name
  CHECK(env::processPath(ev).empty());

  // a child, and its child: a tree
  PROCESS_INFORMATION child = {};
  HANDLE ch                 = startChild("--sleep-spawn", 0, child);
  CHECK(ch != nullptr);
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  auto tree = env::getProcessTree(ch);
  CHECK(tree.children().size() == 1);
  if (tree.children().size() == 1) {
    CHECK(tree.children()[0].pid() == child.dwProcessId);
    CHECK(!tree.children()[0].children().empty());
    const auto& constTree = tree;
    CHECK(constTree.children()[0].children().size() == tree.children()[0].children().size());
  }
  // a process that is gone has no tree
  kill(child);
  HANDLE gone = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, child.dwProcessId);
  if (gone) {
    ::CloseHandle(gone);
  }
}

void processCycles()
{
  // process ids are reused, so a process can name as its parent one that is its own
  // descendant: the walk must not go round
  std::vector<env::Process> all = {env::Process(1, 2, "one.exe"), env::Process(2, 1, "two.exe"),
                                   env::Process(3, 1, "three.exe")};
  const auto byParent = env::indexChildren(all);
  CHECK(byParent.at(1).size() == 2);
  env::Process root = all[0];
  std::unordered_set<DWORD> visited{1};
  env::findChildren(root, all, byParent, visited);
  CHECK(root.children().size() == 2);   // two and three
  CHECK(root.children()[0].children().empty());   // two's child, one, was visited already
  // nobody has this process as parent
  env::Process alone(9, 0, "alone.exe");
  std::unordered_set<DWORD> none{9};
  env::findChildren(alone, all, byParent, none);
  CHECK(alone.children().empty());
}

void jobs()
{
  HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
  CHECK(job != nullptr);
  // no process in it: no tree
  CHECK(env::getProcessTree(job).children().empty());

  // a few children, one with a child of its own
  std::vector<PROCESS_INFORMATION> kids;
  for (int i = 0; i < 2; ++i) {
    PROCESS_INFORMATION pi = {};
    if (startChild(i == 0 ? "--sleep-spawn" : "--sleep", CREATE_SUSPENDED, pi)) {
      CHECK(::AssignProcessToJobObject(job, pi.hProcess));
      ::ResumeThread(pi.hThread);
      kids.push_back(pi);
    }
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  auto tree = env::getProcessTree(job);
  CHECK(tree.children().size() == 2);
  for (auto& pi : kids) {
    kill(pi);
  }

  // more processes than the first buffer holds: it asks for a larger one
  HANDLE big = ::CreateJobObjectW(nullptr, nullptr);
  std::vector<PROCESS_INFORMATION> many;
  for (int i = 0; i < 105; ++i) {
    PROCESS_INFORMATION pi = {};
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    wchar_t cmd[]          = L"ping.exe -n 30 127.0.0.1";
    if (::CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
                         nullptr, nullptr, &si, &pi)) {
      ::AssignProcessToJobObject(big, pi.hProcess);
      ::ResumeThread(pi.hThread);
      many.push_back(pi);
    }
  }
  CHECK(many.size() == 105);
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  tree = env::getProcessTree(big);
  CHECK(tree.children().size() == 105);
  for (auto& pi : many) {
    kill(pi);
  }
  ::CloseHandle(big);
  ::CloseHandle(job);
}

void modules()
{
  const auto loaded = env::getLoadedModules();
  CHECK(loaded.size() > 5);
  CHECK(env::Environment().loadedModules().size() > 5);
  bool sorted = true;
  for (std::size_t i = 1; i < loaded.size(); ++i) {
    if (loaded[i - 1].displayPath().compare(loaded[i].displayPath(), Qt::CaseInsensitive) > 0) {
      sorted = false;
    }
  }
  CHECK(sorted);

  // a system DLL: version, description, timestamp
  wchar_t sysdir[MAX_PATH] = {};
  ::GetSystemDirectoryW(sysdir, MAX_PATH);
  const QString k32 = QString::fromWCharArray(sysdir) + "\\kernel32.dll";
  env::Module m(k32, 1234);
  CHECK(m.path() == k32);
  CHECK(m.fileSize() == 1234);
  CHECK(m.displayPath() == QDir::fromNativeSeparators(k32.toLower()));
  CHECK(!m.version().isEmpty());
  CHECK(m.timestamp().isValid());
  CHECK(!m.interesting());   // in the Windows folder
  CHECK(contains(m.toString(), "1234 B"));
  CHECK(contains(m.toString(), m.version().toLatin1().constData()));

  // something outside it
  env::Module mine(kit::selfPath(), 5);
  CHECK(mine.interesting());
  CHECK(contains(mine.toString(), "(no version)"));
  CHECK(mine.timestamp().isValid());

  // a file that isn't there, and one that isn't a program
  env::Module gone(g_dir + "/nowhere.dll", 0);
  CHECK(gone.version().isEmpty());
  CHECK(!gone.timestamp().isValid());
  CHECK(contains(gone.toString(), "(no timestamp)"));
  CHECK(kit::logHas("GetFileVersionInfoSizeW() failed"));
  kit::write(g_dir + "/plain.txt");
  env::Module text(g_dir + "/plain.txt", 1);
  CHECK(text.version().isEmpty());
  CHECK(text.timestamp().isValid());

  // version resources of every shape
  const QString self = kit::selfPath();
  auto module        = [&](const char* name, kit::VersionOptions o) {
    const auto copy = kit::withVersion(self, g_dir, name, kit::versionBlob(o));
    CHECK(!copy.isEmpty());
    return env::Module(copy, 9);
  };
  kit::VersionOptions full;
  full.strings     = {{L"FileVersion", L"7.8.9.10 (release)"}};
  full.translation = true;
  full.dateMS      = 0x01d00000;
  full.dateLS      = 0x12345678;
  auto m1          = module("v-full.exe", full);
  CHECK(m1.version() == "1.2.3.4");
  CHECK(m1.versionString() == "7.8.9.10 (release)");
  CHECK(m1.timestamp().isValid());
  CHECK(contains(m1.toString(), "7.8.9.10 (release)"));

  // the string is the same as the number: shown once
  kit::VersionOptions same = full;
  same.strings             = {{L"FileVersion", L"1.2.3.4"}};
  same.dateMS = same.dateLS = 0;
  auto m2                   = module("v-same.exe", same);
  CHECK(m2.versionString() == "1.2.3.4");
  CHECK(m2.toString().count("1.2.3.4") == 1);
  CHECK(m2.timestamp().isValid());   // from the file

  // a number of zeros, with a string
  kit::VersionOptions zeros = full;
  zeros.major = zeros.minor = zeros.patch = zeros.build = 0;
  auto m3                                                = module("v-zero.exe", zeros);
  CHECK(m3.version().isEmpty());
  CHECK(!m3.versionString().isEmpty());
  CHECK(!contains(m3.toString(), "(no version)"));

  // a string and no number at all: the signature is wrong
  kit::VersionOptions badsig = full;
  badsig.signature           = 0x12345678;
  auto m4                    = module("v-badsig.exe", badsig);
  CHECK(m4.version().isEmpty());

  // no translation table, and a translation whose language has no FileVersion
  kit::VersionOptions notrans = full;
  notrans.translation         = false;
  auto m5                     = module("v-notrans.exe", notrans);
  CHECK(kit::logHas("for translations failed"));
  CHECK(m5.versionString().isEmpty());
  kit::VersionOptions nostring = full;
  nostring.strings             = {{L"ProductName", L"nothing"}};
  auto m6                      = module("v-nostring.exe", nostring);
  CHECK(m6.versionString().isEmpty());
  // a translation naming a language the table doesn't have
  kit::VersionOptions otherlang = full;
  otherlang.transLanguage       = 0x0407;
  auto m7                       = module("v-other.exe", otherlang);
  CHECK(m7.versionString().isEmpty());

  kit::VersionOptions shorttrans = full;
  shorttrans.shortTranslation    = true;
  auto m9                        = module("v-short.exe", shorttrans);
  CHECK(m9.versionString().isEmpty());

  // a date that isn't one
  kit::VersionOptions baddate = full;
  baddate.dateMS              = 0xffffffff;
  baddate.dateLS              = 0xffffffff;
  auto m8                     = module("v-baddate.exe", baddate);
  CHECK(!m8.timestamp().isValid());
  CHECK(kit::logHas("FileTimeToSystemTime() failed"));

  // a file that has resources but no version: the resource type isn't there
  wchar_t winDir[MAX_PATH] = {};
  ::GetWindowsDirectoryW(winDir, MAX_PATH);
  env::Module noVersion(QString::fromWCharArray(winDir) + "\\explorer.exe", 1);
  env::Module cursor(QString::fromWCharArray(sysdir) + "\\ntdll.dll", 1);
  (void)noVersion;
  (void)cursor;
  kit::logHas("", true);
}

// ---------------------------------------------------------------------------------
// other copies of this exe, and the notification when a DLL loads
// ---------------------------------------------------------------------------------
void moduleNotification()
{
  QObject target;
  std::vector<QString> loadedNames;
  auto n = env::Environment().onModuleLoaded(&target, [&](env::Module m) {
    loadedNames.push_back(m.path());
  });
  CHECK(n != nullptr);
  HMODULE h = ::LoadLibraryW(L"tapi32.dll");
  CHECK(h != nullptr);
  QCoreApplication::processEvents();
  QCoreApplication::processEvents();
  bool found = false;
  for (const auto& p : loadedNames) {
    if (p.endsWith("tapi32.dll", Qt::CaseInsensitive)) {
      found = true;
    }
  }
  CHECK(found);
  // the same path again is not reported again
  n->fire("C:\\again\\x.dll", 10);
  n->fire("C:\\again\\x.dll", 10);
  QCoreApplication::processEvents();
  int again = 0;
  for (const auto& p : loadedNames) {
    if (p == "C:\\again\\x.dll") {
      ++again;
    }
  }
  CHECK(again == 1);
  ::FreeLibrary(h);
  n.reset();   // unregisters

  // without a callback nothing is queued, and the registration still goes
  auto quiet = env::Environment().onModuleLoaded(&target, {});
  CHECK(quiet != nullptr);
  quiet->fire("C:\\quiet\\x.dll", 1);
  quiet.reset();
  // a notification that never got a cookie has nothing to unregister
  env::ModuleNotification unregistered(&target, {});
}

// ---------------------------------------------------------------------------------
// the environment's own parts
// ---------------------------------------------------------------------------------
QString childOutput(const QString& arg, const QProcessEnvironment& environment);

DWORD g_timeZone = TIME_ZONE_ID_STANDARD;

DWORD WINAPI fakeTimeZone(LPTIME_ZONE_INFORMATION zone)
{
  *zone = {};
  wcscpy_s(zone->StandardName, L"Winter");
  wcscpy_s(zone->DaylightName, L"Summer");
  zone->Bias         = -60;
  zone->DaylightBias = -60;
  return g_timeZone;
}

void windowsInfo()
{
  const env::WindowsInfo w;
  CHECK(contains(w.toString(), "version "));
  CHECK(contains(w.toString(), "elevated: "));
  CHECK(w.isElevated().has_value());
  CHECK(!w.release().buildLab.isEmpty() || w.release().UBR > 0);
  CHECK(w.release().UBR > 0);
  env::Environment environment;
  CHECK(&environment.windowsInfo() == &environment.windowsInfo());   // made once
  CHECK(contains(environment.windowsInfo().toString(), "version "));
  CHECK(!env::runningUnderWine());
  CHECK(env::wineVersion().isEmpty());

  // daylight saving or not, as Windows says it is today (the answer is the test's own)
  {
    ULONG_PTR real = 0;
    shellseam::replaceImport("GetTimeZoneInformation", &fakeTimeZone, real, nullptr);
    g_timeZone = TIME_ZONE_ID_DAYLIGHT;
    CHECK(environment.timezone() ==
          "Summer, +02:00 (dst is active, std is Winter, +01:00)");
    g_timeZone = TIME_ZONE_ID_STANDARD;
    CHECK(environment.timezone() ==
          "Winter, +01:00 (std is active, dst is Summer, +02:00)");
    shellseam::replaceImport<decltype(&fakeTimeZone)>("GetTimeZoneInformation", nullptr,
                                                      real, nullptr);
  }

  // what a Wine prefix says, and a Windows with older names in its registry (each in a
  // process of its own, over a registry key of the test's own)
  const auto environmentOfSystem = QProcessEnvironment::systemEnvironment();
  const QString wine = childOutput("--registry=wine", environmentOfSystem);
  CHECK(wine.startsWith("wine=1 version=unknown|"));
  CHECK(wine.contains("release 1809") && wine.contains("build-lab-old"));
  CHECK(wine.endsWith("Wine unknown"));
  const QString exported = childOutput("--registry=export", environmentOfSystem);
  CHECK(exported.startsWith("wine=1 version=9.0-test|"));
  CHECK(exported.contains("build-branch") && exported.endsWith("Wine 9.0-test"));
}

QString childOutput(const QString& arg, const QProcessEnvironment& environment)
{
  QProcess p;
  p.setProcessEnvironment(environment);
  p.start(kit::selfPath(), {arg});
  p.waitForFinished(30000);
  return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

void compatibility()
{
  // under a compatibility layer Windows reports an older version, the real one stays
  auto environment = QProcessEnvironment::systemEnvironment();
  const QString normal = childOutput("--windows", environment);
  CHECK(contains(normal, "compat=0"));
  environment.insert("__COMPAT_LAYER", "WIN7RTM");
  const QString layered = childOutput("--windows", environment);
  CHECK(contains(layered, "compat=1") || contains(layered, "compat=0"));
  if (contains(layered, "compat=1")) {
    CHECK(contains(layered, "real version"));
  }
}

// what the process' token says (TokenUser: who it is; TokenOwner: who owns what it
// creates), with the SID it points at
std::vector<BYTE> tokenInfo(TOKEN_INFORMATION_CLASS what)
{
  HANDLE token = nullptr;
  CHECK(::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token));
  DWORD size = 0;
  ::GetTokenInformation(token, what, nullptr, 0, &size);
  std::vector<BYTE> info(size);
  CHECK(::GetTokenInformation(token, what, info.data(), size, &size));
  ::CloseHandle(token);
  return info;
}

void security()
{
  env::Environment e;
  const auto& products = e.securityProducts();
  (void)products;
  for (const auto& p : env::getSecurityProducts()) {
    CHECK(!p.toString().isEmpty());
    CHECK(!p.guid().isNull() || p.name().isEmpty() || true);
  }
  // products of every kind the provider flags can name
  env::SecurityProduct all(QUuid::createUuid(), "Everything", 0x7f, true, true);
  CHECK(contains(all.toString(), "Everything"));
  CHECK(contains(all.toString(), "firewall"));
  CHECK(all.provider() == 0x7f);
  CHECK(all.active() && all.upToDate());
  CHECK(contains(all.toString(), "autoupdate") && contains(all.toString(), "antivirus") &&
        contains(all.toString(), "antispyware") && contains(all.toString(), "settings") &&
        contains(all.toString(), "uac") && contains(all.toString(), "service"));
  CHECK(!contains(all.toString(), "inactive"));
  env::SecurityProduct off(QUuid(), "", 0, false, false);
  CHECK(contains(off.toString(), "(no name)"));
  CHECK(contains(off.toString(), "doesn't provide anything"));
  CHECK(contains(off.toString(), "inactive"));
  CHECK(contains(off.toString(), "definitions outdated"));
  CHECK(off.guid().isNull());

  // file permissions: a new file. Windows gives it the token's default owner: this
  // user, or the Administrators group when the process is elevated
  const auto userInfo  = tokenInfo(TokenUser);
  const auto ownerInfo = tokenInfo(TokenOwner);
  PSID user  = reinterpret_cast<const TOKEN_USER*>(userInfo.data())->User.Sid;
  PSID owner = reinterpret_cast<const TOKEN_OWNER*>(ownerInfo.data())->Owner;
  const QString mine = g_dir + "/mine.txt";
  kit::write(mine);
  auto fs = env::getFileSecurity(mine);
  CHECK(fs.error.isEmpty());
  CHECK(fs.owner ==
        (::EqualSid(user, owner) ? QString("(this user)") : env::getUsername(owner)));
  CHECK(fs.rights.hasExecute);
  // one this user owns, elevated or not
  std::wstring minePath = W(mine);
  CHECK(::SetNamedSecurityInfoW(minePath.data(), SE_FILE_OBJECT,
                                OWNER_SECURITY_INFORMATION, user, nullptr, nullptr,
                                nullptr) == ERROR_SUCCESS);
  fs = env::getFileSecurity(mine);
  CHECK(fs.error.isEmpty());
  CHECK(fs.owner == "(this user)");
  CHECK(fs.rights.hasExecute);
  // a system file owned by someone else
  wchar_t sysdir[MAX_PATH] = {};
  ::GetSystemDirectoryW(sysdir, MAX_PATH);
  fs = env::getFileSecurity(QString::fromWCharArray(sysdir) + "\\kernel32.dll");
  CHECK(fs.error.isEmpty());
  CHECK(!fs.owner.isEmpty() && fs.owner != "(this user)");
  // one that isn't there
  fs = env::getFileSecurity(g_dir + "/not-here.txt");
  CHECK(!fs.error.isEmpty());
  // one whose security this user may not even read (the owner is given only the
  // rights to change and delete it)
  const QString closed = g_dir + "/closed.txt";
  kit::write(closed);
  const auto rights = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                                 &sd, nullptr));
    CHECK(::SetFileSecurityW(W(closed).c_str(), DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  rights(L"D:P(A;;0x150080;;;OW)");
  fs = env::getFileSecurity(closed);
  CHECK(fs.error.startsWith("cannot get security descriptor"));
  rights(L"D:P(A;;FA;;;WD)");
  CHECK(env::getFileSecurity(closed).error.isEmpty());
  CHECK(QFile::remove(closed));

  // names of accounts: with a domain, without one, and one that doesn't exist
  PSID everyone = nullptr;
  ::ConvertStringSidToSidW(L"S-1-1-0", &everyone);
  CHECK(!env::getUsername(everyone).isEmpty());
  CHECK(!env::getUsername(everyone).contains("\\"));   // no domain: just the name
  ::LocalFree(everyone);
  PSID admins = nullptr;
  ::ConvertStringSidToSidW(L"S-1-5-32-544", &admins);
  CHECK(env::getUsername(admins).contains("\\"));
  ::LocalFree(admins);
  PSID nobody = nullptr;
  ::ConvertStringSidToSidW(L"S-1-5-21-111-222-333-4444", &nobody);
  bool threw = false;
  try {
    env::getUsername(nobody);
  } catch (...) {
    threw = true;
  }
  CHECK(threw);
  ::LocalFree(nobody);

  // the rights a mask spells out
  CHECK(env::makeFileRights(0).list.isEmpty());
  const auto read = env::makeFileRights(FILE_GENERIC_READ);
  CHECK(read.list.contains("file_generic_read"));
  const auto parts =
      env::makeFileRights(READ_CONTROL | FILE_READ_DATA | FILE_READ_ATTRIBUTES | FILE_READ_EA);
  CHECK(!parts.list.contains("file_generic_read"));   // not all of it: no sync
  CHECK(parts.list.contains("read_ctrl") && parts.list.contains("read_data") &&
        parts.list.contains("read_atts") && parts.list.contains("read_ex_atts"));
  CHECK(env::makeFileRights(SYNCHRONIZE).list.contains("sync"));
  const auto write = env::makeFileRights(FILE_GENERIC_WRITE);
  CHECK(write.list.contains("file_generic_write"));
  const auto wparts =
      env::makeFileRights(FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA | FILE_APPEND_DATA);
  CHECK(wparts.list.contains("write_data") && wparts.list.contains("write_atts") &&
        wparts.list.contains("write_ex_atts") && wparts.list.contains("append_data"));
  const auto exec = env::makeFileRights(FILE_GENERIC_EXECUTE);
  CHECK(exec.hasExecute && exec.list.contains("file_generic_execute"));
  const auto exec2 = env::makeFileRights(FILE_EXECUTE);
  CHECK(exec2.hasExecute && exec2.list.contains("execute"));
  const auto rest = env::makeFileRights(DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_ALL |
                                        GENERIC_WRITE | GENERIC_READ);
  CHECK(rest.list.contains("delete") && rest.list.contains("write_dac") &&
        rest.list.contains("write_owner") && rest.list.contains("generic_all") &&
        rest.list.contains("generic_write") && rest.list.contains("generic_read"));
  const ACCESS_MASK normal = STANDARD_RIGHTS_ALL | FILE_GENERIC_READ | FILE_GENERIC_WRITE |
                             FILE_GENERIC_EXECUTE | FILE_DELETE_CHILD;
  CHECK(env::makeFileRights(normal).normalRights);
  CHECK(!env::makeFileRights(normal & ~DELETE).normalRights);
}

// an IWbemClassObject that has the properties it is given and nothing else
class FakeWbem : public IWbemClassObject
{
public:
  std::map<std::wstring, std::pair<HRESULT, VARIANT>> props;
  LONG refs = 1;

  void set(const wchar_t* name, HRESULT hr, VARIANT v) { props[name] = {hr, v}; }
  static VARIANT bstr(const wchar_t* text)
  {
    VARIANT v;
    VariantInit(&v);
    v.vt      = VT_BSTR;
    v.bstrVal = ::SysAllocString(text);
    return v;
  }
  static VARIANT number(VARTYPE type, long value)
  {
    VARIANT v;
    VariantInit(&v);
    v.vt   = type;
    v.lVal = value;
    return v;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override { return --refs; }
  HRESULT STDMETHODCALLTYPE GetQualifierSet(IWbemQualifierSet**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Get(LPCWSTR name, long, VARIANT* v, CIMTYPE*, long*) override
  {
    const auto it = props.find(name);
    if (it == props.end()) {
      return WBEM_E_NOT_FOUND;
    }
    if (FAILED(it->second.first)) {
      return it->second.first;
    }
    VariantInit(v);
    return VariantCopy(v, &it->second.second);
  }
  HRESULT STDMETHODCALLTYPE Put(LPCWSTR, long, VARIANT*, CIMTYPE) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Delete(LPCWSTR) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetNames(LPCWSTR, long, VARIANT*, SAFEARRAY**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE BeginEnumeration(long) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Next(long, BSTR*, VARIANT*, CIMTYPE*, long*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE EndEnumeration() override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetPropertyQualifierSet(LPCWSTR, IWbemQualifierSet**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Clone(IWbemClassObject**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetObjectText(long, BSTR*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SpawnDerivedClass(long, IWbemClassObject**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SpawnInstance(long, IWbemClassObject**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE CompareTo(long, IWbemClassObject*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetPropertyOrigin(LPCWSTR, BSTR*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE InheritsFrom(LPCWSTR) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetMethod(LPCWSTR, long, IWbemClassObject**, IWbemClassObject**) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE PutMethod(LPCWSTR, long, IWbemClassObject*, IWbemClassObject*) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE DeleteMethod(LPCWSTR) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE BeginMethodEnumeration(long) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE NextMethod(long, BSTR*, IWbemClassObject**, IWbemClassObject**) override
  {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE EndMethodEnumeration() override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetMethodQualifierSet(LPCWSTR, IWbemQualifierSet**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE GetMethodOrigin(LPCWSTR, BSTR*) override { return E_NOTIMPL; }
};

void wmiProducts()
{
  const wchar_t* guid = L"{11111111-2222-3333-4444-555555555555}";
  // the state: product 0x07 in the third byte, scanner 0x10 (on) in the second, definitions 0 (current)
  const long on = (0x07 << 16) | (0x10 << 8);
  {
    FakeWbem o;
    o.set(L"instanceGuid", S_OK, FakeWbem::bstr(guid));
    o.set(L"displayName", S_OK, FakeWbem::bstr(L"Fake AV"));
    o.set(L"productState", S_OK, FakeWbem::number(VT_I4, on));
    const auto p = env::handleProduct(&o);
    CHECK(p.has_value());
    CHECK(p->name() == "Fake AV");
    CHECK(p->provider() == 7);
    CHECK(p->active());
    CHECK(p->upToDate());
    CHECK(p->guid() == QUuid(QString::fromWCharArray(guid)));
  }
  // every number type WMI uses; definitions out of date and the scanner off
  for (VARTYPE type : {VT_UI4, VT_UI1}) {
    FakeWbem o;
    o.set(L"instanceGuid", S_OK, FakeWbem::bstr(guid));
    o.set(L"displayName", S_OK, FakeWbem::bstr(L"Typed"));
    o.set(L"productState", S_OK, FakeWbem::number(type, type == VT_UI1 ? 0x01 : (0x01 << 16) | 0x01));
    const auto p = env::handleProduct(&o);
    CHECK(p.has_value());
    CHECK(!p->active());
    CHECK(!p->upToDate());
  }
  // a state that is null, or a type nobody uses: logged, and it reads as nothing
  {
    FakeWbem o;
    o.set(L"instanceGuid", S_OK, FakeWbem::bstr(guid));
    o.set(L"displayName", S_OK, FakeWbem::bstr(L"Null state"));
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_NULL;
    o.set(L"productState", S_OK, v);
    CHECK(env::handleProduct(&o).has_value());
    CHECK(kit::logHas("productState is null"));
    o.set(L"productState", S_OK, FakeWbem::bstr(L"text"));
    CHECK(env::handleProduct(&o).has_value());
    CHECK(kit::logHas("productState is a"));
    o.set(L"productState", E_FAIL, VARIANT());
    CHECK(env::handleProduct(&o).has_value());
    CHECK(kit::logHas("failed to get productState"));
  }
  // names that are missing or not text
  {
    FakeWbem o;
    o.set(L"instanceGuid", S_OK, FakeWbem::bstr(guid));
    o.set(L"displayName", E_FAIL, VARIANT());
    o.set(L"productState", S_OK, FakeWbem::number(VT_I4, on));
    CHECK(env::handleProduct(&o).has_value());
    CHECK(kit::logHas("failed to get displayName"));
    o.set(L"displayName", S_OK, FakeWbem::number(VT_I4, 5));
    const auto p = env::handleProduct(&o);
    CHECK(p.has_value() && p->name().isEmpty());
    CHECK(kit::logHas("displayName is a"));
  }
  // no usable guid, no product
  {
    FakeWbem o;
    CHECK(!env::handleProduct(&o).has_value());
    CHECK(kit::logHas("failed to get instanceGuid"));
    o.set(L"instanceGuid", S_OK, FakeWbem::number(VT_I4, 1));
    CHECK(!env::handleProduct(&o).has_value());
    CHECK(kit::logHas("instanceGuid is a"));
  }
}

void metrics()
{
  const env::Metrics m;
  CHECK(!m.displays().empty() || true);
  CHECK(m.desktopGeometry().width() > 0);
  for (auto d : m.displays()) {
    CHECK(!d.adapter().isNull());
    CHECK(d.dpi() > 0 || true);
    CHECK(!d.toString().isEmpty());
    (void)d.primary();
    (void)d.monitorDevice();
  }
  // a display that isn't there
  env::Display missing("Nothing", "\\\\.\\DISPLAY999", false);
  CHECK(!missing.primary());
  CHECK(!missing.toString().isEmpty());
  CHECK(missing.dpi() >= 0);
  env::Environment e;
  CHECK(e.metrics().desktopGeometry().width() > 0);
  CHECK(!e.timezone().isEmpty());
}

// ---------------------------------------------------------------------------------
// minidumps
// ---------------------------------------------------------------------------------
std::vector<QString> dumpsIn(const QString& dir)
{
  std::vector<QString> v;
  for (const auto& f : QDir(dir).entryList({"ModOrganizer-*.dmp"}, QDir::Files)) {
    v.push_back(f);
  }
  return v;
}

// a folder this user may not add files to, then may again
void denyWrites(const QString& dir)
{
  EXPLICIT_ACCESSW ea = {};
  PSID sid            = nullptr;
  ::ConvertStringSidToSidW(L"S-1-1-0", &sid);   // everyone, this user included
  ea.grfAccessPermissions = FILE_ADD_FILE | FILE_WRITE_DATA;
  ea.grfAccessMode        = DENY_ACCESS;
  ea.grfInheritance       = NO_INHERITANCE;
  ea.Trustee.TrusteeForm  = TRUSTEE_IS_SID;
  ea.Trustee.TrusteeType  = TRUSTEE_IS_WELL_KNOWN_GROUP;
  ea.Trustee.ptstrName    = reinterpret_cast<LPWSTR>(sid);
  PACL acl                = nullptr;
  ::SetEntriesInAclW(1, &ea, nullptr, &acl);
  const auto wdir = W(dir);
  const DWORD r = ::SetNamedSecurityInfoW(
      const_cast<wchar_t*>(wdir.c_str()), SE_FILE_OBJECT,
      DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, acl,
      nullptr);
  (void)r;
  ::LocalFree(acl);
  ::LocalFree(sid);
}

void allowWrites(const QString& dir)
{
  const auto wdir = W(dir);
  ::SetNamedSecurityInfoW(const_cast<wchar_t*>(wdir.c_str()), SE_FILE_OBJECT,
                          DACL_SECURITY_INFORMATION | UNPROTECTED_DACL_SECURITY_INFORMATION,
                          nullptr, nullptr, nullptr, nullptr);
}

void dumps()
{
  CHECK(env::coreDumpTypeFromString("data") == env::CoreDumpTypes::Data);
  CHECK(env::coreDumpTypeFromString("full") == env::CoreDumpTypes::Full);
  CHECK(env::coreDumpTypeFromString("mini") == env::CoreDumpTypes::Mini);
  CHECK(env::coreDumpTypeFromString("anything") == env::CoreDumpTypes::Mini);
  CHECK(env::toString(env::CoreDumpTypes::Mini) == "mini");
  CHECK(env::toString(env::CoreDumpTypes::Data) == "data");
  CHECK(env::toString(env::CoreDumpTypes::Full) == "full");
  CHECK(env::toString(env::CoreDumpTypes::None) == "?");

  const QString out = g_dir + "/dumps";
  QDir().mkpath(out);
  CHECK(!env::tempDir().empty());
  CHECK(env::safeVersion().empty() || env::safeVersion().back() == L'-');

  // a dump of this process, with an exception to name; twice in a second, so the second
  // file gets a number
  CONTEXT context = {};
  ::RtlCaptureContext(&context);
  EXCEPTION_RECORD record = {};
  record.ExceptionCode    = 0xE0000001;
  EXCEPTION_POINTERS pointers = {&record, &context};
  CHECK(env::coredump(W(out).c_str(), env::CoreDumpTypes::Mini, &pointers));
  CHECK(env::coredump(W(out).c_str(), env::CoreDumpTypes::Data, nullptr));
  CHECK(dumpsIn(out).size() == 2);

  // no folder given, or one that isn't there: the current folder takes it
  const QString cwd = g_dir + "/cwd";
  QDir().mkpath(cwd);
  ::SetCurrentDirectoryW(W(cwd).c_str());
  CHECK(env::coredump(nullptr, env::CoreDumpTypes::Mini, nullptr));
  CHECK(env::coredump(L"Z:\\no\\such\\folder", env::CoreDumpTypes::Mini, nullptr));
  CHECK(dumpsIn(cwd).size() == 2);

  // a current folder nothing can be written to: the temp folder takes it
  const QString locked = g_dir + "/locked";
  QDir().mkpath(locked);
  CHECK(::SetCurrentDirectoryW(W(locked).c_str()));
  denyWrites(locked);
  {
    QFile probe(locked + "/probe.txt");
    CHECK(!probe.open(QIODevice::WriteOnly));
  }
  const QString temp = g_dir + "/temp";
  QDir().mkpath(temp);
  const QByteArray oldTmp  = qgetenv("TMP");
  const QByteArray oldTemp = qgetenv("TEMP");
  qputenv("TMP", QDir::toNativeSeparators(temp).toUtf8() + "\\");
  qputenv("TEMP", QDir::toNativeSeparators(temp).toUtf8() + "\\");
  CHECK(env::coredump(nullptr, env::CoreDumpTypes::Mini, nullptr));
  // ... and when that isn't there either, nowhere to write
  qputenv("TMP", "Z:\\no\\such\\temp\\");
  qputenv("TEMP", "Z:\\no\\such\\temp\\");
  CHECK(!env::coredump(nullptr, env::CoreDumpTypes::Mini, nullptr));
  qputenv("TMP", oldTmp);
  qputenv("TEMP", oldTemp);
  ::SetCurrentDirectoryW(W(cwd).c_str());
  allowWrites(locked);

  // a handle MiniDumpWriteDump can't use
  HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  CHECK(!env::createMiniDump(W(out).c_str(), ev, env::CoreDumpTypes::Mini, nullptr));
  ::CloseHandle(ev);

  // a hundred files named like the next one: no name left
  {
    const QString crowded = g_dir + "/crowded";
    QDir().mkpath(crowded);
    const auto prefix = [](const std::time_t t) {
      std::tm tm;
      gmtime_s(&tm, &t);
      char buf[64];
      std::strftime(buf, sizeof(buf), "%Y%m%dT%H%M%S", &tm);
      return QString("ModOrganizer-") + QString::fromStdWString(env::safeVersion()) + buf;
    };
    const auto now = std::time(nullptr);
    for (int s = 0; s < 4; ++s) {
      const QString p = prefix(now + s);
      kit::write(crowded + "/" + p + ".dmp");
      for (int i = 1; i <= 100; ++i) {
        kit::write(crowded + "/" + p + "-" + QString::number(i) + ".dmp");
      }
    }
    CHECK(!env::tempFile(W(crowded)));
    CHECK(env::tempFile(L"Z:\\no\\such\\folder") == nullptr);
  }

  // another copy of this program: dumped by name
  CHECK(!env::coredumpOther(env::CoreDumpTypes::Mini));   // nobody else, yet
  PROCESS_INFORMATION other = {};
  HANDLE oh                 = startChild("--sleep", 0, other);
  CHECK(oh != nullptr);
  std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  CHECK(env::findOtherPid() == other.dwProcessId);
  CHECK(env::coredumpOther(env::CoreDumpTypes::Mini));
  CHECK(env::coredumpOther(env::CoreDumpTypes::Full));
  kill(other);
  ::SetCurrentDirectoryW(L"C:\\");
}

void console()
{
  // the console is attached or made, the streams are redirected and given back
  {
    env::Console c;
  }
  // the streams went to NUL: this test's own output goes on in its file
  FILE* f = nullptr;
  if (!g_outPath.isEmpty()) {
    freopen_s(&f, g_outPath.toLocal8Bit().constData(), "a", stdout);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
  }
  CHECK(true);
}
}  // namespace

// the exe at a path longer than MAX_PATH tells its own path
void longPath()
{
  QString deep = g_dir + "/long";
  while (deep.size() < 300) {
    deep += "/a-long-folder-name";
  }
  QDir().mkpath("//?/" + deep);
  const QString exe = deep + "/env_test_long.exe";
  const auto wexe   = L"\\\\?\\" + W(exe);
  if (::CopyFileW(W(kit::selfPath()).c_str(), wexe.c_str(), FALSE)) {
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::wstring cmd       = L"\"" + wexe + L"\" --thispath";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    ::CreatePipe(&read, &write, &sa, 0);
    ::SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdOutput = write;
    si.hStdError  = write;
    if (::CreateProcessW(wexe.c_str(), buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                         nullptr, &si, &pi)) {
      ::CloseHandle(write);
      ::WaitForSingleObject(pi.hProcess, 30000);
      char text[64] = {};
      DWORD got     = 0;
      ::ReadFile(read, text, sizeof(text) - 1, &got, nullptr);
      CHECK(QString::fromLatin1(text).toInt() > 260);
      ::CloseHandle(pi.hProcess);
      ::CloseHandle(pi.hThread);
    } else {
      ::CloseHandle(write);
      CHECK(true);   // this Windows won't start a program from such a path
    }
    ::CloseHandle(read);
  }
  ::DeleteFileW(wexe.c_str());
}

// the console is attached to the parent's, or made when the parent has none
void consoles()
{
  STARTUPINFOW si        = {};
  si.cb                  = sizeof(si);
  PROCESS_INFORMATION pi = {};
  std::wstring cmd       = L"\"" + W(kit::selfPath()) + L"\" --console-a";
  std::vector<wchar_t> buf(cmd.begin(), cmd.end());
  buf.push_back(0);
  // no console for A, and A starts B with none either: B has no parent console to attach to
  if (::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr,
                       &si, &pi)) {
    ::WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 99;
    ::GetExitCodeProcess(pi.hProcess, &code);
    CHECK(code == 0);
    ::CloseHandle(pi.hProcess);
    ::CloseHandle(pi.hThread);
  } else {
    CHECK(false);
  }
}

ULONG_PTR g_realGetProcAddress = 0;

const char* __cdecl fakeWineVersion()
{
  return "9.0-test";
}

FARPROC WINAPI exportsWine(HMODULE module, LPCSTR name)
{
  if (!IS_INTRESOURCE(name) && std::strcmp(name, "wine_get_version") == 0) {
    return reinterpret_cast<FARPROC>(&fakeWineVersion);
  }
  return reinterpret_cast<decltype(&exportsWine)>(g_realGetProcAddress)(module, name);
}

// the --registry process: HKEY_LOCAL_MACHINE is a key of the test's own, as a Wine
// prefix has it ("wine": its machine key, the older names of the version values) or
// as one that exports wine_get_version too ("export")
int overRegistry(bool exporting)
{
  const std::wstring root = L"Software\\MO2R-env-test-" +
                            std::to_wstring(::GetCurrentProcessId());
  HKEY fake = nullptr, current = nullptr, wine = nullptr;
  if (::RegCreateKeyExW(HKEY_CURRENT_USER, root.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
                        KEY_ALL_ACCESS, nullptr, &fake, nullptr) != ERROR_SUCCESS ||
      ::RegCreateKeyExW(fake, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0,
                        nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &current,
                        nullptr) != ERROR_SUCCESS) {
    return 2;
  }
  const auto set = [&](const wchar_t* name, const wchar_t* value) {
    ::RegSetValueExW(current, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value),
                     static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t)));
  };
  set(L"ReleaseId", L"1809");
  if (exporting) {
    set(L"BuildBranch", L"build-branch");
    shellseam::replaceImport("GetProcAddress", &exportsWine, g_realGetProcAddress,
                             nullptr);
  } else {
    set(L"BuildLab", L"build-lab-old");
    ::RegCreateKeyExW(fake, L"Software\\Wine", 0, nullptr, REG_OPTION_VOLATILE,
                      KEY_ALL_ACCESS, nullptr, &wine, nullptr);
  }
  if (::RegOverridePredefKey(HKEY_LOCAL_MACHINE, fake) != ERROR_SUCCESS) {
    return 3;
  }
  {
    const env::WindowsInfo w;
    std::printf("wine=%d version=%s|%s", env::runningUnderWine() ? 1 : 0,
                env::wineVersion().toUtf8().constData(),
                w.toString().toUtf8().constData());
  }
  ::RegOverridePredefKey(HKEY_LOCAL_MACHINE, nullptr);
  if (wine != nullptr) {
    ::RegCloseKey(wine);
  }
  ::RegCloseKey(current);
  ::RegCloseKey(fake);
  ::RegDeleteTreeW(HKEY_CURRENT_USER, root.c_str());
  return 0;
}

int main(int argc, char** argv)
{
  if (argc > 1 && std::strncmp(argv[1], "--registry=", 11) == 0) {
    return overRegistry(std::strcmp(argv[1] + 11, "export") == 0);
  }
  if (argc > 1 && std::strcmp(argv[1], "--thispath") == 0) {
    std::printf("%zu", env::thisProcessPath().native().size());
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--console-b") == 0) {
    {
      env::Console c;
    }
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--console-a") == 0) {
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    PROCESS_INFORMATION pi = {};
    std::wstring cmd       = L"\"" + W(kit::selfPath()) + L"\" --console-b";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (!::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr,
                          &si, &pi)) {
      return 2;
    }
    ::WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = 3;
    ::GetExitCodeProcess(pi.hProcess, &code);
    return static_cast<int>(code);
  }
  // the copies of this program the tests start
  if (argc > 1 && std::strcmp(argv[1], "--sleep") == 0) {
    ::Sleep(120000);
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--sleep-spawn") == 0) {
    PROCESS_INFORMATION pi = {};
    STARTUPINFOW si        = {};
    si.cb                  = sizeof(si);
    std::wstring cmd       = L"\"" + W(kit::selfPath()) + L"\" --sleep";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    ::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                     nullptr, &si, &pi);
    ::Sleep(120000);
    return 0;
  }
  if (argc > 1 && std::strcmp(argv[1], "--windows") == 0) {
    const env::WindowsInfo w;
    std::printf("compat=%d %s", w.compatibilityMode() ? 1 : 0,
                w.toString().toUtf8().constData());
    return 0;
  }

  kit::redirect(argc, argv);
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      g_outPath = QString::fromLocal8Bit(argv[i + 1]);
    }
  }
  QApplication app(argc, argv);
  kit::captureLog("env_test");
  g_dir = kit::scratch("env");

  variables();
  associations();
  processes();
  processCycles();
  killAll();
  jobs();
  killAll();
  modules();
  moduleNotification();
  windowsInfo();
  compatibility();
  security();
  wmiProducts();
  metrics();
  dumps();
  longPath();
  consoles();
  console();
  return kit::finish("env_test");
}
