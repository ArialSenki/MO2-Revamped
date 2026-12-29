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

#include "profile.h"
#include "legacymoddestinations.h"
#include "modrules.h"

#include "filesystemutilities.h"
#include "game_features.h"
#include "eldenringsavesettings.h"
#include "modinfo.h"
#include "profilehost.h"
#include "registry.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include <bsainvalidation.h>
#include <dataarchives.h>
#include <iplugingame.h>
#include <questionboxmemory.h>
#include <report.h>
#include <safewritefile.h>

#include <QApplication>
#include <QMetaObject>
#include <QMutex>
#include <QSet>
#include <QBuffer>
#include <QDirIterator>
#include <QFile>      // for QFile
#include <QFlags>     // for operator|, QFlags
#include <QIODevice>  // for QIODevice, etc
#include <QMessageBox>
#include <QScopedArrayPointer>
#include <QStringList>  // for QStringList
#include <QtGlobal>     // for qUtf8Printable
#include <log.h>
#include "testerevents.h"

#include <Windows.h>

#include <assert.h>  // for assert
#include <limits.h>  // for UINT_MAX, INT_MAX, etc
#include <stddef.h>  // for size_t
#include <string.h>  // for wcslen

#include <algorithm>  // for max, min
#include <exception>  // for exception
#include <functional>
#include <set>  // for set
#include <stdexcept>
#include <utility>  // for find

using namespace MOBase;
using namespace MOShared;

static void makeIniCopiesWritable(const IPluginGame* game, const QDir& directory);

void Profile::touchFile(QString fileName)
{
  QFile modList(m_Directory.filePath(fileName));
  if (!modList.open(QIODevice::ReadWrite)) {
    throw std::runtime_error(QObject::tr("failed to create %1")
                                 .arg(m_Directory.filePath(fileName))
                                 .toUtf8()
                                 .constData());
  }
}

Profile::Profile(const QString& name, IPluginGame const* gamePlugin,
                 GameFeatures const& gameFeatures, bool useDefaultSettings)
    : m_ModListWriter(std::bind(&Profile::doWriteModlist, this)),
      m_GamePlugin(gamePlugin), m_GameFeatures(gameFeatures)
{
  QString profilesDir = Settings::instance().paths().profiles();
  QDir profileBase(profilesDir);
  QString fixedName = name;
  if (!fixDirectoryName(fixedName)) {
    throw MyException(tr("invalid profile name: %1").arg(qUtf8Printable(name)));
  }

  if (!profileBase.exists() || !profileBase.mkdir(fixedName)) {
    throw MyException(tr("failed to create %1").arg(fixedName).toUtf8().constData());
  }
  QString fullPath = profilesDir + "/" + fixedName;
  m_Directory      = QDir(fullPath);
  m_Settings =
      new QSettings(m_Directory.absoluteFilePath("settings.ini"), QSettings::IniFormat);

  try {
    // create files. Needs to happen after m_Directory was set!
    touchFile("modlist.txt");
    touchFile("archives.txt");

    IPluginGame::ProfileSettings settings =
        IPluginGame::CONFIGURATION | IPluginGame::MODS | IPluginGame::SAVEGAMES;

    if (useDefaultSettings) {
      settings |= IPluginGame::PREFER_DEFAULTS;
    }

    gamePlugin->initializeProfile(fullPath, settings);
    makeIniCopiesWritable(gamePlugin, QDir(fullPath));
    findProfileSettings();

    if (EldenRingSaveSettings::supports(gamePlugin)) {
      const QString mode = EldenRingSaveSettings::normalizeMode(
          Settings::instance().eldenRingDefaultSaveMode());
      const bool useLocalSaves = mode != QLatin1String(EldenRingSaveSettings::GlobalShared);

      if (useLocalSaves && !localSavesEnabled()) {
        if (m_Directory.mkpath("saves")) {
          storeSetting("", "LocalSaves", true);
        }
      } else if (!useLocalSaves && localSavesEnabled()) {
        // Keep any existing profile save files available if the default mode is
        // changed to the global save. The user can still switch back later.
        storeSetting("", "LocalSaves", false);
      }

      if (!EldenRingSaveSettings::writeProfileMode(fullPath, mode)) {
        log::warn("failed to save Elden Ring save mode '{}' for profile '{}'", mode,
                  name);
      }
    }
  } catch (...) {
    // clean up in case of an error
    shellDelete(QStringList(profileBase.absoluteFilePath(fixedName)));
    throw;
  }  // cov-exclude: the compiler gives the brace after a rethrow a line of its own that never runs
  refreshModStatus();
}

Profile::Profile(const QDir& directory, IPluginGame const* gamePlugin,
                 GameFeatures const& gameFeatures)
    : m_Directory(directory), m_GamePlugin(gamePlugin), m_GameFeatures(gameFeatures),
      m_ModListWriter(std::bind(&Profile::doWriteModlist, this))
{
  assert(gamePlugin != nullptr);

  m_Settings =
      new QSettings(directory.absoluteFilePath("settings.ini"), QSettings::IniFormat);

  const bool isEldenRing = EldenRingSaveSettings::supports(gamePlugin);
  const bool hasEldenRingSaveMode =
      isEldenRing &&
      EldenRingSaveSettings::hasProfileMode(directory.absolutePath());
  if (hasEldenRingSaveMode) {
    // A saved Elden Ring route is authoritative. Sync MO2's LocalSaves flag
    // before findProfileSettings() can rename the profile's existing saves.
    const QVariant storedLocalSaves = setting("", "LocalSaves");
    const bool fallbackLocalSaves =
        storedLocalSaves.isValid() ? storedLocalSaves.toBool()
                                   : Settings::instance().profileLocalSaves();
    const QString fallbackMode =
        fallbackLocalSaves ? EldenRingSaveSettings::ProfileIsolated
                           : EldenRingSaveSettings::GlobalShared;
    const QString savedMode = EldenRingSaveSettings::readProfileMode(
        directory.absolutePath(), fallbackMode);
    const bool routeUsesLocalSaves =
        savedMode != QLatin1String(EldenRingSaveSettings::GlobalShared);
    if (!storedLocalSaves.isValid() ||
        storedLocalSaves.toBool() != routeUsesLocalSaves) {
      storeSetting("", "LocalSaves", routeUsesLocalSaves);
    }
  }

  findProfileSettings();

  if (isEldenRing && !hasEldenRingSaveMode) {
    // Older profiles have no explicit route yet. Preserve the result of MO2's
    // existing LocalSaves migration as their initial Elden Ring mode.
    const QString legacyMode =
        localSavesEnabled() ? EldenRingSaveSettings::ProfileIsolated
                            : EldenRingSaveSettings::GlobalShared;
    if (!EldenRingSaveSettings::writeProfileMode(directory.absolutePath(),
                                                 legacyMode)) {
      log::warn("failed to initialize Elden Ring save mode for profile '{}'",
                directory.dirName());
    }
  }

  if (!QFile::exists(m_Directory.filePath("modlist.txt"))) {
    log::warn("missing modlist.txt in {}", directory.path());
    touchFile(m_Directory.filePath("modlist.txt"));
  }

  IPluginGame::ProfileSettings settings = IPluginGame::MODS | IPluginGame::SAVEGAMES;
  gamePlugin->initializeProfile(directory, settings);

  refreshModStatus();
}

Profile::Profile(const QDir& directory, IPluginGame const* gamePlugin,
                 GameFeatures const& gameFeatures, ReadOnly)
    : m_Directory(directory), m_GamePlugin(gamePlugin), m_GameFeatures(gameFeatures),
      m_ModListWriter(std::bind(&Profile::doWriteModlist, this)), m_ReadOnly(true)
{
  assert(gamePlugin != nullptr);

  // MO2 Revamped: the Profiles dialog opened every profile with the constructor
  // above, which repairs and migrates it (saves folders renamed, settings stored,
  // the game plugin's set-up run) and rewrote its modlist.txt for the mods this
  // instance has now; here nothing is written until the user changes something
  m_Settings =
      new QSettings(directory.absoluteFilePath("settings.ini"), QSettings::IniFormat);

  refreshModStatus();
}

Profile::Profile(const Profile& reference)
    : m_Directory(reference.m_Directory),
      m_ModListWriter(std::bind(&Profile::doWriteModlist, this)),
      m_GamePlugin(reference.m_GamePlugin), m_GameFeatures(reference.m_GameFeatures)

{
  m_Settings =
      new QSettings(m_Directory.absoluteFilePath("settings.ini"), QSettings::IniFormat);
  findProfileSettings();
  refreshModStatus();
}

