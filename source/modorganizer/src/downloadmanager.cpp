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

#include "../../revamped/safeinput.h"
#include "downloadmanager.h"
#include "downloadlogic.h"
#include "downloadrules.h"
#include "downloadurl.h"

#include "bbcode.h"
#include "envfs.h"
#include "filesystemutilities.h"
#include "downloadhost.h"
#include "iplugingame.h"
#include "nxmurl.h"
#include "collectionmanifest.h"
#include "shared/util.h"
#include "testerevents.h"
#include "texteditor.h"
#include "utility.h"
#include <nxmurl.h>
#include <report.h>
#include <taskprogressmanager.h>
#include <utility.h>

#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDirIterator>
#include <QFileInfo>
#include <QHttp2Configuration>
#include <QPointer>
#include <QCryptographicHash>
#include <QProgressDialog>
#include <QMessageBox>
#include <QRegularExpression>
#include <QTextDocument>
#include <QTimer>
#include <atomic>
#include <thread>
#include <QUrlQuery>

#include <boost/bind/bind.hpp>
#include <regex>

using namespace MOBase;
using DownloadUrl::fileNameFromDisposition;
using DownloadUrl::withoutQuery;

// TODO limit number of downloads, also display download during nxm requests, store
// modid/fileid with downloads

static const char UNFINISHED[] = ".unfinished";

