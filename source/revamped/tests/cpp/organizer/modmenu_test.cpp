// MO2 Revamped: tests for modlistcontextmenu.cpp (not shipped), the mod list's right-click menu:
// what it offers for each kind of row and selection, which mods each command acts on (the remove
// commands above all), the separators' mods and the category boxes. Stand-ins for the mods, the
// list, the view, its commands, the profile and the core (modmenu_fakes.h, force-included by
// coverage.ps1); nothing is changed on disk. modlistcontextmenu.cpp is part of this source:
// Explorer is a stand-in.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modmenu_test
#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QMenu>

// the list-wide menu next to a mod is the context menu's own to make: made here too
#define protected public
#include "modlistcontextmenu.h"
#undef protected

#include "testkit.h"
#include "testlog.h"

// uibase's own declarations first: "shell" is renamed further down
#include <utility.h>

namespace
{
QStringList g_explored;
}

namespace MOBase::testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
void Open(const QUrl& url)
{
  g_explored << url.toString();
}
}  // namespace MOBase::testshell

#define shell testshell
#include "menuutils.h"
#include "modlistcontextmenu.cpp"
#undef shell

void setExceptionHandlers() {}

namespace
{
using N = QStringList;
using fake::calls;

QString g_root;

struct Rig
{
  OrganizerCore core;
  Profile profile;
  CategoryFactory categories;
  std::unique_ptr<ModListView> view;
  std::unique_ptr<QMenu> menu;

  // priority order: SepA, A1, A2, (Foreign), SepB, B1, a backup of B1, Overwrite
  Rig()
  {
    calls.clear();
    g_explored.clear();
    ModInfo::all.clear();
    Settings::instance().nexus() = NexusSettings();
    core.profile                 = &profile;
    core.downloads.folder        = g_root + "/downloads";
    mod("SepA")->m_separator = true;
    mod("A1");
    mod("A2");
    mod("Game")->m_foreign = true;
    mod("SepB")->m_separator = true;
    mod("B1");
    mod("B1_backup")->m_backup = true;
    mod("Overwrite")->m_overwrite = true;
    for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
      profile.priorities[i] = i;
    }
    profile.enabled = {1, 3, 7};
    view            = std::make_unique<ModListView>();
    view->setModel(&core.list);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
  }

  QSharedPointer<ModInfoWithConflictInfo> mod(const QString& name)
  {
    auto m    = QSharedPointer<ModInfoWithConflictInfo>::create();
    m->m_name = name;
    m->m_path = g_root + "/mods/" + name;
    ModInfo::all.push_back(m);
    return m;
  }

  ModInfo::Ptr info(const QString& name)
  {
    return ModInfo::getByIndex(ModInfo::getIndex(name));
  }

  QModelIndex index(const QString& name)
  {
    return core.list.index(ModInfo::getIndex(name), 0);
  }

