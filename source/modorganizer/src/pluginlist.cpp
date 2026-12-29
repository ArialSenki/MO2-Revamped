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

#include "pluginlist.h"
#include "../../revamped/wine/qtstartup.h"
#include "pluginorder.h"
#include "scopeguard.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"

#include "shared/windows_error.h"
#include <espfile.h>
#include <gameplugins.h>
#include <iplugingame.h>
#include <report.h>
#include <safewritefile.h>
#include <utility.h>
#include <unordered_set>

#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMimeData>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QElapsedTimer>
#include <QTimer>
#include <QThread>
#include <QString>
#include <QStringDecoder>
#include <QtDebug>

#include <algorithm>
#include <ctime>
#include <execution>
#include <iterator>
#include <optional>
#include <stdexcept>

#include "pluginlisthost.h"

using namespace MOBase;
using namespace MOShared;

namespace
{
// MO2 Revamped: a loose plugin's size and NTFS change time, from one open;
// ok is false when the file can't be opened (then its header is read again)
struct LooseStat
{
  uint64_t size   = 0;
  int64_t changed = 0;
  bool ok         = false;
};

LooseStat statLoose(const QString& path)
{
  LooseStat s;
  std::wstring native = QDir::toNativeSeparators(path).toStdWString();
  // a path past MAX_PATH failed every time, and its header was read again on
  // every refresh
  if (native.size() >= MAX_PATH && native.rfind(L"\\\\", 0) != 0) {
    native = L"\\\\?\\" + native;
  }
  HANDLE h = CreateFileW(native.c_str(), FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return s;
  }
  FILE_BASIC_INFO basic{};
  LARGE_INTEGER size{};
  if (GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof(basic)) &&
      GetFileSizeEx(h, &size)) {
    s.size    = static_cast<uint64_t>(size.QuadPart);
    s.changed = basic.ChangeTime.QuadPart;
    s.ok      = true;
  }
  CloseHandle(h);
  return s;
}
}  // namespace

static QString TruncateString(const QString& text)
{
  QString new_text = text;

  if (new_text.length() > 1024) {
    new_text.truncate(1024);
    new_text += "...";
  }

  return new_text;
}

PluginList::PluginList(IPluginListHost& host, QObject* parent)
    : QAbstractItemModel(parent), m_Host(host)
{
  connect(this, SIGNAL(writePluginsList()), this, SLOT(generatePluginIndexes()));
  m_LastCheck.start();
}

PluginList::~PluginList()
{
  m_Refreshed.disconnect_all_slots();
  m_PluginMoved.disconnect_all_slots();
  m_PluginStateChanged.disconnect_all_slots();
}

QString PluginList::getColumnName(int column)
{
  switch (column) {
  case COL_NAME:
    return tr("Name");
  case COL_PRIORITY:
    return tr("Priority");
  case COL_MODINDEX:
    return tr("Mod Index");
  case COL_FLAGS:
    return tr("Flags");
  default:
    return tr("unknown");
  }
}

QString PluginList::getColumnToolTip(int column)
{
  switch (column) {
  case COL_NAME:
    return tr("Name of the plugin");
  case COL_FLAGS:
    return tr("Emblems to highlight things that might require attention.");
  case COL_PRIORITY:
    return tr(
        "Load priority of plugins. The higher, the more \"important\" it is and thus "
        "overwrites data from plugins with lower priority.");
  case COL_MODINDEX:
    return tr("Determines the formids of objects originating from this mods.");
  default:
    return tr("unknown");
  }
}

void PluginList::highlightPlugins(const std::vector<unsigned int>& modIndices,
                                  const MOShared::DirectoryEntry* directoryEntry)
{
  std::vector<unsigned char> selectedPluginRows(m_ESPs.size(), 0);

  if (directoryEntry == nullptr && !modIndices.empty()) {
    log::warn("skipping plugin highlighting because the directory structure is unavailable ({} selected rows)",
              modIndices.size());
  }

  for (auto& modIndex : modIndices) {
    const auto selectedMod = m_Host.modAt(modIndex);
    // MO2 Revamped: a mod enabled before the refresh that adds it (a collection
    // installs and enables mods in a row) has no origin yet; the lookup threw
    if (selectedMod && m_Host.modEnabled(modIndex) && directoryEntry != nullptr &&
        directoryEntry->originExists(selectedMod->internalName.toStdWString())) {
      auto pluginNames = m_ModPluginNameCache.find(modIndex);
      if (pluginNames == m_ModPluginNameCache.end()) {
        QDir dir(selectedMod->absolutePath);
        QStringList plugins = dir.entryList(QStringList() << "*.esp"
                                                          << "*.esm"
                                                          << "*.esl");
        pluginNames = m_ModPluginNameCache.emplace(modIndex, std::move(plugins)).first;
      }
      const auto& plugins = pluginNames->second;
      const MOShared::FilesOrigin& origin =
          directoryEntry->getOriginByName(selectedMod->internalName.toStdWString());
      if (plugins.size() > 0) {
        for (const auto& plugin : plugins) {
          MOShared::FileEntryPtr file = directoryEntry->findFile(plugin.toStdWString());
          if (file && file->getOrigin() != origin.getID()) {
            const auto alternatives = file->getAlternatives();
            if (std::find_if(alternatives.begin(), alternatives.end(),
                             [&](const FileAlternative& element) {
                               return element.originID() == origin.getID();
                             }) == alternatives.end())
              continue;
          }
          std::map<QString, int>::iterator iter = m_ESPsByName.find(plugin);
          if (iter != m_ESPsByName.end()) {
            selectedPluginRows[iter->second] = 1;
          }
        }
      }
    }
  }

  std::vector<int> changedRows;
  for (int row = 0; row < static_cast<int>(m_ESPs.size()); ++row) {
    const bool selected = selectedPluginRows[row] != 0;
    if (m_ESPs[row].modSelected != selected) {
      m_ESPs[row].modSelected = selected;
      changedRows.push_back(row);
    }
  }

  if (changedRows.empty()) {
    return;
  }

  auto emitChangedRange = [this](int firstRow, int lastRow) {
    emit dataChanged(index(firstRow, 0), index(lastRow, columnCount() - 1),
                     {Qt::BackgroundRole});
  };

  int rangeStart = changedRows.front();
  int previousRow = rangeStart;
  for (std::size_t i = 1; i < changedRows.size(); ++i) {
    const int row = changedRows[i];
    if (row == previousRow + 1) {
      previousRow = row;
      continue;
    }

    emitChangedRange(rangeStart, previousRow);
    rangeStart = previousRow = row;
  }
  emitChangedRange(rangeStart, previousRow);
}

