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

#ifndef UTIL_H
#define UTIL_H

#include <filesystem>
#include <log.h>
#include <string>
#include <versioninfo.h>

#include <QStringList>

class Executable;
class QWidget;

namespace MOShared
{

/// Test if a file (or directory) by the specified name exists
bool FileExists(const std::string& filename);
bool FileExists(const std::wstring& filename);

bool FileExists(const std::wstring& searchPath, const std::wstring& filename);

std::string ToString(const std::wstring& source, bool utf8);
std::wstring ToWString(const std::string& source, bool utf8);

std::string& ToLowerInPlace(std::string& text);
std::string ToLowerCopy(const std::string& text);

std::wstring& ToLowerInPlace(std::wstring& text);
std::wstring ToLowerCopy(const std::wstring& text);
std::wstring ToLowerCopy(std::wstring_view text);

bool CaseInsensitiveEqual(const std::wstring& lhs, const std::wstring& rhs);

// the fixed version block and the "ProductVersion" string of a file's resources;
// both throw windows_error when the file has none
VS_FIXEDFILEINFO GetFileVersion(const std::wstring& fileName);
std::wstring GetFileVersionString(const std::wstring& fileName);

MOBase::VersionInfo createVersionInfo();
QString getUsvfsVersionString();

// where Replace keeps a mod's old version until the install has finished
inline constexpr char ReplacedModsFolder[] = ".mo2-replaced";

// where Merge extracts an archive before its files go into the installed mod
inline constexpr char MergingModsFolder[] = ".mo2-merging";

struct ShellRemoveResult
{
  int error    = 0;
  bool aborted = false;
  QStringList remaining;

  bool removed() const { return remaining.isEmpty(); }
};

// deletes files and folders through Windows and tells what is still there, as a
// skipped file reports success. With recycle, Windows asks first when something
// can't go to the Recycle Bin (no bin on that drive, too large for it) instead of
// deleting it for good without a word, as uibase's shellDelete() does.
ShellRemoveResult shellRemove(const QStringList& paths, bool recycle, QWidget* parent);

void SetThisThreadName(const QString& s);
inline FILETIME ToFILETIME(std::filesystem::file_time_type t)
{
  FILETIME ft;
  static_assert(sizeof(t) == sizeof(ft));

  std::memcpy(&ft, &t, sizeof(FILETIME));
  return ft;
}

}  // namespace MOShared

enum class Exit
{
  None    = 0x00,
  Normal  = 0x01,
  Restart = 0x02,
  Force   = 0x04
};

const int RestartExitCode  = INT_MAX;
const int ReselectExitCode = INT_MAX - 1;

using ExitFlags = QFlags<Exit>;
Q_DECLARE_OPERATORS_FOR_FLAGS(ExitFlags);

bool ExitModOrganizer(ExitFlags e = Exit::Normal);
bool ModOrganizerExiting();
bool ModOrganizerCanCloseNow();
void ResetExitFlag();

// When set, a restart starts this ModOrganizer.exe in a fresh process instead
// of the current one; used to hand off to a newly created isolated copy, which
// cannot start while this process holds the single-instance lock.
void SetRestartExecutable(const QString& path);
QString RestartExecutable();

// Replaces every translator installed through these functions with the ones
// for `language`: Qt, MO2 ("organizer") and the MO2 Revamped additions
// ("revamped"). The language is also published as the "mo2Language" property
// of the application object so Python plugins can follow it.
void InstallLanguageTranslators(const QString& language);

// Installs translations/<name>_<language>.qm for the current language, if any.
void InstallLanguageTranslator(const QString& name);

bool isNxmLink(const QString& link);

#endif  // UTIL_H
