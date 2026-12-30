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

#include "../../revamped/safeinput.h"
#include "../../upstream/modorganizer_super/installer_fomod_csharp/src/fomodlimits.h"
#include <tuple>

#include "installationmanager.h"
#include "archivebudget.h"
#include "installationdecisions.h"
#include "installslots.h"
#include "mergestaging.h"

#include "filesystemutilities.h"
#include "iplugininstallercustom.h"
#include "iplugininstallersimple.h"
#include "shared/util.h"
#include "report.h"
#include <scopeguard.h>
#include <utility.h>

#include <QEvent>
#include <QDialog>
#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFontMetrics>
#include <QInputDialog>
#include <QLibrary>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QStorageInfo>
#include <QTextDocument>
#include <QTimer>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <Shellapi.h>

#include <boost/assign.hpp>
#include <algorithm>
#include <atomic>
#include <functional>
#include <optional>
#include <boost/scoped_ptr.hpp>

#include "archivefiletree.h"
#include "texteditor.h"
#include "winrarfallback.h"
#include "testerevents.h"
#include <QElapsedTimer>
#include <scriptextender.h>
#include <QUuid>

using namespace MOBase;
using namespace MOShared;

namespace
{
// MO2 Revamped: the backup kept when a mod is installed over another. uibase's
// copyDir() went on past a file it couldn't copy (open in another program, a
// full disk, a path too long) and left out hidden files, so the backup could be
// short of files without a word. Here every folder and file is checked and the
// first that fails stops the copy: `failed` names it and `reason` says why.
// `destination` exists already; links to folders are left out as copyDir() did
// (they could make it endless)
bool copyBackupTree(const QString& source, const QString& destination,
                    QString& failed, QString& reason)
{
  const QDir sourceDir(source);
  if (!sourceDir.isReadable()) {
    failed = source;
    reason = QObject::tr("the folder can't be read");
    return false;
  }
  const auto hidden = QDir::Hidden | QDir::System;
  for (const QString& name : sourceDir.entryList(QDir::Files | hidden)) {
    QFile file(source + "/" + name);
    if (!file.copy(destination + "/" + name)) {
      failed = file.fileName();
      reason = file.errorString();
      return false;
    }
  }
  for (const QString& name : sourceDir.entryList(
           QDir::AllDirs | QDir::NoDotAndDotDot | QDir::NoSymLinks | hidden)) {
    const QString target = destination + "/" + name;
    if (!QDir().mkdir(target)) {
      failed = target;
      reason = QObject::tr("the folder can't be created");
      return false;
    }
    if (!copyBackupTree(source + "/" + name, target, failed, reason)) {
      return false;
    }
  }
  return true;
}

// removes a backup copyBackupTree() left half made. It holds only the folders
// and files that copy made, but a link is still never followed: only the link
// itself goes
bool removeBackupTree(const QString& path)
{
  const QFileInfo info(path);
  if (info.isSymLink() || info.isJunction()) {
    // cov-exclude: copyBackupTree() makes no links
    return QFile::remove(path) || QDir().rmdir(path);
  }
  if (!info.isDir()) {
    // a copied read-only file stays read-only
    QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::WriteOwner |
                                    QFileDevice::WriteUser);
    return QFile::remove(path);
  }
  bool removed = true;
  for (const QString& name :
       QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden |
                            QDir::System)) {
    removed = removeBackupTree(path + "/" + name) && removed;
  }
  return QDir().rmdir(path) && removed;
}
}  // namespace

InstallationResult::InstallationResult(IPluginInstaller::EInstallResult result)
    : m_result(result), m_name(), m_iniTweaks(false), m_backup(false), m_merged(false),
      m_replaced(false)
{}

InstallationManager::InstallationManager(IInstallHost* host)
    : m_Host(host), m_ParentWidget(nullptr), m_IsRunning(false)
{
  m_ArchiveHandler = m_Host->createArchive();
  if (!m_ArchiveHandler->isValid()) {
    throw MyException(getErrorString(m_ArchiveHandler->getLastError()));
  }
  m_ArchiveHandler->setLogCallback([](auto level, auto const& message) {
    using LogLevel = Archive::LogLevel;
    switch (level) {
    case LogLevel::Debug:
      log::debug("{}", message);
      break;
    case LogLevel::Info:
      log::info("{}", message);
      break;
    case LogLevel::Warning:
      log::warn("{}", message);
      break;
    case LogLevel::Error:
      log::error("{}", message);
      break;
    }
  });

  // Connect the query password slot - This is the only way I found to be able to query
  // user from a separate thread. We use a BlockingQueuedConnection so that calling
  // passwordRequested() will block until the end of the slot.
  connect(this, &InstallationManager::passwordRequested, this,
          &InstallationManager::queryPassword, Qt::BlockingQueuedConnection);
}

InstallationManager::~InstallationManager() {}

bool InstallationManager::cancelExtraction()
{
  const bool extracting = m_Extracting;
  if (m_ArchiveHandler) {
    m_ArchiveHandler->cancel();
  }
  return extracting;
}

void InstallationManager::setParentWidget(QWidget* widget)
{
  m_ParentWidget = widget;
}

void InstallationManager::queryPassword()
{
  const auto typed =
      m_Host->askText(m_ParentWidget, tr("Password required"),
                      m_PasswordRejected
                          ? tr("That password did not open the archive. Try again.")
                          : tr("This archive is protected with a password."),
                      tr("Password"), {}, true, {});
  m_PasswordCancelled = !typed.has_value();
  m_Password          = typed.value_or(QString());
}

bool InstallationManager::askThroughSilentWait()
{
  std::unique_lock lock(m_SilentMutex);
  if (!m_SilentWaiting) {
    return false;
  }
  m_SilentAsking = true;
  m_SilentWake.notify_all();
  m_SilentWake.wait(lock, [this] {
    return !m_SilentAsking;
  });
  return true;
}

