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

#ifndef SPAWN_H
#define SPAWN_H

#define WIN32_LEAN_AND_MEAN
#include "envmodule.h"
#include "importpatch.h"
#include <QDir>
#include <QFileInfo>
#include <functional>
#include <tchar.h>
#include <vector>
#include <windows.h>
#include <shellapi.h>

class Settings;

namespace spawn
{

/*
 * @param binary the binary to spawn
 * @param arguments arguments to pass to the binary
 * @param profileName name of the active profile
 * @param currentDirectory the directory to use as the working directory to run in
 * @param logLevel log level to be used by the hook library. Ignored if hooked is false
 * @param hooked if set, the binary is started with mo injected
 * @param stdout if not equal to INVALID_HANDLE_VALUE, this is used as stdout for the
 * process
 * @param stderr if not equal to INVALID_HANDLE_VALUE, this is used as stderr for the
 * process
 */
struct SpawnParameters
{
  QFileInfo binary;
  QString arguments;
  QDir currentDirectory;
  QString steamAppID;
  bool hooked   = false;
  HANDLE stdOut = INVALID_HANDLE_VALUE;
  HANDLE stdErr = INVALID_HANDLE_VALUE;

  // MO2 Revamped: DLLs of the mods' Root folders the program's import table
  // loads from the mod (rootlaunch.h); the process is patched before it runs.
  // If the patch fails, importPatchFailed() (the copy fallback) runs and the
  // program starts again unpatched
  std::vector<ImportPatch::Redirect> importRedirects;
  std::vector<ImportPatch::Preload> importPreloads;
  std::function<void()> importPatchFailed;
};

// MO2 Revamped: what the tests of spawn.cpp replace (empty in the program): where Steam's
// exe comes from (the registry otherwise), and the programs running now (the process
// list otherwise), so no test starts Steam or depends on whether it is running
struct TestHooks
{
  std::function<QString()> steamExe;
  std::function<std::vector<env::Process>()> runningProcesses;

  // the registry key Java's home is read from (the machine's JavaSoft key otherwise)
  QString javaKey;

  // the file dialog that asks for Java's exe when it isn't found
  std::function<QString(QWidget*)> selectJava;

  // starts helper.exe (ShellExecuteExW with the "runas" verb otherwise, which opens
  // the UAC prompt)
  std::function<BOOL(SHELLEXECUTEINFOW*)> shellExecute;
};

TestHooks& testHooks();

bool checkSteam(QWidget* parent, const SpawnParameters& sp, const QDir& gameDirectory,
                const QString& steamAppID, const Settings& settings);

bool checkBlacklist(QWidget* parent, const SpawnParameters& sp, Settings& settings);

/**
 * @brief spawn a binary with Mod Organizer injected
 * @param declined set to true when it didn't start because the user said no to
 *        restarting Mod Organizer as administrator
 * @return the process handle
 **/
HANDLE startBinary(QWidget* parent, const SpawnParameters& sp,
                   bool* declined = nullptr);

enum class FileExecutionTypes
{
  Executable = 1,
  Other
};

struct FileExecutionContext
{
  QFileInfo binary;
  QString arguments;
  FileExecutionTypes type;
};

QString findJavaInstallation(const QString& jarFile);

FileExecutionContext getFileExecutionContext(QWidget* parent, const QFileInfo& target);

FileExecutionTypes getFileExecutionType(const QFileInfo& target);

// MO2 Revamped: an argument quoted as CommandLineToArgvW() reads it, when it
// has spaces; one that already has quotes (the caller quoted it, or it's a
// whole command line) is left as it is
QString quoteArgument(const QString& argument);

// the arguments joined by spaces, each one through quoteArgument()
QString joinArguments(const QStringList& arguments);

}  // namespace spawn

// convenience functions to work with the external helper program, which is used
// to make changes on the system that require administrative rights, so that
// ModOrganizer itself can run without special privileges
//
namespace helper
{

/**
 * @brief sets the last modified time for all .bsa-files in the target directory well
 *into the past
 * @param moPath absolute path to the modOrganizer base directory
 * @param dataPath the path taht contains the .bsa-files, usually the data directory of
 *the game
 **/
bool backdateBSAs(QWidget* parent, const std::wstring& moPath,
                  const std::wstring& dataPath);

/**
 * @brief waits for the current process to exit and restarts it as an administrator
 * @param moPath absolute path to the modOrganizer base directory
 * @param moFile file name of modOrganizer
 * @param workingDir current working directory
 * @param parameters command line MO is started with again (its arguments,
 *already quoted)
 **/
bool adminLaunch(QWidget* parent, const std::wstring& moPath,
                 const std::wstring& moFile, const std::wstring& workingDir,
                 const std::wstring& parameters = {});

// MO2 Revamped: an argument quoted as CommandLineToArgvW() reads it back,
// quotes and backslashes included
std::wstring quoteForCommandLine(const std::wstring& argument);

}  // namespace helper

#endif  // SPAWN_H
