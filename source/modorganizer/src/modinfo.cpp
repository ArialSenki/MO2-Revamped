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

#include "modinfo.h"
#include "modrules.h"

#include "modinfobackup.h"
#include "modinfoforeign.h"
#include "modinfooverwrite.h"
#include "modinforegular.h"
#include "modinfoseparator.h"

#include "categories.h"
#include "modinfodialog.h"
#include "modlist.h"
#include "organizercore.h"
#include "overwriteinfodialog.h"
#include "thread_utils.h"
#include "versioninfo.h"

#include "shared/appconfig.h"
#include "shared/util.h"
#include <filesystemutilities.h>
#include <iplugingame.h>
#include <log.h>
#include <report.h>
#include <scriptextender.h>
#include <unmanagedmods.h>
#include <versioninfo.h>

#include <QApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QSettings>
#include <algorithm>
#include <execution>
#include <memory>
#include <numeric>

using namespace MOBase;
using namespace MOShared;

const std::set<unsigned int> ModInfo::s_EmptySet;
std::vector<ModInfo::Ptr> ModInfo::s_Collection;
ModInfo::Ptr ModInfo::s_Overwrite;
std::map<QString, unsigned int, MOBase::FileNameComparator> ModInfo::s_ModsByName;
std::map<std::pair<QString, int>, std::vector<unsigned int>> ModInfo::s_ModsByModID;
int ModInfo::s_NextID;
QRecursiveMutex ModInfo::s_Mutex;

QString ModInfo::s_HiddenExt(".mohidden");

namespace
{
// the tests' stand-in for MOShared::shellRemove(); null in the program
ModInfo::Remover g_remover = nullptr;

// A plugin must be able to use the exact same name after a save and reload.
// Silently cleaning it could target another category or create a duplicate.
bool validPluginCategoryName(const QString& name)
{
  return !name.trimmed().isEmpty() && name.isValidUtf16() &&
         !name.contains(QChar::Null) && CategoryFactory::cleanCategoryName(name) == name;
}

void notifyPluginCategoryChange(const ModInfo& mod)
{
  // A plugin can still hold the previous object after a mod list refresh.
  const auto name = mod.internalName();
  if (ModInfo::getByName(name).data() == &mod) {
    emit CategoryFactory::instance().modCategoriesChanged(name);
  }
}
}  // namespace

void ModInfo::setRemoveForTest(Remover remover)
{
  g_remover = remover;
}

bool ModInfo::ByName(const ModInfo::Ptr& LHS, const ModInfo::Ptr& RHS)
{
  return QString::compare(LHS->name(), RHS->name(), Qt::CaseInsensitive) < 0;
}

bool ModInfo::isSeparatorName(const QString& name)
{
  return ModRules::isSeparatorName(name);
}

bool ModInfo::isBackupName(const QString& name)
{
  return ModRules::isBackupName(name);
}

bool ModInfo::isReservedDeviceName(const QString& name)
{
  return ModRules::isReservedDeviceName(name);
}

bool ModInfo::isReservedModName(const QString& name)
{
  QStringList folders;
  const auto* game = qApp->property("managed_game").value<IPluginGame*>();
  if (game != nullptr) {
    folders = game->secondaryDataDirectories().keys();
  }
  return ModRules::isReservedModName(name, folders);
}

QString ModInfo::reservedModNameMessage(const QString& name)
{
  return tr("Mod Organizer uses the name \"%1\" for the game's own files or for "
            "Overwrite, so a mod can't have it. Choose another name.")
      .arg(name.trimmed());
}

ModInfo::Ptr ModInfo::createFrom(const QDir& dir, OrganizerCore& core)
{
  QMutexLocker locker(&s_Mutex);
  ModInfo::Ptr result;

  if (isBackupName(dir.dirName())) {
    result = ModInfo::Ptr(new ModInfoBackup(dir, core));
  } else if (isSeparatorName(dir.dirName())) {
    result = Ptr(new ModInfoSeparator(dir, core));
  } else {
    result = ModInfo::Ptr(new ModInfoRegular(dir, core));
  }
  result->m_Index = s_Collection.size();
  s_Collection.push_back(result);
  return result;
}

