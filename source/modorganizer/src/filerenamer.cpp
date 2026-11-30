#include "filerenamer.h"
#include <QFileInfo>
#include <QMessageBox>
#include <log.h>
#include <utility.h>

using namespace MOBase;

namespace
{
// MO2 Revamped: moves the file in the way to a free temporary name in its folder;
// `aside` is that name
shell::Result moveAside(const QString& target, QString& aside)
{
  const QFileInfo info(target);
  // shortened: the longest name Windows takes has no room for a longer ending
  const QString base = info.path() + "/" + info.fileName().left(200) + ".mo2tmp";

  for (int i = 0;; ++i) {
    aside  = i == 0 ? base : base + QString::number(i);
    auto r = shell::Rename(info, QFileInfo(aside), false);

    if (r.success() || r.error() != ERROR_ALREADY_EXISTS || i >= 1000) {
      return r;
    }
  }
}

// puts the file back; if even that fails it stays under the temporary name
void putBack(const QString& aside, const QString& target)
{
  const auto r = shell::Rename(QFileInfo(aside), QFileInfo(target), false);

  if (!r.success()) {
    log::error("failed to put '{}' back, the file is now '{}': {}", target, aside,
               r.toString());
  }
}
}  // namespace

FileRenamer::FileRenamer(QWidget* parent, QFlags<RenameFlags> flags)
    : m_parent(parent), m_flags(flags)
{
  // sanity check for flags
  if ((m_flags & (HIDE | UNHIDE)) == 0) {
    log::error("renameFile() missing hide flag");
    // doesn't really matter, it's just for text
    m_flags = HIDE;
  }
}

FileRenamer::RenameResults FileRenamer::rename(const QString& oldName,
                                               const QString& newName)
{
  log::debug("renaming {} to {}", oldName, newName);

  // the file in the way, if it is being replaced
  QString aside;

  if (QFileInfo(newName).exists()) {
    log::debug("{} already exists", newName);

    // target file already exists, confirm replacement
    auto answer = confirmReplace(newName);

    switch (answer) {
    case DECISION_SKIP: {
      // user wants to skip this file
      log::debug("skipping {}", oldName);
      return RESULT_SKIP;
    }

    case DECISION_REPLACE: {
      log::debug("replacing {}", newName);

      // MO2 Revamped: the file in the way is only removed once the rename has
      // worked; it was removed first, and lost when the rename then failed
      const auto r = moveAside(newName, aside);

      if (!r.success()) {
        log::error("failed to remove '{}': {}", newName, r.toString());

        // removal failed, warn the user and allow canceling
        if (!removeFailed(newName, r)) {
          log::debug("canceling {}", oldName);
          // user wants to cancel
          return RESULT_CANCEL;
        }

        // ignore this file and continue on
        log::debug("skipping {}", oldName);
        return RESULT_SKIP;
      }

      break;
    }

    case DECISION_CANCEL:  // fall-through
    default: {
      // user wants to stop
      log::debug("canceling");
      return RESULT_CANCEL;
    }
    }
  }

  // target either didn't exist or was moved out of the way
  const auto r = shell::Rename(QFileInfo(oldName), QFileInfo(newName));

  if (!r.success()) {
    log::error("failed to rename '{}' to '{}': {}", oldName, newName, r.toString());

    if (!aside.isEmpty()) {
      putBack(aside, newName);
    }

    // renaming failed, warn the user and allow canceling
    if (!renameFailed(oldName, newName, r)) {
      // user wants to cancel
      log::debug("canceling");
      return RESULT_CANCEL;
    }

    // ignore this file and continue on
    log::debug("skipping {}", oldName);
    return RESULT_SKIP;
  }

  if (!aside.isEmpty()) {
    const auto removed = shell::Delete(QFileInfo(aside));

    if (!removed.success()) {
      log::error("failed to remove '{}': {}", newName, removed.toString());

      // a read-only file, a folder or a program that is running: undo the rename
      const auto undone =
          shell::Rename(QFileInfo(newName), QFileInfo(oldName), false);

      if (undone.success()) {
        putBack(aside, newName);

        if (!removeFailed(newName, removed)) {
          log::debug("canceling {}", oldName);
          return RESULT_CANCEL;
        }

        log::debug("skipping {}", oldName);
        return RESULT_SKIP;
      }

      log::error("failed to undo the rename, the replaced file is now '{}': {}", aside,
                 undone.toString());
    }
  }

  // everything worked
  log::debug("successfully renamed {} to {}", oldName, newName);
  return RESULT_OK;
}