  void select(const QStringList& names)
  {
    view->selectionModel()->clearSelection();
    for (const auto& name : names) {
      view->selectionModel()->select(
          index(name), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
  }

  // the menu of a right click on `clicked`, with those rows selected (the clicked one by
  // default)
  QMenu& open(const QString& clicked, QStringList selected = {})
  {
    if (selected.isEmpty()) {
      selected = {clicked};
    }
    select(selected);
    menu = std::make_unique<ModListContextMenu>(index(clicked), core, &categories,
                                                view.get());
    return *menu;
  }

  static QString textOf(const QAction* a) { return a->text().section('\t', 0, 0); }

  // the entries, submenus excluded
  static QStringList entries(const QMenu& m)
  {
    QStringList result;
    for (const QAction* a : m.actions()) {
      if (!a->isSeparator() && a->isVisible() && !textOf(a).isEmpty()) {
        result << textOf(a);
      }
    }
    return result;
  }

  QAction* find(QMenu& m, const QString& path)
  {
    const QString head = path.section('/', 0, 0);
    for (QAction* a : m.actions()) {
      if (textOf(a) == head) {
        if (!path.contains('/')) {
          return a;
        }
        QMenu* sub = a->menu();
        if (sub == nullptr) {
          return nullptr;
        }
        emit sub->aboutToShow();
        return find(*sub, path.section('/', 1));
      }
    }
    return nullptr;
  }

  bool has(const QString& path) { return find(*menu, path) != nullptr; }

  QStringList run(const QString& path)
  {
    calls.clear();
    QAction* a = find(*menu, path);
    if (a == nullptr) {
      return {"no entry " + path};
    }
    a->trigger();
    return calls;
  }
};

// ---- a regular mod

void regular()
{
  Rig r;
  r.open("A1");
  const QStringList entries = Rig::entries(*r.menu);
  CHECK(entries.first() == "Information...");
  CHECK(r.menu->defaultAction() == r.find(*r.menu, "Information..."));
  for (const char* e : {"Disable", "Send to", "Categories", "Rename", "Reinstall",
                        "Create backup", "Select color…", "Add to list", "All mods",
                        "Remove…"}) {
    CHECK(entries.contains(e));
  }
  // the destructive command is the last one
  CHECK(entries.last() == "Remove…");
  for (const char* e : {"Enable", "Visit on Nexus", "Check for updates", "Nexus",
                        "Primary category", "Reset color", "Restore hidden files",
                        "Ignore update", "Ignore missing data",
                        "Mark as converted/working", "Expand all"}) {
    CHECK(!entries.contains(e));
  }

  CHECK(r.run("Information...") == N{"information 1"});
  CHECK(r.run("Disable") == N{"active 0 A1"});
  CHECK(r.run("Rename") == N{"renameMod A1"});
  CHECK(r.run("Reinstall") == N{"reinstallMod A1"});
  CHECK(r.run("Create backup") == N{"createBackup A1"});
  CHECK(r.run("Select color…") == N{"setColor A1 A1"});
  CHECK(r.run("Remove…") == N{"removeMods A1"});
  CHECK(r.run("Send to/Lowest priority") == N{"sendModsToTop A1"});
  CHECK(r.run("Send to/Highest priority") == N{"sendModsToBottom A1"});
  CHECK(r.run("Send to/Priority...") == N{"sendModsToPriority A1"});
  CHECK(r.run("Send to/Separator...") == N{"sendModsToSeparator A1"});
  CHECK(!r.has("Send to/First conflict") && !r.has("Send to/Last conflict"));
  CHECK(r.run("Add to list/Install mod above…") == N{"installMod A1"});
  CHECK(r.run("Add to list/Create empty mod above") == N{"createEmptyMod A1"});
  CHECK(r.run("Add to list/Create separator above") == N{"createSeparator A1"});

  // a disabled one is enabled; conflicts offer their places; descending order installs below
  auto a2 = r.info("A2");
  a2->m_conflicts = {ModInfo::EConflictFlag::FLAG_CONFLICT_MIXED};
  r.view->m_sortOrder = Qt::DescendingOrder;
  r.open("A2");
  CHECK(r.run("Enable") == N{"active 1 A2"});
  CHECK(!r.has("Disable"));
  CHECK(r.run("Send to/First conflict") == N{"sendModsToFirstConflict A2"});
  CHECK(r.run("Send to/Last conflict") == N{"sendModsToLastConflict A2"});
  CHECK(r.has("Add to list/Install mod below…"));
  a2->m_conflicts = {ModInfo::EConflictFlag::FLAG_CONFLICT_OVERWRITE};
  r.open("A2");
  CHECK(r.has("Send to/First conflict") && !r.has("Send to/Last conflict"));
  a2->m_conflicts = {ModInfo::EConflictFlag::FLAG_CONFLICT_OVERWRITTEN};
  r.open("A2");
  CHECK(!r.has("Send to/First conflict") && r.has("Send to/Last conflict"));

  // sorted by something else there is no position to act on
  r.view->m_sortColumn = ModList::COL_NAME;
  r.open("A1");
  CHECK(!r.has("Send to") && !r.has("Add to list"));
  CHECK(r.run("All mods/Install mod...") == N{"installMod "});
  r.view->m_sortColumn = ModList::COL_PRIORITY;

  // without separators there is none to send to
  for (auto& m : ModInfo::all) {
    m->m_separator = false;
  }
  r.open("A1");
  CHECK(!r.has("Send to/Separator..."));

  // flags
  auto a1       = r.info("A1");
  a1->m_flags   = {ModInfo::FLAG_HIDDEN_FILES, ModInfo::FLAG_INVALID,
                   ModInfo::FLAG_ALTERNATE_GAME};
  a1->m_color   = Qt::red;
  r.open("A1");
  CHECK(r.run("Restore hidden files") == N{"restoreHiddenFiles A1"});
  CHECK(r.run("Ignore missing data") == N{"ignoreMissingData A1"});
  CHECK(r.run("Mark as converted/working") == N{"no entry Mark as converted/working"});
  calls.clear();
  for (QAction* a : r.menu->actions()) {
    if (a->text() == "Mark as converted/working") {
      a->trigger();
    }
  }
  CHECK(calls == N{"markConverted A1"});
  CHECK(r.run("Reset color") == N{"resetColor A1"});
  // a disabled mod's hidden files are read from the disk
  auto disabled = r.info("A2").dynamicCast<ModInfoWithConflictInfo>();
  r.open("A2");
  CHECK(!r.has("Restore hidden files"));
  disabled->m_hiddenOnDisk = true;
  r.open("A2");
  CHECK(r.run("Restore hidden files") == N{"restoreHiddenFiles A2"});
}

// ---- several selected

void several()
{
  Rig r;
  r.open("A2", {"A1", "A2", "B1"});
  const QStringList entries = Rig::entries(*r.menu);
  // one mod is on and others off: both commands, for all of them
  CHECK(r.run("Enable selected") == N{"active 1 A1,A2,B1"});
  CHECK(r.run("Disable selected") == N{"active 0 A1,A2,B1"});
  // the commands of one mod are left out
  for (const char* e : {"Rename", "Reinstall", "Create backup"}) {
    CHECK(!entries.contains(e));
  }
  CHECK(entries.last() == "Remove mods…");
  CHECK(r.run("Remove mods…") == N{"removeMods A1,A2,B1"});
  CHECK(r.run("Send to/Lowest priority") == N{"sendModsToTop A1,A2,B1"});
  CHECK(r.run("Open folder/Folders of the 3 selected mods") == N{"openExplorer A1,A2,B1"});
  // rows always on, or never, don't decide which commands show
  r.open("A1", {"A1", "Game", "SepB"});
  CHECK(r.has("Disable selected") && !r.has("Enable selected"));
}

// ---- Nexus and updates

void nexus()
{
  Rig r;
  auto a1       = r.info("A1");
  a1->m_nexusId = 77;
  a1->m_url     = "https://example.invalid/page";
  a1->m_nexusCategory   = 3;
  a1->m_updateAvailable = true;
  a1->m_downgrade       = true;
  a1->m_endorsed        = EndorsedState::ENDORSED_FALSE;
  a1->m_tracked         = TrackedState::TRACKED_FALSE;
  r.open("A1");
  CHECK(r.run("Visit on Nexus") == N{"visitOnNexus A1"});
  CHECK(r.run("Visit on example.invalid") == N{"visitWebPage A1"});
  CHECK(r.run("Check for updates") == N{"checkModsForUpdates A1"});
  CHECK(r.run("Ignore update") == N{"setIgnoreUpdate 1 A1"});
  CHECK(r.run("Change versioning scheme") == N{"changeVersioningScheme A1"});
  CHECK(r.run("Nexus/Endorse") == N{"setEndorsed 1 A1"});
  CHECK(r.run("Nexus/Won't endorse") == N{"willNotEndorsed A1"});
  CHECK(r.run("Nexus/Start tracking") == N{"setTracked 1 A1"});
  CHECK(r.run("Nexus/Use the Nexus category") == N{"remapCategory A1"});

  a1->m_updateIgnored = true;
  a1->m_endorsed      = EndorsedState::ENDORSED_TRUE;
  a1->m_tracked       = TrackedState::TRACKED_TRUE;
  r.open("A1");
  CHECK(r.run("Un-ignore update") == N{"setIgnoreUpdate 0 A1"});
  CHECK(r.run("Nexus/Un-endorse") == N{"setEndorsed 0 A1"});
  CHECK(r.run("Nexus/Stop tracking") == N{"setTracked 0 A1"});
  a1->m_endorsed = EndorsedState::ENDORSED_NEVER;
  r.open("A1");
  CHECK(r.has("Nexus/Endorse") && !r.has("Nexus/Won't endorse"));
  a1->m_endorsed = EndorsedState::ENDORSED_UNKNOWN;
  a1->m_tracked  = TrackedState::TRACKED_UNKNOWN;
  r.open("A1");
  CHECK(!r.find(*r.menu, "Nexus/Endorsement state unknown")->isEnabled());
  CHECK(!r.find(*r.menu, "Nexus/Tracked state unknown")->isEnabled());
  // both integrations off and nothing to remap: no submenu
  Settings::instance().nexus().endorsement = false;
  Settings::instance().nexus().tracking    = false;
  a1->m_nexusCategory                      = 0;
  r.open("A1");
  CHECK(!r.has("Nexus"));

  // The clicked mod has no category. A selected mod has a download that can
  // recover its category, while another belongs to a different repository.
  auto a2 = r.info("A2");
  auto b1 = r.info("B1");
  a2->m_nexusId = 80455;
  a2->m_installationFile = "CastingBar.7z";
  b1->m_nexusId = 64532;
  b1->m_repository = "Other";
  b1->m_nexusCategory = 42;
  r.open("A1", {"A1", "A2", "B1", "Game", "B1_backup", "Overwrite"});
  CHECK(r.run("Nexus/Use the Nexus category") == N{"remapCategory A2"});
  r.open("B1");
  CHECK(!r.has("Nexus"));
  // Include the row clicked outside the current selection exactly once.
  r.open("A2", {"A1"});
  CHECK(r.run("Nexus/Use the Nexus category") == N{"remapCategory A2"});
  a2->m_installationFile.clear();
  a2->ids = {{42161, 80001}, {80455, 0}};
  r.open("A2");
  CHECK(!r.has("Nexus"));
  a2->ids.insert({80455, 80001});
  Settings::instance().nexus().mappings = false;
  r.open("A2");
  CHECK(!r.has("Nexus"));
  Settings::instance().nexus().mappings = true;
  r.open("A2");
  CHECK(r.run("Nexus/Use the Nexus category") == N{"remapCategory A2"});
  a2->m_nexusId = 0;
  a2->ids.clear();

  // a mod from another site, with no Nexus id: its page opens for the new version
  a1->m_nexusId = 0;
  r.open("A1");
  CHECK(r.has("Open the new version's page"));
  g_explored.clear();
  r.run("Open the new version's page");
  CHECK(g_explored == QStringList{"https://example.invalid/page"});
  a1->m_updateAvailable = false;
  r.open("A1");
  CHECK(!r.has("Open the new version's page"));
  a1->m_updateAvailable = true;
  r.open("A1", {"A1", "A2"});
  CHECK(!r.has("Open the new version's page"));
}

// ---- folders and the clipboard

void folders()
{
  Rig r;
  auto a1                = r.info("A1");
  a1->m_nexusId          = 5;
  a1->m_installationFile = "A1.7z";
  r.open("A1");
  CHECK(r.has("Open folder/Mod folder"));
  CHECK(r.has("Open folder/Downloaded archive"));
  const auto copied = [&](const QString& entry) {
    QGuiApplication::clipboard()->clear();
    r.run("Copy/" + entry);
    return QGuiApplication::clipboard()->text();
  };
  CHECK(copied("Name") == "A1");
  CHECK(copied("Folder path") == QDir::toNativeSeparators(a1->absolutePath()));
  CHECK(copied("Nexus link") == "https://nexus.invalid/skyrimse/5");
  CHECK(copied("Archive name") == "A1.7z");
  // an archive kept elsewhere is found where it was; one that is gone, in the downloads folder
  kit::write(g_root + "/elsewhere/kept.7z");
  a1->m_installationFile = g_root + "/elsewhere/kept.7z";
  r.open("A1");
  CHECK(copied("Archive name") == "kept.7z");
  a1->m_installationFile = g_root + "/elsewhere/gone.7z";
  r.open("A1");
  CHECK(copied("Archive name") == "gone.7z");
}

// ---- separators

void separators()
{
  Rig r;
  r.view->m_collapsible = true;
  r.open("SepA");
  QStringList entries = Rig::entries(*r.menu);
  CHECK(entries.contains("Enable its mods") && entries.contains("Disable its mods"));
  CHECK(entries.contains("Rename") && entries.contains("Remove separator…"));
  CHECK(r.has("Add to list/Install mod inside…"));
  // its mods: those after it, to the next separator; the game's own are left out
  CHECK(r.run("Enable its mods") == N{"activeNames 1 A1,A2"});
  CHECK(r.run("Disable its mods") == N{"activeNames 0 A1,A2"});
  CHECK(r.run("Rename") == N{"renameMod SepA"});
  CHECK(r.run("Remove separator…") == N{"removeMods SepA"});
  CHECK(r.run("All mods/Expand all").isEmpty());
  // the last one stops at Overwrite and leaves backups out
  r.open("SepB");
  CHECK(r.run("Enable its mods") == N{"activeNames 1 B1"});
  CHECK(!r.has("Disable its mods"));
  // descending order: the mods shown inside are the ones before by priority
  r.view->m_sortOrder = Qt::DescendingOrder;
  r.open("SepB");
  CHECK(r.run("Enable its mods") == N{"activeNames 1 A2,A1"});
  r.view->m_sortOrder = Qt::AscendingOrder;

  // a mixed selection: removing takes the separators only
  r.open("SepA", {"SepA", "A1", "SepB", "B1"});
  CHECK(!r.has("Rename"));
  CHECK(r.run("Remove separators…") == N{"removeMods SepA,SepB"});
  CHECK(r.run("Enable its mods") == N{"activeNames 1 A1,A2,B1"});
  QGuiApplication::clipboard()->clear();
  r.run("Copy name");
  CHECK(QGuiApplication::clipboard()->text() == "SepA");

  // no profile yet: no mods to switch
  r.core.profile = nullptr;
  r.view->m_sortColumn = ModList::COL_NAME;
  r.open("SepA");
  CHECK(!r.has("Enable its mods"));
}

// ---- backups, the game's own and Overwrite

void others()
{
  Rig r;
  auto backup       = r.info("B1_backup");
  backup->m_flags   = {ModInfo::FLAG_INVALID, ModInfo::FLAG_ALTERNATE_GAME};
  r.open("B1_backup", {"B1_backup", "A1"});
  QStringList entries = Rig::entries(*r.menu);
  CHECK(entries.contains("Information...") && !entries.contains("Restore backup"));
  CHECK(!r.has("Add to list") && !r.has("Rename") && !r.has("Enable selected"));
  // removing takes the backups of the selection only, never the mod beside them
  CHECK(r.run("Remove backup…") == N{"removeMods B1_backup"});
  r.open("B1_backup");
  CHECK(r.run("Restore backup") == N{"restoreBackup B1_backup"});
  CHECK(r.run("Ignore missing data") == N{"ignoreMissingData B1_backup"});
  calls.clear();
  for (QAction* a : r.menu->actions()) {
    if (a->text() == "Mark as converted/working") {
      a->trigger();
    }
  }
  CHECK(calls == N{"markConverted B1_backup"});

  // the game's own: nothing that changes it
  r.open("Game");
  entries = Rig::entries(*r.menu);
  CHECK(!entries.contains("Information..."));
  for (const char* e : {"Remove…", "Rename", "Disable", "Enable", "Categories"}) {
    CHECK(!entries.contains(e));
  }
  CHECK(r.has("Send to") && r.has("Copy name"));
  r.view->m_sortColumn = ModList::COL_NAME;
  r.open("Game");
  CHECK(!r.has("Send to"));
  r.view->m_sortColumn = ModList::COL_PRIORITY;

  // Overwrite, empty: only its folder
  const QString folder = r.info("Overwrite")->absolutePath();
  QDir().mkpath(folder);
  r.open("Overwrite");
  entries = Rig::entries(*r.menu);
  CHECK(!entries.contains("Clear Overwrite...") && !entries.contains("Sync to mods…"));
  CHECK(!entries.contains("Remove…"));
  CHECK(r.menu->defaultAction() == r.find(*r.menu, "Review and manage files…"));
  CHECK(r.run("Review and manage files…") == N{"information Overwrite 7"});
  r.run("Open folder");
  CHECK(g_explored == N{folder});
  QGuiApplication::clipboard()->clear();
  r.run("Copy folder path");
  CHECK(QGuiApplication::clipboard()->text() == QDir::toNativeSeparators(folder));
  // with a file, even hidden, it can be organized or cleared
  kit::write(folder + "/.hidden");
  r.open("Overwrite", {"Overwrite", "A1"});
  CHECK(r.run("Sync to mods…") == N{"syncOverwrite"});
  CHECK(r.run("Create mod from Overwrite…") == N{"createModFromOverwrite"});
  CHECK(r.run("Move files to an existing mod…") == N{"moveOverwriteContentToExistingMod"});
  CHECK(r.run("Clear Overwrite...") == N{"clearOverwrite"});
  CHECK(Rig::entries(*r.menu).last() == "Clear Overwrite...");
}

// ---- the list-wide menu

void wholeList()
{
  Rig r;
  QStringList ran;
  const auto note = [&](const QString& what) {
    return std::function<void()>([&ran, what] {
      ran << what;
    });
  };
  ModListGlobalContextMenu menu(r.core, r.view.get(), nullptr, note("create"),
                                note("restore"), note("delete"), note("orderCreate"),
                                note("orderRestore"), note("orderDelete"));
  emit menu.aboutToShow();
  const auto run = [&](const QString& text) {
    calls.clear();
    for (QAction* a : menu.actions()) {
      if (a->text() == text) {
        a->trigger();
        return calls;
      }
    }
    return N{"no entry " + text};
  };
  CHECK(run("Install mod...") == N{"installMod "});
  CHECK(run("Create empty mod") == N{"createEmptyMod "});
  CHECK(run("Create separator") == N{"createSeparator "});
  CHECK(run("Enable all") == N{"allMatching 1"});
  CHECK(run("Disable all") == N{"allMatching 0"});
  CHECK(run("Reposition legacy mods…") == N{"reviewLegacyMods"});
  r.core.profile = nullptr;
  emit menu.aboutToShow();
  auto* review = menu.findChild<QAction*>("reviewLegacyMods");
  CHECK(review && !review->isEnabled());
  r.core.profile = &r.profile;
  emit menu.aboutToShow();
  CHECK(run("Reposition legacy mods…") == N{"reviewLegacyMods"});
  CHECK(run("Check for updates") == N{"checkAll"});
  CHECK(run("Auto assign categories") == N{"assignCategories"});
  CHECK(run("Refresh") == N{"refresh"});
  CHECK(run("Export to CSV…") == N{"exportModListCSV"});
  for (const char* e : {"Create mod list backup", "Restore mod list backup…",
                        "Delete mod list backup…", "Create plugin order backup",
                        "Restore plugin order backup…", "Delete plugin order backup…"}) {
    CHECK(run(e).isEmpty());
  }
  CHECK(ran == N({"create", "restore", "delete", "orderCreate", "orderRestore",
                  "orderDelete"}));

  // filtering, collapsible separators, shown twice: filled once
  r.view->m_filtered    = true;
  r.view->m_collapsible = true;
  emit menu.aboutToShow();
  emit menu.aboutToShow();
  CHECK(run("Enable all matching mods") == N{"allMatching 1"});
  CHECK(Rig::entries(menu).count("Disable all matching mods") == 1);
  CHECK(Rig::entries(menu).contains("Expand all") &&
        Rig::entries(menu).contains("Collapse all"));

  // the shorter forms give only the commands they were given
  const auto entriesOf = [](ModListGlobalContextMenu& m) {
    emit m.aboutToShow();
    return Rig::entries(m);
  };
  ModListGlobalContextMenu plain(r.core, r.view.get());
  CHECK(!entriesOf(plain).join(' ').contains("backup"));
  ModListGlobalContextMenu removeOnly(r.core, r.view.get(), nullptr, note("delete"));
  QStringList entries = entriesOf(removeOnly);
  CHECK(entries.contains("Delete mod list backup…") &&
        !entries.contains("Create mod list backup"));
  ModListGlobalContextMenu three(r.core, r.view.get(), nullptr, note("create"),
                                 note("restore"), note("delete"));
  entries = entriesOf(three);
  CHECK(entries.contains("Create mod list backup") &&
        !entries.contains("Create plugin order backup"));
}

// ---- the categories

void categories()
{
  Rig r;
  r.categories.list.push_back({"Orphan", 31, 99});
  auto a1 = r.info("A1");
  auto a2 = r.info("A2");
  a1->setCategory(10, true);
  a2->setCategory(20, true);
  r.open("A1", {"A1", "A2"});
  QAction* entry = r.find(*r.menu, "Categories");
  CHECK(entry != nullptr && entry->menu() != nullptr);
  QMenu* sub = entry->menu();
  CHECK(!r.has("Primary category"));   // one category: nothing to choose

  const auto box = [&](const QString& name) -> QCheckBox* {
    for (auto* b : sub->findChildren<QCheckBox*>()) {
      if (b->text() == name) {
        return b;
      }
    }
    return nullptr;
  };
  CHECK(box("Armor") && box("Armor")->isChecked());
  CHECK(box("Boots") && !box("Boots")->isChecked());
  CHECK(box("Orphan") && !box("Orphan")->isChecked());
  CHECK(box("Weapons && more") && !box("Weapons && more")->isChecked());

  // passing over the submenu changes nothing
  calls.clear();
  emit sub->aboutToHide();
  CHECK(calls.isEmpty());
  CHECK(a1->getCategories() == std::set<int>({10}) &&
        a2->getCategories() == std::set<int>({20}));

  // a ticked box goes to every selected mod, the others are left alone
  box("Boots")->setChecked(true);
  emit sub->aboutToHide();
  CHECK(a1->getCategories() == std::set<int>({10, 11}));
  CHECK(a2->getCategories() == std::set<int>({11, 20}));
  CHECK(calls.contains("setCategories A1,A2 A1 0"));
  // unticked again: each mod has what it had
  box("Boots")->setChecked(false);
  emit sub->aboutToHide();
  CHECK(a1->getCategories() == std::set<int>({10}));
  CHECK(a2->getCategories() == std::set<int>({20}));
  // a category some mods had: unticking removes it from all, ticking it back restores each
  box("Armor")->setChecked(false);
  emit sub->aboutToHide();
  CHECK(a1->getCategories().empty() && a2->getCategories() == std::set<int>({20}));
  box("Armor")->setChecked(true);
  emit sub->aboutToHide();
  CHECK(a1->getCategories() == std::set<int>({10}) && a1->primaryCategory() == 10);
  CHECK(a2->getCategories() == std::set<int>({20}));

  // the clicked row outside the selection is refreshed too
  r.open("B1", {"A1"});
  sub = r.find(*r.menu, "Categories")->menu();
  box("Boots")->setChecked(true);
  calls.clear();
  emit sub->aboutToHide();
  CHECK(r.info("B1")->categorySet(11) && a1->categorySet(11));
  CHECK(calls.contains(QString("notify %1").arg(ModInfo::getIndex("B1"))));

  // the primary category: only chosen, never applied by passing over it
  a1->m_categories = {10, 20};
  a1->m_primary    = 10;
  a2->m_categories = {20};
  a2->m_primary    = 20;
  r.open("A1", {"A1", "A2"});
  QMenu* primary = r.find(*r.menu, "Primary category")->menu();
  emit primary->aboutToShow();
  const auto radio = [&](const QString& name) -> QRadioButton* {
    for (QAction* a : primary->actions()) {
      auto* w = qobject_cast<QWidgetAction*>(a);
      auto* b = w ? qobject_cast<QRadioButton*>(w->defaultWidget()) : nullptr;
      if (b && b->text() == name) {
        return b;
      }
    }
    return nullptr;
  };
  CHECK(radio("Armor") && radio("Armor")->isChecked());
  // from A to Z
  CHECK(primary->actions().size() == 2 &&
        qobject_cast<QWidgetAction*>(primary->actions()[0])->defaultWidget() == radio("Armor"));
  calls.clear();
  emit primary->aboutToHide();
  CHECK(calls.isEmpty() && a2->primaryCategory() == 20);
  radio("Weapons && more")->setChecked(true);
  emit primary->aboutToHide();
  CHECK(calls == N{"setPrimary A1,A2 20"});
  emit primary->aboutToHide();
  CHECK(calls.size() == 1);
  // a primary picked there is not undone by putting a category back
  sub = r.find(*r.menu, "Categories")->menu();
  box("Boots")->setChecked(true);
  emit sub->aboutToHide();
  box("Boots")->setChecked(false);
  emit sub->aboutToHide();
  CHECK(a1->primaryCategory() == 20);
}

// ---- the commands that go next to a mod, rows that expand and odd selections

void nextToAMod()
{
  Rig r;
  const auto filled = [&](const QString& name) {
    auto menu = std::make_unique<ModListGlobalContextMenu>(r.core, r.view.get(),
                                                           r.index(name), nullptr);
    emit menu->aboutToShow();
    return menu;
  };
  // nothing goes next to a backup
  auto backup              = filled("B1_backup");
  const QStringList beside = Rig::entries(*backup);
  CHECK(!beside.contains("Install mod above…") && !beside.contains("Install mod..."));
  CHECK(beside.contains("Enable all"));
  // sorted by something else, no position means anything
  r.view->m_sortColumn = ModList::COL_NAME;
  CHECK(Rig::entries(*filled("A2")).contains("Install mod..."));
  r.view->m_sortColumn = ModList::COL_PRIORITY;

  // the form with the three profile backup commands: install goes above the mod
  QStringList ran;
  const auto note = [&](const QString& what) {
    return std::function<void()>([&ran, what] {
      ran << what;
    });
  };
  ModListGlobalContextMenu next(r.core, r.view.get(), r.index("A1"), nullptr,
                                note("create"), note("restore"), note("delete"));
  emit next.aboutToShow();
  const QStringList entries = Rig::entries(next);
  CHECK(entries.contains("Install mod above…"));
  CHECK(entries.contains("Create mod list backup") &&
        !entries.contains("Create plugin order backup"));
  for (QAction* a : next.actions()) {
    if (a->text() == "Restore mod list backup…" || a->text() == "Install mod above…") {
      calls.clear();
      a->trigger();
      if (a->text() == "Install mod above…") {
        CHECK(calls == N{"installMod A1"});
      }
    }
  }
  CHECK(ran == N{"restore"});
}

void expandableRows()
{
  Rig r;
  const int sepA = ModInfo::getIndex("SepA"), a1 = ModInfo::getIndex("A1");
  r.core.list.parents = {sepA, a1};
  r.view->expand(r.index("SepA"));
  r.open("A1");
  CHECK(r.has("Expand all") && r.has("Collapse all") && r.has("Collapse others"));
  // the others close; the clicked row stays as it was
  r.run("Collapse others");
  CHECK(!r.view->isExpanded(r.index("SepA")) && !r.view->isExpanded(r.index("A1")));
  r.view->expand(r.index("SepA"));
  r.view->expand(r.index("A1"));
  r.open("A1");
  r.run("Collapse others");
  CHECK(!r.view->isExpanded(r.index("SepA")) && r.view->isExpanded(r.index("A1")));
  r.run("Collapse all");
  CHECK(!r.view->isExpanded(r.index("A1")));
  r.run("Expand all");
  CHECK(r.view->isExpanded(r.index("SepA")) && r.view->isExpanded(r.index("A1")));
  // a row with nothing under it has none of these
  r.open("A2");
  CHECK(!r.has("Collapse others"));
}

// a group's heading among the selected rows decides nothing
void headingSelected()
{
  Rig r;
  const int b1 = ModInfo::getIndex("B1");
  // A1 is on; the heading's row would be B1's, which is off
  r.core.list.headings = {b1};
  r.open("A1", {"A1", "B1"});
  CHECK(r.has("Disable selected") && !r.has("Enable selected"));
}

// "Open folder" keeps a divider where asked and shows the folder chosen
void openFolderMenu()
{
  Rig r;
  QMenu menu;
  QDir().mkpath(g_root + "/there");
  QMenu* folders = addOpenFolderMenu(
      &menu, {{"There", g_root + "/there"}, {"", ""}, {"Gone", g_root + "/gone"}});
  CHECK(folders->actions().size() == 3);
  CHECK(folders->actions().value(1)->isSeparator());
  CHECK(!folders->actions().value(2)->isEnabled());
  folders->actions().value(0)->trigger();
  CHECK(g_explored == N{g_root + "/there"});
}

// an endorsement Nexus doesn't allow yet can still be asked for
void endorseNever()
{
  Rig r;
  auto a1        = r.info("A1");
  a1->m_nexusId  = 5;
  a1->m_endorsed = EndorsedState::ENDORSED_NEVER;
  r.open("A1");
  CHECK(r.run("Nexus/Endorse") == N{"setEndorsed 1 A1"});
}

void categoryOddities()
{
  Rig r;
  auto a1          = r.info("A1");
  a1->m_categories = {10, 20};
  a1->m_primary    = 10;
  r.open("A1");
  QMenu* sub     = r.find(*r.menu, "Categories")->menu();
  const auto box = [&](const QString& name) -> QCheckBox* {
    for (auto* b : sub->findChildren<QCheckBox*>()) {
      if (b->text() == name) {
        return b;
      }
    }
    return nullptr;
  };
  // the primary category unticked and ticked again is the primary again
  box("Armor")->setChecked(false);
  emit sub->aboutToHide();
  CHECK(a1->primaryCategory() == 20);
  // Moving across Primary while Armor is unticked is not a primary edit.
  auto* hover = r.find(*r.menu, "Primary category")->menu();
  calls.clear();
  emit hover->aboutToShow();
  emit hover->aboutToHide();
  CHECK(calls.isEmpty());
  box("Armor")->setChecked(true);
  emit sub->aboutToHide();
  CHECK(a1->getCategories() == std::set<int>({10, 20}) && a1->primaryCategory() == 10);

  // a category without a name is logged and has no button; with the primary among
  // those, passing over the submenu picks nothing
  r.open("A1");
  r.categories.unnamed = {static_cast<unsigned int>(r.categories.getCategoryIndex(10))};
  QMenu* primary       = r.find(*r.menu, "Primary category")->menu();
  kit::logLines().clear();
  emit primary->aboutToShow();
  CHECK(kit::logHas("failed to create category checkbox: no name"));
  CHECK(primary->actions().size() == 1);
  CHECK(primary->findChildren<QRadioButton*>().size() == 1);
  calls.clear();
  emit primary->aboutToHide();
  CHECK(calls.isEmpty() && a1->primaryCategory() == 10);

  // Stale category IDs cannot be looked up after a deletion.
  r.categories.unnamed.clear();
  a1->m_categories.insert(901);
  try {
    emit primary->aboutToShow();
    CHECK(primary->actions().size() == 2);
    emit primary->aboutToHide();
    CHECK(calls.isEmpty() && a1->primaryCategory() == 10);
  } catch (const std::exception&) {
    CHECK(false && "A removed category must not prevent the menu from opening");
  }
}

void categorySelection()
{
  Rig r;
  auto a1 = r.info("A1");
  auto a2 = r.info("A2");
  a1->setCategory(10, true);
  a1->setCategory(20, true);
  r.core.list.headings = {static_cast<int>(ModInfo::getIndex("B1"))};
  r.open("A1", {"A2", "Game", "B1", "B1_backup", "Overwrite"});
  auto* sub = r.find(*r.menu, "Categories")->menu();
  for (auto* box : sub->findChildren<QCheckBox*>()) {
    if (box->text() == "Boots") {
      box->setChecked(true);
    }
  }
  emit sub->aboutToHide();
  CHECK(a1->categorySet(11) && a2->categorySet(11));
  auto* primary = r.find(*r.menu, "Primary category")->menu();
  emit primary->aboutToShow();
  for (auto* radio : primary->findChildren<QRadioButton*>()) {
    if (radio->text() == "Weapons && more") {
      radio->setChecked(true);
    }
  }
  calls.clear();
  emit primary->aboutToHide();
  CHECK(calls == N{"setPrimary A1,A2 20"});
  CHECK(a1->primaryCategory() == 20 && a2->primaryCategory() == 20);
  for (auto* name : {"SepA", "B1", "Game", "B1_backup", "Overwrite"}) {
    CHECK(r.info(name)->getCategories().empty());
  }

  // Closing a submenu on a refresh must not apply choices to a replacement.
  r.open("A1");
  primary = r.find(*r.menu, "Primary category")->menu();
  emit primary->aboutToShow();
  for (auto* radio : primary->findChildren<QRadioButton*>()) {
    if (radio->text() == "Armor") {
      radio->setChecked(true);
    }
  }
  std::swap(ModInfo::all[1], ModInfo::all[2]);
  calls.clear();
  emit primary->aboutToHide();
  CHECK(calls.isEmpty());
  CHECK(a1->primaryCategory() == 20 && a2->primaryCategory() == 20);
}

// ---- no selection

void toolbarMenus()
{
  Rig r;
  QMenu menu;
  ModListContextMenu::populateAllModsMenu(&menu, r.view.get());
  CHECK(Rig::entries(menu) == N({"Install mod...", "Check for updates",
                                 "Auto assign categories"}));
  calls.clear();
  for (auto* a : menu.actions()) {
    a->trigger();
  }
  CHECK(calls == N({"installMod ", "checkAll", "assignCategories"}));
  const auto show = [&](const QStringList& rows) {
    r.select(rows);
    ModListContextMenu::populateAddToListMenu(&menu, r.view.get());
    return Rig::entries(menu);
  };
  const auto blocked = [&](const QStringList& rows) {
    const auto names = show(rows);
    return names == N{"Sort by priority and select one mod or separator."} &&
           !menu.actions().front()->isEnabled();
  };
  CHECK(blocked({}));
  CHECK(blocked({"A1", "B1"}));
  CHECK(blocked({"Overwrite"}));
  CHECK(blocked({"B1_backup"}));
  r.core.list.headings.insert(r.index("A2").row());
  CHECK(blocked({"A2"}));
  r.core.list.headings.clear();
  r.view->m_sortColumn = -1;
  CHECK(blocked({"A1"}));
  r.view->m_sortColumn = ModList::COL_PRIORITY;
  CHECK(show({"A1"}) == N({"Install mod above…", "Create empty mod above",
                           "Create separator above"}));
  calls.clear();
  for (auto* a : menu.actions()) {
    a->trigger();
  }
  CHECK(calls == N({"installMod A1", "createEmptyMod A1", "createSeparator A1"}));
  calls.clear();
  r.select({"B1"});
  for (auto* a : menu.actions()) {
    a->trigger();
  }
  CHECK(calls.isEmpty());
  r.select({"A1"});
  r.view->m_sortOrder = Qt::DescendingOrder;
  menu.actions().front()->trigger();
  CHECK(calls.isEmpty());
  CHECK(show({"B1"}) == N({"Install mod below…", "Create empty mod below",
                           "Create separator above"}));
  CHECK(show({"SepA"}) == N({"Install mod inside…", "Create empty mod inside",
                             "Create separator above"}));
  // The row number survived, but a refresh put a different mod there.
  std::swap(ModInfo::all[0], ModInfo::all[1]);
  menu.actions().front()->trigger();
  CHECK(calls.isEmpty());
}

void nothingSelected()
{
  Rig r;
  r.view->selectionModel()->clearSelection();
  ModListContextMenu menu(r.index("A2"), r.core, &r.categories, r.view.get());
  calls.clear();
  for (QAction* a : menu.actions()) {
    if (a->text().startsWith("Remove…")) {
      a->trigger();
    }
  }
  CHECK(calls == N{"removeMods A2"});
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("modmenu_test");
  g_root = kit::scratch("modmenu");

  const std::pair<const char*, void (*)()> parts[] = {
      {"regular", regular},       {"several", several},     {"nexus", nexus},
      {"folders", folders},       {"separators", separators}, {"others", others},
      {"wholeList", wholeList},   {"categories", categories},
      {"nothingSelected", nothingSelected},
      {"toolbarMenus", toolbarMenus},
      {"nextToAMod", nextToAMod},
      {"expandableRows", expandableRows},
      {"headingSelected", headingSelected},
      {"categorySelection", categorySelection},
      {"openFolderMenu", openFolderMenu},
      {"endorseNever", endorseNever},
      {"categoryOddities", categoryOddities}};
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }
  ModInfo::all.clear();
  return kit::finish("modmenu_test");
}