bool InstallationManager::extractFiles(QString extractPath, QString title,
                                       bool showFilenames, bool silent)
{
  TimeThis tt("InstallationManager::extractFiles");

  // QStorageInfo on Windows reports -1 until the destination exists.
  // Ask the nearest existing parent on the same volume before any write.
  QDir probe(extractPath);
  while (!probe.exists()) {
    const auto parent = QFileInfo(probe.absolutePath()).absolutePath();
    if (parent == probe.absolutePath()) break;
    probe.setPath(parent);
  }
  QStorageInfo volume(probe.absolutePath());
  Revamped::ExtractionBudget budget(volume.bytesAvailable(), m_ArchiveBytes);
  const auto ceiling = budget.remaining;
  const auto spaceError = tr("Not enough free space or extraction limit exceeded "
                             "(128 GiB, with 512 MiB left free).");
  for (auto* entry : m_ArchiveHandler->getFileList()) {
    if (!budget.admit(entry->getSize(), entry->getOutputFilePaths().size()))
      throw MyException(spaceError);
  }
  std::atomic_bool outOfSpace{false};
  quint64 nextCheck = 0;
  auto checkSpace = [&](Archive::ProgressType type, quint64 current, quint64) {
    if (type != Archive::ProgressType::EXTRACTION) return;
    if (current >= nextCheck) {
      volume.refresh();
      nextCheck = current + (8ULL << 20);
    }
    if (current > ceiling ||
        volume.bytesAvailable() < qint64(Revamped::ExtractionBudget::reserve)) {
      outOfSpace = true;
      m_ArchiveHandler->cancel();
    }
  };

  // Callback for errors:
  QString errorMessage;
  auto errorCallback = [&errorMessage, this](std::wstring const& message) {
    m_ArchiveHandler->cancel();
    errorMessage = QString::fromStdWString(message);
  };

  // The future that will hold the result:
  QFuture<bool> future;

  if (silent) {
    // MO2 Revamped: waiting in the program's thread, the password questions of the
    // extraction are answered here (a queued one would never run)
    const bool programThread = QThread::currentThread() == QApplication::instance()->thread();
    bool finished            = false;
    if (programThread) {
      std::lock_guard lock(m_SilentMutex);
      m_SilentWaiting = true;
      m_SilentAsking  = false;
    }
    // a pool of their own: in a busy global pool the extraction would wait in the queue,
    // where only waitForFinished() could have run it
    static QThreadPool silentPool;
    future = QtConcurrent::run(&silentPool, [&]() -> bool {
      struct Done
      {
        InstallationManager* self;
        bool programThread;
        bool& finished;
        ~Done()
        {
          if (programThread) {
            std::lock_guard lock(self->m_SilentMutex);
            finished = true;
            self->m_SilentWake.notify_all();
          }
        }
      } done{this, programThread, finished};
      m_Extracting       = true;
      const auto ended = qScopeGuard([this] { m_Extracting = false; });
      return m_ArchiveHandler->extract(extractPath.toStdWString(), checkSpace, nullptr,
                                       errorCallback);
    });
    if (programThread) {
      std::unique_lock lock(m_SilentMutex);
      for (;;) {
        m_SilentWake.wait(lock, [&] {
          return finished || m_SilentAsking;
        });
        if (!m_SilentAsking) {
          break;
        }
        lock.unlock();
        try {
          queryPassword();
        } catch (const std::exception& e) {
          log::error("the password question failed: {}", e.what());
          m_PasswordCancelled = true;
          m_Password          = QString();
        }
        lock.lock();
        m_SilentAsking = false;
        m_SilentWake.notify_all();
      }
      m_SilentWaiting = false;
    }
    future.waitForFinished();
  } else {
    // MO2 Revamped: a collection's installs show their progress in the
    // collection's window. A progress window per mod, app-modal and owned by
    // the main window, blocked the collection's own buttons, flashed the
    // taskbar for each of hundreds of mods and, as it closed, brought the main
    // window over the collection's
    const bool ownWindow = !qApp->property("mo2r.collectionInstall").toBool();
    QProgressDialog* installationProgress = ownWindow ? new QProgressDialog(m_ParentWidget)
                                                      : nullptr;
    ON_BLOCK_EXIT([=]() {
      if (installationProgress != nullptr) {
        installationProgress->cancel();
        installationProgress->hide();
        installationProgress->deleteLater();
      }
    });
    // Note: Using a loop with a progressUpdate() that only wake-up the loop. The
    // event-loop will be used in a loop and not via exec() because connecting to
    // QProgressDialog::setValue and using .exec() creates huge recursion that leads to
    // stack-overflow. See https://bugreports.qt.io/browse/QTBUG-10561
    QEventLoop loop;

    if (ownWindow) {
      installationProgress->setWindowFlags(installationProgress->windowFlags() &
                                           (~Qt::WindowContextHelpButtonHint));
      installationProgress->setWindowTitle(title.isEmpty() ? tr("Installing") : title);
      installationProgress->setWindowModality(Qt::WindowModal);
      // the width stays when the file names change
      installationProgress->setFixedWidth(600);

      // Turn off auto-reset otherwize the progress dialog is reset before the end. This
      // is kind of annoying because updateProgress consider percentage of progression
      // through the archive (pack), while we are waiting for extracting archive entries,
      // so the percentage of in updateProgress is not really related to the percentage of
      // files extracted...
      installationProgress->setAutoReset(false);

      // Cancelling progress only cancel the extraction, we do not force exiting the
      // event-loop:
      connect(installationProgress, &QProgressDialog::canceled, [this]() {
        m_ArchiveHandler->cancel();
      });
    }

    // MO2 Revamped: the extraction only notes where it is, and the dialog shows
    // it a few times a second. Waking the interface for each written block and
    // each file (thousands in a texture pack) slowed the extraction down
    std::mutex mutex;
    std::atomic<int> currentProgress = 0;
    QString currentFileName;
    QTimer tick;
    tick.setInterval(100);
    connect(&tick, &QTimer::timeout, &loop, &QEventLoop::wakeUp);
    tick.start();

    // The callbacks:
    auto progressCallback = [&currentProgress, &checkSpace](auto progressType, uint64_t current,
                                               uint64_t total) {
      checkSpace(progressType, current, total);
      // an archive that doesn't give its files' sizes has no total
      if (progressType == Archive::ProgressType::EXTRACTION && total > 0) {
        currentProgress = InstallDecisions::extractionPercent(current, total);
      }
    };
    Archive::FileChangeCallback fileChangeCallback =
        [&currentFileName, &mutex](auto changeType, std::wstring const& file) {
          if (changeType == Archive::FileChangeType::EXTRACTION_START) {
            std::scoped_lock guard(mutex);
            currentFileName = QString::fromStdWString(file);
          }
        };

    // unpack only the files we need for the installer
    QFutureWatcher<bool> futureWatcher;
    connect(&futureWatcher, &QFutureWatcher<bool>::finished, &loop, &QEventLoop::wakeUp,
            Qt::QueuedConnection);
    futureWatcher.setFuture(QtConcurrent::run([&]() -> bool {
      m_Extracting       = true;
      const auto ended = qScopeGuard([this] { m_Extracting = false; });
      return m_ArchiveHandler->extract(extractPath.toStdWString(), progressCallback,
                                       showFilenames ? fileChangeCallback : nullptr,
                                       errorCallback);
    }));

    if (installationProgress != nullptr) {
      installationProgress->setModal(true);
      installationProgress->show();
    }

    int shown = -1;
    if (installationProgress == nullptr) {
      emit extractionProgress(0);
    }
    while (!futureWatcher.isFinished()) {
      loop.processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents);
      const int progress = currentProgress;
      if (installationProgress == nullptr) {
        if (progress != shown) {
          shown = progress;
          emit extractionProgress(progress);
        }
        continue;
      }
      if (progress != installationProgress->value()) {
        installationProgress->setValue(progress);
      }
      QString fileName;
      {
        std::scoped_lock guard(mutex);
        fileName = currentFileName;
      }
      // Keep the filename visible when a path exceeds the fixed dialog width.
      QString display = fileName;
      if (auto* label = installationProgress->findChild<QLabel*>(Qt::FindDirectChildrenOnly)) {
        if (label->toolTip() != fileName) {
          label->setToolTip(fileName);
          label->setAccessibleName(fileName);
        }
        const int room = label->contentsRect().width() - 2 * label->margin() - 2;
        if (room > 0) {
          display = label->fontMetrics().elidedText(fileName, Qt::ElideLeft, room);
        }
      }
      if (display != installationProgress->labelText()) {
        installationProgress->setLabelText(display);
      }
    }
    tick.stop();

    if (installationProgress != nullptr) {
      installationProgress->hide();
    } else {
      emit extractionProgress(100);
    }

    future = futureWatcher.future();
  }

  if (outOfSpace) throw MyException(spaceError);
  const auto verdict = InstallDecisions::extractVerdict(
      future.result(), errorMessage, m_PasswordCancelled, m_PasswordAsked,
      m_ArchiveHandler->getLastError(),
      [&extractPath]() {
        // MO2 Revamped: a disk that filled up while extracting showed as a number
        // or a file that couldn't be written; the user can act on this
        return InstallDecisions::diskFull(extractPath);
      },
      [&extractPath]() {
        return QStorageInfo(extractPath).rootPath();
      });
  if (verdict.kind == InstallDecisions::ExtractVerdict::Cancelled) {
    return false;
  }
  if (verdict.kind == InstallDecisions::ExtractVerdict::Error) {
    throw MyException(verdict.message);
  }

  return true;
}

QString InstallationManager::extractFile(std::shared_ptr<const FileTreeEntry> entry,
                                         bool silent)
{
  QStringList result = this->extractFiles({entry}, silent);
  return result.isEmpty() ? QString() : result[0];
}

QStringList InstallationManager::extractFiles(
    std::vector<std::shared_ptr<const FileTreeEntry>> const& entries, bool silent)
{
  // Remove the directory since mapToArchive would add them:
  std::vector<std::shared_ptr<const FileTreeEntry>> files;
  std::copy_if(entries.begin(), entries.end(), std::back_inserter(files),
               [](auto const& entry) {
                 return entry->isFile();
               });

  const QString root = wizardDirectory();
  if (root.isEmpty()) return {};

  QStringList result;
  for (const auto& entry : files) {
    const auto path = entry->pathFrom(m_LoggerRoot);
    if (path.isEmpty() || !Revamped::archivePath(path)) return {};
    result.append(QDir(root).filePath(path));
  }
  // The archive normally clears its output paths during extraction. A rejected
  // preview never reaches that point. Do not carry its selection into a later
  // request or into the final installation.
  const auto clearSelection = qScopeGuard([this] {
    for (auto* entry : m_ArchiveHandler->getFileList()) {
      if (!entry->getOutputFilePaths().empty())
        entry->clearOutputFilePaths();
    }
  });
  ArchiveFileTree::mapToArchive(*m_ArchiveHandler, files, m_LoggerRoot);
  // Apply the wizard limits to the actual selected outputs. Normal mod assets
  // installed by the full extraction pass retain their own storage budget.
  FomodLimits::Batch inputs;
  for (const auto* entry : m_ArchiveHandler->getFileList()) {
    for (const auto& output : entry->getOutputFilePaths()) {
      if (!inputs.admit(QString::fromStdWString(output), entry->getSize()))
        throw MyException(tr("The installer metadata or preview exceeds the allowed size."));
    }
  }
  if (!extractFiles(root, tr("Extracting files"), false, silent)) return {};

  return result;
}

QString InstallationManager::wizardDirectory()
{
  if (!m_WizardDirectory)
    m_WizardDirectory = std::make_unique<QTemporaryDir>(
        QDir::temp().filePath(QStringLiteral("mo2-wizard-XXXXXX")));
  return m_WizardDirectory->isValid() ? m_WizardDirectory->path() : QString();
}

QString
InstallationManager::createFile(std::shared_ptr<const MOBase::FileTreeEntry> entry)
{
  const auto root = wizardDirectory();
  if (root.isEmpty()) return {};
  QTemporaryFile tempFile(QDir(root).filePath(QStringLiteral("mo2-install-XXXXXX")));

  // Turn-off autoRemove otherwise the file is deleted when destructor is called:
  tempFile.setAutoRemove(false);

  // Open/Close the file so that installer can use it properly:
  if (!tempFile.open()) {
    return QString();
  }
  tempFile.close();

  // fileName() returns the full path since we provide a full path in the constructor:
  const QString absPath = tempFile.fileName();

  m_CreatedFiles[entry] = absPath;

  // Returns the path with native separators:
  return QDir::toNativeSeparators(absPath);
}

