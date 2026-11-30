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

#include "modinfodialog.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentperf.h"
#include "fluentnavigation.h"
#include "fluentpanels.h"
#include "nexusinterface.h"
#include "profile.h"
#include "modinfodialogcategories.h"
#include "modinfodialogconflicts.h"
#include "modinfodialogesps.h"
#include "modinfodialogfiletree.h"
#include "modinfodialogimages.h"
#include "modinfodialognexus.h"
#include "modinfodialogtextfiles.h"
#include "modlist.h"
#include "modlistview.h"
#include "organizercore.h"
#include "game_features.h"
#include "plugincontainer.h"
#include <gameplugins.h>
#include "shared/directoryentry.h"
#include "shared/filesorigin.h"
#include "mainwindow.h"
#include "ui_modinfodialog.h"
#include <filesystem>
#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QGuiApplication>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QTabBar>
#include <QTextEdit>
#include <QToolButton>
#include <QUrl>

using namespace MOBase;
using namespace MOShared;
namespace fs = std::filesystem;

const int max_scan_for_context_menu = 50;

bool canPreviewFile(const PluginContainer& pluginContainer, bool isArchive,
                    const QString& filename)
{
  const auto ext = QFileInfo(filename).suffix().toLower();
  return pluginContainer.previewGenerator().previewSupported(ext, isArchive);
}

bool isExecutableFilename(const QString& filename)
{
  static const std::set<QString> exeExtensions = {"exe", "cmd", "bat"};

  const auto ext = QFileInfo(filename).suffix().toLower();

  return exeExtensions.contains(ext);
}

bool canRunFile(bool isArchive, const QString& filename)
{
  // can run executables that are not archives
  return !isArchive && isExecutableFilename(filename);
}

bool canOpenFile(bool isArchive, const QString& filename)
{
  // can open non-executables that are not archives
  return !isArchive && !isExecutableFilename(filename);
}

bool canExploreFile(bool isArchive, const QString&)
{
  // can explore anything as long as it's not in an archive
  return !isArchive;
}

bool canHideFile(bool isArchive, const QString& filename)
{
  if (isArchive) {
    // can't hide files from archives
    return false;
  }

  if (filename.endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive)) {
    // already hidden
    return false;
  }

  return true;
}

bool canUnhideFile(bool isArchive, const QString& filename)
{
  if (isArchive) {
    // can't unhide files from archives
    return false;
  }

  if (!filename.endsWith(ModInfo::s_HiddenExt, Qt::CaseInsensitive)) {
    // already visible
    return false;
  }

  return true;
}

FileRenamer::RenameResults hideFile(FileRenamer& renamer, const QString& oldName)
{
  const QString newName = oldName + ModInfo::s_HiddenExt;
  return renamer.rename(oldName, newName);
}

FileRenamer::RenameResults unhideFile(FileRenamer& renamer, const QString& oldName)
{
  QString newName = oldName.left(oldName.length() - ModInfo::s_HiddenExt.length());
  return renamer.rename(oldName, newName);
}

FileRenamer::RenameResults restoreHiddenFilesRecursive(FileRenamer& renamer,
                                                       const QString& targetDir)
{
  FileRenamer::RenameResults results = FileRenamer::RESULT_OK;
  QDir currentDir                    = targetDir;
  for (QString hiddenFile :
       currentDir.entryList((QStringList() << "*" + ModInfo::s_HiddenExt),
                            QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot)) {

    QString oldName = currentDir.absoluteFilePath(hiddenFile);
    QString newName = oldName.left(oldName.length() - ModInfo::s_HiddenExt.length());

    auto partialResult = renamer.rename(oldName, newName);

    if (partialResult == FileRenamer::RESULT_CANCEL) {
      return FileRenamer::RESULT_CANCEL;
    }

    if (partialResult == FileRenamer::RESULT_SKIP) {
      results = FileRenamer::RESULT_SKIP;
    }
  }

  for (QString dirName : currentDir.entryList(QDir::AllDirs | QDir::NoDotAndDotDot)) {

    const QString dirPath = currentDir.absoluteFilePath(dirName);
    // recurse on childrend directories
    auto partialResult = restoreHiddenFilesRecursive(renamer, dirPath);

    if (partialResult == FileRenamer::RESULT_CANCEL) {
      return FileRenamer::RESULT_CANCEL;
    }

    if (partialResult == FileRenamer::RESULT_SKIP) {
      results = FileRenamer::RESULT_SKIP;
    }
  }
  return results;
}

ModInfoDialog::TabInfo::TabInfo(std::unique_ptr<ModInfoDialogTab> tab)
    : tab(std::move(tab)), realPos(-1), widget(nullptr)
{}

bool ModInfoDialog::TabInfo::isVisible() const
{
  return (realPos != -1);
}

