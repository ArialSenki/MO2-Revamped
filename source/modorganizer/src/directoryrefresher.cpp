/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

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

#include "directoryrefresher.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"

#include "envfs.h"
#include "game_features.h"
#include "iplugingame.h"
#include "modinfo.h"
#include "modinfodialogfwd.h"
#include "organizercore.h"
#include "report.h"
#include "settings.h"
#include "shared/util.h"
#include "utility.h"

#include <gameplugins.h>

#include <QElapsedTimer>
#include <QApplication>
#include <QDir>
#include <QMetaObject>
#include <filesystem>
#include <map>
#include <QSet>
#include <QString>
#include <QThread>


#include <climits>

using namespace MOBase;
using namespace MOShared;

DirectoryRefresher::DirectoryRefresher(OrganizerCore* core, std::size_t threadCount)
    : m_Core(*core), m_threadCount(threadCount), m_lastFileCount(0)
{}

DirectoryEntry* DirectoryRefresher::stealDirectoryStructure()
{
  QMutexLocker locker(&m_RefreshLock);
  return m_Root.release();
}

void DirectoryRefresher::setMods(
    const std::vector<std::tuple<QString, QString, int>>& mods,
    const std::set<QString>& managedArchives)
{
  QMutexLocker locker(&m_RefreshLock);

  m_Mods.clear();
  for (auto mod = mods.begin(); mod != mods.end(); ++mod) {
    QString name      = std::get<0>(*mod);
    if (isReservedModEntry(name, std::get<1>(*mod))) {
      continue;
    }
    // MO2 Revamped: a mod renamed or removed since the list was made; its
    // UINT_MAX index gave Overwrite, whose files were then taken for it
    const unsigned int index = ModInfo::getIndex(name);
    if (index == UINT_MAX) {
      log::warn("refresh: the mod '{}' is no longer there, skipped", name);
      continue;
    }
    ModInfo::Ptr info = ModInfo::getByIndex(index);
    m_Mods.push_back(EntryInfo(name, std::get<1>(*mod), info->stealFiles(),
                               info->archives(), std::get<2>(*mod)));
  }

  m_EnabledArchives = managedArchives;

  // MO2 Revamped: a game whose plugin reads its own archives (Baldur's Gate
  // 3's paks); only with archive parsing, like Bethesda's BSAs
  m_GameArchives.clear();
  m_GameMoves.clear();
  if (Settings::instance().archiveParsing()) {
    std::vector<std::pair<QString, QString>> active;
    for (const auto& e : m_Mods) {
      if (e.stealFiles.isEmpty()) {
        active.emplace_back(e.modName, e.absolutePath);
      }
    }
    auto* game = qApp->property("managed_game").value<IPluginGame*>();
    auto* object =
        game == nullptr ? nullptr : static_cast<QObject*>(game);
    if (object != nullptr && !active.empty()) {
      const QVariant answer = GameArchives::query(object, active);
      m_GameArchives        = GameArchives::parse(answer);
      m_GameMoves           = GameArchives::parseMoves(answer);
    }
  }
}

void DirectoryRefresher::addGameArchivesToStructure(
    DirectoryEntry* directoryStructure, const std::vector<GameArchives::Archive>& archives)
{
  if (archives.empty()) {
    return;
  }
  std::map<QString, const EntryInfo*> byName;
  for (const auto& e : m_Mods) {
    byName.emplace(e.modName, &e);
  }
  DirectoryStats dummy;
  std::size_t count = 0;
  for (const auto& a : archives) {
    const auto found = byName.find(a.mod);
    if (found == byName.end()) {
      continue;
    }
    const EntryInfo& e = *found->second;
    const QString archivePath = QDir(e.absolutePath).filePath(a.name);
    FILETIME ft            = {};
    std::error_code ec;
    const auto lwt = std::filesystem::last_write_time(archivePath.toStdWString(), ec);
    if (!ec) {
      ft = ToFILETIME(lwt);
    }
    std::vector<std::wstring> files;
    files.reserve(static_cast<std::size_t>(a.files.size()));
    for (const auto& f : a.files) {
      files.push_back(f.toStdWString());
    }
    directoryStructure->addFromArchiveList(
        e.modName.toStdWString(), QDir::toNativeSeparators(e.absolutePath).toStdWString(),
        e.priority + 1, a.name.toStdWString(), a.order, files, ft, dummy);
    count += files.size();
  }
  log::debug("refresher: {} files from {} archives the game plugin read", count,
             archives.size());
}