ModInfo::Ptr ModInfo::createFromPlugin(const QString& modName, const QString& espName,
                                       const QStringList& bsaNames,
                                       ModInfo::EModType modType, OrganizerCore& core)
{
  QMutexLocker locker(&s_Mutex);
  ModInfo::Ptr result =
      ModInfo::Ptr(new ModInfoForeign(modName, espName, bsaNames, modType, core));
  result->m_Index = s_Collection.size();
  s_Collection.push_back(result);
  return result;
}

ModInfo::Ptr ModInfo::createFromOverwrite(OrganizerCore& core)
{
  QMutexLocker locker(&s_Mutex);
  ModInfo::Ptr overwrite = ModInfo::Ptr(new ModInfoOverwrite(core));
  overwrite->m_Index     = s_Collection.size();
  s_Collection.push_back(overwrite);
  return overwrite;
}

unsigned int ModInfo::getNumMods()
{
  QMutexLocker locker(&s_Mutex);
  return static_cast<unsigned int>(s_Collection.size());
}

ModInfo::Ptr ModInfo::getByIndex(unsigned int index)
{
  QMutexLocker locker(&s_Mutex);

  if (index >= s_Collection.size() && index != ULONG_MAX) {
    throw MyException(tr("invalid mod index: %1").arg(index));
  }
  if (index == ULONG_MAX) {
    // MO2 Revamped: before Overwrite is in the list this read past its end
    const unsigned int overwrite = ModInfo::getIndex("Overwrite");
    if (overwrite >= s_Collection.size()) {
      throw MyException(tr("invalid mod index: %1").arg(index));
    }
    return s_Collection[overwrite];
  }
  return s_Collection[index];
}

std::vector<ModInfo::Ptr> ModInfo::getByModID(QString game, int modID)
{
  QMutexLocker locker(&s_Mutex);

  const auto match = s_ModsByModID.find({game.toCaseFolded(), modID});
  if (match == s_ModsByModID.end()) {
    return {};
  }

  std::vector<ModInfo::Ptr> result;
  result.reserve(match->second.size());
  for (auto index : match->second) {
    result.push_back(getByIndex(index));
  }

  return result;
}

ModInfo::Ptr ModInfo::getByName(const QString& name)
{
  QMutexLocker locker(&s_Mutex);

  // MO2 Revamped: a missing name gave UINT_MAX and indexed past the end
  const unsigned int index = ModInfo::getIndex(name);
  if (index >= s_Collection.size()) {
    return nullptr;
  }

  return s_Collection[index];
}

bool ModInfo::deleteFolder(unsigned int index)
{
  QMutexLocker locker(&s_Mutex);

  if (index >= s_Collection.size()) {
    throw Exception(tr("remove: invalid mod index %1").arg(index));
  }

  ModInfo::Ptr modInfo = s_Collection[index];
  if (!modInfo->isRegular()) {
    return true;
  }

  // Windows reports success when a file in use is skipped, and uibase's
  // shellDelete() deletes for good where there is no Recycle Bin; a mod half
  // gone would come back at the next refresh with part of its files
  const auto remove = g_remover != nullptr ? g_remover : &MOShared::shellRemove;
  const auto removal =
      remove({modInfo->absolutePath()}, true, QApplication::activeWindow());
  if (!removal.removed()) {
    // not when the user said no to Windows' "delete for good?"
    if (!removal.aborted) {
      reportError(
          tr("\"%1\" couldn't be removed. Close programs using its files and try again.")
              .arg(modInfo->name()));
    }
    return false;
  }
  return true;
}

void ModInfo::forgetMod(unsigned int index)
{
  QMutexLocker locker(&s_Mutex);

  if (index >= s_Collection.size()) {
    throw Exception(tr("remove: invalid mod index %1").arg(index));
  }

  s_Collection.erase(s_Collection.begin() + index);

  // the name and Nexus id maps are rebuilt from the collection
  updateIndices();
}