ModInfoDialog::ModInfoDialog(OrganizerCore& core, PluginContainer& plugin,
                             ModInfo::Ptr mod, ModListView* modListView,
                             QWidget* parent)
    : TutorableDialog("ModInfoDialog", parent), ui(new Ui::ModInfoDialog), m_core(core),
      m_plugin(plugin), m_modListView(modListView), m_initialTab(ModInfoTabIDs::None),
      m_arrangingTabs(false)
{
  FluentPerf::Timer perf("ModInfoDialog");
  // the Nexus tab's web view and the image previews stay on this window, see
  // keepRhiContentInside()
  FluentDialogs::keepRhiContentInside(this);
  ui->setupUi(this);
  perf.lap("setupUi");
  // MO2 Revamped: set here by resource path, which the glyph table knows; the
  // .ui files no longer point at 2.5.2's pictures
  ui->activateESP->setIcon(FluentIcons::icon(QStringLiteral(":/MO/gui/next")));
  ui->deactivateESP->setIcon(FluentIcons::icon(QStringLiteral(":/MO/gui/previous")));
  ui->refresh->setIcon(FluentIcons::icon(QStringLiteral(":/MO/gui/refresh")));
  ui->visitNexus->setIcon(
      FluentIcons::icon(QStringLiteral(":/MO/gui/resources/internet-web-browser.png")));
  ui->track->setIcon(FluentIcons::icon(QStringLiteral(":/MO/gui/tracked")));
  ui->tabWidget->setTabIcon(
      ui->tabWidget->indexOf(ui->tabNexus),
      FluentIcons::icon(QStringLiteral(":/MO/gui/resources/internet-web-browser.png")));
  LCDNumber::useFrames(this);

  // All nine information tabs should remain readable without Qt's tiny
  // tab-scrolling buttons clipping the first and last labels.
  setMinimumSize(960, 620);
  resize(1060, 700);
  ui->tabWidget->tabBar()->setUsesScrollButtons(false);
  ui->tabWidget->tabBar()->setElideMode(Qt::ElideNone);

  // Fluent v4: the pages are listed on the left, like Windows 11 Settings;
  // reAddTabs() and setTabsColors() keep the list in step
    FluentNavigation::attach(ui->tabWidget, [](int, QWidget* page) -> char16_t {
    static const std::pair<const char*, char16_t> glyphs[] = {
        {"tabText", 0xE8A5},        // Document
        {"tabIni", 0xE70F},         // Edit
        {"tabImages", 0xEB9F},      // Photo
        {"tabESPs", 0xE8FD},        // BulletedList
        {"tabConflicts", 0xE7BA},   // Warning
        {"tabCategories", 0xE8EC},  // Tag
        {"tabNexus", 0xE774},       // Globe
        {"tabNotes", 0xE70B},       // QuickNote
        {"tabFiles", 0xE8B7},       // Folder
    };
    for (const auto& [name, glyph] : glyphs) {
      if (page != nullptr && page->objectName() == QLatin1String(name)) {
        return glyph;
      }
    }
    return 0xE915;
  });
  FluentNavigation::setHeader(ui->tabWidget, ui->modInfoHeader);
  buildFluentPages();
  // MO2 Revamped: never more than the screen it opens on (1366x768 at 125% is
  // about 1093x614): the minimum pushed Close and Next off it
  {
    QSize minimum(1200, 620);
    if (const QScreen* s = screen()) {
      const QSize avail = s->availableGeometry().size() - QSize(32, 48);
      minimum           = minimum.boundedTo(avail);
    }
    setMinimumSize(minimum);
  }
  resize(1300, 720);

  perf.lap("navigation");

  {
    auto* sc = new QShortcut(QKeySequence::Delete, this);
    connect(sc, &QShortcut::activated, [&] {
      onDeleteShortcut();
    });
  }
  {
    auto* next = new QShortcut(QKeySequence::MoveToNextPage, this);
    connect(next, &QShortcut::activated, [&] {
      onNextMod();
    });
    auto* previous = new QShortcut(QKeySequence::MoveToPreviousPage, this);
    connect(previous, &QShortcut::activated, [&] {
      onPreviousMod();
    });

    // in a multi-line editor these keys scroll the text
    connect(qApp, &QApplication::focusChanged, next, [next, previous](QWidget*, QWidget* now) {
      const bool multiLine =
          qobject_cast<QPlainTextEdit*>(now) != nullptr || qobject_cast<QTextEdit*>(now) != nullptr;
      next->setEnabled(!multiLine);
      previous->setEnabled(!multiLine);
    });
  }

  setMod(mod);
  perf.lap("setMod");
  createTabs();
  perf.lap("createTabs");

  // the card's facts and link follow what the Nexus page edits
  for (QLineEdit* field :
       std::initializer_list<QLineEdit*>{ui->modID, ui->version, ui->customURL}) {
    connect(field, &QLineEdit::editingFinished, this, &ModInfoDialog::updateModCard);
  }
  connect(ui->hasCustomURL, &QCheckBox::toggled, this, &ModInfoDialog::updateModCard);

  connect(ui->tabWidget, &QTabWidget::currentChanged, [&] {
    onTabSelectionChanged();
  });
  connect(ui->tabWidget->tabBar(), &QTabBar::tabMoved, [&] {
    onTabMoved();
  });
  ui->close->setMinimumWidth(102);
  layout()->setContentsMargins(16, 16, 16, 12);
  // the Conflicts tables take the page's whole width, as the other pages
  for (QLayout* pageLayout : {ui->tab->layout(), ui->tab_2->layout(), ui->widget->layout()}) {
    if (pageLayout != nullptr) {
      pageLayout->setContentsMargins(0, pageLayout == ui->widget->layout() ? 0 : 8, 0, 0);
    }
  }
  connect(ui->close, &QPushButton::clicked, [&] {
    onCloseButton();
  });
  connect(ui->previousMod, &QPushButton::clicked, [&] {
    onPreviousMod();
  });
  connect(ui->nextMod, &QPushButton::clicked, [&] {
    onNextMod();
  });
}

ModInfoDialog::~ModInfoDialog() = default;

template <class T>
std::unique_ptr<ModInfoDialogTab> createTab(ModInfoDialog& d, ModInfoTabIDs id)
{
  return std::make_unique<T>(ModInfoDialogTabContext(
      d.m_core, d.m_plugin, &d, d.ui.get(), id, d.m_mod, d.getOrigin()));
}

