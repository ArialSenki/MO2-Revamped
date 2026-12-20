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

#include "overwriteinfodialog.h"
#include <utility.h>
#include "menuutils.h"
#include "fluenticons.h"
#include "fsmodelrelease.h"
#include "mo2foldericonprovider.h"
#include "organizercore.h"
#include "report.h"
#include "shared/util.h"
#include "ui_overwriteinfodialog.h"
#include "utility.h"
#include <QDirIterator>
#include <QFrame>
#include "fluentdialogs.h"
#include "fluentpanels.h"
#include <QHBoxLayout>
#include <QLineEdit>
#include <QToolButton>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QTimer>
#include <QVBoxLayout>
#include <QIcon>
#include <QMessageBox>
#include <QShortcut>
#include <QVariant>
#include <Shlwapi.h>
#include <log.h>

using namespace MOBase;

namespace
{
// the search filters as you type, and the tree has no use for Enter: it must
// not press a dialog button
class SwallowEnter : public QObject
{
public:
  explicit SwallowEnter(QWidget* field) : QObject(field)
  {
    field->installEventFilter(this);
  }

protected:
  bool eventFilter(QObject*, QEvent* event) override
  {
    if (event->type() == QEvent::KeyPress) {
      const int key = static_cast<QKeyEvent*>(event)->key();
      return key == Qt::Key_Return || key == Qt::Key_Enter;
    }
    return false;
  }
};

// a folder takes what's inside it along, and the shell would stop at the rest
QStringList topmostPaths(QStringList paths)
{
  paths.sort(Qt::CaseInsensitive);

  QStringList topmost;
  for (const QString& path : paths) {
    const bool inside = std::any_of(topmost.begin(), topmost.end(), [&](const QString& top) {
      return path.startsWith(top + "/", Qt::CaseInsensitive);
    });
    if (!inside) {
      topmost.append(path);
    }
  }
  return topmost;
}

// the model's name filters for what is typed in the search field
QStringList searchFilters(const QString& text)
{
  const QString pattern = text.trimmed();
  return pattern.isEmpty()
             ? QStringList()
             : QStringList{QLatin1Char('*') + pattern + QLatin1Char('*')};
}

class CenteredOverwriteFileSystemModel final : public QFileSystemModel
{
public:
  explicit CenteredOverwriteFileSystemModel(QObject* parent = nullptr)
      : QFileSystemModel(parent)
  {}

  QVariant headerData(int section, Qt::Orientation orientation,
                      int role = Qt::DisplayRole) const override
  {
    // headings start where their column's text starts, like every other list
    if (orientation == Qt::Horizontal && role == Qt::TextAlignmentRole) {
      return static_cast<int>(
          Qt::AlignLeft | Qt::AlignVCenter);
    }

    const QVariant header = QFileSystemModel::headerData(section, orientation, role);

    // Qt's own English heading, in the capitalization of every other list
    if (role == Qt::DisplayRole && header.toString() == QLatin1String("Date Modified")) {
      return QStringLiteral("Date modified");
    }
    return header;
  }

  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override
  {
    // sizes as in the other lists: left-aligned and in the same units
    if (index.column() == 1) {
      if (role == Qt::TextAlignmentRole) {
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
      }
      if (role == Qt::DisplayRole) {
        const QFileInfo info = fileInfo(index);
        return info.isDir() ? QString() : MOBase::localizedByteSize(info.size());
      }
    }

    // Windows' type names come in the system language, or in English when Qt
    // has no translation; the type column names folders and file extensions
    if (index.column() == 2 && role == Qt::DisplayRole) {
      const QFileInfo info = fileInfo(index);
      if (info.isDir()) {
        return QCoreApplication::translate("OverwriteInfoDialog", "Folder");
      }
      const QString suffix = info.suffix();
      return suffix.isEmpty()
                 ? QCoreApplication::translate("OverwriteInfoDialog", "File")
                 : QCoreApplication::translate("OverwriteInfoDialog", "%1 file")
                       .arg(suffix.toUpper());
    }
    return QFileSystemModel::data(index, role);
  }
};
}  // namespace