Profile::~Profile()
{
  // A failed timer write no longer has an active timer. Retry it as well
  // as ordinary pending changes while the profile is still intact.
  writeModlistNow(true);
  delete m_Settings;
}

void Profile::findProfileSettings()
{
  if (setting("", "LocalSaves") == QVariant()) {
    if (m_Directory.exists("saves")) {
      if (!QFileInfo(savePath()).isDir()) {
        // A regular file here is neither a save folder nor ours to rename.
        storeSetting("", "LocalSaves", false);
      } else if (!Settings::instance().profileLocalSaves()) {
        m_Directory.rename("saves", "_saves");
        storeSetting("", "LocalSaves", false);
      } else {
        storeSetting("", "LocalSaves", true);
      }
    } else {
      if (QFileInfo(m_Directory.filePath("_saves")).isDir()) {
        const bool restored = Settings::instance().profileLocalSaves() &&
                              m_Directory.rename("_saves", "saves");
        storeSetting("", "LocalSaves", restored);
      } else {
        storeSetting("", "LocalSaves", Settings::instance().profileLocalSaves());
      }
    }
  }

  if (setting("", "LocalSettings") == QVariant()) {
    QString backupFile = getIniFileName() + "_";
    if (m_Directory.exists(backupFile)) {
      storeSetting("", "LocalSettings", true);
      m_Directory.rename(backupFile, getIniFileName());
    } else if (Settings::instance().profileLocalInis()) {
      storeSetting("", "LocalSettings", true);
      enableLocalSettings(true);
    } else {
      storeSetting("", "LocalSettings", false);
    }
  }

  if (setting("", "AutomaticArchiveInvalidation") == QVariant()) {
    auto invalidation = m_GameFeatures.gameFeature<BSAInvalidation>();
    auto dataArchives = m_GameFeatures.gameFeature<DataArchives>();
    bool found        = false;
    if ((invalidation != nullptr) && (dataArchives != nullptr)) {
      for (const QString& archive : dataArchives->archives(this)) {
        if (invalidation->isInvalidationBSA(archive)) {
          found = true;
          break;
        }
      }
    }
    if (found) {
      if (!Settings::instance().profileArchiveInvalidation()) {
        deactivateInvalidation();
      } else {
        storeSetting("", "AutomaticArchiveInvalidation", true);
      }
    } else {
      if (Settings::instance().profileArchiveInvalidation()) {
        activateInvalidation();
      } else {
        storeSetting("", "AutomaticArchiveInvalidation", false);
      }
    }
  }
}

bool Profile::exists() const
{
  return m_Directory.exists();
}

void Profile::writeModlist()
{
  m_ModListWriter.write();
}

bool Profile::writeModlistNow(bool onlyIfPending)
{
  // MO2 Revamped: a write that failed is still pending
  m_ModListWriter.writeImmediately(onlyIfPending && !m_ModListWriteFailed);
  return !m_ModListWriteFailed;
}

void Profile::cancelModlistWrite()
{
  m_ModListWriter.cancel();
}

void Profile::saveModlist(const std::map<int, unsigned int>& order, QByteArray& hash) const
{
  QString fileName = getModlistFileName();
  // SafeWriteFile normally clears the Windows read-only attribute on replace.
  // A protected mod list must stay protected, just as in the legacy preview.
  const QFileInfo target(fileName);
  if (target.exists() && !target.isWritable()) {
    throw MyException(QDir::toNativeSeparators(fileName) + " — " +
                      QString::fromStdWString(formatSystemMessage(ERROR_ACCESS_DENIED)));
  }
  SafeWriteFile file(fileName);

  file->write(QString("# This file was automatically generated by Mod Organizer.\r\n")
                  .toUtf8());
  if (m_ModStatus.empty()) {
    return;
  }

  for (auto iter = order.crbegin(); iter != order.crend(); ++iter) {
    // the priority order was inverted on load so it has to be inverted again
    const auto index     = iter->second;
    ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
    if (!modInfo->hasAutomaticPriority()) {
      if (modInfo->isForeign()) {
        file->write("*");
      } else if (m_ModStatus[index].m_Enabled) {
        file->write("+");
      } else {
        file->write("-");
      }
      // MO2 Revamped: the untranslated name, the one the list is read by;
      // name() is translated for DLC and Creation Club entries
      file->write(modInfo->internalName().toUtf8());
      file->write("\r\n");
    }
  }

  // MO2 Revamped: a failed commit throws and keeps the old file and hash
  file.commitIfDifferent(hash);
}

void Profile::doWriteModlist()
{
  if (!m_Directory.exists())
    return;

  try {
    saveModlist(m_ModIndexByPriority, m_LastModlistHash);
    m_ModListWriteFailed = false;
  } catch (const std::exception& e) {
    m_ModListWriteFailed = true;
    reportError(tr("failed to write mod list: %1").arg(e.what()));
    return;
  }
}

void Profile::createTweakedIniFile()
{
  QString tweakedIni = m_Directory.absoluteFilePath("initweaks.ini");

  if (QFile::exists(tweakedIni) && !shellDeleteQuiet(tweakedIni)) {
    const auto e = GetLastError();
    reportError(tr("failed to update tweaked ini file, wrong settings may be used: %1")
                    .arg(QString::fromStdWString(formatSystemMessage(e))));
    return;
  }

  for (const auto& [priority, index] : m_ModIndexByPriority) {
    if (m_ModStatus[index].m_Enabled) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
      mergeTweaks(modInfo, tweakedIni);
    }
  }

  mergeTweak(getProfileTweaks(), tweakedIni);

  bool error = false;
  if (!MOBase::WriteRegistryValue(L"Archive", L"bInvalidateOlderFiles", L"1",
                                  ToWString(tweakedIni).c_str())) {
    error = true;
  }

  if (error) {
    const auto e = ::GetLastError();
    reportError(tr("failed to create tweaked ini: %1")
                    .arg(QString::fromStdWString(formatSystemMessage(e))));
  }
}

// MO2 Revamped: the game plugin copies the game's INIs into the profile with
// their flags: a read-only Fallout.ini in Documents (New Vegas players set it
// against the launcher) gave a profile copy MO2 couldn't write, and a question
// about it at every start. The profile's own copies are made writable
static void makeIniCopiesWritable(const IPluginGame* game, const QDir& directory)
{
  if (game == nullptr) {
    return;  // cov-exclude: both callers pass the profile's game plugin, which the constructors assert is there
  }
  for (const QString& file : game->iniFiles()) {
    const QString path = directory.filePath(QFileInfo(file).fileName());
    const QFileInfo info(path);
    if (info.exists() && !info.isWritable()) {
      QFile::setPermissions(path, QFile::permissions(path) | QFile::WriteOwner |
                                      QFile::WriteUser);
      log::info("made the profile's copy {} writable", QDir::toNativeSeparators(path));
    }
  }
}

void Profile::fillEmptyGamePrefs()
{
  if (!localSettingsEnabled()) {
    return;
  }

  for (const QString& file : m_GamePlugin->iniFiles()) {
    const QString name = QFileInfo(file).fileName();
    if (!name.contains("prefs", Qt::CaseInsensitive)) {
      continue;
    }

    const QFileInfo local(m_Directory.filePath(name));
    const QFileInfo game(m_GamePlugin->documentsDirectory(), file);
    if (!local.exists() || local.size() != 0 || !game.exists() || game.size() == 0) {
      continue;
    }

    const QString target = local.absoluteFilePath();
    if (!QFile::remove(target) || !QFile::copy(game.absoluteFilePath(), target)) {
      log::warn("could not fill the empty {} from {}", target, game.absoluteFilePath());
      continue;
    }

    // a copy keeps the source's read-only flag, and MO2 needs to write this file
    QFile::setPermissions(target, QFile::permissions(target) | QFile::WriteOwner |
                                      QFile::WriteUser);
    log::info("filled the empty {} from {}", target, game.absoluteFilePath());
  }
}

// static
void Profile::renameModInAllProfiles(const QString& oldName, const QString& newName)
{
  QDir profilesDir(Settings::instance().paths().profiles());
  profilesDir.setFilter(QDir::AllDirs | QDir::NoDotAndDotDot);
  QDirIterator profileIter(profilesDir);
  while (profileIter.hasNext()) {
    profileIter.next();
    QFile modList(profileIter.filePath() + "/modlist.txt");
    if (modList.exists())
      renameModInList(modList, oldName, newName);
    else
      log::warn("Profile has no modlist.txt: {}", profileIter.filePath());

    // the programs that save new files to it follow it
    QSettings settings(profileIter.filePath() + "/settings.ini", QSettings::IniFormat);
    settings.beginGroup("custom_overwrites");
    for (const QString& key : settings.allKeys()) {
      if (settings.value(key).toString().compare(oldName, Qt::CaseInsensitive) == 0) {
        settings.setValue(key, newName);
      }
    }
    settings.endGroup();
    settings.sync();
  }
}

