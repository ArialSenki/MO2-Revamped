// MO2 Revamped: tests for winrarfallback.cpp (not shipped): finding WinRAR in the registry (keys made
// here), its version and whether it is a patched one, which archives it can extract, extracting with a
// stand-in WinRAR.exe (fixtures/fake_winrar.cpp: success, non-fatal errors, nothing extracted, an error
// code, a crash, one that never ends and the user cancels, one that can't start), the leftover folders
// of earlier runs (the temp folder is one made here), and the folder an extracted archive is read
// through (FolderArchive: listing, links left out, extraction to the output paths the installers chose,
// progress, cancel, a path leaving the folder, files that can't be written).
// Build and run: coverage.ps1 -Only organizer -OnlyTests winrarfallback_test
// Pass --fixtures-only after --out <file> <fixtures> to restrict the run to
// the stand-ins and omit the deliberate crash, registry and folder tests.
#include "winrarfallback.h"
#include "winrarbudget.h"

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QDateTime>
#include <QProcess>
#include <QProgressDialog>
#include <QSettings>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>

#include <windows.h>

using namespace WinRARFallback;

namespace
{
QString g_root;
QString g_fixtures;

QString exe(const char* kind)
{
  return QDir::toNativeSeparators(g_fixtures + "/winrar-" + kind + "/WinRAR.exe");
}

// ---- finding WinRAR

void finding()
{
  const QString base = "HKEY_CURRENT_USER\\Software\\MO2RevampedCoverageTest";
  auto clear         = [&] {
    QSettings reg(base, QSettings::Registry64Format);
    reg.remove("");
    reg.sync();
  };
  clear();

  // WinRAR's own keys when none are set for the test: whatever this machine has, an exe or nothing
  setRegistryKeysForTest({});
  const QString real = findWinRAR();
  CHECK(real.isEmpty() || real.endsWith("WinRAR.exe", Qt::CaseInsensitive));

  // nothing there
  setRegistryKeysForTest({base + "\\One", base + "\\Two"});
  CHECK(findWinRAR().isEmpty());

  // a value that names another program, one that isn't a file, one that is WinRAR
  {
    QSettings reg(base + "\\One", QSettings::Registry64Format);
    reg.setValue("exe64", exe("new").replace("WinRAR.exe", "Other.exe"));
    reg.setValue("exe32", QDir::toNativeSeparators(g_root + "/missing/WinRAR.exe"));
    reg.sync();
  }
  CHECK(findWinRAR().isEmpty());
  {
    QSettings reg(base + "\\Two", QSettings::Registry64Format);
    reg.setValue("exe32", exe("new"));
    reg.sync();
  }
  CHECK(findWinRAR() == exe("new"));
  // the first key with a good one wins, exe64 before exe32
  {
    QSettings reg(base + "\\One", QSettings::Registry64Format);
    reg.setValue("exe64", exe("old"));
    reg.sync();
  }
  CHECK(findWinRAR() == exe("old"));
  // the 32-bit view of the registry
  clear();
  {
    QSettings reg(base + "\\One", QSettings::Registry32Format);
    reg.setValue("exe64", exe("new"));
    reg.sync();
  }
  CHECK(findWinRAR() == exe("new") || findWinRAR().isEmpty());
  clear();
  // the default value of a key, as the App Paths entry of WinRAR's setup has it
  {
    HKEY key = nullptr;
    const QString path = QString("Software\\MO2RevampedCoverageTest\\One");
    CHECK(::RegCreateKeyExW(HKEY_CURRENT_USER, path.toStdWString().c_str(), 0, nullptr, 0,
                            KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, nullptr) == ERROR_SUCCESS);
    const std::wstring value = exe("new").toStdWString();
    ::RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                     static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    ::RegCloseKey(key);
  }
  CHECK(findWinRAR() == exe("new"));
  clear();
  QSettings top(base, QSettings::Registry64Format);
  top.remove("");
  top.sync();
  setRegistryKeysForTest({});
}

// ---- version, patches, formats

void versions()
{
  CHECK(version(exe("new")) == "7.13");
  CHECK(isPatched(exe("new")));
  CHECK(version(exe("old")) == "7.01");
  CHECK(!isPatched(exe("old")));
  // no version resource, no file
  CHECK(version(exe("none")).isEmpty());
  CHECK(!isPatched(exe("none")));
  CHECK(version(g_root + "/missing/WinRAR.exe").isEmpty());
  CHECK(!isPatched(g_root + "/missing/WinRAR.exe"));

  for (const char* name : {"a.rar", "a.ZIP", "a.7z", "a.001", "dir/b.Rar"}) {
    CHECK(canHandle(name));
  }
  for (const char* name : {"a.txt", "a", "a.tar", "a.rar.bak", ""}) {
    CHECK(!canHandle(name));
  }
  CHECK(folderPrefix() == "MO2 WinRAR ");
}

// ---- extracting with WinRAR

void isolation(QWidget& parent)
{
  const QString base = g_root + "/isolated extraction";
  // Split volumes keep their complete names. Stop at a gap and leave
  // similarly named archives alone.
  const QDir pieces(base + "/pieces");
  const auto part = [&pieces](const QString& name) { return pieces.absoluteFilePath(name); };
  for (const auto* name : {"set.7z.001", "set.7z.002", "set.7z.004", "other.7z.003",
                           "set.part01.rar", "set.part02.rar", "set.zip", "set.z01",
                           "single.7z", "set.rar", "set.r00", "set.r01"}) {
    kit::write(part(name), "part");
  }
  const auto inputs = [&part](const QString& name) {
    return WinRARFallback::detail::archiveInputs(part(name));
  };
  CHECK((inputs("set.7z.001") == QStringList{part("set.7z.001"), part("set.7z.002")}));
  CHECK((inputs("set.part01.rar") ==
         QStringList{part("set.part01.rar"), part("set.part02.rar")}));
  CHECK((inputs("set.zip") == QStringList{part("set.zip"), part("set.z01")}));
  CHECK((inputs("set.rar") ==
         QStringList{part("set.rar"), part("set.r00"), part("set.r01")}));
  CHECK(inputs("single.7z") == QStringList{part("single.7z")});

  const QString archive = base + "/input/isolated input.rar";
  const QString dest = base + "/output folder";
  kit::write(archive, "sample");
  CHECK(kit::read(archive) == "sample" && !QFileInfo::exists(archive + ".marker"));
  const QString cwd = QDir::currentPath();
  const QByteArray temp = qgetenv("TEMP");
  const QByteArray tmp = qgetenv("TMP");
  wchar_t desktop[256]{};
  DWORD bytes = 0;
  const bool haveDesktop = GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),
                                                     UOI_NAME, desktop, sizeof(desktop), &bytes);
  CHECK(haveDesktop);

  QString error;
  bool incomplete = true;
  const bool extracted = extract(&parent, exe("new"), archive, dest, error, incomplete);
  if (!extracted) {
    std::printf("isolated extraction failed: %s\n", qPrintable(error));
    for (const auto& line : kit::logLines()) {
      std::printf("%s\n", line.c_str());
    }
  }
  CHECK(extracted && error.isEmpty() && !incomplete);
  CHECK(kit::read(dest + "/inside.txt") == "sample");
  CHECK(!QFileInfo::exists(archive + ".marker") && kit::read(archive) == "sample");
  // The headless worker has its own short-lived desktop. The progress
  // dialog must stay on the original desktop before and after the call.
  const QByteArray id = kit::read(dest + "/desktop.txt");
  const auto name = QString::fromUtf16(
      reinterpret_cast<const char16_t*>(id.constData()), id.size() / 2);
  CHECK(id.size() == (12 + 32 + 1) * 2 && name.endsWith(QChar::Null));
  CHECK(name.chopped(1).contains(QRegularExpression("^MO2_Pruebas_[0-9a-f]{32}$")));
  CHECK(haveDesktop && id != QByteArray(reinterpret_cast<const char*>(desktop), bytes));
  wchar_t after[256]{};
  DWORD afterBytes = 0;
  CHECK(GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME,
                                  after, sizeof(after), &afterBytes) &&
        afterBytes == bytes && QString::fromWCharArray(after) == QString::fromWCharArray(desktop));
  CHECK(QDir::currentPath() == cwd && qgetenv("TEMP") == temp && qgetenv("TMP") == tmp);

  // An unsigned sibling cannot replace the extractor the user approved.
  const QString bin = base + "/test binaries";
  const QString gui = bin + "/WinRAR.exe";
  const QString rar = base + "/input/select.rar";
  const QString selected = base + "/selected";
  CHECK(QDir().mkpath(bin));
  CHECK(QFile::copy(exe("new"), gui));
  CHECK(QFile::copy(exe("new"), bin + "/UnRAR.exe"));
  kit::write(rar, QByteArray::fromHex("526172211a070100"));
  CHECK(extract(&parent, gui, rar, selected, error, incomplete));
  CHECK(QFileInfo::exists(selected + "/a.txt") && !incomplete && error.isEmpty());

  // Never reuse a directory supplied by the caller, even with ample space.
  const QString existing = base + "/caller";
  const QString regular = base + "/input/mod.rar";
  kit::write(regular, "sample");
  CHECK(QDir().mkpath(existing));
  CHECK(!extract(&parent, exe("new"), regular, existing, error, incomplete));
  CHECK(QFileInfo(existing).isDir() && QDir(existing).isEmpty());
  kit::write(existing + "/a.txt", "original");
  incomplete = true;
  CHECK(!extract(&parent, exe("new"), regular, existing, error, incomplete));
  CHECK(error.contains("ZIP") && !incomplete);
  CHECK(kit::read(existing + "/a.txt") == "original");
  CHECK(!QFileInfo::exists(existing + "/dir"));
}