OverwriteInfoDialog::OverwriteInfoDialog(ModInfo::Ptr modInfo, QWidget* parent)
    : QDialog(parent), ui(new Ui::OverwriteInfoDialog), m_FileSystemModel(nullptr),
      m_DeleteAction(nullptr), m_RenameAction(nullptr), m_OpenAction(nullptr)
{
  ui->setupUi(this);

  this->setWindowModality(Qt::NonModal);

  m_FileSystemModel = createModel();
  setModInfo(modInfo);
  ui->filesView->setModel(m_FileSystemModel);
  ui->filesView->setRootIndex(m_FileSystemModel->index(modInfo->absolutePath()));
  ui->filesView->setColumnWidth(0, 250);
  ui->explorerButton->setToolTip(
      tr("Open the Overwrite folder in Windows File Explorer."));
    // a regular command button at the heading's right, with the folder glyph
  ui->explorerButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  ui->explorerButton->setIcon(FluentIcons::glyph(0xE838));  // OpenFolderHorizontal


  m_DeleteAction    = new QAction(tr("&Delete…"), ui->filesView);
  m_RenameAction    = new QAction(tr("&Rename"), ui->filesView);
  m_OpenAction      = new QAction(tr("&Open file"), ui->filesView);
  m_NewFolderAction = new QAction(tr("&New folder"), ui->filesView);
  m_NewFolderAction->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/folder.svg"));
  m_RenameAction->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/rename.svg"));
  m_OpenAction->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/files/file.svg"));
  m_DeleteAction->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/remove.svg"));
  m_NewFolderAction->setToolTip(tr("Create a folder inside Overwrite."));
  m_OpenAction->setToolTip(tr("Open the selected file with its associated application."));
  m_RenameAction->setToolTip(tr("Rename the selected file or folder."));
  m_DeleteAction->setToolTip(tr("Move the selected file or folder to the Recycle Bin."));

  new QShortcut(QKeySequence::Delete, this, SLOT(delete_activated()));

  QObject::connect(m_DeleteAction, SIGNAL(triggered()), this, SLOT(deleteTriggered()));
  QObject::connect(m_RenameAction, SIGNAL(triggered()), this, SLOT(renameTriggered()));
  QObject::connect(m_OpenAction, SIGNAL(triggered()), this, SLOT(openTriggered()));
  QObject::connect(m_NewFolderAction, SIGNAL(triggered()), this,
                   SLOT(createDirectoryTriggered()));

  buildFluentLayout();
}

QFileSystemModel* OverwriteInfoDialog::createModel()
{
  auto* model = new CenteredOverwriteFileSystemModel(this);
  model->setIconProvider(mo2FolderIconProvider());
  model->setReadOnly(false);
  model->setNameFilterDisables(false);
  return model;
}

void OverwriteInfoDialog::watchModel(QFileSystemModel* model)
{
  if (m_summaryTimer == nullptr) {
    return;  // cov-exclude: only without the form's layout
  }
  for (auto signal : {&QFileSystemModel::rowsInserted, &QFileSystemModel::rowsRemoved}) {
    connect(model, signal, m_summaryTimer, qOverload<>(&QTimer::start));
  }
  connect(model, &QFileSystemModel::fileRenamed, m_summaryTimer,
          qOverload<>(&QTimer::start));
  // the model loads folders as they open: a match deeper down needs the
  // expansion to go on as each level arrives
  connect(model, &QFileSystemModel::directoryLoaded, m_expandAgain, [this] {
    if (!m_search->text().trimmed().isEmpty()) {
      m_expandAgain->start();
    }
  });
}

void OverwriteInfoDialog::whileUnwatched(const QStringList& paths,
                                         const std::function<void()>& removal)
{
  if (!FsModelRelease::haveSubfolders(paths)) {
    removal();
    return;
  }
  m_FileSelection.clear();
  // nothing to click while there is no model (the window can't close either, see
  // withoutModel()); usable again also when the removal throws
  setEnabled(false);
  const auto enable = qScopeGuard([this] {
    setEnabled(true);
    ui->filesView->setFocus();
  });
  FsModelRelease::withoutModel(ui->filesView, m_FileSystemModel, removal, [this] {
    QFileSystemModel* model = createModel();
    if (m_search != nullptr) {
      model->setNameFilters(searchFilters(m_search->text()));
    }
    watchModel(model);
    model->setRootPath(m_ModInfo->absolutePath());
    return model;
  });
}