void DirectoryRefresher::moveGameFolders(DirectoryEntry* directoryStructure,
                                         const std::vector<GameArchives::Move>& moves)
{
  if (moves.empty()) {
    return;
  }
  DirectoryStats dummy;
  std::size_t count = 0;
  for (const auto& m : moves) {
    count += directoryStructure->moveOriginFiles(
        m.mod.toStdWString(), QDir::toNativeSeparators(m.folder).toStdWString(),
        QDir::toNativeSeparators(m.to).toStdWString(), dummy);
  }
  log::debug("refresher: {} loose files moved by {} folder moves of the game plugin",
             count, moves.size());
}

bool DirectoryRefresher::isReservedModEntry(const QString& modName,
                                            const QString& modPath)
{
  if (!ModInfo::isReservedModName(modName)) {
    return false;
  }

  // the real Overwrite is the one entry that may have its name
  const auto overwrite = ModInfo::getOverwrite();
  if (overwrite != nullptr &&
      QDir::cleanPath(modPath).compare(QDir::cleanPath(overwrite->absolutePath()),
                                       Qt::CaseInsensitive) == 0) {
    return false;
  }

  // MO2 Revamped: a mod folder named "data", like a secondary data folder or
  // "Overwrite", shared that origin and its files counted as the game's; it is
  // left out of the file structure, and the user is told once per name
  static QSet<QString> told;
  log::warn("mod '{}' has a name Mod Organizer keeps for its own origins; its files "
            "are not used",
            modName);
  if (!told.contains(modName.toLower())) {
    told.insert(modName.toLower());
    const QString text = tr("The mod \"%1\" has a name Mod Organizer uses for the "
                            "game's own files or for Overwrite, so its files are not "
                            "used. Rename the mod to use them.")
                             .arg(modName);
    // on the main thread once it is free: the first refresh runs before the main
    // window listens to error(), so the message goes straight to a dialog
    QMetaObject::invokeMethod(
        qApp,
        [text] {
          reportError(text);
        },
        Qt::QueuedConnection);
  }
  return true;
}

void DirectoryRefresher::cleanStructure(DirectoryEntry* structure)
{
  static const wchar_t* files[] = {L"meta.ini", L"readme.txt"};
  for (int i = 0; i < sizeof(files) / sizeof(wchar_t*); ++i) {
    structure->removeFile(files[i]);
  }

  static const wchar_t* dirs[] = {L"fomod"};
  for (int i = 0; i < sizeof(dirs) / sizeof(wchar_t*); ++i) {
    structure->removeDir(std::wstring(dirs[i]));
  }
}

void DirectoryRefresher::reloadOrigin(DirectoryEntry* structure, int originID)
{
  FilesOrigin& origin = structure->getOriginByID(originID);
  origin.enable(false);

  DirectoryStats dummy;
  structure->addFromOrigin(origin.getName(), origin.getPath(), origin.getPriority(),
                           dummy);

  cleanStructure(structure);

  // files added to a structure in use go in front of the origins of lower
  // priority: the conflicts would list those as overwriting this one
  for (const FileEntryPtr& file : origin.getFiles()) {
    file->sortOrigins();
  }
}

void DirectoryRefresher::addModBSAToStructure(DirectoryEntry* root,
                                              const QString& modName, int priority,
                                              const QString& directory,
                                              const QStringList& archives)
{
  addModBSAToStructure(root, modName, priority, directory, archives,
                       m_EnabledArchives);
}