void PluginList::refresh(const QString& profileName,
                         const DirectoryEntry& baseDirectory,
                         const QString& lockedOrderFile, bool force)
{
  TimeThis tt("PluginList::refresh()");
  // MO2 Revamped: where a refresh spends its time, in one debug line
  QElapsedTimer stage;
  stage.start();
  qint64 tScan = 0, tHeaders = 0, tRows = 0, tGame = 0, tRelations = 0, tMasters = 0;

  const auto* gamePlugin = m_Host.managedGame();
  if (gamePlugin == nullptr) {
    log::error("Cannot refresh plugin list for profile '{}' (force={}): managed game plugin is unavailable",
               profileName, force);
    return;
  }

  // Plugin contents may change after a refresh, so discard cached scans.
  m_ModPluginNameCache.clear();

  // a forced refresh rebuilds every row: that is a reset, not a layout change.
  // the property keeps nested ChangeBrackets from opening a layout change inside it
  std::optional<ChangeBracket<PluginList>> layoutChange;
  const QVariant wasChanging = property("__aboutToChange");
  auto finishReset           = [this, wasChanging] {
    if (m_ResettingModel) {
      setProperty("__aboutToChange", wasChanging.isValid() && wasChanging.toBool());
      m_ResettingModel = false;
      endResetModel();
    }
  };
  // ends the reset if anything below throws
  Guard resetGuard(finishReset);
  if (force) {
    beginResetModel();
    m_ResettingModel = true;
    setProperty("__aboutToChange", true);
    const QWriteLocker rows(&m_RowsLock);
    m_ESPs.clear();
    m_ESPsByName.clear();
    m_ESPsByExactName.clear();
    m_ESPsByPriority.clear();
  } else {
    layoutChange.emplace(this);
  }

  // errors are reported once the model is consistent again
  QStringList errors;

  QStringList primaryPlugins = gamePlugin->primaryPlugins();
  QStringList enabledPlugins = gamePlugin->enabledPlugins();
  auto gamePlugins           = m_Host.gamePlugins();
  const bool lightPluginsAreSupported =
      gamePlugins ? gamePlugins->lightPluginsAreSupported() : false;
  const bool mediumPluginsAreSupported =
      gamePlugins ? gamePlugins->mediumPluginsAreSupported() : false;
  const bool loadOrderMechanismNone =
      gamePlugin->loadOrderMechanism() == IPluginGame::LoadOrderMechanism::None;

  m_CurrentProfile = profileName;

  std::unordered_map<QString, FileEntryPtr> availablePlugins;
  QStringList archiveCandidates;

  for (FileEntryPtr current : baseDirectory.getFiles()) {
    if (current.get() == nullptr) {
      continue;  // cov-exclude: getFiles() lists the files the register has
    }
    QString filename = ToQString(current->getName());

    if (filename.endsWith(".esp", Qt::CaseInsensitive) ||
        filename.endsWith(".esm", Qt::CaseInsensitive) ||
        filename.endsWith(".esl", Qt::CaseInsensitive)) {
      // MO2 Revamped: a plugin that several mods carry has the spelling of
      // whichever mod the refresh's threads registered first, so with two
      // spellings (Name.esl, name.esl) plugins.txt changed between refreshes.
      // The winning mod's own file decides; only plugins with alternatives
      // are looked up.
      if (!current->getAlternatives().empty()) {
        WIN32_FIND_DATAW data;
        const std::wstring path = current->getFullPath();
        HANDLE find = ::FindFirstFileW(path.c_str(), &data);
        if (find != INVALID_HANDLE_VALUE) {
          ::FindClose(find);
          const QString onDisk = QString::fromWCharArray(data.cFileName);
          if (onDisk.compare(filename, Qt::CaseInsensitive) == 0) {
            filename = onDisk;
          }
        }
      }
      availablePlugins.insert(std::make_pair(filename, current));
    } else if (filename.endsWith(".bsa", Qt::CaseInsensitive) ||
               filename.endsWith(".ba2", Qt::CaseInsensitive)) {
      archiveCandidates.append(filename);
    }
  }

  // MO2 Revamped: the archives sorted by their lower-case name, so a plugin's
  // ("Name*.bsa") are found by a binary search, not by comparing every plugin
  // with every archive
  tScan = stage.restart();
  std::vector<std::pair<QString, QString>> archivesByName;  // lower case, as it is
  archivesByName.reserve(archiveCandidates.size());
  for (const QString& archive : archiveCandidates) {
    archivesByName.emplace_back(archive.toLower(), archive);
  }
  std::sort(archivesByName.begin(), archivesByName.end());

  // MO2 Revamped: the plugins to add, in the order they were always added
  struct NewPlugin
  {
    const QString* filename;
    const FileEntryPtr* entry;
    QString fullPath;
    std::shared_ptr<const PluginHeader> header;
  };
  std::vector<NewPlugin> newPlugins;
  for (const auto& [filename, current] : availablePlugins) {
    if (!m_ESPsByName.contains(filename)) {
      newPlugins.push_back({&filename, &current, ToQString(current->getFullPath()), {}});
    }
  }

  // headers already read for this version of the file come from the cache; the
  // others are read in parallel. Reading them one by one on this thread froze
  // the window for 21 s on a cold disk with ~3850 plugins, and a forced
  // rebuild (every mod toggle) read them all again
  // the size the directory scan saw, or the file's own when it saw none
  const auto sizeOf = [](const NewPlugin& plugin) -> uint64_t {
    const uint64_t known = (*plugin.entry)->getFileSize();
    if (known != MOShared::FileEntry::NoFileSize) {
      return known;
    }
    return static_cast<uint64_t>(QFileInfo(plugin.fullPath).size());
  };
  std::vector<size_t> unread;
  std::vector<uint64_t> sizes(newPlugins.size());
  // MO2 Revamped: the size is asked from the disk only in the games whose load
  // order is the plugins' dates, where MO2 and other tools rewrite those dates
  // and the write time can't tell a changed file. Elsewhere a stat per loose
  // plugin on every refresh cost ~0.15-0.25 s for Nolvus' 3,400 plugins, and
  // the write time tells a changed file (the scan only knows the sizes of
  // files inside archives)
  const auto* game = m_Host.managedGame();
  const bool datedLoadOrder =
      game != nullptr &&
      game->loadOrderMechanism() == IPluginGame::LoadOrderMechanism::FileTime;
  // in those games a loose plugin's change time is compared too: MO2 writes
  // the dates itself, so write time and size alone took a plugin rewritten
  // keeping both (an ESM flag or a master changed by Wrye Bash) for the old one
  std::vector<LooseStat> loose(newPlugins.size());
  for (size_t i = 0; i < newPlugins.size(); ++i) {
    const FILETIME time  = (*newPlugins[i].entry)->getFileTime();
    const uint64_t known = (*newPlugins[i].entry)->getFileSize();
    const bool isLoose   = known == MOShared::FileEntry::NoFileSize;
    if (datedLoadOrder && isLoose) {
      loose[i] = statLoose(newPlugins[i].fullPath);
    }
    auto cached          = m_HeaderCache.find(newPlugins[i].fullPath);
    const auto sameFile  = [&]() {
      if (!isLoose) {
        return cached->second.size == known;
      }
      if (!datedLoadOrder) {
        return true;
      }
      return loose[i].ok && cached->second.size == loose[i].size &&
             cached->second.changed == loose[i].changed;
    };
    if (cached != m_HeaderCache.end() &&
        CompareFileTime(&cached->second.time, &time) == 0 && sameFile() &&
        cached->second.mediumSupported == mediumPluginsAreSupported) {
      newPlugins[i].header = cached->second.header;
    } else {
      sizes[i] = loose[i].ok ? loose[i].size : sizeOf(newPlugins[i]);
      unread.push_back(i);
    }
  }
  if (!unread.empty()) {
    std::for_each(std::execution::par, unread.begin(), unread.end(), [&](size_t i) {
      newPlugins[i].header = std::make_shared<const PluginHeader>(
          readPluginHeader(newPlugins[i].fullPath, mediumPluginsAreSupported));
    });
    for (size_t i : unread) {
      m_HeaderCache[newPlugins[i].fullPath] = {(*newPlugins[i].entry)->getFileTime(),
                                               sizes[i], loose[i].changed,
                                               mediumPluginsAreSupported,
                                               newPlugins[i].header};
    }
  }

  tHeaders = stage.restart();
  // made here and added to the list further down, under the rows' lock
  std::vector<ESPInfo> added;
  added.reserve(newPlugins.size());
  for (const NewPlugin& plugin : newPlugins) {
    const QString& filename     = *plugin.filename;
    const FileEntryPtr& current = *plugin.entry;
    if (!plugin.header->parsed) {
      log::error("failed to parse plugin file {}: {}", plugin.fullPath,
                 plugin.header->error);
    }

    bool forceLoaded = m_Host.forceEnableCoreFiles() &&
                       primaryPlugins.contains(filename, Qt::CaseInsensitive);
    bool forceEnabled  = enabledPlugins.contains(filename, Qt::CaseInsensitive);
    bool forceDisabled = loadOrderMechanismNone && !forceLoaded && !forceEnabled;
    if (!lightPluginsAreSupported && filename.endsWith(".esl", Qt::CaseInsensitive)) {
      forceDisabled = true;
    }

    bool archive = false;
    try {
      FilesOrigin& origin = baseDirectory.getOriginByID(current->getOrigin(archive));

      // name without extension
      QString baseName = QFileInfo(filename).completeBaseName();

      QString iniPath = baseName + ".ini";
      bool hasIni     = baseDirectory.findFile(ToWString(iniPath)).get() != nullptr;
      std::set<QString> loadedArchives;
      const QString prefix = baseName.toLower();
      for (auto it = std::lower_bound(archivesByName.begin(), archivesByName.end(),
                                      std::make_pair(prefix, QString()));
           it != archivesByName.end() && it->first.startsWith(prefix); ++it) {
        loadedArchives.insert(it->second);
      }

      QString originName    = ToQString(origin.getName());
      unsigned int modIndex = m_Host.modIndexOf(originName);
      if (modIndex != UINT_MAX) {
        if (const auto modInfo = m_Host.modAt(modIndex)) {
          originName = modInfo->name;
        }
      }

      added.emplace_back(filename, forceLoaded, forceEnabled, forceDisabled,
                         originName, plugin.fullPath, hasIni, loadedArchives,
                         lightPluginsAreSupported, mediumPluginsAreSupported,
                         *plugin.header);
      added.back().priority = -1;
    }
    // cov-exclude-begin: getOriginByID() throws only for an origin the structure has dropped, and its files go with it
    catch (const std::exception& e) {
      errors.append(tr("failed to update esp info for file %1 (source id: %2), error: %3")
                        .arg(filename)
                        .arg(current->getOrigin(archive))
                        .arg(e.what()));
    }
    // cov-exclude-end
  }

  // MO2 Revamped: by name without case, as m_ESPsByName has them: a plugin
  // whose file differs only in case from the known name stays
  std::unordered_set<QString> available;
  for (const auto& [filename, current] : availablePlugins) {
    available.insert(filename.toLower());
  }
  // MO2 Revamped: without a reset, the rows a disabled mod's plugins leave
  // shift the ones after them. The persistent indexes (the view's selection
  // and current row, the sort proxy's mapping) follow their plugin by name;
  // they kept their row number and pointed at another plugin, which Space or
  // the context menu then changed.
  QModelIndexList persistent;
  QStringList persistentNames;
  if (!force) {
    persistent = persistentIndexList();
    persistentNames.reserve(persistent.size());
    for (const QModelIndex& idx : persistent) {
      const int row = idx.row();
      persistentNames.append(row >= 0 && row < static_cast<int>(m_ESPs.size())
                                 ? m_ESPs[row].name
                                 : QString());
    }
  }

  // the rows change shape in one step for the other threads: the new plugins
  // come in, the ones no longer there leave, and the indexes by name follow.
  // Between two of these a by-name lookup would find rows that are gone
  size_t rowsBefore = 0;
  {
    const QWriteLocker rows(&m_RowsLock);
    m_ESPs.insert(m_ESPs.end(), std::make_move_iterator(added.begin()),
                  std::make_move_iterator(added.end()));
    added.clear();

    for (const auto& espName : m_ESPsByName) {
      if (!available.contains(espName.first.toLower())) {
        m_ESPs[espName.second].name = "";
      }
    }

    rowsBefore = m_ESPs.size();
    m_ESPs.erase(std::remove_if(m_ESPs.begin(), m_ESPs.end(),
                                [](const ESPInfo& info) -> bool {
                                  return info.name.isEmpty();
                                }),
                 m_ESPs.end());

    fixPriorities();
    rebuildNameIndexes();
  }

  if (!persistent.isEmpty() && m_ESPs.size() != rowsBefore) {
    std::unordered_map<QString, int> rowOf;
    rowOf.reserve(m_ESPs.size());
    for (int row = 0; row < static_cast<int>(m_ESPs.size()); ++row) {
      rowOf.emplace(m_ESPs[row].name, row);
    }
    QModelIndexList moved;
    moved.reserve(persistent.size());
    for (qsizetype i = 0; i < persistent.size(); ++i) {
      const auto it = persistentNames[i].isEmpty() ? rowOf.end()
                                                   : rowOf.find(persistentNames[i]);
      moved.append(it == rowOf.end()
                       ? QModelIndex()
                       : index(it->second, persistent[i].column(), persistent[i].parent()));
    }
    changePersistentIndexList(persistent, moved);
  }

  // functions in GamePlugins will use the IPluginList interface of this, so
  // indices need to work (rebuilt above). priority will be off however
  generatePluginIndexes();
  tRows = stage.restart();

  if (gamePlugins) {
    gamePlugins->readPluginLists(m_Host.gamePluginList());
  }
  tGame = stage.restart();

  fixPrimaryPlugins();
  fixPluginRelationships();
  tRelations = stage.restart();

  testMasters();
  tMasters = stage.restart();

  updateIndices();

  readLockedOrderFrom(lockedOrderFile);

  if (force) {
    finishReset();
  } else {
    layoutChange->finish();
  }

  // cov-exclude-begin: the errors come from the catch above
  for (const auto& error : errors) {
    m_Host.reportError(error);
  }
  // cov-exclude-end

  refreshLoadOrder();
  if (!m_ESPs.empty()) {
    emit dataChanged(index(0, 0),
                     index(static_cast<int>(m_ESPs.size()) - 1,
                           columnCount() - 1));
  }

  log::debug("plugin list refresh: files {} ms, headers {} ms, rows {} ms, game's "
             "lists {} ms, relationships {} ms, masters {} ms, rest {} ms ({} plugins)",
             tScan, tHeaders, tRows, tGame, tRelations, tMasters, stage.elapsed(),
             m_ESPs.size());
  m_Refreshed();
}