// static
void Profile::renameModInList(QFile& modList, const QString& oldName,
                              const QString& newName)
{
  if (!modList.open(QIODevice::ReadOnly)) {
    reportError(tr("failed to open %1").arg(modList.fileName()));
    return;
  }

  // MO2 Revamped: read whole first. A read that failed (part of the file another
  // program locked, a drive or a cloud folder that stopped answering) gave empty
  // lines for ever and MO2 hung; a list read in part is never written back
  QByteArray content = modList.readAll();
  const bool read    = modList.error() == QFileDevice::NoError;
  modList.close();
  if (!read) {
    reportError(tr("The mod list %1 can't be read. Check that it exists and that no "
                   "other program has it open.")
                    .arg(QDir::toNativeSeparators(modList.fileName())));
    return;
  }

  QBuffer inBuffer(&content);
  inBuffer.open(QIODevice::ReadOnly);
  QBuffer outBuffer;
  outBuffer.open(QIODevice::WriteOnly);

  int renamed = 0;
  while (!inBuffer.atEnd()) {
    const QByteArray line = inBuffer.readLine();
    const auto entry = line.trimmed();
    if (entry.isEmpty() || entry.startsWith('#')) {
      outBuffer.write(line);
      continue;
    }

    // Match refreshModStatus(): a legacy line without a marker names an
    // enabled mod. Dropping its first character could rename a different mod.
    const bool marked = entry.startsWith('+') || entry.startsWith('-') ||
                        entry.startsWith('*');
    const QString modName = QString::fromUtf8(marked ? entry.mid(1).trimmed() : entry);
    if (modName.isEmpty()) {
      log::warn("mod list contained invalid data: missing mod name");
    }
    if (modName.isEmpty() || modName.compare(oldName, Qt::CaseInsensitive) != 0) {
      outBuffer.write(line);
      continue;
    }

    // An explicit '+' also keeps a new name starting with '#' or '-' enabled.
    outBuffer.putChar(marked ? entry.at(0) : '+');
    outBuffer.write(newName.toUtf8());
    if (line.endsWith("\r\n")) {
      outBuffer.write("\r\n");
    } else if (line.endsWith('\n')) {
      outBuffer.putChar('\n');
    }
    ++renamed;
  }

  if (renamed) {
    // MO2 Revamped: through a temporary file, as doWriteModlist() does; opening
    // it for writing emptied the list first, and a failed write left it so
    try {
      SafeWriteFile file(modList.fileName());
      if (file->write(outBuffer.buffer()) != outBuffer.buffer().size()) {
        reportError(tr("failed to write mod list: %1").arg(modList.fileName()));
        return;
      }
      file.commit();
    } catch (const std::exception& e) {
      reportError(tr("failed to write mod list: %1").arg(e.what()));
      return;
    }
  }

  if (renamed)
    log::debug("Renamed {} \"{}\" mod to \"{}\" in {}", renamed, oldName, newName,
               modList.fileName());
}

namespace
{
// modlist.txt stores high priority first and has no view direction. Only a
// bounded interval identifies the same group in both sorting directions.
using Bounds = std::pair<unsigned int, unsigned int>;
constexpr Bounds unknownBounds{UINT_MAX, UINT_MAX};

std::map<unsigned int, Bounds> legacySections(const QDir& current,
                                            const std::set<unsigned int>& missing)
{
  std::map<unsigned int, Bounds> result;
  QDir root(Settings::instance().paths().profiles());
  const auto folders = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot |
                                          QDir::NoSymLinks | QDir::Hidden);
  for (const auto& folder : folders) {
    if (QDir(folder.absoluteFilePath()) == current) {
      continue;
    }
    QFileInfo path(QDir(folder.absoluteFilePath()), "modlist.txt");
    if (!path.exists()) {
      continue;
    }
    QFile file(path.absoluteFilePath());
    if (path.isSymLink() || !file.open(QIODevice::ReadOnly)) {
      return {};
    }

    unsigned int upper = UINT_MAX;
    std::vector<unsigned int> pending;
    std::set<unsigned int> seen;
    auto finish = [&](unsigned int lower) {
      for (auto mod : pending) {
        const Bounds bounds{lower, upper};
        auto [it, inserted] = result.emplace(mod, bounds);
        if (!seen.insert(mod).second || (!inserted && it->second != bounds)) {
          it->second = unknownBounds;
        }
      }
      pending.clear();
      upper = lower;
    };
    QSet<unsigned int> separators;
    while (!file.atEnd()) {
      const auto line = file.readLine().trimmed();
      if (file.error() != QFileDevice::NoError) {
        return {};
      }
      if (line.isEmpty() || line.startsWith('#')) {
        continue;
      }
      const bool marked = line.startsWith('+') || line.startsWith('-') ||
                          line.startsWith('*');
      const auto name = QString::fromUtf8(line.mid(marked ? 1 : 0).trimmed());
      const auto id = ModInfo::getIndex(name);
      if (id != UINT_MAX && ModInfo::getByIndex(id)->isSeparator()) {
        if (separators.contains(id)) {
          return {};
        }
        separators.insert(id);
        finish(id);
      } else if (missing.count(id)) {
        pending.push_back(id);
      } else if (id == UINT_MAX && name.endsWith("_separator", Qt::CaseInsensitive)) {
        finish(UINT_MAX);
      }
    }
    if (file.error() != QFileDevice::NoError) {
      return {};
    }
    finish(UINT_MAX);
  }
  return result;
}
}  // namespace

std::optional<Profile::LegacyReview> Profile::reviewLegacyMods(bool descending) const
{
  LegacyReview review;
  review.path       = getModlistFileName();
  review.descending = descending;
  const QFileInfo info(review.path);
  QFile file(review.path);
  if (m_ReadOnly || !info.isFile() || !info.isWritable() || info.isSymLink() ||
      m_ModStatus.size() != ModInfo::getNumMods() ||
      m_ModIndexByPriority.size() != m_ModStatus.size() ||
      !file.open(QIODevice::ReadOnly)) {
    return std::nullopt;
  }
  review.disk = file.readAll();
  if (file.error() != QFileDevice::NoError) {
    return std::nullopt;
  }
  file.close();

  // New mods without a recorded position were appended at high priority,
  // even when a descending view displays that end at the top.
  std::map<Bounds, int> sections;
  unsigned int previous = UINT_MAX;
  int lastSeparator = -1;
  for (const auto& [priority, index] : m_ModIndexByPriority) {
    auto mod = ModInfo::getByIndex(index);
    review.original.emplace_back(index, mod->internalName(), m_ModStatus[index].m_Enabled);
    if (!mod->isSeparator()) {
      continue;
    }
    const auto header = descending ? index : previous;
    const auto label  = header == UINT_MAX ? QString()
                                           : ModInfo::getByIndex(header)->name().chopped(10);
    if (previous != UINT_MAX) {
      sections[{previous, index}] = static_cast<int>(review.targets.size());
    }
    review.targets.push_back({label, descending ? lastSeparator + 1 : priority});
    previous      = index;
    lastSeparator = priority;
  }
  if (lastSeparator < 0) {
    return review;
  }

  std::set<unsigned int> candidates;
  for (auto it = m_ModIndexByPriority.upper_bound(lastSeparator);
       it != m_ModIndexByPriority.end(); ++it) {
    const auto [priority, index] = *it;
    auto mod = ModInfo::getByIndex(index);
    if (mod->hasAutomaticPriority() || mod->isForeign() ||
        mod->pluginSetting("MO2Revamped", "installSection", {}).isValid()) {
      continue;
    }
    candidates.insert(index);
    review.rows.push_back({index, mod->name(), priority, m_ModStatus[index].m_Enabled, -1});
  }
  if (!candidates.empty() && !sections.empty()) {
    const auto evidence = legacySections(m_Directory, candidates);
    for (auto& row : review.rows) {
      if (auto match = evidence.find(row.index); match != evidence.end()) {
        if (auto target = sections.find(match->second); target != sections.end()) {
          row.suggestion = target->second;
        }
      }
    }
  }
  return review;
}