void ModInfoDialog::createTabs()
{
  m_tabs.clear();

  m_tabs.push_back(createTab<TextFilesTab>(*this, ModInfoTabIDs::TextFiles));
  m_tabs.push_back(createTab<IniFilesTab>(*this, ModInfoTabIDs::IniFiles));
  m_tabs.push_back(createTab<ImagesTab>(*this, ModInfoTabIDs::Images));
  m_tabs.push_back(createTab<ESPsTab>(*this, ModInfoTabIDs::Esps));
  m_tabs.push_back(createTab<ConflictsTab>(*this, ModInfoTabIDs::Conflicts));
  m_tabs.push_back(createTab<CategoriesTab>(*this, ModInfoTabIDs::Categories));
  m_tabs.push_back(createTab<NexusTab>(*this, ModInfoTabIDs::Nexus));
  m_tabs.push_back(createTab<NotesTab>(*this, ModInfoTabIDs::Notes));
  m_tabs.push_back(createTab<FileTreeTab>(*this, ModInfoTabIDs::Filetree));

  // check for tabs in the ui not having a corresponding tab in the list
  int count = ui->tabWidget->count();
  if (count < 0 || count > static_cast<int>(m_tabs.size())) {
    log::error("mod info dialog has more tabs than expected");
    count = static_cast<int>(m_tabs.size());
  }

  // for each tab in the widget; connects the widgets with the tab objects
  //
  for (int i = 0; i < count; ++i) {
    auto& tabInfo = m_tabs[static_cast<std::size_t>(i)];

    // remembering tab information so tabs can be removed and re-added
    tabInfo.widget  = ui->tabWidget->widget(i);
    tabInfo.caption = ui->tabWidget->tabText(i);
    tabInfo.icon    = ui->tabWidget->tabIcon(i);

    connect(tabInfo.tab.get(), &ModInfoDialogTab::originModified, [this](int originID) {
      onOriginModified(originID);
    });

    connect(tabInfo.tab.get(), &ModInfoDialogTab::modOpen, [&](const QString& name) {
      if (!tryClose()) {
        return;
      }
      leaveMod();
      setMod(name);
      update();
    });

    connect(tabInfo.tab.get(), &ModInfoDialogTab::hasDataChanged, [&] {
      setTabsColors();
    });

    connect(tabInfo.tab.get(), &ModInfoDialogTab::wantsFocus,
            [&, id = tabInfo.tab->tabID()] {
              switchToTab(id);
            });
  }
}

int ModInfoDialog::exec()
{
  FluentPerf::Timer perf("ModInfoDialog::exec");
  GeometrySaver gs(Settings::instance(), this);
  restoreState();
  perf.lap("restore");

  // whether to select the first tab; if the main window requested a specific
  // tab, it is selected when encountered in update()
  const auto noCustomTabRequested = (m_initialTab == ModInfoTabIDs::None);
  const auto requestedTab         = m_initialTab;

  update(true);
  perf.lap("update");

  if (noCustomTabRequested) {
    m_core.settings().widgets().restoreIndex(ui->tabWidget);
    leaveEmptyListPage();
  }
  perf.lap("restoreIndex");

  const int r = TutorableDialog::exec();
  saveState();
  leaveMod();

  return r;
}

void ModInfoDialog::leaveEmptyListPage()
{
  // these only list what the mod has, so without anything they'd open on a blank
  // page; Notes and the like stay, since they're there to be filled in
  const auto* current = ui->tabWidget->currentWidget();

  for (const auto& tabInfo : m_tabs) {
    if (tabInfo.widget != current) {
      continue;
    }

    const auto id        = tabInfo.tab->tabID();
    const bool listsOnly = id == ModInfoTabIDs::TextFiles || id == ModInfoTabIDs::IniFiles ||
                           id == ModInfoTabIDs::Images || id == ModInfoTabIDs::Esps ||
                           id == ModInfoTabIDs::Conflicts;
    if (!listsOnly || tabInfo.tab->hasData()) {
      return;
    }
  }

  for (int i = 0; i < ui->tabWidget->count(); ++i) {
    for (const auto& tabInfo : m_tabs) {
      if (tabInfo.widget == ui->tabWidget->widget(i) && tabInfo.tab->hasData()) {
        ui->tabWidget->setCurrentIndex(i);
        // set after the change, which clears it: the page the user chose stays
        // the saved one
        m_tabMovedAutomatically = true;
        return;
      }
    }
  }
}

void ModInfoDialog::leaveMod()
{
  // whoever opened the dialog only knows the mod it started with
  m_mod->saveMeta();

  const auto index = ModInfo::getIndex(m_mod->name());
  if (index != UINT_MAX) {
    m_mod->diskContentModified();
    m_core.modList()->notifyChange(static_cast<int>(index));
  }
}

void ModInfoDialog::setMod(ModInfo::Ptr mod)
{
  Q_ASSERT(mod);
  m_mod = mod;

  // resetting the first activation flag so selecting tabs will trigger it
  // again
  for (auto& tabInfo : m_tabs) {
    tabInfo.tab->resetFirstActivation();
  }
}

void ModInfoDialog::setMod(const QString& name)
{
  unsigned int index = ModInfo::getIndex(name);
  if (index == UINT_MAX) {
    log::error("failed to resolve mod name {}", name);
    return;
  }

  auto mod = ModInfo::getByIndex(index);
  if (!mod) {
    log::error("mod by index {} is null", index);
    return;
  }

  setMod(mod);
}

void ModInfoDialog::selectTab(ModInfoTabIDs id)
{
  if (!isVisible()) {
    // can't select a tab if the dialog hasn't been properly updated yet
    m_initialTab = id;
    return;
  }

  switchToTab(id);
}

ModInfoDialog::TabInfo* ModInfoDialog::currentTab()
{
  const auto index = ui->tabWidget->currentIndex();
  if (index < 0) {
    return nullptr;
  }

  // looking for the actual tab at that position
  for (auto& tabInfo : m_tabs) {
    if (tabInfo.realPos == index) {
      return &tabInfo;
    }
  }

  return nullptr;
}