void PluginList::notifyStatesChanged()
{
  testMasters();
  updateIndices();
  if (!m_ESPs.empty()) {
    emit dataChanged(index(0, 0),
                     index(static_cast<int>(m_ESPs.size()) - 1, columnCount() - 1));
  }
  m_Refreshed();
}

void PluginList::fixPrimaryPlugins()
{
  if (!m_Host.forceEnableCoreFiles()) {
    return;
  }

  // This function ensures that the primary plugins are first and in the correct order
  QStringList primaryPlugins = m_Host.managedGame()->primaryPlugins();
  int prio                   = 0;
  bool somethingChanged      = false;
  for (QString plugin : primaryPlugins) {
    std::map<QString, int>::iterator iter = m_ESPsByName.find(plugin);
    // Plugin is present?
    if (iter != m_ESPsByName.end()) {
      if (prio != m_ESPs[iter->second].priority) {
        // Priority is wrong! Fix it!
        int newPrio = prio;
        setPluginPriority(iter->second, newPrio, true /* isForced */);
        somethingChanged = true;
      }
      prio++;
    }
  }

  if (somethingChanged) {
    writePluginsList();
  }
}

void PluginList::fixPluginRelationships()
{
  TimeThis timer("PluginList::fixPluginRelationships");

  // MO2 Revamped: the rules are in pluginorder.h; the indices are rebuilt (and
  // the view told) once at the end, not after every move
  const bool moved = PluginOrder::fixRelationships(
      m_ESPs, m_ESPsByPriority, m_ESPsByName, [this](int row, int from, int to) {
        m_PluginMoved(m_ESPs[row].name, from, to);
      });

  if (moved) {
    updateIndices();
    if (!m_ResettingModel) {
      emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
    }
  }
}

void PluginList::fixPriorities()
{
  PluginOrder::normalizePriorities(m_ESPs);
}

void PluginList::enableESP(const QString& name, bool enable)
{
  std::map<QString, int>::iterator iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    auto enabled                 = m_ESPs[iter->second].enabled;
    m_ESPs[iter->second].enabled = (enable && !m_ESPs[iter->second].forceDisabled) ||
                                   m_ESPs[iter->second].forceLoaded ||
                                   m_ESPs[iter->second].forceEnabled;

    emit writePluginsList();
    if (enabled != m_ESPs[iter->second].enabled) {
      pluginStatesChanged({name}, state(name));
    }
  } else {
    m_Host.reportError(tr("Plugin not found: %1").arg(qUtf8Printable(name)));
  }
}

int PluginList::findPluginByPriority(int priority)
{
  for (int i = 0; i < m_ESPs.size(); i++) {
    if (m_ESPs[i].priority == priority) {
      return i;
    }
  }
  log::error("No plugin with priority {}", priority);
  return -1;
}

void PluginList::setEnabled(const QModelIndexList& indices, bool enabled)
{
  QStringList dirty;
  for (auto& idx : indices) {
    if (!isValidRow(idx)) {
      continue;
    }
    if (m_ESPs[idx.row()].forceLoaded || m_ESPs[idx.row()].forceEnabled ||
        m_ESPs[idx.row()].forceDisabled)
      continue;
    if (m_ESPs[idx.row()].enabled != enabled) {
      m_ESPs[idx.row()].enabled = enabled;
      dirty.append(m_ESPs[idx.row()].name);
    }
  }
  enabledStatesChanged(dirty, enabled);
}

void PluginList::setEnabledAll(bool enabled)
{
  QStringList dirty;
  for (ESPInfo& info : m_ESPs) {
    if (info.forceLoaded || info.forceEnabled || info.forceDisabled)
      continue;
    if (info.enabled != enabled) {
      info.enabled = enabled;
      dirty.append(info.name);
    }
  }
  enabledStatesChanged(dirty, enabled);
}

bool PluginList::isValidRow(const QModelIndex& idx) const
{
  return idx.isValid() && idx.row() >= 0 && idx.row() < static_cast<int>(m_ESPs.size());
}