std::map<int, int> Profile::LegacyReview::preview(const Selection& selected) const
{
  // All insertions precede the tail. Only earlier insertions shift a target.
  // Rows follow the original order, independent of the order of the clicks.
  std::map<int, std::vector<int>> groups;
  for (const auto& [row, target] : selected) {
    if (row < 0 || static_cast<size_t>(row) >= rows.size() || target < 0 ||
        static_cast<size_t>(target) >= targets.size()) {
      return {};
    }
    groups[targets[target].insertAt].push_back(row);
  }
  std::map<int, int> result;
  int inserted = 0;
  for (const auto& [at, group] : groups) {
    for (int row : group) {
      result[row] = at + inserted++;
    }
  }
  return result;
}

bool Profile::applyLegacyMods(const LegacyReview& review,
                              const LegacyReview::Selection& selected)
{
  const auto moves = review.preview(selected);
  if (moves.empty() || reviewLegacyMods(review.descending) != review) {
    return false;
  }

  // The file could already have been edited outside MO2 before the dialog
  // opened. Never overwrite an order or activation state the user didn't see.
  auto entry = m_ModIndexByPriority.crbegin();
  for (auto line : review.disk.split('\n')) {
    line = line.trimmed();
    if (line.isEmpty() || line.startsWith('#')) {
      continue;
    }
    while (entry != m_ModIndexByPriority.crend() &&
           ModInfo::getByIndex(entry->second)->hasAutomaticPriority()) {
      ++entry;
    }
    if (entry == m_ModIndexByPriority.crend()) {
      return false;
    }
    const auto index = entry++->second;
    const bool enabled = !line.startsWith('-');
    const bool marked  = line.startsWith('+') || line.startsWith('-') || line.startsWith('*');
    if (ModInfo::getIndex(QString::fromUtf8(line.mid(marked ? 1 : 0).trimmed())) != index ||
        enabled != m_ModStatus[index].m_Enabled) {
      return false;
    }
  }
  if (entry != m_ModIndexByPriority.crend()) {
    return false;
  }

  // Scatter only the selected rows, then fill every gap in the original order.
  std::map<int, unsigned int> order;
  std::set<unsigned int> moving;
  for (const auto& [row, priority] : moves) {
    const auto index = review.rows[row].index;
    order.emplace(priority, index);
    moving.insert(index);
  }
  int next = 0;
  for (const auto& [priority, index] : m_ModIndexByPriority) {
    if (!moving.contains(index)) {
      while (order.contains(next)) {
        ++next;
      }
      order.emplace(next++, index);
    }
  }

  // Publish the new in-memory order only after a successful atomic save.
  // A locked file must not leave a partial move or a delayed retry behind.
  QByteArray hash;
  saveModlist(order, hash);
  m_LastModlistHash = hash;
  m_ModListWriteFailed = false;
  m_ModListWriter.cancel();
  m_ModIndexByPriority.swap(order);
  for (const auto& [priority, index] : m_ModIndexByPriority) {
    m_ModStatus[index].m_Priority = priority;
  }
  return true;
}