void DirectoryRefresher::addModBSAToStructure(DirectoryEntry* root,
                                              const QString& modName, int priority,
                                              const QString& directory,
                                              const QStringList& archives,
                                              const std::set<QString>& enabled)
{
  addModBSAToStructure(root, modName, priority, directory, archives,
                       archiveContext(enabled));
}

DirectoryRefresher::ArchiveContext
DirectoryRefresher::archiveContext(const std::set<QString>& enabled) const
{
  ArchiveContext context;

  auto gamePlugins = m_Core.gameFeatures().gameFeature<GamePlugins>();
  if (gamePlugins) {
    const QStringList loadOrder = gamePlugins->getLoadOrder();
    context.loadOrder.reserve(static_cast<std::size_t>(loadOrder.size()));
    for (auto&& s : loadOrder) {
      context.loadOrder.push_back(s.toStdWString());
    }
  }

  for (auto&& a : enabled) {
    context.enabledArchives.insert(a.toStdWString());
  }

  return context;
}

void DirectoryRefresher::addModBSAToStructure(DirectoryEntry* root,
                                              const QString& modName, int priority,
                                              const QString& directory,
                                              const QStringList& archives,
                                              const ArchiveContext& context)
{
  std::vector<std::wstring> archivesW;
  for (auto&& a : archives) {
    archivesW.push_back(a.toStdWString());
  }

  DirectoryStats dummy;

  root->addFromAllBSAs(modName.toStdWString(),
                       QDir::toNativeSeparators(directory).toStdWString(), priority,
                       archivesW, context.enabledArchives, context.loadOrder, dummy);
}

void DirectoryRefresher::stealModFilesIntoStructure(DirectoryEntry* directoryStructure,
                                                    const QString& modName,
                                                    int priority,
                                                    const QString& directory,
                                                    const QStringList& stealFiles)
{
  std::wstring directoryW = ToWString(QDir::toNativeSeparators(directory));

  // instead of adding all the files of the target directory, we just change the root of
  // the specified files to this mod
  DirectoryStats dummy;
  FilesOrigin& origin =
      directoryStructure->createOrigin(ToWString(modName), directoryW, priority, dummy);

  for (const QString& filename : stealFiles) {
    if (filename.isEmpty()) {
      log::warn("Trying to find file with no name");
      log::warn(" . modName: {}", modName);
      log::warn(" . directory: {}", directory);
      log::warn(" . priority: {}", priority);
      for (int i = 0; i < stealFiles.length(); ++i)
        log::warn(" . stealFiles[{}]: {}", i, stealFiles[i]);
      continue;
    }
    QFileInfo fileInfo(filename);
    FileEntryPtr file = directoryStructure->findFile(ToWString(fileInfo.fileName()));
    if (file.get() != nullptr) {
      if (file->getOrigin() == 0) {
        // replace data as the origin on this bsa
        file->removeOrigin(0);
      }
      origin.addFile(file->getIndex());
      file->addOrigin(origin.getID(), file->getFileTime(), L"", -1);
    } else {
      QString warnStr = fileInfo.absolutePath();
      if (warnStr.isEmpty())
        warnStr = filename;  // cov-exclude: a file name always has a folder in front
      log::warn("file not found: {}", warnStr);
    }
  }
}

void DirectoryRefresher::addModFilesToStructure(DirectoryEntry* directoryStructure,
                                                const QString& modName, int priority,
                                                const QString& directory,
                                                const QStringList& stealFiles)
{
  TimeThis tt("DirectoryRefresher::addModFilesToStructure()");

  std::wstring directoryW = ToWString(QDir::toNativeSeparators(directory));
  DirectoryStats dummy;

  if (stealFiles.length() > 0) {
    stealModFilesIntoStructure(directoryStructure, modName, priority, directory,
                               stealFiles);
  } else {
    directoryStructure->addFromOrigin(ToWString(modName), directoryW, priority, dummy);
  }
}