void PluginList::enabledStatesChanged(const QStringList& dirty, bool enabled)
{
  if (dirty.isEmpty()) {
    return;
  }

  // what setData does after a check change, once for the whole batch
  emit userToggledPlugins(dirty, enabled);
  refreshLoadOrder();
  emit writePluginsList();
  try {
    pluginStatesChanged(dirty, enabled ? IPluginList::PluginState::STATE_ACTIVE
                                       : IPluginList::PluginState::STATE_INACTIVE);
  } catch (const std::exception& e) {
    log::error("failed to invoke state changed notification: {}", e.what());
  } catch (...) {
    log::error("failed to invoke state changed notification: unknown exception");
  }
  testMasters();
  emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

QModelIndexList PluginList::indicesForNames(const QStringList& names) const
{
  QModelIndexList result;
  for (const auto& name : names) {
    auto iter = m_ESPsByName.find(name);
    if (iter != m_ESPsByName.end()) {
      result.append(index(iter->second, 0));
    }
  }
  return result;
}

void PluginList::sendToPriority(const QModelIndexList& indices, int newPriority,
                                bool finalPriority)
{
  std::vector<int> pluginsToMove;
  for (auto& idx : indices) {
    if (isValidRow(idx) && !m_ESPs[idx.row()].forceLoaded) {
      pluginsToMove.push_back(idx.row());
    }
  }
  if (pluginsToMove.size()) {
    if (finalPriority) {
      newPriority = PluginOrder::dropForFinalPriority(m_ESPs, pluginsToMove, newPriority);
    }
    changePluginPriority(pluginsToMove, newPriority);
  }
}

void PluginList::shiftPluginsPriority(const QModelIndexList& indices, int offset)
{
  // retrieve the plugin index and sort them by priority to avoid issue
  // when moving them
  std::vector<int> allIndex;
  for (auto& idx : indices) {
    // the game's own plugins keep their place, as with a drag or "Send to"
    if (isValidRow(idx) && !m_ESPs[idx.row()].forceLoaded) {
      allIndex.push_back(idx.row());
    }
  }
  std::sort(allIndex.begin(), allIndex.end(), [this, offset](int lhs, int rhs) {
    const int a = m_ESPs[lhs].priority, b = m_ESPs[rhs].priority;
    return offset > 0 ? a > b : a < b;
  });
  allIndex.erase(std::unique(allIndex.begin(), allIndex.end()), allIndex.end());

  // A selected row may be stopped by a master, a child or the end of the
  // list. Keep the following rows on their side of its actual position.
  int boundary = offset > 0 ? rowCount() : -1;
  bool moved   = false;
  for (int row : allIndex) {
    const int old          = m_ESPs[row].priority;
    const qint64 requested = static_cast<qint64>(old) + offset;
    if (requested >= 0 && requested < rowCount()) {
      int target = static_cast<int>(requested);
      target = offset > 0 ? std::min(target, boundary - 1) : std::max(target, boundary + 1);
      if (target != old) {
        setPluginPriority(row, target, false, true);
        moved |= m_ESPs[row].priority != old;
      }
    }
    boundary = m_ESPs[row].priority;
  }
  if (moved) {
    updateIndices();
    emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
  }

  refreshLoadOrder();
  // MO2 Revamped: saved, as a drag or "Send to" saves; a program started
  // outside MO2 (xEdit, LOOT) reads plugins.txt and loadorder.txt
  if (moved) {
    emit writePluginsList();
  }
}

void PluginList::toggleState(const QModelIndexList& indices)
{
  // MO2 Revamped: each plugin flips, in two batches; setEnabled() skips the
  // plugins the game forces on or off, which the checkbox can't change either,
  // and refreshes and saves once instead of once per plugin
  QModelIndexList turnOn, turnOff;
  for (auto& idx : indices) {
    if (!isValidRow(idx)) {
      continue;
    }
    (m_ESPs[idx.row()].enabled ? turnOff : turnOn).append(idx);
  }

  setEnabled(turnOff, false);
  setEnabled(turnOn, true);
}

bool PluginList::isEnabled(const QString& name)
{
  std::map<QString, int>::iterator iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    return m_ESPs[iter->second].enabled;
  } else {
    return false;
  }
}

void PluginList::clearAdditionalInformation()
{
  m_AdditionalInfo.clear();
}

void PluginList::addLootReport(const QString& name, Loot::Plugin plugin)
{
  auto iter = m_ESPsByName.find(name);

  if (iter != m_ESPsByName.end()) {
    m_AdditionalInfo[name].loot = std::move(plugin);
  } else {
    log::warn("failed to associate loot report for \"{}\"", name);
  }
}

bool PluginList::isEnabled(int index)
{
  return m_ESPs.at(index).enabled;
}

void PluginList::readLockedOrderFrom(const QString& fileName)
{
  m_LockedOrder.clear();
  m_LockedOrderUnreadable = false;

  QFile file(fileName);
  if (!file.exists()) {
    // no locked load order, that's ok
    return;
  }

  // MO2 Revamped: read whole; line by line, a read that failed (part of the file held
  // by another program) gave empty lines for ever and MO2 hung, and a file that
  // couldn't be opened read as no locks. Either way the file is left as it is: no
  // save writes the locks read from a part of it over it
  QByteArray content;
  if (file.open(QIODevice::ReadOnly)) {
    content = file.readAll();
  }
  if (!file.isOpen() || file.error() != QFileDevice::NoError) {
    m_LockedOrderUnreadable = true;
    log::error("the locked load order '{}' can't be read: {}",
               QDir::toNativeSeparators(fileName), file.errorString());
    m_Host.reportError(tr("The locked plugin order %1 can't be read. It is left as it "
                          "is; check that no other program has it open.")
                           .arg(QDir::toNativeSeparators(fileName)));
    return;
  }
  file.close();
  QBuffer lines(&content);
  lines.open(QIODevice::ReadOnly);
  int lineNumber = 0;
  while (!lines.atEnd()) {
    QByteArray line = lines.readLine();
    ++lineNumber;

    // Skip empty lines or commented out lines (#)
    if ((line.size() <= 0) || (line.at(0) == '#')) {
      continue;
    }

    // MO2 Revamped: the line's format is in pluginorder.h
    const auto locked = PluginOrder::parseLockedLine(line);
    if (!locked) {
      log::error("locked order file: invalid line #{}: {}", lineNumber,
                 QString::fromUtf8(line).trimmed());
      continue;
    }
    const QString pluginName = locked->name;
    int priority             = locked->priority;

    // Determine the index of the plugin
    auto it = m_ESPsByName.find(pluginName);
    if (it == m_ESPsByName.end()) {
      // Plugin does not exist in the current set of plugins
      m_LockedOrder[pluginName] = priority;
      continue;
    }
    int pluginIndex = it->second;

    // Do not allow locking forced plugins
    if (m_ESPs[pluginIndex].forceLoaded) {
      continue;
    }

    // If the priority is larger than the number of plugins, just keep it locked
    if (priority >= m_ESPsByPriority.size()) {
      m_LockedOrder[pluginName] = priority;
      continue;
    }

    // These are some helper functions for figuring out what is already locked
    auto findLocked = [&](const std::pair<QString, int>& a) {
      return a.second == priority;
    };
    auto alreadyLocked = [&]() {
      return std::find_if(m_LockedOrder.begin(), m_LockedOrder.end(), findLocked) !=
             m_LockedOrder.end();
    };

    // See if we can just set the given priority
    if (!m_ESPs[m_ESPsByPriority.at(priority)].forceLoaded && !alreadyLocked()) {
      m_LockedOrder[pluginName] = priority;
      continue;
    }

    // Find the next higher priority we can set the plugin to
    while (++priority < m_ESPs.size()) {
      if (!m_ESPs[m_ESPsByPriority.at(priority)].forceLoaded && !alreadyLocked()) {
        m_LockedOrder[pluginName] = priority;
        break;
      }
    }

    // See if we walked off the end of the plugin list
    if (priority >= m_ESPs.size()) {
      // I guess go ahead and lock it here at the end of the list?
      m_LockedOrder[pluginName] = priority;
      continue;
    }
  } /* while (!lines.atEnd()) */
}

void PluginList::writeLockedOrder(const QString& fileName) const
{
  if (m_LockedOrderUnreadable) {
    log::warn("the locked load order '{}' couldn't be read, so it isn't written",
              QDir::toNativeSeparators(fileName));
    return;
  }
  SafeWriteFile file(fileName);

  file->resize(0);
  file->write(QString("# This file was automatically generated by Mod Organizer.\r\n")
                  .toUtf8());
  for (auto iter = m_LockedOrder.begin(); iter != m_LockedOrder.end(); ++iter) {
    file->write(QString("%1|%2\r\n").arg(iter->first).arg(iter->second).toUtf8());
  }
  file.commit();
}

bool PluginList::saveTo(const QString& lockedOrderFileName) const
{
  // MO2 Revamped: a list that can't be saved throws (the old file stays and is
  // written again at the next save); that reached the event loop and closed
  // MO2. Each list is tried on its own and the failure is reported
  bool saved       = true;
  auto gamePlugins = m_Host.gamePlugins();
  if (gamePlugins) {
    try {
      gamePlugins->writePluginLists(m_Host.gamePluginList());
    } catch (const std::exception& e) {
      saved = false;
      m_Host.reportError(tr("Failed to save the plugin list: %1").arg(e.what()));
    }
  }

  try {
    writeLockedOrder(lockedOrderFileName);
  } catch (const std::exception& e) {
    saved = false;
    m_Host.reportError(tr("Failed to save the locked plugin order: %1").arg(e.what()));
  }
  return saved;
}