void extracting(QWidget& parent, bool fixturesOnly)
{
  QString error;
  bool incomplete = true;
  const QString dest = g_root + "/extract/out";
  const QString archive = g_root + "/archives/mod.rar";
  kit::write(archive, "x");

  // done
  QDir(dest).removeRecursively();
  CHECK(extract(&parent, exe("new"), archive, dest, error, incomplete));
  CHECK(error.isEmpty() && !incomplete);
  CHECK(QFileInfo(dest + "/a.txt").isFile() && QFileInfo(dest + "/dir/b.txt").isFile());

  // vulnerable and unversioned executables are rejected before the destination
  // is created or an external process can run
  for (const char* kind : {"old", "none"}) {
    const QString blocked = g_root + "/extract/blocked-" + kind;
    QDir(blocked).removeRecursively();
    CHECK(!extract(&parent, exe(kind), archive, blocked, error, incomplete));
    CHECK(error.contains("7.13") && !QFileInfo::exists(blocked));
  }

  // done with non-fatal errors: some files may be missing
  kit::write(g_root + "/archives/partial.rar", "x");
  QDir(dest).removeRecursively();
  kit::logHas("", true);
  CHECK(extract(&parent, exe("new"), g_root + "/archives/partial.rar", dest, error, incomplete));
  CHECK(incomplete);
  CHECK(kit::logHas("non-fatal errors"));

  // The fake process writes just 8 bytes. The two files and their directory
  // each cost at least one block, even when it finishes before the first poll.
  using Budget = Revamped::ExtractionBudget;
  constexpr qint64 reserve = qint64(Budget::reserve);
  CHECK(WinRARFallback::detail::fits(dest, Budget(reserve + 3 * 4096)));
  CHECK(!WinRARFallback::detail::fits(dest, Budget(reserve + 3 * 4096 - 1)));
  const QString limited = g_root + "/extract/limited";
  auto refused = [&](const QString& name, const std::function<qint64()>& limit) {
    const QString source = g_root + "/archives/" + name + ".rar";
    kit::write(source, "x");
    incomplete = true;
    CHECK(!WinRARFallback::detail::extractWithSpaceLimit(
        &parent, exe("new"), source, limited, error, incomplete, limit));
    CHECK(!incomplete && error.contains("Not enough free space or extraction limit exceeded"));
    CHECK(!QFileInfo::exists(limited));
  };
  // Before launch, and after a fast exit with a non-fatal error. Neither
  // case can offer an incomplete installation.
  int probes = 0;
  refused("mod", [&] {
    ++probes;
    return reserve + 4095;
  });
  CHECK(probes == 1);
  refused("partial", [] { return reserve + 3 * 4096 - 1; });

  // The stand-in waits 15 seconds after writing 32 KiB. A stuck monitor
  // must fail the test instead of silently passing on the final scan.
  QTimer watchdog;
  watchdog.setSingleShot(true);
  QObject::connect(&watchdog, &QTimer::timeout, &parent, [&parent] {
    if (auto* progress = parent.findChild<QProgressDialog*>()) {
      progress->cancel();
    }
  });
  watchdog.start(5000);
  refused("budget", [] { return reserve + 24 * 1024; });
  CHECK(watchdog.isActive());
  bool sawPartial = false;
  watchdog.start(5000);
  refused("budget", [&] {
    sawPartial = QFileInfo::exists(limited + "/a.txt");
    return sawPartial ? reserve - 1 : reserve + 1024 * 1024;
  });
  CHECK(sawPartial && watchdog.isActive());
  watchdog.stop();

  // A fresh run can reuse the path. On failure an existing destination
  // still belongs to the caller.
  CHECK(extract(&parent, exe("new"), archive, limited, error, incomplete));
  CHECK(!WinRARFallback::detail::extractWithSpaceLimit(
      &parent, exe("new"), archive, limited, error, incomplete, [] { return qint64(-1); }));
  CHECK(kit::read(limited + "/a.txt") == "data");

  // an error code, a crash
  kit::write(g_root + "/archives/fail.rar", "x");
  QDir(dest).removeRecursively();
  CHECK(!extract(&parent, exe("new"), g_root + "/archives/fail.rar", dest, error, incomplete));
  CHECK(error.contains("stopped with code 2"));
  CHECK(!QFileInfo::exists(dest));
  if (!fixturesOnly) {
    kit::write(g_root + "/archives/crash.rar", "x");
    CHECK(!extract(&parent, exe("new"), g_root + "/archives/crash.rar", dest, error, incomplete));
    CHECK(error.contains("stopped with code"));
  }

  // it says it's done and extracted nothing
  kit::write(g_root + "/archives/nothing.rar", "x");
  QDir(dest).removeRecursively();
  CHECK(!extract(&parent, exe("new"), g_root + "/archives/nothing.rar", dest, error, incomplete));
  CHECK(error.contains("extracted nothing"));
  CHECK(!QFileInfo::exists(dest));

  // a missing executable also has no version that can pass the security gate
  CHECK(!extract(&parent, g_root + "/missing/WinRAR.exe", archive, dest, error, incomplete));
  CHECK(error.contains("7.13"));
  // the folder can't be made: it is under a file
  kit::write(g_root + "/a-file", "x");
  CHECK(!extract(&parent, exe("new"), archive, g_root + "/a-file/sub", error, incomplete));
  CHECK(error.contains("could not be created"));

  // the user cancels the window while WinRAR works: it is ended, and there is no error to show
  kit::write(g_root + "/archives/slow.rar", "x");
  QTimer::singleShot(400, &parent, [&parent] {
    if (auto* progress = parent.findChild<QProgressDialog*>()) {
      progress->cancel();
    }
  });
  QDir(dest).removeRecursively();
  CHECK(!extract(&parent, exe("new"), g_root + "/archives/slow.rar", dest, error, incomplete));
  CHECK(error.isEmpty() && !incomplete && !QFileInfo::exists(dest));
  // a run with no parent window
  CHECK(extract(nullptr, exe("new"), archive, dest + "2", error, incomplete));
}

