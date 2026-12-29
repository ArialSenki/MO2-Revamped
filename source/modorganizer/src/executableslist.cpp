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

#include "executableslist.h"

#include "iplugingame.h"
#include "utility.h"
#include <log.h>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>

#include <algorithm>

using namespace MOBase;

ExecutablesList::iterator ExecutablesList::begin()
{
  return m_Executables.begin();
}

ExecutablesList::const_iterator ExecutablesList::begin() const
{
  return m_Executables.begin();
}

ExecutablesList::iterator ExecutablesList::end()
{
  return m_Executables.end();
}

ExecutablesList::const_iterator ExecutablesList::end() const
{
  return m_Executables.end();
}

std::size_t ExecutablesList::size() const
{
  return m_Executables.size();
}

bool ExecutablesList::empty() const
{
  return m_Executables.empty();
}

void ExecutablesList::loadFrom(const MOBase::IPluginGame* game,
                               const std::vector<std::map<QString, QVariant>>& saved,
                               const QStringList& removed, const QString& modsPath)
{
  log::debug("loading executables");

  m_Executables.clear();

  // whether the executable list in the .ini is still using the old custom
  // executables from 2.2.0, see upgradeFromCustom()
  bool needsUpgrade = false;

  for (auto& map : saved) {
    Executable::Flags flags;

    // a key that isn't saved reads as nothing, as a map's operator[] gives
    auto value = [&](const char* key) {
      const auto itor = map.find(key);
      return itor == map.end() ? QVariant() : itor->second;
    };

    if (value("toolbar").toBool())
      flags |= Executable::ShowInToolbar;

    if (value("ownicon").toBool())
      flags |= Executable::UseApplicationIcon;

    if (value("hide").toBool())
      flags |= Executable::Hide;

    if (value("usevfs").toBool())
      flags |= Executable::UseVfsWhenDeployed;

    if (map.contains("custom")) {
      // the "custom" setting only exists in older versions
      needsUpgrade = true;
    }

    setExecutable(Executable()
                      .title(value("title").toString())
                      .binaryInfo(QFileInfo(value("binary").toString()))
                      .arguments(value("arguments").toString())
                      .steamAppID(value("steamAppID").toString())
                      .workingDirectory(value("workingDirectory").toString())
                      .flags(flags));
  }

  // MO2 Revamped: the plugin's executables the user removed or renamed in Edit
  // programs aren't added back
  for (const auto& exe : getPluginExecutables(game)) {
    if (!removed.contains(exe.title(), Qt::CaseInsensitive)) {
      setExecutable(exe, IgnoreExisting);
    }
  }
  addFromModRoots(game, removed, modsPath);

  if (needsUpgrade)
    upgradeFromCustom(game);

  dump();
}

std::vector<std::map<QString, QVariant>> ExecutablesList::toSaved() const
{
  std::vector<std::map<QString, QVariant>> v;

  for (const auto& item : *this) {
    std::map<QString, QVariant> map;

    map["title"]            = item.title();
    map["toolbar"]          = item.isShownOnToolbar();
    map["ownicon"]          = item.usesOwnIcon();
    map["hide"]             = item.hide();
    // only when set: the entries of every other instance stay as they were
    if (item.flags().testFlag(Executable::UseVfsWhenDeployed)) {
      map["usevfs"] = true;
    }
    map["binary"]           = item.binaryInfo().filePath();
    map["arguments"]        = item.arguments();
    map["workingDirectory"] = item.workingDirectory();
    map["steamAppID"]       = item.steamAppID();

    v.push_back(std::move(map));
  }

  return v;
}

std::vector<Executable>
ExecutablesList::getPluginExecutables(MOBase::IPluginGame const* game,
                                      bool includeMissing) const
{
  Q_ASSERT(game != nullptr);

  std::vector<Executable> v;

  for (const ExecutableInfo& info : game->executables()) {
    if (!includeMissing && !info.isValid()) {
      continue;
    }

    v.push_back({info, Executable::UseApplicationIcon});
  }

  const QFileInfo eppBin(QCoreApplication::applicationDirPath() +
                         "/explorer++/Explorer++.exe");

  if (eppBin.exists()) {
    const auto args = QString("\"%1\"").arg(
        QDir::toNativeSeparators(game->dataDirectory().absolutePath()));

    const auto exe = Executable()
                         .title("Explore Virtual Folder")
                         .binaryInfo(eppBin)
                         .arguments(args)
                         .workingDirectory(eppBin.absolutePath())
                         .flags(Executable::UseApplicationIcon);

    v.push_back(exe);
  }

  return v;
}

