#include "installationdecisions.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStorageInfo>
#include <QTemporaryFile>

#include <log.h>
#include <versioninfo.h>

#include <Windows.h>

#include <algorithm>

using namespace MOBase;

namespace
{
struct CaseInsensitive
{
  bool operator()(const QString& LHS, const QString& RHS) const
  {
    return QString::compare(LHS, RHS, Qt::CaseInsensitive) < 0;
  }
};

bool otherRepository(const QString& repository)
{
  const QString name = repository.trimmed();
  return !name.isEmpty() && name.compare("Nexus", Qt::CaseInsensitive) != 0;
}
}  // namespace

namespace InstallDecisions
{

DownloadMeta readDownloadMeta(const QString& metaName, int modID)
{
  DownloadMeta m;
  m.modID = modID;
  if (!QFile(metaName).exists()) {
    return m;
  }
  m.exists = true;
  QSettings metaFile(metaName, QSettings::IniFormat);
  m.gameName = metaFile.value("gameName", "").toString();
  m.modID    = metaFile.value("modID", 0).toInt();
  m.name     = metaFile.value("name", "").toString();
  m.modName  = metaFile.value("modName", "").toString();

  m.version       = metaFile.value("version", "").toString();
  m.newestVersion = metaFile.value("newestVersion", "").toString();
  if (metaFile.contains("repository")) {
    m.repository = metaFile.value("repository").toString();
  } else if (metaFile.value("modID", 0).toInt() > 0 &&
             metaFile.value("fileID", 0).toInt() > 0) {
    // Older MO2 download metadata did not always store the repository name.
    // A paired Nexus mod/file ID is enough to retain that legacy source.
    m.repository = "Nexus";
  }
  // Only Nexus category IDs belong to the instance's Nexus mapping. Older
  // downloads can omit the repository, but an explicit other source owns its IDs.
  if (!otherRepository(m.repository)) {
    m.category = std::max(0, metaFile.value("category", 0).toInt());
  }
  m.fileCategoryID = metaFile.value("fileCategory", 1).toInt();
  return m;
}

bool skipsCategory(int nexusCategory, unsigned int categoryIndex, bool mappingsInUse)
{
  return nexusCategory != 0 && categoryIndex == 0U && mappingsInUse;
}

QString guessVersion(const QString& version, const QString& fileName,
                     const QDateTime& lastModified,
                     const std::function<void(const QString&, QString&)>& parseVersion)
{
  QString result = version;
  // a file downloaded by hand has no meta file, but Nexus's name says the version
  if (result.isEmpty()) {
    parseVersion(fileName, result);
  }

  if (result.isEmpty()) {
    result = "d" + lastModified.toString("yyyy.M.d");
  }
  return result;
}

int chooseModID(int modID, int guessedModID, bool* mismatch)
{
  if (mismatch != nullptr) {
    *mismatch = false;
  }
  if ((modID == 0) && (guessedModID != -1)) {
    modID = guessedModID;
  } else if (modID != guessedModID) {
    if (mismatch != nullptr) {
      *mismatch = true;
    }
  }
  return modID;
}

QString currentFileName(const QString& absoluteFilePath, const QString& fileName,
                        bool inDownloadsFolder)
{
  return inDownloadsFolder ? fileName : absoluteFilePath;
}

// Only a fallback based on the archive timestamp may yield to an installed version.
QString versionForReinstall(const QString& ini, const QString& archive,
                            const QString& game, int modID, int fileID,
                            const QString& fallback)
{
  QSettings old(ini, QSettings::IniFormat);
  const auto installed = old.value("version").toString();
  const auto previous = old.value("installationFile").toString();
  const auto oldGame = old.value("gameName").toString();
  const int oldID = old.value("modid").toInt();
  if (installed.isEmpty() || !VersionInfo(installed).isValid() ||
      VersionInfo(installed).canonicalString() == QStringLiteral("0.0.0.0") ||
      (modID > 0 && oldID > 0 && modID != oldID) ||
      (!game.isEmpty() && !oldGame.isEmpty() &&
       game.compare(oldGame, Qt::CaseInsensitive) != 0)) {
    return fallback;
  }

  bool sameFile = false;
  bool knownFile = false;
  if (modID > 0 && fileID > 0 && oldID == modID) {
    const int count = old.beginReadArray("installedFiles");
    for (int i = 0; i < count; ++i) {
      old.setArrayIndex(i);
      if (old.value("modid").toInt() != modID) {
        continue;
      }
      const int id = old.value("fileid").toInt();
      knownFile |= id > 0;
      sameFile |= id == fileID;
    }
    old.endArray();
  }
  if (knownFile) {
    return sameFile ? installed : fallback;
  }
  const auto name = QFileInfo(archive).fileName();
  return !name.isEmpty() &&
                 name.compare(QFileInfo(previous).fileName(), Qt::CaseInsensitive) == 0
             ? installed : fallback;
}

void writeInstallMeta(const QString& metaIni, const MetaValues& v)
{
  QSettings settingsFile(metaIni, QSettings::IniFormat);

  // A reinstall or resumed merge may no longer have its download metadata.
  // Keep the mod category in that case, unless the source has changed.
  const int oldID       = settingsFile.value("modid").toInt();
  const QString oldGame = settingsFile.value("gameName").toString();
  const bool otherGame  = !oldGame.isEmpty() && !v.gameName.isEmpty() &&
                          oldGame.compare(v.gameName, Qt::CaseInsensitive) != 0;
  const bool otherSource = otherRepository(v.repository);
  if (v.nexusCategory > 0 && !otherSource) {
    settingsFile.setValue("nexusCategory", v.nexusCategory);
  } else if (otherSource || otherGame || (v.modID != 0 && v.modID != oldID)) {
    settingsFile.remove("nexusCategory");
  }

  // overwrite settings only if they are actually are available or haven't been set
  // before
  if ((v.gameName != "") || !settingsFile.contains("gameName")) {
    settingsFile.setValue("gameName", v.gameName);
  }
  if ((v.modID != 0) || !settingsFile.contains("modid")) {
    settingsFile.setValue("modid", v.modID);
  }
  if (!settingsFile.contains("version") ||
      (!v.version.isEmpty() &&
       (!v.merge || (VersionInfo(v.version) >=
                     VersionInfo(settingsFile.value("version").toString()))))) {
    settingsFile.setValue("version", v.version);
  }
  if (!v.newestVersion.isEmpty() || !settingsFile.contains("newestVersion")) {
    settingsFile.setValue("newestVersion", v.newestVersion);
  }
  // An install without a mapping writes exactly "0". If the mapping was
  // added later, fill that placeholder on reinstall. Preserve manual lists
  // and a deliberate clear ("-1,") from the mod information window (#51).
  const int mapped = otherSource ? 0 : v.categoryID;
  if (!settingsFile.contains("category") ||
      (mapped > 0 && settingsFile.value("category").toString() == "0")) {
    settingsFile.setValue("category", QString::number(mapped));
  }
  settingsFile.setValue("nexusFileStatus", v.fileCategoryID);
  settingsFile.setValue("installationFile", v.installationFile);
  settingsFile.setValue("repository", v.repository);

  if (!v.merge) {
    // this does not clear the list we have in memory but the mod is going to have to be
    // re-read anyway btw.: installedFiles were written with beginWriteArray but we can
    // still clear it with beginGroup. nice
    settingsFile.beginGroup("installedFiles");
    settingsFile.remove("");
    settingsFile.endGroup();
  }
}

bool saveMetaValues(const QString& path, const MetaValues& v)
{
  QSettings file(path, QSettings::IniFormat);
  file.setValue("gameName", v.gameName);
  file.setValue("modid", v.modID);
  file.setValue("version", v.version);
  file.setValue("newestVersion", v.newestVersion);
  file.setValue("category", v.categoryID);
  file.setValue("nexusCategory", v.nexusCategory);
  file.setValue("nexusFileStatus", v.fileCategoryID);
  file.setValue("installationFile", v.installationFile);
  file.setValue("repository", v.repository);
  file.setValue("merge", v.merge);
  file.sync();
  return file.status() == QSettings::NoError;
}

std::optional<MetaValues> loadMetaValues(const QString& path)
{
  if (!QFileInfo(path).isFile()) {
    return std::nullopt;
  }
  const QSettings file(path, QSettings::IniFormat);
  if (file.status() != QSettings::NoError || !file.contains("installationFile")) {
    return std::nullopt;
  }
  MetaValues v;
  v.gameName         = file.value("gameName").toString();
  v.modID            = file.value("modid").toInt();
  v.version          = file.value("version").toString();
  v.newestVersion    = file.value("newestVersion").toString();
  v.categoryID       = file.value("category").toInt();
  v.nexusCategory    = file.value("nexusCategory", 0).toInt();
  v.fileCategoryID   = file.value("nexusFileStatus", 1).toInt();
  v.installationFile = file.value("installationFile").toString();
  v.repository       = file.value("repository").toString();
  v.merge            = file.value("merge", true).toBool();
  return v;
}

std::optional<QString> existingInOtherCase(const QStringList& folders,
                                           const QString& guessed)
{
  for (const QString& entry : folders) {
    if (entry != guessed && entry.compare(guessed, Qt::CaseInsensitive) == 0) {
      return entry;
    }
  }
  return std::nullopt;
}

QString freeModName(const QString& name,
                    const std::function<bool(const QString&)>& exists)
{
  QString suggested = name;
  for (int n = 2; exists(suggested); ++n) {
    suggested = QStringLiteral("%1 (%2)").arg(name).arg(n);
  }
  return suggested;
}

QByteArray readFileBytes(const QString& path)
{
  QFile settingsFile(path);
  QByteArray originalSettings;
  if (settingsFile.open(QIODevice::ReadOnly)) {
    originalSettings = settingsFile.readAll();
    settingsFile.close();
  }
  return originalSettings;
}

bool restoreFileBytes(const QString& path, const QByteArray& bytes)
{
  QFile settingsFile(path);
  if (settingsFile.open(QIODevice::WriteOnly)) {
    settingsFile.write(bytes);
    settingsFile.close();
    return true;
  }
  log::error("failed to restore original settings: {}", path);
  return false;
}

bool makeFolderWithRetry(const QString& path, int pauseMs)
{
  if (!QDir().mkdir(path)) {
    // windows may keep the directory around for a moment, preventing its
    // re-creation
    Sleep(pauseMs);
    if (!QDir().mkdir(path)) {
      return false;
    }
  }
  return true;
}

bool copyCreatedFiles(const std::vector<std::pair<QString, QString>>& created,
                      const QString& extractDirectory)
{
  for (auto& p : created) {
    QString destPath = QDir::cleanPath(extractDirectory + QDir::separator() + p.first);
    log::debug("Moving {} to {}.", p.second, destPath);

    // We need to remove the path if it exists:
    if (QFile::exists(destPath)) {
      QFile::remove(destPath);
    }

    QDir dir = QFileInfo(destPath).absoluteDir();
    if (!dir.exists()) {
      dir.mkpath(".");
    }

    if (!QFile::copy(p.second, destPath)) {
      log::error("failed to copy {} to {}", p.second, destPath);
      return false;
    }
  }
  return true;
}

bool putBack(const QString& aside, const QString& target)
{
  // what the install left in its place
  QDir(target).removeRecursively();
  if (!QDir().rename(aside, target)) {
    log::error("failed to put back {} as {}", aside, target);
    return false;
  }
  return true;
}

bool removeFolder(const QString& folder)
{
  const bool removed = QDir(folder).removeRecursively();
  if (!removed) {
    log::error("failed to remove the unfinished install in {}", folder);
  }
  return removed;
}

void removeTempFiles(const std::set<QString>& files, const QString& tempPath)
{
  // directories we may want to remove. sorted from longest to shortest to ensure we
  // remove subdirectories first.
  auto longestFirst = [](const QString& LHS, const QString& RHS) -> bool {
    if (LHS.size() != RHS.size())
      return LHS.size() > RHS.size();
    else
      return LHS < RHS;
  };

  std::set<QString, std::function<bool(const QString&, const QString&)>>
      directoriesToRemove(longestFirst);

  // clean up temp files
  // TODO: this doesn't yet remove directories. Also, the files may be left there if
  // this point isn't reached
  // MO2 Revamped: never the temporary folder itself, which a file right in it put in
  // the list: left empty, %TEMP% was removed (mostly under Wine), and what saved
  // there afterwards failed (MO 2161)
  const QString tempRoot = QDir::cleanPath(QFileInfo(tempPath).absoluteFilePath());
  for (const QString& tempFile : files) {
    QFileInfo fileInfo(tempPath + "/" + tempFile);
    if (fileInfo.exists()) {
      if (!fileInfo.isReadable() || !fileInfo.isWritable()) {
        QFile::setPermissions(fileInfo.absoluteFilePath(),
                              QFile::ReadOther | QFile::WriteOther);
      }
      if (!QFile::remove(fileInfo.absoluteFilePath())) {
        log::warn("Unable to delete {}", fileInfo.absoluteFilePath());
      }
    }
    if (QDir::cleanPath(fileInfo.absolutePath()).compare(tempRoot, Qt::CaseInsensitive) != 0) {
      directoriesToRemove.insert(fileInfo.absolutePath());
    }
  }

  // try to delete each directory we had temporary files in. the call fails for
  // non-empty directories which is ok
  for (const QString& dir : directoriesToRemove) {
    QDir().rmdir(dir);
  }
}

QString unsupportedFileMessage(const QString& suffix)
{
  // MO2 Revamped: what the file is and where it can be installed; 2.5.2
  // said only 'File format "omod" not supported'
  if (suffix.compare(QLatin1String("omod"), Qt::CaseInsensitive) == 0) {
    return QCoreApplication::translate("InstallationManager", "This is an OMOD, a format only Oblivion's installer opens. Install it "
              "in an Oblivion instance.");
  }
  return QCoreApplication::translate("InstallationManager", "MO2 can't install .%1 files: they aren't an archive it can open.")
      .arg(suffix);
}

QString archiveErrorString(Archive::Error errorCode)
{
  switch (errorCode) {
  case Archive::Error::ERROR_NONE: {
    return QCoreApplication::translate("InstallationManager", "no error");
  } break;
  case Archive::Error::ERROR_LIBRARY_NOT_FOUND: {
    return QCoreApplication::translate("InstallationManager", "7z.dll not found");
  } break;
  case Archive::Error::ERROR_LIBRARY_INVALID: {
    return QCoreApplication::translate("InstallationManager", "7z.dll isn't valid");
  } break;
  case Archive::Error::ERROR_ARCHIVE_NOT_FOUND: {
    return QCoreApplication::translate("InstallationManager", "archive not found");
  } break;
  case Archive::Error::ERROR_FAILED_TO_OPEN_ARCHIVE: {
    return QCoreApplication::translate("InstallationManager", "failed to open archive");
  } break;
  case Archive::Error::ERROR_INVALID_ARCHIVE_FORMAT: {
    return QCoreApplication::translate("InstallationManager", "unsupported archive type");
  } break;
  case Archive::Error::ERROR_LIBRARY_ERROR: {
    return QCoreApplication::translate("InstallationManager", "internal library error");
  } break;
  case Archive::Error::ERROR_ARCHIVE_INVALID: {
    return QCoreApplication::translate("InstallationManager", "archive invalid");
  } break;
  case Archive::Error::ERROR_EXTRACT_CANCELLED: {
    return QCoreApplication::translate("InstallationManager", "cancelled");
  } break;
  case Archive::Error::ERROR_OUT_OF_MEMORY: {
    return QCoreApplication::translate("InstallationManager", "not enough memory");
  } break;
  default: {
    // this probably means the archiver.dll is newer than this
    return QCoreApplication::translate("InstallationManager", "unknown archive error");
  } break;
  }
}

QStringList supportedExtensions(const std::set<QString>& pluginExtensions)
{
  std::set<QString, CaseInsensitive> supportedExtensions(
      {"zip", "rar", "7z", "fomod", "001"});
  supportedExtensions.insert(pluginExtensions.begin(), pluginExtensions.end());
  return QStringList(supportedExtensions.begin(), supportedExtensions.end());
}

int extractionPercent(uint64_t current, uint64_t total)
{
  return static_cast<int>(std::min<uint64_t>(100, 100 * current / total));
}

bool diskFull(const QString& path, qint64 neededFree)
{
  const QStorageInfo storage(path);
  return storage.isValid() && storage.bytesAvailable() >= 0 &&
         storage.bytesAvailable() < neededFree;
}

ExtractVerdict extractVerdict(bool extracted, const QString& errorMessage,
                              bool passwordCancelled, bool passwordAsked,
                              Archive::Error lastError,
                              const std::function<bool()>& isDiskFull,
                              const std::function<QString()>& diskRoot)
{
  ExtractVerdict v;
  // Check the result; an error can come with a result that reports success
  if ((!extracted || !errorMessage.isEmpty()) && passwordCancelled) {
    v.kind = ExtractVerdict::Cancelled;
    return v;
  }
  const auto fullText = [&]() {
    return QCoreApplication::translate("InstallationManager",
                                       "Extraction failed: the disk is full. Free some "
                                       "space on %1 and install the mod again.")
        .arg(QDir::toNativeSeparators(diskRoot()));
  };
  if (!errorMessage.isEmpty()) {
    v.kind = ExtractVerdict::Error;
    // RAR4 and 7z report a wrong password as a damaged file
    if (passwordAsked && (errorMessage == QLatin1String("CRC error") ||
                          errorMessage == QLatin1String("Data error"))) {
      v.message = QCoreApplication::translate(
          "InstallationManager", "Wrong password, or the archive is damaged.");
      return v;
    }
    // a file or folder that couldn't be written, not a damaged archive
    if (errorMessage.startsWith(QLatin1String("cannot ")) && isDiskFull()) {
      v.message = fullText();
      return v;
    }
    v.message = QCoreApplication::translate("InstallationManager", "Extraction failed: %1")
                    .arg(errorMessage);
    return v;
  }
  if (!extracted) {
    if (lastError == Archive::Error::ERROR_EXTRACT_CANCELLED) {
      v.kind = ExtractVerdict::Cancelled;
    } else if (isDiskFull()) {
      v.kind    = ExtractVerdict::Error;
      v.message = fullText();
    } else {
      v.kind    = ExtractVerdict::Error;
      v.message = QCoreApplication::translate("InstallationManager", "Extraction failed: %1")
                      .arg(archiveErrorString(lastError));
    }
  }
  return v;
}

LongPaths longPaths(const QString& folder, int limit)
{
  LongPaths found;
  QDirIterator it(folder, QDir::Files | QDir::Hidden | QDir::System,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const QString path = it.next();
    if (path.size() >= limit) {
      if (found.count++ == 0) {
        found.first = QDir::toNativeSeparators(path);
      }
    }
  }
  return found;
}

bool windowsAllowsLongPaths()
{
  return QSettings(QStringLiteral("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\"
                                  "Control\\FileSystem"),
                   QSettings::NativeFormat)
             .value(QStringLiteral("LongPathsEnabled"), 0)
             .toInt() != 0;
}

bool winrarWorthTrying(bool passwordAsked, bool passwordRejected, Archive::Error lastError)
{
  // a wrong password also ends in "unsupported format"; WinRAR, which never
  // asks for one here, would fail too
  if (passwordAsked || passwordRejected) {
    return false;
  }
  // only when the archive is there but 7-Zip couldn't read it
  switch (lastError) {
  case Archive::Error::ERROR_FAILED_TO_OPEN_ARCHIVE:
  case Archive::Error::ERROR_INVALID_ARCHIVE_FORMAT:
  case Archive::Error::ERROR_ARCHIVE_INVALID:
  case Archive::Error::ERROR_LIBRARY_ERROR:
    return true;
  default:
    return false;
  }
}

TesterOutcome testerOutcome(IPluginInstaller::EInstallResult result,
                            const QString& archive, const QString& modName,
                            const QString& installerName)
{
  TesterOutcome o;
  o.result  = TesterEvents::Result::Ok;
  o.detail  = archive;
  switch (result) {
  case IPluginInstaller::RESULT_SUCCESS:
  case IPluginInstaller::RESULT_SUCCESSCANCEL:
    o.detail += " -> " + modName;
    break;
  case IPluginInstaller::RESULT_CANCELED:
    o.result = TesterEvents::Result::Info;
    o.detail += ": cancelled";
    break;
  case IPluginInstaller::RESULT_NOTATTEMPTED:
    o.result = TesterEvents::Result::Failed;
    o.detail += ": no installer could handle it";
    break;
  default:
    o.result = TesterEvents::Result::Failed;
    o.detail += ": failed";
    break;
  }
  if (!installerName.isEmpty()) {
    o.detail += " (" + installerName + ")";
  }
  return o;
}

bool openWithPasswordRetries(bool& asked, bool& cancelled, bool& rejected,
                             const std::function<bool()>& open,
                             const std::function<void()>& close)
{
  bool archiveOpen = open();
  // a wrong password keeps the archive from opening
  // a few tries: a damaged encrypted archive never opens, whatever is typed
  for (int tries = 1; !archiveOpen && asked && !cancelled && tries < 5; ++tries) {
    rejected = true;
    asked    = false;
    close();
    archiveOpen = open();
  }
  return archiveOpen;
}

InstallerStep installerStep(IPluginInstaller::EInstallResult sofar, bool manualInstaller)
{
  // try only manual installers if that was requested
  if (sofar == IPluginInstaller::RESULT_MANUALREQUESTED) {
    if (!manualInstaller) {
      return InstallerStep::Skip;
    }
  } else if (sofar != IPluginInstaller::RESULT_NOTATTEMPTED) {
    return InstallerStep::Stop;
  }
  return InstallerStep::Try;
}

AfterInstaller afterInstaller(IPluginInstaller::EInstallResult result)
{
  switch (result) {
  case IPluginInstaller::RESULT_FAILED:
    return AfterInstaller::Fail;
  case IPluginInstaller::RESULT_SUCCESS:
  case IPluginInstaller::RESULT_SUCCESSCANCEL:
    return AfterInstaller::Succeed;
  case IPluginInstaller::RESULT_NOTATTEMPTED:
  case IPluginInstaller::RESULT_MANUALREQUESTED:
    return AfterInstaller::Continue;
  default:
    return AfterInstaller::Return;
  }
}

QString mergeFailureText(bool undone, const QString& failed, const QString& slot)
{
  if (undone) {
    return QCoreApplication::translate("InstallationManager", "The files could not be added to the installed mod: \"%1\" "
              "could not be written. The mod is as it was before. Close any "
              "program using its files and install it again.")
        .arg(QDir::toNativeSeparators(failed));
  }
  return QCoreApplication::translate("InstallationManager", "The files could not be added to the installed mod: \"%1\" "
            "could not be written, and the mod could not be put back as it "
            "was. The files it had before, and the new ones that are not "
            "in it, are in this folder:\n%2")
      .arg(QDir::toNativeSeparators(failed), QDir::toNativeSeparators(slot));
}

}  // namespace InstallDecisions