void InstallationManager::cleanCreatedFiles(
    std::shared_ptr<const MOBase::IFileTree> fileTree)
{
  // We simply have to check if all the entries have fileTree as a parent:
  for (auto it = std::begin(m_CreatedFiles); it != std::end(m_CreatedFiles);) {

    // Find the parent - Could this be in FileTreeEntry?
    bool found = false;
    {
      auto parent = it->first->parent();
      while (parent && !found) {
        if (parent == fileTree) {
          found = true;
        } else {
          parent = parent->parent();
        }
      }
    }

    // If the parent was not found, we remove the entry, otherwize we move to the next
    // one:
    if (!found) {
      it = m_CreatedFiles.erase(it);
    } else {
      ++it;
    }
  }
}

IPluginInstaller::EInstallResult
InstallationManager::installArchive(GuessedValue<QString>& modName,
                                    const QString& archiveName, int modId)
{
  // in earlier versions the modName was copied here and the copy passed to install. I
  // don't know why I did this and it causes a problem if this is called by the bundle
  // installer and the bundled installer adds additional names that then end up being
  // used, because the caller will then not have the right name.
  return install(archiveName, modName, modId).result();
}

QString InstallationManager::generateBackupName(const QString& directoryName) const
{
  return InstallSlots::backupName(directoryName);
}

void InstallationManager::setApprovedReplacements(const QStringList& folders)
{
  m_ApprovedReplacements.clear();
  for (const QString& f : folders) {
    m_ApprovedReplacements.insert(f.toLower());
  }
}

InstallationResult InstallationManager::testOverwrite(GuessedValue<QString>& modName)
{
  // a Replace nobody finished: its folder stays for the question at the next start,
  // and nothing below may act on it
  if (!m_ReplacedFolder.isEmpty()) {
    log::error("a replaced mod was left unfinished: {}", m_ReplacedFolder);
    m_ReplacedFolder.clear();
  }
  m_ReplacedRestored = false;
  m_NewModRemoved    = false;
  m_MergeUntouched   = false;
  m_NewModFolder.clear();

  // the installed mod as its folder is named: a guess that differs only in
  // case would rename the folder on Replace, or when a cancel puts it back, and
  // the mod list would take it for another mod, disabled and at the end
  const QString guessed = modName;
  if (const auto entry = InstallDecisions::existingInOtherCase(
          QDir(m_ModsDirectory)
              .entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden),
          guessed)) {
    modName.update(*entry, GUESS_USER);
  }

  QString targetDirectory =
      QDir::fromNativeSeparators(m_ModsDirectory + "\\" + modName);

  // this is only returned on success
  InstallationResult result{IPluginInstaller::RESULT_SUCCESS};

  while (QDir(targetDirectory).exists()) {
    const bool backup = m_Host->keepBackupOnInstall();

    // MO2 Revamped: a collection asks once for all its mods (see
    // setApprovedReplacements()); Replace then goes on without the dialog, for
    // those folders only
    bool accepted                       = false;
    IInstallHost::OverwriteAction action = IInstallHost::OverwriteAction::None;
    bool chosenBackup                   = false;
    if (m_ApprovedReplacements.contains(QFileInfo(targetDirectory).fileName().toLower())) {
      accepted = true;
      action   = IInstallHost::OverwriteAction::Replace;
    } else {
      const auto answer = m_Host->askOverwrite(
          m_ParentWidget, QFileInfo(targetDirectory).fileName(), backup);
      accepted = answer.has_value();
      if (accepted) {
        action       = answer->action;
        chosenBackup = answer->backup;
        m_Host->setKeepBackupOnInstall(chosenBackup);
      }
    }

    if (accepted) {

      // a new mod beside the installed one changes nothing there
      const bool keepBackup = chosenBackup &&
                              action != IInstallHost::OverwriteAction::Rename;
      if (keepBackup) {
        QString backupDirectory = generateBackupName(targetDirectory);
        // MO2 Revamped: a backup short of a file cancels the install (nothing
        // was changed yet); only the folder made just now is removed, and the
        // user is told which file it was
        QString failed, reason;
        if (!QDir().mkdir(backupDirectory)) {
          // made by nobody here, so nothing is removed
          reportError(tr("Failed to create backup: the folder \"%1\" could not be "
                         "created. The installation was cancelled; the installed "
                         "mod is unchanged.")
                          .arg(QDir::toNativeSeparators(backupDirectory)));
          return {IPluginInstaller::RESULT_CANCELED};
        }
        if (!copyBackupTree(targetDirectory, backupDirectory, failed, reason)) {
          QString message =
              tr("Failed to create backup: \"%1\" could not be copied (%2). The "
                 "installation was cancelled; the installed mod is unchanged.")
                  .arg(QDir::toNativeSeparators(failed), reason);
          if (!removeBackupTree(backupDirectory)) {
            message += "\n\n" + tr("The incomplete backup could not be removed: %1")
                                    .arg(QDir::toNativeSeparators(backupDirectory));
          }
          reportError(message);
          return {IPluginInstaller::RESULT_CANCELED};
        }
      }

      result.m_merged   = action == IInstallHost::OverwriteAction::Merge;
      result.m_replaced = action == IInstallHost::OverwriteAction::Replace;
      result.m_backup   = keepBackup;

      if (action == IInstallHost::OverwriteAction::Rename) {
        // a free name to start from: "<name> (2)", "<name> (3)"...
        const QDir mods(m_ModsDirectory);
        const QString suggested = InstallDecisions::freeModName(
            modName, [&mods](const QString& n) {
              return mods.exists(n);
            });
        const auto answer = m_Host->askText(
            m_ParentWidget, tr("Install as a new mod"),
            tr("The installed mod stays as it is; this one is added beside it with "
               "another name."),
            tr("Name"), suggested, false, [&mods](const QString& typed) {
              return mods.exists(typed) ? tr("A mod with this name is already installed.")
                                        : QString();
            });
        const QString name = answer.value_or(QString());
        if (answer && !name.isEmpty()) {
          modName.update(name, GUESS_USER);
          if (!ensureValidModName(modName)) {
            // cov-exclude: the name was just given and is not empty (a filter that rejects it keeps the old one)
            return {IPluginInstaller::RESULT_FAILED};
          }
          targetDirectory = QDir::fromNativeSeparators(m_ModsDirectory) + "/" + modName;
        }
      } else if (action == IInstallHost::OverwriteAction::Replace) {
        // save original settings like categories. Because it makes sense
        QString metaFilename = targetDirectory + "/meta.ini";
        const QByteArray originalSettings = InstallDecisions::readFileBytes(metaFilename);

        // the old files wait beside the new ones until the install has worked, so a
        // cancelled or failed install loses nothing
        const QString asideDirectory = setAsideMod(targetDirectory);
        if (asideDirectory.isEmpty()) {
          reportError(tr("The installed mod could not be replaced. Close any program "
                         "using its files and try again."));
          return {IPluginInstaller::RESULT_CANCELED};
        }
        m_ReplacedFolder = asideDirectory;
        m_ReplacedTarget = targetDirectory;
        m_ReplacedInstallFile.reset();
        m_ReplacedInstallFile = m_Host->installationFileOf(modName);
        if (!InstallDecisions::makeFolderWithRetry(targetDirectory, 100)) {
          reportError(tr("The folder for the new version could not be created."));
          restoreReplacedMod();
          return {IPluginInstaller::RESULT_CANCELED};
        }
        // restore the saved settings
        InstallDecisions::restoreFileBytes(metaFilename, originalSettings);
        return result;
      } else if (action == IInstallHost::OverwriteAction::Merge) {
        return result;
      } else /* if (action == IInstallHost::OverwriteAction::None) */
      {
        return {IPluginInstaller::RESULT_CANCELED};
      }
    } else {
      return {IPluginInstaller::RESULT_CANCELED};
    }
  }

  if (!QDir(targetDirectory).exists()) {
    m_NewModFolder = targetDirectory;
  }
  QDir().mkdir(targetDirectory);

  return result;
}

namespace
{
using InstallSlots::MergeManifestName;
using InstallSlots::MergeMetaName;
using InstallSlots::MergePlanName;
using InstallSlots::ReplacedManifestName;

// the plan first: with it left and part of the files gone, the next start's Undo
// would take the mod's own files for the merge's
void dropMergeSlot(const QString& slot)
{
  const QString plan = slot + "/" + MergePlanName;
  if (QFileInfo(plan).isFile() && !QFile::remove(plan)) {
    log::warn("the files of a merge could not be removed from {}", slot);
    return;
  }
  InstallSlots::removeMergeSlot(slot);
}
}  // namespace

QStringList InstallationManager::replacedFolderRoots() const
{
  return InstallSlots::roots(m_ModsDirectory, QString::fromLatin1(ReplacedModsFolder));
}