std::vector<std::pair<QString, QString>>
ExecutablesList::resetFromPlugin(MOBase::IPluginGame const* game)
{
  log::debug("resetting plugin executables");

  Q_ASSERT(game != nullptr);

  std::vector<std::pair<QString, QString>> renamed;
  for (const auto& exe : getPluginExecutables(game)) {
    setExecutable(exe, MoveExisting, &renamed);
  }
  return renamed;
}

// MO2 Revamped: whether `before` and `after` are the same file inside a mod
// that was renamed: mods\<old name>\x\y.exe and mods\<new name>\x\y.exe
static bool sameFileInRenamedMod(const QString& before, const QString& after,
                                 const QString& modsPath)
{
  if (modsPath.isEmpty()) {
    return false;
  }

  const QDir mods(modsPath);
  const QString a = QDir::fromNativeSeparators(mods.relativeFilePath(before));
  const QString b = QDir::fromNativeSeparators(mods.relativeFilePath(after));

  if (a.startsWith("..") || b.startsWith("..") || QDir::isAbsolutePath(a) ||
      QDir::isAbsolutePath(b)) {
    return false;
  }

  const auto aSlash = a.indexOf('/');
  const auto bSlash = b.indexOf('/');
  if (aSlash <= 0 || bSlash <= 0) {
    return false;
  }

  return a.mid(aSlash).compare(b.mid(bSlash), Qt::CaseInsensitive) == 0;
}

// MO2 Revamped: a program of the game plugin's that isn't in the game folder
// but in a mod's Root folder (a collection puts the script extender there,
// as Vortex does): that file, which a root launch runs as the game folder's;
// empty when no mod has it. Only mods enabled in the profile in use count, and
// only when exactly one of them has it: a disabled mod (one the user turned
// off because it looked wrong) or two mods disagreeing never give the toolbar
// a program to run
static QString rootCopyOf(const MOBase::IPluginGame* game, const QFileInfo& binary,
                          const QString& modsPath,
                          const std::function<bool(const QString&)>& enabled)
{
  if (modsPath.isEmpty() || binary.fileName().isEmpty() || !enabled) {
    return {};
  }
  const QDir gameDir = game->gameDirectory();
  const QString rel  = gameDir.relativeFilePath(binary.absoluteFilePath());
  if (rel.isEmpty() || rel.startsWith(QStringLiteral(".."))) {
    return {};
  }
  const QDir mods(modsPath);
  QString found;
  for (const QString& mod : mods.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (!enabled(mod)) {
      continue;
    }
    const QString candidate = mods.absoluteFilePath(mod + QStringLiteral("/Root/") + rel);
    if (QFileInfo(candidate).isFile()) {
      if (!found.isEmpty()) {
        return {};
      }
      found = candidate;
    }
  }
  return found;
}

void ExecutablesList::setRootModFilter(std::function<bool(const QString& mod)> enabled)
{
  m_RootModEnabled = std::move(enabled);
}

bool ExecutablesList::addFromModRoots(MOBase::IPluginGame const* game,
                                      const QStringList& skippedTitles,
                                      const QString& modsPath)
{
  bool added = false;

  for (const ExecutableInfo& info : game->executables()) {
    if (info.isValid() || skippedTitles.contains(info.title(), Qt::CaseInsensitive) ||
        find(info.title()) != end()) {
      continue;
    }
    const QString root = rootCopyOf(game, info.binary(), modsPath, m_RootModEnabled);
    if (root.isEmpty()) {
      continue;
    }
    log::debug("adding plugin executable '{}' from a mod's Root folder: {}",
               info.title(), QDir::toNativeSeparators(root));
    ExecutableInfo fromRoot(info.title(), QFileInfo(root));
    for (const QString& arg : info.arguments()) {
      fromRoot.withArgument(arg);
    }
    if (!info.steamAppID().isEmpty()) {
      fromRoot.withSteamAppId(info.steamAppID());
    }
    Executable exe(fromRoot, Executable::UseApplicationIcon);
    // the game folder is where it runs from
    exe.workingDirectory(game->gameDirectory().absolutePath());
    setExecutable(exe, IgnoreExisting);
    added = true;
  }

  return added;
}