bool PluginList::saveLoadOrder(DirectoryEntry& directoryStructure,
                               QStringList* locked)
{
  const auto* gamePlugin = m_Host.managedGame();
  if (gamePlugin == nullptr) {
    log::debug("Skipping plugin load-order save because no game plugin is managed");
    return true;
  }

  if (gamePlugin->loadOrderMechanism() != IPluginGame::LoadOrderMechanism::FileTime) {
    // nothing to do
    return true;
  }

  log::debug("setting file times on esps");

  // MO2 Revamped: a file that can't be dated no longer stops the others
  bool allDated = true;

  for (ESPInfo& esp : m_ESPs) {
    std::wstring espName         = ToWString(esp.name);
    const FileEntryPtr fileEntry = directoryStructure.findFile(espName);
    if (fileEntry.get() != nullptr) {
      QString fileName;
      bool archive = false;
      int originid = fileEntry->getOrigin(archive);

      fileName = QString("%1\\%2")
                     .arg(QDir::toNativeSeparators(ToQString(
                         directoryStructure.getOriginByID(originid).getPath())))
                     .arg(esp.name);

      ULONGLONG temp = 0;
      temp           = (145731ULL + esp.priority) * 24 * 60 * 60 * 10000000ULL;

      FILETIME newWriteTime;

      newWriteTime.dwLowDateTime  = (DWORD)(temp & 0xFFFFFFFF);
      newWriteTime.dwHighDateTime = (DWORD)(temp >> 32);

      // MO2 Revamped: a plugin already dated for its place isn't opened for
      // writing again; each save opened every plugin of the list (a thousand in
      // a New Vegas list, each one scanned by the antivirus on open)
      WIN32_FILE_ATTRIBUTE_DATA attributes;
      if (::GetFileAttributesExW(ToWString(fileName).c_str(), GetFileExInfoStandard,
                                 &attributes) &&
          ::CompareFileTime(&attributes.ftLastWriteTime, &newWriteTime) == 0) {
        esp.time = newWriteTime;
        fileEntry->setFileTime(newWriteTime);
        continue;
      }

      // MO2 Revamped: only the right to change the date is asked for. Asking to write
      // failed for a plugin that is read-only (archives keep that attribute) or open
      // in another program, and the ones after it kept the order they had
      HANDLE file = ::CreateFileW(
          ToWString(fileName).c_str(), FILE_WRITE_ATTRIBUTES,
          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      const BOOL timeSet = file != INVALID_HANDLE_VALUE &&
                           ::SetFileTime(file, nullptr, nullptr, &newWriteTime);
      const DWORD timeError = ::GetLastError();
      if (file != INVALID_HANDLE_VALUE) {
        ::CloseHandle(file);
      }

      if (!timeSet) {
        log::warn("can't set the file time of '{}', {}", fileName,
                  formatSystemMessage(timeError));
        allDated = false;
        if (locked) {
          locked->append(esp.name);
        }
        continue;
      }

      esp.time = newWriteTime;
      fileEntry->setFileTime(newWriteTime);
    }
  }
  return allDated;
}

QString PluginList::getIndexPriority(int index) const
{
  return m_ESPs[index].index;
}

bool PluginList::isESPLocked(int index) const
{
  return m_LockedOrder.find(m_ESPs.at(index).name) != m_LockedOrder.end();
}

bool PluginList::isForceLoaded(int index) const
{
  return m_ESPs.at(index).forceLoaded;
}

void PluginList::lockESPIndex(int index, bool lock)
{
  if (lock) {
    const auto& plugin = m_ESPs.at(index);
    if (plugin.forceLoaded || !plugin.enabled || plugin.loadOrder < 0) {
      return;
    }
    m_LockedOrder[plugin.name] = plugin.loadOrder;
  } else {
    auto iter = m_LockedOrder.find(getName(index));
    if (iter != m_LockedOrder.end()) {
      m_LockedOrder.erase(iter);
    }
  }
  // the lock icon in the Flags column
  emit dataChanged(this->index(index, 0), this->index(index, columnCount() - 1));
  emit writePluginsList();
}

void PluginList::syncLoadOrder()
{
  int loadOrder = 0;
  for (unsigned int i = 0; i < m_ESPs.size(); ++i) {
    int index = m_ESPsByPriority[i];

    if (m_ESPs[index].enabled) {
      m_ESPs[index].loadOrder = loadOrder++;
    } else {
      m_ESPs[index].loadOrder = -1;
    }
  }
}

void PluginList::refreshLoadOrder()
{
  ChangeBracket<PluginList> layoutChange(this);
  syncLoadOrder();
  // set priorities according to locked load order
  // MO2 Revamped: only the plugins that are there and enabled (MO 2449, PR 2450). A
  // disabled one has no load order: placed anyway, it moved past the plugin now at
  // its place on every refresh and wrote the lists again, and its lock could take the
  // place of an enabled plugin locked to the same number. Its lock is kept
  std::map<int, QString> lockedLoadOrder;
  for (const auto& [name, loadOrder] : m_LockedOrder) {
    const auto found = m_ESPsByName.find(name);
    if (found != m_ESPsByName.end() && m_ESPs[found->second].enabled) {
      lockedLoadOrder[loadOrder] = name;
    }
  }

  int targetPrio       = 0;
  bool savePluginsList = false;
  // this is guaranteed to iterate from lowest key (load order) to highest
  for (auto iter = lockedLoadOrder.begin(); iter != lockedLoadOrder.end(); ++iter) {
    auto nameIter = m_ESPsByName.find(iter->second);
    if (nameIter != m_ESPsByName.end()) {
      // locked esp exists

      // find the location to insert at
      while ((targetPrio < static_cast<int>(m_ESPs.size() - 1)) &&
             (m_ESPs[m_ESPsByPriority[targetPrio]].loadOrder < iter->first)) {
        ++targetPrio;
      }

      if (static_cast<size_t>(targetPrio) >= m_ESPs.size()) {
        continue;  // cov-exclude: the loop above stops at the last row, and the plugin it looks for is one of the rows
      }

      int temp  = targetPrio;
      int index = nameIter->second;
      if (m_ESPs[index].priority != temp) {
        setPluginPriority(index, temp);
        m_ESPs[index].loadOrder = iter->first;
        syncLoadOrder();
        savePluginsList = true;
      }
    }
  }
  if (savePluginsList) {
    emit writePluginsList();
  }
}

int PluginList::timeElapsedSinceLastChecked() const
{
  return m_LastCheck.elapsed();
}

// holds m_RowsLock for reading on any thread but the list's own
class PluginList::OffThreadRead
{
public:
  explicit OffThreadRead(const PluginList& list)
      : m_Lock(QThread::currentThread() != list.thread() ? &list.m_RowsLock : nullptr)
  {
    if (m_Lock != nullptr) {
      m_Lock->lockForRead();
    }
  }
  ~OffThreadRead()
  {
    if (m_Lock != nullptr) {
      m_Lock->unlock();
    }
  }
  OffThreadRead(const OffThreadRead&)            = delete;
  OffThreadRead& operator=(const OffThreadRead&) = delete;

private:
  QReadWriteLock* m_Lock;
};

QStringList PluginList::pluginNames() const
{
  const OffThreadRead reading(*this);
  QStringList result;

  for (const ESPInfo& info : m_ESPs) {
    result.append(info.name);
  }

  return result;
}

IPluginList::PluginStates PluginList::state(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return IPluginList::STATE_MISSING;
  } else {
    return m_ESPs[i].enabled ? IPluginList::STATE_ACTIVE : IPluginList::STATE_INACTIVE;
  }
}

void PluginList::setState(const QString& name, PluginStates state)
{
  auto iter = m_ESPsByName.find(name);
  if (iter != m_ESPsByName.end()) {
    m_ESPs[iter->second].enabled =
        (state == IPluginList::STATE_ACTIVE && !m_ESPs[iter->second].forceDisabled) ||
        m_ESPs[iter->second].forceLoaded || m_ESPs[iter->second].forceEnabled;
  } else {
    // a list names hundreds when its optional mods are off: one line for all
    if (m_missingStates.isEmpty()) {
      QTimer::singleShot(0, this, &PluginList::logMissingStates);
    }
    m_missingStates.append(name);
  }
}

void PluginList::logMissingStates()
{
  if (m_missingStates.isEmpty()) {
    return;  // cov-exclude: the slot is queued when the first name is added, and runs once
  }
  const int count = static_cast<int>(m_missingStates.size());
  QStringList shown = m_missingStates.mid(0, 5);
  if (count > shown.size()) {
    shown << QStringLiteral("...");
  }
  log::warn("{} plugins in the profile's plugin list weren't found (their mods are "
            "missing or inactive): {}",
            count, shown.join(QStringLiteral(", ")));
  log::debug("plugins not found: {}", m_missingStates.join(QStringLiteral(", ")));
  m_missingStates.clear();
}

void PluginList::setLoadOrder(const QStringList& pluginList)
{
  // MO2 Revamped: the rules are in pluginorder.h
  PluginOrder::applyLoadOrder(m_ESPs, m_ESPsByName,
                              std::vector<QString>(pluginList.begin(), pluginList.end()));
  updateIndices();
}

int PluginList::priority(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  return i < 0 ? -1 : m_ESPs[i].priority;
}

bool PluginList::setPriority(const QString& name, int newPriority)
{

  if (newPriority < 0 || newPriority >= static_cast<int>(m_ESPsByPriority.size())) {
    return false;
  }

  auto oldPriority = priority(name);
  if (oldPriority == -1) {
    return false;
  }

  const int rowIndex = findPluginByPriority(oldPriority);
  if (rowIndex < 0 || m_ESPs[rowIndex].forceLoaded) {
    return false;
  }

  // We need to increment newPriority if its above the old one, otherwise the
  // plugin is place right below the new priority.
  if (oldPriority < newPriority) {
    newPriority += 1;
  }
  changePluginPriority({rowIndex}, newPriority);

  return true;
}

int PluginList::loadOrder(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return -1;
  } else {
    return m_ESPs[i].loadOrder;
  }
}

QStringList PluginList::masters(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return QStringList();
  } else {
    QStringList result;
    for (const QString& master : m_ESPs[i].masters) {
      result.append(master);
    }
    return result;
  }
}

QString PluginList::origin(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return QString();
  } else {
    return m_ESPs[i].originName;
  }
}

bool PluginList::hasMasterExtension(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return false;
  } else {
    return m_ESPs[i].hasMasterExtension;
  }
}

bool PluginList::hasLightExtension(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return false;
  } else {
    return m_ESPs[i].hasLightExtension;
  }
}

bool PluginList::isMasterFlagged(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return false;
  } else {
    return m_ESPs[i].isMasterFlagged;
  }
}