QString InstallationManager::setAsideMod(const QString& modFolder) const
{
  for (const QString& root : replacedFolderRoots()) {
    // a numbered folder each, as a leftover of the same mod may still be there
    const QString slot = InstallSlots::freeSlot(root);
    if (!QDir().mkpath(slot)) {
      continue;
    }
    InstallSlots::writeManifest(slot, ReplacedManifestName, m_ModsDirectory);
    const QString aside = slot + "/" + QFileInfo(modFolder).fileName();
    if (QDir().rename(modFolder, aside)) {
      return aside;
    }
    removeAsideSlot(aside);
  }
  return {};
}

QString InstallationManager::makeMergeSlot(const QString& modFolder) const
{
  for (const QString& root :
       InstallSlots::roots(m_ModsDirectory, QString::fromLatin1(MergingModsFolder))) {
    const QString slot = InstallSlots::freeSlot(root);
    if (QDir().mkpath(slot + "/new")) {
      InstallSlots::writeManifest(slot, MergeManifestName, m_ModsDirectory,
                                  QFileInfo(modFolder).fileName());
      return slot;
    }
  }
  return {};
}

std::vector<InstallationManager::MergeLeftover> InstallationManager::mergeLeftovers() const
{
  return InstallSlots::mergeLeftovers(m_ModsDirectory, QString::fromLatin1(MergingModsFolder));
}

bool InstallationManager::finishMerge(const MergeLeftover& leftover)
{
  const QString target =
      QDir::cleanPath(QDir::fromNativeSeparators(m_ModsDirectory)) + "/" + leftover.mod;
  const MergeStaging::Result merged =
      MergeStaging::finishInterrupted(leftover.slot + "/" + MergePlanName,
                                      leftover.slot + "/new", target,
                                      leftover.slot + "/old");
  if (!merged.ok) {
    log::error("finishing the merge into {} stopped at {}", target, merged.failed);
    return false;
  }
  log::info("finished the merge into {}: {} more files", target, merged.moved);
  // the archive and version of the install that stopped, as it would have written them
  if (const auto values =
          InstallDecisions::loadMetaValues(leftover.slot + "/" + MergeMetaName)) {
    InstallDecisions::writeInstallMeta(target + "/meta.ini", *values);
  }
  dropMergeSlot(leftover.slot);
  return true;
}

bool InstallationManager::undoMerge(const MergeLeftover& leftover)
{
  const QString target =
      QDir::cleanPath(QDir::fromNativeSeparators(m_ModsDirectory)) + "/" + leftover.mod;
  if (!MergeStaging::undoInterrupted(leftover.slot + "/" + MergePlanName,
                                     leftover.slot + "/new", target,
                                     leftover.slot + "/old")) {
    log::error("the merge into {} could not be undone completely; its files are in {}",
               target, leftover.slot);
    return false;
  }
  log::info("undid the unfinished merge into {}", target);
  dropMergeSlot(leftover.slot);
  return true;
}

void InstallationManager::removeAsideSlot(const QString& aside) const
{
  InstallSlots::removeAsideSlot(aside);
}

QStringList InstallationManager::replacedLeftovers(QStringList* older) const
{
  return InstallSlots::replacedLeftovers(m_ModsDirectory,
                                         QString::fromLatin1(ReplacedModsFolder), older);
}

bool InstallationManager::restoreLeftover(const QString& aside)
{
  const QString target = QDir::fromNativeSeparators(m_ModsDirectory) + "/" +
                         QFileInfo(aside).fileName();

  // the version in its place waits aside too, and goes to the Recycle Bin only
  // once the leftover is back: a rename that fails (a file in use, a mods folder
  // linked to another drive) would otherwise leave neither in the mods folder
  QString current;
  if (QFileInfo::exists(target)) {
    current = setAsideMod(target);
    if (current.isEmpty()) {
      return false;
    }
  }

  if (!QDir().rename(aside, target)) {
    if (!current.isEmpty()) {
      if (QDir().rename(current, target)) {
        removeAsideSlot(current);
      } else {
        log::error("failed to put back {} as {}", current, target);
      }
    }
    return false;
  }

  if (!current.isEmpty() && !m_Host->moveToRecycleBin({current}, m_ParentWidget)) {
    // as before: the leftover aside, the current version in place
    if (QDir().rename(target, aside) && QDir().rename(current, target)) {
      removeAsideSlot(current);
    } else {
      log::error("failed to undo restoring {}; the version it replaced is in {}", aside,
                 current);
    }
    return false;
  }

  removeAsideSlot(aside);
  if (!current.isEmpty()) {
    removeAsideSlot(current);
  }
  return true;
}

bool InstallationManager::discardLeftover(const QString& aside)
{
  if (!m_Host->moveToRecycleBin({aside}, m_ParentWidget)) {
    return false;
  }
  removeAsideSlot(aside);
  return true;
}

void InstallationManager::removeUnfinishedNewMod()
{
  // the folder didn't exist before this install, so all of it comes from there;
  // left behind, it would show up as a mod with part of its files
  if (m_NewModFolder.isEmpty()) {
    return;
  }
  const QString folder = std::exchange(m_NewModFolder, QString());
  m_NewModRemoved      = InstallDecisions::removeFolder(folder);
}

void InstallationManager::restoreReplacedMod()
{
  if (m_ReplacedFolder.isEmpty()) {
    return;
  }
  const QString aside = std::exchange(m_ReplacedFolder, QString());

  if (!InstallDecisions::putBack(aside, m_ReplacedTarget)) {
    reportError(tr("The previous version of the mod could not be put back. It is in "
                   "this folder:\n%1")
                    .arg(QDir::toNativeSeparators(aside)));
    return;
  }
  removeAsideSlot(aside);
  m_ReplacedRestored = true;
}

void InstallationManager::discardReplacedMod()
{
  if (m_ReplacedFolder.isEmpty()) {
    return;
  }
  const QString aside = std::exchange(m_ReplacedFolder, QString());

  if (m_ReplacedInstallFile) {
    // mark the old install file as uninstalled
    emit modReplaced(*m_ReplacedInstallFile);
  }
  if (!m_Host->moveToRecycleBin({aside}, m_ParentWidget)) {
    reportError(tr("The mod was replaced, but its previous version did not go to the "
                   "Recycle Bin. It is in this folder:\n%1")
                    .arg(QDir::toNativeSeparators(aside)));
    return;
  }
  removeAsideSlot(aside);
}

bool InstallationManager::ensureValidModName(GuessedValue<QString>& name) const
{
  while (name->isEmpty()) {
    const auto answer = m_Host->askText(
        m_ParentWidget, tr("Invalid name"),
        tr("The name you entered is invalid, please enter a different one."), tr("Name"),
        {}, false, {});
    if (!answer) {
      return false;
    }
    name.update(*answer, GUESS_USER);
  }
  return true;
}

