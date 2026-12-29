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

#include "transfersavesdialog.h"

#include "fluenticons.h"
#include "fluentpanels.h"
#include "iplugingame.h"
#include "isavegame.h"
#include "savegameinfo.h"
#include "ui_transfersavesdialog.h"
#include <log.h>
#include <utility.h>

#include <QDateTime>
#include <QGroupBox>
#include <QScrollArea>
#include <QHBoxLayout>
#include <QLocale>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFlags>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QStringList>
#include <QUuid>
#include <QtDebug>

using namespace MOBase;
using namespace MOShared;

TransferSavesDialog::TransferSavesDialog(const Profile& profile,
                                         IPluginGame const* gamePlugin, QWidget* parent)
    : TutorableDialog("TransferSaves", parent), ui(new Ui::TransferSavesDialog),
      m_Profile(profile), m_GamePlugin(gamePlugin)
{
  ui->setupUi(this);
  ui->label_2->setText(tr("Characters for profile %1").arg(m_Profile.name()));
  buildFluentLayout();

  refreshGlobalSaves();
  refreshLocalSaves();
  refreshGlobalCharacters();
  refreshLocalCharacters();
}

void TransferSavesDialog::buildFluentLayout()
{
  // the arrows column goes: each card has its own commands under its lists,
  // the characters show how many saves they have and when the last one was
  // made, and each card opens its folder
  ui->transferActionsPanel->hide();
  const auto setUp = [this](QGroupBox* panel, QLabel* heading, QListWidget* characters,
                            QListWidget* saves, QPushButton* copy, QPushButton* move,
                            const QString& folderTip, std::function<QString()> folder) {
    panel->setProperty("fluentCard", true);
    characters->setItemDelegate(new FluentPanels::RowDelegate(characters, 52, 24));
    characters->setMouseTracking(true);
    // Keep at least one complete character row and one file visible. Both
    // lists can scroll independently before the whole workspace needs to.
    characters->setMinimumHeight(64);
    saves->setMinimumHeight(42);
    for (auto* list : {characters, saves}) {
      auto policy = list->sizePolicy();
      policy.setVerticalPolicy(QSizePolicy::Ignored);
      policy.setVerticalStretch(1);
      list->setSizePolicy(policy);
    }
    characters->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    characters->setFrameShape(QFrame::NoFrame);
    saves->setFrameShape(QFrame::NoFrame);

    auto* layout = qobject_cast<QVBoxLayout*>(panel->layout());
    if (layout == nullptr) {
      return;  // cov-exclude: both cards of the form have a vertical layout
    }
    layout->setContentsMargins(12, 6, 12, 6);
    layout->setSpacing(5);
    // the heading gets the folder button at its right
    const int index = layout->indexOf(heading);
    if (index >= 0) {
      layout->removeWidget(heading);
      auto* row = new QHBoxLayout;
      row->addWidget(heading, 1);
      auto* open = FluentPanels::iconButton(0xE838, folderTip, panel);
      connect(open, &QToolButton::clicked, this, [folder] {
        shell::Explore(folder());
      });
      row->addWidget(open);
      layout->insertLayout(index, row);
    }

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    for (QPushButton* button : {copy, move}) {
      button->setParent(panel);
      button->setAutoDefault(false);
      buttons->addWidget(button, 1);
      button->show();
    }
    layout->addLayout(buttons);
  };

  ui->copyToLocalBtn->setText(tr("Copy to the profile"));
  ui->copyToLocalBtn->setIcon(FluentIcons::glyph(0xE8C8));
  ui->moveToLocalBtn->setText(tr("Move to the profile"));
  ui->moveToLocalBtn->setIcon(FluentIcons::glyph(0xE8DE));
  ui->copyToGlobalBtn->setText(tr("Copy to the game"));
  ui->copyToGlobalBtn->setIcon(FluentIcons::glyph(0xE8C8));
  ui->moveToGlobalBtn->setText(tr("Move to the game"));
  ui->moveToGlobalBtn->setIcon(FluentIcons::glyph(0xE8DE));

  setUp(ui->globalSavesPanel, ui->label, ui->globalCharacterList, ui->globalSavesList,
        ui->copyToLocalBtn, ui->moveToLocalBtn, tr("Open the game's save folder"), [this] {
          return m_GamePlugin->savesDirectory().absolutePath();
        });
  setUp(ui->profileSavesPanel, ui->label_2, ui->localCharacterList, ui->localSavesList,
        ui->copyToGlobalBtn, ui->moveToGlobalBtn, tr("Open the profile's save folder"),
        [this] {
          return m_Profile.savePath();
        });

  // Preserve the two cards' layout minima on short screens. Keep the
  // safety note and Close outside the scrolling region.
  auto* root = ui->transferSavesMainLayout;
  root->setSpacing(10);
  auto* cards = new QWidget;
  auto* workspace = ui->transferSavesWorkspaceLayout;
  root->removeItem(workspace);
  workspace->setContentsMargins(0, 0, 0, 0);
  cards->setLayout(workspace);
  auto* scroll = new QScrollArea(this);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setWidget(cards);
  root->insertWidget(root->count() - 1, scroll, 1);
}