static int httpStatus(QNetworkReply* reply)
{
  return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

// Nexus' CDN answers an expired or foreign link with one of these
static bool isLinkRefused(int status)
{
  return DownloadRules::isLinkRefused(status);
}

// the games the plugins of OrganizerCore know, for DownloadLogic's matches
static DownloadLogic::GameLookup gameLookup(IDownloadHost* host)
{
  return [host](const QString& game) -> std::optional<DownloadLogic::GameNames> {
    MOBase::IPluginGame* gamePlugin = host->game(game);
    if (gamePlugin == nullptr) {
      return std::nullopt;
    }
    return DownloadLogic::GameNames{gamePlugin->gameShortName(), gamePlugin->gameNexusName(),
                                    gamePlugin->displayGameName()};
  };
}

unsigned int DownloadManager::DownloadInfo::s_NextDownloadID = 1U;
int DownloadManager::m_DirWatcherDisabler                    = 0;

DownloadManager::DownloadInfo*
DownloadManager::DownloadInfo::createNew(const ModRepositoryFileInfo* fileInfo,
                                         const QStringList& URLs)
{
  DownloadInfo* info = new DownloadInfo;
  info->m_DownloadID = s_NextDownloadID++;
  info->m_StartTime.start();
  info->m_PreResumeSize  = 0LL;
  info->m_Progress       = std::make_pair<int, QString>(0, "0.0 B/s ");
  info->m_ResumePos      = 0;
  info->m_FileInfo       = new ModRepositoryFileInfo(*fileInfo);
  info->m_Urls           = URLs;
  info->m_CurrentUrl     = 0;
  info->m_Tries          = AUTOMATIC_RETRIES;
  info->m_State          = STATE_STARTED;
  info->m_TaskProgressId = TaskProgressManager::instance().getId();
  info->m_Reply          = nullptr;

  return info;
}

DownloadManager::DownloadInfo* DownloadManager::DownloadInfo::createBlank()
{
  DownloadInfo* info = new DownloadInfo;
  info->m_DownloadID = s_NextDownloadID++;
  return info;
}

DownloadManager::DownloadInfo::MetaData
DownloadManager::DownloadInfo::readMeta(const QString& filePath)
{
  return DownloadLogic::readMeta(filePath);
}

DownloadManager::DownloadInfo*
DownloadManager::DownloadInfo::createFromMeta(const QString& filePath, bool showHidden,
                                              const QString outputDirectory,
                                              std::optional<uint64_t> fileSize,
                                              const MetaData* meta)
{
  QString metaFileName = filePath + ".meta";
  QFileInfo metaFileInfo(metaFileName);
  if (QDir::fromNativeSeparators(metaFileInfo.path())
          .compare(QDir::fromNativeSeparators(outputDirectory), Qt::CaseInsensitive) !=
      0)
    return nullptr;

  MetaData read;
  if (meta == nullptr) {
    read = readMeta(filePath);
    meta = &read;
  }

  // a hidden download isn't listed; created only past this point so it can't
  // leak, as it did on every refresh for each hidden download
  if (!showHidden && meta->removed) {
    return nullptr;
  }

  DownloadInfo* info = new DownloadInfo;
  info->m_Hidden     = meta->removed;

  QString fileName = QFileInfo(filePath).fileName();

  // MO2 Revamped: what the file is, from its name and the .meta (downloadrules.cpp)
  const DownloadRules::FileKind kind = DownloadRules::classifyFile(
      fileName, meta->paused, meta->uninstalled, meta->installed);
  info->m_FileName       = kind.name;
  info->m_NameIsFallback = kind.nameIsFallback;
  info->m_State          = DownloadLogic::stateForKind(kind.kind);

  info->m_DownloadID = s_NextDownloadID++;
  info->m_Output.setFileName(filePath);
  info->m_TotalSize      = fileSize ? *fileSize : QFileInfo(filePath).size();
  info->m_PreResumeSize  = info->m_TotalSize;
  info->m_CurrentUrl     = 0;
  info->m_Urls           = meta->url.split(";");
  info->m_Tries          = 0;
  info->m_TaskProgressId = TaskProgressManager::instance().getId();
  info->m_Created        = meta->created;
  info->m_FileInfo = new ModRepositoryFileInfo(meta->gameName, meta->modID, meta->fileID);
  info->m_FileInfo->name = DownloadRules::metaName(meta->name);
  info->m_FileInfo->modName     = meta->modName;
  info->m_FileInfo->gameName    = meta->gameName;
  info->m_FileInfo->modID       = meta->modID;
  info->m_FileInfo->fileID      = meta->fileID;
  info->m_FileInfo->description = meta->description;
  info->m_FileInfo->version.parse(meta->version);
  info->m_FileInfo->newestVersion.parse(meta->newestVersion);
  info->m_FileInfo->categoryID   = meta->category;
  info->m_FileInfo->fileCategory = meta->fileCategory;
  info->m_FileInfo->repository   = meta->repository;
  info->m_FileInfo->userData     = meta->userData;
  info->m_SourceList             = meta->sourceList;
  info->m_Reply                  = nullptr;

  return info;
}

ScopedDisableDirWatcher::ScopedDisableDirWatcher(DownloadManager* downloadManager)
{
  m_downloadManager = downloadManager;
  m_downloadManager->startDisableDirWatcher();
  log::debug("Scoped Disable DirWatcher: Started");
}

ScopedDisableDirWatcher::~ScopedDisableDirWatcher()
{
  m_downloadManager->endDisableDirWatcher();
  m_downloadManager = nullptr;
  log::debug("Scoped Disable DirWatcher: Stopped");
}

void DownloadManager::startDisableDirWatcher()
{
  DownloadManager::m_DirWatcherDisabler++;
}

void DownloadManager::endDisableDirWatcher()
{
  if (DownloadManager::m_DirWatcherDisabler > 0) {
    if (DownloadManager::m_DirWatcherDisabler == 1)
      QCoreApplication::processEvents();
    DownloadManager::m_DirWatcherDisabler--;
  } else {
    DownloadManager::m_DirWatcherDisabler = 0;
  }
}

void DownloadManager::DownloadInfo::setName(QString newName, bool renameFile)
{
  // MO2 Revamped: the .meta is next to the file as it is named now (X.unfinished.meta
  // while it downloads, also when it is renamed on finishing), not the new name
  const QString oldMetaPath =
      m_Output.fileName().isEmpty() ? QString() : m_Output.fileName() + ".meta";
  const QString oldFileName = m_FileName;
  m_FileName = QFileInfo(newName).fileName();
  // MO2 Revamped: every state before the download is complete (pausing, as
  // during the "Download again?" question, too): the file is still .unfinished
  newName = DownloadLogic::renameTarget(newName, m_State);
  if (renameFile) {
    if ((newName != m_Output.fileName()) && !m_Output.rename(newName)) {
      reportError(tr("failed to rename \"%1\" to \"%2\"")
                      .arg(m_Output.fileName())
                      .arg(newName));
      // MO2 Revamped: the name it still has, so the row doesn't point at
      // another file
      m_FileName = oldFileName;
      return;
    }

    DownloadLogic::renameMetaFile(oldMetaPath, newName);
  }
  if (!m_Output.isOpen()) {
    // can't set file name if it's open
    m_Output.setFileName(newName);
  }
}

bool DownloadManager::DownloadInfo::isPausedState()
{
  return m_State == STATE_PAUSED || m_State == STATE_ERROR;
}

QString DownloadManager::DownloadInfo::currentURL()
{
  return m_Urls[m_CurrentUrl];
}

DownloadManager::DownloadManager(IDownloadHost* host, QObject* parent)
    : m_Host(host), m_DirWatcher(), m_ShowHidden(false), m_ParentWidget(nullptr)
{
  connect(&m_DirWatcher, SIGNAL(directoryChanged(QString)), this,
          SLOT(directoryChanged(QString)));
  m_TimeoutTimer.setSingleShot(false);
  connect(&m_TimeoutTimer, &QTimer::timeout, this, [this] {
    checkStalledDownloads();
  });
  m_TimeoutTimer.start(5 * 1000);
}

DownloadManager::~DownloadManager()
{
  for (QVector<DownloadInfo*>::iterator iter = m_ActiveDownloads.begin();
       iter != m_ActiveDownloads.end(); ++iter) {
    delete *iter;
  }
  m_ActiveDownloads.clear();
}

void DownloadManager::setParentWidget(QWidget* w)
{
  m_ParentWidget = w;
}

bool DownloadManager::downloadsInProgress()
{
  for (QVector<DownloadInfo*>::iterator iter = m_ActiveDownloads.begin();
       iter != m_ActiveDownloads.end(); ++iter) {
    if ((*iter)->m_State < STATE_READY) {
      return true;
    }
  }
  return false;
}

bool DownloadManager::downloadsInProgressNoPause()
{
  for (QVector<DownloadInfo*>::iterator iter = m_ActiveDownloads.begin();
       iter != m_ActiveDownloads.end(); ++iter) {
    if ((*iter)->m_State < STATE_READY && (*iter)->m_State != STATE_PAUSED) {
      return true;
    }
  }
  return false;
}

void DownloadManager::pauseAll()
{

  // first loop: pause all downloads
  for (int i = 0; i < m_ActiveDownloads.count(); ++i) {
    if (m_ActiveDownloads[i]->m_State < STATE_READY) {
      pauseDownload(i);
    }
  }

  ::Sleep(100);

  bool done       = false;
  QTime startTime = QTime::currentTime();
  // further loops: busy waiting for all downloads to complete. This could be neater...
  while (!done && (startTime.secsTo(QTime::currentTime()) < 5)) {
    QCoreApplication::processEvents();
    done = true;
    foreach (DownloadInfo* info, m_ActiveDownloads) {
      if (DownloadLogic::isFetching(info->m_State)) {
        done = false;
        break;
      }
    }
    if (!done) {
      ::Sleep(100);
    }
  }
}

void DownloadManager::setOutputDirectory(const QString& outputDirectory,
                                         const bool refresh)
{
  QStringList directories = m_DirWatcher.directories();
  if (directories.length() != 0) {
    m_DirWatcher.removePaths(directories);
  }
  m_OutputDirectory = QDir::fromNativeSeparators(outputDirectory);
  if (refresh) {
    refreshList();
  }
  m_DirWatcher.addPath(m_OutputDirectory);
}

void DownloadManager::setShowHidden(bool showHidden)
{
  m_ShowHidden = showHidden;
  refreshList();
}

void DownloadManager::setPluginContainer(PluginContainer* pluginContainer)
{
  m_Host->setPluginContainer(pluginContainer);
}

void DownloadManager::refreshList()
{
  TimeThis tt("DownloadManager::refreshList()");

  try {
    // avoid triggering other refreshes
    ScopedDisableDirWatcher scopedDirWatcher(this);

    int downloadsBefore = m_ActiveDownloads.size();

    // remove finished downloads
    for (QVector<DownloadInfo*>::iterator iter = m_ActiveDownloads.begin();
         iter != m_ActiveDownloads.end();) {
      if (((*iter)->m_State == STATE_READY) || ((*iter)->m_State == STATE_INSTALLED) ||
          ((*iter)->m_State == STATE_UNINSTALLED)) {
        delete *iter;
        iter = m_ActiveDownloads.erase(iter);
      } else {
        ++iter;
      }
    }

    const QStringList supportedExtensions = m_Host->supportedExtensions();
    std::vector<std::wstring> nameFilters = DownloadLogic::nameFilters(supportedExtensions);

    // find orphaned meta files and delete them (sounds cruel but it's better for
    // everyone)
    const QStringList orphans =
        DownloadLogic::orphanedMetaFiles(QDir::fromNativeSeparators(m_OutputDirectory));
    if (orphans.size() > 0) {
      // straight away, not to the Recycle Bin: a .meta without its archive is
      // of no use, and each cancelled download used to leave one there
      log::debug("{} orphaned meta files will be deleted", orphans.size());
      for (const QString& orphan : orphans) {
        if (!QFile::remove(orphan)) {
          log::warn("failed to delete the orphaned meta file {}", orphan);
        }
      }
    }

    std::set<std::wstring> seen;

    struct Context
    {
      DownloadManager& self;
      std::set<std::wstring>& seen;
      std::vector<std::wstring>& extensions;
      // the archives to list, with their sizes
      std::vector<std::pair<QString, uint64_t>> found;
    };

    Context cx = {*this, seen, nameFilters, {}};

    for (auto&& d : m_ActiveDownloads) {
      // During "Download again?" the old archive still belongs to its own
      // row. The proposed download owns only the unfinished file.
      if (!d->m_AwaitingDuplicateChoice) {
        cx.seen.insert(d->m_FileName.toLower().toStdWString());
      }
      cx.seen.insert(
          QFileInfo(d->m_Output.fileName()).fileName().toLower().toStdWString());
    }

    env::forEachEntry(
        QDir::toNativeSeparators(m_OutputDirectory).toStdWString(), &cx, nullptr,
        nullptr, [](void* data, std::wstring_view f, FILETIME, uint64_t size) {
          auto& cx = *static_cast<Context*>(data);

          std::wstring lc = MOShared::ToLowerCopy(f);

          bool interestingExt = false;
          for (auto&& ext : cx.extensions) {
            if (lc.ends_with(ext)) {
              interestingExt = true;
              break;
            }
          }

          if (!interestingExt) {
            return;
          }

          if (cx.seen.contains(lc)) {
            return;
          }

          cx.found.push_back(
              {QDir::fromNativeSeparators(cx.self.m_OutputDirectory) + "/" +
                   QString::fromWCharArray(f.data(), f.size()),
               size});
          cx.seen.insert(std::move(lc));
        });

    // MO2 Revamped: the .meta files are read on several threads (thousands of
    // them for a big list, each its own small file), then the downloads are
    // made here, in the order the folder listed them
    std::vector<DownloadInfo::MetaData> metas(cx.found.size());
    {
      std::atomic<std::size_t> next{0};
      const auto work = [&] {
        for (std::size_t i = next++; i < cx.found.size(); i = next++) {
          metas[i] = DownloadInfo::readMeta(cx.found[i].first);
        }
      };
      // a few threads are enough: each file is small, the time is in opening
      // it (and in what scans it on the way)
      const std::size_t threads = std::min<std::size_t>(
          {8, std::max(1u, std::thread::hardware_concurrency()), cx.found.size() / 64});
      std::vector<std::thread> pool;
      for (std::size_t t = 1; t < threads; ++t) {
        pool.emplace_back(work);
      }
      work();
      for (auto& thread : pool) {
        thread.join();
      }
    }

    for (std::size_t i = 0; i < cx.found.size(); ++i) {
      DownloadInfo* info = DownloadInfo::createFromMeta(
          cx.found[i].first, m_ShowHidden, m_OutputDirectory, cx.found[i].second,
          &metas[i]);
      if (info != nullptr) {
        m_ActiveDownloads.push_front(info);
      }
    }

    // MO2 Revamped: the read-only sources, after the downloads folder: an
    // archive that is in both is listed once, from the downloads folder
    if (!m_ReadOnlySources.empty()) {
      // a paused download here (foo.7z.unfinished) is that archive too: the
      // source's foo.7z would be a second download of the same name
      std::set<std::wstring> listed = DownloadLogic::namesWithoutUnfinished(cx.seen);
      addReadOnlySources(listed, nameFilters);
    }

    log::debug("saw {} downloads", m_ActiveDownloads.size());

    emit update(-1);

  } catch (const std::bad_alloc&) {
    reportError(tr("Memory allocation error (in refreshing directory)."));
  }
}

void DownloadManager::setReadOnlySources(std::vector<std::pair<QString, QString>> sources)
{
  for (auto& source : sources) {
    source.first = QDir::fromNativeSeparators(source.first);
  }
  m_ReadOnlySources = std::move(sources);
}

bool DownloadManager::isReadOnly(int index) const
{
  return index >= 0 && index < m_ActiveDownloads.size() &&
         m_ActiveDownloads.at(index)->m_ReadOnly;
}

void DownloadManager::addReadOnlySources(std::set<std::wstring>& seen,
                                         const std::vector<std::wstring>& extensions)
{
  QElapsedTimer timer;
  timer.start();

  // the archives the mods were installed from show as installed, with the
  // mod's name (Nolvus records the full path in each mod's meta.ini)
  const QHash<QString, QString> installedBy = m_Host->installedArchives();

  const QString gameName =
      m_ManagedGame != nullptr ? m_ManagedGame->gameShortName() : QString();
  struct Found
  {
    QString path;
    uint64_t size;
    FILETIME time;
  };
  struct Walk
  {
    std::wstring root;
    std::vector<std::wstring> folders;
    const std::vector<std::wstring>* extensions;
    std::wstring unfinished;
    std::vector<Found> files;
  };

  std::size_t added = 0;
  for (const auto& [folder, group] : m_ReadOnlySources) {
    Walk walk;
    walk.root       = QDir::toNativeSeparators(folder).toStdWString();
    walk.extensions = &extensions;
    walk.unfinished = QString(UNFINISHED).toStdWString();

    env::forEachEntry(
        walk.root, &walk,
        [](void* data, std::wstring_view name) {
          static_cast<Walk*>(data)->folders.emplace_back(name);
        },
        [](void* data, std::wstring_view) {
          static_cast<Walk*>(data)->folders.pop_back();
        },
        [](void* data, std::wstring_view f, FILETIME ft, uint64_t size) {
          auto& walk            = *static_cast<Walk*>(data);
          const std::wstring lc = MOShared::ToLowerCopy(f);
          if (lc.ends_with(walk.unfinished)) {
            return;
          }
          const bool interesting =
              std::any_of(walk.extensions->begin(), walk.extensions->end(),
                          [&](const std::wstring& ext) {
                            return lc.ends_with(ext);
                          });
          if (!interesting) {
            return;
          }
          std::wstring path = walk.root;
          for (const auto& part : walk.folders) {
            path += L'\\';
            path += part;
          }
          path += L'\\';
          path.append(f);
          walk.files.push_back(
              {QDir::fromNativeSeparators(QString::fromStdWString(path)), size, ft});
        });

    for (const auto& file : walk.files) {
      const QString fileName = QFileInfo(file.path).fileName();
      std::wstring lc        = fileName.toLower().toStdWString();
      if (seen.contains(lc)) {
        continue;
      }
      seen.insert(std::move(lc));

      DownloadInfo* info = DownloadInfo::createBlank();
      info->m_ReadOnly   = true;
      info->m_Hidden     = false;
      info->m_FileName   = fileName;

      const auto installed = installedBy.constFind(file.path.toCaseFolded());
      const bool isInstalled = installed != installedBy.constEnd();
      info->m_State          = isInstalled ? STATE_INSTALLED : STATE_READY;

      info->m_Output.setFileName(file.path);
      info->m_TotalSize      = static_cast<qint64>(file.size);
      info->m_PreResumeSize  = info->m_TotalSize;
      info->m_CurrentUrl     = 0;
      info->m_Tries          = 0;
      info->m_TaskProgressId = TaskProgressManager::instance().getId();

      info->m_Created = DownloadLogic::fromFileTime(file.time);

      const QString base     = QFileInfo(fileName).completeBaseName();
      const auto match       = DownloadLogic::parseNexusName(base);
      const int modID        = match.modID;
      info->m_FileInfo       = new ModRepositoryFileInfo(gameName, modID, 0);
      info->m_FileInfo->name = match.name;
      info->m_FileInfo->modName =
          isInstalled ? installed.value() : info->m_FileInfo->name;
      info->m_FileInfo->gameName = gameName;
      info->m_FileInfo->modID    = modID;
      if (match.matched) {
        info->m_FileInfo->version.parse(match.version);
      }
      info->m_FileInfo->repository = QStringLiteral("Nexus");
      info->m_SourceList           = group;
      info->m_Reply                = nullptr;

      m_ActiveDownloads.push_back(info);
      ++added;
    }
  }

  log::debug("read-only sources: {} archives listed in {} ms", added, timer.elapsed());
}

bool DownloadManager::addDownload(const QStringList& URLs, QString gameName, int modID,
                                  int fileID, const ModRepositoryFileInfo* fileInfo,
                                  unsigned int* createdID)
{
  // MO2 Revamped: first() of an empty list (a plugin's empty list, or an nxm
  // answer whose links were all dropped as not https) read past the end
  if (URLs.isEmpty()) {
    log::warn("download not started: no link");
    return false;
  }

  // the name from the link, or from its response-content-disposition
  const QString fileName = DownloadUrl::fileNameFromUrl(URLs.first());

  // MO2 Revamped: UTF-8, as the link is; the local code page broke non-ASCII names
  QUrl preferredUrl = QUrl::fromEncoded(URLs.first().toUtf8());
  log::debug("selected download url: {}", Revamped::safeLog(preferredUrl.toString()));
  QNetworkRequest request = DownloadLogic::downloadRequest(
      preferredUrl, m_Host->userAgent());
  return addDownloadReply(m_Host->get(request), URLs, fileName,
                          gameName, modID, fileID, fileInfo, createdID);
}

bool DownloadManager::addDownload(QNetworkReply* reply, const QStringList& URLs,
                                  const QString& fileName, QString gameName, int modID,
                                  int fileID, const ModRepositoryFileInfo* fileInfo)
{
  return addDownloadReply(reply, URLs, fileName, gameName, modID, fileID, fileInfo, nullptr);
}

bool DownloadManager::addDownloadReply(QNetworkReply* reply, const QStringList& URLs,
                                       const QString& fileName, QString gameName, int modID,
                                       int fileID, const ModRepositoryFileInfo* fileInfo,
                                       unsigned int* createdID)
{
  // download invoked from an already open network reply (i.e. download link in the
  // browser)
  DownloadInfo* newDownload = DownloadInfo::createNew(fileInfo, URLs);
  if (createdID) {
    *createdID = newDownload->m_DownloadID;
  }

  QString baseName = fileName;
  if (!fileInfo->fileName.isEmpty()) {
    baseName = fileInfo->fileName;
  } else {
    QString dispoName = getFileNameFromNetworkReply(reply);

    if (!dispoName.isEmpty()) {
      baseName = dispoName;
    }
  }

  // baseName could be a URL at this point so strip out the URL query
  // MO2 Revamped: and "unknown" when no name is left (https://h/download/?id=5
  // made an empty name: the file was ".unfinished"); the server's
  // Content-Disposition still names it (metaDataChanged())
  bool nameIsFallback = false;
  baseName            = DownloadUrl::downloadBaseName(baseName, &nameIsFallback);
  newDownload->m_NameIsFallback = nameIsFallback;

  // MO2 Revamped: a name in use by another download in progress gets a new one
  // right away (it would empty that one's .unfinished file); a finished file of
  // that name is asked about in startDownload()
  startDisableDirWatcher();
  newDownload->setName(
      getDownloadFileName(baseName,
                          isDownloadNameTaken(MOBase::sanitizeFileName(baseName), true)),
      false);
  m_StartingNames.insert(newDownload->m_FileName.toLower());
  endDisableDirWatcher();

  //  emit update(-1);
  return startDownload(reply, newDownload, false);
}

void DownloadManager::removePending(QString gameName, int modID, int fileID)
{
  QStringList games(m_ManagedGame->validShortNames());
  games += m_ManagedGame->gameShortName();
  const QString gameShortName =
      DownloadLogic::matchGameByNexusName(gameName, games, gameLookup(m_Host), false)
          .value_or(gameName);
  emit aboutToUpdate();
  const int pendingAt =
      DownloadLogic::findPending(m_PendingDownloads, gameShortName, modID, fileID);
  if (pendingAt >= 0) {
    m_PendingDownloads.removeAt(pendingAt);
  }
  emit update(-1);
}

bool DownloadManager::isPending(QString gameName, int modID, int fileID) const
{
  // the game as removePending() finds it: the Nexus name or the short one
  QStringList games(m_ManagedGame->validShortNames());
  games += m_ManagedGame->gameShortName();
  const QString gameShortName =
      DownloadLogic::matchGameByNexusName(gameName, games, gameLookup(m_Host), false)
          .value_or(gameName);
  return DownloadLogic::findPending(m_PendingDownloads, gameShortName, modID, fileID) >= 0;
}

void DownloadManager::removePendingDownload(const std::tuple<QString, int, int>& pending)
{
  removePending(std::get<0>(pending), std::get<1>(pending), std::get<2>(pending));
}

bool DownloadManager::startDownload(QNetworkReply* reply, DownloadInfo* newDownload,
                                    bool resume)
{
  reply->setReadBufferSize(
      1024 * 1024);  // don't read more than 1MB at once to avoid memory troubles
  if (resume && newDownload->m_Reply != nullptr) {
    // A resume can take over before the previous reply finishes aborting.
    m_DownloadBudget.release(newDownload->m_Reply);
  }
  newDownload->m_Reply = reply;
  setState(newDownload, STATE_DOWNLOADING);
  if (newDownload->m_Urls.count() == 0) {
    newDownload->m_Urls = QStringList(reply->url().toString());
  }

  QIODevice::OpenMode mode = QIODevice::WriteOnly;
  if (resume) {
    mode |= QIODevice::Append;
  }

  newDownload->m_StartTime.start();
  // the clock starts again on a resume or a retry: so does the progress shown
  newDownload->m_ProgressShownAt = -1000;
  newDownload->m_LastDataAt      = 0;
  newDownload->m_Stalled         = false;
  createMetaFile(newDownload);

  connect(reply, &QObject::destroyed, this,
          [this, reply] { m_DownloadBudget.release(reply); });
  const bool permitted = m_DownloadBudget.begin(newDownload->m_Output, reply, resume);
  if (!permitted || !newDownload->m_Output.open(mode)) {
    m_DownloadBudget.release(reply);
    // MO2 Revamped: the reply stops and the download goes (or, resumed, pauses
    // again) instead of running on with nowhere to write
    const QString error = !permitted ? tr("Download stopped. Check the maximum file size and free disk space.") : tr("failed to download %1: could not open output file: %2")
                              .arg(Revamped::safeLog(reply->url().toString()))
                              .arg(QDir::toNativeSeparators(
                                  newDownload->m_Output.fileName()));
    if (resume) {
      reply->abort();
      setState(newDownload, STATE_PAUSED);
      if (newDownload->m_Reply == reply) {
        newDownload->m_Reply = nullptr;
      }
      reply->deleteLater();
      emit update(indexByInfo(newDownload));
    } else {
      reply->abort();
      reply->deleteLater();
      // the .meta written above is this download's only while no file has the name
      if (!permitted || !newDownload->m_Output.exists()) {
        QFile::remove(newDownload->m_Output.fileName() + ".meta");
      }
      removePending(newDownload->m_FileInfo->gameName, newDownload->m_FileInfo->modID,
                    newDownload->m_FileInfo->fileID);
      TaskProgressManager::instance().forgetMe(newDownload->m_TaskProgressId);
      m_StartingNames.remove(newDownload->m_FileName.toLower());
      delete newDownload;
    }
    reportError(error);
    return false;
  }

  connect(newDownload->m_Reply, SIGNAL(downloadProgress(qint64, qint64)), this,
          SLOT(downloadProgress(qint64, qint64)));
  connect(newDownload->m_Reply, SIGNAL(errorOccurred(QNetworkReply::NetworkError)),
          this, SLOT(downloadError(QNetworkReply::NetworkError)));
  connect(newDownload->m_Reply, SIGNAL(readyRead()), this, SLOT(downloadReadyRead()));
  connect(newDownload->m_Reply, SIGNAL(metaDataChanged()), this,
          SLOT(metaDataChanged()));

  // MO2 Revamped: writing the .meta above runs events (see endDisableDirWatcher()),
  // as does naming the file in addDownload(): a fast server's data (a small file's,
  // all of it) arrived then, before readyRead() and downloadProgress() were
  // connected. It stayed in the reply and the download finished with an empty
  // file ("Unknown error (0)", then a retry), or, with the reply's buffer full,
  // stalled for good. It is written now.
  if (reply->bytesAvailable() > 0) {
    newDownload->m_HasData = true;
    writeData(newDownload);
  }

  if (!resume) {
    newDownload->m_PreResumeSize = newDownload->m_Output.size();
    removePending(newDownload->m_FileInfo->gameName, newDownload->m_FileInfo->modID,
                  newDownload->m_FileInfo->fileID);

    emit aboutToUpdate();
    m_ActiveDownloads.append(newDownload);
    m_StartingNames.remove(newDownload->m_FileName.toLower());

    // Callbacks and the modal question can change the list or remove this row.
    const unsigned int downloadID = newDownload->m_DownloadID;
    emit update(-1);
    emit downloadAdded();

    newDownload = downloadInfoByID(downloadID);
    if (!newDownload) {
      return true;
    }
    if (QFile::exists(m_OutputDirectory + "/" + newDownload->m_FileName)) {
      newDownload->m_AwaitingDuplicateChoice = true;
      setState(newDownload, STATE_PAUSING);
      QCoreApplication::processEvents();
      newDownload = downloadInfoByID(downloadID);
      if (!newDownload) {
        return true;
      }
      const auto answer = QMessageBox::question(
              m_ParentWidget, tr("Download again?"),
              tr("A file with the same name \"%1\" has already been downloaded. "
                 "Do you want to download it again? The new file will receive a "
                 "different name.")
                  .arg(newDownload->m_FileName),
              QMessageBox::Yes | QMessageBox::No);
      newDownload = downloadInfoByID(downloadID);
      if (!newDownload) {
        return true;
      }
      newDownload->m_AwaitingDuplicateChoice = false;
      if (answer == QMessageBox::No) {
        // MO2 Revamped: canceled right away, which aborts a running reply; as
        // "canceling" it went on until its next progress, or forever when the
        // server stalled. Finished below (the row, .unfinished and .meta go)
        setState(newDownload, STATE_CANCELED);
      } else {
        startDisableDirWatcher();
        newDownload->setName(getDownloadFileName(newDownload->m_FileName, true), true);
        endDisableDirWatcher();
        if (newDownload->m_State == STATE_PAUSED) {
          // MO2 Revamped: paused during the question, its reply was aborted (and
          // finished() not connected yet): kept, resumeDownloadInt() took it for
          // a finished download and the cut-off bytes became the archive
          if (newDownload->m_Reply == reply) {
            newDownload->m_Reply = nullptr;
          }
          reply->deleteLater();
          resumeDownload(indexByInfo(newDownload));
        } else if (!newDownload->m_Output.isOpen() &&
                   !newDownload->m_Output.open(QIODevice::WriteOnly |
                                               QIODevice::Append)) {
          // MO2 Revamped: renaming closed the file, as in metaDataChanged()
          reportError(tr("failed to re-open %1").arg(newDownload->m_FileName));
          setState(newDownload, STATE_CANCELING);
        } else {
          setState(newDownload, STATE_DOWNLOADING);
        }
      }
    }

    // MO2 Revamped: in both branches; without it a download that was asked
    // about never finished, and one the user said No to stayed listed with its
    // .unfinished file
    connect(reply, SIGNAL(finished()), this, SLOT(replyFinished()));

    QCoreApplication::processEvents();

    newDownload = downloadInfoByID(downloadID);
    if (newDownload == nullptr) {
      return true;
    }

    // a reply that finished before finished() was connected (during the question
    // or the events above) is finished here; one finished since has no reply left
    if (newDownload->m_Reply == reply && reply->isFinished() &&
        newDownload->m_State != STATE_READY &&
        newDownload->m_State != STATE_FETCHINGMODINFO) {
      int index = indexByInfo(newDownload);
      if (index >= 0) {
        downloadFinished(index);
      }
      return true;
    }
  } else {
    connect(newDownload->m_Reply, SIGNAL(finished()), this, SLOT(replyFinished()));
    // MO2 Revamped: a resume that finished during the events above sends no
    // finished() any more: it stayed "downloading" for good
    if (reply->isFinished()) {
      const unsigned int downloadID = newDownload->m_DownloadID;
      QMetaObject::invokeMethod(
          this,
          [this, downloadID, reply] {
            DownloadInfo* info = downloadInfoByID(downloadID);
            if (info != nullptr && info->m_Reply == reply) {
              downloadFinished(indexByInfo(info));
            }
          },
          Qt::QueuedConnection);
    }
  }
  return true;
}

void DownloadManager::addNXMDownload(const QString& url, bool announce)
{
  // MO2 Revamped: Tester mode: a Mod Manager Download link arrived (the link
  // itself holds the key: only its kind is noted)
  TesterEvents::record(Collections::isCollectionNxmLink(url)
                           ? QStringLiteral("collection.open")
                           : QStringLiteral("download.nxm_link"),
                       TesterEvents::Result::Ok, QStringLiteral("link received"));

  // MO2 Revamped: a collection link opens the collection window
  if (Collections::isCollectionNxmLink(url)) {
    m_Host->requestCollection(url);
    return;
  }

  NXMUrl nxmInfo(url);

  QStringList validGames;
  validGames.append(m_ManagedGame->gameShortName());
  validGames.append(m_ManagedGame->validShortNames());
  const std::optional<QString> foundGame =
      DownloadLogic::matchLinkGame(nxmInfo.game(), validGames, gameLookup(m_Host));
  log::debug("add nxm download: {}", Revamped::safeLog(url));
  if (!foundGame) {
    log::debug("download requested for wrong game (game: {}, url: {})",
               m_ManagedGame->gameShortName(), nxmInfo.game());
    // MO2 Revamped: the games by the names people know them by; the link's
    // game from its plugin when there is one
    std::vector<DownloadLogic::GameNames> plugins;
    for (MOBase::IPluginGame* game : m_Host->allGames()) {
      if (game != nullptr) {
        plugins.push_back(
            {game->gameShortName(), game->gameNexusName(), game->displayGameName()});
      }
    }
    const QString linkGame = DownloadLogic::linkGameDisplayName(nxmInfo.game(), plugins);
    QMessageBox::information(
        m_ParentWidget, tr("Wrong game"),
        tr("This link is for a %1 mod, but this instance manages %2. Open it from an "
           "instance for %1.")
            .arg(linkGame)
            .arg(m_ManagedGame->displayGameName()),
        QMessageBox::Ok);
    return;
  }

  // MO2 Revamped: the game counts too (a comma operator dropped it)
  if (DownloadLogic::findPending(m_PendingDownloads, *foundGame, nxmInfo.modId(),
                                 nxmInfo.fileId()) >= 0) {
    const auto infoStr = DownloadLogic::alreadyQueuedText(nxmInfo.modId(), nxmInfo.fileId());

    log::debug("download requested is already queued (mod: {}, file: {})", nxmInfo.modId(),
               nxmInfo.fileId());

    QMessageBox::information(m_ParentWidget, tr("Already queued"), infoStr, QMessageBox::Ok);
    return;
  }

  for (DownloadInfo* download : m_ActiveDownloads) {
    // Mod and file IDs are scoped to a game, just like pending links.
    if (download->m_FileInfo->modID == nxmInfo.modId() &&
        download->m_FileInfo->fileID == nxmInfo.fileId() &&
        (download->m_FileInfo->gameName.compare(*foundGame, Qt::CaseInsensitive) == 0 ||
         download->m_FileInfo->gameName.compare(nxmInfo.game(), Qt::CaseInsensitive) == 0)) {
      // MO2 Revamped: a paused one goes on: the new link's download urls resume
      // it (see nxmDownloadURLsAvailable()), as its old ones may have expired
      if (download->m_State == STATE_DOWNLOADING || download->m_State == STATE_STARTED) {
        const auto texts =
            DownloadLogic::alreadyStartedTexts(*download->m_FileInfo, download->m_FileName);

        log::debug("{}", texts.first);
        QMessageBox::information(m_ParentWidget, tr("Already started"), texts.second,
                                 QMessageBox::Ok);
        return;
      }
    }
  }

  emit aboutToUpdate();

  m_PendingDownloads.append(
      std::make_tuple(*foundGame, nxmInfo.modId(), nxmInfo.fileId()));

  emit update(-1);
  emit downloadAdded();

  // MO2 Revamped: shown here, once the link was accepted; shown on arrival it
  // came before "Wrong game" or "Already queued"
  if (announce) {
    m_Host->announce(tr("Download started"));
  }

  ModRepositoryFileInfo* info = new ModRepositoryFileInfo();

  info->nexusKey          = nxmInfo.key();
  info->nexusExpires      = nxmInfo.expires();
  info->nexusDownloadUser = nxmInfo.userId();

  QObject* test = info;
  m_RequestIDs.insert(m_Host->requestFileInfo(
      *foundGame, nxmInfo.modId(), nxmInfo.fileId(), this, QVariant::fromValue(test)));
}

bool DownloadManager::removeFile(int index, bool deleteFile)
{
  // Avoid triggering refreshes from DirWatcher
  ScopedDisableDirWatcher scopedDirWatcher(this);

  if (index >= m_ActiveDownloads.size()) {
    throw MyException(tr("remove: invalid download index %1").arg(index));
  }

  DownloadInfo* download = m_ActiveDownloads.at(index);
  if (download->m_State == STATE_CANCELING ||
      (download->m_State == STATE_PAUSING && download->m_Reply != nullptr &&
       download->m_Reply->isRunning())) {
    // Let the queued stop finish with the row attached. Removing it now
    // targets the final path and strands the unfinished file and metadata.
    return false;
  }
  const auto verdict = DownloadLogic::removeVerdict(download->m_ReadOnly, download->m_State);
  if (verdict == DownloadLogic::RemoveVerdict::ReadOnly) {
    // MO2 Revamped: a read-only source's archive is neither hidden nor deleted
    log::debug("not removing '{}': it belongs to a read-only source",
               download->m_Output.fileName());
    return false;
  }
  if (verdict == DownloadLogic::RemoveVerdict::Active) {
    // shouldn't have been possible
    log::error("tried to remove active download");
    return false;
  }

  QString filePath = DownloadLogic::removalPath(m_OutputDirectory, download->m_FileName,
                                                download->m_State,
                                                download->m_Output.fileName());

  if (deleteFile) {
    // Windows reports success when the user skips a file in use, so the file
    // itself says; removeDownload() tells them once the list is consistent.
    // One already gone (an .unfinished file deleted outside MO2) is no failure:
    // Windows refuses to delete a missing file, and the row would stay for good
    if (QFile::exists(filePath) &&
        (!shellDelete(QStringList(filePath), true) || QFile::exists(filePath))) {
      m_RemovalFailures.append(QFileInfo(filePath).fileName());
      return false;
    }

    QFile metaFile(filePath.append(".meta"));
    if (metaFile.exists() && !shellDelete(QStringList(filePath), true)) {
      log::warn("failed to delete meta file {}", filePath);
    }
    emit downloadDeleted(download->m_FileName);
  } else {
    if (!download->m_Hidden)
      DownloadLogic::setMetaFlags(filePath.append(".meta"), {{"removed", true}});
  }
  m_DownloadRemoved(index);
  return true;
}

class LessThanWrapper
{
public:
  LessThanWrapper(DownloadManager* manager) : m_Manager(manager) {}
  bool operator()(int LHS, int RHS)
  {
    return m_Manager->getFileName(LHS).compare(m_Manager->getFileName(RHS),
                                               Qt::CaseInsensitive) < 0;
  }

private:
  DownloadManager* m_Manager;
};

void DownloadManager::refreshAlphabeticalTranslation()
{
  m_AlphabeticalTranslation.clear();
  int pos = 0;
  for (QVector<DownloadInfo*>::iterator iter = m_ActiveDownloads.begin();
       iter != m_ActiveDownloads.end(); ++iter, ++pos) {
    m_AlphabeticalTranslation.push_back(pos);
  }

  std::sort(m_AlphabeticalTranslation.begin(), m_AlphabeticalTranslation.end(),
            LessThanWrapper(this));
}

void DownloadManager::restoreDownload(int index)
{

  if (index < 0) {
    DownloadState minState = STATE_READY;
    index                  = 0;

    for (QVector<DownloadInfo*>::const_iterator iter = m_ActiveDownloads.begin();
         iter != m_ActiveDownloads.end(); ++iter) {

      if ((*iter)->m_State >= minState) {
        restoreDownload(index);
      }
      index++;
    }
  } else {
    if (index >= m_ActiveDownloads.size()) {
      throw MyException(tr("restore: invalid download index: %1").arg(index));
    }

    DownloadInfo* download = m_ActiveDownloads.at(index);
    if (download->m_Hidden && !download->m_ReadOnly) {
      download->m_Hidden = false;

      QString filePath = m_OutputDirectory + "/" + download->m_FileName;

      // avoid dirWatcher triggering refreshes
      startDisableDirWatcher();
      DownloadLogic::setMetaFlags(filePath.append(".meta"), {{"removed", false}});

      endDisableDirWatcher();
    }
  }
}

bool DownloadManager::removeListed(unsigned int downloadID, bool deleteFile)
{
  DownloadInfo* info = downloadInfoByID(downloadID);
  const int before   = info != nullptr ? indexByInfo(info) : -1;
  if (before < 0 || !removeFile(before, deleteFile)) {
    return false;
  }

  // removeFile() can run events, as above
  info            = downloadInfoByID(downloadID);
  const int after = info != nullptr ? indexByInfo(info) : -1;
  if (after < 0) {
    return false;
  }

  delete info;
  m_ActiveDownloads.erase(m_ActiveDownloads.begin() + after);
  return true;
}

void DownloadManager::removeDownload(int index, bool deleteFile)
{
  try {
    // avoid dirWatcher triggering refreshes
    ScopedDisableDirWatcher scopedDirWatcher(this);

    emit aboutToUpdate();

    if (index < 0) {
      // chosen first and found again by pointer: Windows' delete can show a
      // dialog (a file in use) whose message loop runs Qt's events, and a
      // finished or failed download can leave the list meanwhile
      std::vector<DownloadLogic::ListedDownload> listed;
      for (const DownloadInfo* info : m_ActiveDownloads) {
        listed.push_back({info->m_DownloadID, info->m_State});
      }
      const std::vector<unsigned int> chosen = DownloadLogic::chosenForRemoval(index, listed);

      for (const unsigned int id : chosen) {
        // one that couldn't be removed stays listed
        removeListed(id, deleteFile);
      }
    } else {
      if (index >= m_ActiveDownloads.size()) {
        reportError(tr("remove: invalid download index %1").arg(index));
        refreshList();
        return;
      }

      removeListed(m_ActiveDownloads.at(index)->m_DownloadID, deleteFile);
    }
    emit update(-1);
  } catch (const std::exception& e) {
    log::error("failed to remove download: {}", e.what());
  }
  refreshList();

  if (!m_RemovalFailures.isEmpty()) {
    const QString names = m_RemovalFailures.join(QStringLiteral("\n"));
    m_RemovalFailures.clear();
    reportError(tr("These downloads were not deleted. They may be in use, or the "
                   "deletion was cancelled:\n%1")
                    .arg(names));
  }
}

void DownloadManager::removeDownloads(const QStringList& archivePaths, bool deleteFile)
{
  try {
    // avoid dirWatcher triggering refreshes
    ScopedDisableDirWatcher scopedDirWatcher(this);
    emit aboutToUpdate();

    // chosen first and found again by id, as in removeDownload(): a dialog of
    // Windows' delete can run events meanwhile
    std::vector<unsigned int> chosen;
    for (const QString& path : archivePaths) {
      const int index = indexByArchive(path);
      if (index >= 0 && !m_ActiveDownloads[index]->m_ReadOnly &&
          m_ActiveDownloads[index]->m_State >= STATE_READY) {
        chosen.push_back(m_ActiveDownloads[index]->m_DownloadID);
      }
    }
    for (const unsigned int id : chosen) {
      removeListed(id, deleteFile);
    }
    emit update(-1);
  } catch (const std::exception& e) {
    log::error("failed to remove downloads: {}", e.what());
  }
  refreshList();

  if (!m_RemovalFailures.isEmpty()) {
    const QString names = m_RemovalFailures.join(QStringLiteral("\n"));
    m_RemovalFailures.clear();
    reportError(tr("These downloads were not deleted. They may be in use, or the "
                   "deletion was cancelled:\n%1")
                    .arg(names));
  }
}

void DownloadManager::cancelDownload(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("cancel: invalid download index %1").arg(index));
    return;
  }

  if (m_ActiveDownloads.at(index)->m_State == STATE_DOWNLOADING) {
    setState(m_ActiveDownloads.at(index), STATE_CANCELING);
    stopReplySoon(m_ActiveDownloads.at(index));
  }
}

