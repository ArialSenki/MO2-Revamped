#ifndef MODORGANIZER_INSTALLATIONDECISIONS_H
#define MODORGANIZER_INSTALLATIONDECISIONS_H

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>

#include <archive.h>
#include <iplugininstaller.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "testerevents.h"

// MO2 Revamped: the decisions of InstallationManager that need neither the archive
// handler, the installer plugins nor a window (what the download's .meta says, the
// version and mod id a file name gives, the mod's meta.ini, the temporary files, the
// texts of the failures), moved out of it unchanged so they can be tested on their own
namespace InstallDecisions
{

// what the .meta of a downloaded archive says about the install
struct DownloadMeta
{
  bool exists = false;
  QString gameName;
  int modID = 0;
  QString name;  // the "name" key as written (HTML)
  QString modName;
  QString version;
  QString newestVersion;
  int category = 0;
  QString repository;
  int fileCategoryID = 1;
};

// reads <archive>.meta; modID is what the caller passes, kept when there is no .meta
DownloadMeta readDownloadMeta(const QString& metaName, int modID);

// whether a Nexus category with no mapping leaves the mod without a category
// (a mapping table that is in use but has no entry for it)
bool skipsCategory(int nexusCategory, unsigned int categoryIndex, bool mappingsInUse);

// the version of an archive without one in its .meta: the one Nexus's file name says
// (parseVersion: NexusInterface::parseCurrentNexusFileName), else the date of the file
QString guessVersion(const QString& version, const QString& fileName,
                     const QDateTime& lastModified,
                     const std::function<void(const QString&, QString&)>& parseVersion);

// the mod id to go on with: the one passed in, unless there is none and the file's
// name gives one; mismatch is set when both exist and differ
int chooseModID(int modID, int guessedModID, bool* mismatch);

// the "installationFile" of the mod: the full path, or only the name for an
// archive inside the downloads folder
QString currentFileName(const QString& absoluteFilePath, const QString& fileName,
                        bool inDownloadsFolder);

// Only a fallback based on the archive timestamp may yield to an installed version.
QString versionForReinstall(const QString& ini, const QString& archive,
                            const QString& game, int modID, int fileID,
                            const QString& fallback);

struct MetaValues
{
  QString gameName;
  int modID = 0;
  QString version;
  QString newestVersion;
  int categoryID     = 0;  // user's local category
  int nexusCategory  = 0;  // Nexus mod category, even if not yet mapped
  int fileCategoryID = 1;  // file status (main, optional, etc.)
  QString installationFile;
  QString repository;
  bool merge = false;
};

// writes the install's keys into the mod's meta.ini, keeping what was set by hand
void writeInstallMeta(const QString& metaIni, const MetaValues& values);

// an install's values kept beside a merge that may be finished at a later start, and
// read back then (nullopt when there is no such file)
bool saveMetaValues(const QString& path, const MetaValues& values);
std::optional<MetaValues> loadMetaValues(const QString& path);

// the existing folder that names the mod in another case, when the guess differs
// from it only in case
std::optional<QString> existingInOtherCase(const QStringList& folders,
                                           const QString& guessed);

// "<name> (2)", "<name> (3)"... the first that is not an installed mod
QString freeModName(const QString& name,
                    const std::function<bool(const QString&)>& exists);

// a mod's meta.ini bytes before a Replace sets it aside, and back after
QByteArray readFileBytes(const QString& path);
bool restoreFileBytes(const QString& path, const QByteArray& bytes);

// creates a folder; windows may keep a just-removed one around for a moment, so a
// second try follows after a pause
bool makeFolderWithRetry(const QString& path, int pauseMs);

// copies the files an installer created (path in the mod, temporary file) into the
// extracted folder; false when one can't be copied
bool copyCreatedFiles(const std::vector<std::pair<QString, QString>>& created,
                      const QString& extractDirectory);

// puts the set-aside version of a mod back in its place (dropping what the install
// left there); false when it can't be moved back
bool putBack(const QString& aside, const QString& target);

// removes the folder a failed install created; false when it can't be removed
bool removeFolder(const QString& folder);

// deletes the temporary files an extraction made and the folders left empty
// (longest path first); a file that can't be deleted is logged
void removeTempFiles(const std::set<QString>& files, const QString& tempPath);

// the failure shown for a file that is no archive
QString unsupportedFileMessage(const QString& suffix);

// archive handler errors, in words
QString archiveErrorString(Archive::Error code);

// the extensions the installer can open: the base ones and those of the plugins
QStringList supportedExtensions(const std::set<QString>& pluginExtensions);

// how far an extraction is, 0-100, by what the archive says (total > 0)
int extractionPercent(uint64_t current, uint64_t total);

// whether the disk of path has less than neededFree bytes left (an invalid path: no)
bool diskFull(const QString& path, qint64 neededFree = 64LL * 1024 * 1024);

struct ExtractVerdict
{
  enum Kind
  {
    Ok,
    Cancelled,  // nothing to tell
    Error       // message says what went wrong
  };
  Kind kind = Ok;
  QString message;
};

// what an extraction came to: its result, the error message of its callback, the
// archive handler's last error and, only when needed, whether the disk is full and
// whose it is
ExtractVerdict extractVerdict(bool extracted, const QString& errorMessage,
                              bool passwordCancelled, bool passwordAsked,
                              Archive::Error lastError,
                              const std::function<bool()>& isDiskFull,
                              const std::function<QString()>& diskRoot);

// whether a file 7-Zip couldn't open is worth trying with WinRAR, by what went wrong
bool winrarWorthTrying(bool passwordAsked, bool passwordRejected,
                       Archive::Error lastError);

// the Tester mode line of one install
struct TesterOutcome
{
  TesterEvents::Result result = TesterEvents::Result::Ok;
  QString detail;
};
TesterOutcome testerOutcome(MOBase::IPluginInstaller::EInstallResult result,
                            const QString& archive, const QString& modName,
                            const QString& installerName);

// opens an archive, asking for the password again a few times when a wrong one keeps
// it closed (a damaged encrypted archive never opens, whatever is typed); open() sets
// asked when it asked, close() closes the failed try
bool openWithPasswordRetries(bool& asked, bool& cancelled, bool& rejected,
                             const std::function<bool()>& open,
                             const std::function<void()>& close);

enum class InstallerStep
{
  Skip,  // not for this round
  Stop,  // an installer has handled it
  Try
};

// whether the next installer is tried, by the result so far: after a request for the
// manual installers only those are, and once one handled it none is
InstallerStep installerStep(MOBase::IPluginInstaller::EInstallResult sofar,
                            bool manualInstaller);

enum class AfterInstaller
{
  Fail,      // the install failed: said, and returned
  Succeed,   // done
  Continue,  // the next installer
  Return     // any other result, as it is
};

AfterInstaller afterInstaller(MOBase::IPluginInstaller::EInstallResult result);

// MO2 Revamped: the files of a mod whose whole path Windows refuses to the programs that
// don't ask for long ones, unless LongPathsEnabled is on (off in a new Windows)
constexpr int LongPathLimit = 260;
struct LongPaths
{
  int count = 0;
  QString first;
};
LongPaths longPaths(const QString& folder, int limit = LongPathLimit);
bool windowsAllowsLongPaths();

// what a merge into an installed mod that failed tells the user
QString mergeFailureText(bool undone, const QString& failed, const QString& slot);

}  // namespace InstallDecisions

#endif  // MODORGANIZER_INSTALLATIONDECISIONS_H