void ModInfoDialog::update(bool firstTime)
{
  // remembering the current selection, will be restored if the tab still
  // exists
  const int oldTab = ui->tabWidget->currentIndex();

  setWindowTitle(shownName());
  updateModCard();

  // rebuilding the tab widget if needed depending on what tabs are valid for
  // the current mod
  setTabsVisibility(firstTime);

  // updating the data in all tabs
  updateTabs();

  // switching to the initial tab, if any
  if (m_initialTab != ModInfoTabIDs::None) {
    switchToTab(m_initialTab);
    m_initialTab = ModInfoTabIDs::None;
  }

  updatePageHeader();

  if (ui->tabWidget->currentIndex() == oldTab) {
    if (auto* tabInfo = currentTab()) {
      // activated() has to be fired manually because the tab index hasn't been
      // changed
      tabInfo->tab->activated();
    } else {
      log::error("tab index {} not found", oldTab);
    }
  }
}

void ModInfoDialog::setTabsVisibility(bool firstTime)
{
  // this flag is picked up by onTabSelectionChanged() to avoid triggering
  // activation events while moving tabs around
  QScopedValueRollback arrangingTabs(m_arrangingTabs, true);

  // one bool per tab to indicate whether the tab should be visible
  std::vector<bool> visibility(m_tabs.size());

  bool changed = false;

  for (std::size_t i = 0; i < m_tabs.size(); ++i) {
    const auto& tabInfo = m_tabs[i];

    bool visible = true;

    // a tab is visible if it can handle the current mod; optional ESPs only
    // exist in games with plugins (not Elden Ring)
    if (tabInfo.tab->tabID() == ModInfoTabIDs::Esps &&
        !m_core.gameFeatures().gameFeature<MOBase::GamePlugins>()) {
      visible = false;
    } else if (m_mod->hasFlag(ModInfo::FLAG_FOREIGN)) {
      visible = tabInfo.tab->canHandleUnmanaged();
    } else if (m_mod->hasFlag(ModInfo::FLAG_SEPARATOR)) {
      visible = tabInfo.tab->canHandleSeparators();
    }

    // if the visibility of this tab is changing, set changed to true because
    // the tabs have to be rebuilt
    const auto currentlyVisible = (ui->tabWidget->indexOf(tabInfo.widget) != -1);
    if (visible != currentlyVisible) {
      changed = true;
    }

    visibility[i] = visible;
  }

  // the tabs have to be rebuilt the first time the dialog is shown, or when
  // the visibility of any tab has changed
  if (!firstTime && !changed) {
    return;
  }

  // save the current order (if necessary) because some tabs will be removed and
  // others added
  if (!firstTime) {
    // but don't do it the first time visibility is set because the tabs are
    // in the default order, which will clobber the current settings
    saveTabOrder();
  }

  // remember selection, if any
  auto sel = ModInfoTabIDs::None;
  if (const auto* tabInfo = currentTab()) {
    sel = tabInfo->tab->tabID();
  }

  // removes all tabs and re-adds the visible ones
  reAddTabs(visibility, sel);
}

void ModInfoDialog::reAddTabs(const std::vector<bool>& visibility, ModInfoTabIDs sel)
{
  Q_ASSERT(visibility.size() == m_tabs.size());

  // ordered tab names from settings
  const auto orderedNames = m_core.settings().geometry().modInfoTabOrder();

  // whether the tabs can be sorted
  //
  // if the object name of a tab widget is not found in orderedNames, the list
  // cannot be sorted safely; if the list is empty, it's probably a first run
  // and there's nothing to sort
  bool canSort = !orderedNames.empty();

  // gathering visible tabs
  std::vector<TabInfo*> visibleTabs;
  for (std::size_t i = 0; i < m_tabs.size(); ++i) {
    if (!visibility[i]) {
      // this tab is not visible, skip it
      continue;
    }

    // this tab is visible
    visibleTabs.push_back(&m_tabs[i]);

    if (canSort) {
      // make sure the widget object name is found in the list
      const auto objectName = m_tabs[i].widget->objectName();
      auto itor = std::find(orderedNames.begin(), orderedNames.end(), objectName);

      if (itor == orderedNames.end()) {
        // this shouldn't happen, it means there's a tab in the UI that's no
        // in the list
        log::error("can't sort tabs, '{}' not found", objectName);
        canSort = false;
      }
    }
  }

  // sorting tabs
  if (canSort) {
    std::sort(visibleTabs.begin(), visibleTabs.end(), [&](auto&& a, auto&& b) {
      // looking the names in the ordered list
      auto aItor =
          std::find(orderedNames.begin(), orderedNames.end(), a->widget->objectName());

      auto bItor =
          std::find(orderedNames.begin(), orderedNames.end(), b->widget->objectName());

      // this shouldn't happen, it was checked above
      Q_ASSERT(aItor != orderedNames.end() && bItor != orderedNames.end());

      return (aItor < bItor);
    });
  }

  // removing all tabs
  ui->tabWidget->clear();

  // reset real positions
  for (auto& tabInfo : m_tabs) {
    tabInfo.realPos = -1;
  }

  // add visible tabs
  for (std::size_t i = 0; i < visibleTabs.size(); ++i) {
    auto& tabInfo = *visibleTabs[i];

    // remembering real position
    tabInfo.realPos = static_cast<int>(i);

    // adding tab
    ui->tabWidget->addTab(tabInfo.widget, tabInfo.icon, tabInfo.caption);

    // selecting
    if (tabInfo.tab->tabID() == sel) {
      ui->tabWidget->setCurrentIndex(static_cast<int>(i));
    }
  }

  FluentNavigation::sync(ui->tabWidget);
}