void DownloadManager::stopReplySoon(DownloadInfo* info)
{
  // MO2 Revamped: pausing and canceling waited for the next progress of the
  // reply; with a stalled server (or one that sends no size) that never came and
  // the download stayed "pausing" or "canceling". The reply is stopped once the
  // caller is done (finishing removes a canceled row), unless progress did it.
  const unsigned int downloadID = info->m_DownloadID;
  const quint32 taskID          = info->m_TaskProgressId;
  QPointer<QNetworkReply> reply(info->m_Reply);
  QMetaObject::invokeMethod(
      this,
      [this, downloadID, taskID, reply] {
        DownloadInfo* current = downloadInfoByID(downloadID);
        if (current == nullptr) {
          // A callback removed the row before the queued stop. replyFinished()
          // cannot find it now, so release the original reply and its progress.
          TaskProgressManager::instance().forgetMe(taskID);
          if (reply && reply->isRunning()) {
            reply->abort();
          }
          if (reply) {
            reply->deleteLater();
          }
          return;
        }
        if (reply.isNull() || current->m_Reply != reply || !reply->isRunning()) {
          return;
        }
        if (current->m_State == STATE_PAUSING || current->m_State == STATE_CANCELING) {
          reply->abort();
        }
      },
      Qt::QueuedConnection);
}