InstallationResult InstallationManager::doInstall(
    GuessedValue<QString>& modName, const InstallDecisions::DownloadMeta& download,
    int modID, const QString& version)
{
  const auto& gameName = download.gameName;
  if (!ensureValidModName(modName)) {
    return {IPluginInstaller::RESULT_FAILED};
  }

  // determine target directory
  InstallationResult result = testOverwrite(modName);
  if (!result) {
    return result;
  }

  // merging into the installed mod keeps its newer version and its list of
  // installed files
  const bool merge = result.merged();

  // does nothing once the install has finished
  ON_BLOCK_EXIT([this]() {
    restoreReplacedMod();
    removeUnfinishedNewMod();
  });

  result.m_name = modName;

  QString targetDirectory       = QDir(m_ModsDirectory + "/" + modName).canonicalPath();
  QString targetDirectoryNative = QDir::toNativeSeparators(targetDirectory);

  // empty when the folder could not be created (a path too long, no rights):
  // the files would land in the working directory and meta.ini at the root
  if (targetDirectory.isEmpty()) {
    log::error("the folder for the mod '{}' could not be created in {}",
               static_cast<QString>(modName), m_ModsDirectory);
    reportError(tr("The folder for the mod \"%1\" could not be created in the mods "
                   "folder.")
                    .arg(static_cast<QString>(modName)));
    return {IPluginInstaller::RESULT_FAILED};
  }

  // MO2 Revamped: a merge is extracted to a folder of its own, and its files go
  // into the installed mod only once all of them are there. Extracted straight
  // into the mod, a cancelled or failed install left it with part of the new
  // files and no way back
  QString extractDirectory = targetDirectory;
  QString mergeSlot;
  bool keepMergeSlot = false;
  if (merge) {
    mergeSlot = makeMergeSlot(targetDirectory);
    if (mergeSlot.isEmpty()) {
      reportError(tr("The folder to extract the files to could not be created next to "
                     "the mods folder. The installed mod was not changed."));
      m_MergeUntouched = true;
      return {IPluginInstaller::RESULT_FAILED};
    }
    extractDirectory = mergeSlot + "/new";
  }
  ON_BLOCK_EXIT([&]() {
    if (!mergeSlot.isEmpty() && !keepMergeSlot) {
      dropMergeSlot(mergeSlot);
    }
  });
  // an extraction that throws (a damaged archive, a full disk) also leaves it whole
  m_MergeUntouched = merge;

  // An archive packed from a mod folder can include the author's meta.ini.
  // Preserve the installed copy (including manual categories and notes) before
  // extraction or the merge plan can replace it. A nested meta.ini is mod data.
  const bool keepMeta = (merge || result.replaced()) &&
                        QFileInfo((merge ? targetDirectory : m_ReplacedFolder) +
                                  "/meta.ini").isFile();
  if (keepMeta) {
    const auto rootMeta = [](const std::wstring& path) {
      return path.size() == 8 &&
             QString::fromStdWString(path).compare("meta.ini", Qt::CaseInsensitive) == 0;
    };
    for (auto* entry : m_ArchiveHandler->getFileList()) {
      const auto& outputs = entry->getOutputFilePaths();
      if (std::any_of(outputs.begin(), outputs.end(), rootMeta)) {
        const auto paths = outputs;
        entry->clearOutputFilePaths();
        for (const auto& path : paths) {
          if (!rootMeta(path)) {
            entry->addOutputFilePath(path);
          }
        }
      }
    }
  }

  log::debug("installing to \"{}\"", targetDirectoryNative);
  if (!extractFiles(extractDirectory, "", true, false)) {
    return {IPluginInstaller::RESULT_CANCELED};
  }

  // Copy the created files:
  {
    std::vector<std::pair<QString, QString>> created;
    for (auto& p : m_CreatedFiles) {
      const auto path = p.first->path();
      if (!keepMeta || path.compare("meta.ini", Qt::CaseInsensitive) != 0) {
        created.emplace_back(path, p.second);
      }
    }
    if (!InstallDecisions::copyCreatedFiles(created, extractDirectory)) {
      return {IPluginInstaller::RESULT_FAILED};
    }
  }

  // Remap before writing the recovery plan. Replace still has the old
  // directory set aside here, and a failure restores it through ON_BLOCK_EXIT.
  if (merge || !m_ReplacedFolder.isEmpty()) {
    const auto failed = MergeStaging::preservePakLayout(
        extractDirectory, merge ? targetDirectory : m_ReplacedFolder, gameName);
    if (!failed.isEmpty()) {
      reportError(tr("Could not preserve the installed path for %1. Check for duplicate "
                     "PAK files or a blocked PAK_FILES folder.").arg(failed));
      return {IPluginInstaller::RESULT_FAILED};
    }
  }

  InstallDecisions::MetaValues values;
  values.gameName         = gameName;
  values.modID            = modID;
  values.version          = version;
  if ((merge || result.replaced()) && !m_ArchiveDateFallback.isEmpty() &&
      version == m_ArchiveDateFallback) {
    values.version = InstallDecisions::versionForReinstall(
        targetDirectory + "/meta.ini", m_CurrentFile, gameName, modID,
        m_ArchiveFileID, version);
  }
  // An installer plugin can change the mod ID. Never reuse another mod's
  // downloaded category, and keep the original ID independent of the mapping.
  if (download.category > 0 && (download.modID <= 0 || download.modID == modID)) {
    values.nexusCategory = download.category;
    // The catalogue can change while the FOMOD wizard or extraction is open.
    // A legacy download without a game keeps the game from the final meta.ini.
    QString source = gameName;
    if (source.isEmpty()) {
      const auto& folder = keepMeta ? targetDirectory : extractDirectory;
      source = QSettings(folder + "/meta.ini", QSettings::IniFormat)
                   .value("gameName").toString();
    }
    if (const auto local = m_Host->categoryFor(download.category, source)) {
      values.categoryID = *local;
    } else {
      log::debug("Nexus category {} has no mapping for this install.", download.category);
    }
  }
  values.newestVersion    = download.newestVersion;
  values.fileCategoryID   = download.fileCategoryID;
  values.installationFile = m_CurrentFile;
  values.repository       = download.repository;
  values.merge            = merge;

  if (merge) {
    // if Mod Organizer doesn't live to finish the move, the next start can
    if (!MergeStaging::writePlan(extractDirectory, mergeSlot + "/" + MergePlanName)) {
      reportError(tr("The folder to extract the files to could not be created next to "
                     "the mods folder. The installed mod was not changed."));
      return {IPluginInstaller::RESULT_FAILED};
    }
    // and give the mod's meta.ini this archive and version as it does
    if (!InstallDecisions::saveMetaValues(mergeSlot + "/" + MergeMetaName, values)) {
      log::warn("the install's values could not be kept in {}", mergeSlot);
    }
    const MergeStaging::Result merged =
        MergeStaging::apply(extractDirectory, targetDirectory, mergeSlot + "/old");
    if (!merged.ok) {
      TesterEvents::record(QStringLiteral("install.merge"), TesterEvents::Result::Failed,
                           QStringLiteral("stopped at %1 (undone: %2)")
                               .arg(QFileInfo(merged.failed).fileName())
                               .arg(merged.undone ? "yes" : "no"));
      log::error("merging into {} stopped at {} (undone: {})", targetDirectory,
                 merged.failed, merged.undone);
      if (!merged.undone) {
        m_MergeUntouched = false;
        keepMergeSlot    = true;
      }
      reportError(
          InstallDecisions::mergeFailureText(merged.undone, merged.failed, mergeSlot));
      return {IPluginInstaller::RESULT_FAILED};
    }
    log::debug("merged {} files into {} ({} replaced)", merged.moved, targetDirectoryNative,
               merged.replaced);
    TesterEvents::record(QStringLiteral("install.merge"), TesterEvents::Result::Ok,
                         QStringLiteral("%1 files merged, %2 replaced")
                             .arg(merged.moved)
                             .arg(merged.replaced));
    m_MergeUntouched = false;
  }

  InstallDecisions::writeInstallMeta(targetDirectory + "/meta.ini", values);

  discardReplacedMod();
  m_NewModFolder.clear();

  return result;
}

bool InstallationManager::wasCancelled() const
{
  return !m_PasswordCancelled &&
         m_ArchiveHandler->getLastError() == Archive::Error::ERROR_EXTRACT_CANCELLED;
}

bool InstallationManager::isRunning() const
{
  return m_IsRunning;
}

InstallationManager::WinRARResult
InstallationManager::tryWinRARFallback(const QString& fileName)
{
  if (!InstallDecisions::winrarWorthTrying(m_PasswordAsked, m_PasswordRejected,
                                           m_ArchiveHandler->getLastError())) {
    return WinRARResult::NotTried;
  }
  if (!WinRARFallback::canHandle(fileName)) {
    return WinRARResult::NotTried;
  }
  const QString winrar = m_Host->findWinRAR();
  if (winrar.isEmpty()) {
    log::debug("WinRAR is not installed; no other way to open {}", fileName);
    return WinRARResult::NotTried;
  }

  // the main window, also when MO2 isn't in front (a download finishing
  // while the game runs)
  QWidget* parent = m_ParentWidget != nullptr ? m_ParentWidget : qApp->activeWindow();
  // Never offer an unverified extractor, including in unattended installs.
  if (!m_Host->winrarPatched(winrar)) {
    const QString version = m_Host->winrarVersion(winrar);
    log::warn("WinRAR {} skipped. MO2 requires a verified version of 7.13 or later.",
              version.isEmpty() ? QString("?") : version);
    reportError(tr("MO2 could not open this archive. Update WinRAR to version 7.13 "
                   "or later before trying again."));
    return WinRARResult::NotTried;
  }
  // One decision per extraction. A stored answer from an earlier version of
  // MO2 cannot authorize this archive or a different copy of WinRAR.
  QMessageBox prompt(QMessageBox::Question, tr("Open with WinRAR"), {},
                     QMessageBox::Yes | QMessageBox::No, parent);
  prompt.setTextFormat(Qt::PlainText);
  prompt.setText(
      tr("7-Zip, which MO2 uses for archives, can't open %1.\n\nWinRAR is "
         "installed on this PC and may be able to. Extract the archive with WinRAR "
         "and install it from there?")
          .arg(QFileInfo(fileName).fileName()));
  prompt.setDefaultButton(QMessageBox::No);
  prompt.setEscapeButton(QMessageBox::No);
  if (prompt.exec() != QMessageBox::Yes) {
    return WinRARResult::NotTried;
  }

  WinRARFallback::removeLeftovers();
  const QString folder = QDir::temp().absoluteFilePath(
      WinRARFallback::folderPrefix() + QUuid::createUuid().toString(QUuid::WithoutBraces));
  QString error;
  bool incomplete = false;
  if (!m_Host->winrarExtract(parent, winrar, fileName, folder, error, incomplete)) {
    // The extractor removes its own partial output. If folder already existed
    // it refused to start, and that directory does not belong to this install.
    if (!error.isEmpty()) {
      log::error("WinRAR could not extract {}: {}", fileName, error);
      reportError(tr("WinRAR could not extract the archive: %1").arg(error));
    }
    return WinRARResult::Stopped;
  }
  if (incomplete) {
    QMessageBox::warning(parent, tr("Open with WinRAR"),
                         tr("WinRAR extracted the archive with errors: some of its files "
                            "may be missing from the mod."));
  }

  auto folderArchive = std::make_unique<FolderArchive>();
  if (!folderArchive->open(folder.toStdWString(), {})) {
    QDir(folder).removeRecursively();
    return WinRARResult::NotTried;
  }
  log::info("extracted {} with WinRAR ({}) into {}", fileName, winrar, folder);
  m_SevenZipHandler = std::move(m_ArchiveHandler);
  m_ArchiveHandler  = std::move(folderArchive);
  m_WinRARFolder    = folder;
  return WinRARResult::Opened;
}

