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

#include "syncoverwritedialog.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "shared/util.h"
#include "ui_syncoverwritedialog.h"

#include <log.h>
#include <report.h>
#include <utility.h>

#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QStringList>

using namespace MOBase;
using namespace MOShared;

SyncOverwriteDialog::SyncOverwriteDialog(const QString& path,
                                         DirectoryEntry* directoryStructure,
                                         const QString& modDirectory, QWidget* parent)
    : TutorableDialog("SyncOverwrite", parent), ui(new Ui::SyncOverwriteDialog),
      m_SourcePath(path), m_DirectoryStructure(directoryStructure),
      m_ModDirectory(modDirectory)
{
  ui->setupUi(this);
  refresh(path);

  QHeaderView* headerView = ui->syncTree->header();
#if QT_VERSION >= QT_VERSION_CHECK(5, 0, 0)
  headerView->setSectionResizeMode(0, QHeaderView::Stretch);
  headerView->setSectionResizeMode(1, QHeaderView::Interactive);
#else
  headerView->setResizeMode(0, QHeaderView::Stretch);
  headerView->setResizeMode(1, QHeaderView::Interactive);
#endif
}

SyncOverwriteDialog::~SyncOverwriteDialog()
{
  delete ui;
}

static void addToComboBox(QComboBox* box, const QString& modDirectory,
                          const QString& name, const QVariant& userData)
{
  // neither Overwrite itself nor the game's own files (data) are mods to move to.
  // MO2 Revamped: nor is anything else without a folder among the mods (DLC and
  // other content MO2 doesn't manage): moving a file there failed
  if (QString::compare(name, "overwrite", Qt::CaseInsensitive) != 0 &&
      QString::compare(name, "data", Qt::CaseInsensitive) != 0 &&
      QFileInfo(modDirectory + "/" + name).isDir()) {
    box->addItem(name, userData);
  }
}

void SyncOverwriteDialog::readTree(const QString& path,
                                   DirectoryEntry* directoryStructure,
                                   QTreeWidgetItem* subTree)
{
  QDir overwrite(path);
  overwrite.setFilter(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
  QDirIterator dirIter(overwrite);
  while (dirIter.hasNext()) {
    dirIter.next();
    QFileInfo fileInfo = dirIter.fileInfo();

    QString file = fileInfo.fileName();
    if (file == "meta.ini") {
      continue;
    }

    QTreeWidgetItem* newItem = new QTreeWidgetItem(subTree, QStringList(file));

    if (fileInfo.isDir()) {
      DirectoryEntry* subDir = directoryStructure->findSubDirectory(ToWString(file));
      if (subDir != nullptr) {
        readTree(fileInfo.absoluteFilePath(), subDir, newItem);
      } else {
        log::error("no directory structure for {}?", file);
        delete newItem;
        newItem = nullptr;
      }
    } else {
      const FileEntryPtr entry = directoryStructure->findFile(ToWString(file));
      QComboBox* combo         = new QComboBox(ui->syncTree);
      combo->addItem(tr("Don't sync"), -1);
      if (entry.get() != nullptr) {
        bool ignore;
        int origin = entry->getOrigin(ignore);
        addToComboBox(combo, m_ModDirectory,
                      ToQString(m_DirectoryStructure->getOriginByID(origin).getName()),
                      origin);
        const auto& alternatives = entry->getAlternatives();
        for (const auto& alt : alternatives) {
          addToComboBox(
              combo, m_ModDirectory,
              ToQString(m_DirectoryStructure->getOriginByID(alt.originID()).getName()),
              alt.originID());
        }
        combo->setCurrentIndex(combo->count() - 1);
      } else {
        combo->setCurrentIndex(0);
      }
      ui->syncTree->setItemWidget(newItem, 1, combo);
    }
    if (newItem != nullptr) {
      subTree->addChild(newItem);
    }
  }
}

void SyncOverwriteDialog::refresh(const QString& path)
{
  QTreeWidgetItem* rootItem = new QTreeWidgetItem(ui->syncTree, QStringList(tr("Overwrite")));
  readTree(path, m_DirectoryStructure, rootItem);
  ui->syncTree->addTopLevelItem(rootItem);
  ui->syncTree->expandAll();
}

void SyncOverwriteDialog::applyTo(QTreeWidgetItem* item, const QString& path,
                                  const QString& modDirectory)
{
  for (int i = 0; i < item->childCount(); ++i) {
    QTreeWidgetItem* child = item->child(i);
    QString filePath;
    if (path.length() != 0) {
      filePath = path + "/" + child->text(0);
    } else {
      filePath = child->text(0);
    }
    if (child->childCount() != 0) {
      applyTo(child, filePath, modDirectory);
    } else {
      QComboBox* comboBox =
          qobject_cast<QComboBox*>(ui->syncTree->itemWidget(child, 1));
      if (comboBox != nullptr) {
        int originID =
            comboBox->itemData(comboBox->currentIndex(), Qt::UserRole).toInt();
        if (originID != -1) {
          FilesOrigin& origin = m_DirectoryStructure->getOriginByID(originID);
          QString source      = m_SourcePath + "/" + filePath;
          QString destination =
              modDirectory + "/" + ToQString(origin.getName()) + "/" + filePath;
          // the mod's copy only goes to the Recycle Bin once the new file is in
          // place; a failure puts it back, and each error names where the file is
          const auto move = [this](const QString& from, const QString& to) {
            if (QFile::rename(from, to)) {
              return true;
            }
            reportError(tr("failed to move %1 to %2").arg(from).arg(to));
            return false;
          };

          // MO2 Revamped: a mod that has the file only inside its archive may
          // not have the folder yet, and the move failed
          if (QDir(modDirectory + "/" + ToQString(origin.getName())).exists()) {
            QDir().mkpath(QFileInfo(destination).absolutePath());
          }

          const bool hadCopy = QFile::exists(destination);
          // MO2 Revamped: a .mo2old left from an earlier sync that couldn't be
          // removed blocked this file for good; it's left alone and a free name
          // is taken instead
          QString oldCopy = destination + ".mo2old";
          for (int n = 2; QFileInfo::exists(oldCopy) && n < 1000; ++n) {
            oldCopy = destination + QString(".mo2old%1").arg(n);
          }

          if (hadCopy && !move(destination, oldCopy)) {
            // both files are still where they were
          } else if (!move(source, destination)) {
            if (hadCopy) {
              move(oldCopy, destination);
            }
          } else if (hadCopy &&
                     // MO2 Revamped: shellDelete() deleted for good where there is
                     // no Recycle Bin and said yes when the file was skipped
                     !shellRemove(QStringList{oldCopy}, true, this).removed()) {
            reportError(tr("failed to remove %1").arg(oldCopy));
          }
        }
      }
    }
  }

  QDir dir(m_SourcePath + "/" + path);
  if ((path.length() > 0) && (dir.count() == 2)) {
    // only this folder: rmpath() would go on to empty parents, Overwrite included
    QDir(m_SourcePath).rmdir(path);
  }
}

void SyncOverwriteDialog::apply(const QString& modDirectory)
{
  applyTo(ui->syncTree->topLevelItem(0), "", modDirectory);
}