TransferSavesDialog::~TransferSavesDialog()
{
  delete ui;
}

void TransferSavesDialog::refreshGlobalSaves()
{
  refreshSaves(m_GlobalSaves, m_GamePlugin->savesDirectory().absolutePath());
}

void TransferSavesDialog::refreshLocalSaves()
{
  refreshSaves(m_LocalSaves, m_Profile.savePath());
}

void TransferSavesDialog::refreshGlobalCharacters()
{
  refreshCharacters(m_GlobalSaves, ui->globalCharacterList, ui->copyToLocalBtn,
                    ui->moveToLocalBtn);
}

void TransferSavesDialog::refreshLocalCharacters()
{
  refreshCharacters(m_LocalSaves, ui->localCharacterList, ui->copyToGlobalBtn,
                    ui->moveToGlobalBtn);
}

bool TransferSavesDialog::testOverwrite(OverwriteMode& overwriteMode,
                                        const QString& destinationFile)
{
  QMessageBox::StandardButton res =
      overwriteMode == OVERWRITE_YES ? QMessageBox::Yes : QMessageBox::No;
  if (overwriteMode == OVERWRITE_ASK) {
    res = QMessageBox::question(this, tr("Overwrite"),
                                tr("Overwrite the file \"%1\"?").arg(destinationFile),
                                QMessageBox::Yes | QMessageBox::No |
                                    QMessageBox::YesToAll | QMessageBox::NoToAll,
                                QMessageBox::No);
    if (res == QMessageBox::YesToAll) {
      overwriteMode = OVERWRITE_YES;
      res           = QMessageBox::Yes;
    } else if (res == QMessageBox::NoToAll) {
      overwriteMode = OVERWRITE_NO;
      res           = QMessageBox::No;
    }
  }
  return res == QMessageBox::Yes;
}

void TransferSavesDialog::on_moveToLocalBtn_clicked()
{
  QString character = ui->globalCharacterList->currentItem()->text();
  if (transferCharacters(
          character, tr("Move all saves of character \"%1\" to the profile?"), m_GamePlugin->savesDirectory(),
          m_GlobalSaves[character], m_Profile.savePath(),
          [this](const QString& source, const QString& destination) -> bool {
            return shellMove(source, destination, true, this);
          },
          "Failed to move {} to {}")) {
    refreshGlobalSaves();
    refreshGlobalCharacters();
    refreshLocalSaves();
    refreshLocalCharacters();
  }
}

void TransferSavesDialog::on_copyToLocalBtn_clicked()
{
  QString character = ui->globalCharacterList->currentItem()->text();
  if (transferCharacters(
          character, tr("Copy all saves of character \"%1\" to the profile?"), m_GamePlugin->savesDirectory(),
          m_GlobalSaves[character], m_Profile.savePath(),
          [this](const QString& source, const QString& destination) -> bool {
            return shellCopy(source, destination, true, this);
          },
          "Failed to copy {} to {}")) {
    refreshLocalSaves();
    refreshLocalCharacters();
  }
}

void TransferSavesDialog::on_moveToGlobalBtn_clicked()
{
  QString character = ui->localCharacterList->currentItem()->text();
  if (transferCharacters(
          character,
          tr("Move all saves of character \"%1\" to the game's save folder? The game "
             "may number its saves differently afterwards."),
          m_Profile.savePath(),
          m_LocalSaves[character], m_GamePlugin->savesDirectory().absolutePath(),
          [this](const QString& source, const QString& destination) -> bool {
            return shellMove(source, destination, true, this);
          },
          "Failed to move {} to {}")) {
    refreshGlobalSaves();
    refreshGlobalCharacters();
    refreshLocalSaves();
    refreshLocalCharacters();
  }
}

void TransferSavesDialog::on_copyToGlobalBtn_clicked()
{
  QString character = ui->localCharacterList->currentItem()->text();
  if (transferCharacters(
          character,
          tr("Copy all saves of character \"%1\" to the game's save folder? The game "
             "may number its saves differently afterwards."),
          m_Profile.savePath(),
          m_LocalSaves[character], m_GamePlugin->savesDirectory().absolutePath(),
          [this](const QString& source, const QString& destination) -> bool {
            return shellCopy(source, destination, true, this);
          },
          "Failed to copy {} to {}")) {
    refreshGlobalSaves();
    refreshGlobalCharacters();
  }
}

void TransferSavesDialog::on_doneButton_clicked()
{
  close();
}

void TransferSavesDialog::on_globalCharacterList_currentTextChanged(
    const QString& currentText)
{
  ui->globalSavesList->clear();
  // sadly this can get called while we're resetting the list, with an invalid
  // name, so we have to check.
  SaveCollection::const_iterator saveList = m_GlobalSaves.find(currentText);
  if (saveList != m_GlobalSaves.end()) {
    for (SaveListItem const& save : saveList->second) {
      ui->globalSavesList->addItem(QFileInfo(save->getFilepath()).fileName());
    }
  }
}