void Profile::refreshModStatus()
{
  // this function refreshes mod status (enabled/disabled) and priority
  // using the profile mod list file and the mods in the mods folder using
  // the following steps
  //
  // 1) the mod list file is read and mods status/priority are updated by
  //    considering the content of the file (for status) and the order (for
  //    priority), missing or invalid mods are discarded (with a warning)
  // 2) the priority are reversed to match the plugin list (highest wins)
  //    since the mod list is written in reverse order
  // 3) at the same time, new mods (not in the mod list file) are added
  //    - foreign mods are given low priority (below 0)
  //    - regular mods are given high priority (above mods from the mod list)
  // 4) the priority are shifted to ensure that the minimum priority is 0
  // 5) the priority of backups are computed such that the first backup is
  //    above all regular mods
  //
  // in the context of the profile, "regular mods" means a mod whose priority
  // can be set by the user (i.e. not a backup or overwrite)
  //
  // this method ensures that the mods priority is as follow
  //
  //   0   mod1
  //   1   mod2
  //       ...
  //   K-1 modK (K = m_NumRegularMods)
  //   K   backup1
  //   K+1 backup2
  //       ...
  //   N-2 backupX
  //   N-1 overwrite (N = number of mods)
  //

  // A readable but write-protected list still contains the previous order.
  // Keep the pending state in memory so the next save can retry it.
  if (!m_ReadOnly && !writeModlistNow(true)) {
    return;
  }

  QFile file(getModlistFileName());
  // a profile only looked at may have no list yet: it reads as empty, and isn't
  // created
  const bool noListToRead = m_ReadOnly && !file.exists();
  QByteArray content;
  if (!noListToRead) {
    const bool opened = file.open(QIODevice::ReadOnly);
    // MO2 Revamped: read whole, before anything here changes. A read that failed
    // gave empty lines for ever and MO2 hung
    if (opened) {
      content = file.readAll();
    }
    if (!opened || file.error() != QFileDevice::NoError) {
      throw MyException(
          tr("The mod list %1 can't be read. Check that it exists and that no other "
             "program has it open.")
              .arg(QDir::toNativeSeparators(getModlistFileName())));
    }
    file.close();
  }
  QBuffer list(&content);
  list.open(QIODevice::ReadOnly);

  bool modStatusModified = false;
  m_ModStatus.clear();
  m_ModStatus.resize(ModInfo::getNumMods());

  // MO2 Revamped: folder names ignore case, as the mod lookup does; "+SkyUI" and
  // "-skyui" are the same mod and only the first line counts
  std::set<QString, MOBase::FileNameComparator> namesRead;

  bool warnAboutOverwrite = false;

  // load mods from file and update enabled state and priority for them
  int index = 0;
  while (!list.atEnd()) {
    QByteArray line = list.readLine().trimmed();

    // find the mod name and the enabled status
    bool enabled = true;
    QString modName;
    if (line.length() == 0) {
      // empty line
      continue;
    } else if (line.at(0) == '#') {
      // comment line
      continue;
    } else if (line.at(0) == '-') {
      enabled = false;
      modName = QString::fromUtf8(line.mid(1).trimmed().constData());
    } else if (line.at(0) == '+' || line.at(0) == '*') {
      modName = QString::fromUtf8(line.mid(1).trimmed().constData());
    } else {
      modName = QString::fromUtf8(line.trimmed().constData());
    }

    if (modName.isEmpty()) {
      continue;
    }

    if (modName.compare("overwrite", Qt::CaseInsensitive) == 0) {
      warnAboutOverwrite = true;
    }

    // check if the name was already read
    if (namesRead.find(modName) != namesRead.end()) {
      continue;
    }
    namesRead.insert(modName);

    unsigned int modIndex = ModInfo::getIndex(modName);
    const qsizetype prefixEnd = modName.indexOf(QStringLiteral(": "));
    if (modIndex == UINT_MAX && line.at(0) == '*' && prefixEnd > 0) {
      // MO2 Revamped: older builds wrote foreign entries with a translated
      // prefix ("Club de Creación: ccbgssse001-fish"); find them by the part
      // after it, the plugin's name, so they keep their place
      const QString suffix = modName.mid(prefixEnd);
      for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
        ModInfo::Ptr foreign = ModInfo::getByIndex(i);
        if (foreign->isForeign() &&
            foreign->internalName().endsWith(suffix, Qt::CaseInsensitive)) {
          modIndex          = i;
          modStatusModified = true;  // rewritten with the untranslated name
          break;
        }
      }
    }
    if (modIndex == UINT_MAX) {
      log::debug("mod not found: \"{}\" (profile \"{}\")", modName, m_Directory.path());
      // need to rewrite the modlist to fix this
      modStatusModified = true;
      continue;
    }

    // find the mod and check that this is a regular mod (and not a backup)
    ModInfo::Ptr info = ModInfo::getByIndex(modIndex);
    if (modIndex < m_ModStatus.size() && !info->hasAutomaticPriority()) {
      m_ModStatus[modIndex].m_Enabled = enabled;
      if (m_ModStatus[modIndex].m_Priority == -1) {
        if (static_cast<size_t>(index) >= m_ModStatus.size()) {
          // cov-exclude: index counts the mods given a place so far, fewer than the mods there are
          throw Exception(tr("invalid mod index: %1").arg(index));
        }
        m_ModStatus[modIndex].m_Priority = index++;
      }
    } else {
      log::warn("no mod state for \"{}\" (profile \"{}\")", modName,
                m_Directory.path());
      // need to rewrite the modlist to fix this
      modStatusModified = true;
    }

  }  // while (!list.atEnd())

  // An installation hint is a default only for a mod absent from this list.
  // Never import another profile's activation flags or rearrange known entries.
  struct Placement
  {
    unsigned int mod;
    unsigned int separator;
    bool descending;
    qint64 installed;
  };
  std::vector<Placement> placements;
  std::set<unsigned int> legacy;
  int savedSeparators = 0;
  const int numKnownMods = index;
  int topInsert          = 0;

  // invert priority order to match that of the pluginlist, also
  // give priorities to mods not referenced in the profile and
  // count the number of regular mods
  m_NumRegularMods = 0;
  for (size_t i = 0; i < m_ModStatus.size(); ++i) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(static_cast<int>(i));
    if (modInfo->alwaysEnabled()) {
      m_ModStatus[i].m_Enabled = true;
    }

    if (modInfo->isOverwrite()) {
      m_ModStatus[i].m_Priority = m_ModStatus.size() - 1;
      continue;
    }

    if (m_ModStatus[i].m_Priority != -1) {
      savedSeparators += modInfo->isSeparator();
      m_ModStatus[i].m_Priority = numKnownMods - m_ModStatus[i].m_Priority - 1;
      ++m_NumRegularMods;
    } else {
      if (static_cast<size_t>(index) >= m_ModStatus.size()) {
        // cov-exclude: index counts the mods given a place so far, fewer than the mods there are
        throw Exception(tr("invalid mod index: %1").arg(index));
      }

      // skip backups on purpose to avoid inserting backups in-between
      // regular mods
      if (modInfo->isForeign()) {
        m_ModStatus[i].m_Priority = --topInsert;
        ++m_NumRegularMods;
      } else if (!modInfo->isBackup()) {
        m_ModStatus[i].m_Priority = index++;
        ++m_NumRegularMods;
        if (!modInfo->isSeparator()) {
          const auto setting = modInfo->pluginSetting("MO2Revamped", "installSection", {});
          if (!setting.isValid()) {
            legacy.insert(static_cast<unsigned int>(i));
          }
          const auto hint = setting.toStringList();
          if (hint.size() == 3 && (hint[1] == "asc" || hint[1] == "desc")) {
            const auto target = ModInfo::getIndex(hint[0]);
            bool valid = false;
            const auto time = hint[2].toLongLong(&valid);
            if (valid && target < m_ModStatus.size() &&
                ModInfo::getByIndex(target)->isSeparator()) {
              placements.push_back({static_cast<unsigned int>(i), target,
                                    hint[1] == "desc", time});
            }
          }
        }
      }

      // also, mark the mod-list as changed
      modStatusModified = true;
    }
  }

  // Stable merge at the end of each destination section. Resolve boundaries
  // here, since even the separator itself may be new to the profile.
  if (!placements.empty() || (savedSeparators >= 2 && !legacy.empty())) {
    std::set<int> separators;
    std::vector<unsigned int> order(index, UINT_MAX);
    for (unsigned int i = 0; i < m_ModStatus.size(); ++i) {
      const int priority = m_ModStatus[i].m_Priority;
      if (priority < 0 || ModInfo::getByIndex(i)->hasAutomaticPriority()) {
        continue;
      }
      order[priority] = i;
      if (ModInfo::getByIndex(i)->isSeparator()) {
        separators.insert(priority);
      }
    }
    if (savedSeparators >= 2 && !legacy.empty()) {
      for (const auto& [mod, bounds] : legacySections(m_Directory, legacy)) {
        const auto [lower, upper] = bounds;
        if (lower == UINT_MAX || upper == UINT_MAX) {
          continue;
        }
        const int start = m_ModStatus[lower].m_Priority;
        const int end   = m_ModStatus[upper].m_Priority;
        const auto next = separators.upper_bound(start);
        if (end < numKnownMods && next != separators.end() && *next == end) {
          placements.push_back({mod, lower, false, 0});
        }
      }
    }
    std::stable_sort(placements.begin(), placements.end(),
                     [](const Placement& a, const Placement& b) {
                       return a.installed < b.installed;
                     });
    std::map<int, std::vector<unsigned int>> insertions;
    for (const auto& entry : placements) {
      const int target = m_ModStatus[entry.separator].m_Priority;
      auto pos = separators.find(target);
      if (pos == separators.end()) {
        continue;
      }
      if (entry.descending) {
        const int at = pos == separators.begin() ? 0 : *std::prev(pos) + 1;
        insertions[at].push_back(entry.mod);
      } else {
        const int at = ++pos == separators.end() ? index : *pos;
        insertions[at].push_back(entry.mod);
      }
      order[m_ModStatus[entry.mod].m_Priority] = UINT_MAX;
    }
    int next = 0;
    for (int p = 0; p <= index; ++p) {
      if (auto it = insertions.find(p); it != insertions.end()) {
        for (auto mod : it->second) {
          m_ModStatus[mod].m_Priority = next++;
        }
      }
      if (p < index && order[p] != UINT_MAX) {
        m_ModStatus[order[p]].m_Priority = next++;
      }
    }
  }

  // to support insertion of new mods at the top we may now have mods with negative
  // priority, so shift them all up to align priority with 0
  if (topInsert < 0) {
    int offset = topInsert * -1;
    for (size_t i = 0; i < m_ModStatus.size(); ++i) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(static_cast<unsigned int>(i));
      if (modInfo->hasAutomaticPriority()) {
        continue;
      }

      m_ModStatus[i].m_Priority += offset;
    }
  }

  // set the backups priority
  int backupPriority = m_NumRegularMods;
  for (size_t i = 0; i < m_ModStatus.size(); ++i) {
    ModInfo::Ptr modInfo = ModInfo::getByIndex(static_cast<unsigned int>(i));
    if (modInfo->isBackup()) {
      m_ModStatus[i].m_Priority = backupPriority++;
    }
  }

  updateIndices();

  // the list of a profile that is only looked at stays as it is
  if (m_ReadOnly) {
    return;
  }

  // User has a mod named some variation of "overwrite".  Tell them about it.
  if (warnAboutOverwrite) {
    reportError(tr("A mod is named \"overwrite\", a name Mod Organizer keeps for its own "
                   "folder. It was turned off and moved to the end of the list: rename it, "
                   "then turn it on again."));
    // also, mark the mod-list as changed
    modStatusModified = true;
  }

  if (modStatusModified) {
    m_ModListWriter.write();
  }
}

void Profile::updateIndices()
{
  m_ModIndexByPriority.clear();
  for (unsigned int i = 0; i < m_ModStatus.size(); ++i) {
    int priority                   = m_ModStatus[i].m_Priority;
    m_ModIndexByPriority[priority] = i;
  }
}

std::vector<std::tuple<QString, QString, int>> Profile::getActiveMods()
{
  std::vector<std::tuple<QString, QString, int>> result;
  for (const auto& [priority, index] : m_ModIndexByPriority) {
    if (m_ModStatus[index].m_Enabled) {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(index);
      result.push_back(std::make_tuple(modInfo->internalName(), modInfo->absolutePath(),
                                       m_ModStatus[index].m_Priority));
    }
  }

  return result;
}

void Profile::setModEnabled(unsigned int index, bool enabled)
{
  if (index >= m_ModStatus.size()) {
    throw MyException(tr("invalid mod index: %1").arg(index));
  }

  ModInfo::Ptr modInfo = ModInfo::getByIndex(index);

  // we could quit in the following case, this shouldn't be a change anyway,
  // but at least this allows the situation to be fixed in case of an error
  if (modInfo->alwaysEnabled()) {
    enabled = true;
  }
  if (modInfo->alwaysDisabled()) {
    enabled = false;
  }

  if (enabled != m_ModStatus[index].m_Enabled) {
    m_ModStatus[index].m_Enabled = enabled;
    emit modStatusChanged(index);
  }
}

void Profile::setModsEnabled(const QList<unsigned int>& modsToEnable,
                             const QList<unsigned int>& modsToDisable)
{
  QList<unsigned int> dirtyMods;
  for (auto idx : modsToEnable) {
    if (idx >= m_ModStatus.size()) {
      log::error("invalid mod index: {}", idx);
      continue;
    }
    // separators (and other mods that cannot be enabled) stay as they are
    if (ModInfo::getByIndex(idx)->alwaysDisabled() ||
        !ModInfo::getByIndex(idx)->canBeEnabled()) {
      continue;
    }
    if (!m_ModStatus[idx].m_Enabled) {
      m_ModStatus[idx].m_Enabled = true;
      dirtyMods.append(idx);
    }
  }
  for (auto idx : modsToDisable) {
    if (idx >= m_ModStatus.size()) {
      log::error("invalid mod index: {}", idx);
      continue;
    }
    if (ModInfo::getByIndex(idx)->alwaysEnabled()) {
      continue;
    }
    if (m_ModStatus[idx].m_Enabled) {
      m_ModStatus[idx].m_Enabled = false;
      dirtyMods.append(idx);
    }
  }
  if (!dirtyMods.isEmpty()) {
    emit modStatusChanged(dirtyMods);
  }
}