void OverwriteInfoDialog::buildFluentLayout()
{
  auto* root = qobject_cast<QVBoxLayout*>(layout());
  if (root == nullptr) {
    return;
  }

  // the intro panel's title and text become the card's header
  ui->overwriteIntroPanel->hide();
  for (QWidget* w : {static_cast<QWidget*>(ui->overwriteIntroPanel),
                     static_cast<QWidget*>(ui->filesView),
                     static_cast<QWidget*>(ui->overwriteContextHint),
                     static_cast<QWidget*>(ui->buttonBox)}) {
    root->removeWidget(w);
  }
  root->setContentsMargins(12, 12, 12, 12);
  root->setSpacing(10);

  auto* card = new QFrame(this);
  card->setObjectName(QStringLiteral("overwriteCard"));
  card->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(card);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto* head = new QHBoxLayout;
  head->setContentsMargins(18, 14, 12, 14);
  head->setSpacing(10);
  auto* names = new QVBoxLayout;
  names->setSpacing(2);
  auto* title = new QLabel(tr("Overwrite"), card);
  title->setObjectName(QStringLiteral("instanceDetailName"));
  m_summary = new QLabel(card);
  m_summary->setObjectName(QStringLiteral("instanceDetailCaption"));
  names->addWidget(title);
  names->addWidget(m_summary);
  head->addLayout(names, 1);
  // what to do with the files: keep them in a mod, or look at them
  m_createMod = new QPushButton(FluentIcons::glyph(0xE8F4), tr("Create mod…"), card);
  m_createMod->setToolTip(tr("Move all files from Overwrite into a new regular mod"));
  m_createMod->setAutoDefault(false);
  m_moveToMod = new QPushButton(FluentIcons::glyph(0xEA3C), tr("Move to a mod…"), card);
  m_moveToMod->setToolTip(tr("Choose a regular mod and move all files from Overwrite into it"));
  m_moveToMod->setAutoDefault(false);
  head->addWidget(m_createMod, 0, Qt::AlignVCenter);
  head->addWidget(m_moveToMod, 0, Qt::AlignVCenter);
  connect(m_createMod, &QPushButton::clicked, this, &OverwriteInfoDialog::createModRequested);
  connect(m_moveToMod, &QPushButton::clicked, this, &OverwriteInfoDialog::moveToModRequested);
  ui->explorerButton->setParent(card);
  head->addWidget(ui->explorerButton, 0, Qt::AlignVCenter);
  ui->explorerButton->show();
  layout->addLayout(head);

  // search, expand and collapse, and emptying everything
  auto* tools = new QFrame(card);
  tools->setObjectName(QStringLiteral("fluentSettingRow"));
  auto* toolsLayout = new QHBoxLayout(tools);
  toolsLayout->setContentsMargins(12, 8, 12, 8);
  toolsLayout->setSpacing(6);
  auto* search = new QLineEdit(tools);
  m_search     = search;
  search->setObjectName(QStringLiteral("instanceFilter"));
  search->setPlaceholderText(tr("Search files"));
  search->setAccessibleName(tr("Search files"));
  search->setClearButtonEnabled(true);
  search->setMaximumWidth(320);
  new SwallowEnter(search);
  // the same in the tree, which ignores Enter and would pass it to a button
  new SwallowEnter(ui->filesView);
  toolsLayout->addWidget(search, 1);
  auto* expand = FluentPanels::iconButton(0xF164, tr("Expand all"), tools);
  auto* collapse = FluentPanels::iconButton(0xF166, tr("Collapse all"), tools);
  toolsLayout->addWidget(expand);
  toolsLayout->addWidget(collapse);
  toolsLayout->addStretch(1);
  m_empty = new QPushButton(FluentIcons::glyph(0xE74D, FluentIcons::Tone::Critical),
                            tr("Empty to Recycle Bin…"), tools);
  m_empty->setAutoDefault(false);
  m_empty->setToolTip(tr("Move everything in Overwrite to the Recycle Bin"));
  toolsLayout->addWidget(m_empty);
  layout->addWidget(tools);
  connect(expand, &QToolButton::clicked, ui->filesView, &QTreeView::expandAll);
  connect(collapse, &QToolButton::clicked, ui->filesView, &QTreeView::collapseAll);
  connect(search, &QLineEdit::textChanged, this, [this](const QString& text) {
    if (m_FileSystemModel == nullptr) {
      return;  // not even during a removal (a stand-in then); the next model reads the field
    }
    const QStringList filters = searchFilters(text);
    m_FileSystemModel->setNameFilters(filters);
    if (!filters.isEmpty()) {
      ui->filesView->expandAll();
    }
  });
  // one pass of the search's expansion per burst of folders (see watchModel())
  auto* expandAgain = new QTimer(this);
  expandAgain->setSingleShot(true);
  expandAgain->setInterval(100);
  connect(expandAgain, &QTimer::timeout, this, [this, search] {
    if (!search->text().trimmed().isEmpty()) {
      ui->filesView->expandAll();
    }
  });
  m_expandAgain = expandAgain;
  connect(m_empty, &QPushButton::clicked, this, &OverwriteInfoDialog::emptyOverwrite);

  auto* files = new QFrame(card);
  files->setObjectName(QStringLiteral("fluentSettingRow"));
  auto* filesLayout = new QVBoxLayout(files);
  filesLayout->setContentsMargins(8, 4, 8, 4);
  ui->filesView->setParent(files);
  ui->filesView->setFrameShape(QFrame::NoFrame);
  filesLayout->addWidget(ui->filesView);
  ui->filesView->show();
  layout->addWidget(files, 1);

  // the hint, as the card's last row with an info glyph
  auto* hint = new QFrame(card);
  hint->setObjectName(QStringLiteral("fluentSettingRow"));
  auto* hintLayout = new QHBoxLayout(hint);
  hintLayout->setContentsMargins(18, 10, 18, 10);
  hintLayout->setSpacing(12);
  auto* glyph = new QLabel(hint);
  glyph->setObjectName(QStringLiteral("instanceRowGlyph"));
  glyph->setFont(FluentIcons::font(16));
  FluentIcons::setGlyph(glyph, 0xE946, 16, FluentIcons::Tone::Muted);
  hintLayout->addWidget(glyph, 0, Qt::AlignTop);
  ui->overwriteContextHint->setParent(hint);
  ui->overwriteContextHint->setObjectName(QStringLiteral("fluentSettingDescription"));
  ui->overwriteContextHint->setWordWrap(true);
  hintLayout->addWidget(ui->overwriteContextHint, 1);
  ui->overwriteContextHint->show();
  layout->addWidget(hint);

  root->addWidget(card, 1);
  root->addWidget(ui->buttonBox);

  // the summary follows what the model sees, a moment after it changes
  auto* timer = new QTimer(this);
  timer->setSingleShot(true);
  timer->setInterval(150);
  connect(timer, &QTimer::timeout, this, &OverwriteInfoDialog::updateSummary);
  m_summaryTimer = timer;
  watchModel(m_FileSystemModel);
  updateSummary();
}