void DownloadManager::pauseDownload(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("pause: invalid download index %1").arg(index));
    return;
  }

  DownloadInfo* info = m_ActiveDownloads.at(index);

  switch (DownloadLogic::pauseAction(
      info->m_State, (info->m_Reply != nullptr) && (info->m_Reply->isRunning()))) {
  case DownloadLogic::PauseAction::StartPausing:
    setState(info, STATE_PAUSING);
    stopReplySoon(info);
    break;
  case DownloadLogic::PauseAction::SetPaused:
    setState(info, STATE_PAUSED);
    break;
  case DownloadLogic::PauseAction::SetReady:
    setState(info, STATE_READY);
    break;
  case DownloadLogic::PauseAction::None:
    break;
  }
}

void DownloadManager::resumeDownload(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("resume: invalid download index %1").arg(index));
    return;
  }
  DownloadInfo* info = m_ActiveDownloads[index];
  info->m_Tries      = AUTOMATIC_RETRIES;
  resumeDownloadInt(index);
}

void DownloadManager::resumeDownloadInt(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("resume (int): invalid download index %1").arg(index));
    return;
  }
  DownloadInfo* info = m_ActiveDownloads[index];

  // Check for finished download;
  if (DownloadLogic::alreadyComplete(info->m_TotalSize, info->m_Output.size(),
                                     info->m_Reply != nullptr,
                                     info->m_Reply != nullptr && info->m_Reply->isFinished(),
                                     info->m_State)) {
    setState(info, STATE_DOWNLOADING);
    downloadFinished(index);
    return;
  }

  if (info->isPausedState() || info->m_State == STATE_PAUSING) {
    if (info->m_State == STATE_PAUSING) {
      if (info->m_Output.isOpen()) {
        writeData(info);
        if (info->m_State == STATE_PAUSING) {
          setState(info, STATE_PAUSED);
        }
      }
    }
    const auto plan =
        DownloadLogic::planResume(info->m_Urls, info->m_CurrentUrl,
                                  info->m_State == STATE_ERROR);
    if (plan.kind == DownloadLogic::ResumeKind::NoUrls) {
      emit showMessage(
          tr("No known download urls. Sorry, this download can't be resumed."));
      // MO2 Revamped: a failed one stops here: paused, not "Retrying…" for good
      if (info->m_State == STATE_ERROR) {
        setState(info, STATE_PAUSED);
      }
      return;
    }
    info->m_CurrentUrl = plan.currentUrl;
    // MO2 Revamped: web addresses only, as a new download (see
    // startDownloadURLs()): the address comes back from the download's .meta
    // file, and a file://server one sent the password hash to that server
    if (plan.kind == DownloadLogic::ResumeKind::NotWeb) {
      log::warn("download not resumed, not a web address: '{}'",
                plan.url.scheme().isEmpty() ? QString("?") : plan.url.scheme());
      emit showMessage(tr("This download can't be resumed: its address isn't a web address."));
      setState(info, STATE_PAUSED);
      return;
    }
    log::debug("request resume from url {}", Revamped::safeLog(info->currentURL()));
    // MO2 Revamped: as a new download asks (see startDownloadURLs()): never from
    // the cache, and HTTP/2's larger windows
    QNetworkRequest request = DownloadLogic::downloadRequest(
        plan.url, m_Host->userAgent());
    // MO2 Revamped: an automatic retry after an error goes on from what is there
    // too; an error page never reaches the file (see acceptReplyData()), and a
    // server that ignores the range (200) or refuses it (416) starts it over
    info->m_ResumePos = info->m_Output.size();
    DownloadLogic::addResumeHeaders(request, info->m_State == STATE_ERROR, info->m_ResumePos);
    info->m_DownloadLast     = 0;
    info->m_DownloadTimeLast = 0;
    info->m_DownloadAcc      = accumulator_set<qint64, stats<tag::rolling_mean>>(
        tag::rolling_window::window_size = 200);
    info->m_DownloadTimeAcc = accumulator_set<qint64, stats<tag::rolling_mean>>(
        tag::rolling_window::window_size = 200);
    log::debug("resume at {} bytes", info->m_ResumePos);
    startDownload(m_Host->get(request), info, true);
  }
  emit update(index);
}

DownloadManager::DownloadInfo* DownloadManager::downloadInfoByID(unsigned int id)
{
  auto iter = std::find_if(m_ActiveDownloads.begin(), m_ActiveDownloads.end(),
                           [id](DownloadInfo* info) {
                             return info->m_DownloadID == id;
                           });
  if (iter != m_ActiveDownloads.end()) {
    return *iter;
  } else {
    return nullptr;
  }
}

void DownloadManager::queryInfo(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("query: invalid download index %1").arg(index));
    return;
  }
  DownloadInfo* info = m_ActiveDownloads[index];

  if (info->m_ReadOnly) {
    // its .meta would be written beside it
    log::debug("not querying '{}': it belongs to a read-only source", info->m_FileName);
    return;
  }

  if (info->m_FileInfo->repository != "Nexus") {
    log::warn("re-querying file info is currently only possible with Nexus");
    return;
  }

  if (info->m_State < DownloadManager::STATE_READY) {
    // UI shouldn't allow this
    return;
  }

  // the dialogs below process events: a refresh of the downloads folder can
  // delete this download or move it in the list, so it is looked up again by
  // its id after each one
  const unsigned int downloadID = info->m_DownloadID;
  const auto stillThere         = [&] {
    info  = downloadInfoByID(downloadID);
    index = info != nullptr ? indexByInfo(info) : -1;
    return info != nullptr && index >= 0;
  };

  if (info->m_FileInfo->modID <= 0) {
    QString fileName = getFileName(index);
    int modID = info->m_FileInfo->modID;
    m_Host->modIDFromFileName(fileName, modID);
    if (!stillThere()) {
      return;
    }
    info->m_FileInfo->modID = modID;
    if (info->m_FileInfo->modID < 0) {
      const std::optional<int> modId = m_Host->askModID(m_ParentWidget);
      if (!modId || !stillThere()) {
        return;
      }
      info->m_FileInfo->modID = *modId;
    }
  }

  if (info->m_FileInfo->gameName.size() == 0) {
    std::vector<std::pair<QString, QString>> choices = m_Host->gameChoices(m_ManagedGame);
    if (choices.size() == 1) {
      info->m_FileInfo->gameName = choices[0].first;
    } else {
      std::vector<IDownloadHost::Choice> options;
      for (auto choice : choices) {
        options.push_back({choice.first, choice.second, choice.first});
      }
      const std::optional<QVariant> chosen =
          m_Host->choose(tr("Which game is %1 for?").arg(getFileName(index)), options);
      if (!stillThere()) {
        return;
      }
      if (chosen) {
        info->m_FileInfo->gameName = chosen->toString();
      } else {
        info->m_FileInfo->gameName = m_ManagedGame->gameShortName();
      }
    }
  }
  info->m_PreQueryState = info->m_State;
  setState(info, STATE_FETCHINGMODINFO);
}

void DownloadManager::queryInfoMd5(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("query: invalid download index %1").arg(index));
    return;
  }
  DownloadInfo* info = m_ActiveDownloads[index];

  if (info->m_ReadOnly) {
    log::debug("not querying '{}': it belongs to a read-only source", info->m_FileName);
    return;
  }

  if (info->m_FileInfo->repository != "Nexus") {
    log::warn("re-querying file info is currently only possible with Nexus");
    return;
  }

  if (info->m_State < DownloadManager::STATE_READY) {
    // UI shouldn't allow this
    return;
  }

  // MO2 Revamped: a new search, not the games left over from the last one
  info->m_GamesToQuery.clear();
  info->m_GamesToQuery << m_ManagedGame->gameShortName();
  info->m_GamesToQuery << m_ManagedGame->validShortNames();

  // the name is a bare file name: read on its own it would be looked for in the
  // working directory first, where a file of the same name would be hashed
  QFile downloadFile(m_OutputDirectory + "/" + info->m_FileName);
  if (!downloadFile.exists()) {
    log::error("Can't find download file '{}'", info->m_FileName);
    return;
  }
  if (!downloadFile.open(QIODevice::ReadOnly)) {
    log::error("Can't open download file '{}'", info->m_FileName);
    return;
  }

  const unsigned int downloadID = info->m_DownloadID;
  QCryptographicHash hash(QCryptographicHash::Md5);
  const qint64 progressStep = 10 * 1024 * 1024;
  QProgressDialog progress(tr("Reading '%1' to find it on Nexus").arg(info->m_FileName),
                           tr("Cancel"), 0, downloadFile.size() / progressStep,
                           m_ParentWidget);
  progress.setWindowTitle(tr("Query info"));
  progress.setMinimumWidth(480);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(1000);

  for (qint64 i = 0; i < downloadFile.size(); i += progressStep) {
    progress.setValue(progress.value() + 1);
    if (progress.wasCanceled()) {
      break;
    }
    hash.addData(downloadFile.read(progressStep));
  }
  if (progress.wasCanceled()) {
    downloadFile.close();
    return;
  }

  progress.close();
  downloadFile.close();

  // MO2 Revamped: the window-modal progress runs events: a refresh of the
  // downloads folder can have freed the download meanwhile
  info = downloadInfoByID(downloadID);
  if (info == nullptr) {
    log::debug("the download was removed while it was being read");
    return;
  }

  info->m_Hash      = hash.result();
  info->m_PreQueryState = info->m_State;
  setState(info, STATE_FETCHINGMODINFO_MD5);
}