bool Profile::modEnabled(unsigned int index) const
{
  if (index >= m_ModStatus.size()) {
    throw MyException(tr("invalid mod index: %1").arg(index));
  }

  return m_ModStatus[index].m_Enabled;
}

int Profile::getModPriority(unsigned int index) const
{
  if (index >= m_ModStatus.size()) {
    throw MyException(tr("invalid mod index: %1").arg(index));
  }

  return m_ModStatus[index].m_Priority;
}

void Profile::moveModsToEnd(const std::vector<unsigned int>& indexes)
{
  // the regular mods in their order; overwrite and backups keep theirs
  std::vector<unsigned int> order;
  order.reserve(m_NumRegularMods);
  for (const auto& [priority, index] : m_ModIndexByPriority) {
    if (priority >= 0 && priority < static_cast<int>(m_NumRegularMods) &&
        !ModInfo::getByIndex(index)->hasAutomaticPriority()) {
      order.push_back(index);
    }
  }

  std::vector<char> moving(m_ModStatus.size(), 0);
  std::vector<unsigned int> tail;
  tail.reserve(indexes.size());
  for (unsigned int index : indexes) {
    if (index >= m_ModStatus.size() || ModInfo::getByIndex(index)->hasAutomaticPriority()) {
      continue;  // as setModPriority() refuses them
    }
    if (moving[index]) {
      // moved again: to the end again
      tail.erase(std::remove(tail.begin(), tail.end(), index), tail.end());
    }
    moving[index] = 1;
    tail.push_back(index);
  }
  if (tail.empty()) {
    return;
  }

  int priority = 0;
  for (unsigned int index : order) {
    if (!moving[index]) {
      m_ModStatus.at(index).m_Priority = priority++;
    }
  }
  for (unsigned int index : tail) {
    m_ModStatus.at(index).m_Priority = priority++;
  }

  updateIndices();
  m_ModListWriter.write();
}

bool Profile::setModPriority(unsigned int index, int& newPriority)
{
  if (ModInfo::getByIndex(index)->hasAutomaticPriority()) {
    // can't change priority of overwrite/backups
    return false;
  }

  // MO2 Revamped: the rules are in modrules.cpp
  const auto changes = ModRules::planMove(m_ModIndexByPriority,
                                          m_ModStatus.at(index).m_Priority, newPriority,
                                          static_cast<int>(m_NumRegularMods), index);
  if (changes.empty()) {
    // nothing to do
    return false;
  }
  for (const auto& change : changes) {
    m_ModStatus.at(change.index).m_Priority = change.priority;
  }

  updateIndices();
  m_ModListWriter.write();

  return true;
}

Profile* Profile::createPtrFrom(const QString& name, const Profile& reference,
                                MOBase::IPluginGame const* gamePlugin,
                                int* failedCopies)
{
  QString profileDirectory = Settings::instance().paths().profiles() + "/" + name;
  const int failed         = reference.copyFilesTo(profileDirectory);
  if (failedCopies != nullptr) {
    *failedCopies = failed;
  }
  auto* profile = new Profile(QDir(profileDirectory), gamePlugin, reference.m_GameFeatures);
  // MO2 Revamped: a copy hasn't been chosen yet
  profile->removeSetting(QString(), QStringLiteral("LastUsed"));
  return profile;
}

namespace
{
// copies a folder tree like uibase's copyDir(), but counts the files that
// failed (a save the game holds open) instead of skipping them silently
int copyProfileTree(const QString& source, const QString& destination,
                    bool profileRoot = false)
{
  int failed = 0;
  QDir().mkpath(destination);
  const QDir sourceDir(source);
  for (const QString& file : sourceDir.entryList(QDir::Files | QDir::Hidden)) {
    // A copy starts with its own empty preview, even if the source has drafts.
    if (profileRoot && (file == LegacyModDestinations::fileName() ||
                        file == LegacyModDestinations::fileName() + ".lock")) {
      continue;
    }
    if (!QFile::copy(source + "/" + file, destination + "/" + file)) {
      log::warn("could not copy '{}' to the new profile", source + "/" + file);
      ++failed;
    }
  }
  // links are left out: they could make the copy endless. Qt doesn't count a
  // junction as a symlink, so NoSymLinks alone lets those through
  for (const QString& folder : sourceDir.entryList(
           QDir::AllDirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden)) {
    const QFileInfo info(source + "/" + folder);
    if (info.isJunction() || info.isSymLink()) {
      log::warn("not copying the link '{}' to the new profile", info.filePath());
      continue;
    }
    failed += copyProfileTree(source + "/" + folder, destination + "/" + folder);
  }
  return failed;
}
}  // namespace

int Profile::copyFilesTo(QString& target) const
{
  if (QDir(target).exists()) {
    return 0;
  }
  // QFile::copy reads the file on disk. A switch changed just before
  // duplicating the profile can still be queued in QSettings.
  m_Settings->sync();
  if (m_Settings->status() == QSettings::AccessError) {
    throw MyException(tr("Could not save the settings for profile %1.").arg(name()));
  }
  return copyProfileTree(m_Directory.absolutePath(), target, true);
}

std::vector<std::wstring> Profile::splitDZString(const wchar_t* buffer) const
{
  std::vector<std::wstring> result;
  const wchar_t* pos = buffer;
  size_t length      = wcslen(pos);
  while (length != 0U) {
    result.push_back(pos);
    pos += length + 1;
    length = wcslen(pos);
  }
  return result;
}

void Profile::mergeTweak(const QString& tweakName, const QString& tweakedIni) const
{
  static const int bufferSize = 32768;

  std::wstring tweakNameW  = ToWString(tweakName);
  std::wstring tweakedIniW = ToWString(tweakedIni);
  QScopedArrayPointer<wchar_t> buffer(new wchar_t[bufferSize]);

  // retrieve a list of sections
  DWORD size =
      ::GetPrivateProfileSectionNamesW(buffer.data(), bufferSize, tweakNameW.c_str());

  if (size == bufferSize - 2) {
    // unfortunately there is no good way to find the required size
    // of the buffer
    throw MyException(QString("Buffer too small. Please report this as a bug. "
                              "For now you might want to split up %1")
                          .arg(tweakName));
  }

  std::vector<std::wstring> sections = splitDZString(buffer.data());

  // now iterate over all sections and retrieve a list of keys in each
  for (std::vector<std::wstring>::iterator iter = sections.begin();
       iter != sections.end(); ++iter) {
    // retrieve the names of all keys
    size = ::GetPrivateProfileStringW(iter->c_str(), nullptr, nullptr, buffer.data(),
                                      bufferSize, tweakNameW.c_str());
    if (size == bufferSize - 2) {
      throw MyException(QString("Buffer too small. Please report this as a bug. "
                                "For now you might want to split up %1")
                            .arg(tweakName));
    }

    std::vector<std::wstring> keys = splitDZString(buffer.data());

    for (std::vector<std::wstring>::iterator keyIter = keys.begin();
         keyIter != keys.end(); ++keyIter) {
      // TODO this treats everything as strings but how could I differentiate the type?
      ::GetPrivateProfileStringW(iter->c_str(), keyIter->c_str(), nullptr,
                                 buffer.data(), bufferSize,
                                 ToWString(tweakName).c_str());
      MOBase::WriteRegistryValue(iter->c_str(), keyIter->c_str(), buffer.data(),
                                 tweakedIniW.c_str());
    }
  }
}

void Profile::mergeTweaks(ModInfo::Ptr modInfo, const QString& tweakedIni) const
{
  std::vector<QString> iniTweaks = modInfo->getIniTweaks();
  for (std::vector<QString>::iterator iter = iniTweaks.begin(); iter != iniTweaks.end();
       ++iter) {
    mergeTweak(*iter, tweakedIni);
  }
}

bool Profile::invalidationActive(bool* supported) const
{
  auto invalidation = m_GameFeatures.gameFeature<BSAInvalidation>();
  auto dataArchives = m_GameFeatures.gameFeature<DataArchives>();

  if (supported != nullptr) {
    *supported = ((invalidation != nullptr) && (dataArchives != nullptr));
  }

  return setting("", "AutomaticArchiveInvalidation",
                 Settings::instance().profileArchiveInvalidation())
      .toBool();
}

void Profile::deactivateInvalidation()
{
  auto invalidation = m_GameFeatures.gameFeature<BSAInvalidation>();

  if (invalidation != nullptr) {
    invalidation->deactivate(this);
    TesterEvents::record(QStringLiteral("archive_invalidation"), TesterEvents::Result::Ok,
                         QStringLiteral("off for profile %1").arg(name()));
  }

  storeSetting("", "AutomaticArchiveInvalidation", false);
}