bool PluginList::isMediumFlagged(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return false;
  } else {
    return m_ESPs[i].isMediumFlagged;
  }
}

bool PluginList::isLightFlagged(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return false;
  } else {
    return m_ESPs[i].isLightFlagged;
  }
}

bool PluginList::hasNoRecords(const QString& name) const
{
  const OffThreadRead reading(*this);
  const int i = indexOfName(name);
  if (i < 0) {
    return false;
  } else {
    return m_ESPs[i].hasNoRecords;
  }
}

boost::signals2::connection PluginList::onPluginStateChanged(
    const std::function<void(const std::map<QString, PluginStates>&)>& func)
{
  return m_PluginStateChanged.connect(func);
}

void PluginList::pluginStatesChanged(QStringList const& pluginNames,
                                     PluginStates state) const
{
  if (pluginNames.isEmpty()) {
    return;  // cov-exclude: every caller has at least the name it changed
  }
  std::map<QString, IPluginList::PluginStates> infos;
  for (auto& name : pluginNames) {
    infos[name] = state;
  }
  m_PluginStateChanged(infos);
}

boost::signals2::connection
PluginList::onRefreshed(const std::function<void()>& callback)
{
  return m_Refreshed.connect(callback);
}

boost::signals2::connection
PluginList::onPluginMoved(const std::function<void(const QString&, int, int)>& func)
{
  return m_PluginMoved.connect(func);
}

void PluginList::updateIndices()
{
  {
    const QWriteLocker rows(&m_RowsLock);
    rebuildNameIndexes();
  }

  generatePluginIndexes();
}

void PluginList::rebuildNameIndexes()
{
  m_ESPsByName.clear();
  m_ESPsByExactName.clear();
  m_ESPsByExactName.reserve(static_cast<qsizetype>(m_ESPs.size()));
  m_ESPsByPriority.clear();
  m_ESPsByPriority.resize(m_ESPs.size());
  for (unsigned int i = 0; i < m_ESPs.size(); ++i) {
    // cov-exclude-begin: the priorities were all set (0..n-1) by fixPriorities() or applyLoadOrder() before this runs
    if (m_ESPs[i].priority < 0) {
      continue;
    }
    if (m_ESPs[i].priority >= static_cast<int>(m_ESPs.size())) {
      log::error("invalid plugin priority: {}", m_ESPs[i].priority);
      continue;
    }
    // cov-exclude-end
    m_ESPsByName[m_ESPs[i].name]                                 = i;
    m_ESPsByPriority.at(static_cast<size_t>(m_ESPs[i].priority)) = i;
  }
  // from the case-insensitive map, so both give the same plugin for a name
  for (const auto& [name, i] : m_ESPsByName) {
    m_ESPsByExactName.insert(m_ESPs[i].name, i);
  }
}

int PluginList::indexOfName(const QString& name) const
{
  const auto exact = m_ESPsByExactName.constFind(name);
  if (exact != m_ESPsByExactName.constEnd()) {
    return exact.value();
  }
  const auto iter = m_ESPsByName.find(name);
  return iter != m_ESPsByName.end() ? iter->second : -1;
}

void PluginList::generatePluginIndexes()
{
  // Enabling a mod also changes the load order. In that path only the
  // indexes are rebuilt, and a lock would otherwise save a stale slot or -1.
  syncLoadOrder();
  auto gamePlugins = m_Host.gamePlugins();
  const bool lightPluginsSupported =
      gamePlugins ? gamePlugins->lightPluginsAreSupported() : false;
  const bool mediumPluginsSupported =
      gamePlugins ? gamePlugins->mediumPluginsAreSupported() : false;

  PluginOrder::assignIndexes(m_ESPs, m_ESPsByPriority, lightPluginsSupported,
                             mediumPluginsSupported);
  emit esplist_changed();
}

int PluginList::rowCount(const QModelIndex& parent) const
{
  if (!parent.isValid()) {
    return static_cast<int>(m_ESPs.size());
  } else {
    return 0;
  }
}

int PluginList::columnCount(const QModelIndex&) const
{
  return COL_LASTCOLUMN + 1;
}

void PluginList::testMasters()
{
  std::set<QString, FileNameComparator> enabledMasters;
  for (const auto& iter : m_ESPs) {
    if (iter.enabled) {
      enabledMasters.insert(iter.name);
    }
  }

  for (auto& iter : m_ESPs) {
    iter.masterUnset.clear();
    if (iter.enabled) {
      for (const auto& master : iter.masters) {
        if (enabledMasters.find(master) == enabledMasters.end()) {
          iter.masterUnset.insert(master);
        }
      }
    }
  }
}

QVariant PluginList::data(const QModelIndex& modelIndex, int role) const
{
  int index = modelIndex.row();

  if ((role == Qt::DisplayRole) || (role == Qt::EditRole)) {
    return displayData(modelIndex);
  } else if ((role == Qt::CheckStateRole) && (modelIndex.column() == 0)) {
    return checkstateData(modelIndex);
  } else if (role == Qt::ForegroundRole) {
    return foregroundData(modelIndex);
  } else if (role == Qt::BackgroundRole) {
    return backgroundData(modelIndex);
  } else if (role == Qt::FontRole) {
    return fontData(modelIndex);
  } else if (role == Qt::TextAlignmentRole) {
    return alignmentData(modelIndex);
  } else if (role == Qt::ToolTipRole) {
    return tooltipData(modelIndex);
  } else if (role == Qt::UserRole + 1) {
    return iconData(modelIndex);
  }
  return QVariant();
}

QVariant PluginList::displayData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  switch (modelIndex.column()) {
  case COL_NAME:
    return m_ESPs[index].name;

  case COL_PRIORITY:
    return QString::number(m_ESPs[index].priority);

  case COL_MODINDEX:
    return m_ESPs[index].index;

  default:
    return {};
  }
}

QVariant PluginList::checkstateData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  if (m_ESPs[index].forceLoaded || m_ESPs[index].forceEnabled) {
    return Qt::Checked;
  } else if (m_ESPs[index].forceDisabled) {
    return Qt::Unchecked;
  }

  return m_ESPs[index].enabled ? Qt::Checked : Qt::Unchecked;
}

QVariant PluginList::foregroundData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  if ((modelIndex.column() == COL_NAME) && m_ESPs[index].forceLoaded) {
    return QBrush(m_Host.mutedTextColor());
  }

  if ((modelIndex.column() == COL_NAME) && m_ESPs[index].forceDisabled) {
    return QBrush(m_Host.criticalTextColor());
  }

  return {};
}

QVariant PluginList::backgroundData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  if (m_ESPs[index].modSelected) {
    return m_Host.containedHighlightColor();
  }

  return {};
}

QVariant PluginList::fontData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  QFont result;

  // the name says it's a master; the numbers beside it stay plain
  if (modelIndex.column() == COL_NAME &&
      (m_ESPs[index].hasMasterExtension || m_ESPs[index].isMasterFlagged ||
       m_ESPs[index].hasLightExtension))
    result.setWeight(QFont::Bold);
  if (m_ESPs[index].isLightFlagged || m_ESPs[index].hasLightExtension)
    result.setItalic(true);
  else if (m_ESPs[index].isMediumFlagged)
    result.setUnderline(true);

  return result;
}

QVariant PluginList::alignmentData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();

  if (modelIndex.column() != COL_FLAGS) {
    return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
  } else {
    return QVariant(Qt::AlignHCenter | Qt::AlignVCenter);
  }
}