void ModInfoDialog::updateTabs(bool becauseOriginChanged)
{
  auto* origin = getOrigin();

  // list of tabs that should be updated
  std::vector<TabInfo*> interestedTabs;

  for (auto& tabInfo : m_tabs) {
    // don't touch invisible tabs
    if (!tabInfo.isVisible()) {
      continue;
    }

    // updateTabs() is also called from onOriginModified() to update all the
    // tabs that depend on the origin; if updateTabs() is called because the
    // origin changed, but the tab doesn't use origin files, it can be safely
    // skipped
    //
    // this happens for tabs like notes and categories, which don't need to
    // be updated when files change
    if (becauseOriginChanged && !tabInfo.tab->usesOriginFiles()) {
      continue;
    }

    // this tab should be updated
    interestedTabs.push_back(&tabInfo);
  }

  for (auto* tabInfo : interestedTabs) {
    // set the current mod
    tabInfo->tab->setMod(m_mod, origin);

    // clear
    tabInfo->tab->clear();
  }

  // feed all the files from the filesystem
  feedFiles(interestedTabs);

  // call update() on all tabs
  for (auto* tabInfo : interestedTabs) {
    tabInfo->tab->update();
  }

  // update the text colours
  setTabsColors();
}

void ModInfoDialog::feedFiles(std::vector<TabInfo*>& interestedTabs)
{
  const auto rootPath = m_mod->absolutePath();

  // MO2 Revamped: only these tabs take files; with none of them shown (a DLC's
  // entry, whose folder is the game's whole data folder; a hide or rename that
  // only the conflicts and file tree tabs follow) there's nothing to scan
  std::vector<TabInfo*> feeders;
  for (auto* tabInfo : interestedTabs) {
    ModInfoDialogTab* tab = tabInfo->tab.get();
    if (dynamic_cast<ESPsTab*>(tab) != nullptr || dynamic_cast<ImagesTab*>(tab) != nullptr ||
        dynamic_cast<GenericFilesTab*>(tab) != nullptr) {
      feeders.push_back(tabInfo);
    }
  }
  if (rootPath.isEmpty() || feeders.empty()) {
    return;
  }

  const fs::path fsPath(rootPath.toStdWString());

  // MO2 Revamped: a folder deleted in Explorer, on a drive that's gone, or a
  // subfolder Windows denies threw out of the dialog and closed MO2; the tabs
  // now show what could be read. One folder at a time: a recursive iterator ends
  // at the first folder it can't open, which left out every file after it
  const auto walk = [&](const auto& self, const fs::path& folder) -> void {
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied,
                              ec);

    for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
      const auto& entry = *it;
      std::error_code typeError;
      // links and junctions are not followed
      if (entry.symlink_status(typeError).type() == fs::file_type::directory) {
        self(self, entry.path());
        continue;
      }
      if (!entry.is_regular_file(typeError)) {
        continue;
      }

      const auto filePath = QString::fromStdWString(entry.path().native());

      // for each tab
      for (auto* tabInfo : feeders) {
        if (tabInfo->tab->feedFile(rootPath, filePath)) {
          break;
        }
      }
    }

    if (ec) {
      log::warn("can't list {} files of '{}': {}", folder == fsPath ? "the" : "all the",
                rootPath, QString::fromStdString(ec.message()));
    }
  };

  walk(walk, fsPath);
}

void ModInfoDialog::setTabsColors()
{
  const auto p = m_modListView->parentWidget()->palette();

  for (const auto& tabInfo : m_tabs) {
    if (!tabInfo.isVisible()) {
      // don't bother with invisible tabs
      continue;
    }

    const QColor color = tabInfo.tab->hasData()
                             ? QColor::Invalid
                             : p.color(QPalette::Disabled, QPalette::WindowText);

    ui->tabWidget->tabBar()->setTabTextColor(tabInfo.realPos, color);
  }

  FluentNavigation::sync(ui->tabWidget);
}

void ModInfoDialog::switchToTab(ModInfoTabIDs id)
{
  // look a tab with the given id
  for (const auto& tabInfo : m_tabs) {
    if (tabInfo.tab->tabID() == id) {
      // use realPos to select the proper tab in the widget
      ui->tabWidget->setCurrentIndex(tabInfo.realPos);
      return;
    }
  }

  // this could happen if the tab is not visible right now
  log::debug("can't switch to tab ID {}, not available", static_cast<int>(id));
}

MOShared::FilesOrigin* ModInfoDialog::getOrigin()
{
  auto* ds = m_core.directoryStructure();

  if (!ds->originExists(m_mod->name().toStdWString())) {
    return nullptr;
  }

  auto* origin = &ds->getOriginByName(m_mod->name().toStdWString());
  if (origin->isDisabled()) {
    return nullptr;
  }

  return origin;
}

void ModInfoDialog::saveState() const
{
  saveTabOrder();

  // save state for each tab
  for (const auto& tabInfo : m_tabs) {
    tabInfo.tab->saveState(m_core.settings());
  }
}

void ModInfoDialog::restoreState()
{
  // tab order is not restored here, it will be picked up if tabs have to be
  // removed and re-added

  // restore state for each tab
  for (const auto& tabInfo : m_tabs) {
    tabInfo.tab->restoreState(m_core.settings());
  }
}