void TransferSavesDialog::on_localCharacterList_currentTextChanged(
    const QString& currentText)
{
  ui->localSavesList->clear();
  // sadly this can get called while we're resetting the list, with an invalid
  // name, so we have to check.
  SaveCollection::const_iterator saveList = m_LocalSaves.find(currentText);
  if (saveList != m_LocalSaves.end()) {
    for (SaveListItem const& save : saveList->second) {
      ui->localSavesList->addItem(QFileInfo(save->getFilepath()).fileName());
    }
  }
}

void TransferSavesDialog::refreshSaves(SaveCollection& saveCollection,
                                       QString const& savedir)
{
  saveCollection.clear();

  auto saves = m_GamePlugin->listSaves(savedir);
  std::sort(saves.begin(), saves.end(), [](auto const& lhs, auto const& rhs) {
    return lhs->getCreationTime() > rhs->getCreationTime();
  });

  for (auto& save : saves) {
    saveCollection[save->getSaveGroupIdentifier()].push_back(save);
  }
}

void TransferSavesDialog::refreshCharacters(const SaveCollection& saveCollection,
                                            QListWidget* charList, QPushButton* copy,
                                            QPushButton* move)
{
  charList->clear();
  for (SaveCollection::value_type const& val : saveCollection) {
    auto* item = new QListWidgetItem(val.first, charList);
    // how many saves and the newest one, below the name (Fluent rows)
    const auto& saves = val.second;
    QString caption = saves.size() == 1
                          ? tr("1 save")
                          : tr("%1 saves").arg(static_cast<qulonglong>(saves.size()));
    if (!saves.empty()) {
      caption += QStringLiteral(" · ") +
                 QLocale().toString(saves.front()->getCreationTime().toLocalTime(),
                                    QLocale::ShortFormat);
    }
    item->setData(FluentPanels::CaptionRole, caption);
    item->setIcon(FluentIcons::glyph(0xE77B));
  }
  if (charList->count() > 0) {
    charList->setCurrentRow(0);
    copy->setEnabled(true);
    move->setEnabled(true);
  } else {
    copy->setEnabled(false);
    move->setEnabled(false);
  }
}

bool TransferSavesDialog::transferCharacters(
    QString const& character, QString const& message, QDir const& sourceDirectory,
    SaveList& saves, QDir const& destination,
    const std::function<bool(const QString&, const QString&)>& method,
    std::format_string<QString, QString> errmsg)
{
  if (QMessageBox::question(this, tr("Confirm"), message.arg(character),
                            QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
    return false;
  }

  OverwriteMode overwriteMode = OVERWRITE_ASK;
  int failed                  = 0;

  for (SaveListItem const& save : saves) {
    for (QString source : save->allFiles()) {
      QFileInfo sourceFile(source);
      QString destinationFile(
          destination.absoluteFilePath(sourceDirectory.relativeFilePath(source)));

      // If the file is already there, let them skip (or not). Preserve it
      // beside the destination until the new transfer succeeds so a failed
      // copy or move cannot destroy the previous save.
      QString backupFile;
      if (QFile::exists(destinationFile)) {
        if (!testOverwrite(overwriteMode, destinationFile)) {
          continue;
        }

        backupFile = destinationFile + ".mo2-transfer-backup-" +
                     QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (QFile::exists(backupFile) ||
            !QFile::rename(destinationFile, backupFile)) {
          log::error("Failed to preserve existing save before transfer: {}",
                     destinationFile);
          ++failed;
          continue;
        }
      }

      // Windows reports success when its dialog skipped the file; the previous
      // save only goes once the new one has arrived whole
      const qint64 sourceSize = sourceFile.size();
      const bool transferred  = method(sourceFile.absoluteFilePath(), destinationFile) &&
                               QFileInfo(destinationFile).exists() &&
                               QFileInfo(destinationFile).size() == sourceSize;
      if (!transferred) {
        if (!backupFile.isEmpty()) {
          if (QFile::exists(destinationFile) && !QFile::remove(destinationFile)) {
            log::error(
                "Failed to remove incomplete transfer {}; previous save is preserved at {}",
                destinationFile, backupFile);
          } else if (!QFile::rename(backupFile, destinationFile)) {
            log::error("Failed to restore previous save {}; backup remains at {}",
                       destinationFile, backupFile);
          }
        } else if (QFile::exists(destinationFile) &&
                   !QFile::remove(destinationFile)) {
          log::error("Failed to remove incomplete transfer: {}", destinationFile);
        }
        log::error(errmsg, sourceFile.absoluteFilePath(), std::move(destinationFile));
        ++failed;
        continue;
      }

      if (!backupFile.isEmpty() && !QFile::remove(backupFile)) {
        log::error("Transfer succeeded but could not remove save backup: {}",
                   backupFile);
      }
    }
  }
  if (failed > 0) {
    QMessageBox::warning(this, tr("Transfer saves"),
                         tr("%1 file(s) could not be transferred, usually because a "
                            "program had them open. The log has the details.")
                             .arg(failed));
  }
  return true;
}