void DirectoryRefresher::addModToStructure(DirectoryEntry* directoryStructure,
                                           const QString& modName, int priority,
                                           const QString& directory,
                                           const QStringList& stealFiles,
                                           const QStringList& archives)
{
  TimeThis tt("DirectoryRefresher::addModToStructure()");

  DirectoryStats dummy;

  if (stealFiles.length() > 0) {
    stealModFilesIntoStructure(directoryStructure, modName, priority, directory,
                               stealFiles);
  } else {
    std::wstring directoryW = ToWString(QDir::toNativeSeparators(directory));
    directoryStructure->addFromOrigin(ToWString(modName), directoryW, priority, dummy);
  }

  if (Settings::instance().archiveParsing()) {
    addModBSAToStructure(directoryStructure, modName, priority, directory, archives);
  }
}

struct ModThread
{
  GameFeatures* gameFeatures;
  DirectoryRefreshProgress* progress = nullptr;
  DirectoryEntry* ds                 = nullptr;
  std::wstring modName;
  std::wstring path;
  int prio = -1;
  std::vector<std::wstring> archives;
  // MO2 Revamped: shared by all the mods, built once per refresh
  const std::set<std::wstring>* enabledArchives = nullptr;
  const std::vector<std::wstring>* loadOrder = nullptr;
  DirectoryStats* stats                      = nullptr;
  env::DirectoryWalker walker;

  std::condition_variable cv;
  std::mutex mutex;
  bool ready = false;

  void wakeup()
  {
    {
      std::scoped_lock lock(mutex);
      ready = true;
    }

    cv.notify_one();
  }

  void run()
  {
    std::unique_lock lock(mutex);
    cv.wait(lock, [&] {
      return ready;
    });

    SetThisThreadName(QString::fromStdWString(modName + L" refresher"));
    ds->addFromOrigin(walker, modName, path, prio, *stats);

    if (Settings::instance().archiveParsing()) {
      // from MO2 3ef0db4 (#2239): the load order is computed once by
      // addMultipleModsFilesToStructure()
      ds->addFromAllBSAs(modName, path, prio, archives, *enabledArchives, *loadOrder,
                         *stats);
    }

    if (progress) {
      progress->addDone();
    }

    SetThisThreadName(QString::fromStdWString(L"idle refresher"));
    ready = false;
  }
};

env::ThreadPool<ModThread> g_threads;

// MO2 Revamped: for the mods the main thread adds to the structure in use (a mod
// enabled while a refresh runs). Sharing the refresher's pool, its
// waitForAll() waited for the refresh's own mods too, freezing the window
env::ThreadPool<ModThread> g_mainThreads;

void DirectoryRefresher::updateProgress(const DirectoryRefreshProgress* p)
{
  // careful: called from multiple threads
  emit progress(p);
}