void InstallationManager::endWinRARFallback()
{
  if (m_SevenZipHandler) {
    m_ArchiveHandler->close();
    m_ArchiveHandler = std::move(m_SevenZipHandler);
  }
  if (!m_WinRARFolder.isEmpty()) {
    if (!QDir(m_WinRARFolder).removeRecursively()) {
      log::warn("could not remove the WinRAR folder {}", m_WinRARFolder);
    }
    m_WinRARFolder.clear();
  }
}

void InstallationManager::postInstallCleanup()
{
  // Clear the list of created files:
  m_CreatedFiles.clear();

  // Close the archive:
  m_ArchiveHandler->close();
  endWinRARFallback();
  m_ArchiveBytes = -1;

  m_WizardDirectory.reset();
}

namespace
{
// MO2 Revamped: every window shown while an archive installs names it in its
// title bar ("FOMOD installer – SkyUI_5_2_SE.7z"), so a page's several files
// can be told apart; this covers every installer, the C++, Python and C# ones,
// and MO2's own questions such as "mod exists", without each knowing the name
class ArchiveInTitles : public QObject
{
public:
  explicit ArchiveInTitles(QString archive) : m_suffix(QStringLiteral(" \u2013 ") + archive)
  {
    qApp->installEventFilter(this);
  }

  ~ArchiveInTitles() override { qApp->removeEventFilter(this); }

  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (event->type() == QEvent::Show) {
      auto* dialog = qobject_cast<QDialog*>(watched);
      // The 2.0.0 C# installer made Run the default action while editing
      // the mod's name. Require a deliberate choice on that dialog too.
      if (dialog && dialog->objectName() == QStringLiteral("FomodCSharpPredialog")) {
        for (auto* button : dialog->findChildren<QPushButton*>()) {
          button->setAutoDefault(false);
          button->setDefault(false);
        }
      }
      // a nested install (a bundle's archive) has its own filter, installed
      // last and so asked first: its name is the one in the title
      if (dialog != nullptr && dialog->isWindow() &&
          !dialog->windowTitle().contains(QStringLiteral(" \u2013 "))) {
        dialog->setWindowTitle(dialog->windowTitle() + m_suffix);
      }
    }
    return false;
  }

private:
  QString m_suffix;
};
}  // namespace

InstallationResult InstallationManager::install(const QString& fileName,
                                                GuessedValue<QString>& modName,
                                                int modID)
{
  if (!TesterEvents::active()) {
    return installNow(fileName, modName, modID);
  }

  // MO2 Revamped: Tester mode notes which installer handled the archive and
  // how it went; the time includes the installer's own window
  m_TesterInstaller.clear();
  m_TesterInstallerName.clear();
  QElapsedTimer timer;
  timer.start();
  const QString archive = QFileInfo(fileName).fileName();
  try {
    InstallationResult r = installNow(fileName, modName, modID);
    const auto outcome =
        InstallDecisions::testerOutcome(r.result(), archive, QString(modName),
                                        m_TesterInstallerName);
    TesterEvents::record(m_TesterInstaller.isEmpty() ? QStringLiteral("install.other")
                                                     : m_TesterInstaller,
                         outcome.result, outcome.detail, timer.elapsed());
    return r;
  } catch (const std::exception& e) {
    TesterEvents::record(m_TesterInstaller.isEmpty() ? QStringLiteral("install.other")
                                                     : m_TesterInstaller,
                         TesterEvents::Result::Failed,
                         archive + ": " + QString::fromUtf8(e.what()), timer.elapsed());
    throw;
  }  // cov-exclude: both ways out of the try return or throw; the compiler's end of the block
}

// 7-Zip can recover a prefix of a truncated ZIP as a successful extraction.
// Never let that partial file list replace an installed mod. Other formats
// (including custom installers with a .zip extension) keep their own checks.
static bool missingZipEnd(const QFileInfo& info)
{
  if (info.suffix().compare("zip", Qt::CaseInsensitive) != 0) {
    return false;
  }
  QFile file(info.filePath());
  if (!file.open(QIODevice::ReadOnly) || file.read(4) != "PK\x03\x04") {
    return false;
  }
  // The end record is at least 22 bytes and has a 16-bit comment length.
  // ZIP64 still has this record. A comment may itself contain the signature.
  constexpr qint64 limit = 22 + 65535;
  const auto size = file.size();
  if (size < 22 || !file.seek(std::max<qint64>(0, size - limit))) {
    return true;
  }
  const auto tail = file.read(limit);
  for (auto i = tail.size() - 22; i >= 0; --i) {
    if (tail[i] != 'P' || tail[i + 1] != 'K' || tail[i + 2] != '\x05' ||
        tail[i + 3] != '\x06') {
      continue;
    }
    const auto length = static_cast<unsigned char>(tail[i + 20]) |
                        (static_cast<unsigned char>(tail[i + 21]) << 8);
    if (i + 22 + length <= tail.size()) {
      return false;
    }
  }
  return true;
}