bool ExecutablesList::addMissingFromPlugin(MOBase::IPluginGame const* game,
                                           const QStringList& skippedTitles,
                                           const QString& modsPath)
{
  Q_ASSERT(game != nullptr);

  bool added = addFromModRoots(game, skippedTitles, modsPath);

  for (const auto& exe : getPluginExecutables(game)) {
    // MO2 Revamped: one the user removed or renamed stays that way
    if (skippedTitles.contains(exe.title(), Qt::CaseInsensitive)) {
      continue;
    }

    auto existing = find(exe.title());
    if (existing == end()) {
      log::debug("adding new plugin executable '{}'", exe.title());
      setExecutable(exe, IgnoreExisting);
      added = true;
    } else if (!existing->binaryInfo().exists() && exe.binaryInfo().exists() &&
               (sameFileInRenamedMod(existing->binaryInfo().absoluteFilePath(),
                                     exe.binaryInfo().absoluteFilePath(), modsPath) ||
                // or the plugin's file in the game folder was renamed (F4SEVR's
                // loader): a missing file in the folder of the plugin's own
                existing->binaryInfo().absolutePath().compare(
                    exe.binaryInfo().absolutePath(), Qt::CaseInsensitive) == 0)) {
      // MO2 Revamped: only the plugin's own path in a renamed mod; a path the
      // user chose that's missing for now (a drive not plugged in) stays
      // its mod was renamed: the program moved with it
      log::debug("updating the path of plugin executable '{}'", exe.title());
      existing->binaryInfo(exe.binaryInfo());
      existing->workingDirectory(exe.workingDirectory());
      added = true;
    }
  }

  return added;
}

const Executable& ExecutablesList::get(const QString& title) const
{
  for (const auto& exe : m_Executables) {
    if (exe.title() == title) {
      return exe;
    }
  }

  throw std::runtime_error(
      QString("executable not found: %1").arg(title).toLocal8Bit().constData());
}

Executable& ExecutablesList::get(const QString& title)
{
  return const_cast<Executable&>(std::as_const(*this).get(title));
}

// MO2 Revamped: whether two paths are the same program. QFileInfo's == calls any
// two files that don't exist the same one, so one deleted tool took another's
// settings
static bool sameProgram(const QFileInfo& a, const QFileInfo& b)
{
  const QString canonicalA = a.canonicalFilePath();
  const QString canonicalB = b.canonicalFilePath();
  if (!canonicalA.isEmpty() && !canonicalB.isEmpty()) {
    return canonicalA.compare(canonicalB, Qt::CaseInsensitive) == 0;
  }
  return QDir::cleanPath(a.absoluteFilePath())
             .compare(QDir::cleanPath(b.absoluteFilePath()), Qt::CaseInsensitive) == 0;
}

Executable& ExecutablesList::getByBinary(const QFileInfo& info)
{
  for (Executable& exe : m_Executables) {
    if (sameProgram(exe.binaryInfo(), info)) {
      return exe;
    }
  }
  throw std::runtime_error("invalid info");
}

ExecutablesList::iterator ExecutablesList::find(const QString& title,
                                                bool caseSensitive)
{
  const auto cif = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;

  return std::find_if(begin(), end(), [&](auto&& e) {
    return (e.title().compare(title, cif) == 0);
  });
}

ExecutablesList::const_iterator ExecutablesList::find(const QString& title,
                                                      bool caseSensitive) const
{
  const auto cif = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;

  return std::find_if(begin(), end(), [&](auto&& e) {
    return (e.title().compare(title, cif) == 0);
  });
}

bool ExecutablesList::titleExists(const QString& title) const
{
  // as find() does: titles differing only in case would become one program
  auto test = [&](const Executable& exe) {
    return exe.title().compare(title, Qt::CaseInsensitive) == 0;
  };
  return std::find_if(m_Executables.begin(), m_Executables.end(), test) !=
         m_Executables.end();
}

void ExecutablesList::setExecutable(const Executable& exe)
{
  setExecutable(exe, MergeExisting);
}

void ExecutablesList::setExecutable(const Executable& exe, SetFlags flags,
                                    std::vector<std::pair<QString, QString>>* renamed)
{
  auto itor = find(exe.title());

  if (itor != end()) {
    if (flags == IgnoreExisting) {
      return;
    }

    if (flags == MoveExisting) {
      const auto newTitle = makeNonConflictingTitle(exe.title());
      if (!newTitle) {
        log::error("executable '{}' was in the way but could not be renamed",
                   exe.title());

        return;
      }

      log::warn("executable '{}' was in the way and was renamed to '{}'", itor->title(),
                *newTitle);

      if (renamed != nullptr) {
        renamed->emplace_back(itor->title(), *newTitle);
      }
      itor->title(*newTitle);
      itor = end();
    }
  }

  if (itor == m_Executables.end()) {
    m_Executables.push_back(exe);
  } else {
    itor->mergeFrom(exe);
  }
}

void ExecutablesList::remove(const QString& title)
{
  auto itor = find(title);
  if (itor != m_Executables.end()) {
    m_Executables.erase(itor);
  }
}

std::optional<QString> ExecutablesList::makeNonConflictingTitle(const QString& prefix)
{
  const int max = 100;

  for (int i = 0; i < max; ++i) {
    const auto title = i == 0 ? prefix : prefix + QString(" (%1)").arg(i);
    if (!titleExists(title)) {
      return title;
    }
  }

  log::error("ran out of executable titles for prefix '{}'", prefix);
  return {};
}