void Profile::activateInvalidation()
{
  auto invalidation = m_GameFeatures.gameFeature<BSAInvalidation>();

  if (invalidation != nullptr) {
    invalidation->activate(this);
    TesterEvents::record(QStringLiteral("archive_invalidation"), TesterEvents::Result::Ok,
                         QStringLiteral("on for profile %1").arg(name()));
  }

  storeSetting("", "AutomaticArchiveInvalidation", true);
}

bool Profile::localSavesEnabled() const
{
  return setting("", "LocalSaves", Settings::instance().profileLocalSaves()).toBool();
}

bool Profile::enableLocalSaves(bool enable)
{
  if (enable) {
    // Older profiles park their saves in _saves. Restore the directory
    // instead of creating an empty one next to it. Never merge two trees.
    const QFileInfo saves(savePath());
    if (!saves.isDir()) {
      const bool parked = QFileInfo(m_Directory.filePath("_saves")).isDir();
      if (saves.exists() || !(parked ? m_Directory.rename("_saves", "saves")
                                     : m_Directory.mkdir("saves"))) {
        reportError(tr("Could not prepare the profile's saves folder. Check the path "
                       "and its permissions, then try again.\n%1")
                        .arg(QDir::toNativeSeparators(savePath())));
        return false;
      }
    }
  } else if (QFileInfo(savePath()).isDir()) {
    QDialogButtonBox::StandardButton res;
    res = QuestionBoxMemory::query(
        QApplication::activeModalWidget(), "deleteSavesQuery",
        tr("Delete this profile's own saves?"),
        tr("Yes sends them to the Recycle Bin. With No, they stay in the profile's "
           "folder and come back if you turn this on again."),
        QDialogButtonBox::No | QDialogButtonBox::Yes | QDialogButtonBox::Cancel,
        QDialogButtonBox::No);
    if (res == QMessageBox::Yes) {
      // to the Recycle Bin, as the INI files and whole profiles go; Windows asks
      // first where there is no bin, and a save it skipped counts as a failure
      if (!profileHost()
               .removeToRecycleBin({m_Directory.absoluteFilePath("saves")})
               .removed()) {
        reportError(tr("The profile's saves could not be deleted. Close any program "
                       "using them and try again."));
        return false;
      }
    } else if (res == QMessageBox::No) {
      // No action
    } else {
      return false;
    }
  }
  storeSetting("", "LocalSaves", enable);
  return true;
}

bool Profile::localSettingsEnabled() const
{
  bool enabled =
      setting("", "LocalSettings", Settings::instance().profileLocalInis()).toBool();
  // a profile only looked at isn't repaired; that happens when it is used
  if (enabled && !m_ReadOnly) {
    QStringList missingFiles;
    for (QString file : m_GamePlugin->iniFiles()) {
      QString fileName = QFileInfo(file).fileName();
      if (!QFile::exists(m_Directory.filePath(fileName))) {
        log::warn("missing {} in {}", fileName, m_Directory.path());
        missingFiles << fileName;
      }
    }
    if (!missingFiles.empty()) {
      m_GamePlugin->initializeProfile(m_Directory, IPluginGame::CONFIGURATION);
      makeIniCopiesWritable(m_GamePlugin, m_Directory);
      // MO2 Revamped: this is a plain check plugins call at any moment, also off
      // the main thread: the notice comes afterwards, on the main thread, once
      // per profile and set of files
      static QSet<QString> told;
      static QMutex toldMutex;
      const QString key = m_Directory.absolutePath().toLower() + QLatin1Char('|') +
                          missingFiles.join(QLatin1Char('|')).toLower();
      bool first = false;
      {
        QMutexLocker lock(&toldMutex);
        if (!told.contains(key)) {
          told.insert(key);
          first = true;
        }
      }
      if (first) {
        const QString title = tr("Game settings restored");
        const QString text =
            tr("This profile's own copies of these game settings files were missing, so "
               "they were copied again from the game's current settings (or left empty "
               "where the game has none yet):\n\n%1\n\nCheck the game's options before "
               "you play.")
                .arg(missingFiles.join(QLatin1Char('\n')));
        QMetaObject::invokeMethod(
            qApp,
            [title, text] {
              profileHost().showIniRestoredNotice(title, text);
            },
            Qt::QueuedConnection);
      }
    }
  }
  return enabled;
}

bool Profile::enableLocalSettings(bool enable)
{
  if (enable) {
    m_GamePlugin->initializeProfile(m_Directory.absolutePath(),
                                    IPluginGame::CONFIGURATION);
    makeIniCopiesWritable(m_GamePlugin, m_Directory);
  } else {
    QDialogButtonBox::StandardButton res;
    res = QuestionBoxMemory::query(QApplication::activeModalWidget(), "deleteINIQuery",
                                   tr("Delete this profile's own game settings?"),
                                   tr("Yes sends its settings files to the Recycle Bin. "
                                      "With No, they stay for when you turn this on "
                                      "again."),
                                   QDialogButtonBox::No | QDialogButtonBox::Yes |
                                       QDialogButtonBox::Cancel,
                                   QDialogButtonBox::No);
    if (res == QMessageBox::Yes) {
      QStringList filesToDelete;
      for (QString file : m_GamePlugin->iniFiles()) {
        // Windows stops at the first one that isn't there and leaves the others
        const QString path = m_Directory.absoluteFilePath(QFileInfo(file).fileName());
        if (QFileInfo::exists(path)) {
          filesToDelete << path;
        }
      }
      // MO2 Revamped: as the saves: Windows asks first where there is no
      // Recycle Bin, and a file that stays is reported
      if (!profileHost().removeToRecycleBin(filesToDelete).removed()) {
        reportError(tr("The profile's game settings files could not be deleted. Close any "
                       "program using them and try again."));
        return false;
      }
    } else if (res == QMessageBox::No) {
      // No action
    } else {
      return false;
    }
  }
  storeSetting("", "LocalSettings", enable);
  return true;
}

QString Profile::getModlistFileName() const
{
  return QDir::cleanPath(m_Directory.absoluteFilePath("modlist.txt"));
}

QString Profile::getPluginsFileName() const
{
  return QDir::cleanPath(m_Directory.absoluteFilePath("plugins.txt"));
}

QString Profile::getLoadOrderFileName() const
{
  return QDir::cleanPath(m_Directory.absoluteFilePath("loadorder.txt"));
}

QString Profile::getLockedOrderFileName() const
{
  return QDir::cleanPath(m_Directory.absoluteFilePath("lockedorder.txt"));
}

QString Profile::getArchivesFileName() const
{
  return QDir::cleanPath(m_Directory.absoluteFilePath("archives.txt"));
}

QString Profile::getIniFileName() const
{
  auto iniFiles = m_GamePlugin->iniFiles();
  if (iniFiles.isEmpty())
    return "";
  else
    return m_Directory.absoluteFilePath(QFileInfo(iniFiles[0]).fileName());
}

// whether two files are the same one; QFileInfo's == calls any two files that don't exist the
// same one (neither has a canonical path), so a game's INI that isn't in Documents yet made
// every other missing INI count as the game's
static bool sameFile(const QFileInfo& a, const QFileInfo& b)
{
  const QString canonicalA = a.canonicalFilePath();
  const QString canonicalB = b.canonicalFilePath();
  if (!canonicalA.isEmpty() && !canonicalB.isEmpty()) {
    return canonicalA.compare(canonicalB, Qt::CaseInsensitive) == 0;
  }
  return QDir::cleanPath(a.absoluteFilePath())
             .compare(QDir::cleanPath(b.absoluteFilePath()), Qt::CaseInsensitive) == 0;
}

QString Profile::absoluteIniFilePath(QString iniFile) const
{
  // This is the file to which the given iniFile would be mapped, as
  // an absolute file path:
  QFileInfo targetIniFile(m_GamePlugin->documentsDirectory(), iniFile);

  bool isGameIni = false;
  for (auto gameIni : m_GamePlugin->iniFiles()) {
    // We compare the target file, not the actual ones:
    if (sameFile(QFileInfo(m_GamePlugin->documentsDirectory(), gameIni), targetIniFile)) {
      isGameIni = true;
      break;
    }
  }

  // Local-settings are not enabled, or the iniFile is not in the list of INI
  // files for the current game.
  if (!localSettingsEnabled() || !isGameIni) {
    return targetIniFile.absoluteFilePath();
  }

  // If we reach here, the file is in the profile:
  return m_Directory.absoluteFilePath(targetIniFile.fileName());
}