void OverwriteInfoDialog::updateSummary()
{
  // the dialog stays alive between uses; a hidden one counts again when shown
  if (m_summary == nullptr || !m_ModInfo || !isVisible()) {
    return;
  }

  // a huge Overwrite (shader caches, years of logs) stops the count early
  // instead of stalling the window
  constexpr qint64 CountLimit = 20000;
  qint64 files = 0, folders = 0, bytes = 0;
  bool more = false;
  QDirIterator it(m_ModInfo->absolutePath(),
                  QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden |
                      QDir::System,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    if (it.fileInfo().isDir()) {
      ++folders;
    } else if (files >= CountLimit) {
      // "more than N files": only files count towards the limit, and one
      // more file was found past it
      more = true;
      break;
    } else {
      ++files;
      bytes += it.fileInfo().size();
    }
  }

  // the same test as the mod list's Overwrite menu: anything in it
  if (m_createMod != nullptr) {
    m_createMod->setEnabled(files > 0 || folders > 0);
    m_moveToMod->setEnabled(files > 0 || folders > 0);
    m_empty->setEnabled(files > 0 || folders > 0);
  }

  // the same words as the main window's Overwrite card
  if (files == 0 && folders == 0) {
    m_summary->setText(tr("Empty: nothing here belongs outside the mods"));
  } else if (files == 0 && !more) {
    m_summary->setText(tr("Only empty folders, safe to clear"));
  } else {
    const QString size = MOBase::localizedByteSize(bytes);
    if (more) {
      m_summary->setText(tr("More than %1 files, not part of any mod")
                             .arg(QLocale().toString(files)));
      return;
    }
    m_summary->setText(files == 1 ? tr("1 file, %1, not part of any mod").arg(size)
                                  : tr("%1 files, %2, not part of any mod")
                                        .arg(QLocale().toString(files), size));
  }
}