InstallationResult InstallationManager::installNow(const QString& fileName,
                                                   GuessedValue<QString>& modName,
                                                   int modID)
{
  m_IsRunning = true;
  ON_BLOCK_EXIT([this]() {
    m_IsRunning = false;
    // a mod a custom installer replaced with createMod(), if nothing finished it
    restoreReplacedMod();
  });

  QFileInfo fileInfo(fileName);
  if (!getSupportedExtensions().contains(fileInfo.suffix(), Qt::CaseInsensitive)) {
    reportError(InstallDecisions::unsupportedFileMessage(fileInfo.suffix()));
    return InstallationResult(IPluginInstaller::RESULT_FAILED);
  }

  if (missingZipEnd(fileInfo)) {
    log::error("Incomplete ZIP, missing end record: {}", fileInfo.fileName());
    reportError(tr("failed to open archive") + ": " + fileInfo.fileName());
    return InstallationResult(IPluginInstaller::RESULT_FAILED);
  }

  modName.setFilter(&fixDirectoryName);

  modName.update(QFileInfo(fileName).completeBaseName(), GUESS_FALLBACK);

  const QString metaName = fileName + ".meta";
  const auto download    = InstallDecisions::readDownloadMeta(metaName, modID);
  QString version        = download.version;
  if (download.exists) {
    modID = download.modID;
    modName.update(htmlToPlainText(download.name), GUESS_FALLBACK);
    modName.update(download.modName, GUESS_META);
  }

  // a file downloaded by hand has no meta file, but Nexus's name says the version
  m_ArchiveDateFallback.clear();
  m_ArchiveFileID = 0;
  bool missingVersion = false;
  version = InstallDecisions::guessVersion(
      version, fileInfo.fileName(), fileInfo.lastModified(),
      [this, &missingVersion](const QString& name, QString& v) {
        QString nameInFile;
        int idInFile = -1;
        m_Host->parseNexusFileName(name, nameInFile, idInFile, v);
        missingVersion = v.isEmpty();
      });
  if (missingVersion) {
    m_ArchiveDateFallback = version;
    m_ArchiveFileID = QSettings(metaName, QSettings::IniFormat).value("fileID").toInt();
  }

  {  // guess the mod name and mod if from the file name if there was no meta
     // information
    QString guessedModName;
    int guessedModID = modID;
    m_Host->interpretNexusFileName(QFileInfo(fileName).fileName(), guessedModName,
                                   guessedModID);
    bool mismatch = false;
    modID         = InstallDecisions::chooseModID(modID, guessedModID, &mismatch);
    if (mismatch) {
      log::debug("passed mod id: {}, guessed id: {}", modID, guessedModID);
    }

    modName.update(guessedModName, GUESS_GOOD);
  }

  m_CurrentFile = InstallDecisions::currentFileName(
      fileInfo.absoluteFilePath(), fileInfo.fileName(),
      fileInfo.dir() == QDir(m_DownloadsDirectory));
  log::debug("using mod name \"{}\" (id {}) -> {}", QString(modName), modID,
             m_CurrentFile);
  ArchiveInTitles archiveInTitles(fileInfo.fileName());

  // If there's an archive already open, close it. This happens with the bundle
  // installer when it uncompresses a split archive, then finds it has a real archive
  // to deal with.
  endWinRARFallback();
  m_ArchiveHandler->close();

  // open the archive and construct the directory tree the installers work on

  m_PasswordAsked     = false;
  m_PasswordCancelled = false;
  m_PasswordRejected  = false;
  m_ReplacedRestored  = false;
  m_NewModRemoved     = false;
  m_MergeUntouched    = false;
  const auto askPassword = [this]() -> std::wstring {
    m_Password = QString();

    // cancelled once: the other files of the archive don't ask again
    if (m_PasswordCancelled) {
      return {};
    }
    m_PasswordAsked = true;

    // Note: If we are not in the Qt event thread, we cannot use queryPassword()
    // directly, so we emit passwordRequested() that is connected to
    // queryPassword(). The connection is made using Qt::BlockingQueuedConnection,
    // so the emit "call" is actually blocking. We cannot use emit if we are in the
    // even thread, otherwize we have a deadlock.
    if (QThread::currentThread() != QApplication::instance()->thread()) {
      if (!askThroughSilentWait()) {
        emit passwordRequested();
      }
    } else {
      queryPassword();
    }
    return m_Password.toStdWString();
  };

  m_ArchiveBytes = fileInfo.isFile() ? fileInfo.size() : -1;
  bool archiveOpen = InstallDecisions::openWithPasswordRetries(
      m_PasswordAsked, m_PasswordCancelled, m_PasswordRejected,
      [&] {
        return m_ArchiveHandler->open(fileName.toStdWString(), askPassword);
      },
      [&] {
        m_ArchiveHandler->close();
      });
  if (!archiveOpen) {
    log::debug("integrated archiver can't open {}: {} ({})", fileName,
               getErrorString(m_ArchiveHandler->getLastError()),
               m_ArchiveHandler->getLastError());
  }
  ON_BLOCK_EXIT(std::bind(&InstallationManager::postInstallCleanup, this));

  if (!archiveOpen && m_PasswordCancelled) {
    return InstallationResult(IPluginInstaller::RESULT_CANCELED);
  }

  if (!archiveOpen) {
    switch (tryWinRARFallback(fileName)) {
    case WinRARResult::Opened:
      archiveOpen = true;
      break;
    case WinRARResult::Stopped:
      return InstallationResult(IPluginInstaller::RESULT_CANCELED);
    case WinRARResult::NotTried:
      break;
    }
  }

  std::shared_ptr<IFileTree> filesTree =
      archiveOpen ? ArchiveFileTree::makeTree(*m_ArchiveHandler) : nullptr;
  if (archiveOpen && !filesTree) {
    reportError(tr("Unsafe archive path or archive limits exceeded (250000 entries, 64 path components, 4096 characters per path, 32 MiB of names). Installation stopped."));
    return InstallationResult(IPluginInstaller::RESULT_FAILED);
  }

  // MO2 Revamped: the script extender's loader goes next to the game's exe
  if (filesTree != nullptr) {
    if (auto result = installScriptExtender(filesTree, modName, download, modID,
                                            version)) {
      m_TesterInstaller = QStringLiteral("install.script_extender");
      return *result;
    }
  }

  auto installers = m_Host->installers();

  std::sort(installers.begin(), installers.end(),
            [](IPluginInstaller* lhs, IPluginInstaller* rhs) {
              return lhs->priority() > rhs->priority();
            });

  InstallationResult installResult(IPluginInstaller::RESULT_NOTATTEMPTED);

  for (IPluginInstaller* installer : installers) {
    // don't use inactive installers (installer can't be null here but vc static code
    // analysis thinks it could)
    if ((installer == nullptr) || !m_Host->isInstallerEnabled(installer)) {
      continue;
    }

    const auto step =
        InstallDecisions::installerStep(installResult.result(), installer->isManualInstaller());
    if (step == InstallDecisions::InstallerStep::Skip) {
      continue;
    } else if (step == InstallDecisions::InstallerStep::Stop) {
      // cov-exclude: every result but "not attempted" and "manual requested" returns below, so no installer follows one that handled it
      break;
    }

    // MO2 Revamped: a collection's file that no installer recognises (a tool
    // such as xEdit, a folder of extras) goes in as its archive lays it out,
    // as Vortex stages it, instead of stopping the unattended install on the
    // manual installer's window
    if (installer->isManualInstaller() &&
        installResult.result() == IPluginInstaller::RESULT_NOTATTEMPTED &&
        filesTree != nullptr && qApp->property("mo2r.collectionInstall").toBool()) {
      ArchiveFileTree* p = dynamic_cast<ArchiveFileTree*>(filesTree.get());
      if (p != nullptr) {
        log::debug("collection install: '{}' has no layout an installer knows, "
                   "installed as its archive lays it out",
                   QString(modName));
        p->detach();
        p->mapToArchive(*m_ArchiveHandler);
        m_TesterInstaller = QStringLiteral("install.collection_layout");
        installResult = doInstall(modName, download, modID, version);
        if (installResult.result() == IPluginInstaller::RESULT_SUCCESS ||
            installResult.result() == IPluginInstaller::RESULT_SUCCESSCANCEL) {
          installResult.m_result = IPluginInstaller::RESULT_SUCCESS;
        }
        return installResult;
      }
    }

    try {
      {  // simple case
        IPluginInstallerSimple* installerSimple =
            dynamic_cast<IPluginInstallerSimple*>(installer);
        if ((installerSimple != nullptr) && (filesTree != nullptr) &&
            (installer->isArchiveSupported(filesTree))) {
          log::info("trying installer '{}' (priority {})", installer->name(),
                    installer->priority());
          if (installer->name() == QStringLiteral("FOMOD Logger Native Installer")) {
            // Logger builds paths as tempPath()/archiveParent/fomod. Give it
            // a view rooted at this wizard's private directory, without changing
            // process TEMP or writing into a shared fomod directory.
            const auto root = wizardDirectory();
            if (root.isEmpty()) return InstallationResult(IPluginInstaller::RESULT_FAILED);
            const auto prefix = QFileInfo(root).fileName();
            std::shared_ptr<IFileTree> view =
                ArchiveFileTree::makeTree(*m_ArchiveHandler, prefix);
            if (!view || view->size() != 1 || !view->at(0)->isDir())
              return InstallationResult(IPluginInstaller::RESULT_FAILED);
            const auto wrapper = view;
            const auto reset = qScopeGuard([this] { m_LoggerRoot.reset(); });
            m_LoggerRoot = view->at(0)->astree();
            installResult.m_result =
                installerSimple->install(modName, view, version, modID);
            // Only the result tree may reach the installed mod. Manual or
            // declined installs must continue with the original archive.
            if (installResult) {
              if (!view || view == wrapper)
                return InstallationResult(IPluginInstaller::RESULT_FAILED);
              filesTree = std::move(view);
            }
          } else {
            // The 2.0.0 C# plugin and its native shim share this name. The
            // old plugin skips its consent dialog in collection mode. Only
            // disable automation for this call, including nested installs.
            const auto collection = qApp->property("mo2r.collectionInstall");
            const bool ask = collection.toBool() &&
                             installer->name() == QStringLiteral("Fomod Installer C#");
            const auto restore = qScopeGuard([&] {
              if (ask) qApp->setProperty("mo2r.collectionInstall", collection);
            });
            if (ask) qApp->setProperty("mo2r.collectionInstall", QVariant());
            installResult.m_result =
                installerSimple->install(modName, filesTree, version, modID);
          }
          if (installResult) {

            // Downcast to an actual ArchiveFileTree and map to the archive. Test if
            // the tree is still an ArchiveFileTree, otherwize it means the installer
            // did some bad stuff.
            ArchiveFileTree* p = dynamic_cast<ArchiveFileTree*>(filesTree.get());
            if (p == nullptr) {
              throw IncompatibilityException(
                  tr("Invalid file tree returned by plugin."));
            }

            // Detach the file tree (this ensure the parent is null and call to path()
            // stops at this root):
            p->detach();

            p->mapToArchive(*m_ArchiveHandler);

            // Clean the created files:
            cleanCreatedFiles(filesTree);

            // the simple installer only prepares the installation, the rest
            // works the same for all installers
            installResult = doInstall(modName, download, modID, version);
          }
        }
      }

      if (installResult.result() != IPluginInstaller::RESULT_CANCELED) {  // custom case
        IPluginInstallerCustom* installerCustom =
            dynamic_cast<IPluginInstallerCustom*>(installer);
        if ((installerCustom != nullptr) &&
            (((filesTree != nullptr) && installer->isArchiveSupported(filesTree)) ||
             ((filesTree == nullptr) &&
              installerCustom->isArchiveSupported(fileName)))) {
          std::set<QString> installerExt = installerCustom->supportedExtensions();
          if (installerExt.find(fileInfo.suffix()) != installerExt.end()) {
            log::info("trying custom installer '{}' (priority {})", installer->name(),
                      installer->priority());
            installResult.m_result =
                installerCustom->install(modName, download.gameName, fileName, version, modID);
            if (installResult.result() == IPluginInstaller::RESULT_SUCCESS ||
                installResult.result() == IPluginInstaller::RESULT_SUCCESSCANCEL) {
              discardReplacedMod();
            } else {
              restoreReplacedMod();
            }
            m_Host->setRepository(modName, download.repository);
          }
        }
      }
    } catch (const IncompatibilityException& e) {
      log::error("plugin \"{}\" incompatible: {}", installer->name(), e.what());
    }

    if (installResult.result() != IPluginInstaller::RESULT_NOTATTEMPTED &&
        installResult.result() != IPluginInstaller::RESULT_MANUALREQUESTED) {
      m_TesterInstaller     = TesterEvents::installerFeature(installer->name());
      m_TesterInstallerName = installer->name();
    }

    // act upon the installation result. at this point the files have already been
    // extracted to the correct location
    switch (InstallDecisions::afterInstaller(installResult.result())) {
    case InstallDecisions::AfterInstaller::Fail: {
      QMessageBox::warning(qApp->activeWindow(), tr("Installation failed"),
                           tr("The mod could not be installed. The log has the details."),
                           QMessageBox::Ok);
      return installResult;
    } break;
    case InstallDecisions::AfterInstaller::Succeed: {
      if (filesTree != nullptr) {
        auto iniTweakEntry = filesTree->find("INI Tweaks", FileTreeEntry::DIRECTORY);
        installResult.m_iniTweaks =
            iniTweakEntry != nullptr && !iniTweakEntry->astree()->empty();
      }
      installResult.m_result = IPluginInstaller::RESULT_SUCCESS;
      return installResult;
    } break;
    case InstallDecisions::AfterInstaller::Continue: {
      continue;
    }
    default:
      return installResult;
    }
  }
  if (installResult.result() == IPluginInstaller::RESULT_NOTATTEMPTED) {
    reportError(
        tr("None of the available installer plugins were able to handle that archive.\n"
           "This is likely due to a corrupted or incompatible download or unrecognized "
           "archive format."));
  }

  return installResult;
}