QString Profile::getProfileTweaks() const
{
  return QDir::cleanPath(
      m_Directory.absoluteFilePath(ToQString(AppConfig::profileTweakIni())));
}

QString Profile::absolutePath() const
{
  return QDir::cleanPath(m_Directory.absolutePath());
}

QString Profile::savePath() const
{
  return QDir::cleanPath(m_Directory.absoluteFilePath("saves"));
}

bool Profile::rename(const QString& newName)
{
  QDir profileDir(Settings::instance().paths().profiles());
  m_Settings->sync();
  if (m_Settings->status() == QSettings::AccessError ||
      !profileDir.rename(name(), newName)) {
    return false;
  }
  m_Directory.setPath(profileDir.absoluteFilePath(newName));
  // the settings file moved with its folder: the old path would bring that back
  delete m_Settings;
  m_Settings =
      new QSettings(m_Directory.absoluteFilePath("settings.ini"), QSettings::IniFormat);
  return true;
}

QString keyName(const QString& section, const QString& name)
{
  QString key = section;

  if (!name.isEmpty()) {
    if (!key.isEmpty()) {
      key += "/";
    }

    key += name;
  }

  return key;
}

QVariant Profile::setting(const QString& section, const QString& name,
                          const QVariant& fallback) const
{
  return m_Settings->value(keyName(section, name), fallback);
}

void Profile::storeSetting(const QString& section, const QString& name,
                           const QVariant& value)
{
  m_Settings->setValue(keyName(section, name), value);
}

void Profile::removeSetting(const QString& section, const QString& name)
{
  m_Settings->remove(keyName(section, name));
}

QList<QVariantMap> Profile::settingsByArray(const QString& prefix) const
{
  QList<QVariantMap> results;
  int size = m_Settings->beginReadArray(prefix);
  for (int i = 0; i < size; i++) {
    m_Settings->setArrayIndex(i);
    QVariantMap item;
    for (auto key : m_Settings->childKeys()) {
      item[key] = m_Settings->value(key);
    }
    results.append(item);
  }
  m_Settings->endArray();
  return results;
}

void Profile::storeSettingsByArray(const QString& prefix,
                                   const QList<QVariantMap>& values)
{
  m_Settings->beginWriteArray(prefix);
  for (int i = 0; i < values.length(); i++) {
    m_Settings->setArrayIndex(i);
    for (auto key : values.at(i).keys()) {
      m_Settings->setValue(key, values.at(i)[key]);
    }
  }
  m_Settings->endArray();
}

bool Profile::forcedLibrariesEnabled(const QString& executable) const
{
  return setting("forced_libraries", executable + "/enabled", true).toBool();
}

void Profile::setForcedLibrariesEnabled(const QString& executable, bool enabled)
{
  storeSetting("forced_libraries", executable + "/enabled", enabled);
}

QList<ExecutableForcedLoadSetting>
Profile::determineForcedLibraries(const QString& executable) const
{
  return determineForcedLibraries(executable, gameForcedLoads());
}

QList<ExecutableForcedLoadSetting> Profile::gameForcedLoads() const
{
  return m_GamePlugin->executableForcedLoads();
}

QList<ExecutableForcedLoadSetting> Profile::determineForcedLibraries(
    const QString& executable,
    const QList<ExecutableForcedLoadSetting>& forcedLoads) const
{
  QList<ExecutableForcedLoadSetting> results;

  auto rawSettings = settingsByArray("forced_libraries/" + executable);

  // look for enabled status on forced loads and add those
  for (auto forcedLoad : forcedLoads) {
    bool found = false;
    for (auto rawSetting : rawSettings) {
      if ((rawSetting.value("process").toString().compare(forcedLoad.process(),
                                                          Qt::CaseInsensitive) == 0) &&
          (rawSetting.value("library").toString().compare(forcedLoad.library(),
                                                          Qt::CaseInsensitive) == 0)) {
        results.append(
            forcedLoad.withEnabled(rawSetting.value("enabled", false).toBool()));
        found = true;
      }
    }
    if (!found) {
      results.append(forcedLoad);
    }
  }

  // add everything else
  for (auto rawSetting : rawSettings) {
    bool add = true;
    for (auto forcedLoad : forcedLoads) {
      if ((rawSetting.value("process").toString().compare(forcedLoad.process(),
                                                          Qt::CaseInsensitive) == 0) &&
          (rawSetting.value("library").toString().compare(forcedLoad.library(),
                                                          Qt::CaseInsensitive) == 0)) {
        add = false;
      }
    }
    if (add) {
      results.append(ExecutableForcedLoadSetting(rawSetting.value("process").toString(),
                                                 rawSetting.value("library").toString())
                         .withEnabled(rawSetting.value("enabled", false).toBool()));
    }
  }

  return results;
}

void Profile::storeForcedLibraries(const QString& executable,
                                   const QList<ExecutableForcedLoadSetting>& values)
{
  storeForcedLibraries(executable, values, gameForcedLoads());
}

void Profile::storeForcedLibraries(const QString& executable,
                                   const QList<ExecutableForcedLoadSetting>& values,
                                   const QList<ExecutableForcedLoadSetting>& defaults)
{
  // the game plugin's own entries are stored only where they differ from its
  // defaults; a stored copy would keep a library injecting after a newer
  // plugin disables or drops it, see determineForcedLibraries()
  QList<QVariantMap> rawSettings;
  for (auto setting : values) {
    bool isDefault = false;
    for (const auto& forcedLoad : defaults) {
      if ((forcedLoad.process().compare(setting.process(), Qt::CaseInsensitive) == 0) &&
          (forcedLoad.library().compare(setting.library(), Qt::CaseInsensitive) == 0) &&
          forcedLoad.enabled() == setting.enabled()) {
        isDefault = true;
        break;
      }
    }
    if (isDefault) {
      continue;
    }

    QVariantMap rawSetting;
    rawSetting["enabled"] = setting.enabled();
    rawSetting["process"] = setting.process();
    rawSetting["library"] = setting.library();
    rawSettings.append(rawSetting);
  }
  storeSettingsByArray("forced_libraries/" + executable, rawSettings);
}

void Profile::removeForcedLibraries(const QString& executable)
{
  m_Settings->remove("forced_libraries/" + executable);
}

void Profile::debugDump() const
{
  if (MOBase::log::getDefault().level() > MOBase::log::Debug) {
    return;
  }

  struct Pair
  {
    std::size_t enabled = 0;
    std::size_t total   = 0;
  };

  Pair total;
  Pair real;
  Pair backup;
  Pair separators;
  Pair dlc;
  Pair cc;
  Pair unmanaged;

  auto add = [](Pair& p, const ModStatus& status) {
    ++p.total;

    if (status.m_Enabled) {
      ++p.enabled;
    }
  };

  for (const auto& status : m_ModStatus) {
    auto index = m_ModIndexByPriority.find(status.m_Priority);
    if (index == m_ModIndexByPriority.end()) {
      // cov-exclude-begin: updateIndices() maps the priority of every status, and both change together
      log::error("mod with priority {} not in priority map", status.m_Priority);
      continue;
      // cov-exclude-end
    }

    auto m = ModInfo::getByIndex(index->second);
    if (!m) {
      // cov-exclude-begin: getByIndex throws for an index that isn't there, it never gives none
      log::error("mod index {} with priority {} not found", index->second,
                 status.m_Priority);
      continue;
      // cov-exclude-end
    }

    if (m->isOverwrite()) {
      continue;
    }

    add(total, status);

    if (m->isBackup()) {
      add(backup, status);
    }

    if (m->isSeparator()) {
      add(separators, status);
    }

    if (m->isForeign()) {
      switch (m->modType()) {
      case ModInfo::MOD_DLC:
        add(dlc, status);
        break;

      case ModInfo::MOD_CC:
        add(cc, status);
        break;

      default:
        add(unmanaged, status);
        break;
      }
    }

    if (!m->isBackup() && !m->isForeign() && !m->isSeparator() &&
        !m->isOverwrite()) {
      add(real, status);
    }
  }

  log::debug("profile '{}' in '{}': "
             "mods={}/{} backup={}/{} separators={}/{} real={}/{} dlc={}/{} "
             "cc={}/{} unmanaged={}/{} localsaves={}, localsettings={}",
             name(), absolutePath(), total.enabled, total.total, backup.enabled,
             backup.total, separators.enabled, separators.total, real.enabled,
             real.total, dlc.enabled, dlc.total, cc.enabled, cc.total,
             unmanaged.enabled, unmanaged.total, localSavesEnabled() ? "yes" : "no",
             localSettingsEnabled() ? "yes" : "no");
}