void DownloadManager::visitOnNexus(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("VisitNexus: invalid download index %1").arg(index));
    return;
  }
  DownloadInfo* info = m_ActiveDownloads[index];

  if (info->m_FileInfo->repository != "Nexus") {
    log::warn("Visiting mod page is currently only possible with Nexus");
    return;
  }

  if (info->m_State < DownloadManager::STATE_READY) {
    // UI shouldn't allow this
    return;
  }
  int modID = info->m_FileInfo->modID;

  QString gameName = info->m_FileInfo->gameName;
  if (modID > 0) {
    m_Host->openUrl(QUrl(m_Host->modURL(modID, gameName)));
  } else {
    emit showMessage(tr("Nexus ID for this Mod is unknown"));
  }
}

void DownloadManager::openFile(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("OpenFile: invalid download index %1").arg(index));
    return;
  }

  if (m_ActiveDownloads.at(index)->m_ReadOnly) {
    m_Host->open(getFilePath(index));
    return;
  }

  QDir path = QDir(m_OutputDirectory);
  if (path.exists(getFileName(index))) {
    m_Host->open(getFilePath(index));
    return;
  }

  m_Host->explore(m_OutputDirectory);
  return;
}

void DownloadManager::openMetaFile(int index)
{
  if (index < 0 || index >= m_ActiveDownloads.size()) {
    log::error("OpenMetaFile: invalid download index {}", index);
    return;
  }

  const auto path     = QDir(m_OutputDirectory);
  const auto filePath = getFilePath(index);
  const auto metaPath = filePath + ".meta";

  // a read-only source's archive gets no .meta; its folder opens instead
  if (m_ActiveDownloads.at(index)->m_ReadOnly) {
    m_Host->explore(filePath);
    return;
  }

  if (path.exists(metaPath)) {
    m_Host->open(metaPath);
    return;
  } else {
    DownloadLogic::setMetaFlags(metaPath, {{"removed", false}});
  }

  if (path.exists(metaPath)) {
    m_Host->open(metaPath);
    return;
  }

  m_Host->explore(filePath);  // cov-exclude: the .meta of a download exists after setMetaFlags(), unless its folder can't be written
}

void DownloadManager::openInDownloadsFolder(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    reportError(tr("OpenFileInDownloadsFolder: invalid download index %1").arg(index));
    return;
  }

  const auto path = getFilePath(index);

  if (QFile::exists(path)) {
    m_Host->explore(path);
    return;
  } else {
    const auto unfinished = path + ".unfinished";
    if (QFile::exists(unfinished)) {
      m_Host->explore(unfinished);
      return;
    }
  }

  m_Host->explore(m_OutputDirectory);
}

int DownloadManager::numTotalDownloads() const
{
  return m_ActiveDownloads.size();
}

int DownloadManager::numPendingDownloads() const
{
  return m_PendingDownloads.size();
}

std::tuple<QString, int, int> DownloadManager::getPendingDownload(int index)
{
  if ((index < 0) || (index >= m_PendingDownloads.size())) {
    throw MyException(tr("get pending: invalid download index %1").arg(index));
  }

  return m_PendingDownloads.at(index);
}

QString DownloadManager::getFilePath(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("get path: invalid download index %1").arg(index));
  }

  const DownloadInfo* info = m_ActiveDownloads.at(index);
  if (info->m_ReadOnly) {
    return info->m_Output.fileName();
  }
  return m_OutputDirectory + "/" + info->m_FileName;
}

QString DownloadManager::getFileTypeString(int fileType)
{
  return DownloadLogic::fileTypeString(fileType);
}

QString DownloadManager::getDisplayName(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("display name: invalid download index %1").arg(index));
  }

  DownloadInfo* info = m_ActiveDownloads.at(index);

  // the list asks for this on every paint and every sort comparison, and
  // parsing the name as HTML each time made both slow with many downloads
  static QHash<QString, QString> plainNames;
  const auto plain = [](const QString& html) {
    auto it = plainNames.constFind(html);
    if (it != plainNames.constEnd()) {
      return *it;
    }
    if (plainNames.size() > 8192) {
      plainNames.clear();
    }
    return *plainNames.insert(html, htmlToPlainText(html));
  };

  if (!info->m_FileInfo->name.isEmpty()) {
    return DownloadLogic::displayName(plain(info->m_FileInfo->name),
                                      getFileTypeString(info->m_FileInfo->fileCategory),
                                      info->m_FileInfo->version.displayString());
  } else {
    return plain(info->m_FileName);
  }
}

QString DownloadManager::getFileName(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("file name: invalid download index %1").arg(index));
  }

  return m_ActiveDownloads.at(index)->m_FileName;
}

QDateTime DownloadManager::getFileTime(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("file time: invalid download index %1").arg(index));
  }

  DownloadInfo* info = m_ActiveDownloads.at(index);
  if (!info->m_Created.isValid()) {
    info->m_Created = DownloadLogic::fileCreated(QFileInfo(info->m_Output));
  }

  return info->m_Created;
}

qint64 DownloadManager::getFileSize(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("file size: invalid download index %1").arg(index));
  }

  return m_ActiveDownloads.at(index)->m_TotalSize;
}

std::pair<int, QString> DownloadManager::getProgress(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("progress: invalid download index %1").arg(index));
  }

  return m_ActiveDownloads.at(index)->m_Progress;
}

DownloadManager::DownloadState DownloadManager::getState(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("state: invalid download index %1").arg(index));
  }

  return m_ActiveDownloads.at(index)->m_State;
}

QString DownloadManager::getLastError(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    return {};
  }

  return m_ActiveDownloads.at(index)->m_LastError;
}

bool DownloadManager::isInfoIncomplete(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("infocomplete: invalid download index %1").arg(index));
  }

  DownloadInfo* info = m_ActiveDownloads.at(index);
  return DownloadLogic::isInfoIncomplete(info->m_ReadOnly, info->m_FileInfo->repository,
                                         info->m_FileInfo->fileID, info->m_FileInfo->modID);
}

int DownloadManager::getModID(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("mod id: invalid download index %1").arg(index));
  }
  return m_ActiveDownloads.at(index)->m_FileInfo->modID;
}

QString DownloadManager::getDisplayGameName(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("mod id: invalid download index %1").arg(index));
  }
  QString gameName        = m_ActiveDownloads.at(index)->m_FileInfo->gameName;
  IPluginGame* gamePlugin = m_Host->game(gameName);
  if (gamePlugin) {
    gameName = gamePlugin->gameName();
  }
  return gameName;
}

QString DownloadManager::getGameName(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("mod id: invalid download index %1").arg(index));
  }
  return m_ActiveDownloads.at(index)->m_FileInfo->gameName;
}

bool DownloadManager::isHidden(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("ishidden: invalid download index %1").arg(index));
  }
  return m_ActiveDownloads.at(index)->m_Hidden;
}

QString DownloadManager::getSourceList(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    return {};
  }
  return m_ActiveDownloads.at(index)->m_SourceList;
}

const ModRepositoryFileInfo* DownloadManager::getFileInfo(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("file info: invalid download index %1").arg(index));
  }

  return m_ActiveDownloads.at(index)->m_FileInfo;
}

void DownloadManager::markInstalled(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("mark installed: invalid download index %1").arg(index));
  }

  // Avoid triggering refreshes from DirWatcher
  ScopedDisableDirWatcher scopedDirWatcher(this);

  DownloadInfo* info = m_ActiveDownloads.at(index);
  if (!info->m_ReadOnly) {
    DownloadLogic::setMetaFlags(info->m_Output.fileName() + ".meta",
                                {{"installed", true}, {"uninstalled", false}});
  }

  setState(m_ActiveDownloads.at(index), STATE_INSTALLED);
}

void DownloadManager::markInstalled(QString fileName)
{
  // MO2 Revamped: called with the archive's full path (the install); an archive
  // installed from outside the downloads folder marks none of them
  int index = indexByArchivePath(fileName);
  if (index >= 0) {
    markInstalled(index);
  } else {
    const QString filePath =
        QFileInfo(fileName).isAbsolute()
            ? fileName
            : QDir::fromNativeSeparators(m_OutputDirectory) + "/" + fileName;
    DownloadInfo* info = getDownloadInfo(filePath);
    if (info != nullptr) {
      // Avoid triggering refreshes from DirWatcher
      ScopedDisableDirWatcher scopedDirWatcher(this);

      DownloadLogic::setMetaFlags(info->m_Output.fileName() + ".meta",
                                  {{"installed", true}, {"uninstalled", false}});
      delete info;
    }
  }
}

DownloadManager::DownloadInfo* DownloadManager::getDownloadInfo(QString fileName)
{
  return DownloadInfo::createFromMeta(fileName, true, m_OutputDirectory);
}

void DownloadManager::markUninstalled(int index)
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    throw MyException(tr("mark uninstalled: invalid download index %1").arg(index));
  }

  // Avoid triggering refreshes from DirWatcher
  ScopedDisableDirWatcher scopedDirWatcher(this);

  DownloadInfo* info = m_ActiveDownloads.at(index);
  if (!info->m_ReadOnly) {
    DownloadLogic::setMetaFlags(info->m_Output.fileName() + ".meta", {{"uninstalled", true}});
  }

  setState(m_ActiveDownloads.at(index), STATE_UNINSTALLED);
}

void DownloadManager::markUninstalled(QString fileName)
{
  int index = indexByArchivePath(fileName);
  if (index >= 0) {
    markUninstalled(index);
  } else {
    QString filePath   = QFileInfo(fileName).isAbsolute()
                             ? fileName
                             : QDir::fromNativeSeparators(m_OutputDirectory) + "/" + fileName;
    DownloadInfo* info = getDownloadInfo(filePath);
    if (info != nullptr) {

      // Avoid triggering refreshes from DirWatcher
      ScopedDisableDirWatcher scopedDirWatcher(this);

      DownloadLogic::setMetaFlags(info->m_Output.fileName() + ".meta", {{"uninstalled", true}});
      delete info;
    }
  }
}

QString DownloadManager::getDownloadFileName(const QString& baseName, bool rename) const
{
  const QString name = MOBase::sanitizeFileName(baseName);
  if (!rename) {
    return m_OutputDirectory + "/" + name;
  }
  return m_OutputDirectory + "/" +
         DownloadRules::uniqueName(name,
                                   [this](const QString& n) { return isDownloadNameTaken(n, false); });
}

bool DownloadManager::isDownloadNameTaken(const QString& fileName,
                                          bool inProgressOnly) const
{
  const QString path = m_OutputDirectory + "/" + fileName;
  std::vector<DownloadRules::ActiveName> active;
  active.reserve(m_ActiveDownloads.size());
  for (const DownloadInfo* info : m_ActiveDownloads) {
    active.push_back({info->m_FileName, info->m_State < STATE_READY});
  }
  return DownloadRules::nameTaken(fileName, inProgressOnly, QFile::exists(path),
                                  QFile::exists(path + UNFINISHED), m_StartingNames, active);
}

QString DownloadManager::getFileNameFromNetworkReply(QNetworkReply* reply)
{
  if (reply->hasRawHeader("Content-Disposition")) {
    const QString name = fileNameFromDisposition(
        QString::fromUtf8(reply->rawHeader("Content-Disposition")));
    if (!name.isEmpty()) {
      // MO2 Revamped: never a device's name (see withoutDeviceName())
      return DownloadUrl::withoutDeviceName(MOBase::sanitizeFileName(name));
    }
  }

  return QString();
}

QString DownloadManager::nameForUnnamed(QNetworkReply* reply)
{
  const QString name = getFileNameFromNetworkReply(reply);
  if (!name.isEmpty()) {
    return name;
  }
  // MO 2298: a link without a name (https://h/package/download/x/1.0/) that the
  // server redirects to the file itself stayed "unknown"
  bool none = true;
  const QString fromUrl =
      DownloadUrl::downloadBaseName(MOBase::sanitizeFileName(reply->url().fileName()), &none);
  return none ? QString() : fromUrl;
}

void DownloadManager::setState(DownloadManager::DownloadInfo* info,
                               DownloadManager::DownloadState state)
{
  int row = 0;
  for (int i = 0; i < m_ActiveDownloads.size(); ++i) {
    if (m_ActiveDownloads[i] == info) {
      row = i;
      break;
    }
  }
  if (state == STATE_READY && info->m_PreQueryState) {
    // Refreshing metadata is not another download. Keep the existing row's
    // installation flags in memory and on disk, without firing completion twice.
    info->endQuery();
    const auto restored = info->m_State;
    createMetaFile(info);
    emit stateChanged(row, restored);
    return;
  }
  info->m_State = state;
  // MO2 Revamped: Tester mode notes each download that finished or failed in
  // this run (once), not the files listed from the downloads folder
  if (TesterEvents::active() && info->m_StartTime.isValid() &&
      (state == STATE_READY || state == STATE_ERROR)) {
    static QSet<unsigned int> noted;
    if (!noted.contains(info->m_DownloadID)) {
      noted.insert(info->m_DownloadID);
      const QString feature =
          !info->m_SourceList.isEmpty() ? QStringLiteral("download.wabbajack")
          : (info->m_FileInfo != nullptr && info->m_FileInfo->modID > 0)
              ? QStringLiteral("download.nexus")
              : QStringLiteral("download.url");
      TesterEvents::record(
          feature,
          state == STATE_READY ? TesterEvents::Result::Ok : TesterEvents::Result::Failed,
          state == STATE_READY
              ? QStringLiteral("%1, %2 KiB").arg(info->m_FileName).arg(info->m_TotalSize / 1024)
              : info->m_FileName + ": " + info->m_LastError,
          info->m_StartTime.elapsed());
    }
  }
  // MO2 Revamped: the reason of the last failure stays until it downloads again
  if (state == STATE_DOWNLOADING || state == STATE_READY) {
    info->m_LastError.clear();
  }
  switch (state) {
  case STATE_PAUSED: {
    // no reply once the last one has finished (a paused or failed download)
    if (info->m_Reply != nullptr) {
      info->m_Reply->abort();
    }
    info->m_Output.close();
    m_DownloadPaused(row);
  } break;
  case STATE_ERROR: {
    if (info->m_Reply != nullptr) {
      info->m_Reply->abort();
    }
    info->m_Output.close();
    m_DownloadFailed(row);
  } break;
  case STATE_CANCELED: {
    if (info->m_Reply != nullptr) {
      info->m_Reply->abort();
    }
    m_DownloadFailed(row);
  } break;
  case STATE_FETCHINGMODINFO: {
    m_RequestIDs.insert(m_Host->requestDescription(
        info->m_FileInfo->gameName, info->m_FileInfo->modID, this, info->m_DownloadID));
  } break;
  case STATE_FETCHINGFILEINFO: {
    m_RequestIDs.insert(m_Host->requestFiles(info->m_FileInfo->gameName,
                                             info->m_FileInfo->modID, this,
                                             info->m_DownloadID));
  } break;
  case STATE_FETCHINGMODINFO_MD5: {
    log::debug("Searching {} for MD5 of {}", info->m_GamesToQuery[0],
               QString(info->m_Hash.toHex()));
    m_RequestIDs.insert(m_Host->requestInfoFromMd5(
        info->m_GamesToQuery[0], info->m_Hash, this, info->m_DownloadID));
  } break;
  case STATE_READY: {
    createMetaFile(info);
    m_DownloadComplete(row);
  } break;
  default: /* NOP */
    break;
  }
  emit stateChanged(row, state);
}