void ModInfoDialog::saveTabOrder() const
{
  // a game without plugins never shows the ESPs tab
  const bool hasEsps = m_core.gameFeatures().gameFeature<MOBase::GamePlugins>() != nullptr;
  const int allTabs  = static_cast<int>(m_tabs.size()) - (hasEsps ? 0 : 1);

  if (allTabs != ui->tabWidget->count()) {
    // only save tab state when all tabs are visible
    //
    // if not all tabs are visible, it becomes very difficult to figure out in
    // what order the user wants these tabs to be, so just avoid saving it
    // completely
    //
    // this means that reordering tabs when not all tabs are visible is not
    // saved, but it's better than breaking everything
    return;
  }

  QString names;

  for (int i = 0; i < ui->tabWidget->count(); ++i) {
    if (!names.isEmpty()) {
      names += " ";
    }

    names += ui->tabWidget->widget(i)->objectName();
  }

  // stays in the list, or the saved order couldn't be used at all
  if (!hasEsps) {
    names += " " + ui->tabESPs->objectName();
  }

  m_core.settings().geometry().setModInfoTabOrder(names);
  // save last opened index
  if (!m_tabMovedAutomatically) {
    m_core.settings().widgets().saveIndex(ui->tabWidget);
  }
}

void ModInfoDialog::onOriginModified(int originID)
{
  // tell the main window the origin changed; a mod that's not active has none
  if (originID >= 0) {
    emit originModified(originID);
  }

  // update tabs that depend on the origin, which empties the text editors
  if (tryClose()) {
    updateTabs(true);
  }
}

void ModInfoDialog::onDeleteShortcut()
{
  // forward the request to the current tab
  if (auto* tabInfo = currentTab()) {
    tabInfo->tab->deleteRequested();
  }
}

void ModInfoDialog::closeEvent(QCloseEvent* e)
{
  if (tryClose()) {
    e->accept();
  } else {
    e->ignore();
  }
}

void ModInfoDialog::reject()
{
  if (tryClose()) {
    TutorableDialog::reject();
  }
}

void ModInfoDialog::onCloseButton()
{
  close();
}

bool ModInfoDialog::tryClose()
{
  // the line edits and the notes save when they lose focus, which Esc, the X
  // and Page Up or Down don't make them do
  if (auto* field = focusWidget()) {
    field->clearFocus();
    field->setFocus();
  }

  // cancel the close if any tab returns false; for example. this can happen if
  // a tab has unsaved content, pops a confirmation dialog, and the user clicks
  // cancel

  // a hidden tab still holds the last mod's text, which it was already asked about
  for (auto& tabInfo : m_tabs) {
    if (tabInfo.isVisible() && !tabInfo.tab->canClose()) {
      return false;
    }
  }

  return true;
}

void ModInfoDialog::onTabSelectionChanged()
{
  if (m_arrangingTabs) {
    // this can be fired while re-arranging tabs, which happens before mods
    // are given to tabs, and might trigger first activation, which breaks all
    // sorts of things
    return;
  }

  m_tabMovedAutomatically = false;
  updatePageHeader();

  // this will call firstActivation() on the tab if needed
  if (auto* tabInfo = currentTab()) {
    tabInfo->tab->activated();
  }
}

void ModInfoDialog::updatePageHeader()
{
  const auto* tabInfo = currentTab();
  if (!tabInfo) {
    ui->modInfoPageTitle->setText(tr("Mod information"));
    ui->modInfoPageSubtitle->setText(
        tr("Inspect this mod's contents, metadata, and file conflicts."));
    return;
  }

  ui->modInfoPageTitle->setText(
      ui->tabWidget->tabText(ui->tabWidget->currentIndex()));

  QString subtitle;
  switch (tabInfo->tab->tabID()) {
  case ModInfoTabIDs::TextFiles:
    subtitle = tr("Review documentation and other text files included with this mod.");
    break;
  case ModInfoTabIDs::IniFiles:
    subtitle = tr("Inspect and edit configuration files provided by the mod.");
    break;
  case ModInfoTabIDs::Images:
    subtitle = tr("Browse the images and previews packaged with the mod.");
    break;
  case ModInfoTabIDs::Esps:
    subtitle = tr("Choose which optional ESP, ESM, and ESL files are active. "
                   "Mods without optional plugins leave this list empty.");
    break;
  case ModInfoTabIDs::Conflicts:
    subtitle = tr("See which files this mod wins, loses, or shares with other mods.");
    break;
  case ModInfoTabIDs::Categories:
    subtitle = tr("Organize the mod and choose its primary category.");
    break;
  case ModInfoTabIDs::Nexus:
    subtitle = tr("Review Nexus metadata, refresh details, and open the mod page.");
    break;
  case ModInfoTabIDs::Notes:
    subtitle = tr("Add notes and a color marker to recognize this mod in your list.");
    break;
  case ModInfoTabIDs::Filetree:
    subtitle = tr("Inspect the mod's folder structure and manage its files.");
    break;
  case ModInfoTabIDs::None:
    subtitle = tr("Inspect this mod's contents, metadata, and file conflicts.");
    break;
  }

  ui->modInfoPageSubtitle->setText(subtitle);
}

void ModInfoDialog::onTabMoved()
{
  // reset
  for (auto& tabInfo : m_tabs) {
    tabInfo.realPos = -1;
  }

  // for each tab in the widget
  for (int i = 0; i < ui->tabWidget->count(); ++i) {
    const auto* w = ui->tabWidget->widget(i);

    bool found = false;

    // find the corresponding tab info
    for (auto& tabInfo : m_tabs) {
      if (tabInfo.widget == w) {
        tabInfo.realPos = i;
        found           = true;
        break;
      }
    }

    if (!found) {
      log::error("unknown tab at index {}", i);
    }
  }
}

void ModInfoDialog::onNextMod()
{
  auto index = m_modListView->nextMod(ModInfo::getIndex(m_mod->name()));
  if (!index) {
    return;
  }
  auto mod = ModInfo::getByIndex(*index);
  if (!mod || mod == m_mod || !tryClose()) {
    return;
  }

  leaveMod();
  setMod(mod);
  update();

  emit modChanged(*index);
}

