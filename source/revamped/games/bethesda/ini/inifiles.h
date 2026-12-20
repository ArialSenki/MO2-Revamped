// MO2 Revamped: Bethesda game framework, the games' INI files.
// Copyright (C) 2026 MO2 Revamped. GPL-3.0-or-later, like Mod Organizer 2.
//
// The games read their INIs with GetPrivateProfileString, so the framework
// reads them the same way; writes go through MO2's WriteRegistryValue (it
// clears a read-only flag first, as MO2 always did).
#pragma once

#include <QDir>
#include <QString>

namespace MOBase
{
class IProfile;
}

namespace mo2r::bethesda
{

// a value of an INI, defaultValue if missing; at most maxLength characters
QString iniValue(const QString& iniPath, const QString& section, const QString& key,
                 const QString& defaultValue, int maxLength = 260);

// writes a value; false on failure
bool setIniValue(const QString& iniPath, const QString& section, const QString& key,
                 const QString& value);

// removes a key; false on failure
bool removeIniValue(const QString& iniPath, const QString& section, const QString& key);

// removes a section with all its keys, asking about a read-only INI as the writes
// do; false on failure
bool removeIniSection(const QString& iniPath, const QString& section);

// the folder with the INIs a profile uses: its own with local settings,
// otherwise the game's My Games folder
QString profileIniFolder(const MOBase::IProfile* profile, const QString& myGamesPath);

// copies sourceFolder/sourceName to directory/destinationName unless that
// exists; with no source (the game never made it), an empty file is made there
// (MO2's profile setup expects the files to exist afterwards). A source that is
// there and can't be copied leaves no file, so it is tried again: MO2's old
// plugins left an empty one, which stood in for the game's settings for good
void copyIfMissing(const QString& sourceFolder, const QDir& directory,
                   const QString& sourceName, const QString& destinationName);

}  // namespace mo2r::bethesda