void ModInfo::forgetMods(const QStringList& names)
{
  QMutexLocker locker(&s_Mutex);

  std::set<QString, MOBase::FileNameComparator> gone(names.begin(), names.end());
  const auto first = std::remove_if(s_Collection.begin(), s_Collection.end(),
                                    [&gone](const ModInfo::Ptr& mod) {
                                      return mod->isRegular() &&
                                             gone.contains(mod->name());
                                    });
  s_Collection.erase(first, s_Collection.end());

  // the name and Nexus id maps are rebuilt from the collection
  updateIndices();
}

unsigned int ModInfo::getIndex(const QString& name)
{
  QMutexLocker locker(&s_Mutex);

  std::map<QString, unsigned int>::iterator iter = s_ModsByName.find(name);
  if (iter == s_ModsByName.end()) {
    return UINT_MAX;
  }

  return iter->second;
}

void ModInfo::updateFromDisc(const QString& modsDirectory, OrganizerCore& core,
                             bool displayForeign, std::size_t refreshThreadCount)
{
  TimeThis tt("ModInfo::updateFromDisc()");
  // MO2 Revamped: where the time goes, in one debug line
  QElapsedTimer stage;
  stage.start();
  qint64 tList = 0, tParse = 0, tCreate = 0, tUnmanaged = 0;

  QMutexLocker lock(&s_Mutex);
  s_Collection.clear();
  s_NextID    = 0;
  s_Overwrite = nullptr;

  {  // list all directories in the mod directory and make a mod out of each
    QDir mods(QDir::fromNativeSeparators(modsDirectory));
    mods.setFilter(QDir::Dirs | QDir::NoDotAndDotDot);
    QDirIterator modIter(mods);
    std::vector<QString> modPaths;
    // MO2 Revamped: the listing already carries each folder's creation time
    // (Windows hands it over with the name), so the mods take it from here
    // rather than each asking the disk again; ~300 ms on ~3600 mods cold
    QHash<QString, QDateTime> creationTimes;
    while (modIter.hasNext()) {
      const QFileInfo info = modIter.nextFileInfo();
      if (info.fileName() != QLatin1String(MOShared::ReplacedModsFolder) &&
          info.fileName() != QLatin1String(MOShared::MergingModsFolder)) {
        modPaths.push_back(info.filePath());
        creationTimes.insert(QDir(info.filePath()).absolutePath(), info.birthTime());
      }
    }

    // MO2 Revamped: the meta.ini files are parsed in parallel first. Qt keeps
    // one parsed copy per file while a QSettings has it open and doesn't read
    // an unchanged file again, so the mods made one by one below only look
    // the values up; parsing ~3600 of them on the interface thread took about
    // a second of every refresh and profile switch on a Nolvus list
    tList = stage.restart();
    std::vector<std::unique_ptr<QSettings>> parsed(modPaths.size());
    std::vector<std::size_t> order(modPaths.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::for_each(std::execution::par, order.begin(), order.end(), [&](std::size_t i) {
      parsed[i] = std::make_unique<QSettings>(modPaths[i] + QStringLiteral("/meta.ini"),
                                              QSettings::IniFormat);
      // Qt turns a section's text into values the first time it's read, and
      // reading the mod lists the groups, which does every section: do it here
      parsed[i]->childGroups();
    });

    tParse = stage.restart();
    ModInfoRegular::setKnownCreationTimes(std::move(creationTimes));
    for (const QString& modPath : modPaths) {
      createFrom(QDir(modPath), core);
    }
    ModInfoRegular::setKnownCreationTimes({});
    tCreate = stage.restart();
    ModInfoRegular::logCreateTimes(static_cast<qsizetype>(modPaths.size()));

    std::for_each(std::execution::par, parsed.begin(), parsed.end(), [](auto& settings) {
      settings.reset();
    });
  }

  auto* game     = core.managedGame();
  auto& features = core.pluginContainer().gameFeatures();
  auto unmanaged = features.gameFeature<UnmanagedMods>();
  if (unmanaged != nullptr) {
    for (const QString& modName : unmanaged->mods(!displayForeign)) {
      ModInfo::EModType modType =
          game->DLCPlugins().contains(unmanaged->referenceFile(modName).fileName(),
                                      Qt::CaseInsensitive)
              ? ModInfo::EModType::MOD_DLC
              : (game->CCPlugins().contains(
                     unmanaged->referenceFile(modName).fileName(), Qt::CaseInsensitive)
                     ? ModInfo::EModType::MOD_CC
                     : ModInfo::EModType::MOD_DEFAULT);

      createFromPlugin(unmanaged->displayName(modName),
                       unmanaged->referenceFile(modName).absoluteFilePath(),
                       unmanaged->secondaryFiles(modName), modType, core);
    }
  }

  s_Overwrite = createFromOverwrite(core);
  tUnmanaged  = stage.restart();

  std::sort(s_Collection.begin(), s_Collection.end(), ModInfo::ByName);

  parallelMap(std::begin(s_Collection), std::end(s_Collection), &ModInfo::prefetch,
              refreshThreadCount);

  updateIndices();
  log::debug("mods read: folders {} ms, meta.ini {} ms, mods {} ms, unmanaged {} ms, "
             "prefetch {} ms ({} mods)",
             tList, tParse, tCreate, tUnmanaged, stage.elapsed(), s_Collection.size());
}

bool ModInfo::updateOneFromDisc(const QString& modsDirectory, const QString& name,
                                OrganizerCore& core)
{
  TimeThis tt("ModInfo::updateOneFromDisc()");

  if (name.isEmpty() || name == QLatin1String(MOShared::ReplacedModsFolder) ||
      name == QLatin1String(MOShared::MergingModsFolder) ||
      isBackupName(name) || isSeparatorName(name)) {
    return false;
  }
  const QDir dir(QDir::fromNativeSeparators(modsDirectory) + "/" + name);
  if (!dir.exists()) {
    return false;
  }

  QMutexLocker lock(&s_Mutex);

  // the same folder read before: the new object takes its place; a new one
  // goes where a full read would put it
  auto it = s_ModsByName.find(name);
  // createFrom() adds an object without indexing it: a mod made through
  // createMod() is in the collection under this name but not in the index yet,
  // and a second object for the same folder listed the mod twice
  std::size_t unindexed = s_Collection.size();
  if (it == s_ModsByName.end()) {
    for (std::size_t i = 0; i < s_Collection.size(); ++i) {
      if (s_Collection[i] && s_Collection[i]->isRegular() &&
          s_Collection[i]->internalName() == name) {
        unindexed = i;
        break;
      }
    }
  }
  const std::size_t at = it != s_ModsByName.end() ? it->second : unindexed;
  ModInfo::Ptr fresh;
  if (at < s_Collection.size() && s_Collection[at]->isRegular()) {
    // the old object goes first, as in a full read: what it still had to save
    // is written before the folder is read again, not over it afterwards
    s_Collection[at].reset();
    fresh.reset(new ModInfoRegular(dir, core));
    s_Collection[at] = fresh;
    std::sort(s_Collection.begin(), s_Collection.end(), ModInfo::ByName);
  } else if (it != s_ModsByName.end()) {
    return false;
  } else {
    fresh.reset(new ModInfoRegular(dir, core));
    s_Collection.push_back(fresh);
    std::sort(s_Collection.begin(), s_Collection.end(), ModInfo::ByName);
  }
  fresh->prefetch();
  updateIndices();
  return true;
}

void ModInfo::updateIndices()
{
  s_ModsByName.clear();
  s_ModsByModID.clear();

  for (unsigned int i = 0; i < s_Collection.size(); ++i) {
    QString modName          = s_Collection[i]->internalName();
    QString game             = s_Collection[i]->gameName().toCaseFolded();
    int modID                = s_Collection[i]->nexusId();
    s_Collection[i]->m_Index = i;
    s_ModsByName[modName]    = i;
    s_ModsByModID[std::pair<QString, int>(game, modID)].push_back(i);
  }
}

void ModInfo::updateNexusIndex(const QString& previousGame, int previousID)
{
  QMutexLocker locker(&s_Mutex);
  // A dialog can still hold an object replaced during a refresh.
  const auto index = static_cast<unsigned int>(m_Index);
  if (index >= s_Collection.size() || s_Collection[index].data() != this) {
    return;
  }
  const auto oldKey = std::make_pair(previousGame.toCaseFolded(), previousID);
  const auto newKey = std::make_pair(gameName().toCaseFolded(), nexusId());
  if (oldKey == newKey) {
    return;
  }
  auto old = s_ModsByModID.find(oldKey);
  if (old == s_ModsByModID.end() || std::erase(old->second, index) == 0) {
    return;  // newly created mod, not indexed yet
  }
  if (old->second.empty()) {
    s_ModsByModID.erase(old);
  }
  auto& entries = s_ModsByModID[newKey];
  entries.insert(std::lower_bound(entries.begin(), entries.end(), index), index);
}

ModInfo::ModInfo(OrganizerCore& core) : m_PrimaryCategory(-1), m_Core(core) {}

bool ModInfo::checkAllForUpdate(PluginContainer* pluginContainer, QObject* receiver)
{
  bool updatesAvailable = true;

  QDateTime earliest = QDateTime::currentDateTimeUtc();
  QDateTime latest   = QDateTime::fromMSecsSinceEpoch(0);
  std::set<QString> games;
  for (auto mod : s_Collection) {
    if (mod->canBeUpdated()) {
      if (mod->getLastNexusUpdate() < earliest)
        earliest = mod->getLastNexusUpdate();
      if (mod->getLastNexusUpdate() > latest)
        latest = mod->getLastNexusUpdate();
      games.insert(mod->gameName().toLower());
    }
  }

  // Detect invalid source games
  for (auto itr = games.begin(); itr != games.end();) {
    auto gamePlugins        = pluginContainer->plugins<IPluginGame>();
    IPluginGame* gamePlugin = qApp->property("managed_game").value<IPluginGame*>();
    for (auto plugin : gamePlugins) {
      if (plugin != nullptr &&
          plugin->gameShortName().compare(*itr, Qt::CaseInsensitive) == 0) {
        gamePlugin = plugin;
        break;
      }
    }
    if (gamePlugin != nullptr && gamePlugin->gameNexusName().isEmpty()) {
      log::warn("{}", tr("The update check has found a mod with a Nexus ID and source "
                         "game of %1, but this game is not a valid Nexus source.")
                          .arg(gamePlugin->gameName()));
      itr = games.erase(itr);
    } else {
      ++itr;
    }
  }

  if (latest < QDateTime::currentDateTimeUtc().addMonths(-1)) {
    std::set<std::pair<QString, int>> organizedGames;
    for (auto mod : s_Collection) {
      if (mod->canBeUpdated() &&
          mod->getLastNexusUpdate() < QDateTime::currentDateTimeUtc().addMonths(-1)) {
        organizedGames.insert(
            std::make_pair<QString, int>(mod->gameName().toLower(), mod->nexusId()));
      }
    }

    if (organizedGames.empty()) {
      log::info("{}",
                tr("All of your mods have been checked recently. We restrict update "
                   "checks to help preserve your available API requests."));
      updatesAvailable = false;
    } else {
      log::info("{}", tr("You have mods that haven't been checked within the last "
                         "month using the new API. These mods must be checked before "
                         "we can use the bulk update API. "
                         "This will consume significantly more API requests than "
                         "usual. You will need to rerun the update check once complete "
                         "in order to parse the remaining mods."));
    }

    for (auto game : organizedGames)
      NexusInterface::instance().requestUpdates(game.second, receiver, QVariant(),
                                                game.first, QString());
  } else if (earliest < QDateTime::currentDateTimeUtc().addMonths(-1)) {
    for (auto gameName : games)
      NexusInterface::instance().requestUpdateInfo(gameName,
                                                   NexusInterface::UpdatePeriod::MONTH,
                                                   receiver, QVariant(true), QString());
  } else if (earliest < QDateTime::currentDateTimeUtc().addDays(-7)) {
    for (auto gameName : games)
      NexusInterface::instance().requestUpdateInfo(
          gameName, NexusInterface::UpdatePeriod::MONTH, receiver, QVariant(false),
          QString());
  } else if (earliest < QDateTime::currentDateTimeUtc().addDays(-1)) {
    for (auto gameName : games)
      NexusInterface::instance().requestUpdateInfo(
          gameName, NexusInterface::UpdatePeriod::WEEK, receiver, QVariant(false),
          QString());
  } else {
    for (auto gameName : games)
      NexusInterface::instance().requestUpdateInfo(
          gameName, NexusInterface::UpdatePeriod::DAY, receiver, QVariant(false),
          QString());
  }

  return updatesAvailable;
}

std::set<QSharedPointer<ModInfo>> ModInfo::filteredMods(QString gameName,
                                                        QVariantList updateData,
                                                        bool addOldMods,
                                                        bool markUpdated)
{
  // MO2 Revamped: runs on a worker thread; a refresh clears the collection
  QMutexLocker locker(&s_Mutex);
  std::set<QSharedPointer<ModInfo>> finalMods;
  for (QVariant result : updateData) {
    QVariantMap update = result.toMap();
    std::copy_if(s_Collection.begin(), s_Collection.end(),
                 std::inserter(finalMods, finalMods.end()),
                 [=](QSharedPointer<ModInfo> info) -> bool {
                   if (info->nexusId() == update["mod_id"].toInt() &&
                       info->gameName().compare(gameName, Qt::CaseInsensitive) == 0)
                     if (info->getLastNexusUpdate().addSecs(-3600) <
                         QDateTime::fromSecsSinceEpoch(
                             update["latest_file_update"].toInt(), Qt::UTC))
                       return true;
                   return false;
                 });
  }

  if (addOldMods)
    for (auto mod : s_Collection)
      if (mod->getLastNexusUpdate() < QDateTime::currentDateTimeUtc().addMonths(-1) &&
          mod->gameName().compare(gameName, Qt::CaseInsensitive) == 0)
        finalMods.insert(mod);

  if (markUpdated) {
    std::set<QSharedPointer<ModInfo>> updates;
    std::copy_if(s_Collection.begin(), s_Collection.end(),
                 std::inserter(updates, updates.end()),
                 [=](QSharedPointer<ModInfo> info) -> bool {
                   if (info->gameName().compare(gameName, Qt::CaseInsensitive) == 0 &&
                       info->canBeUpdated())
                     return true;
                   return false;
                 });
    std::set<QSharedPointer<ModInfo>> diff;
    std::set_difference(updates.begin(), updates.end(), finalMods.begin(),
                        finalMods.end(), std::inserter(diff, diff.end()));
    for (auto skipped : diff) {
      skipped->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
    }
  }
  return finalMods;
}

void ModInfo::manualUpdateCheck(QObject* receiver, std::multimap<QString, int> IDs)
{
  std::vector<QSharedPointer<ModInfo>> mods;
  std::set<std::pair<QString, int>> organizedGames;

  // MO2 Revamped: the mods already taken in a set, not a scan of the list
  // for each one
  std::set<const ModInfo*> matched;
  for (const auto& ID : IDs) {
    for (const auto& matchedMod : getByModID(ID.first, ID.second)) {
      if (matched.insert(matchedMod.data()).second) {
        mods.push_back(matchedMod);
      }
    }
  }
  mods.erase(std::remove_if(mods.begin(), mods.end(),
                            [](ModInfo::Ptr mod) -> bool {
                              return mod->nexusId() <= 0 || !mod->usesNexusRepository();
                            }),
             mods.end());
  for (auto mod : mods) {
    mod->setLastNexusUpdate(QDateTime());
  }

  std::sort(mods.begin(), mods.end(),
            [](QSharedPointer<ModInfo> a, QSharedPointer<ModInfo> b) -> bool {
              return a->getLastNexusUpdate() < b->getLastNexusUpdate();
            });

  if (mods.size()) {
    log::info("Checking updates for {} mods...", mods.size());

    for (auto mod : mods) {
      organizedGames.insert(
          std::make_pair<QString, int>(mod->gameName().toLower(), mod->nexusId()));
    }

    for (auto game : organizedGames) {
      // Only a user-requested check should fetch missing mod categories
      // for optional files. Keep the background API budget unchanged.
      NexusInterface::instance().requestUpdates(
          game.second, receiver, QStringLiteral("manualUpdateCheck"), game.first, QString());
    }
  } else {
    log::info("None of the selected mods can be updated.");
  }
}

void ModInfo::setVersion(const VersionInfo& version)
{
  m_Version = version;
}

void ModInfo::addCategory(const QString& categoryName)
{
  auto& catalog = CategoryFactory::instance();
  if (!catalog.categoriesReadable() || !validPluginCategoryName(categoryName)) {
    return;
  }
  // Plugins pass just the name. Two branches with the same label cannot
  // be distinguished, and neither warrants creating a third category.
  const auto id = catalog.uniqueCategoryID(categoryName);
  if (!id || *id == 0) {
    return;
  }
  const int assigned = *id == -1 ? catalog.addCategory(categoryName, {}, 0) : *id;
  if (assigned > 0 && !m_Categories.contains(assigned)) {
    setCategory(assigned, true);
    if (m_Categories.contains(assigned)) {
      notifyPluginCategoryChange(*this);
    }
  }
}

bool ModInfo::removeCategory(const QString& categoryName)
{
  const auto& catalog = CategoryFactory::instance();
  if (!catalog.categoriesReadable() || !validPluginCategoryName(categoryName)) {
    return false;
  }
  const auto id = catalog.uniqueCategoryID(categoryName);
  if (!id || *id <= 0) {
    return false;
  }
  // categorySet also includes a parent inherited through a child, which
  // removing an explicit assignment cannot clear.
  if (!m_Categories.contains(*id)) {
    return false;
  }
  setCategory(*id, false);
  if (m_Categories.contains(*id)) {
    return false;
  }
  notifyPluginCategoryChange(*this);
  return true;
}

QStringList ModInfo::categories() const
{
  QStringList result;

  CategoryFactory& catFac = CategoryFactory::instance();
  for (int id : m_Categories) {
    // The catalog can be reloaded before the mod list drops removed IDs.
    if (catFac.categoryExists(id)) {
      result.append(catFac.getCategoryNameByID(id));
    }
  }

  return result;
}

bool ModInfo::hasFlag(ModInfo::EFlag flag) const
{
  switch (flag) {
  case FLAG_BACKUP:
    return isBackup();
  case FLAG_SEPARATOR:
    return isSeparator();
  case FLAG_OVERWRITE:
    return isOverwrite();
  case FLAG_FOREIGN:
    return isForeign();
  default:
    break;
  }

  const std::vector<EFlag> flags = getFlags();
  return std::find(flags.begin(), flags.end(), flag) != flags.end();
}

bool ModInfo::hasAnyOfTheseFlags(std::vector<ModInfo::EFlag> flags) const
{
  std::vector<EFlag> modFlags = getFlags();
  for (auto modFlag : modFlags) {
    for (auto flag : flags) {
      if (modFlag == flag) {
        return true;
      }
    }
  }
  return false;
}

bool ModInfo::categorySet(int categoryID) const
{
  for (std::set<int>::const_iterator iter = m_Categories.begin();
       iter != m_Categories.end(); ++iter) {
    if ((*iter == categoryID) ||
        (CategoryFactory::instance().isDescendantOf(*iter, categoryID))) {
      return true;
    }
  }

  return false;
}

bool ModInfo::updatePageOutsideNexus() const
{
  return nexusId() <= 0 && parseCustomURL().isValid();
}

QUrl ModInfo::parseCustomURL() const
{
  if (!hasCustomURL() || url().isEmpty()) {
    return {};
  }

  const auto url = QUrl::fromUserInput(this->url());

  if (!url.isValid()) {
    log::error("mod '{}' has an invalid custom URL", name());
    return {};
  }

  // MO2 Revamped: a web page only. meta.ini can come from a Wabbajack list or
  // a mod archive, and "Visit web page" hands the address to the shell: a
  // file path or \\server\share ran a program or sent the Windows password
  // hash with one click
  const QString scheme = url.scheme().toLower();
  if ((scheme != "http" && scheme != "https") || url.host().isEmpty()) {
    log::warn("mod '{}': custom url '{}' is not a web page, ignored", name(),
              this->url());
    return {};
  }

  return url;
}