void OverwriteInfoDialog::emptyOverwrite()
{
  if (!m_ModInfo) {
    return;
  }
  const QDir root(m_ModInfo->absolutePath());
  QStringList entries;
  for (const QFileInfo& info :
       root.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden |
                          QDir::System)) {
    entries.append(QDir::toNativeSeparators(info.absoluteFilePath()));
  }
  if (entries.isEmpty()) {
    return;
  }

  FluentContentDialog dlg(
      this, QStringLiteral("OverwriteEmptyDialog"), tr("Empty Overwrite?"),
      tr("Everything in Overwrite goes to the Recycle Bin: %1. Logs and settings that "
         "DLL mods and tools wrote there are gone from the game until you restore "
         "them.\n\nTo keep some files, move them to a mod first.")
          .arg(m_summary != nullptr ? m_summary->text() : QString()));
  auto* recycle = dlg.addButton(tr("Move to Recycle Bin"), true);
  auto* cancel  = dlg.addButton(tr("Cancel"));
  connect(recycle, &QPushButton::clicked, &dlg, &QDialog::accept);
  connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
  dlg.resize(520, dlg.sizeHint().height());
  if (dlg.exec() != QDialog::Accepted) {
    return;
  }

  // MO2 Revamped: shellDelete() deleted for good where there is no Recycle Bin
  // and said yes when a file in use was skipped
  MOShared::ShellRemoveResult removal;
  whileUnwatched(entries, [&] {
    removal = MOShared::shellRemove(entries, true, this);
  });
  if (!removal.removed()) {
    log::error("failed to empty Overwrite, left {} (error {})",
               removal.remaining.join(", "), removal.error);
    if (!removal.aborted) {
      reportError(tr("Some files in Overwrite couldn't be removed. Close programs "
                     "using them and try again."));
    }
  }
  updateSummary();
}

OverwriteInfoDialog::~OverwriteInfoDialog()
{
  delete ui;
}

void OverwriteInfoDialog::showEvent(QShowEvent* e)
{
  const auto& s = Settings::instance();

  s.geometry().restoreGeometry(this);

  if (!s.geometry().restoreState(ui->filesView->header())) {
    ui->filesView->sortByColumn(0, Qt::AscendingOrder);
  }
  QDialog::showEvent(e);
  updateSummary();
}

void OverwriteInfoDialog::done(int r)
{
  auto& s = Settings::instance();

  s.geometry().saveGeometry(this);
  s.geometry().saveState(ui->filesView->header());

  QDialog::done(r);
}

void OverwriteInfoDialog::setModInfo(ModInfo::Ptr modInfo)
{
  m_ModInfo = modInfo;
  // the folder comes back if something removed it
  if (QDir().mkpath(modInfo->absolutePath())) {
    m_FileSystemModel->setRootPath(modInfo->absolutePath());
    updateSummary();
  } else {
    throw MyException(
        tr("mod not found: %1").arg(qUtf8Printable(modInfo->absolutePath())));
  }
}

QStringList OverwriteInfoDialog::selectedPaths() const
{
  QStringList paths;
  for (const QModelIndex& index : ui->filesView->selectionModel()->selectedRows(0)) {
    paths.append(m_FileSystemModel->filePath(index));
  }
  return paths;
}