DownloadManager::DownloadInfo* DownloadManager::findDownload(QObject* reply,
                                                             int* index) const
{
  // reverse search as newer, thus more relevant, downloads are at the end
  for (int i = m_ActiveDownloads.size() - 1; i >= 0; --i) {
    if (m_ActiveDownloads[i]->m_Reply == reply) {
      if (index != nullptr) {
        *index = i;
      }
      return m_ActiveDownloads[i];
    }
  }
  return nullptr;
}

void DownloadManager::downloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
  if (bytesTotal == 0) {
    return;
  }
  int index = 0;
  try {
    DownloadInfo* info = findDownload(this->sender(), &index);
    if (info != nullptr) {
      info->m_HasData = true;
      if (info->m_State == STATE_CANCELING) {
        setState(info, STATE_CANCELED);
      } else if (info->m_State == STATE_PAUSING) {
        setState(info, STATE_PAUSED);
      } else {
        if (bytesTotal > info->m_TotalSize) {
          info->m_TotalSize = bytesTotal;
        }
        int oldProgress        = info->m_Progress.first;
        info->m_Progress.first =
            DownloadLogic::progressPercent(info->m_ResumePos, bytesReceived, bytesTotal);

        qint64 elapsed = info->m_StartTime.elapsed();
        info->m_DownloadAcc(bytesReceived - info->m_DownloadLast);
        info->m_DownloadLast = bytesReceived;
        info->m_DownloadTimeAcc(elapsed - info->m_DownloadTimeLast);
        info->m_DownloadTimeLast = elapsed;

        // the network reports progress many times a second (each chunk of a
        // fast download); the row repaints when the percentage changes, and
        // otherwise about four times a second
        if (DownloadLogic::progressShown(oldProgress, info->m_Progress.first, elapsed,
                                         info->m_ProgressShownAt)) {
          info->m_ProgressShownAt = elapsed;

          // MO2 Revamped: the text and the taskbar's progress (a call into
          // Explorer) only for what is shown; they ran for every chunk
          const double speed = DownloadLogic::speedOf(rolling_mean(info->m_DownloadAcc),
                                                      rolling_mean(info->m_DownloadTimeAcc));
          const qint64 remaining = DownloadLogic::remainingMs(speed, bytesTotal, bytesReceived);

          info->m_Progress.second =
              DownloadLogic::progressText(info->m_Progress.first, speed, remaining);

          TaskProgressManager::instance().updateProgress(info->m_TaskProgressId,
                                                         bytesReceived, bytesTotal);
          emit update(index);
        }
      }
    }
  } catch (const std::bad_alloc&) {
    reportError(tr("Memory allocation error (in processing progress event)."));
  }
}

void DownloadManager::checkStalledDownloads()
{
  // a server that keeps the connection open but sends nothing (a stuck CDN
  // node, a dropped Wi-Fi the system didn't notice) gets this long
  std::vector<DownloadLogic::StallEntry> entries;
  entries.reserve(m_ActiveDownloads.size());
  for (const DownloadInfo* d : m_ActiveDownloads) {
    DownloadLogic::StallEntry entry;
    entry.receiving = d->m_State == STATE_DOWNLOADING && d->m_Reply != nullptr &&
                      d->m_Reply->isRunning() && !d->m_Stalled;
    if (entry.receiving) {
      entry.hasHeaders =
          d->m_Reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
      entry.host       = d->m_Reply->url().host();
      entry.elapsed    = d->m_StartTime.elapsed();
      entry.lastDataAt = d->m_LastDataAt;
    }
    entries.push_back(entry);
  }
  const auto verdicts = DownloadLogic::checkStalled(entries);
  for (int i = 0; i < m_ActiveDownloads.size(); ++i) {
    DownloadInfo* info = m_ActiveDownloads[i];
    if (verdicts[i].action == DownloadLogic::StallAction::Restart) {
      info->m_LastDataAt = entries[i].elapsed;
    } else if (verdicts[i].action == DownloadLogic::StallAction::Stop) {
      log::warn("download \"{}\": no data for {} seconds, stopping it to retry",
                info->m_FileName, verdicts[i].quiet / 1000);
      info->m_Stalled = true;
      // finished() comes from here or later; downloadFinished() takes it for a
      // failure (and retries) because of m_Stalled
      QMetaObject::invokeMethod(info->m_Reply, "abort", Qt::QueuedConnection);
    }
  }
}

void DownloadManager::downloadReadyRead()
{
  try {
    if (DownloadInfo* info = findDownload(this->sender())) {
      info->m_LastDataAt = info->m_StartTime.elapsed();
    }
    writeData(findDownload(this->sender()));
  } catch (const std::bad_alloc&) {
    reportError(tr("Memory allocation error (in processing downloaded data)."));
  }
}

void DownloadManager::createMetaFile(DownloadInfo* info)
{
  // Avoid triggering refreshes from DirWatcher
  ScopedDisableDirWatcher scopedDirWatcher(this);

  DownloadLogic::MetaFields fields;
  fields.gameName      = info->m_FileInfo->gameName;
  fields.modID         = info->m_FileInfo->modID;
  fields.fileID        = info->m_FileInfo->fileID;
  fields.urls          = info->m_Urls;
  fields.name          = info->m_FileInfo->name;
  fields.description   = info->m_FileInfo->description;
  fields.modName       = info->m_FileInfo->modName;
  fields.version       = info->m_FileInfo->version.canonicalString();
  fields.newestVersion = info->m_FileInfo->newestVersion.canonicalString();
  fields.fileTime      = info->m_FileInfo->fileTime;
  fields.fileCategory  = info->m_FileInfo->fileCategory;
  fields.category      = info->m_FileInfo->categoryID;
  fields.repository    = info->m_FileInfo->repository;
  fields.userData      = info->m_FileInfo->userData;
  fields.state         = info->m_State;
  fields.hidden        = info->m_Hidden;
  DownloadLogic::writeMeta(QString("%1.meta").arg(info->m_Output.fileName()), fields);

  // slightly hackish...
  for (int i = 0; i < m_ActiveDownloads.size(); ++i) {
    if (m_ActiveDownloads[i] == info) {
      emit update(i);
    }
  }
}

void DownloadManager::nxmDescriptionAvailable(QString, int, QVariant userData,
                                              QVariant resultData, int requestID)
{
  std::set<int>::iterator idIter = m_RequestIDs.find(requestID);
  if (idIter == m_RequestIDs.end()) {
    return;
  } else {
    m_RequestIDs.erase(idIter);
  }

  QVariantMap result = resultData.toMap();

  DownloadInfo* info = downloadInfoByID(userData.toInt());
  if (info == nullptr || info->m_State != STATE_FETCHINGMODINFO)
    return;
  // A partial response should not erase a known mod category or name.
  if (result.value("category_id").toInt() <= 0) {
    result["category_id"] = info->m_FileInfo->categoryID;
  }
  const auto oldName = info->m_FileInfo->modName;
  DownloadLogic::applyDescription(*info->m_FileInfo, result, htmlToPlainText);
  if (info->m_FileInfo->modName.isEmpty()) {
    info->m_FileInfo->modName = oldName;
  }
  if (info->m_FileInfo->fileID != 0) {
    setState(info, STATE_READY);
  } else {
    setState(info, STATE_FETCHINGFILEINFO);
  }
}

void DownloadManager::nxmFilesAvailable(QString, int, QVariant userData,
                                        QVariant resultData, int requestID)
{
  std::set<int>::iterator idIter = m_RequestIDs.find(requestID);
  if (idIter == m_RequestIDs.end()) {
    return;
  } else {
    m_RequestIDs.erase(idIter);
  }

  DownloadInfo* info = downloadInfoByID(userData.toInt());
  if (info == nullptr || info->m_State != STATE_FETCHINGFILEINFO)
    return;

  QVariantMap result = resultData.toMap();
  QVariantList files = result["files"].toList();

  QString alternativeLocalName = DownloadLogic::alternativeLocalName(info->m_FileName);

  bool found = false;

  const int matched = DownloadLogic::findRemoteFile(files, info->m_RemoteFileName,
                                                    info->m_FileName, alternativeLocalName);
  if (matched >= 0) {
    DownloadLogic::applyMatchedFile(*info->m_FileInfo, files[matched].toMap());
    found = true;
  }

  if (info->m_PreQueryState) {
    if (found) {
      emit showMessage(tr("Information updated"));
    } else if (files.count() == 0) {
      emit showMessage(tr("No matching file found on Nexus! Maybe this file is no "
                          "longer available or it was renamed?"));
    } else {
      std::vector<IDownloadHost::Choice> options;
      for (const auto& choice : DownloadLogic::choosableFiles(files)) {
        options.push_back({choice.fileName, "", choice.data});
      }
      const std::optional<QVariant> chosen =
          m_Host->choose(tr("No file on Nexus matches the selected file by "
                            "name. Please manually choose the correct one."),
                         options);
      // MO2 Revamped: the dialog runs events: the download may be gone
      info = downloadInfoByID(userData.toInt());
      if (info == nullptr || info->m_State != STATE_FETCHINGFILEINFO) {
        return;
      }
      if (chosen) {
        DownloadLogic::applyChosenFile(*info->m_FileInfo, chosen->toMap());
      } else {
        emit showMessage(tr("No matching file found on Nexus! Maybe this file is no "
                            "longer available or it was renamed?"));
      }
    }
  } else {
    if (info->m_FileInfo->fileID == 0) {
      log::warn("could not determine file id for {} (state {})", info->m_FileName,
                info->m_State);
    }
  }

  setState(info, STATE_READY);
}

void DownloadManager::nxmFileInfoAvailable(QString gameName, int modID, int fileID,
                                           QVariant userData, QVariant resultData,
                                           int requestID)
{
  std::set<int>::iterator idIter = m_RequestIDs.find(requestID);
  if (idIter == m_RequestIDs.end()) {
    return;
  } else {
    m_RequestIDs.erase(idIter);
  }

  ModRepositoryFileInfo* info =
      qobject_cast<ModRepositoryFileInfo*>(qvariant_cast<QObject*>(userData));

  // MO2 Revamped: its pending row was removed meanwhile: the download doesn't start
  if (!isPending(gameName, modID, fileID)) {
    log::debug("the pending download of mod {}, file {} was removed", modID, fileID);
    delete info;
    return;
  }

  DownloadLogic::applyFileInfoResult(*info, resultData.toMap());

  QStringList games(m_ManagedGame->validShortNames());
  games += m_ManagedGame->gameShortName();
  if (const auto matchedGame = DownloadLogic::matchGameByNexusName(
          gameName, games, gameLookup(m_Host), true)) {
    info->gameName = *matchedGame;
  }

  info->modID  = modID;
  info->fileID = fileID;

  QObject* test = info;
  m_RequestIDs.insert(
      m_Host->requestDownloadURL(info->gameName, info->modID, info->fileID, this,
                                 QVariant::fromValue(test)));
}

int DownloadManager::startDownloadURLs(const QStringList& urls)
{
  // MO2 Revamped: web addresses only. A link dragged onto the window from a
  // page can be file://server/share/x.7z, which made Windows send the
  // password hash to that server, or read a local file into Downloads
  if (const auto scheme = DownloadLogic::firstNonWebScheme(urls)) {
    log::warn("download not started, not a web address: '{}'", *scheme);
    return -1;
  }
  ModRepositoryFileInfo info;
  // A refresh can add or remove unrelated rows while the dialog is open.
  unsigned int createdID = 0;
  if (!addDownload(urls, "", -1, -1, &info, &createdID)) {
    return -1;
  }
  const auto* added = downloadInfoByID(createdID);
  if (!added || added->m_State == STATE_CANCELED || added->m_State == STATE_CANCELING) {
    return -1;
  }
  return indexByInfo(added);
}

int DownloadManager::startDownloadNexusFile(int modID, int fileID)
{
  int newID = m_ActiveDownloads.size();
  addNXMDownload(QString("nxm://%1/mods/%2/files/%3")
                     .arg(m_ManagedGame->gameShortName())
                     .arg(modID)
                     .arg(fileID),
                 false);
  return newID;
}

QString DownloadManager::downloadPath(int id)
{
  return getFilePath(id);
}

boost::signals2::connection
DownloadManager::onDownloadComplete(const std::function<void(int)>& callback)
{
  return m_DownloadComplete.connect(callback);
}

boost::signals2::connection
DownloadManager::onDownloadPaused(const std::function<void(int)>& callback)
{
  return m_DownloadPaused.connect(callback);
}

boost::signals2::connection
DownloadManager::onDownloadFailed(const std::function<void(int)>& callback)
{
  return m_DownloadFailed.connect(callback);
}

boost::signals2::connection
DownloadManager::onDownloadRemoved(const std::function<void(int)>& callback)
{
  return m_DownloadRemoved.connect(callback);
}

std::vector<DownloadLogic::ArchiveEntry> DownloadManager::archiveEntries() const
{
  std::vector<DownloadLogic::ArchiveEntry> entries;
  entries.reserve(m_ActiveDownloads.size());
  for (const DownloadInfo* info : m_ActiveDownloads) {
    entries.push_back({info->m_Output.fileName(), info->m_FileName, info->m_ReadOnly});
  }
  return entries;
}

int DownloadManager::indexByName(const QString& fileName) const
{
  return DownloadLogic::indexByName(archiveEntries(), fileName);
}