QVariant PluginList::tooltipData(const QModelIndex& modelIndex) const
{
  const int index = modelIndex.row();
  const auto& esp = m_ESPs[index];

  QString toolTip;

  // names, author and description come from files: escape them for rich text
  toolTip += "<b>" + tr("Origin") + "</b>: " + esp.originName.toHtmlEscaped();

  if (esp.forceLoaded) {
    toolTip += "<br><b><i>" +
               tr("This plugin can't be disabled or moved (enforced by the game).") +
               "</i></b>";
  }

  if (esp.forceEnabled) {
    toolTip += "<br><b><i>" +
               tr("This plugin can't be disabled (enforced by the game).") + "</i></b>";
  }

  if (!esp.author.isEmpty()) {
    toolTip += "<br><b>" + tr("Author") + "</b>: " + TruncateString(esp.author).toHtmlEscaped();
  }

  if (esp.description.size() > 0) {
    toolTip +=
        "<br><b>" + tr("Description") + "</b>: " +
        TruncateString(esp.description).toHtmlEscaped();
  }

  if (esp.masterUnset.size() > 0) {
    toolTip +=
        "<br><b>" + tr("Missing Masters") + "</b>: " + "<b>" +
        TruncateString(
            QStringList(esp.masterUnset.begin(), esp.masterUnset.end()).join(", "))
            .toHtmlEscaped() +
        "</b>";
  }

  std::set<QString> enabledMasters;
  std::set_difference(esp.masters.begin(), esp.masters.end(), esp.masterUnset.begin(),
                      esp.masterUnset.end(),
                      std::inserter(enabledMasters, enabledMasters.end()));

  if (!enabledMasters.empty()) {
    toolTip += "<br><b>" + tr("Enabled Masters") +
               "</b>: " +
               TruncateString(SetJoin(enabledMasters, ", ")).toHtmlEscaped();
  }

  if (!esp.archives.empty()) {
    QString archiveString =
        esp.archives.size() < 6
            ? TruncateString(
                  QStringList(esp.archives.begin(), esp.archives.end()).join(", "))
                      .toHtmlEscaped() +
                  "<br>"
            : "";
    toolTip += "<br><b>" + tr("Loads Archives") + "</b>: " + archiveString +
               tr("There are Archives connected to this plugin. Their assets will be "
                  "added to your game, overwriting in case of conflicts following the "
                  "plugin order. Loose files will always overwrite assets from "
                  "Archives. (This flag only checks for Archives from the same mod as "
                  "the plugin)");
  }

  if (esp.hasIni) {
    toolTip += "<br><b>" + tr("Loads INI settings") +
               "</b>: "
               "<br>" +
               tr("There is an ini file connected to this plugin. Its settings will "
                  "be added to your game settings, overwriting in case of conflicts.");
  }

  if (esp.isLightFlagged && !esp.hasLightExtension) {
    QString type = esp.hasMasterExtension ? "ESM" : "ESP";
    toolTip +=
        "<br><br>" +
        tr("This %1 is flagged as a light plugin (ESL). It will adhere to the %1 load "
           "order but the records will be loaded in ESL space (FE/FF). You can have up "
           "to 4096 light plugins in addition to other plugin types.")
            .arg(type);
  } else if (esp.isMediumFlagged && esp.hasMasterExtension) {
    toolTip += "<br><br>" +
               tr("This ESM is flagged as a medium plugin (ESH). It adheres to the ESM "
                  "load order but loads records in ESH space (FD). You can have 256 "
                  "medium plugins in addition to other plugin types.");
  }

  if (esp.isLightFlagged && esp.isMediumFlagged) {
    toolTip +=
        "<br><br>" +
        tr("WARNING: This plugin is both light and medium flagged. "
           "This could indicate that the file was saved improperly "
           "and may have mismatched record references. Use it at your own risk.");
  }

  if (esp.hasNoRecords) {
    toolTip += "<br><br>" + tr("This is a dummy plugin. It contains no records and is "
                               "typically used to load a paired archive file.");
  }

  if (esp.overIndexLimit) {
    auto limits = m_Host.gamePlugins();
    const bool light =
        limits && limits->lightPluginsAreSupported() &&
        (esp.hasLightExtension || esp.isLightFlagged);
    const bool medium =
        limits && limits->mediumPluginsAreSupported() && esp.isMediumFlagged;
    toolTip += "<br><br><b>" +
               (medium ? tr("This plugin is past the game's limit of 256 medium plugins, "
                            "so the game won't load it. Turn off some medium plugins.")
                : light
                    ? tr("This plugin is past the game's limit of 4096 light plugins, "
                         "so the game won't load it. Turn off some light plugins.")
                    : tr("This plugin is past the game's limit of regular plugins, so "
                         "the game won't load it. Turn off some plugins, or use light "
                         "(ESL) versions where a mod has them.")) +
               "</b>";
  }

  if (esp.forceDisabled) {
    auto feature = m_Host.gamePlugins();
    // MO2 Revamped: the condition was inverted
    if (esp.hasLightExtension && !(feature && feature->lightPluginsAreSupported())) {
      toolTip += "<br><br>" + tr("Light plugins (ESL) are not supported by this game.");
    } else {
      toolTip += "<br><br>" +
                 tr("This game doesn't let MO2 choose which plugins load, so this one can't be "
                    "turned on.");
    }
  }

  // additional info
  auto itor = m_AdditionalInfo.find(esp.name);

  if (itor != m_AdditionalInfo.end()) {
    // loot
    toolTip += makeLootTooltip(itor->second.loot);
  }

  return toolTip;
}

QString PluginList::makeLootTooltip(const Loot::Plugin& loot) const
{
  QString s;

  for (auto&& f : loot.incompatibilities) {
    s += "<li>" +
         tr("Incompatible with %1")
             .arg(f.displayName.isEmpty() ? f.name : f.displayName) +
         "</li>";
  }

  for (auto&& m : loot.missingMasters) {
    s += "<li>" + tr("Depends on missing %1").arg(m) + "</li>";
  }

  for (auto&& m : loot.messages) {
    s += "<li>";

    switch (m.type) {
    case log::Warning:
      s += tr("Warning") + ": ";
      break;

    case log::Error:
      s += tr("Error") + ": ";
      break;

    case log::Info:  // fall-through
    case log::Debug:
    default:
      // nothing
      break;
    }

    s += m.text + "</li>";
  }

  for (auto&& d : loot.dirty) {
    s += "<li>" + d.toString(false) + "</li>";
  }

  for (auto&& c : loot.clean) {
    s += "<li>" + c.toString(true) + "</li>";
  }

  if (!s.isEmpty()) {
    s = "<hr>"
        "<ul style=\"margin-top:0px; padding-top:0px; margin-left:15px; "
        "-qt-list-indent: 0;\">" +
        s + "</ul>";
  }

  return s;
}

QVariant PluginList::iconData(const QModelIndex& modelIndex) const
{
  int index = modelIndex.row();

  QVariantList result;

  const auto& esp = m_ESPs[index];

  auto infoItor = m_AdditionalInfo.find(esp.name);

  const AdditionalInfo* info = nullptr;
  if (infoItor != m_AdditionalInfo.end()) {
    info = &infoItor->second;
  }

  if (isProblematic(esp, info)) {
    result.append(":/MO/gui/mainwindow/status/warning.svg");
  }

  if (m_LockedOrder.find(esp.name) != m_LockedOrder.end()) {
    result.append(":/MO/gui/mainwindow/status/locked.svg");
  }

  if (hasInfo(esp, info)) {
    result.append(":/MO/gui/mainwindow/status/info.svg");
  }

  if (esp.hasIni) {
    result.append(":/MO/gui/mainwindow/status/attachment.svg");
  }

  if (!esp.archives.empty()) {
    result.append(":/MO/gui/mainwindow/status/archive-neutral.svg");
  }

  if (esp.isLightFlagged && !esp.hasLightExtension) {
    result.append(":/MO/gui/mainwindow/status/awaiting.svg");
  }

  if (esp.isMediumFlagged) {
    result.append(":/MO/gui/mainwindow/status/plugin-flag.svg");
    if (esp.isLightFlagged) {
      result.append(":/MO/gui/mainwindow/status/warning.svg");
    }
  }

  if (esp.hasNoRecords) {
    result.append(":/MO/gui/mainwindow/status/no-records.svg");
  }

  if (info && !info->loot.dirty.empty()) {
    result.append(":/MO/gui/mainwindow/status/cleanup.svg");
  }

  return result;
}

bool PluginList::isProblematic(const ESPInfo& esp, const AdditionalInfo* info) const
{
  if (esp.masterUnset.size() > 0) {
    return true;
  }

  if (esp.overIndexLimit) {
    return true;
  }

  if (info) {
    if (!info->loot.incompatibilities.empty()) {
      return true;
    }

    if (!info->loot.missingMasters.empty()) {
      return true;
    }
  }

  return false;
}

bool PluginList::hasInfo(const ESPInfo& esp, const AdditionalInfo* info) const
{
  if (info) {
    if (!info->loot.messages.empty()) {
      return true;
    }
  }

  return false;
}

bool PluginList::setData(const QModelIndex& modIndex, const QVariant& value, int role)
{
  if (!isValidRow(modIndex) || modIndex.model() != this ||
      (role == Qt::EditRole && m_ESPs[modIndex.row()].forceLoaded)) {
    return false;
  }
  const QString modName = m_ESPs[modIndex.row()].name;
  IPluginList::PluginStates oldState = state(modName);

  bool result = false;

  if (role == Qt::CheckStateRole) {
    // MO2 Revamped: a plugin the game can't load stays off here too
    m_ESPs[modIndex.row()].enabled = (value.toInt() == Qt::Checked &&
                                      !m_ESPs[modIndex.row()].forceDisabled) ||
                                     m_ESPs[modIndex.row()].forceLoaded ||
                                     m_ESPs[modIndex.row()].forceEnabled;
    m_LastCheck.restart();
    emit dataChanged(modIndex, modIndex);
    emit userToggledPlugins({m_ESPs[modIndex.row()].name},
                            m_ESPs[modIndex.row()].enabled);

    refreshLoadOrder();
    emit writePluginsList();

    result = true;
  } else if (role == Qt::EditRole) {
    if (modIndex.column() == COL_PRIORITY) {
      bool ok         = false;
      int newPriority = value.toInt(&ok);
      if (ok) {
        setPluginPriority(modIndex.row(), newPriority);
        result = true;
      }
      refreshLoadOrder();
      emit writePluginsList();
    }
  }

  IPluginList::PluginStates newState = state(modName);
  if (oldState != newState) {
    try {
      pluginStatesChanged({modName}, newState);
      testMasters();
      emit dataChanged(this->index(0, 0),
                       this->index(rowCount() - 1, columnCount() - 1));
    } catch (const std::exception& e) {
      log::error("failed to invoke state changed notification: {}", e.what());
    } catch (...) {
      log::error("failed to invoke state changed notification: unknown exception");
    }
  }

  return result;
}