FileRenamer::RenameDecision FileRenamer::confirmReplace(const QString& newName)
{
  if (m_flags & REPLACE_ALL) {
    // user wants to silently replace all
    log::debug("user has selected replace all");
    return DECISION_REPLACE;
  } else if (m_flags & REPLACE_NONE) {
    // user wants to silently skip all
    log::debug("user has selected replace none");
    return DECISION_SKIP;
  }

  QString text;

  if (m_flags & HIDE) {
    text =
        QObject::tr("The hidden file \"%1\" already exists. Replace it?").arg(newName);
  } else if (m_flags & UNHIDE) {
    text =
        QObject::tr("The visible file \"%1\" already exists. Replace it?").arg(newName);
  }

  auto buttons = QMessageBox::Yes | QMessageBox::No;
  if (m_flags & MULTIPLE) {
    // only show these buttons when there are multiple files to replace
    buttons |= QMessageBox::YesToAll | QMessageBox::NoToAll | QMessageBox::Cancel;
  }

  const auto answer =
      QMessageBox::question(m_parent, QObject::tr("Replace file?"), text, buttons);

  switch (answer) {
  case QMessageBox::Yes:
    log::debug("user wants to replace");
    return DECISION_REPLACE;

  case QMessageBox::No:
    log::debug("user wants to skip");
    return DECISION_SKIP;

  case QMessageBox::YesToAll:
    log::debug("user wants to replace all");
    // remember the answer
    m_flags |= REPLACE_ALL;
    return DECISION_REPLACE;

  case QMessageBox::NoToAll:
    log::debug("user wants to replace none");
    // remember the answer
    m_flags |= REPLACE_NONE;
    return DECISION_SKIP;

  case QMessageBox::Cancel:  // fall-through
  default:
    log::debug("user wants to cancel");
    return DECISION_CANCEL;
  }
}

bool FileRenamer::removeFailed(const QString& name, const shell::Result& r)
{
  QMessageBox::StandardButtons buttons = QMessageBox::Ok;
  if (m_flags & MULTIPLE) {
    // only show cancel for multiple files
    buttons |= QMessageBox::Cancel;
  }

  const auto answer = QMessageBox::critical(
      m_parent, QObject::tr("File operation failed"),
      QObject::tr("Failed to remove \"%1\": %2").arg(name, r.toString()), buttons);

  if (answer == QMessageBox::Cancel) {
    // user wants to stop
    log::debug("user wants to cancel");
    return false;
  }

  // skip this one and continue
  log::debug("user wants to skip");
  return true;
}

bool FileRenamer::renameFailed(const QString& oldName, const QString& newName,
                               const shell::Result& r)
{
  QMessageBox::StandardButtons buttons = QMessageBox::Ok;
  if (m_flags & MULTIPLE) {
    // only show cancel for multiple files
    buttons |= QMessageBox::Cancel;
  }

  const auto answer =
      QMessageBox::critical(m_parent, QObject::tr("File operation failed"),
                            QObject::tr("Failed to rename file: %1.\r\n\r\n"
                                        "Source:\r\n\"%2\"\r\n\r\n"
                                        "Destination:\r\n\"%3\"")
                                .arg(r.toString(), QDir::toNativeSeparators(oldName),
                                     QDir::toNativeSeparators(newName)),
                            buttons);

  if (answer == QMessageBox::Cancel) {
    // user wants to stop
    log::debug("user wants to cancel");
    return false;
  }

  // skip this one and continue
  log::debug("user wants to skip");
  return true;
}