void ModInfoDialog::onPreviousMod()
{
  auto index = m_modListView->prevMod(ModInfo::getIndex(m_mod->name()));
  if (!index) {
    return;
  }
  auto mod = ModInfo::getByIndex(*index);
  if (!mod || mod == m_mod || !tryClose()) {
    return;
  }

  leaveMod();
  setMod(mod);
  update();

  emit modChanged(*index);
}

namespace
{
// a card of Settings rows with an optional title, added to a page's layout
QFrame* addRowsCard(QBoxLayout* page, int index, QWidget* parent, const QString& title = {})
{
  auto* card = new QFrame(parent);
  card->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(card);
  layout->setContentsMargins(0, title.isEmpty() ? 0 : 10, 0, 0);
  layout->setSpacing(0);
  if (!title.isEmpty()) {
    auto* heading = new QLabel(title, card);
    heading->setObjectName(QStringLiteral("fluentCardTitle"));
    heading->setContentsMargins(18, 0, 18, 8);
    layout->addWidget(heading);
  }
  page->insertWidget(index, card);
  return card;
}

// a column of rows inside a card, for two short rows side by side
QWidget* rowColumn(QHBoxLayout* columns, QWidget* parent)
{
  auto* column = new QWidget(parent);
  // the rows' own name: without it the theme paints the window's color here
  column->setObjectName(QStringLiteral("instanceDetailRows"));
  auto* layout = new QVBoxLayout(column);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  columns->addWidget(column, 1);
  return column;
}
}  // namespace

void ModInfoDialog::buildFluentPages()
{
  // the mod above the page list: its name, what it is and two shortcuts
  auto* modCard = new QFrame(this);
  modCard->setObjectName(QStringLiteral("modInfoModCard"));
  modCard->setProperty("fluentCard", true);
  auto* modLayout = new QVBoxLayout(modCard);
  modLayout->setContentsMargins(14, 12, 8, 8);
  modLayout->setSpacing(2);
  m_modCardName = new QLabel(modCard);
  m_modCardName->setObjectName(QStringLiteral("instanceDetailName"));
  m_modCardName->setWordWrap(true);
  m_modCardCaption = new QLabel(modCard);
  m_modCardCaption->setObjectName(QStringLiteral("instanceDetailCaption"));
  m_modCardCaption->setWordWrap(true);
  modLayout->addWidget(m_modCardName);
  modLayout->addWidget(m_modCardCaption);
  auto* modButtons = new QHBoxLayout;
  modButtons->setContentsMargins(0, 4, 0, 0);
  modButtons->setSpacing(2);
  auto* folder = FluentPanels::iconButton(0xE838, tr("Open the mod's folder"), modCard);
  connect(folder, &QToolButton::clicked, this, [this] {
    shell::Explore(m_mod->absolutePath());
  });
  m_modCardNexus = FluentPanels::iconButton(0xE774, tr("Open the mod's page"), modCard);
  connect(m_modCardNexus, &QToolButton::clicked, this, [this] {
    const QUrl custom = m_mod->parseCustomURL();
    if (custom.isValid()) {
      shell::Open(custom);
    } else if (m_mod->nexusId() > 0) {
      shell::Open(QUrl(NexusInterface::instance().getModURL(m_mod->nexusId(),
                                                            m_mod->gameName())));
    }
  });
  auto* copyName = FluentPanels::iconButton(0xE8C8, tr("Copy the mod's name"), modCard);
  connect(copyName, &QToolButton::clicked, this, [this] {
    QGuiApplication::clipboard()->setText(shownName());
  });
  modButtons->addWidget(folder);
  modButtons->addWidget(m_modCardNexus);
  modButtons->addWidget(copyName);
  modButtons->addStretch(1);
  modLayout->addLayout(modButtons);
  FluentNavigation::setNavigationHeader(ui->tabWidget, modCard);

  using FluentPanels::addEditRow;

  // Nexus: the page's facts in two columns, the custom page and the commands; the
  // description opens in its own window
  if (auto* page = qobject_cast<QVBoxLayout*>(ui->tabNexus->layout())) {
    ui->widget_14->hide();
    ui->widget_13->hide();
    auto* card    = addRowsCard(page, 0, ui->tabNexus, tr("Nexus Mods"));
    auto* columns = new QHBoxLayout;
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    static_cast<QVBoxLayout*>(card->layout())->addLayout(columns);
    QWidget* left  = rowColumn(columns, card);
    QWidget* right = rowColumn(columns, card);
    ui->modID->setAccessibleName(tr("Mod ID"));
    addEditRow(left, u'#', tr("Mod ID"), tr("The number in the mod's Nexus address"),
               {ui->modID});
    addEditRow(left, 0xE7FC, tr("Game"), tr("The Nexus game the page belongs to"),
               {ui->sourceGame});
    addEditRow(right, 0xE81C, tr("Version"), tr("In the accent color when Nexus has a newer one"),
               {ui->version});
    addEditRow(right, u'#', tr("Nexus category"), tr("The category number on Nexus"),
               {ui->category});
    for (QWidget* field : std::initializer_list<QWidget*>{ui->modID, ui->sourceGame,
                                                         ui->version, ui->category}) {
      field->setMinimumWidth(150);
    }

    auto* custom       = new QWidget(card);
    custom->setObjectName(QStringLiteral("instanceDetailRows"));
    auto* customLayout = new QHBoxLayout(custom);
    customLayout->setContentsMargins(0, 0, 0, 0);
    customLayout->setSpacing(6);
    for (QWidget* w : std::initializer_list<QWidget*>{ui->customURL, ui->visitCustomURL}) {
      w->setParent(custom);
      customLayout->addWidget(w);
      w->show();
    }
    ui->customURL->setMinimumWidth(300);
    ui->customURL->setPlaceholderText(QStringLiteral("https://"));
    ui->visitCustomURL->setText(QString());
    ui->visitCustomURL->setIcon(FluentIcons::glyph(0xE8A7));
    ui->visitCustomURL->setToolTip(tr("Open the custom page"));
    ui->visitCustomURL->setAccessibleName(ui->visitCustomURL->toolTip());
    ui->visitCustomURL->setProperty("fluentKeepIcon", true);
    // Enter in a field of this page must not open the browser
    ui->visitCustomURL->setAutoDefault(false);
    FluentPanels::addSwitchRow(card, 0xE71B, tr("Custom web page"),
                               tr("For mods from elsewhere: the page Open opens instead "
                                  "of Nexus"),
                               ui->hasCustomURL, custom);

    auto* actions = new QFrame(card);
    actions->setObjectName(QStringLiteral("fluentSettingRow"));
    auto* actionsLayout = new QHBoxLayout(actions);
    actionsLayout->setContentsMargins(12, 12, 12, 12);
    actionsLayout->setSpacing(8);
    ui->showDescription->setIcon(FluentIcons::glyph(0xE8A5));
    ui->showDescription->setProperty("fluentKeepIcon", true);
    // an outline, like the buttons beside it
    ui->endorse->setIcon(FluentIcons::glyph(0xE8E1));
    ui->endorse->setProperty("fluentKeepIcon", true);
    for (QPushButton* button :
         {ui->showDescription, ui->visitNexus, ui->refresh, ui->endorse, ui->track}) {
      button->setParent(actions);
      button->setAutoDefault(false);
      actionsLayout->addWidget(button);
    }
    ui->showDescription->show();
    ui->visitNexus->show();
    ui->refresh->show();
    ui->endorse->setVisible(m_core.settings().nexus().endorsementIntegration());
    ui->track->setVisible(m_core.settings().nexus().trackedIntegration());
    actionsLayout->addStretch(1);
    card->layout()->addWidget(actions);

    page->addStretch(1);
    page->setSpacing(10);
  }

  // Notes: the list comment and color as rows, the notes in their own card
  if (auto* page = qobject_cast<QVBoxLayout*>(ui->tabNotes->layout())) {
    auto* card = addRowsCard(page, 0, ui->tabNotes);
    ui->comments->setPlaceholderText(tr("A short note shown in the mod list"));
    addEditRow(card, 0xE90A, tr("Comment"), tr("Shown in the mod list's Notes column"),
               {ui->comments});
    for (QPushButton* button : {ui->setColorButton, ui->resetColorButton}) {
      button->setAutoDefault(false);
    }
    addEditRow(card, 0xE790, tr("Color"), tr("Marks the mod's row in the mod list"),
               {ui->setColorButton, ui->resetColorButton});
    auto* heading = new QLabel(tr("Full notes"), ui->tabNotes);
    heading->setObjectName(QStringLiteral("fluentCardTitle"));
    heading->setContentsMargins(2, 6, 0, 0);
    page->insertWidget(1, heading);
    page->setSpacing(8);
  }

  // Categories: the primary one as a row above the list of all of them
  if (auto* page = qobject_cast<QVBoxLayout*>(ui->tabCategories->layout())) {
    auto* card = addRowsCard(page, 0, ui->tabCategories);
    addEditRow(card, 0xE734, tr("Primary category"),
               tr("The one the mod list shows and groups by"), {ui->primaryCategories});
    auto* heading = new QLabel(tr("Categories of this mod"), ui->tabCategories);
    heading->setObjectName(QStringLiteral("fluentCardTitle"));
    heading->setContentsMargins(2, 6, 0, 0);
    page->insertWidget(1, heading);
    page->setSpacing(8);
    ui->categories->setFrameShape(QFrame::NoFrame);
  }

  ui->previousMod->setIcon(FluentIcons::glyph(0xE76B));
  ui->nextMod->setIcon(FluentIcons::glyph(0xE76C));
  ui->nextMod->setLayoutDirection(Qt::RightToLeft);
  ui->previousMod->setToolTip(tr("The mod above this one in the list (Page Up)"));
  ui->nextMod->setToolTip(tr("The mod below this one in the list (Page Down)"));
}