QVariant PluginList::headerData(int section, Qt::Orientation orientation,
                                int role) const
{
  if (orientation == Qt::Horizontal) {
    if (role == Qt::DisplayRole) {
      const QString title = getColumnName(section);
      if (mo2r::wine::nativeWine()) {
        // On compact desktops these captions share a pane with the name,
        // switch and sort arrow. Keep the column chooser and tooltips intact.
        if (section == COL_MODINDEX && title == QStringLiteral("\u00cdndice del mod")) {
          return QStringLiteral("\u00cdndice");
        }
        if (section == COL_FLAGS && title == QStringLiteral("Indicadores")) {
          return QCoreApplication::translate("ModList", "Status");
        }
      }
      return title;
    } else if (role == Qt::ToolTipRole) {
      return getColumnToolTip(section);
    }
  }
  return QAbstractItemModel::headerData(section, orientation, role);
}

Qt::ItemFlags PluginList::flags(const QModelIndex& modelIndex) const
{
  int index            = modelIndex.row();
  Qt::ItemFlags result = QAbstractItemModel::flags(modelIndex);

  if (modelIndex.isValid()) {
    if (!m_ESPs[index].forceLoaded && !m_ESPs[index].forceDisabled)
      result |= Qt::ItemIsDragEnabled;
    if (!m_ESPs[index].forceLoaded && !m_ESPs[index].forceEnabled &&
        !m_ESPs[index].forceDisabled)
      result |= Qt::ItemIsUserCheckable;
    if (modelIndex.column() == COL_PRIORITY && !m_ESPs[index].forceLoaded)
      result |= Qt::ItemIsEditable;
    result &= ~Qt::ItemIsDropEnabled;
  } else {
    result |= Qt::ItemIsDropEnabled;
  }

  return result;
}

void PluginList::setPluginPriority(int row, int& newPriority, bool isForced,
                                   bool deferIndices)
{
  // MO2 Revamped: the rules are in pluginorder.h
  const int oldPriority = m_ESPs.at(row).priority;
  const int newPriorityTemp =
      PluginOrder::settledPriority(m_ESPs, m_ESPsByPriority, m_ESPsByName, row, newPriority);

  try {
    if (PluginOrder::applyMove(m_ESPs, m_ESPsByPriority, row, newPriorityTemp)) {
      if (newPriorityTemp < oldPriority) {
        ++newPriority;
      }

      // rows don't move, only priorities change, and the shifted rows can be
      // anywhere in the list; a batch notifies once when it ends
      if (!deferIndices && !m_ResettingModel) {
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
      }
      m_PluginMoved(m_ESPs[row].name, oldPriority, newPriorityTemp);
    }
  }
  // cov-exclude-begin: the rows by priority always match the priorities, so .at() has nothing to refuse
  catch (const std::out_of_range&) {
    m_Host.reportError(tr("failed to restore load order for %1").arg(m_ESPs[row].name));
  }
  // cov-exclude-end

  if (!deferIndices) {
    updateIndices();
  }
}

void PluginList::changePluginPriority(std::vector<int> rows, int newPriority)
{
  ChangeBracket<PluginList> layoutChange(this);

  // past the force-enabled plugins, inside the list (see pluginorder.h)
  newPriority = PluginOrder::batchTarget(m_ESPs, rows, newPriority);

  // MO2 Revamped: the plugins keep their order among themselves, whatever order
  // the selection gives them in. They move by ascending priority (batchTarget
  // sorts only its copy): those above the target go down to it one after another,
  // each pushing the earlier ones up by one; the others go up behind them, each
  // right after where the one before it settled (its masters or the masters'
  // block can hold it lower than asked)
  std::sort(rows.begin(), rows.end(), [this](int a, int b) {
    return m_ESPs[a].priority < m_ESPs[b].priority;
  });
  int upTarget = newPriority;
  for (int row : rows) {
    const bool down = m_ESPs[row].priority < newPriority;
    int request     = down ? newPriority : upTarget;
    // the indices are rebuilt once for the whole batch
    setPluginPriority(row, request, false, true);
    upTarget = down ? std::max(upTarget, newPriority + 1) : m_ESPs[row].priority + 1;
  }
  updateIndices();

  layoutChange.finish();
  refreshLoadOrder();
  emit writePluginsList();
}

bool PluginList::dropMimeData(const QMimeData* mimeData, Qt::DropAction action, int row,
                              int, const QModelIndex& parent)
{
  if (action == Qt::IgnoreAction) {
    return true;
  }

  QByteArray encoded = mimeData->data("application/x-qabstractitemmodeldatalist");
  QDataStream stream(&encoded, QIODevice::ReadOnly);

  std::vector<int> sourceRows;

  while (!stream.atEnd()) {
    int sourceRow, col;
    QMap<int, QVariant> roleDataMap;
    stream >> sourceRow >> col >> roleDataMap;
    if (stream.status() != QDataStream::Ok || sourceRow < 0 || sourceRow >= rowCount()) {
      return false;
    }
    if (col == COL_NAME) {  // only add each row once
      // A refresh while dragging may have put another plugin in this row.
      const auto& plugin = m_ESPs[sourceRow];
      if (roleDataMap.value(Qt::DisplayRole).toString() != plugin.name) {
        return false;
      }
      if (!plugin.forceLoaded && !plugin.forceDisabled) {
        sourceRows.push_back(sourceRow);
      }
    }
  }
  if (sourceRows.empty()) {
    return false;
  }

  if (row == -1) {
    row = parent.row();
  }

  int newPriority;

  if ((row < 0) || (row >= static_cast<int>(m_ESPs.size()))) {
    newPriority = static_cast<int>(m_ESPs.size());
  } else {
    newPriority = m_ESPs[row].priority;
  }
  changePluginPriority(sourceRows, newPriority);

  return false;
}

QModelIndex PluginList::index(int row, int column, const QModelIndex&) const
{
  if ((row < 0) || (row >= rowCount()) || (column < 0) || (column >= columnCount())) {
    return QModelIndex();
  }
  return createIndex(row, column, row);
}

QModelIndex PluginList::parent(const QModelIndex&) const
{
  return QModelIndex();
}

PluginList::ESPInfo::ESPInfo(const QString& name, bool forceLoaded, bool forceEnabled,
                             bool forceDisabled, const QString& originName,
                             const QString& fullPath, bool hasIni,
                             std::set<QString> archives, bool lightSupported,
                             bool mediumSupported, const PluginHeader& header)
    : name(name), fullPath(fullPath), enabled(forceLoaded), forceLoaded(forceLoaded),
      forceEnabled(forceEnabled), forceDisabled(forceDisabled), priority(0),
      loadOrder(-1), originName(originName), hasIni(hasIni),
      archives(archives.begin(), archives.end()), modSelected(false)
{
  if (header.parsed) {
    auto extension     = name.right(3).toLower();
    hasMasterExtension = (extension == "esm");
    hasLightExtension  = (extension == "esl");
    isMasterFlagged    = header.isMaster;
    isLightFlagged     = lightSupported && header.isLight;
    isMediumFlagged    = mediumSupported && header.isMedium;
    hasNoRecords       = header.isDummy;
    author             = header.author;
    description        = header.description;
    masters            = header.masters;
  } else {
    // the parse error is logged by the caller
    hasMasterExtension = false;
    hasLightExtension  = false;
    isMasterFlagged    = false;
    isMediumFlagged    = false;
    isLightFlagged     = false;
    hasNoRecords       = false;
  }
}

// MO2 Revamped: a text of a plugin's header (its author, its description) as UTF-8,
// or, when it isn't valid UTF-8, in Windows' Western code page (1252). Read as
// Latin-1, accents written in UTF-8 and other alphabets came out garbled, and so did
// the quotes and dashes of 0x80-0x9F (upstream PR 2444)
static QString headerText(const std::string& text)
{
  const QByteArray bytes(text.c_str());
  QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
  const QString decoded = utf8.decode(bytes);
  if (!utf8.hasError()) {
    return decoded;
  }
  const int size = ::MultiByteToWideChar(1252, 0, bytes.constData(),
                                         static_cast<int>(bytes.size()), nullptr, 0);
  std::wstring wide(static_cast<std::size_t>(size), L'\0');
  ::MultiByteToWideChar(1252, 0, bytes.constData(), static_cast<int>(bytes.size()),
                        wide.data(), size);
  return QString::fromStdWString(wide);
}

// MO2 Revamped: runs on worker threads; touches nothing but the file
PluginList::PluginHeader PluginList::readPluginHeader(const QString& fullPath,
                                                      bool mediumSupported)
{
  PluginHeader header;
  try {
    ESP::File file(ToWString(fullPath));
    header.isMaster    = file.isMaster();
    header.isLight     = file.isLight(mediumSupported);
    header.isMedium    = file.isMedium();
    header.isDummy     = file.isDummy();
    header.author      = headerText(file.author());
    header.description = headerText(file.description());
    for (auto&& m : file.masters()) {
      header.masters.insert(QString::fromStdString(m));
    }
    header.parsed = true;
  } catch (const std::exception& e) {
    header.error = e.what();
  }
  return header;
}

