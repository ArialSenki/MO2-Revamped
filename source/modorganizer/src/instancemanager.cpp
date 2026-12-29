/*
Copyright (C) 2016 Sebastian Herbord. All rights reserved.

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

#include "instancemanager.h"
#include "../../revamped/wine/protonprefix.h"
#include "../../revamped/wine/linuxsteam.h"
#include "executableinfo.h"
#include "filesystemutilities.h"
#include "plugincontainer.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include <iplugingame.h>
#include <log.h>
#include <report.h>
#include <utility.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <algorithm>
#include <cstdint>

using namespace MOBase;


namespace
{
const QString PortableInstanceKeyPrefix = QStringLiteral("portable/");

QString normalizedPathKey(const QString& path)
{
  return QDir::cleanPath(
             QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()))
      .toCaseFolded();
}

bool samePath(const QString& left, const QString& right)
{
  return normalizedPathKey(left) == normalizedPathKey(right);
}

QString remapPathWithinDirectory(const QString& path, const QString& oldDirectory,
                                 const QString& newDirectory)
{
  if (path.isEmpty() || oldDirectory.isEmpty() || newDirectory.isEmpty() ||
      !QDir::isAbsolutePath(path)) {
    return path;
  }

  const QString oldRoot = QDir::cleanPath(QFileInfo(oldDirectory).absoluteFilePath());
  const QString newRoot = QDir::cleanPath(QFileInfo(newDirectory).absoluteFilePath());
  const QString candidate = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
  const QString relative = QDir::fromNativeSeparators(QDir(oldRoot).relativeFilePath(candidate));
  if (relative == QStringLiteral("..") || relative.startsWith(QStringLiteral("../")) ||
      QDir::isAbsolutePath(relative)) {
    return path;
  }

  return QDir::toNativeSeparators(QDir(newRoot).filePath(relative));
}

// the folder the program's own (portable) instances are in; the program's own folder unless a
// test set another
QString s_applicationDirectory;

QString applicationDirectory()
{
  return s_applicationDirectory.isEmpty() ? qApp->applicationDirPath()
                                          : s_applicationDirectory;
}

QString currentInstanceInstallationId()
{
  const QString installPath =
      QDir::cleanPath(QDir::fromNativeSeparators(applicationDirectory()))
          .toCaseFolded();
  const QByteArray hash = QCryptographicHash::hash(
                              installPath.toUtf8(), QCryptographicHash::Sha256)
                              .toHex();

  return QString::fromLatin1(hash);
}
}  // namespace

Instance::Instance(QString dir, bool portable, QString profileName)
    : m_dir(std::move(dir)), m_portable(portable), m_plugin(nullptr),
      m_profile(std::move(profileName))
{}

QString Instance::displayName() const
{
  if (!isPortable()) {
    return QDir(m_dir).dirName();
  }

  const auto& manager = InstanceManager::singleton();
  if (samePath(m_dir, manager.portablePath())) {
    return QObject::tr("Portable");
  }

  // MO2 Revamped: a named portable instance by its name; the lists and the
  // instance window say "Portable" beside it already
  return QDir(m_dir).dirName();
}

QString Instance::gameName() const
{
  return m_gameName;
}

QString Instance::gameDirectory() const
{
  return m_gameDir;
}

QString Instance::directory() const
{
  return m_dir;
}

QString Instance::baseDirectory() const
{
  return m_baseDir;
}

MOBase::IPluginGame* Instance::gamePlugin() const
{
  return m_plugin;
}

QString Instance::profileName() const
{
  return m_profile;
}

bool Instance::profileSelectionMissing() const
{
  return m_profileSelectionMissing;
}

void Instance::setProfileName(const QString& name)
{
  m_profile = name;
  m_profileSelectionMissing = false;
}

QString Instance::iniPath() const
{
  return InstanceManager::singleton().iniPath(m_dir);
}

bool Instance::isPortable() const
{
  return m_portable;
}

QString Instance::instanceIdentifier() const
{
  if (!isPortable()) {
    return displayName();
  }

  const auto& manager = InstanceManager::singleton();
  if (samePath(m_dir, manager.portablePath())) {
    return {};
  }

  const QString relative = QDir(manager.portableInstancesRootPath())
                               .relativeFilePath(QDir::cleanPath(m_dir));
  return PortableInstanceKeyPrefix + relative;
}

QString Instance::commandLineIdentifier() const
{
  const QString id = instanceIdentifier();
  return id.isEmpty() && isPortable() ? PortableInstanceKeyPrefix : id;
}

bool Instance::isActive() const
{
  auto& m = InstanceManager::singleton();

  if (auto i = m.currentInstance()) {
    return samePath(i->directory(), directory());
  }

  return false;
}

bool Instance::readFromIni()
{
  Settings s(iniPath());

  if (s.iniStatus() != QSettings::NoError) {
    log::error("can't read ini {}", iniPath());
    return false;
  }

  // game name and directory are from ini unless overridden by setGame()
  if (m_gameName.isEmpty()) {
    if (auto v = s.game().name())
      m_gameName = *v;
  }

  if (m_gameDir.isEmpty()) {
    if (auto v = s.game().directory())
      m_gameDir = *v;
  }

  if (m_gameVariant.isEmpty() && !m_variantReset) {
    if (auto v = s.game().edition()) {
      m_gameVariant = *v;
    }
  }

  if (m_baseDir.isEmpty()) {
    m_baseDir = s.paths().base();
  }

  // figuring out profile from ini if it's missing
  getProfile(s);

  return true;
}

Instance::SetupResults Instance::setup(PluginContainer& plugins)
{
  return setup(plugins.plugins<IPluginGame>());
}

Instance::SetupResults Instance::setup(const std::vector<MOBase::IPluginGame*>& games)
{
  // read initial values from the ini
  if (!readFromIni()) {
    return SetupResults::BadIni;
  }

  // getting game plugin
  const auto r = getGamePlugin(games);
  if (r != SetupResults::Okay) {
    return r;
  }

  // error if the variant missing and required by the plugin
  // (an edition the plugin no longer lists is asked again too)
  if (m_plugin->gameVariants().size() > 1 &&
      (m_gameVariant.isEmpty() ||
       !m_plugin->gameVariants().contains(m_gameVariant, Qt::CaseInsensitive))) {
    return SetupResults::MissingVariant;
  } else {
    m_plugin->setGameVariant(m_gameVariant);
  }

  // update the ini in case anything was missing
  updateIni();

  // the game directory may be different than what the plugin detected, the user
  // can change it in the settings and might have multiple versions of the game
  // installed
  m_plugin->setGamePath(m_gameDir);

  return SetupResults::Okay;
}

void Instance::updateIni()
{
  Settings s(iniPath());

  if (s.iniStatus() != QSettings::NoError) {
    log::error("can't open ini {}", iniPath());
    return;
  }

  // updating the settings since some of these values might have been missing
  s.game().setName(m_gameName);
  s.game().setDirectory(m_gameDir);
  s.game().setSelectedProfileName(m_profile);

  if (!m_gameVariant.isEmpty()) {
    // don't write a variant to the ini if the plugin doesn't require one
    s.game().setEdition(m_gameVariant);
  }
}

void Instance::setGame(const QString& name, const QString& dir,
                       MOBase::IPluginGame* game)
{
  const QString previousGameDirectory = m_gameDir;
  const bool sameManagedGame =
      m_gameName.isEmpty() || m_gameName.compare(name, Qt::CaseInsensitive) == 0;
  if (sameManagedGame && !previousGameDirectory.isEmpty() && !dir.isEmpty() &&
      !samePath(previousGameDirectory, dir)) {
    Settings s(iniPath());
    if (s.iniStatus() == QSettings::NoError) {
      auto executables = s.executables();
      bool changed = false;
      // MO2 Revamped: the programs follow the game by their path inside its
      // folder only. Asking the game plugin for its own (game->executables())
      // here, before the game is active, crashed MO2: Skyrim SE's reads its
      // script extender feature, not registered yet, so every instance whose
      // game had moved closed on "Finish" in the "Where is ... now?" page
      if (game) {
        game->setGamePath(dir);
      }

      for (auto& executable : executables) {
        for (const auto& key : {QStringLiteral("binary"), QStringLiteral("workingDirectory")}) {
          auto value = executable.find(key);
          if (value == executable.end()) {
            continue;
          }
          const QString oldPath = value->second.toString();
          const QString newPath =
              remapPathWithinDirectory(oldPath, previousGameDirectory, dir);
          if (newPath != oldPath) {
            value->second = newPath;
            changed = true;
          }
        }
      }

      if (changed) {
        s.setExecutables(executables);
        if (s.sync() != QSettings::NoError) {
          log::warn("could not update executable paths after changing game directory in {}",
                    iniPath());
        }
      }
    }
  }

  m_gameName = name;
  m_gameDir  = dir;

  // MO2 Revamped: another folder can be another edition (the Steam copy
  // uninstalled, the GOG one installed): it is asked again
  if (game != nullptr && game->gameVariants().size() > 1 && !previousGameDirectory.isEmpty() &&
      !dir.isEmpty() && !samePath(previousGameDirectory, dir)) {
    m_gameVariant.clear();
    m_variantReset = true;
  }
}

void Instance::setVariant(const QString& name)
{
  m_gameVariant = name;
}

Instance::SetupResults
Instance::getGamePlugin(const std::vector<MOBase::IPluginGame*>& games)
{
  const auto linuxInstall = [](IPluginGame* game) -> QString {
    const mo2r::wine::LinuxSteam steam;
    if (steam.empty()) {
      return {};
    }
    QString candidate;
    for (const auto& found : steam.find(game->steamAPPId(), game->gameShortName())) {
      if (!game->looksValid(found.game)) {
        continue;
      }
      if (!candidate.isEmpty() && QFileInfo(candidate) != QFileInfo(found.game)) {
        return {}; // let the wizard choose between multiple installations
      }
      candidate = found.game;
    }
    return candidate;
  };
  if (!m_gameName.isEmpty() && !m_gameDir.isEmpty()) {
    // normal case: both the name and dir are in the ini

    // find the plugin by name
    for (IPluginGame* game : games) {
      if (m_gameName.compare(game->gameName(), Qt::CaseInsensitive) == 0) {
        // plugin found, check if the game directory is valid

        if (!game->looksValid(m_gameDir)) {
          // the directory from the ini is not valid anymore
          log::warn("game plugin {} says dir {} from ini {} is not valid",
                    game->gameName(), m_gameDir, iniPath());

          // note that some plugins return true for isInstalled() if a path
          // is found in the registry, but without actually checking if it's
          // valid

          if (game->isInstalled() && game->looksValid(game->gameDirectory())) {
            // bad game directory but the plugin reports there's a valid one
            // somewhere; take it instead
            log::warn("game plugin {} found a game at {}, taking it", game->gameName(),
                      game->gameDirectory().absolutePath());

            m_gameDir = game->gameDirectory().absolutePath();
          } else if (const auto path = linuxInstall(game); !path.isEmpty()) {
            m_gameDir = path;
          } else {
            // game seems to be gone completely
            log::warn("game plugin {} found no game installation at all",
                      game->gameName());
            return SetupResults::GameGone;
          }
        }

        m_plugin = game;
        return SetupResults::Okay;
      }
    }

    log::warn("game plugin {} not found", m_gameName);
    return SetupResults::PluginGone;
  } else if (m_gameName.isEmpty() && !m_gameDir.isEmpty()) {
    // the name is missing, but there's a directory; find a plugin that can
    // handle it

    log::warn("game name is missing from ini {} but dir {} is available", iniPath(),
              m_gameDir);

    for (IPluginGame* game : games) {
      if (game->looksValid(m_gameDir)) {
        // take it
        log::warn("found plugin {} that can use dir {}", game->gameName(), m_gameDir);

        m_plugin   = game;
        m_gameName = game->gameName();

        return SetupResults::Okay;
      }
    }

    log::error("no plugins can use dir {}", m_gameDir);
    return SetupResults::GameGone;
  } else if (!m_gameName.isEmpty() && m_gameDir.isEmpty()) {
    // dir is missing, find a plugin with the correct name and use the install
    // dir it detected

    log::warn("game dir is missing from ini {} but name {} is available", iniPath(),
              m_gameName);

    for (IPluginGame* game : games) {
      if (m_gameName.compare(game->gameName(), Qt::CaseInsensitive) == 0) {
        // plugin found, use its detected installation dir

        if (const auto path = linuxInstall(game); !path.isEmpty() &&
            (!game->isInstalled() || !game->looksValid(game->gameDirectory()))) {
          m_plugin = game;
          m_gameDir = path;
          return SetupResults::Okay;
        }
        if (game->isInstalled()) {
          log::warn("found plugin {} that matches name in ini {}, using auto detected "
                    "game dir {}",
                    game->gameName(), iniPath(), game->gameDirectory().absolutePath());

          m_plugin  = game;
          m_gameDir = game->gameDirectory().absolutePath();

          return SetupResults::Okay;
        } else {
          log::warn("found plugin {} that matches name in ini {}, but no game install "
                    "detected by plugin",
                    game->gameName(), iniPath());

          return SetupResults::GameGone;
        }
      }
    }

    // plugin seems to be gone
    log::error("no plugin matches name {}", m_gameName);
    return SetupResults::PluginGone;
  } else {
    // can't do anything with these two missing
    log::error("both game name and dir are missing from ini {}", iniPath());
    return SetupResults::IniMissingGame;
  }
}

void Instance::getProfile(const Settings& s)
{
  if (!m_profile.isEmpty()) {
    // there's already a profile set up, probably an override
    return;
  }

  if (auto name = s.game().selectedProfileName()) {
    // use last profile
    m_profile = *name;
    return;
  }

  // A new instance has no saved selection yet; use MO2's default profile.
  m_profile = QString::fromStdWString(AppConfig::defaultProfileName());
  m_profileSelectionMissing = true;
}

// returns a list of files and folders that must be deleted when deleting
// this instance
//
std::vector<Instance::Object> Instance::objectsForDeletion() const
{
  // native separators and one ending slash (a drive root keeps its own)
  auto prettyDir = [](QString s) {
    s = QDir::cleanPath(s);
    if (!s.endsWith("/")) {
      s += "/";
    }

    return QDir::toNativeSeparators(s);
  };

  // native separators
  auto prettyFile = [](auto s) {
    return QDir::toNativeSeparators(s);
  };

  // lowercase, native separators and one ending slash
  auto canonicalDir = [](QString s) {
    s = QDir::cleanPath(s).toLower();

    if (!s.endsWith("/")) {
      s += "/";
    }

    return QDir::toNativeSeparators(s);
  };

  // lower and native separators
  auto canonicalFile = [](auto s) {
    return QDir::toNativeSeparators(s.toLower());
  };

  // whether the given directory is contained in the root
  auto dirInRoot = [&](const QString& root, const QString& dir) {
    return canonicalDir(dir).startsWith(canonicalDir(root));
  };

  // whether the given file is contained in the root
  auto fileInRoot = [&](const QString& root, const QString& file) {
    return canonicalFile(file).startsWith(canonicalDir(root));
  };

  // a whole drive (C:\) or network share (\\server\share)
  auto isDriveOrShare = [](const QString& dir) {
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(dir));
    if (clean.size() <= 3) {
      return true;
    }
    if (clean.startsWith(QStringLiteral("//"))) {
      return clean.mid(2).split(QLatin1Char('/'), Qt::SkipEmptyParts).size() <= 2;
    }
    return false;
  };

  const QString loc = directory();
  const auto& manager = InstanceManager::singleton();
  const bool isInstallationRoot =
      isPortable() && samePath(loc, manager.portablePath());

  Settings settings(iniPath());

  if (settings.iniStatus() != QSettings::NoError) {
    log::error("can't read ini {}", iniPath());
    // the instance folder can still go; nothing else is known about it
    if (!isInstallationRoot && QDir(loc).exists() && !isDriveOrShare(loc) &&
        !dirInRoot(loc, manager.portablePath())) {
      return {{prettyDir(loc), true}};
    }
    return {};
  }

  // a folder that holds the MO2 installation, or a whole drive, is never
  // offered for deletion, even when an instance's paths point at it
  const QString installation = manager.portablePath();
  // MO2 Revamped: nor the game's folder or anything in it (mods or downloads
  // set inside it), nor a folder that holds the user's own folders
  const QString gameFolder = settings.game().directory().value_or(m_gameDir);
  QStringList userFolders;
  for (auto location : {QStandardPaths::HomeLocation, QStandardPaths::DocumentsLocation,
                        QStandardPaths::DesktopLocation, QStandardPaths::DownloadLocation}) {
    const QString folder = QStandardPaths::writableLocation(location);
    if (!folder.isEmpty()) {
      userFolders.append(folder);
    }
  }
  auto mustKeep = [&](const QString& dir) {
    if (isDriveOrShare(dir) || dirInRoot(dir, installation)) {
      return true;
    }
    if (!gameFolder.isEmpty() && (dirInRoot(dir, gameFolder) || dirInRoot(gameFolder, dir))) {
      return true;
    }
    return std::any_of(userFolders.begin(), userFolders.end(),
                       [&](const QString& folder) { return dirInRoot(dir, folder); });
  };

  // MO2 Revamped: a folder outside the instance that belongs to another MO2
  // installation or instance is never offered either. A copy made without its
  // mods (or downloads) points at the original's folders; deleting them would
  // take the original's mods. Belongs: the folder or its parent holds a
  // ModOrganizer.ini or ModOrganizer.exe, or another known instance uses it or
  // holds it.
  auto holdsMo2 = [](const QString& dir) {
    const QDir d(dir);
    return QFileInfo::exists(d.filePath(QStringLiteral("ModOrganizer.ini"))) ||
           QFileInfo::exists(d.filePath(QStringLiteral("ModOrganizer.exe")));
  };
  std::vector<QString> otherInstances = manager.globalInstancePaths();
  for (const auto& p : manager.portableInstancePaths()) {
    otherInstances.push_back(p);
  }
  auto usedElsewhere = [&](const QString& dir) {
    if (holdsMo2(dir)) {
      return true;
    }
    const QString parent = QFileInfo(QDir::cleanPath(dir)).path();
    if (!samePath(parent, loc) && holdsMo2(parent)) {
      return true;
    }
    for (const auto& other : otherInstances) {
      if (samePath(other, loc)) {
        continue;
      }
      if (dirInRoot(other, dir)) {
        return true;
      }
      Settings s(manager.iniPath(other));
      if (s.iniStatus() != QSettings::NoError) {
        continue;
      }
      for (const QString& used : {s.paths().downloads(), s.paths().mods(), s.paths().cache(),
                                  s.paths().profiles(), s.paths().overwrite()}) {
        // a folder that holds the other's; or one inside the other's, unless
        // that is a drive, a user folder or the like (never deleted anyway)
        if (dirInRoot(dir, used) || (dirInRoot(used, dir) && !mustKeep(used))) {
          return true;
        }
      }
    }
    return false;
  };

  // directories that might contain the individual files and directories
  // set in the path settings
  std::vector<Object> roots;

  // The original portable instance uses the application directory and must
  // never delete that directory. Named portable instances own their folders.
  if (!isInstallationRoot) {
    if (QDir(loc).exists() && !mustKeep(loc)) {
      roots.push_back({loc, true});
    }
  }

  // a base folder elsewhere is not offered as a whole: it may hold other
  // things or be shared; its MO2 folders below are listed one by one

  // all the directories that are part of an instance; none of them are
  // mandatory for deletion
  const std::vector<Object> dirs = {
      settings.paths().downloads(),
      settings.paths().mods(),
      settings.paths().cache(),
      settings.paths().profiles(),
      settings.paths().overwrite(),
      QDir(m_dir).filePath(QString::fromStdWString(AppConfig::dumpsDir())),
      QDir(m_dir).filePath(QString::fromStdWString(AppConfig::logPath())),
  };

  // all the files that are part of an instance
  const std::vector<Object> files = {
      {iniPath(), true},  // the ini file must be deleted
  };

  // this will contain the root directories, plus all the individual
  // directories that are not inside these roots
  std::vector<Object> cleanDirs;

  for (const auto& f : dirs) {
    bool inRoots = false;

    for (const auto& root : roots) {
      if (dirInRoot(root.path, f.path)) {
        inRoots = true;
        break;
      }
    }

    if (!inRoots) {
      // not in roots, this is a path that was changed by the user; make
      // sure it exists
      if (QDir(f.path).exists() && !mustKeep(f.path) && !usedElsewhere(f.path)) {
        cleanDirs.push_back({prettyDir(f.path), f.mandatoryDelete});
      }
    }
  }

  // prepending the roots
  for (auto itor = roots.rbegin(); itor != roots.rend(); ++itor) {
    cleanDirs.insert(cleanDirs.begin(), {prettyDir(itor->path), itor->mandatoryDelete});
  }

  // this will contain the individual files that are not inside the roots;
  // not that this only contains the INI file for now, so most of this is
  // useless
  std::vector<Object> cleanFiles;

  for (const auto& f : files) {
    bool inRoots = false;

    for (const auto& root : roots) {
      if (fileInRoot(root.path, f.path)) {
        inRoots = true;
        break;
      }
    }  // cov-exclude: the only root is the instance folder, which always holds its ini, so the loop always ends in the break

    if (!inRoots) {
      // not in roots, this is a path that was changed by the user; make
      // sure it exists
      if (QFileInfo(f.path).exists()) {
        cleanFiles.push_back({prettyFile(f.path), f.mandatoryDelete});
      }
    }
  }

  // contains all the directories and files to be deleted
  std::vector<Object> all;
  all.insert(all.end(), cleanDirs.begin(), cleanDirs.end());
  all.insert(all.end(), cleanFiles.begin(), cleanFiles.end());

  // mandatory on top
  std::stable_sort(all.begin(), all.end());

  return all;
}

InstanceManager::InstanceManager()
{}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager s_Instance;
  return s_Instance;
}

void InstanceManager::overrideInstance(const QString& instanceName)
{
  m_overrideInstanceName = instanceName;
}

void InstanceManager::overrideProfile(const QString& profileName)
{
  m_overrideProfileName = profileName;
}

void InstanceManager::clearOverrides()
{
  m_overrideInstanceName = {};
  m_overrideProfileName  = {};
}

std::unique_ptr<Instance> InstanceManager::currentInstance() const
{
  const QString profile = m_overrideProfileName ? *m_overrideProfileName : "";

  if (isEldenRingOnlyPortableMode()) {
    // The Elden Ring-only edition is bound to its own portable data. Do not
    // read an instance selection shared with another MO2 installation.
    if (portableInstanceExists()) {
      return std::make_unique<Instance>(portablePath(), true, profile);
    }
    return {};
  }

  const QString legacyName = GlobalSettings::currentInstance();

  auto resolveIdentifier = [&](const QString& identifier)
      -> std::unique_ptr<Instance> {
    if (identifier.isEmpty()) {
      if (portableInstanceExists()) {
        return std::make_unique<Instance>(portablePath(), true, profile);
      }
      return {};
    }

    if (identifier.startsWith(PortableInstanceKeyPrefix)) {
      const QString name = identifier.mid(PortableInstanceKeyPrefix.size());
      if (name.isEmpty()) {
        // "portable/" alone, as on the root portable instance's shortcut
        if (portableInstanceExists()) {
          return std::make_unique<Instance>(portablePath(), true, profile);
        }
        return {};
      }
      const QString path = portableInstancePath(name);
      if (portableInstanceExists(path)) {
        return std::make_unique<Instance>(path, true, profile);
      }
      return {};
    }

    return std::make_unique<Instance>(instancePath(identifier), false, profile);
  };

  const QString installationId = currentInstanceInstallationId();

  if (m_overrideInstanceName) {
    return resolveIdentifier(*m_overrideInstanceName);
  }

  if (const auto name =
          GlobalSettings::currentInstanceForInstallation(installationId)) {
    if (auto selected = resolveIdentifier(*name)) {
      return selected;
    }

    if (portableInstanceExists()) {
      log::info(
          "saved MO2 instance '{}' for this installation no longer exists; "
          "using the local portable instance",
          *name);
      return std::make_unique<Instance>(portablePath(), true, profile);
    }
    return {};
  }

  if (portableInstanceExists()) {
    // A local MO2.ini identifies an instance belonging to this installation.
    // Prefer it over a legacy selection made by a different MO2 copy.
    return std::make_unique<Instance>(portablePath(), true, profile);
  }

  if (!legacyName.isEmpty()) {
    const QString path = instancePath(legacyName);
    if (QDir(path).exists()) {
      // Copy the legacy selection into this installation's scoped key, but
      // leave the shared value intact for older MO2 installations.
      GlobalSettings::setCurrentInstanceForInstallation(legacyName,
                                                        installationId);
      return std::make_unique<Instance>(path, false, profile);
    }
  }

  // No selection has been saved for this installation yet.
  return {};
}

void InstanceManager::clearCurrentInstance()
{
  setCurrentInstance("");
  m_overrideInstanceName = {};
}

void InstanceManager::setCurrentInstance(const QString& name)
{
  if (isEldenRingOnlyPortableMode()) {
    return;
  }

  // what is chosen now counts over what the command line asked for
  m_overrideInstanceName = {};

  GlobalSettings::setCurrentInstanceForInstallation(
      name, currentInstanceInstallationId());
}

void InstanceManager::setCurrentInstance(const Instance& instance)
{
  setCurrentInstance(instance.instanceIdentifier());
}

QString InstanceManager::instancePath(const QString& instanceName) const
{
  return QDir::fromNativeSeparators(globalInstancesRootPath() + "/" + instanceName);
}

QString InstanceManager::globalInstancesRootPath() const
{
  if (mo2r::wine::nativeWine() && !mo2r::wine::globalRoot().isEmpty())
    return mo2r::wine::globalRoot();
  if (isPortableMode()) {
    return QDir::fromNativeSeparators(
        QDir(portablePath()).filePath("GlobalInstances"));
  }

  // GenericDataLocation resolves to the user's LocalAppData root on Windows.
  // Keep Revamped's standard instances in a separate product directory rather
  // than sharing AppLocalDataLocation/ModOrganizer with upstream MO2.
  const QString localDataRoot =
      QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
  return QDir::fromNativeSeparators(
      QDir(localDataRoot).filePath("MO2 Revamped/Instances"));
}

QString InstanceManager::iniPath(const QString& instanceDir) const
{
  return QDir(instanceDir).filePath(QString::fromStdWString(AppConfig::iniFileName()));
}

std::vector<QString> InstanceManager::globalInstancePaths() const
{
  if (isEldenRingOnlyPortableMode()) {
    return {};
  }

  const QDir root(globalInstancesRootPath());
  const auto dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

  std::vector<QString> list;

  for (auto&& d : dirs) {
    const QFileInfo iniFile(QDir(root.filePath(d)), "ModOrganizer.ini");
    log::debug("Checking for INI at path '{}'", iniFile.absoluteFilePath());

    if (iniFile.exists()) {
      log::debug("Found INI at path '{}'", iniFile.absoluteFilePath());
      list.push_back(root.filePath(d));
    }
  }

  return list;
}

bool InstanceManager::hasAnyInstances() const
{
  return !portableInstancePaths().empty() || !globalInstancePaths().empty();
}

QString InstanceManager::portablePath() const
{
  return applicationDirectory();
}

void InstanceManager::setApplicationDirectory(const QString& directory)
{
  s_applicationDirectory = directory;
}

bool InstanceManager::portableInstanceExists() const
{
  return portableInstanceExists(portablePath());
}

QString InstanceManager::portableInstancesRootPath() const
{
  return QDir(portablePath()).filePath("PortableInstances");
}

QString InstanceManager::portableInstancePath(const QString& name) const
{
  return QDir(portableInstancesRootPath())
      .filePath(MOBase::sanitizeFileName(name));
}

QString InstanceManager::isolatedInstancesRootPath() const
{
  return QDir(portablePath()).filePath("IsolatedInstances");
}

QString InstanceManager::isolatedInstancePath(const QString& name) const
{
  return QDir(isolatedInstancesRootPath())
      .filePath(MOBase::sanitizeFileName(name));
}

std::vector<QString> InstanceManager::portableInstancePaths() const
{
  std::vector<QString> paths;
  if (portableInstanceExists(portablePath())) {
    paths.push_back(portablePath());
  }

  // This edition intentionally exposes only the instance in its own folder.
  if (isEldenRingOnlyPortableMode()) {
    return paths;
  }

  const QDir root(portableInstancesRootPath());
  const auto names = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot |
                                        QDir::NoSymLinks,
                                    QDir::Name | QDir::IgnoreCase);
  for (const auto& name : names) {
    const QString path = root.filePath(name);
    if (portableInstanceExists(path)) {
      paths.push_back(path);
    }
  }

  return paths;
}

bool InstanceManager::portableInstanceExists(const QString& directory) const
{
  return QFile::exists(iniPath(directory));
}

bool InstanceManager::allowedToChangeInstance() const
{
  return !isEldenRingOnlyPortableMode();
}

bool InstanceManager::isEldenRingOnlyPortableMode() const
{
  return QFileInfo(QDir(portablePath()).filePath("eldenring-only.portable"))
      .isFile();
}

bool InstanceManager::isPortableMode() const
{
  const QDir applicationDirectory(portablePath());
  return isEldenRingOnlyPortableMode() ||
         QFileInfo(applicationDirectory.filePath("portable.txt")).isFile() ||
         portableInstanceExists();
}

MOBase::IPluginGame*
InstanceManager::gamePluginForDirectory(const QString& instanceDir,
                                        PluginContainer& plugins) const
{
  return const_cast<MOBase::IPluginGame*>(
      gamePluginForDirectory(instanceDir, const_cast<const PluginContainer&>(plugins)));
}

const MOBase::IPluginGame*
InstanceManager::gamePluginForDirectory(const QString& instanceDir,
                                        const PluginContainer& plugins) const
{
  return gamePluginForDirectory(instanceDir, plugins.plugins<IPluginGame>());
}

const MOBase::IPluginGame*
InstanceManager::gamePluginForDirectory(
    const QString& instanceDir, const std::vector<MOBase::IPluginGame*>& games) const
{
  const QString ini = iniPath(instanceDir);

  // reading ini
  Settings s(ini);

  if (s.iniStatus() != QSettings::NoError) {
    log::error("failed to load settings from {}", ini);
    return nullptr;
  }

  // using game name from ini, if available
  const auto instanceGameName = s.game().name();

  if (instanceGameName && !instanceGameName->isEmpty()) {
    for (const IPluginGame* game : games) {
      if (instanceGameName->compare(game->gameName(), Qt::CaseInsensitive) == 0) {
        return game;
      }
    }

    log::error("no plugin has game name '{}' that was found in ini {}",
               *instanceGameName, ini);
  } else {
    log::error("no game name found in ini {}", ini);
  }

  // using game directory from ini, if available
  const auto gameDir = s.game().directory();

  if (gameDir && !gameDir->isEmpty()) {
    for (const IPluginGame* game : games) {
      if (game->looksValid(*gameDir)) {
        return game;
      }
    }

    log::error("no plugin appears to support game directory '{}' from ini {}", *gameDir,
               ini);
  } else {
    log::error("no game directory found in ini {}", ini);
  }

  // looking for a plugin that can handle the directory
  log::debug("falling back on looksValid check");

  for (const IPluginGame* game : games) {
    if (game->looksValid(instanceDir)) {
      return game;
    }
  }

  return nullptr;
}

QString InstanceManager::makeUniqueName(const QString& instanceName,
                                       const QString& parentDirectory) const
{
  const QString sanitized = MOBase::sanitizeFileName(instanceName);
  const QDir root(parentDirectory.isEmpty() ? globalInstancesRootPath()
                                             : parentDirectory);

  // Try the base name first, then keep adding a numeric suffix until a free
  // folder name is found.
  QString name = sanitized;
  quint64 suffix = 2;
  for (;;) {
    if (!root.exists(name)) {
      return name;
    }

    name = QString("%1 (%2)").arg(sanitized).arg(suffix++);
  }
}