// ---- the leftovers of earlier runs

void leftovers()
{
  const QString temp = QDir::tempPath();
  const QString old  = temp + "/" + folderPrefix() + "old";
  const QString fresh = temp + "/" + folderPrefix() + "fresh";
  const QString other = temp + "/not-mine-old";
  kit::write(old + "/x.bin", "x");
  kit::write(fresh + "/x.bin", "x");
  kit::write(other + "/x.bin", "x");
  // two days ago
  {
    HANDLE h = ::CreateFileW(QDir::toNativeSeparators(old).toStdWString().c_str(), FILE_WRITE_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    FILETIME ft;
    ULARGE_INTEGER t;
    t.QuadPart = static_cast<ULONGLONG>(QDateTime::currentDateTimeUtc().addDays(-2).toSecsSinceEpoch() + 11644473600LL) * 10000000ULL;
    ft.dwLowDateTime  = t.LowPart;
    ft.dwHighDateTime = t.HighPart;
    ::SetFileTime(h, nullptr, nullptr, &ft);
    ::CloseHandle(h);
  }
  removeLeftovers();
  CHECK(!QFileInfo::exists(old));
  CHECK(QFileInfo::exists(fresh));
  CHECK(QFileInfo::exists(other));
}

// ---- the folder behind the Archive interface

void folderArchive()
{
  const QString src = g_root + "/folder";
  kit::write(src + "/a.txt", "alpha");
  kit::write(src + "/sub/b.txt", "bravo");
  kit::write(src + "/sub/deeper/c.txt", "charlie");
  kit::write(src + "/empty.txt", "");
  kit::write(src + "/.hidden", "h");
  QDir().mkpath(src + "/emptydir");
  // a junction to a folder outside, left out
  kit::write(g_root + "/outside/secret.txt", "secret");
  {
    QProcess mklink;
    mklink.start("cmd.exe", {"/c", "mklink", "/J", QDir::toNativeSeparators(src + "/link"),
                             QDir::toNativeSeparators(g_root + "/outside")});
    mklink.waitForFinished(20000);
  }

  FolderArchive archive;
  CHECK(archive.isValid());
  archive.setLogCallback([](Archive::LogLevel, std::wstring const&) {});

  // not a folder
  CHECK(!archive.open((g_root + "/nothing-here").toStdWString(), {}));
  CHECK(archive.getLastError() == Archive::Error::ERROR_ARCHIVE_NOT_FOUND);
  CHECK(!archive.open((src + "/a.txt").toStdWString(), {}));

  // the list
  CHECK(archive.open(QDir::toNativeSeparators(src).toStdWString(), {}));
  CHECK(archive.getLastError() == Archive::Error::ERROR_NONE);
  std::map<QString, FileData*> byPath;
  for (FileData* f : archive.getFileList()) {
    byPath[QString::fromStdWString(f->getArchiveFilePath()).replace('\\', '/')] = f;
  }
  CHECK(byPath.size() == 8);   // a.txt, sub, sub/b, sub/deeper, sub/deeper/c, empty, .hidden, emptydir
  CHECK(byPath.count("a.txt") == 1 && byPath.count("sub/deeper/c.txt") == 1 && byPath.count(".hidden") == 1);
  CHECK(QFileInfo(src + "/link").isJunction());   // the junction is there, and nothing of it is listed
  CHECK(byPath.count("link") == 0 && byPath.count("link/secret.txt") == 0);
  CHECK(byPath["a.txt"]->getSize() == 5 && !byPath["a.txt"]->isDirectory());
  CHECK(byPath["sub"]->isDirectory() && byPath["sub"]->getSize() == 0);
  CHECK(byPath["a.txt"]->getCRC() == 0);
  // opened again, the earlier list goes
  CHECK(archive.open(QDir::toNativeSeparators(src).toStdWString(), {}));
  const auto count = archive.getFileList().size();
  CHECK(count == byPath.size());
  byPath.clear();
  for (FileData* f : archive.getFileList()) {
    byPath[QString::fromStdWString(f->getArchiveFilePath()).replace('\\', '/')] = f;
  }

  // extract: what the installers mapped
  const QString out = g_root + "/installed";
  byPath["a.txt"]->addOutputFilePath(L"Data\\a.txt");
  byPath["sub/b.txt"]->addOutputFilePath(L"Data\\b1.txt");
  byPath["sub/b.txt"]->addOutputFilePath(L"Data\\b2.txt");
  byPath["sub/deeper/c.txt"]->addOutputFilePath(L"Data\\deeper\\c.txt");
  byPath["empty.txt"]->addOutputFilePath(L"Data\\empty.txt");
  byPath["emptydir"]->addOutputFilePath(L"Data\\emptydir");
  CHECK(byPath["a.txt"]->getOutputFilePaths().size() == 1);
  std::vector<std::pair<uint64_t, uint64_t>> progress;
  std::vector<std::wstring> started, ended;
  QString errorText;
  CHECK(archive.extract(
      out.toStdWString(),
      [&](Archive::ProgressType, uint64_t done, uint64_t total) { progress.push_back({done, total}); },
      [&](Archive::FileChangeType type, std::wstring const& path) {
        (type == Archive::FileChangeType::EXTRACTION_START ? started : ended).push_back(path);
      },
      [&](std::wstring const& message) { errorText = QString::fromStdWString(message); }));
  CHECK(archive.getLastError() == Archive::Error::ERROR_NONE);
  CHECK(QString::fromUtf8(kit::read(out + "/Data/a.txt")) == "alpha");
  CHECK(QString::fromUtf8(kit::read(out + "/Data/b1.txt")) == "bravo" && QFileInfo(out + "/Data/b2.txt").isFile());
  CHECK(QString::fromUtf8(kit::read(out + "/Data/deeper/c.txt")) == "charlie");
  CHECK(QFileInfo(out + "/Data/empty.txt").isFile() && QFileInfo(out + "/Data/emptydir").isDir());
  CHECK(started.size() == 6 && ended.size() == 6);
  CHECK(!progress.empty() && progress.back().first == progress.back().second && progress.back().second == 5 + 10 + 7);
  // an entry is extracted once: the paths are cleared
  CHECK(byPath["a.txt"]->getOutputFilePaths().empty());

  // extracted again over what is there, even a read-only file; no callbacks
  byPath["a.txt"]->addOutputFilePath(L"Data\\a.txt");
  QFile::setPermissions(out + "/Data/a.txt", QFile::ReadOwner);
  CHECK(archive.extract(out.toStdWString(), {}, {}, {}));
  CHECK(QString::fromUtf8(kit::read(out + "/Data/a.txt")) == "alpha");

  // only empty files: nothing to report as progress
  byPath["empty.txt"]->addOutputFilePath(L"Data\\empty2.txt");
  progress.clear();
  CHECK(archive.extract(out.toStdWString(),
                        [&](Archive::ProgressType, uint64_t d, uint64_t t) { progress.push_back({d, t}); }, {}, {}));
  CHECK(progress.empty());

  // a path that leaves the output folder is refused, and the error is passed on
  byPath["a.txt"]->addOutputFilePath(L"..\\escaped.txt");
  kit::logHas("", true);
  CHECK(!archive.extract(out.toStdWString(), {}, {}, [&](std::wstring const& m) { errorText = QString::fromStdWString(m); }));
  CHECK(archive.getLastError() == Archive::Error::ERROR_LIBRARY_ERROR);
  CHECK(errorText.contains("refusing to write outside"));
  CHECK(!QFileInfo::exists(g_root + "/escaped.txt"));
  CHECK(kit::logHas("refusing to write outside"));
  byPath["a.txt"]->clearOutputFilePaths();
  // the same with no error callback
  byPath["a.txt"]->addOutputFilePath(L"..\\escaped.txt");
  CHECK(!archive.extract(out.toStdWString(), {}, {}, {}));
  byPath["a.txt"]->clearOutputFilePaths();
  // a path inside that only looks like the way out
  byPath["a.txt"]->addOutputFilePath(L"Data\\..\\Data\\again.txt");
  CHECK(archive.extract(out.toStdWString(), {}, {}, {}));
  CHECK(QFileInfo(out + "/Data/again.txt").isFile());

  // a file that can't be copied (its target is held open)
  kit::write(out + "/Data/held.txt", "old");
  HANDLE hold = ::CreateFileW(QDir::toNativeSeparators(out + "/Data/held.txt").toStdWString().c_str(), GENERIC_READ,
                              0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  byPath["a.txt"]->addOutputFilePath(L"Data\\held.txt");
  errorText.clear();
  // MO2 cancels an extraction that gives an error
  CHECK(!archive.extract(out.toStdWString(), {}, {}, [&](std::wstring const& m) {
    archive.cancel();
    errorText = QString::fromStdWString(m);
  }));
  CHECK(errorText.contains("could not copy"));
  if (hold != INVALID_HANDLE_VALUE) {
    ::CloseHandle(hold);
  }
  byPath["a.txt"]->clearOutputFilePaths();
  // the next one, the install itself, goes on
  byPath["a.txt"]->addOutputFilePath(L"Data\\after.txt");
  CHECK(archive.extract(out.toStdWString(), {}, {}, {}));
  CHECK(QString::fromUtf8(kit::read(out + "/Data/after.txt")) == "alpha");

  // a folder that can't be made (a file is in the way)
  kit::write(out + "/blocked", "x");
  byPath["emptydir"]->addOutputFilePath(L"blocked\\inner");
  errorText.clear();
  CHECK(!archive.extract(out.toStdWString(), {}, {}, [&](std::wstring const& m) { errorText = QString::fromStdWString(m); }));
  CHECK(errorText.contains("could not create"));
  byPath["emptydir"]->clearOutputFilePaths();

  // cancelled: nothing more is extracted
  byPath["a.txt"]->addOutputFilePath(L"Data\\never.txt");
  archive.cancel();
  CHECK(!archive.extract(out.toStdWString(), {}, {}, {}));
  CHECK(archive.getLastError() == Archive::Error::ERROR_EXTRACT_CANCELLED);
  CHECK(!QFileInfo::exists(out + "/Data/never.txt"));
  // a cancel is of one extraction
  CHECK(archive.extract(out.toStdWString(), {}, {}, {}));
  CHECK(QFileInfo(out + "/Data/never.txt").isFile());
  // opened again, it works again
  CHECK(archive.open(QDir::toNativeSeparators(src).toStdWString(), {}));
  archive.close();
  CHECK(archive.getFileList().empty());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("winrarfallback_test");
  g_root = kit::scratch("winrar");
  for (int i = 1; i + 2 < argc; ++i) {
    if (std::strcmp(argv[i], "--out") == 0) {
      g_fixtures = QString::fromLocal8Bit(argv[i + 2]);
    }
  }
  if (!QFileInfo::exists(g_fixtures + "/winrar-new/WinRAR.exe")) {
    std::printf("WinRAR.exe stand-ins not found in %s\n", qPrintable(g_fixtures));
    return 2;
  }
  // the temp folder of this run: the leftovers test removes old folders from it
  QDir().mkpath(g_root + "/tmp");
  qputenv("TMP", QDir::toNativeSeparators(g_root + "/tmp").toLocal8Bit());
  qputenv("TEMP", QDir::toNativeSeparators(g_root + "/tmp").toLocal8Bit());

  QWidget parent;
  const bool fixturesOnly = app.arguments().contains("--fixtures-only");
  if (!fixturesOnly) {
    std::printf("-- finding\n");
    finding();
  }
  std::printf("-- versions\n");
  versions();
  std::printf("-- isolation\n");
  isolation(parent);
  std::printf("-- extracting\n");
  extracting(parent, fixturesOnly);
  if (!fixturesOnly) {
    std::printf("-- leftovers\n");
    leftovers();
    std::printf("-- folderArchive\n");
    folderArchive();
  }
  return kit::finish("winrarfallback_test");
}