QString ModInfoDialog::shownName() const
{
  // as the mod list shows it: a separator without its folder's suffix
  QString name = m_mod->name();
  if (m_mod->isSeparator()) {
    name.replace(QStringLiteral("_separator"), QString());
  }
  return name;
}

void ModInfoDialog::updateModCard()
{
  if (m_modCardName == nullptr || !m_mod) {
    return;
  }

  m_modCardName->setText(shownName());

  // MO2 Revamped: the card is narrow; a line breaks after a "·", not between a word
  // and its number
  const auto unbroken = [](QString fact) {
    return fact.replace(QLatin1Char(' '), QChar(QChar::Nbsp));
  };

  QStringList facts;
  if (m_mod->isSeparator()) {
    facts << tr("Separator");
  } else if (m_mod->isOverwrite()) {
    facts << tr("Files outside any mod");
  } else {
    const QString version = m_mod->version().displayString();
    if (!version.isEmpty()) {
      facts << unbroken(tr("Version %1").arg(version));
    }
    const unsigned int index = ModInfo::getIndex(m_mod->name());
    if (const Profile* profile = m_core.currentProfile();
        profile != nullptr && index != UINT_MAX && !m_mod->isForeign()) {
      facts << (profile->modEnabled(index) ? tr("Active") : tr("Inactive"));
      facts << unbroken(tr("Priority %1").arg(profile->getModPriority(index)));
    }
    if (m_mod->isForeign()) {
      facts << tr("Not managed by Mod Organizer");
    }
  }
  m_modCardCaption->setText(
      facts.join(QString(QChar(QChar::Nbsp)) + QStringLiteral("· ")));
  m_modCardNexus->setEnabled(m_mod->nexusId() > 0 || m_mod->parseCustomURL().isValid());
}