void OverwriteInfoDialog::deleteFiles(const QStringList& paths)
{
  if (paths.isEmpty()) {
    return;
  }

  const QString message =
      paths.size() == 1
          ? tr("Move \"%1\" to the Recycle Bin?").arg(QFileInfo(paths[0]).fileName())
          : tr("Move the selected files to the Recycle Bin?");

  if (QMessageBox::question(this, tr("Confirm"), message,
                            QMessageBox::Yes | QMessageBox::No,
                            QMessageBox::No) != QMessageBox::Yes) {
    return;
  }

  // what a program removed while the question was open is gone already, and the
  // shell would stop at it
  QStringList left;
  for (const QString& path : paths) {
    const QFileInfo info(path);
    if (info.exists() || info.isSymLink()) {
      left.append(path);
    }
  }

  // MO2 Revamped: shellDelete() deleted for good where there is no Recycle Bin
  // and said yes when a file in use was skipped
  const QStringList targets = topmostPaths(left);
  if (targets.isEmpty()) {
    return;
  }
  MOShared::ShellRemoveResult removal;
  whileUnwatched(targets, [&] {
    removal = MOShared::shellRemove(targets, true, this);
  });
  if (!removal.removed()) {
    log::error("failed to delete {} (error {})", removal.remaining.join(", "),
               removal.error);
    if (!removal.aborted) {
      reportError(tr("Some of the selected files couldn't be removed. Close programs "
                     "using them and try again."));
    }
  }
}

void OverwriteInfoDialog::delete_activated()
{
  if (ui->filesView->hasFocus()) {
    deleteFiles(selectedPaths());
  }
}

void OverwriteInfoDialog::deleteTriggered()
{
  deleteFiles(m_FileSelection);
}

void OverwriteInfoDialog::renameTriggered()
{
  const QModelIndex index = m_FileSystemModel->index(m_FileSelection.value(0));
  if (!index.isValid() || m_FileSystemModel->isReadOnly()) {
    return;
  }

  ui->filesView->edit(index);
}

void OverwriteInfoDialog::openTriggered()
{
  for (const QString& path : m_FileSelection) {
    shell::Open(path);
  }
}

void OverwriteInfoDialog::createDirectoryTriggered()
{
  const QModelIndex selection = m_FileSystemModel->index(m_FileSelection.value(0));
  if (!selection.isValid()) {
    return;
  }

  QModelIndex index =
      m_FileSystemModel->isDir(selection) ? selection : selection.parent();
  index = index.sibling(index.row(), 0);

  QString name = tr("New Folder");
  QString path = m_FileSystemModel->filePath(index).append("/");

  QModelIndex existingIndex = m_FileSystemModel->index(path + name);
  int suffix                = 1;
  while (existingIndex.isValid()) {
    name          = tr("New Folder") + QString::number(suffix++);
    existingIndex = m_FileSystemModel->index(path + name);
  }

  QModelIndex newIndex = m_FileSystemModel->mkdir(index, name);
  if (!newIndex.isValid()) {
    reportError(tr("Failed to create \"%1\"").arg(name));
    return;
  }

  ui->filesView->setCurrentIndex(newIndex);
  ui->filesView->edit(newIndex);
}

void OverwriteInfoDialog::on_explorerButton_clicked()
{
  shell::Explore(m_ModInfo->absolutePath());
}

void OverwriteInfoDialog::on_filesView_customContextMenuRequested(const QPoint& pos)
{
  QItemSelectionModel* selectionModel = ui->filesView->selectionModel();

  // on empty space the menu is for the folder, not for what stayed selected
  if (!ui->filesView->indexAt(pos).isValid()) {
    ui->filesView->selectionModel()->clearSelection();
  }
  m_FileSelection = selectedPaths();

  QMenu menu(ui->filesView);
  menu.setToolTipsVisible(true);

  menu.addAction(m_NewFolderAction);

  bool hasFiles = false;

  for (const QString& path : m_FileSelection) {
    if (QFileInfo(path).isFile()) {
      hasFiles = true;
      break;
    }
  }

  if (selectionModel->hasSelection()) {
    menu.addSeparator();
    if (hasFiles) {
      menu.addAction(m_OpenAction);
    }
    if (m_FileSelection.size() == 1) {
      const QString path = m_FileSelection[0];
      menu.addAction(menuGlyph(MenuGlyphs::Folder), tr("Show in folder"), [path] {
        shell::Explore(path);
      });
      addCopyMenu(&menu, {{tr("Name"), QFileInfo(path).fileName()},
                          {tr("Full path"), nativePath(path)}});
    }
    menu.addAction(m_RenameAction);
    menu.addSeparator();
    menu.addAction(m_DeleteAction);
  } else {
    m_FileSelection = {m_FileSystemModel->rootPath()};
  }

  menu.exec(ui->filesView->viewport()->mapToGlobal(pos));
}
