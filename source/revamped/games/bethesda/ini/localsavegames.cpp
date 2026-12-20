// MO2 Revamped: Bethesda game framework, saves kept in the profile.
// Copyright (C) 2026 MO2 Revamped. GPL-3.0-or-later, like Mod Organizer 2.
// The steps and values are MO2's (game_gamebryo's GamebryoLocalSavegames).
#include "localsavegames.h"

#include "core/bethesdagame.h"
#include "ini/inifiles.h"

#include <iprofile.h>
#include <log.h>

#include <QDir>
#include <QFile>

#include <utility>

namespace mo2r::bethesda
{

namespace
{
  // the game reads sLocalSavePath relative to its My Games folder
  constexpr QStringView SavesDummy = u"__MO_Saves\\";
  // markers for "the key isn't there" (no real value looks like them)
  constexpr QStringView Skip   = u"SKIP_ME";
  constexpr QStringView Delete = u"DELETE_ME";
  constexpr int MaxValue       = 260;  // MAX_PATH, as the games read them
}  // namespace

QString IniLocalSavegames::savesDummy() const
{
  const QStringView own = m_Game->definition().localSavesDummy;
  return (own.isEmpty() ? SavesDummy : own).toString();
}

QDir IniLocalSavegames::localSavesDirectory() const
{
  return QDir(m_Game->myGamesPath()).absoluteFilePath(savesDummy());
}

MappingType IniLocalSavegames::mappings(const QDir& profileSaveDir) const
{
  return {{profileSaveDir.absolutePath(), localSavesDirectory().absolutePath(), true, true}};
}

bool IniLocalSavegames::prepareProfile(MOBase::IProfile* profile)
{
  const bool enable = profile->localSavesEnabled();
  const QString ini = profileIniFolder(profile, m_Game->myGamesPath()) + "/" +
                      m_Game->definition().localSavesIni.toString();
  const QString saved = profile->absolutePath() + "/savepath.ini";

  const QString path    = iniValue(ini, "General", "sLocalSavePath", Skip.toString(), MaxValue);
  const QString myGames = iniValue(ini, "General", "bUseMyGamesDirectory", Skip.toString(), MaxValue);
  const QString dummy       = savesDummy();
  const bool alreadyEnabled = path == dummy;

  if (enable) {
    QDir saves = localSavesDirectory();
    if (!saves.exists()) {
      saves.mkdir(".");
    }
  }

  if (enable && !alreadyEnabled) {
    // the user's own values, for when local saves are turned off again; if they
    // can't be put aside, the game's INI keeps them
    const auto putAside = [&saved](const QString& key, const QString& value) {
      return value == Skip || setIniValue(saved, "General", key, value);
    };
    if (!putAside("sLocalSavePath", path) ||
        !putAside("bUseMyGamesDirectory", myGames)) {
      MOBase::log::warn("can't write \"{}\", the saves stay where they were", saved);
      return false;
    }
    setIniValue(ini, "General", "sLocalSavePath", dummy);
    setIniValue(ini, "General", "bUseMyGamesDirectory", "1");
  }

  if (!enable && alreadyEnabled) {
    if (QFile::exists(saved)) {
      const QString oldPath =
          iniValue(saved, "General", "sLocalSavePath", Delete.toString(), MaxValue);
      const QString oldMyGames =
          iniValue(saved, "General", "bUseMyGamesDirectory", Delete.toString(), MaxValue);
      // a value the user didn't have is removed again. The path last: while it
      // points at the profile's saves, the next time tries again
      for (const auto& [key, value] :
           {std::pair{QStringLiteral("bUseMyGamesDirectory"), oldMyGames},
            std::pair{QStringLiteral("sLocalSavePath"), oldPath}}) {
        const bool back = value != Delete ? setIniValue(ini, "General", key, value)
                                          : removeIniValue(ini, "General", key);
        if (!back) {
          // the only copy of the user's values stays
          MOBase::log::warn("can't write \"{}\", \"{}\" is kept", ini, saved);
          return false;
        }
      }
      QFile::remove(saved);
    } else {
      removeIniValue(ini, "General", "sLocalSavePath");
      removeIniValue(ini, "General", "bUseMyGamesDirectory");
    }
  }

  return enable != alreadyEnabled;
}

}  // namespace mo2r::bethesda