QString DownloadManager::getArchivePath(int index) const
{
  if ((index < 0) || (index >= m_ActiveDownloads.size())) {
    return {};
  }
  return QDir::fromNativeSeparators(m_ActiveDownloads.at(index)->m_Output.fileName());
}

int DownloadManager::indexByArchive(const QString& archivePath) const
{
  return DownloadLogic::indexByArchive(archiveEntries(), archivePath);
}

int DownloadManager::indexByInfo(const DownloadInfo* info) const
{
  for (int i = 0; i < m_ActiveDownloads.size(); ++i) {
    if (m_ActiveDownloads[i] == info) {
      return i;
    }
  }
  return -1;
}

void DownloadManager::nxmDownloadURLsAvailable(QString gameName, int modID, int fileID,
                                               QVariant userData, QVariant resultData,
                                               int requestID)
{
  using namespace boost::placeholders;

  std::set<int>::iterator idIter = m_RequestIDs.find(requestID);
  if (idIter == m_RequestIDs.end()) {
    return;
  } else {
    m_RequestIDs.erase(idIter);
  }

  ModRepositoryFileInfo* info =
      qobject_cast<ModRepositoryFileInfo*>(qvariant_cast<QObject*>(userData));

  // MO2 Revamped: its pending row was removed meanwhile: the download doesn't start
  if (!isPending(gameName, modID, fileID)) {
    log::debug("the pending download of mod {}, file {} was removed", modID, fileID);
    delete info;
    return;
  }

  QVariantList resultList = resultData.toList();
  if (resultList.length() == 0) {
    removePending(gameName, modID, fileID);
    emit showMessage(tr("No download server available. Please try again later."));
    delete info;
    return;
  }

  const auto servers = m_Host->servers();

  DownloadLogic::sortServers(resultList, servers.getPreferred());

  info->userData["downloadMap"] = resultList;

  const QStringList URLs = DownloadLogic::httpsLinks(resultList);

  // Check before replacing the URLs of a paused download. The user can
  // still resume it by hand if a new link supplies no usable servers.
  if (URLs.isEmpty()) {
    removePending(gameName, modID, fileID);
    emit showMessage(tr("Nexus gave no usable download link for this file."));
    delete info;
    return;
  }

  // MO2 Revamped: the same file, paused in the list (its link may have expired):
  // it resumes from these urls instead of starting again
  std::vector<DownloadLogic::ResumableDownload> resumable;
  for (const DownloadInfo* download : m_ActiveDownloads) {
    resumable.push_back({download->m_FileInfo->modID, download->m_FileInfo->fileID,
                         download->m_FileInfo->gameName, download->m_State});
  }
  const int resumableAt =
      DownloadLogic::findResumable(resumable, modID, fileID, info->gameName, gameName);
  if (resumableAt >= 0) {
    DownloadInfo* download = m_ActiveDownloads[resumableAt];

    removePending(gameName, modID, fileID);
    if (download->isPausedState()) {
      log::debug("resuming the paused download of mod {}, file {} with the new link",
                 modID, fileID);
      download->m_Urls       = URLs;
      download->m_CurrentUrl = 0;
      download->m_FileInfo->userData["downloadMap"] = resultList;
      download->m_FileInfo->nexusKey                = info->nexusKey;
      download->m_FileInfo->nexusExpires            = info->nexusExpires;
      download->m_FileInfo->nexusDownloadUser       = info->nexusDownloadUser;
      // an error state would move on to the next url (see resumeDownloadInt())
      if (download->m_State == STATE_ERROR) {
        download->m_State = STATE_PAUSED;
      }
      resumeDownload(indexByInfo(download));
    } else {
      // resumed by hand meanwhile, or still pausing
      emit showMessage(tr("This file is already in the list (paused or downloading). "
                          "Resume it there."));
    }
    delete info;
    return;
  }

  addDownload(URLs, gameName, modID, fileID, info);
  info->deleteLater();  // createNew() copied the file information
}

void DownloadManager::nxmFileInfoFromMd5Available(QString gameName, QVariant userData,
                                                  QVariant resultData, int requestID)
{
  std::set<int>::iterator idIter = m_RequestIDs.find(requestID);
  if (idIter == m_RequestIDs.end()) {
    return;
  } else {
    m_RequestIDs.erase(idIter);
  }

  DownloadInfo* info = downloadInfoByID(userData.toInt());
  if (info == nullptr || info->m_State != STATE_FETCHINGMODINFO_MD5) {
    // removed while Nexus was asked, as the other answers check
    log::debug("the download of an MD5 answer is gone");
    return;
  }

  // This can come back with multiple results with the same file was uploaded multiple
  // times (for whatever reason)
  auto resultlist = resultData.toList();
  const int chosenIdx = DownloadLogic::chooseMd5Result(resultlist, info->m_FileName);

  // Unable to determine the correct mod / file.  Revert to the old method
  if (chosenIdx < 0) {
    // don't use the normal state set function as we don't want to create a meta file
    info->endQuery();
    queryInfo(m_ActiveDownloads.indexOf(info));
    return;
  }

  QStringList games(m_ManagedGame->validShortNames());
  games += m_ManagedGame->gameShortName();
  const QString gameShortName =
      DownloadLogic::matchGameByNexusName(gameName, games, gameLookup(m_Host), false)
          .value_or(gameName);

  auto match = resultlist[chosenIdx].toMap();
  auto mod   = match.value("mod").toMap();
  if (mod.value("category_id").toInt() <= 0 && info->m_FileInfo->categoryID > 0 &&
      info->m_FileInfo->modID > 0 && mod.value("mod_id").toInt() == info->m_FileInfo->modID &&
      info->m_FileInfo->gameName.compare(gameShortName, Qt::CaseInsensitive) == 0) {
    mod["category_id"] = info->m_FileInfo->categoryID;
    match["mod"] = mod;
  }
  const auto applied = DownloadLogic::applyMd5Result(*info->m_FileInfo, match, gameShortName);

  // If the file description is not present, send another query to get it
  if (applied.descriptionMissing) {
    info->m_RemoteFileName = applied.remoteFileName;
    setState(info, STATE_FETCHINGFILEINFO);
  } else {
    setState(info, STATE_READY);
  }
}

void DownloadManager::nxmRequestFailed(QString gameName, int modID, int fileID,
                                       QVariant userData, int requestID, int errorCode,
                                       const QString& errorString)
{
  std::set<int>::iterator idIter = m_RequestIDs.find(requestID);
  if (idIter == m_RequestIDs.end()) {
    return;
  } else {
    m_RequestIDs.erase(idIter);
  }

  DownloadInfo* userDataInfo = downloadInfoByID(userData.toInt());
  const bool linkRequest     = (userDataInfo == nullptr);
  if (linkRequest) {
    if (auto* pending = qobject_cast<ModRepositoryFileInfo*>(qvariant_cast<QObject*>(userData))) {
      pending->deleteLater();
    }
  } else if (userDataInfo->m_State >= STATE_READY) {
    return;  // the user already stopped the metadata lookup
  }

  int index = 0;

  for (QVector<DownloadInfo*>::iterator iter = m_ActiveDownloads.begin();
       iter != m_ActiveDownloads.end(); ++iter, ++index) {
    DownloadInfo* info = *iter;
    if (info != userDataInfo)
      continue;

    const auto action = DownloadLogic::requestFailedAction(
        info->m_State, info->m_GamesToQuery.count(), info->m_FileInfo->modID, modID);
    // MD5 searches continue until all possible games are done
    if (action == DownloadLogic::RequestFailed::NextGame) {
      info->m_GamesToQuery.pop_front();
      setState(info, STATE_FETCHINGMODINFO_MD5);
      return;
    } else if (action == DownloadLogic::RequestFailed::QueryByName) {
      info->endQuery();
      queryInfo(index);
      emit update(index);
      return;
    }

    if (action != DownloadLogic::RequestFailed::None) {
      // cov-exclude-begin: Remove is for a download before its information was asked for, and a request is in flight only after that
      if (action == DownloadLogic::RequestFailed::Remove) {
        m_ActiveDownloads.erase(iter);
        delete info;
      } else {
        // cov-exclude-end
        setState(info, STATE_READY);
      }
      emit update(index);
      break;
    }
  }

  removePending(gameName, modID, fileID);
  // MO2 Revamped: a refused link is said as such (a request for an nxm link,
  // which has no download yet; 401 is the API key's, not the link's); the rest
  // as before, without the link's key
  const QString safeError = Revamped::safeLog(withoutQuery(errorString));
  switch (DownloadLogic::requestFailureReport(linkRequest, errorCode)) {
  case DownloadLogic::FailureReport::Refused:
    log::warn("Nexus refused the request ({}): {}", errorCode, safeError);
    emit showMessage(tr("Nexus refused the download link (it may have expired). Click "
                        "the download on Nexus again."));
    break;
  case DownloadLogic::FailureReport::AsGiven:
    // the link of another account, or a Premium one: NexusInterface says which
    emit showMessage(safeError);
    break;
  case DownloadLogic::FailureReport::Failed:
    emit showMessage(tr("Failed to request file info from nexus: %1").arg(safeError));
    break;
  }
}

void DownloadManager::replyFinished()
{
  // the download whose reply this is; one already removed has nothing to finish
  int index = -1;
  if (findDownload(sender(), &index) == nullptr) {
    log::debug("a download reply finished after its download was removed");
    return;
  }

  downloadFinished(index);
}

