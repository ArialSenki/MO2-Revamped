/*
Copyright (C) 2015 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "usvfsconnector.h"
#include "envmodule.h"
#include "organizercore.h"
#include "settings.h"
#include "shared/util.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDateTime>
#include <QEventLoop>
#include <QProgressDialog>
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <iomanip>
#include <memory>
#include <qstandardpaths.h>
#include <sstream>
#include <thread>
#include <vector>
#include <usvfs.h>

// The name of usvfs's shared memory. Upstream uses one fixed name for every
// instance, so a game still running from another instance (or from upstream MO2,
// with its own usvfs build) kept that memory alive and the next MO2 opened it
// instead of making its own, starting from the other instance's files and
// settings. The name now comes from the instance's settings file: each instance
// has its own, while a game left running from the same instance is still found
// by the next MO2 of that instance, as before.
// usvfs appends "_1", "_2"... to the tree's name unless it already ends in
// "_<number>", and reads that number back as an int when the tree grows: the name
// must not end in digits. 25 characters, well under usvfs's limits.
// MO2 Revamped: the build goes into the hash too (its git id, and the loaded
// usvfs's version): a game left running from another build of MO2 (C:\MO2
// Revamped-Dev and the release on the same global instance) has a memory laid
// out by that build's usvfs, which this one mustn't open. A game started by an
// earlier build is then not seen as running after an update.
// the exports only MO2 Revamped's usvfs has; a third-party usvfs_x64.dll (Faster
// USVFS, Parallel USVFS) may replace it and lack them, so they are looked up in
// the loaded dll instead of imported
struct UsvfsBatchExports
{
  decltype(&usvfsReserveVirtualMappings) reserve               = nullptr;
  decltype(&usvfsVirtualLinkDirectoriesStatic) linkDirectories = nullptr;
};

static UsvfsBatchExports usvfsBatchExports();

#ifndef USVFSCONNECTOR_TEST_EXPORTS
static UsvfsBatchExports usvfsBatchExports()
{
#ifdef _WIN64
  const HMODULE module = GetModuleHandleW(L"usvfs_x64.dll");
#else
  const HMODULE module = GetModuleHandleW(L"usvfs_x86.dll");
#endif
  UsvfsBatchExports exports;
  if (module != nullptr) {
    exports.reserve = reinterpret_cast<decltype(exports.reserve)>(
        GetProcAddress(module, "usvfsReserveVirtualMappings"));
    exports.linkDirectories = reinterpret_cast<decltype(exports.linkDirectories)>(
        GetProcAddress(module, "usvfsVirtualLinkDirectoriesStatic"));
  }
  return exports;
}
#endif

static std::string makeShmId(const QString& settingsFile)
{
  QByteArray key = QDir::cleanPath(settingsFile).toCaseFolded().toUtf8();
  key += '|';
  if (qApp != nullptr) {
    key += qApp->property("revampedBuild").toString().toUtf8();
  }
  key += '|';
  if (const char* v = usvfsVersionString()) {
    key += v;
  }
  const QByteArray hash =
      QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16);
  return "mo2r_" + hash.toStdString() + "_vfs";
}
using namespace MOBase;

LogWorker::LogWorker()
    : m_Buffer(1024, '\0'), m_QuitRequested(false),
      m_LogFile(
          qApp->property("dataPath").toString() +
          QString("/logs/usvfs-%1.log")
              .arg(QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd_hh-mm-ss")))
{
  if (m_LogFile.open(QIODevice::WriteOnly)) {
    log::debug("usvfs log messages are written to {}", m_LogFile.fileName());
  } else {
    log::warn("cannot open usvfs log {}: {}", m_LogFile.fileName(),
              m_LogFile.errorString());
  }
}

LogWorker::~LogWorker() {}

void LogWorker::process()
{
  MOShared::SetThisThreadName("LogWorker");

  int noLogCycles = 0;
  while (!m_QuitRequested) {
    if (usvfsGetLogMessages(&m_Buffer[0], m_Buffer.size(), false)) {
      // Keep draining the queue even when the log directory is unavailable.
      // Report a failed write once instead of retrying on each message.
      if (m_LogFile.isOpen()) {
        const auto length = static_cast<qint64>(std::strlen(m_Buffer.c_str()));
        if (m_LogFile.write(m_Buffer.data(), length) != length ||
            m_LogFile.write("\n", 1) != 1 || !m_LogFile.flush()) {
          log::warn("cannot write usvfs log {}: {}", m_LogFile.fileName(),
                    m_LogFile.errorString());
          m_LogFile.close();
        }
      }
      noLogCycles = 0;
    } else {
      QThread::msleep(std::min(40, noLogCycles) * 5);
      ++noLogCycles;
    }
  }
  emit finished();
}

void LogWorker::exit()
{
  m_QuitRequested = true;
}

LogLevel toUsvfsLogLevel(log::Levels level)
{
  switch (level) {
  case log::Info:
    return LogLevel::Info;
  case log::Warning:
    return LogLevel::Warning;
  case log::Error:
    return LogLevel::Error;
  case log::Debug:  // fall-through
  default:
    return LogLevel::Debug;
  }
}

CrashDumpsType toUsvfsCrashDumpsType(env::CoreDumpTypes type)
{
  switch (type) {
  case env::CoreDumpTypes::None:
    return CrashDumpsType::None;

  case env::CoreDumpTypes::Data:
    return CrashDumpsType::Data;

  case env::CoreDumpTypes::Full:
    return CrashDumpsType::Full;

  case env::CoreDumpTypes::Mini:
  default:
    return CrashDumpsType::Mini;
  }
}

UsvfsConnector::UsvfsConnector()
{
  using namespace std::chrono;

  const auto& s = Settings::instance();

  const LogLevel logLevel = toUsvfsLogLevel(s.diagnostics().logLevel());
  const auto dumpType     = toUsvfsCrashDumpsType(s.diagnostics().coreDumpType());
  const auto delay        = duration_cast<milliseconds>(s.diagnostics().spawnDelay());
  std::string dumpPath =
      MOShared::ToString(OrganizerCore::getGlobalCoreDumpPath(), true);

  usvfsParameters* params = usvfsCreateParameters();

  const std::string shmId = makeShmId(s.filename());
  usvfsSetInstanceName(params, shmId.c_str());
  usvfsSetDebugMode(params, false);
  usvfsSetLogLevel(params, logLevel);
  usvfsSetCrashDumpType(params, dumpType);
  usvfsSetCrashDumpPath(params, dumpPath.c_str());
  usvfsSetProcessDelay(params, delay.count());

  usvfsInitLogging(false);

  log::debug("initializing usvfs:\n"
             " . instance: {}\n"
             " . log: {}\n"
             " . dump: {} ({})",
             shmId, usvfsLogLevelToString(logLevel), dumpPath.c_str(),
             usvfsCrashDumpTypeToString(dumpType));

  usvfsCreateVFS(params);
  usvfsFreeParameters(params);

  usvfsClearExecutableBlacklist();
  for (auto exec : s.executablesBlacklist().split(";")) {
    // MO2 Revamped: an empty entry becomes "\" in usvfs and matches every
    // program, so every program would run without the VFS
    exec = exec.trimmed();
    if (exec.isEmpty()) {
      continue;
    }
    std::wstring buf = exec.toStdWString();
    usvfsBlacklistExecutable(buf.data());
  }

  usvfsClearSkipFileSuffixes();
  for (auto& suffix : s.skipFileSuffixes()) {
    if (suffix.isEmpty()) {
      continue;
    }
    std::wstring buf = suffix.toStdWString();
    usvfsAddSkipFileSuffix(buf.data());
  }

  usvfsClearSkipDirectories();
  for (auto& dir : s.skipDirectories()) {
    std::wstring buf = dir.toStdWString();
    usvfsAddSkipDirectory(buf.data());
  }

  usvfsClearLibraryForceLoads();

  m_LogWorker.moveToThread(&m_WorkerThread);

  connect(&m_WorkerThread, SIGNAL(started()), &m_LogWorker, SLOT(process()));
  connect(&m_LogWorker, SIGNAL(finished()), &m_WorkerThread, SLOT(quit()));

  m_WorkerThread.start(QThread::LowestPriority);
}

UsvfsConnector::~UsvfsConnector()
{
  usvfsDisconnectVFS();
  m_LogWorker.exit();
  m_WorkerThread.quit();
  m_WorkerThread.wait();
}

void UsvfsConnector::updateMapping(const MappingType& mapping)
{
  // MO2 Revamped: one preparation at a time; the one under way stays as it is
  if (m_UpdatingMapping) {
    log::warn("not preparing the mods again while they are being prepared");
    throw UsvfsConnectorException("VFS mapping already in progress");
  }
  m_UpdatingMapping = true;
  const auto done = qScopeGuard([this] {
    m_UpdatingMapping = false;
  });

  const auto start = std::chrono::high_resolution_clock::now();

  QProgressDialog progress(qApp->activeWindow());
  progress.setWindowTitle(tr("Starting the program"));
  progress.setLabelText(tr("Preparing the mods for the program"));
  progress.setMinimumWidth(420);
  progress.setMaximum(static_cast<int>(mapping.size()));
  // MO2 Revamped: modal, for every MO2 window. The loop below keeps the events
  // going, and the mod list, the profile or the settings could be changed while
  // the mods were being linked from them. Messages from a second instance (a
  // shortcut's start) still come in and are turned away above; the window goes,
  // and the block with it, however this function ends
  progress.setWindowModality(Qt::ApplicationModal);
  progress.show();

  std::atomic<int> value{0};
  std::atomic<int> files{0};
  std::atomic<int> dirs{0};
  std::atomic<bool> cancel{false};
  std::atomic<bool> finished{false};

  log::debug("Updating VFS mappings...");

  usvfsClearVirtualMappings();

  // MO2 Revamped: size the virtual tree for the list up front, so a long list
  // doesn't make it grow and copy itself several times while linking
  //
  // MO2 Revamped: the reserve and the batch call are ours, so they are looked up
  // in the loaded usvfs: a third-party usvfs_x64.dll (Faster USVFS, Parallel
  // USVFS) lacks them, and a static import kept MO2 from starting at all. Without
  // them the directories are linked one by one, as before
  const UsvfsBatchExports batch = usvfsBatchExports();
  const auto reserveMappings    = batch.reserve;
  const auto linkDirectories    = batch.linkDirectories;
  if (linkDirectories == nullptr) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      log::warn("the usvfs in use has no batch linking (a third-party usvfs_x64.dll?); "
                "linking the mods one by one");
    }
  }

  if (reserveMappings != nullptr) {
    reserveMappings(static_cast<size_t>(
        std::count_if(mapping.begin(), mapping.end(), [](const auto& map) {
          return map.isDirectory;
        })));
  }

  // MO2 Revamped: the links are made on a worker thread, in the list's order as
  // before. usvfs reads every file of each folder it links, which takes
  // seconds for one big mod on a large list (Nolvus: ~25 s for 3600 mods), and
  // the window stayed frozen in between; now it keeps painting and Cancel
  // answers at once
  //
  // MO2 Revamped: each run of directory mappings goes to usvfs in one batch call,
  // which lists the folders of the next mods while the current one goes into the
  // tree; the tree and the priorities are the same as linking one by one. File
  // mappings are linked between the batches, in the list's order
  std::thread worker([&] {
    std::vector<std::wstring> sources;
    std::vector<std::wstring> destinations;
    std::vector<usvfsDirectoryLink> links;

    // usvfs calls this after each link of a batch, on this thread; returning
    // FALSE on Cancel stops the batch there, as the old loop stopped
    struct Progress
    {
      std::atomic<int>* value;
      std::atomic<int>* dirs;
      std::atomic<bool>* cancel;
    } progressData{&value, &dirs, &cancel};
    const usvfsLinkProgressCallback onDirectoryLinked = [](size_t, void* data) -> BOOL {
      auto& p = *static_cast<Progress*>(data);
      ++*p.dirs;
      ++*p.value;
      return *p.cancel ? FALSE : TRUE;
    };

    for (auto it = mapping.begin(); it != mapping.end() && !cancel;) {
      if (!it->isDirectory) {
        const std::wstring source      = it->source.toStdWString();
        const std::wstring destination = it->destination.toStdWString();
        usvfsVirtualLinkFile(source.c_str(), destination.c_str(), 0);
        ++files;
        ++value;
        ++it;
        continue;
      }

      // the run of directory mappings starting here; the strings are all made
      // before any pointer to them is taken
      auto end = it;
      while (end != mapping.end() && end->isDirectory) {
        ++end;
      }

      sources.clear();
      destinations.clear();
      links.clear();
      for (auto m = it; m != end; ++m) {
        sources.push_back(m->source.toStdWString());
        destinations.push_back(m->destination.toStdWString());
      }
      size_t i = 0;
      for (auto m = it; m != end; ++m, ++i) {
        links.push_back({sources[i].c_str(), destinations[i].c_str(),
                         (m->createTarget ? LINKFLAG_CREATETARGET : 0u) |
                             LINKFLAG_RECURSIVE});
      }

      if (linkDirectories != nullptr) {
        linkDirectories(links.data(), links.size(), nullptr, onDirectoryLinked,
                        &progressData);
      } else {
        for (const auto& link : links) {
          if (cancel) {
            break;
          }
          usvfsVirtualLinkDirectoryStatic(link.source, link.destination, link.flags);
          onDirectoryLinked(0, &progressData);
        }
      }
      it = end;
    }
    finished = true;
  });

  QEventLoop loop;
  QTimer poll;
  poll.setInterval(30);
  QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
    progress.setValue(value);
    if (progress.wasCanceled()) {
      cancel = true;
    }
    if (finished) {
      loop.quit();
    }
  });
  poll.start();
  loop.exec();
  worker.join();

  if (cancel) {
    usvfsClearVirtualMappings();
    throw UsvfsConnectorException("VFS mapping canceled by user");
  }

  const auto end  = std::chrono::high_resolution_clock::now();
  const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

  // MO2 Revamped: at info, so a slow start can be traced from a user's log
  log::info("VFS mappings updated, linked {} dirs and {} files in {}ms", dirs.load(), files.load(),
             time.count());
}

void UsvfsConnector::updateParams(MOBase::log::Levels logLevel,
                                  env::CoreDumpTypes coreDumpType,
                                  const QString& crashDumpsPath,
                                  std::chrono::seconds spawnDelay,
                                  QString executableBlacklist,
                                  const QStringList& skipFileSuffixes,
                                  const QStringList& skipDirectories)
{
  using namespace std::chrono;

  usvfsParameters* p = usvfsCreateParameters();

  usvfsSetDebugMode(p, FALSE);
  usvfsSetLogLevel(p, toUsvfsLogLevel(logLevel));
  usvfsSetCrashDumpType(p, toUsvfsCrashDumpsType(coreDumpType));
  usvfsSetCrashDumpPath(p, crashDumpsPath.toStdString().c_str());
  usvfsSetProcessDelay(p, duration_cast<milliseconds>(spawnDelay).count());

  usvfsUpdateParameters(p);
  usvfsFreeParameters(p);

  usvfsClearExecutableBlacklist();
  for (auto exec : executableBlacklist.split(";")) {
    // MO2 Revamped: skip empty entries, see the constructor
    exec = exec.trimmed();
    if (exec.isEmpty()) {
      continue;
    }
    std::wstring buf = exec.toStdWString();
    usvfsBlacklistExecutable(buf.data());
  }

  usvfsClearSkipFileSuffixes();
  for (auto& suffix : skipFileSuffixes) {
    if (suffix.isEmpty()) {
      continue;
    }
    std::wstring buf = suffix.toStdWString();
    usvfsAddSkipFileSuffix(buf.data());
  }

  usvfsClearSkipDirectories();
  for (auto& dir : skipDirectories) {
    std::wstring buf = dir.toStdWString();
    usvfsAddSkipDirectory(buf.data());
  }
}

void UsvfsConnector::updateForcedLibraries(
    const QList<MOBase::ExecutableForcedLoadSetting>& forcedLibraries)
{
  usvfsClearLibraryForceLoads();
  // usvfs puts each library at the front of its list and loads that list in
  // order (SharedParameters::addForcedLibrary uses push_front), so handing
  // them over from the last one makes them load in the order listed, as the
  // Executables dialog shows them
  for (auto it = forcedLibraries.crbegin(); it != forcedLibraries.crend(); ++it) {
    const auto& setting = *it;
    if (setting.enabled()) {
      usvfsForceLoadLibrary(setting.process().toStdWString().data(),
                            setting.library().toStdWString().data());
    }
  }
}

std::vector<HANDLE> getRunningUSVFSProcesses()
{
  std::vector<DWORD> pids;

  {
    size_t count  = 0;
    DWORD* buffer = nullptr;
    if (!::usvfsGetVFSProcessList2(&count, &buffer)) {
      log::error("failed to get usvfs process list");
      return {};
    }

    if (buffer) {
      pids.assign(buffer, buffer + count);
      std::free(buffer);
    }
  }

  const auto thisPid = GetCurrentProcessId();
  std::vector<HANDLE> v;

  const auto rights =
      PROCESS_QUERY_LIMITED_INFORMATION |     // exit code, image name, etc.
      SYNCHRONIZE |                           // wait functions
      PROCESS_SET_QUOTA | PROCESS_TERMINATE;  // add to job

  for (auto&& pid : pids) {
    if (pid == thisPid) {
      continue;  // obviously don't wait for MO process
    }

    HANDLE handle = ::OpenProcess(rights, FALSE, pid);

    // OpenProcess() returns null on failure, not INVALID_HANDLE_VALUE
    if (handle == nullptr) {
      const auto e = GetLastError();

      log::warn("failed to open usvfs process {}: {}", pid, formatSystemMessage(e));

      continue;
    }

    v.push_back(handle);
  }

  return v;
}