namespace
{

// makes the mod of Choice::Mod out of the archive: the tree to install, with
// the game files moved to its Root folder; null when that can't be done
std::shared_ptr<IFileTree>
extenderModWithRoot(std::shared_ptr<IFileTree> archive,
                    const ScriptExtenderSetup::Layout& layout)
{
  // found again through their folder: the layout has them read-only
  std::vector<std::shared_ptr<FileTreeEntry>> gameFiles;
  for (const auto& entry : layout.gameFiles) {
    auto found = layout.base->find(entry->name(), FileTreeEntry::FILE);
    if (found == nullptr) {
      return nullptr;  // cov-exclude: the layout was made from that folder's files
    }
    gameFiles.push_back(std::move(found));
  }

  std::shared_ptr<IFileTree> mod = layout.data;
  if (mod != nullptr) {
    mod->detach();
  } else {
    for (const auto& entry : gameFiles) {
      entry->detach();
    }
    archive->removeIf([](const auto&) {
      return true;
    });
    mod = archive;
  }
  const auto root = mod->addDirectory(QStringLiteral("Root"));
  if (root == nullptr) {
    return nullptr;  // cov-exclude: only a file named Root stops it; no extender has one
  }
  for (const auto& entry : gameFiles) {
    if (root->insert(entry, IFileTree::InsertPolicy::REPLACE) == root->end()) {
      return nullptr;  // cov-exclude: replacing takes any file that has no folder above it
    }
  }
  return mod;
}

}  // namespace

std::optional<InstallationResult> InstallationManager::installScriptExtender(
    std::shared_ptr<IFileTree> tree, GuessedValue<QString>& modName,
    const InstallDecisions::DownloadMeta& download, int modID, const QString& version)
{
  const auto extender = m_Host->scriptExtender();
  if (extender == nullptr) {
    return std::nullopt;
  }
  auto layout = m_Host->detectScriptExtender(tree, *extender);
  if (!layout || layout->gameFiles.empty()) {
    return std::nullopt;
  }

  QWidget* parent = m_ParentWidget != nullptr ? m_ParentWidget : qApp->activeWindow();
  const auto choice = m_Host->askScriptExtender(parent, *extender, *layout);
  switch (choice) {
  case ScriptExtenderSetup::Choice::Cancel:
    return InstallationResult(IPluginInstaller::RESULT_CANCELED);
  default:
    break;
  }

  // its name, not the one Nexus's file naming makes of skse64_2_02_06
  modName.update(m_Host->scriptExtenderName(*extender), GUESS_GOOD);

  // MO2 Revamped: everything in one mod, the loader and DLLs in its Root
  // folder: MO2 puts them next to the game's exe only while it runs
  if (choice == ScriptExtenderSetup::Choice::Mod) {
    const auto withRoot = extenderModWithRoot(tree, *layout);
    auto* modTree       = dynamic_cast<ArchiveFileTree*>(withRoot.get());
    if (modTree == nullptr) {
      return InstallationResult(IPluginInstaller::RESULT_FAILED);
    }
    modTree->mapToArchive(*m_ArchiveHandler);
    InstallationResult result = doInstall(modName, download, modID, version);
    if (result) {
      log::info("script extender: {} installed as a mod, its loader in Root",
                QString(modName));
      // a mod of only a Root folder would be flagged by the data checker
      QSettings meta(QDir(m_ModsDirectory).absoluteFilePath(modName) + "/meta.ini",
                     QSettings::IniFormat);
      meta.setValue("validated", true);
    }
    return result;
  }

  // where the plugin looks for the loader: the game folder for these games
  const QDir gameDir = m_Host->scriptExtenderDir(*extender);
  QStringList fileNames;
  for (const auto& entry : layout->gameFiles) {
    fileNames.append(entry->name());
  }

  // the loader and DLLs first, into the temporary folder: the mod's files
  // are mapped to the archive after them
  QStringList extracted;
  if (choice == ScriptExtenderSetup::Choice::GameFolder) {
    extracted = extractFiles(layout->gameFiles, true);
    if (extracted.size() != fileNames.size()) {
      return InstallationResult(IPluginInstaller::RESULT_CANCELED);
    }
  }

  // the mod: what the Data folder holds, or only the record of the files
  std::shared_ptr<IFileTree> modTree;
  if (layout->data != nullptr) {
    layout->data->detach();
    modTree = layout->data;
  } else {
    tree->removeIf([](const auto&) {
      return true;
    });
    modTree = tree;
  }
  auto* archiveTree = dynamic_cast<ArchiveFileTree*>(modTree.get());
  if (archiveTree == nullptr) {
    return InstallationResult(IPluginInstaller::RESULT_FAILED);
  }
  archiveTree->mapToArchive(*m_ArchiveHandler);

  InstallationResult result = doInstall(modName, download, modID, version);
  if (!result) {
    return result;
  }

  // its files are in the game folder, or about to be: the mod holds only
  // the scripts, or nothing, which the data checker would flag
  {
    QSettings meta(QDir(m_ModsDirectory).absoluteFilePath(modName) + "/meta.ini",
                   QSettings::IniFormat);
    meta.setValue("validated", true);
  }

  if (choice == ScriptExtenderSetup::Choice::Myself) {
    m_Host->showScriptExtenderSteps(parent, *extender, gameDir, fileNames, {});
    return result;
  }

  QList<QPair<QString, QString>> files;
  for (int i = 0; i < fileNames.size(); ++i) {
    files.append({fileNames[i], extracted[i]});
  }
  QStringList retired;
  const QString error = m_Host->copyScriptExtender(
      files, gameDir, m_Host->scriptExtenderPrefix(*extender), &retired);
  if (!error.isEmpty()) {
    m_Host->showScriptExtenderSteps(parent, *extender, gameDir, fileNames, error);
    return result;
  }
  m_Host->recordScriptExtender(QDir(m_ModsDirectory).absoluteFilePath(modName),
                               gameDir, fileNames);
  // MO2 Revamped: what went from the game folder, so a build for another
  // edition of the game replacing the one that worked can be undone
  if (!retired.isEmpty()) {
    m_Host->notify(
        parent, tr("Older script extender files removed"),
        tr("These files of the version that was in the game folder went to the Recycle "
           "Bin:\n\n%1\n\nIf the game needs that version (another edition or game "
           "version), restore them from the Recycle Bin.")
            .arg(retired.join(QLatin1Char('\n'))));
  }
  return result;
}

QString InstallationManager::getErrorString(Archive::Error errorCode)
{
  return InstallDecisions::archiveErrorString(errorCode);
}

QStringList InstallationManager::getSupportedExtensions() const
{
  std::set<QString> pluginExtensions;
  for (auto* installer : m_Host->installers()) {
    if (m_Host->isInstallerEnabled(installer)) {
      if (auto* installerCustom = dynamic_cast<IPluginInstallerCustom*>(installer)) {
        std::set<QString> extensions = installerCustom->supportedExtensions();
        pluginExtensions.insert(extensions.begin(), extensions.end());
      }
    }
  }
  return InstallDecisions::supportedExtensions(pluginExtensions);
}

void InstallationManager::notifyInstallationStart(QString const& archive,
                                                  bool reinstallation,
                                                  IModInterface* currentMod)
{
  for (auto* installer : m_Host->installers()) {
    if (m_Host->isInstallerEnabled(installer)) {
      installer->onInstallationStart(archive, reinstallation, currentMod);
    }
  }
}

void InstallationManager::notifyInstallationEnd(const InstallationResult& result,
                                                IModInterface* newMod)
{
  for (auto* installer : m_Host->installers()) {
    if (m_Host->isInstallerEnabled(installer)) {
      // MO2 Revamped: the OMOD installer saves the plugin list here, and a
      // list that can't be saved throws now; the other installers still hear
      try {
        installer->onInstallationEnd(result.result(), newMod);
      } catch (const std::exception& e) {
        reportError(tr("%1 failed after the installation: %2")
                        .arg(installer->localizedName(), QString::fromUtf8(e.what())));
      }
    }
  }
}