void DirectoryRefresher::addMultipleModsFilesToStructure(
    MOShared::DirectoryEntry* directoryStructure, const std::vector<EntryInfo>& entries,
    DirectoryRefreshProgress* progress)
{
  std::vector<DirectoryStats> stats(entries.size());

  if (progress) {
    progress->start(entries.size());
  }

  auto& threads =
      (QThread::currentThread() == thread()) ? g_threads : g_mainThreads;

  log::debug("refresher: using {} threads", m_threadCount);
  threads.setMax(m_threadCount);

  // from MO2 3ef0db4 (#2239): get the load order once instead of in every thread
  std::vector<std::wstring> loadOrder;
  if (Settings::instance().archiveParsing()) {
    auto gamePlugins = m_Core.gameFeatures().gameFeature<GamePlugins>();
    if (gamePlugins) {
      const QStringList lo = gamePlugins->getLoadOrder();
      loadOrder.reserve(lo.size());
      for (auto&& s : lo) {
        loadOrder.push_back(s.toStdWString());
      }
    }
  }

  // MO2 Revamped: the enabled archives once, not converted again for each mod
  std::set<std::wstring> enabledArchives;
  for (auto&& a : m_EnabledArchives) {
    enabledArchives.insert(a.toStdWString());
  }

  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto& e  = entries[i];
    const int prio = e.priority + 1;

    if constexpr (DirectoryStats::EnableInstrumentation) {
      stats[i].mod = entries[i].modName.toStdString();
    }

    try {
      if (e.stealFiles.length() > 0) {
        stealModFilesIntoStructure(directoryStructure, e.modName, prio, e.absolutePath,
                                   e.stealFiles);

        if (progress) {
          progress->addDone();
        }
      } else {
        auto& mt = threads.request();

        mt.gameFeatures = &m_Core.gameFeatures();
        mt.progress     = progress;
        mt.ds           = directoryStructure;
        mt.modName      = e.modName.toStdWString();
        mt.path         = QDir::toNativeSeparators(e.absolutePath).toStdWString();
        mt.prio         = prio;

        mt.archives.clear();
        for (auto&& a : e.archives) {
          mt.archives.push_back(a.toStdWString());
        }

        mt.enabledArchives = &enabledArchives;

        mt.loadOrder = &loadOrder;
        mt.stats     = &stats[i];

        mt.wakeup();
      }
      // cov-exclude-begin: only running out of memory throws here (the folders
      // are read on the pool's threads)
    } catch (const std::exception& ex) {
      emit error(tr("failed to read mod (%1): %2").arg(e.modName, ex.what()));
    }
    // cov-exclude-end
  }

  threads.waitForAll();
}

void DirectoryRefresher::refresh()
{
  SetThisThreadName("DirectoryRefresher");
  TimeThis tt("DirectoryRefresher::refresh()");
  QElapsedTimer stage;
  stage.start();
  auto* p = new DirectoryRefreshProgress(this);

  try {
    QMutexLocker locker(&m_RefreshLock);

    m_Root.reset(new DirectoryEntry(L"data", nullptr, 0));

    IPluginGame* game = qApp->property("managed_game").value<IPluginGame*>();

    std::wstring dataDirectory =
        QDir::toNativeSeparators(game->dataDirectory().absolutePath()).toStdWString();

    {
      DirectoryStats dummy;
      m_Root->addFromOrigin(L"data", dataDirectory, 0, dummy);
    }

    for (auto directory : game->secondaryDataDirectories().toStdMap()) {
      DirectoryStats dummy;
      m_Root->addFromOrigin(
          directory.first.toStdWString(),
          QDir::toNativeSeparators(directory.second.absolutePath()).toStdWString(), 0,
          dummy);
    }

    std::sort(m_Mods.begin(), m_Mods.end(), [](auto lhs, auto rhs) {
      return lhs.priority < rhs.priority;
    });

    const qint64 tData = stage.restart();
    addMultipleModsFilesToStructure(m_Root.get(), m_Mods, p);
    moveGameFolders(m_Root.get(), m_GameMoves);
    addGameArchivesToStructure(m_Root.get(), m_GameArchives);
    const qint64 tMods = stage.restart();

    m_Root->getFileRegister()->sortOrigins();
    const qint64 tSort = stage.restart();

    cleanStructure(m_Root.get());

    m_lastFileCount = m_Root->getFileRegister()->highestCount();
    log::debug("refresher saw {} files (game folders {} ms, mods {} ms, sorting origins "
               "{} ms, cleaning {} ms)",
               m_lastFileCount, tData, tMods, tSort, stage.elapsed());
  } catch (const std::exception& e) {
    // what was read is dropped: the plugin list built from a partial structure
    // would be saved without the mods' plugins. The core keeps the previous one
    log::error("the directory refresh failed: {}", e.what());
    {
      QMutexLocker locker(&m_RefreshLock);
      m_Root.reset();
    }
    emit error(tr("The list of files could not be read: %1").arg(e.what()));

    p->finish();
    emit progress(p);
    emit refreshFailed();
    return;
  }

  p->finish();

  emit progress(p);
  emit refreshed();
}