void ExecutablesList::upgradeFromCustom(MOBase::IPluginGame const* game)
{
  log::debug("upgrading executables list");

  Q_ASSERT(game != nullptr);

  // prior to 2.2.1, plugin executables were special in the sense that they
  // did not store certain settings, like the binary info and working directory;
  // those were filled in when MO started, but never saved
  //
  // this interferes with the new executables list, which is completely
  // customizable, because plugin executables are only added to the list when
  // they don't exist at all and are ignored otherwise, leaving some of the
  // fields completely blank
  //
  // when the "custom" setting is found in the .ini file (see load()), it is
  // assumed that the older scheme is still present; in that case, the plugin
  // executables force their binary info and working directory into the existing
  // executables one last time
  //
  // from that point on, plugin executables are ignored unless they're
  // completely missing from the list, allowing users to customize them as they
  // want

  for (const auto& exe : getPluginExecutables(game)) {
    auto itor = find(exe.title());
    if (itor == end()) {
      continue;
    }

    if (!itor->binaryInfo().exists()) {
      itor->binaryInfo(exe.binaryInfo());
    }

    if (itor->workingDirectory().isEmpty()) {
      itor->workingDirectory(exe.workingDirectory());
    }
  }
}

void ExecutablesList::dump() const
{
  for (const auto& e : m_Executables) {
    QStringList flags;

    if (e.flags() & Executable::ShowInToolbar) {
      flags.push_back("toolbar");
    }

    if (e.flags() & Executable::UseApplicationIcon) {
      flags.push_back("icon");
    }

    if (e.flags() & Executable::Hide) {
      flags.push_back("hide");
    }

    if (e.flags() & Executable::UseVfsWhenDeployed) {
      flags.push_back("usevfs");
    }

    log::debug(" . executable '{}'\n"
               "    binary: {}\n"
               "    arguments: {}\n"
               "    steam ID: {}\n"
               "    directory: {}\n"
               "    flags: {} ({})",
               e.title(), e.binaryInfo().filePath(), e.arguments(), e.steamAppID(),
               e.workingDirectory(), flags.join("|"), e.flags());
  }
}

Executable::Executable(QString title) : m_title(title) {}

Executable::Executable(const MOBase::ExecutableInfo& info, Flags flags)
    : m_title(info.title()), m_binaryInfo(info.binary()),
      // plugins give whole option strings ("-HmdEnable 1") as one item
      m_arguments(info.arguments().join(" ")),
      m_steamAppID(info.steamAppID()),
      m_workingDirectory(info.workingDirectory().path()), m_flags(flags)
{}

const QString& Executable::title() const
{
  return m_title;
}

const QFileInfo& Executable::binaryInfo() const
{
  return m_binaryInfo;
}

const QString& Executable::arguments() const
{
  return m_arguments;
}

const QString& Executable::steamAppID() const
{
  return m_steamAppID;
}

const QString& Executable::workingDirectory() const
{
  return m_workingDirectory;
}

Executable::Flags Executable::flags() const
{
  return m_flags;
}

Executable& Executable::title(const QString& s)
{
  m_title = s;
  return *this;
}

Executable& Executable::binaryInfo(const QFileInfo& fi)
{
  m_binaryInfo = fi;
  return *this;
}

Executable& Executable::arguments(const QString& s)
{
  m_arguments = s;
  return *this;
}

Executable& Executable::steamAppID(const QString& s)
{
  m_steamAppID = s;
  return *this;
}

Executable& Executable::workingDirectory(const QString& s)
{
  m_workingDirectory = s;
  return *this;
}

Executable& Executable::flags(Flags f)
{
  m_flags = f;
  return *this;
}

bool Executable::isShownOnToolbar() const
{
  return m_flags.testFlag(ShowInToolbar);
}

void Executable::setShownOnToolbar(bool state)
{
  if (state) {
    m_flags |= ShowInToolbar;
  } else {
    m_flags &= ~ShowInToolbar;
  }
}

bool Executable::usesOwnIcon() const
{
  return m_flags.testFlag(UseApplicationIcon);
}

bool Executable::hide() const
{
  return m_flags.testFlag(Hide);
}

void Executable::mergeFrom(const Executable& other)
{
  // this happens after executables are loaded from settings and plugin
  // executables are being added, or when users are modifying executables

  m_title            = other.title();
  m_binaryInfo       = other.binaryInfo();
  m_arguments        = other.arguments();
  m_steamAppID       = other.steamAppID();
  m_workingDirectory = other.workingDirectory();
  m_flags            = other.flags();
}