void DownloadManager::downloadFinished(int index)
{
  DownloadInfo* info = nullptr;
  if (index >= 0 && index < m_ActiveDownloads.size()) {
    info = m_ActiveDownloads[index];
  }

  if (info != nullptr && info->m_Reply != nullptr) {
    QNetworkReply* reply          = info->m_Reply;
    // MO2 Revamped: the states set below run events (plugins' callbacks, a
    // message box): a download resumed in one of them that finds its file
    // already complete finishes there and frees this same reply
    const QPointer<QNetworkReply> replyAlive(reply);
    const unsigned int downloadID = info->m_DownloadID;
    const int status              = httpStatus(reply);
    // MO2 Revamped: the last bytes go through the same checks as the rest (see
    // writeData()); a failed write pauses the download, as does a refused link
    bool writeFailed    = false;
    const bool wasOpen  = info->m_Output.isOpen();
    // what is left in the reply, also when no progress was seen (see startDownload())
    if (reply->isOpen() && wasOpen && reply->bytesAvailable() > 0) {
      const QByteArray data = reply->readAll();
      if (acceptReplyData(info, reply) &&
          m_DownloadBudget.write(info->m_Output, reply, data) < data.size()) {
        writeFailed = true;
      }
    }
    m_DownloadBudget.release(reply);
    if (Revamped::DownloadBudget::exceeded(reply)) {
      // A refused resume must not remove the partial file we started with.
      if (info->m_State != STATE_CANCELED && info->m_State != STATE_CANCELING) {
        setState(info, info->m_ResumePos > 0 ? STATE_PAUSING : STATE_CANCELING);
      }
      QMetaObject::invokeMethod(this, [this] {
        emit showMessage(tr("Download stopped. Check the maximum file size and free disk space."));
      }, Qt::QueuedConnection);
    }
    info->m_Output.close();
    if (wasOpen && info->m_Output.error() == QFileDevice::WriteError) {
      // the last buffered bytes are written on closing
      writeFailed = true;
    }
    TaskProgressManager::instance().forgetMe(info->m_TaskProgressId);

    // MO2 Revamped: an expired or foreign link: what was downloaded stays, paused,
    // to resume from a new link (see nxmDownloadURLsAvailable())
    const bool linkRefused = isLinkRefused(status);
    // a resume answered with a whole web page (a captive portal's, a block
    // page) instead of the rest of the file: the partial stays, paused
    const bool webPage = isWebPageOnResume(info, reply);
    // MO2 Revamped: one already canceled (its reply aborted) is no error either;
    // with nothing written yet it was taken for a failed download and retried
    const auto flags = DownloadLogic::finishFlags(info->m_State, writeFailed, linkRefused, webPage);
    const bool canceling       = flags.canceling;
    const bool tellWriteFailed = flags.tellWriteFailed;
    const bool tellLinkRefused = flags.tellLinkRefused;
    const bool tellWebPage     = flags.tellWebPage;
    // the Nexus text only for Nexus' servers
    const bool nexusServer = DownloadLogic::isNexusHost(reply->url().host());
    const QString fileName = info->m_FileName;
    if (flags.pauseFirst) {
      if (linkRefused) {
        log::warn("the server refused the download of \"{}\" (HTTP {}): {}",
                  info->m_FileName, status, Revamped::safeLog(reply->errorString()));
      } else if (webPage) {
        log::warn("download \"{}\": a resume was answered with a {} page",
                  info->m_FileName,
                  reply->header(QNetworkRequest::ContentTypeHeader).toString());
      } else {
        log::error("Unable to write download \"{}\" to drive", info->m_FileName);
      }
      setState(info, STATE_PAUSING);
    }

    bool error = false;
    QString failure;
    // a paused one (its reply aborted by the pause) is no failure either, even
    // with nothing written yet
    if (DownloadLogic::endCanFail(info->m_State, canceling)) {
      const QString contentType =
          reply->header(QNetworkRequest::ContentTypeHeader).toString();
      bool textData = contentType.startsWith("text", Qt::CaseInsensitive);
      if (textData) {
        // MO2 Revamped: the details are for the log
        log::warn("download \"{}\": content type is {}", info->m_FileName, contentType);
        emit showMessage(tr("Nexus sent a web page instead of the file."));
      }
      // MO2 Revamped: a reply that ends "without error" but short of the length
      // the server gave (a connection cut, an HTTP/2 stream reset) isn't the
      // whole file: it goes on from there instead of being taken as done
      const qint64 length = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
      const bool shortRead = DownloadRules::endedShort(
          reply->error() == QNetworkReply::NoError, status, length, info->m_Output.size(),
          info->m_ResumePos);
      if (DownloadRules::endedInError(
              info->m_Output.size(), status, info->m_Stalled, shortRead,
              (reply->error() != QNetworkReply::NoError) &&
                  (reply->error() != QNetworkReply::OperationCanceledError))) {
        if (reply->error() == QNetworkReply::NoError) {
          // what the next look at such a stop needs: Qt calls it no error
          log::warn("download \"{}\" ended early: HTTP {}, {} of {} bytes, from {} "
                    "bytes on, HTTP/2 {}",
                    info->m_FileName, status, info->m_Output.size(),
                    length > 0 ? QString::number(info->m_ResumePos + length)
                               : QStringLiteral("?"),
                    info->m_ResumePos,
                    reply->attribute(QNetworkRequest::Http2WasUsedAttribute).toBool());
        }
        if (reply->error() == QNetworkReply::UnknownContentError) {
          log::warn("download header content length: {} downloaded file size: {}",
                    reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(),
                    info->m_Output.size());
        }
        if (status == 416) {
          // MO2 Revamped: the server refused the range of a resume: the retry
          // starts over
          log::warn("the server refused to resume \"{}\"; it starts over",
                    info->m_FileName);
          if (!QFile::resize(info->m_Output.fileName(), 0)) {
            log::warn("failed to empty {} before downloading it again",
                      info->m_Output.fileName());
          }
        }
        const auto described = DownloadLogic::describeFailure(
            reply->error() == QNetworkReply::NoError, shortRead, info->m_Stalled, status,
            Revamped::safeLog(reply->errorString()), reply->error());
        log::warn("download \"{}\" failed: {}", info->m_FileName, described.logged);
        failure = described.text;
        // MO2 Revamped: kept for the row's tool tip, in words where Qt has none
        // (the log above has the text Qt gave, or the one for no error)
        info->m_LastError = described.lastError;
        error = true;
        setState(info, STATE_ERROR);
      }
    }

    // MO2 Revamped: setState() tells plugins and can run events (a plugin's
    // message box on a failed download, the .meta written on pausing): the
    // download may be deleted meanwhile, or resumed with a new reply. Looked up
    // again after each; this reply is then only closed. A resumed one took the
    // "finished" branch below and renamed its partial file as complete
    const auto stillOurs = [&]() {
      info = downloadInfoByID(downloadID);
      if (info != nullptr && info->m_Reply == reply) {
        return true;
      }
      log::debug("download {} was removed or resumed while it finished", downloadID);
      if (replyAlive) {
        reply->close();
        reply->deleteLater();
      }
      return false;
    };
    if (!stillOurs()) {
      return;
    }

    if (info->m_State == STATE_CANCELING) {
      setState(info, STATE_CANCELED);
    } else if (info->m_State == STATE_PAUSING) {
      setState(info, STATE_PAUSED);
    }
    if (!stillOurs()) {
      return;
    }

    // set once info is deleted below: nothing may read it after that
    bool removed = false;

    // MO2 Revamped: out of automatic retries, a download pauses with what it has
    // (it was deleted, maybe gigabytes of it, after a short network drop)
    const bool outOfRetries = DownloadLogic::outOfRetries(error, info->m_Tries);
    if (outOfRetries) {
      setState(info, STATE_PAUSED);
      if (!stillOurs()) {
        return;
      }
    }

    const auto path = DownloadLogic::finishPath(info->m_State);
    if (path == DownloadLogic::FinishPath::Cancel) {
      emit aboutToUpdate();
      info->m_Output.remove();
      // startDownload() writes one for every download
      QFile::remove(info->m_Output.fileName() + ".meta");
      // where it is now: the signals above reach plugins, which can run events
      const int at = indexByInfo(info);
      delete info;
      info    = nullptr;
      removed = true;
      if (at >= 0) {
        m_ActiveDownloads.erase(m_ActiveDownloads.begin() + at);
      }
      emit update(-1);
    } else if (path == DownloadLogic::FinishPath::Pause) {
      info->m_Output.close();
      createMetaFile(info);
      emit update(index);
    } else {
      QString url = info->m_Urls[info->m_CurrentUrl];
      if (info->m_FileInfo->userData.contains("downloadMap")) {
        if (const auto speed = DownloadLogic::serverSpeed(
                info->m_FileInfo->userData["downloadMap"].toList(), url,
                info->m_StartTime.elapsed() / 1000, info->m_TotalSize,
                info->m_PreResumeSize)) {
          emit downloadSpeed(speed->shortName, speed->bytesPerSecond);
        }
      }

      bool isNexus = info->m_FileInfo->repository == "Nexus";
      // need to change state before changing the file name, otherwise .unfinished is
      // appended
      if (isNexus) {
        setState(info, STATE_FETCHINGMODINFO);
      } else {
        setState(info, STATE_NOFETCH);
      }

      QString newName = nameForUnnamed(reply);
      QString oldName = QFileInfo(info->m_Output).fileName();

      startDisableDirWatcher();
      if (!newName.isEmpty() && (oldName.isEmpty() || info->m_NameIsFallback)) {
        // MO2 Revamped: also one still named "unknown": its headers came
        // before metaDataChanged() was connected (startDownload() runs events
        // first), or it was paused and resumed after a restart. It finished as
        // "unknown", without an extension, and left the list at its next
        // refresh. A free name: another file of that name stays as it is
        info->m_NameIsFallback = false;
        info->setName(getDownloadFileName(newName, true), true);
      } else {
        // MO2 Revamped: a file of that name arrived meanwhile (dropped onto the
        // list while this downloaded): the rename failed and the row pointed at
        // the other file (installing, deleting it). This one gets a free name
        // (this one is still X.unfinished, so any X is another file)
        QString target = m_OutputDirectory + "/" + info->m_FileName;
        if (QFile::exists(target)) {
          target = getDownloadFileName(info->m_FileName, true);
          log::warn("\"{}\" is already in the downloads, the download is saved as \"{}\"",
                    info->m_FileName, QFileInfo(target).fileName());
        }
        info->setName(target, true);  // removes the ".unfinished" extension
      }
      endDisableDirWatcher();

      if (!isNexus) {
        setState(info, STATE_READY);
      }

      emit update(index);
    }
    if (replyAlive) {
      reply->close();
      reply->deleteLater();
    }

    if (!removed) {
      // writing the .meta and renaming the file run events (see
      // endDisableDirWatcher()): the download may have been removed, or
      // resumed with a new reply, meanwhile
      info = downloadInfoByID(downloadID);
    }

    if (info != nullptr && info->m_Reply == reply) {
      // a resume creates a new reply; until then nothing may use this one
      info->m_Reply = nullptr;
    }

    if (info != nullptr && DownloadLogic::willRetry(error, info->m_Tries)) {
      --info->m_Tries;
      // MO2 Revamped: after a pause (2, 10, then 30 seconds), not right away: a
      // short network drop used up the retries in a second. It waits in the
      // error state; one resumed or removed meanwhile is left alone
      const int retryDelay = DownloadRules::retryDelaySeconds(info->m_Tries, AUTOMATIC_RETRIES);
      log::debug("retrying \"{}\" in {} seconds", info->m_FileName, retryDelay);
      QTimer::singleShot(retryDelay * 1000, this, [this, downloadID] {
        DownloadInfo* waiting = downloadInfoByID(downloadID);
        if (waiting != nullptr && waiting->m_State == STATE_ERROR &&
            waiting->m_Reply == nullptr) {
          resumeDownloadInt(indexByInfo(waiting));
        }
      });
    }

    // MO2 Revamped: told once the list is consistent
    if (outOfRetries) {
      emit showMessage(tr("The download stopped after %1 retries: %2. It was paused; "
                          "resume it, or click the download on Nexus again if the link "
                          "expired.")
                           .arg(AUTOMATIC_RETRIES)
                           .arg(failure));
    }
    if (tellLinkRefused) {
      emit showMessage(DownloadLogic::linkRefusedText(nexusServer));
    }
    if (tellWebPage) {
      emit showMessage(tr("Nexus sent a web page instead of the file."));
    }
    if (tellWriteFailed) {
      reportError(tr("Not enough space on the drive, or the file can't be written. The "
                     "download was paused; free some space and resume it.") +
                  "\n\n" + fileName);
    }
  } else {
    log::warn("no download or reply at index {}", index);
  }
}

void DownloadManager::downloadError(QNetworkReply::NetworkError error)
{
  if (error != QNetworkReply::OperationCanceledError) {
    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    log::warn("{} ({})",
              reply != nullptr ? Revamped::safeLog(reply->errorString())
                               : QString("Download error occured"),
              error);
  }
}

void DownloadManager::metaDataChanged()
{
  int index = 0;

  DownloadInfo* info = findDownload(this->sender(), &index);
  if (info != nullptr) {
    // the server answered: the time without data counts from here (it may
    // have waited in Qt's queue for a connection before)
    info->m_LastDataAt = info->m_StartTime.elapsed();
    QNetworkReply* reply = info->m_Reply;
    if (!m_DownloadBudget.checkHeaders(info->m_Output, reply)) {
      QMetaObject::invokeMethod(reply, [reply] { reply->abort(); }, Qt::QueuedConnection);
      return;
    }
    QString newName = nameForUnnamed(reply);
    if (!newName.isEmpty() && (info->m_FileName.isEmpty() || info->m_NameIsFallback)) {
      // MO2 Revamped: a free name. Two nameless links the server names alike
      // (the same link started twice) took the same one: the second rename
      // failed with an error box, or, with the first not yet on disk, both
      // wrote one file. The name is still awaited when the rename failed
      const QString target          = getDownloadFileName(newName, true);
      const unsigned int downloadID = info->m_DownloadID;
      startDisableDirWatcher();
      info->setName(target, true);
      // set before the events below run: a second metaDataChanged() in them took the
      // name just made for a name still awaited, and renamed the file again
      info->m_NameIsFallback =
          info->m_NameIsFallback &&
          info->m_FileName.compare(QFileInfo(target).fileName(), Qt::CaseInsensitive) != 0;
      // MO2 Revamped: opened again before endDisableDirWatcher() runs events: the
      // rename closed the file, and a small file from a fast server that arrived
      // and finished in those events found none to write to. It failed with
      // nothing written, and the file opened afterwards stayed open under the
      // failed download (its retry could not open it)
      const bool reopened = info->m_Output.isOpen() ||
                            info->m_Output.open(QIODevice::WriteOnly | QIODevice::Append);
      endDisableDirWatcher();
      // the events can finish or remove the download
      info = downloadInfoByID(downloadID);
      if (info == nullptr) {
        return;
      }
      refreshAlphabeticalTranslation();
      if (!reopened) {
        reportError(tr("failed to re-open %1").arg(info->m_FileName));
        setState(info, STATE_CANCELING);
      }
    }
  } else {
    log::warn("meta data event for unknown download");
  }
}

void DownloadManager::directoryChanged(const QString&)
{
  if (DownloadManager::m_DirWatcherDisabler == 0)
    refreshList();
}

void DownloadManager::managedGameChanged(MOBase::IPluginGame const* managedGame)
{
  m_ManagedGame = managedGame;
}

void DownloadManager::writeData(DownloadInfo* info)
{
  if (info != nullptr && info->m_Reply != nullptr) {
    QNetworkReply* reply = info->m_Reply;
    // MO2 Revamped: with no file open yet the data stays in the reply (read once
    // it is open, see startDownload()); it was read and thrown away
    if (!info->m_Output.isOpen()) {
      return;
    }
    const QByteArray data = reply->readAll();
    // MO2 Revamped: an error page (an expired link's) isn't the file's
    if (!acceptReplyData(info, reply)) {
      return;
    }
    const qint64 ret = m_DownloadBudget.write(info->m_Output, reply, data);
    if (Revamped::DownloadBudget::exceeded(reply)) {
      QMetaObject::invokeMethod(reply, [reply] { reply->abort(); }, Qt::QueuedConnection);
      return;
    }
    if (ret < data.size()) {
      // MO2 Revamped: paused, not cancelled: cancelling deleted the download
      // (and its file) while this still read it; what was written stays, to
      // resume from once there is room
      const QString fileName = info->m_FileName;

      log::error("Unable to write download \"{}\" to drive (return {})", fileName,
                 ret);

      if (info->m_State == STATE_CANCELING) {
        // it goes anyway
        return;
      }

      setState(info, STATE_PAUSING);
      // finished() pauses it (see downloadFinished())
      reply->abort();

      reportError(tr("Not enough space on the drive, or the file can't be written. The "
                     "download was paused; free some space and resume it.") +
                  "\n\n" + fileName);
    }
  }
}

bool DownloadManager::acceptReplyData(DownloadInfo* info, QNetworkReply* reply)
{
  if (Revamped::DownloadBudget::exceeded(reply)) {
    return false;
  }
  const auto verdict = DownloadRules::classifyReplyData(
      httpStatus(reply), info->m_ResumePos,
      reply->header(QNetworkRequest::ContentTypeHeader).toString());
  if (verdict == DownloadRules::ReplyData::Reject) {
    return false;
  }

  if (verdict == DownloadRules::ReplyData::AcceptRestart) {
    // A header can arrive with the first block without metaDataChanged.
    // Check the whole-file response before touching the previous partial.
    if (!m_DownloadBudget.checkHeaders(info->m_Output, reply)) {
      QMetaObject::invokeMethod(reply, [reply] { reply->abort(); }, Qt::QueuedConnection);
      return false;
    }
    // the server ignored the range of a resume and sends the whole file: it
    // replaces what was there instead of following it
    log::warn("the server sent all of \"{}\" instead of resuming at {} bytes; it "
              "starts over",
              info->m_FileName, info->m_ResumePos);
    const bool emptied = info->m_Output.isOpen()
                             ? (info->m_Output.resize(0) && info->m_Output.seek(0))
                             : QFile::resize(info->m_Output.fileName(), 0);
    if (!emptied) {
      log::warn("failed to empty {} before downloading it again",
                info->m_Output.fileName());
      setState(info, STATE_PAUSING);
      QMetaObject::invokeMethod(reply, [reply] { reply->abort(); }, Qt::QueuedConnection);
      return false;
    }
    info->m_ResumePos = 0;
    reply->setProperty("mo2Offset", qint64(0));
  }
  return true;
}

bool DownloadManager::isWebPageOnResume(const DownloadInfo* info, QNetworkReply* reply)
{
  return DownloadRules::isWebPageOnResume(
      info->m_ResumePos, httpStatus(reply),
      reply->header(QNetworkRequest::ContentTypeHeader).toString());
}

int DownloadManager::indexByArchivePath(const QString& path) const
{
  return DownloadLogic::indexByArchivePath(archiveEntries(), m_OutputDirectory, path);
}
