// MO2 Revamped: tests for modlistview.cpp (not shipped), the left pane's tree: grouping and
// collapsible separators, moving between mods, the counter and the filters, the conflict
// marks, the switches and the separators' colors as painted, the mouse and the keyboard, the
// context menu, drops from Explorer and the saved layout, and what its delegates, counters,
// scroll bar marks and drop card paint (modlistview_paint.inc). The real mod list, its sort,
// priority and grouping proxies, delegates and settings; the core, the profile, the list's
// commands and menus are stand-ins (modlistview_fakes.h) and Explorer is never opened.
// modlistview.cpp is part of this source. Offscreen platform: its own cursor and clipboard.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modlistview_test
#include "categories.h"
#include "copyeventfilter.h"
#include "drophint.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "fluentperf.h"
#include "fluentstatusdelegate.h"
#include "fluentswitch.h"
#include "messagedialog.h"
#include "modconflicticondelegate.h"
#include "modcontenticondelegate.h"
#include "modelutils.h"
#include "modflagicondelegate.h"
#include "modlistbypriorityproxy.h"
#include "modlistdropinfo.h"
#include "modlisthost.h"
#include "modlistversiondelegate.h"
#include "modlistview.h"
#include "modrules.h"
#include "nexusinterface.h"
#include "qtgroupingproxy.h"
#include "selfupdater.h"
#include "settings.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "usertheme.h"
#include "viewmarkingscrollbar.h"

#include "test_modinfo.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"

#include <filesystemutilities.h>
#include <report.h>
#include <utility.h>
#include <widgetutility.h>

#include <QApplication>
#include <QProxyStyle>
#include <QClipboard>
#include <QCursor>
#include <QDragEnterEvent>
#include <QFontDatabase>
#include <QFrame>
#include <QHeaderView>
#include <QHelpEvent>
#include <QInputDialog>
#include <QMimeData>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QProxyStyle>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTest>
#include <QToolTip>
#include <QVBoxLayout>

// Explorer: never opened, only recorded
namespace testShell
{
static QStringList explored;
static bool throws = false;
inline bool Explore(const QString& path)
{
  explored << path;
  if (throws) {
    throw std::runtime_error("explorer broke");
  }
  return true;
}
// the new version's page of a mod from another site (mod.io)
inline void Open(const QUrl& url)
{
  explored << url.toString();
}
}  // namespace testShell

#define shell testShell
#include "modlistview.cpp"
#undef shell

void setExceptionHandlers() {}

// what other files of the program define
static QStringList g_toasts;
void MessageDialog::showMessage(const QString& text, QWidget*, bool)
{
  g_toasts << text;
}
UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}
QUrl ModInfo::parseCustomURL() const
{
  if (!hasCustomURL() || url().isEmpty()) {
    return {};
  }
  const QUrl page = QUrl::fromUserInput(url());
  const QString scheme = page.scheme().toLower();
  if (!page.isValid() || (scheme != "http" && scheme != "https") ||
      page.host().isEmpty()) {
    return {};
  }
  return page;
}

bool ModInfo::updatePageOutsideNexus() const
{
  return nexusId() <= 0 && parseCustomURL().isValid();
}

bool ModInfo::isReservedModName(const QString& name)
{
  return ModRules::isReservedModName(name, {});
}

// what organizermodlisthost.cpp defines for the program
ModListDropInfo::ModListDropInfo(const QMimeData* mimeData, OrganizerCore& core)
    : ModListDropInfo(mimeData,
                      {[] {
                         return QStringList({"zip", "7z"});
                       },
                       [&core] {
                         return core.modsPath();
                       },
                       [&core] {
                         return core.overwritePath();
                       },
                       [] {
                         return QString("Overwrite");
                       }})
{}

// ---- the profile, on the registry's mods

size_t Profile::numMods() const
{
  return ModInfo::getNumMods();
}

bool Profile::modEnabled(unsigned int index) const
{
  const auto it = enabled.find(ModInfo::getByIndex(index)->name());
  return it != enabled.end() && it->second;
}

int Profile::getModPriority(unsigned int index) const
{
  const QString name = ModInfo::getByIndex(index)->name();
  return static_cast<int>(std::find(order.begin(), order.end(), name) - order.begin());
}

const std::map<int, unsigned int>& Profile::getAllIndexesByPriority()
{
  m_byPriority.clear();
  int priority = 0;
  for (const QString& name : order) {
    const unsigned int index = ModInfo::getIndex(name);
    if (index != UINT_MAX) {
      m_byPriority[priority++] = index;
    }
  }
  return m_byPriority;
}

// the view's private parts (ModListContextMenu is its friend)
struct ModListContextMenu::Peek
{
  static QColor marker(ModListView& v, const QModelIndex& i) { return v.markerColor(i); }
  static std::vector<ModInfo::EFlag> flags(ModListView& v, const QModelIndex& i,
                                           bool* compact = nullptr)
  {
    return v.modFlags(i, compact);
  }
  static std::vector<ModInfo::EConflictFlag>
  conflicts(ModListView& v, const QModelIndex& i, bool* compact = nullptr)
  {
    return v.conflictFlags(i, compact);
  }
  static std::set<int> contents(ModListView& v, const QModelIndex& i, bool* children)
  {
    return v.contents(i, children);
  }
  static QList<QString> contentIcons(ModListView& v, const QModelIndex& i)
  {
    return v.contentsIcons(i);
  }
  static QString contentTooltip(ModListView& v, const QModelIndex& i)
  {
    return v.contentsTooltip(i);
  }
  static QModelIndex next(ModListView& v, const QModelIndex& i) { return v.nextIndex(i); }
  static QModelIndex prev(ModListView& v, const QModelIndex& i) { return v.prevIndex(i); }
  static QModelIndex toView(ModListView& v, const QModelIndex& i)
  {
    return v.indexModelToView(i);
  }
  static QModelIndexList toView(ModListView& v, const QModelIndexList& i)
  {
    return v.indexModelToView(i);
  }
  static QModelIndexList toModel(ModListView& v, const QModelIndexList& i)
  {
    return v.indexViewToModel(i);
  }
  static QModelIndexList selectedIndexes(ModListView& v) { return v.selectedIndexes(); }
  static void updateBranches(ModListView& v) { v.updateBranchDecoration(); }
  static void filterActive(ModListView& v, bool on) { v.onModFilterActive(on); }
  static void markersAndPlugins(ModListView& v) { v.refreshMarkersAndPlugins(); }
  static bool toggle(ModListView& v) { return v.toggleSelectionState(); }
  static ModListSortProxy*& sortProxy(ModListView& v) { return v.m_sortProxy; }
  static void move(ModListView& v, QMouseEvent* e) { v.mouseMoveEvent(e); }
  static void dragging(ModListView& v, bool inMove) { v.m_inDragMoveEvent = inMove; }
  static void startOpenTimer(ModListView& v) { v.m_openTimer.start(1, &v); }
  static bool openTimerActive(const ModListView& v) { return v.m_openTimer.isActive(); }
  static void setDragState(ModListView& v, bool on)
  {
    v.setState(on ? ModListView::DraggingState : ModListView::NoState);
  }
  static DropHintOverlay* hint(ModListView& v) { return v.m_dropHint; }
  static bool atEnd(ModListView& v) { return v.m_externalArchivesAtEnd; }
  static void commit(ModListView& v, QWidget* editor) { v.commitData(editor); }
  static bool edit(ModListView& v, const QModelIndex& i,
                   QAbstractItemView::EditTrigger trigger)
  {
    return v.edit(i, trigger, nullptr);
  }
  static bool isEditing(ModListView& v)
  {
    return v.state() == ModListView::EditingState;
  }
  static bool refreshing(ModListView& v) { return v.m_refreshMarkersTimer.isActive(); }
  static ModListViewMarkingScrollBar* bar(ModListView& v)
  {
    return static_cast<ModListViewMarkingScrollBar*>(v.m_scrollbar);
  }
};

using Peek = ModListContextMenu::Peek;

// where the tree shows a row (QTreeView says it to everyone)
QRect shownAt(const QTreeView& view, const QModelIndex& index)
{
  return view.visualRect(index);
}

namespace
{
// ---- a mod with conflicts

class ViewMod : public TestMod
{
public:
  using TestMod::TestMod;
  std::set<unsigned int> over, under, archiveOver, archiveUnder, looseOver, looseUnder;
  // how many other mods share files with this one
  std::size_t conflictCount = 0;

  std::size_t getConflictingModCount() const override { return conflictCount; }

  const std::set<unsigned int>& getModOverwrite() const override { return over; }
  const std::set<unsigned int>& getModOverwritten() const override { return under; }
  const std::set<unsigned int>& getModArchiveOverwrite() const override
  {
    return archiveOver;
  }
  const std::set<unsigned int>& getModArchiveOverwritten() const override
  {
    return archiveUnder;
  }
  const std::set<unsigned int>& getModArchiveLooseOverwrite() const override
  {
    return looseOver;
  }
  const std::set<unsigned int>& getModArchiveLooseOverwritten() const override
  {
    return looseUnder;
  }

  static QSharedPointer<ViewMod> make(const QString& name)
  {
    QSharedPointer<ViewMod> mod(new ViewMod(name));
    collection().push_back(mod);
    reindex();
    return mod;
  }
};

// ---- the mod list's host, on the same profile

class Host : public IModListHost
{
public:
  Profile* profile = nullptr;
  QString root;
  QStringList messages, errors, calls;

  QString nameOf(unsigned int i) const { return ModInfo::getByIndex(i)->name(); }
  bool hasProfile() const override { return true; }
  bool modEnabled(unsigned int i) const override { return profile->modEnabled(i); }
  int modPriority(unsigned int i) const override { return profile->getModPriority(i); }
  bool setModPriority(unsigned int i, int& priority) override
  {
    const std::map<int, unsigned int> byPriority = profile->getAllIndexesByPriority();
    const int old = modPriority(i);
    const auto changes = ModRules::planMove(
        byPriority, old, priority, static_cast<int>(profile->order.size()), i);
    if (changes.empty()) {
      return false;
    }
    std::vector<QString> next = profile->order;
    for (const auto& c : changes) {
      next[c.priority] = nameOf(c.index);
    }
    profile->order = next;
    calls << QString("priority %1 %2").arg(nameOf(i)).arg(priority);
    return true;
  }
  void setModEnabled(unsigned int i, bool on) override
  {
    profile->enabled[nameOf(i)] = on;
    calls << QString("enable %1 %2").arg(nameOf(i)).arg(on);
  }
  void setModsEnabled(const QList<unsigned int>& on,
                      const QList<unsigned int>& off) override
  {
    for (unsigned int i : on) {
      setModEnabled(i, true);
    }
    for (unsigned int i : off) {
      setModEnabled(i, false);
    }
  }
  void cancelModlistWrite() override {}
  void writeModlist() override {}
  bool writeModlistNow(bool) override { return true; }
  void refreshModStatus() override {}
  void modStatusChanged(const QList<unsigned int>&) override {}
  std::optional<std::map<int, unsigned int>>
  modsByPriority(MOBase::IProfile*) const override
  {
    return profile->getAllIndexesByPriority();
  }
  QStringList secondaryDataFolders() const override { return {}; }
  std::optional<QString> gameNameOf(const QString&) const override { return {}; }
  std::vector<std::pair<QString, QString>> modContents() const override
  {
    return {{":/MO/gui/content/plugin", "Plugins"}};
  }
  QStringList scriptExtenderFiles(const QString&) const override { return {}; }
  QStringList removeScriptExtenderFiles(const QStringList&) override { return {}; }
  bool separatorScrollbarColors() const override { return true; }
  ModListDropInfo::Environment dropEnvironment() const override
  {
    return {[] {
              return QStringList({"zip", "7z"});
            },
            [this] {
              return root + "/mods";
            },
            [this] {
              return root + "/overwrite";
            },
            [] {
              return QString("Overwrite");
            }};
  }
  QString notesHtml(const QString& notes) const override { return notes; }
  void showMessage(const QString& m) override { messages << m; }
  void reportError(const QString& m) override { errors << m; }
  bool askRemoveScriptExtenderFiles(const QString&, const QStringList&) override
  {
    return false;
  }
  std::optional<bool> askRemoveWithScriptExtender(const QString&,
                                                  const QStringList&) override
  {
    return {};
  }
  bool askRemove(const QString&, bool) override { return false; }
  void warnScriptExtenderFilesKept(const QStringList&) override {}
  MOShared::ShellRemoveResult removeFolders(const QStringList&) override { return {}; }
};

// answers the folder drop's name question: each answer is a name, or "<cancel>"; the
// error boxes are recorded and closed
class Answers : public QObject
{
public:
  std::deque<QString> names;
  QStringList errors, prompts, proposed;

  Answers()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (auto* input = qobject_cast<QInputDialog*>(w)) {
        prompts << input->labelText();
        proposed << input->textValue();
        const QString answer = names.empty() ? "<cancel>" : names.front();
        if (!names.empty()) {
          names.pop_front();
        }
        if (answer == "<cancel>") {
          input->reject();
        } else {
          input->setTextValue(answer);
          input->accept();
        }
      } else if (auto* box = qobject_cast<QMessageBox*>(w)) {
        errors << box->text();
        box->accept();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

QString g_root;

struct Options
{
  bool separators      = true;
  bool ascending       = true;
  bool descending      = true;
  bool freshLayout     = true;
  bool wabbajackLayout = false;
  // the settings file of an earlier run, to start from what it saved
  QString ini;
};

// Early | SepA (A1 A2) | SepB (B1) | DLC (unmanaged) | Backup | Overwrite
struct Rig
{
  QString root;
  std::unique_ptr<Settings> settings;
  Profile profile, other;
  Host host;
  QObject owner;
  std::unique_ptr<OrganizerCore> core;
  std::unique_ptr<ModList> list;
  std::unique_ptr<QWidget> window;
  QFrame* card = nullptr;
  Ui::MainWindow ui;
  ModListView* view = nullptr;
  std::unique_ptr<MOShared::DirectoryEntry> directory;

  explicit Rig(const QString& name, Options options = {})
  {
    TestMod::collection().clear();
    TestMod::reindex();
    ModListViewActions::calls.clear();
    ModListViewActions::copyResult  = ModListViewActions::CopyResult::Copied;
    ModListViewActions::copyWrites  = {"file.txt"};
    ModListViewActions::throwOnInfo = ModListViewActions::throwOnVisit = false;
    ModListContextMenu::shown.clear();
    ModListContextMenu::hook      = {};
    ModListContextMenu::throwKind = 0;
    testShell::explored.clear();
    testShell::throws                    = false;
    InstanceManager::singleton().current = QString();

    root = kit::scratch("modlistview-" + name);
    for (const char* d : {"mods", "base", "overwrite", "settings"}) {
      QDir().mkpath(root + "/" + d);
    }
    if (!options.ini.isEmpty()) {
      CHECK(QFile::copy(options.ini, root + "/settings/ModOrganizer.ini"));
    }
    if (!options.freshLayout) {
      QSettings ini(root + "/settings/ModOrganizer.ini", QSettings::IniFormat);
      ini.setValue("Settings/fluent_v4_mod_columns_applied", true);
      ini.setValue("Settings/fluent_v4_mod_flags_shown", true);
    }
    if (options.wabbajackLayout) {
      QSettings ini(root + "/settings/ModOrganizer.ini", QSettings::IniFormat);
      ini.setValue("Settings/mo2r_list_columns", true);
    }
    settings = std::make_unique<Settings>(root + "/settings/ModOrganizer.ini", true);
    settings->interface().setCollapsibleSeparators(options.ascending,
                                                   options.descending);

    add("Early", true);
    if (options.separators) {
      separator("SepA", QColor(10, 120, 40));
    }
    add("A1", true);
    add("A2", false);
    if (options.separators) {
      separator("SepB", QColor());
    }
    add("B1", true);
    add("DLC", true)->m_foreign = true;
    mod("DLC")->m_regular       = false;
    add("Backup", false)->m_backup = true;
    mod("Backup")->m_regular       = false;
    auto overwrite                 = add("Overwrite", true);
    overwrite->m_overwrite         = true;
    overwrite->m_regular           = false;

    host.profile = &profile;
    host.root    = root;
    list         = std::make_unique<ModList>(host, nullptr);
    // the profile follows a renamed mod (OrganizerCore does that for the real one)
    QObject::connect(list.get(), &ModList::modRenamed, list.get(),
                     [this](const QString& from, const QString& to) {
                       profile.enabled[to] = profile.enabled[from];
                       profile.enabled.erase(from);
                       std::replace(profile.order.begin(), profile.order.end(), from,
                                    to);
                     });
    core         = std::make_unique<OrganizerCore>();
    directory    = std::make_unique<MOShared::DirectoryEntry>(L"data", nullptr, 0);
    core->m_settings  = settings.get();
    core->m_list      = list.get();
    core->m_profile   = &profile;
    core->m_directory = directory.get();
    core->root        = root;
    core->makeMod     = [this](const QString& modName) -> MOBase::IModInterface* {
      auto m = add(modName, false);
      QDir().mkpath(m->m_path);
      kit::write(m->m_path + "/meta.ini");
      list->notifyChange(-1);
      return m.data();
    };

    window = std::make_unique<QWidget>();
    card   = new QFrame(window.get());
    card->setProperty("fluentCard", true);
    auto* outer = new QVBoxLayout(window.get());
    outer->addWidget(card);
    auto* layout          = new QVBoxLayout(card);
    ui.groupCombo         = new QComboBox(card);
    ui.groupCombo->addItems({"No groups", "Categories", "Nexus IDs"});
    ui.activeModsCounter    = new LCDNumber(card);
    ui.modFilterEdit        = new QLineEdit(card);
    ui.currentCategoryLabel = new QLabel(card);
    ui.clearFiltersButton   = new QPushButton("Clear", card);
    ui.clearFiltersButton->setVisible(false);
    ui.filtersSeparators = new QComboBox(card);
    ui.filtersSeparators->addItems({"Filter", "Show", "Hide"});
    ui.espList = new PluginListView;
    ui.espList->setParent(card);
    ui.espList->hide();

    view = new ModListView(card);
    // the names the saved state goes by
    view->setObjectName("modList");
    ui.groupCombo->setObjectName("groupCombo");
    view->header()->setStretchLastSection(false);
    // as mainwindow.ui sets it up
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->setEditTriggers(QAbstractItemView::EditKeyPressed |
                          QAbstractItemView::SelectedClicked);
    view->setDragEnabled(true);
    view->setAcceptDrops(true);
    view->setDropIndicatorShown(true);
    view->setDragDropMode(QAbstractItemView::DragDrop);
    view->setDefaultDropAction(Qt::MoveAction);
    view->setAlternatingRowColors(true);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setIndentation(20);
    view->setItemsExpandable(true);
    view->setSortingEnabled(true);
    view->setExpandsOnDoubleClick(false);
    layout->addWidget(view);

    view->setup(*core, CategoryFactory::instance(), nullptr, &ui);
    window->resize(1000, 700);
    window->show();
    QCoreApplication::processEvents();
  }

  ~Rig()
  {
    window.reset();
    core.reset();
    list.reset();
  }

  QSharedPointer<ViewMod> add(const QString& name, bool on)
  {
    auto m    = ViewMod::make(name);
    m->m_path = root + "/mods/" + name;
    QDir().mkpath(m->m_path);
    profile.enabled[name] = on;
    // Overwrite stays last
    auto at = std::find(profile.order.begin(), profile.order.end(), "Overwrite");
    profile.order.insert(at, name);
    return m;
  }
  void separator(const QString& name, const QColor& color)
  {
    auto m         = add(name, false);
    m->m_separator = true;
    m->m_regular   = false;
    m->m_canEnable = false;
    m->m_color     = color;
  }
  QSharedPointer<ViewMod> mod(const QString& name) const
  {
    return ModInfo::getByIndex(ModInfo::getIndex(name)).staticCast<ViewMod>();
  }
  unsigned int id(const QString& name) const { return ModInfo::getIndex(name); }

  QModelIndex source(const QString& name, int column = ModList::COL_NAME) const
  {
    return list->index(static_cast<int>(id(name)), column);
  }
  QModelIndex at(const QString& name, int column = ModList::COL_NAME) const
  {
    return Peek::toView(*view, source(name, column));
  }
  QString nameOf(const QModelIndex& index) const
  {
    const QVariant m = index.data(ModList::IndexRole);
    return m.isValid() ? ModInfo::getByIndex(m.toInt())->name()
                       : "[" + index.data().toString() + "]";
  }
  QString selected() const
  {
    QStringList names;
    for (const auto& i : view->selectionModel()->selectedRows()) {
      names << nameOf(i);
    }
    names.sort();
    return names.join(' ');
  }
  void select(const QStringList& names)
  {
    view->selectionModel()->clearSelection();
    for (const QString& n : names) {
      view->selectionModel()->select(
          at(n, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    if (!names.isEmpty()) {
      view->selectionModel()->setCurrentIndex(at(names.last(), ModList::COL_NAME),
                                              QItemSelectionModel::NoUpdate);
    }
  }
  QString order() const
  {
    QStringList names;
    for (const auto& n : profile.order) {
      names << n;
    }
    return names.join(' ');
  }
  bool key(int k, Qt::KeyboardModifiers m = Qt::NoModifier)
  {
    QKeyEvent e(QEvent::KeyPress, k, m);
    return QApplication::sendEvent(view, &e);
  }
  // two mods of one Nexus page, grouped by it: the heading over them
  QModelIndex groupByPage()
  {
    mod("A1")->m_nexusId = 5;
    mod("A2")->m_nexusId = 5;
    ui.groupCombo->setCurrentIndex(2);
    for (int i = 0; i < view->model()->rowCount(); ++i) {
      const QModelIndex index = view->model()->index(i, 0);
      if (!index.data(ModList::IndexRole).isValid()) {
        return index;
      }
    }
    CHECK(false);
    return {};
  }
  QPoint centre(const QString& name, int column = ModList::COL_NAME) const
  {
    return shownAt(*view, at(name, column)).center();
  }
};

void wait(int ms = 80)
{
  QTest::qWait(ms);
}

// until the marks followed the last change of the selection
void settle(ModListView& v)
{
  CHECK(QTest::qWaitFor(
      [&v] {
        return !Peek::refreshing(v);
      },
      5000));
}

// ---- grouping and separators

void grouping()
{
  Rig r("grouping");
  ModListView& v = *r.view;
  CHECK(v.sortColumn() == ModList::COL_PRIORITY);
  CHECK(v.sortOrder() == Qt::AscendingOrder);
  CHECK(v.groupByMode() == ModListView::GroupByMode::SEPARATOR);
  CHECK(v.hasCollapsibleSeparators());
  CHECK(v.rootIsDecorated());
  // the separators' filter is decided by the grouping
  CHECK(!r.ui.filtersSeparators->isEnabled());
  CHECK(r.ui.filtersSeparators->currentIndex() == ModListSortProxy::SeparatorFilter);
  // mods are under their separator, those before the first one at the top
  CHECK(r.nameOf(r.at("A1").parent()) == "SepA");
  CHECK(r.nameOf(r.at("B1").parent()) == "SepB");
  CHECK(!r.at("Early").parent().isValid());
  CHECK(v.isExpanded(r.at("SepA", 0)) && v.isExpanded(r.at("SepB", 0)));

  // a collapsed separator stays so after grouping by something else and back
  v.collapse(r.at("SepA", 0));
  r.ui.groupCombo->setCurrentIndex(1);
  CHECK(v.groupByMode() == ModListView::GroupByMode::CATEGORY);
  CHECK(!v.hasCollapsibleSeparators());
  CHECK(r.ui.filtersSeparators->isEnabled());
  r.ui.groupCombo->setCurrentIndex(2);
  CHECK(v.groupByMode() == ModListView::GroupByMode::NEXUS_ID);
  // no mod shares a Nexus ID: nothing to open, no branch slot
  CHECK(!v.rootIsDecorated());
  r.ui.groupCombo->setCurrentIndex(0);
  CHECK(v.groupByMode() == ModListView::GroupByMode::SEPARATOR);
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  CHECK(v.isExpanded(r.at("SepB", 0)));
  v.expand(r.at("SepA", 0));
  r.ui.groupCombo->setCurrentIndex(1);
  r.ui.groupCombo->setCurrentIndex(0);
  CHECK(v.isExpanded(r.at("SepA", 0)));

  // sorted by anything but priority, the list is flat
  v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
  CHECK(v.sortColumn() == ModList::COL_NAME);
  CHECK(v.groupByMode() == ModListView::GroupByMode::NONE);
  CHECK(!r.at("A1").parent().isValid());
  CHECK(!v.rootIsDecorated());
  CHECK(r.ui.filtersSeparators->isEnabled());
  v.sortByColumn(ModList::COL_PRIORITY, Qt::DescendingOrder);
  CHECK(v.sortOrder() == Qt::DescendingOrder);
  CHECK(v.groupByMode() == ModListView::GroupByMode::SEPARATOR);
  // upside down, a mod is under the separator shown above it
  CHECK(r.nameOf(r.at("A1").parent()) == "SepB");
  CHECK(!r.at("B1").parent().isValid());

  // the setting turned off for one direction only: refresh() applies it
  r.settings->interface().setCollapsibleSeparators(true, false);
  v.refresh();
  CHECK(v.groupByMode() == ModListView::GroupByMode::NONE);
  v.sortByColumn(ModList::COL_PRIORITY, Qt::AscendingOrder);
  CHECK(v.groupByMode() == ModListView::GroupByMode::SEPARATOR);
}

void noSeparators()
{
  Options o;
  o.separators = false;
  Rig r("noseparators", o);
  ModListView& v = *r.view;
  CHECK(v.groupByMode() == ModListView::GroupByMode::SEPARATOR);
  CHECK(!v.rootIsDecorated());
  CHECK(v.removedIndentation(r.at("A1", 0)) == 0);
  // the first separator brings the gutter back
  r.separator("SepNew", QColor());
  r.list->notifyChange(-1);
  CHECK(v.rootIsDecorated());
  CHECK(v.removedIndentation(r.at("A1", 0)) == v.indentation());
}

void perProfileSeparators()
{
  Rig r("perprofile");
  ModListView& v = *r.view;
  r.settings->interface().setCollapsibleSeparatorsPerProfile(true);
  v.collapse(r.at("SepB", 0));
  r.other.order   = r.profile.order;
  r.other.enabled = r.profile.enabled;
  r.other.storeSetting("UserInterface", "collapsed_separators", QStringList{"SepA"});
  r.core->m_profile = &r.other;
  r.host.profile    = &r.other;
  emit r.core->profileChanged(&r.profile, &r.other);
  CHECK(r.profile.stored["UserInterface/collapsed_separators"].toStringList() ==
        QStringList{"SepB"});
  r.list->notifyChange(-1);
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  // without the setting nothing is read or written
  r.settings->interface().setCollapsibleSeparatorsPerProfile(false);
  r.profile.stored.clear();
  emit r.core->profileChanged(&r.profile, &r.other);
  CHECK(r.profile.stored.empty());
}

// ---- moving between mods

void navigation()
{
  Rig r("navigation");
  ModListView& v = *r.view;
  const auto next = [&](const QString& from) {
    const auto n = v.nextMod(r.id(from));
    return n ? ModInfo::getByIndex(*n)->name() : QString("-");
  };
  const auto prev = [&](const QString& from) {
    const auto n = v.prevMod(r.id(from));
    return n ? ModInfo::getByIndex(*n)->name() : QString("-");
  };
  // separators, backups and Overwrite are skipped
  CHECK(next("A1") == "A2");
  CHECK(next("A2") == "B1");
  CHECK(next("Early") == "A1");
  CHECK(next("B1") == "DLC");
  CHECK(prev("B1") == "A2");
  CHECK(prev("A1") == "Early");
  CHECK(prev("DLC") == "B1");
  // flat, the same
  v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
  CHECK(next("A1") == "A2");
  CHECK(next("A2") == "B1");
  CHECK(prev("B1") == "A2");
  // after the last it wraps to the first
  CHECK(next("Early") == "A1");

  // alone among what is skipped: none
  v.sortByColumn(ModList::COL_PRIORITY, Qt::AscendingOrder);
  for (const char* n : {"A1", "A2", "B1", "DLC"}) {
    r.mod(n)->m_backup = true;
  }
  CHECK(next("Early") == "-");
  CHECK(prev("Early") == "-");
  for (const char* n : {"A1", "A2", "B1", "DLC"}) {
    r.mod(n)->m_backup = false;
  }

  // grouped, the headings are no mods
  r.groupByPage();
  v.expandAll();
  const QString after = next("A1");
  CHECK(after != "-" && !after.startsWith("["));
  const QString before = prev("A2");
  CHECK(before != "-" && !before.startsWith("["));
  CHECK(!Peek::next(v, QModelIndex()).isValid());
  CHECK(!Peek::prev(v, QModelIndex()).isValid());
}

void scrolling()
{
  Rig r("scrolling");
  ModListView& v = *r.view;
  v.collapse(r.at("SepB", 0));
  v.clearFocus();
  emit r.core->modInstalled("B1");
  CHECK(v.isExpanded(r.at("SepB", 0)));
  CHECK(r.selected() == "B1");
  CHECK(r.nameOf(v.currentIndex()) == "B1");
  // an unknown name leaves the selection alone
  emit r.core->modInstalled("No such mod");
  CHECK(r.selected() == "B1");

  v.selectionModel()->clearSelection();
  v.scrollToAndSelect(QModelIndexList{r.at("A1"), r.at("A2")}, r.at("A2"));
  CHECK(r.selected() == "A1 A2");
  CHECK(r.nameOf(v.currentIndex()) == "A2");
  v.scrollToAndSelect(r.at("Early"));
  CHECK(r.nameOf(v.currentIndex()) == "Early");
  const QString kept = r.selected();
  v.scrollToAndSelect(QModelIndexList{});
  CHECK(r.selected() == kept);
  r.ui.modFilterEdit->setFocus();
  v.scrollToAndSelect(r.at("A1"));
  wait(120);
  CHECK(v.hasFocus());

  // priorities moved: the separator that moved, and a moved mod's, open
  v.collapse(r.at("SepA", 0));
  v.collapse(r.at("SepB", 0));
  emit r.list->modPrioritiesChanged({r.source("SepA", 0), r.source("B1", 0)});
  CHECK(v.isExpanded(r.at("SepA", 0)));
  CHECK(v.isExpanded(r.at("SepB", 0)));
}

// ---- the counter and the filters

void counting()
{
  Rig r("counting");
  ModListView& v = *r.view;
  QSignalSpy counted(&v, &ModListView::modCountChanged);
  v.updateModCount();
  CHECK(counted.count() == 1);
  CHECK(r.ui.activeModsCounter->value() == 3);
  QString tip = r.ui.activeModsCounter->toolTip();
  // enabled all/visible, unmanaged, backups, separators
  CHECK(tip.contains("<td align=right>3 / 4</td><td align=right>3 / 4</td>"));
  CHECK(tip.contains("Unmanaged/DLCs:&emsp;</td><td align=right>1</td><td align=right>1</td>"));
  CHECK(tip.contains("Mod backups:&emsp;</td><td align=right>1</td><td align=right>1</td>"));
  CHECK(tip.contains("Separators:&emsp;</td><td align=right>2</td><td align=right>2</td>"));

  // a search: the counter follows what is shown
  CHECK(!r.ui.clearFiltersButton->isVisible());
  r.ui.modFilterEdit->setText("A1");
  CHECK(r.ui.clearFiltersButton->isVisible());
  CHECK(r.card->property("filterActive").toBool());
  CHECK(v.isFilterActive());
  CHECK(v.isModVisible(r.id("A1")));
  CHECK(!v.isModVisible(r.id("B1")));
  CHECK(v.isModVisible(ModInfo::getByIndex(r.id("A1"))));
  CHECK(!v.isModVisible(ModInfo::getByIndex(r.id("B1"))));
  CHECK(r.ui.activeModsCounter->value() == 1);
  tip = r.ui.activeModsCounter->toolTip();
  CHECK(tip.contains("<td align=right>3 / 4</td><td align=right>1 / 1</td>"));
  CHECK(tip.contains("Mod backups:&emsp;</td><td align=right>1</td><td align=right>0</td>"));
  // the separator of the found mod stays open
  CHECK(v.isExpanded(r.at("SepA", 0)));

  // the clear button empties the search and the filters' panel
  FilterList::last->calls.clear();
  r.ui.clearFiltersButton->click();
  CHECK(r.ui.modFilterEdit->text().isEmpty());
  CHECK(FilterList::last->calls.contains("clear"));
  CHECK(!v.isFilterActive());
  CHECK(!r.ui.clearFiltersButton->isVisible());
  CHECK(!r.card->property("filterActive").toBool());
  CHECK(r.ui.activeModsCounter->value() == 3);

  // a mod's switch updates the counter
  r.list->setData(r.source("A2"), Qt::Checked, Qt::CheckStateRole);
  // (the profile tells the list)
  r.list->notifyModStateChanged({r.id("A2")});
  CHECK(r.ui.activeModsCounter->value() == 4);

  v.invalidateFilter();
  CHECK(v.isModVisible(r.id("A2")));
}

void filters()
{
  Rig r("filters");
  ModListView& v = *r.view;
  QSignalSpy quick(&v, &ModListView::quickFilterChanged);

  v.setQuickFilter(CategoryFactory::Checked);
  CHECK(FilterList::last->selected.size() == 1);
  CHECK(FilterList::last->selected[0].type == ModListSortProxy::TypeSpecial);
  CHECK(FilterList::last->selected[0].id == CategoryFactory::Checked);
  CHECK(quick.count() == 1 && quick.last()[0].toInt() == CategoryFactory::Checked);
  CHECK(v.isModVisible(r.id("A1")) && !v.isModVisible(r.id("A2")));
  CHECK(r.ui.currentCategoryLabel->toolTip() ==
        CategoryFactory::instance().getCategoryNameByID(CategoryFactory::Checked));
  CHECK(r.ui.clearFiltersButton->isVisible());

  // excluded: not a quick filter any more
  emit FilterList::last->criteriaChanged(
      {{ModListSortProxy::TypeSpecial, CategoryFactory::Checked, true}});
  CHECK(quick.last()[0].toInt() == -2);
  CHECK(!v.isModVisible(r.id("A1")) && v.isModVisible(r.id("A2")));
  CHECK(r.ui.currentCategoryLabel->toolTip().startsWith("Not "));

  // Category IDs are user-controlled and can coincide with any built-in.
  auto& factory = CategoryFactory::instance();
  const auto dataPath = qApp->property("dataPath");
  qApp->setProperty("dataPath", r.root);
  QByteArray custom;
  for (int id = CategoryFactory::Checked; id <= CategoryFactory::Tracked; ++id) {
    custom += QByteArray::number(id) + "|Local " + QByteArray::number(id) + "|0\n";
  }
  kit::write(r.root + "/categories.dat", custom);
  factory.loadCategories();
  for (int id = CategoryFactory::Checked; id <= CategoryFactory::Tracked; ++id) {
    const auto name = factory.getSpecialCategoryName(
        static_cast<CategoryFactory::SpecialCategories>(id));
    CHECK(!name.isEmpty());
    emit FilterList::last->criteriaChanged(
        {{ModListSortProxy::TypeSpecial, id, true},
         {ModListSortProxy::TypeCategory, id, false}});
    CHECK(r.ui.currentCategoryLabel->toolTip() == QString("Not %1, Local %2").arg(name).arg(id));
  }
  qApp->setProperty("dataPath", dataPath);
  factory.reset();

  // contents by the game's names, several joined, an unknown one left out
  emit FilterList::last->criteriaChanged(
      {{ModListSortProxy::TypeContent, 2, false},
       {ModListSortProxy::TypeContent, 99, false},
       {ModListSortProxy::TypeContent, 1, true}});
  CHECK(r.ui.currentCategoryLabel->toolTip() == "Textures, Not Plugins");
  CHECK(r.ui.currentCategoryLabel->text().startsWith("Textures"));

  v.setQuickFilter(-1);
  CHECK(FilterList::last->selected.empty());
  CHECK(quick.last()[0].toInt() == -1);
  CHECK(r.ui.currentCategoryLabel->text().isEmpty());
  CHECK(!v.isFilterActive());

  // the options reach the sort proxy
  v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
  v.setQuickFilter(CategoryFactory::Checked);
  emit FilterList::last->optionsChanged(ModListSortProxy::FilterAnd,
                                        ModListSortProxy::SeparatorShow);
  CHECK(v.isModVisible(r.id("SepA")));
  emit FilterList::last->optionsChanged(ModListSortProxy::FilterAnd,
                                        ModListSortProxy::SeparatorHide);
  CHECK(!v.isModVisible(r.id("SepA")));
  v.setQuickFilter(-1);

  // refreshing the filters keeps the selection
  r.select({"A1", "B1"});
  FilterList::last->calls.clear();
  QString duringRefresh = "?";
  FilterList::last->onRefresh = [&] {
    duringRefresh = v.currentIndex().isValid() ? "current" : "none";
  };
  v.refreshFilters();
  CHECK(FilterList::last->calls == QStringList{"refresh"});
  CHECK(duringRefresh == "none");
  CHECK(r.selected() == "A1 B1");
  CHECK(r.nameOf(v.currentIndex()) == "B1");

  // a changed group combo keeps the filter's mark
  r.ui.modFilterEdit->setText("A");
  r.ui.clearFiltersButton->setVisible(false);
  r.ui.groupCombo->setCurrentIndex(1);
  CHECK(r.ui.clearFiltersButton->isVisible());
}

// ---- the conflict marks

void markers()
{
  Rig r("markers");
  ModListView& v = *r.view;
  ColorSettings& c = r.settings->colors();
  c.setModlistContainsPlugin(QColor(1, 2, 200, 90));
  c.setModlistOverwritingLoose(QColor(200, 2, 3, 90));
  c.setModlistOverwrittenLoose(QColor(4, 200, 6, 90));
  c.setModlistOverwritingArchive(QColor(200, 100, 6, 90));
  c.setModlistOverwrittenArchive(QColor(4, 200, 200, 90));
  const auto shown = [](const QColor& color) {
    return UserTheme::highlight(color);
  };

  auto a1          = r.mod("A1");
  a1->under        = {r.id("A2")};
  a1->over         = {r.id("B1")};
  a1->archiveUnder = {r.id("Early")};
  a1->archiveOver  = {r.id("DLC")};
  const auto mark  = [&](const QString& n, int column = ModList::COL_NAME) {
    return Peek::marker(v, r.at(n, column));
  };

  CHECK(!mark("A2").isValid());
  r.select({"A1"});
  settle(v);
  CHECK(mark("A2") == shown(c.modlistOverwritingLoose()));
  CHECK(mark("B1") == shown(c.modlistOverwrittenLoose()));
  CHECK(mark("Early") == shown(c.modlistOverwritingArchive()));
  CHECK(mark("DLC") == shown(c.modlistOverwrittenArchive()));
  CHECK(!mark("A1").isValid());
  // every cell of the row has it
  CHECK(mark("A2", ModList::COL_PRIORITY) == mark("A2"));
  // the plugins of the selected mod light up
  CHECK(!r.core->m_plugins.highlighted.empty());
  CHECK(r.core->m_plugins.last() == std::vector<unsigned int>{r.id("A1")});
  // the scroll bar marks the same color
  CHECK(Peek::bar(v)->color(r.at("A2")) == mark("A2"));
  // an unmarked separator marks its own color there
  CHECK(Peek::bar(v)->color(r.at("SepA")) == QColor(10, 120, 40));

  // archives against loose files count like loose ones
  a1->under.clear();
  a1->over.clear();
  a1->looseUnder = {r.id("A2")};
  a1->looseOver  = {r.id("B1")};
  emit r.list->modStatesChanged({r.source("A1")});
  CHECK(mark("A2") == shown(c.modlistOverwritingLoose()));
  CHECK(mark("B1") == shown(c.modlistOverwrittenLoose()));

  // a plugin that is nowhere adds nothing
  r.core->m_plugins.names[5] = "nothing.esp";
  v.setHighlightedMods({5});
  CHECK(mark("A2") == shown(c.modlistOverwritingLoose()));

  // collapsed, a separator shows the mix of its mods' marks
  v.collapse(r.at("SepA", 0));
  settle(v);
  const QColor one = shown(c.modlistOverwritingLoose());
  CHECK(mark("SepA") == one);
  a1->archiveUnder = {r.id("A1")};
  r.select({"A1"});
  v.expand(r.at("SepA", 0));
  settle(v);
  const QColor two = shown(c.modlistOverwritingArchive());
  v.collapse(r.at("SepA", 0));
  settle(v);
  const QColor mix = mark("SepA");
  CHECK(mix.isValid());
  CHECK(mix.red() == (one.red() + two.red()) / 2);
  CHECK(mix.green() == (one.green() + two.green()) / 2);
  CHECK(mix.alpha() == (one.alpha() + two.alpha()) / 2);
  // open, a separator has no mark of its own; closed, its marked mod's
  CHECK(!mark("SepB").isValid());
  v.collapse(r.at("SepB", 0));
  settle(v);
  // B1's and the unmanaged mod's, which the list keeps under the last separator
  const QColor loose   = shown(c.modlistOverwrittenLoose());
  const QColor archive = shown(c.modlistOverwrittenArchive());
  CHECK(mark("SepB").red() == (loose.red() + archive.red()) / 2);
  CHECK(mark("SepB").blue() == (loose.blue() + archive.blue()) / 2);
  a1->looseOver.clear();
  emit r.list->modStatesChanged({r.source("A1")});
  CHECK(mark("SepB") == archive);
  a1->archiveOver.clear();
  emit r.list->modStatesChanged({r.source("A1")});
  CHECK(!mark("SepB").isValid());
  a1->archiveOver = {r.id("DLC")};
  a1->looseOver   = {r.id("B1")};
  // turned off in the settings
  r.settings->interface().setCollapsibleSeparatorsHighlightTo(false);
  v.refresh();
  CHECK(!mark("SepA").isValid());
  r.settings->interface().setCollapsibleSeparatorsHighlightTo(true);

  // selecting a collapsed separator marks its mods' conflicts too
  v.expand(r.at("SepA", 0));
  v.collapse(r.at("SepA", 0));
  a1->archiveUnder.clear();
  a1->looseOver = {r.id("B1")};
  a1->looseUnder.clear();
  v.expand(r.at("SepB", 0));
  r.select({"SepA"});
  settle(v);
  CHECK(mark("B1") == shown(c.modlistOverwrittenLoose()));
  CHECK(r.core->m_plugins.last().size() == 3);
  r.settings->interface().setCollapsibleSeparatorsHighlightFrom(false);
  r.select({});
  settle(v);
  r.select({"SepA"});
  settle(v);
  CHECK(!mark("B1").isValid());
  CHECK(r.core->m_plugins.last().size() == 1);

  // a new list forgets the marks
  v.expand(r.at("SepA", 0));
  r.select({"A1"});
  settle(v);
  CHECK(mark("B1").isValid());
  v.selectionModel()->clear();
  r.list->notifyChange(-1);
  CHECK(!mark("B1").isValid());

  // grouped, a heading is never marked
  const QModelIndex heading = r.groupByPage();
  CHECK(heading.isValid() && !Peek::marker(v, heading).isValid());
}

void pluginHighlight()
{
  Rig r("pluginhighlight");
  ModListView& v = *r.view;
  // an esp the directory structure gives to the mod B1
  kit::write(r.root + "/mods/B1/b.esp");
  DirectoryStats stats;
  r.directory->addFromOrigin(
      L"B1", QDir::toNativeSeparators(r.root + "/mods/B1").toStdWString(), 2, stats);
  r.core->m_plugins.names = {{0, "b.esp"}, {1, "missing.esp"}};
  v.setHighlightedMods({0, 1});
  const QColor wanted =
      UserTheme::highlight(r.settings->colors().modlistContainsPlugin());
  CHECK(Peek::marker(v, r.at("B1")) == wanted);
  CHECK(!Peek::marker(v, r.at("A1")).isValid());
  v.setHighlightedMods({});
  CHECK(!Peek::marker(v, r.at("B1")).isValid());
}

// ---- what a row shows

void rowContents()
{
  Rig r("rowcontents");
  ModListView& v = *r.view;
  r.mod("SepA")->m_flags    = {ModInfo::FLAG_NOTES};
  r.mod("A1")->m_flags      = {ModInfo::FLAG_INVALID};
  r.mod("A2")->m_flags      = {ModInfo::FLAG_NOTES, ModInfo::FLAG_HIDDEN_FILES};
  r.mod("A1")->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITE};
  r.mod("A2")->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITTEN};
  r.mod("A1")->m_noContents    = {1};
  r.mod("A2")->m_noContents    = {2};
  for (int column : {ModList::COL_FLAGS, ModList::COL_CONFLICTFLAGS,
                     ModList::COL_CONTENT}) {
    r.settings->interface().setCollapsibleSeparatorsIcons(column, true);
  }
  const QModelIndex sep = r.at("SepA", 0);
  bool compact          = false;
  bool children         = true;

  // open, a separator shows only its own
  CHECK(Peek::flags(v, sep, &compact).size() == 1 && compact);
  CHECK(Peek::conflicts(v, sep).empty());
  CHECK(Peek::contents(v, sep, &children).empty() && !children);
  CHECK(Peek::contentTooltip(v, sep).isEmpty());

  // closed, also its mods'
  v.collapse(sep);
  const auto flags = Peek::flags(v, sep);
  CHECK(flags.size() == 3);
  CHECK(std::count(flags.begin(), flags.end(), ModInfo::FLAG_NOTES) == 1);
  CHECK(Peek::conflicts(v, sep, &compact).size() == 2 && compact);
  CHECK(Peek::contents(v, sep, &children) == (std::set<int>{1, 2}) && children);
  CHECK(Peek::contentIcons(v, sep).size() == 2);
  const QString tip = Peek::contentTooltip(v, sep);
  CHECK(tip.contains("Plugins") && tip.contains("Textures") && tip.startsWith("<table"));

  // a mod: its own, with an empty place for each content it lacks
  v.expand(sep);
  const auto icons = Peek::contentIcons(v, r.at("A2"));
  CHECK(icons.size() == 2 && icons[0].isEmpty() &&
        icons[1] == ":/MO/gui/content/texture");

  // the content column's tooltip
  v.setColumnHidden(ModList::COL_CONTENT, false);
  QAbstractItemDelegate* content = v.itemDelegateForColumn(ModList::COL_CONTENT);
  const QModelIndex cell         = r.at("A1", ModList::COL_CONTENT);
  QStyleOptionViewItem option;
  option.rect = shownAt(v, cell);
  QHelpEvent help(QEvent::ToolTip, QPoint(5, 5), v.mapToGlobal(QPoint(5, 5)));
  CHECK(content->helpEvent(&help, &v, option, cell));
  CHECK(QToolTip::text().contains("Plugins") && !QToolTip::text().contains("Textures"));
  QToolTip::hideText();

  // turned off in the settings, the separator keeps only its own
  v.collapse(sep);
  for (int column : {ModList::COL_FLAGS, ModList::COL_CONFLICTFLAGS,
                     ModList::COL_CONTENT}) {
    r.settings->interface().setCollapsibleSeparatorsIcons(column, false);
  }
  CHECK(Peek::flags(v, r.at("SepA", 0)).size() == 1);
  CHECK(Peek::conflicts(v, r.at("SepA", 0)).empty());
  CHECK(Peek::contents(v, r.at("SepA", 0), &children).empty() && !children);

  // a group heading is no mod: nothing, and no crash
  const QModelIndex heading = r.groupByPage();
  CHECK(!heading.data(ModList::IndexRole).isValid());
  compact = false;
  CHECK(Peek::flags(v, heading, &compact).empty() && compact);
  compact = false;
  CHECK(Peek::conflicts(v, heading, &compact).empty() && compact);
  CHECK(Peek::contents(v, heading, nullptr).empty());
}

// ---- painting

int countColor(const QImage& image, const QRect& area, const QColor& color)
{
  int n = 0;
  for (int y = std::max(0, area.top()); y <= area.bottom() && y < image.height(); ++y) {
    for (int x = std::max(0, area.left()); x <= area.right() && x < image.width();
         ++x) {
      // give or take the rounding of a blend
      const QRgb p = image.pixel(x, y);
      if (std::abs(qRed(p) - color.red()) <= 2 &&
          std::abs(qGreen(p) - color.green()) <= 2 &&
          std::abs(qBlue(p) - color.blue()) <= 2) {
        ++n;
      }
    }
  }
  return n;
}

// a translucent color as it looks over another
QColor over(const QColor& under, const QColor& top)
{
  const double a = top.alphaF();
  return QColor(int((1 - a) * under.red() + a * top.red()),
                int((1 - a) * under.green() + a * top.green()),
                int((1 - a) * under.blue() + a * top.blue()));
}

void painting()
{
  Rig r("painting");
  ModListView& v = *r.view;
  const QColor on(255, 0, 255), off(0, 255, 255), knob(255, 255, 0);
  v.setProperty("switchOnColor", on);
  v.setProperty("switchOffColor", off);
  v.setProperty("switchBorderColor", off);
  v.setProperty("switchKnobOnColor", knob);
  v.setProperty("switchKnobOffColor", knob);
  CHECK(v.switchColors().isValid() && v.switchColors().on == on);
  // as MO2's themes: the rows are styled, so the delegate alone paints the colors
  v.setStyleSheet("QTreeView::indicator { width: 40px; height: 20px; }"
                  "QTreeView::item { background: transparent; border: 0px; }");
  QCoreApplication::processEvents();

  const auto grab = [&] {
    return v.viewport()->grab().toImage();
  };
  const auto row = [&](const QString& n) {
    return shownAt(v, r.at(n, ModList::COL_NAME));
  };
  QImage image = grab();
  CHECK(countColor(image, row("A1"), on) > 20);
  CHECK(countColor(image, row("A1"), off) == 0);
  CHECK(countColor(image, row("A2"), off) > 20);
  CHECK(countColor(image, row("A2"), on) == 0);
  // a separator has no switch, and its color is its row's
  const QRect sep = row("SepA");
  // its color, painted once over the row's own background
  const QColor own = r.at("SepA").data(Qt::BackgroundRole).value<QColor>();
  CHECK(own.rgb() == QColor(10, 120, 40).rgb());
  const auto painted = [&](const QRect& area, const QColor& color) {
    return std::max(
        countColor(image, area, over(v.palette().base().color(), color)),
        countColor(image, area, over(v.palette().alternateBase().color(), color)));
  };
  CHECK(countColor(image, sep, on) == 0 && countColor(image, sep, off) == 0);
  CHECK(painted(sep, own) > sep.width() * sep.height() / 2);
  // the gutter before its name is colored too
  const QRect gutter(3, sep.top() + 2, 12, sep.height() - 4);
  CHECK(painted(gutter, own) > 0);

  // selected, it keeps its color and gets an outline
  const QColor ink = FluentIcons::color(FluentIcons::Tone::Ink);
  const int inkBefore = countColor(image, row("SepA"), ink);
  r.select({"SepA"});
  image = grab();
  CHECK(painted(row("SepA"), own) > sep.width() * sep.height() / 2);
  CHECK(countColor(image, row("SepA"), ink) > inkBefore + sep.width());

  // a marked mod, selected, shows its mark lighter
  r.settings->colors().setModlistOverwritingLoose(QColor(100, 60, 20));
  r.mod("A1")->under = {r.id("A2")};
  r.select({"A1"});
  settle(v);
  const QColor mark = Peek::marker(v, r.at("A2"));
  v.selectionModel()->select(r.at("A2", 0), QItemSelectionModel::Select |
                                                QItemSelectionModel::Rows);
  image = grab();
  CHECK(painted(row("A2"), mark.lighter(ModListView::SelectedLighter)) > 50);

  // toggling a mod: the switch ends in the new state
  r.select({});
  r.list->setData(r.source("A2"), Qt::Checked, Qt::CheckStateRole);
  grab();
  wait(400);
  image = grab();
  CHECK(countColor(image, row("A2"), on) > 20);
  CHECK(countColor(image, row("A2"), off) == 0);

  // a refreshed list forgets the switches: no animation from a stale state
  r.profile.enabled["A2"] = false;
  r.list->notifyChange(-1);
  QCoreApplication::processEvents();
  image = grab();
  CHECK(countColor(image, row("A2"), off) > 20);
  CHECK(countColor(image, row("A2"), on) == 0);

  // the band of a row leaves a pixel above and below
  CHECK(ModListView::colorBand(QRect(0, 10, 50, 20)) == QRect(0, 11, 50, 18));

  // the scroll bar paints with its marks
  Peek::bar(v)->grab();

  // an editor sits inside its row
  const QModelIndex name = r.at("A1", ModList::COL_NAME);
  v.openPersistentEditor(name);
  QCoreApplication::processEvents();
  QWidget* editor = v.indexWidget(name);
  CHECK(editor != nullptr);
  if (editor) {
    const QRect cell = shownAt(v, name);
    CHECK(editor->height() <= 26 && editor->geometry().top() >= cell.top() &&
          editor->geometry().bottom() <= cell.bottom());
    CHECK(editor->geometry().right() <= cell.right() - 8);
    CHECK(editor->geometry().left() > cell.left());
    v.closePersistentEditor(name);
  }
}

// ---- the mouse

void mouse()
{
  Rig r("mouse");
  ModListView& v     = *r.view;
  QWidget* viewport  = v.viewport();
  const auto sep     = [&] {
    return r.at("SepA", ModList::COL_NAME);
  };
  const auto first = [&] {
    return r.at("SepA", 0);
  };
  CHECK(v.hasSeparatorArrow(sep()));
  CHECK(!v.hasSeparatorArrow(r.at("A1")));
  CHECK(!v.hasSeparatorArrow(r.at("SepA", ModList::COL_PRIORITY)));
  CHECK(!v.hasSeparatorArrow(QModelIndex()));
  // a separator keeps the gutter, its mods give it back
  CHECK(v.removedIndentation(first()) == 0);
  CHECK(v.removedIndentation(r.at("A1", 0)) == 2 * v.indentation());
  CHECK(v.removedIndentation(r.at("Early", 0)) == v.indentation());
  CHECK(v.removedIndentation(r.at("A1", 1)) == 0);
  CHECK(v.removedIndentation(QModelIndex()) == 0);
  CHECK(shownAt(v, r.at("A1", 0)).left() <= shownAt(v, first()).left());

  const QRect slot = v.separatorArrowSlot(sep());
  // in the gutter before its name, over the row's height
  CHECK(slot.isValid() && slot.top() == shownAt(v, sep()).top() &&
        slot.height() == shownAt(v, sep()).height() &&
        slot.left() < shownAt(v, sep()).left() + v.indentation());
  CHECK(v.isOnSeparatorArrow(sep(), slot.center()));
  CHECK(!v.isOnSeparatorArrow(sep(), QPoint(slot.right() + 60, slot.center().y())));
  CHECK(!v.separatorArrowSlot(r.at("A1", ModList::COL_FLAGS)).isValid());

  // a click on the arrow opens and closes, selecting nothing
  r.select({"A1"});
  CHECK(v.isExpanded(first()));
  QTest::mousePress(viewport, Qt::LeftButton, Qt::NoModifier, slot.center());
  CHECK(!v.isExpanded(first()));
  QTest::mouseMove(viewport, slot.center() + QPoint(0, 60));
  QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, slot.center());
  CHECK(r.selected() == "A1");
  // and a quick second one is one more click
  QMouseEvent twice(QEvent::MouseButtonDblClick, slot.center(),
                    viewport->mapToGlobal(slot.center()), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &twice);
  CHECK(v.isExpanded(first()));
  QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, slot.center());
  CHECK(r.selected() == "A1");

  // elsewhere on the row, a click selects it
  const QPoint right(slot.right() + 80, slot.center().y());
  QTest::mouseClick(viewport, Qt::LeftButton, Qt::NoModifier, right);
  CHECK(r.selected() == "SepA");
  CHECK(v.isExpanded(first()));

  // Alt+click on a separator takes its mods with it, and lets them go again
  wait(QApplication::doubleClickInterval() * 2 + 50);
  r.select({});
  QTest::mouseClick(viewport, Qt::LeftButton, Qt::AltModifier, right);
  CHECK(r.selected() == "A1 A2 SepA");
  CHECK(!Peek::isEditing(v));
  QTest::mousePress(viewport, Qt::LeftButton, Qt::AltModifier | Qt::ControlModifier,
                    right);
  QTest::mouseRelease(viewport, Qt::LeftButton, Qt::AltModifier | Qt::ControlModifier,
                      right);
  CHECK(r.selected().isEmpty());
  CHECK(v.editTriggers() == (QAbstractItemView::EditKeyPressed |
                             QAbstractItemView::SelectedClicked));
}

void doubleClicks()
{
  Rig r("doubleclicks");
  ModListView& v    = *r.view;
  const auto double_ = [&](const QString& name, int column) {
    ModListViewActions::calls.clear();
    emit v.doubleClicked(r.at(name, column));
  };
  const auto info = [&](const QString& name, ModInfoTabIDs tab) {
    return QStringList{
        QString("info %1 %2").arg(r.id(name)).arg(static_cast<int>(tab))};
  };
  // no key held (an earlier test's clicks leave theirs)
  QTest::keyRelease(r.window->windowHandle(), Qt::Key_Control, Qt::NoModifier);
  CHECK(QApplication::queryKeyboardModifiers() == Qt::NoModifier);
  // just after a switch was used, a double click means nothing
  r.list->setData(r.source("A2"), Qt::Checked, Qt::CheckStateRole);
  double_("A1", ModList::COL_NAME);
  CHECK(ModListViewActions::calls.isEmpty());
  wait(QApplication::doubleClickInterval() + 60);

  double_("A1", ModList::COL_NAME);
  CHECK(ModListViewActions::calls == info("A1", ModInfoTabIDs::None));
  const std::pair<int, ModInfoTabIDs> columns[] = {
      {ModList::COL_NOTES, ModInfoTabIDs::Notes},
      {ModList::COL_VERSION, ModInfoTabIDs::Nexus},
      {ModList::COL_MODID, ModInfoTabIDs::Nexus},
      {ModList::COL_GAME, ModInfoTabIDs::Nexus},
      {ModList::COL_CATEGORY, ModInfoTabIDs::Categories},
      {ModList::COL_CONFLICTFLAGS, ModInfoTabIDs::Conflicts}};
  for (int column = 0; column <= ModList::COL_LASTCOLUMN; ++column) {
    v.setColumnHidden(column, false);
  }
  for (const auto& [column, tab] : columns) {
    double_("A1", column);
    CHECK(ModListViewActions::calls == info("A1", tab));
  }

  // a mod from another site (no Nexus id) with a new version: its version and flags
  // columns open that page, the others do what they did
  {
    auto a1      = r.mod("A1");
    a1->m_url    = "https://example.invalid/mod";
    a1->m_update = true;
    testShell::explored.clear();
    double_("A1", ModList::COL_VERSION);
    CHECK(ModListViewActions::calls.isEmpty());
    CHECK(testShell::explored == QStringList{"https://example.invalid/mod"});
    testShell::explored.clear();
    double_("A1", ModList::COL_CONFLICTFLAGS);
    CHECK(testShell::explored == QStringList{"https://example.invalid/mod"});
    testShell::explored.clear();
    double_("A1", ModList::COL_NOTES);
    CHECK(testShell::explored.isEmpty() &&
          ModListViewActions::calls == info("A1", ModInfoTabIDs::Notes));
    a1->m_update = false;
    double_("A1", ModList::COL_VERSION);
    CHECK(testShell::explored.isEmpty() &&
          ModListViewActions::calls == info("A1", ModInfoTabIDs::Nexus));
    a1->m_url.clear();
  }

  // a separator opens or closes, from any column
  double_("SepA", ModList::COL_VERSION);
  CHECK(ModListViewActions::calls.isEmpty());
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  double_("SepA", ModList::COL_NAME);
  CHECK(v.isExpanded(r.at("SepA", 0)));

  // an invalid index and a heading do nothing
  ModListViewActions::calls.clear();
  emit v.doubleClicked(QModelIndex());
  CHECK(ModListViewActions::calls.isEmpty());

  // errors are shown
  {
    kit::DialogCloser boxes;
    ModListViewActions::throwOnInfo = true;
    double_("A1", ModList::COL_NAME);
    CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("info broke"));
    ModListViewActions::throwOnInfo = false;
  }

  // Ctrl opens the folder, Shift the mod's page
  QWindow* handle = r.window->windowHandle();
  QTest::keyPress(handle, Qt::Key_Control, Qt::ControlModifier);
  CHECK(QApplication::queryKeyboardModifiers().testFlag(Qt::ControlModifier));
  if (QApplication::queryKeyboardModifiers().testFlag(Qt::ControlModifier)) {
    double_("A1", ModList::COL_NAME);
    CHECK(testShell::explored == QStringList{r.root + "/mods/A1"});
    CHECK(ModListViewActions::calls.isEmpty());
    kit::DialogCloser boxes;
    testShell::throws = true;
    double_("A1", ModList::COL_NAME);
    CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("explorer broke"));
    testShell::throws = false;
  }
  QTest::keyRelease(handle, Qt::Key_Control, Qt::NoModifier);
  QTest::keyPress(handle, Qt::Key_Shift, Qt::ShiftModifier);
  if (QApplication::queryKeyboardModifiers().testFlag(Qt::ShiftModifier)) {
    double_("A1", ModList::COL_NAME);
    CHECK(ModListViewActions::calls == QStringList{"visit A1"});
    kit::DialogCloser boxes;
    ModListViewActions::throwOnVisit = true;
    double_("A1", ModList::COL_NAME);
    CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("visit broke"));
  } else {
    CHECK(false);
  }
  QTest::keyRelease(handle, Qt::Key_Shift, Qt::NoModifier);
  CHECK(QApplication::queryKeyboardModifiers() == Qt::NoModifier);

  // no rename follows a double click: the delayed edit is dropped
  wait(QApplication::doubleClickInterval() * 2 + 60);
  r.select({"A1"});
  const QPoint pos = r.centre("A1") + QPoint(40, 0);
  QTest::mouseDClick(v.viewport(), Qt::LeftButton, Qt::NoModifier, pos);
  CHECK(Peek::edit(v, r.at("A1"), QAbstractItemView::AllEditTriggers));
  CHECK(!Peek::isEditing(v));
  wait(QApplication::doubleClickInterval() * 2 + 60);
  Peek::edit(v, r.at("A1"), QAbstractItemView::AllEditTriggers);
  CHECK(Peek::isEditing(v));
}

void committing()
{
  {
  Rig r("committing");
  ModListView& v = *r.view;
  // a priority typed in the list: the mod moves and stays selected
  r.select({"A1"});
  v.selectionModel()->setCurrentIndex(r.at("A1", ModList::COL_PRIORITY),
                                      QItemSelectionModel::NoUpdate);
  v.edit(r.at("A1", ModList::COL_PRIORITY));
  QCoreApplication::processEvents();
  QWidget* editor = nullptr;
  for (auto* child :
       v.viewport()->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
    if (child->metaObject()->userProperty().isValid()) {
      editor = child;
    }
  }
  CHECK(editor != nullptr && Peek::isEditing(v));
  if (editor) {
    editor->setProperty(editor->metaObject()->userProperty().name(), "6");
    Peek::commit(v, editor);
    CHECK(r.order() == "Early SepA A2 SepB B1 DLC A1 Backup Overwrite");
    CHECK(r.selected() == "A1");
    CHECK(r.nameOf(v.currentIndex()) == "A1");
  }
  }

  // a name is committed as it is
  Rig q("committing2");
  q.select({"A1"});
  q.view->edit(q.at("A1", ModList::COL_NAME));
  QCoreApplication::processEvents();
  auto* line = q.view->viewport()->findChild<QLineEdit*>();
  CHECK(line != nullptr);
  if (line) {
    line->setText("Renamed");
    Peek::commit(*q.view, line);
    CHECK(ModInfo::getIndex("Renamed") != UINT_MAX);
  }
}

// ---- the keyboard

void keyboard()
{
  Rig r("keyboard");
  ModListView& v = *r.view;

  // nothing selected: the keys are the tree's
  r.select({});
  r.key(Qt::Key_Delete);
  CHECK(ModListViewActions::calls.isEmpty());

  r.select({"A1", "A2"});
  CHECK(r.key(Qt::Key_Delete));
  CHECK(ModListViewActions::calls == QStringList{"remove A1 A2"});

  // Space switches the selection
  r.select({"A2"});
  CHECK(r.key(Qt::Key_Space));
  CHECK(r.profile.enabled["A2"]);
  CHECK(r.key(Qt::Key_Space));
  CHECK(!r.profile.enabled["A2"]);
  // with Alt or Shift the selection is left alone (Qt itself still switches the
  // current row on Space, so A1 is the one to look at)
  r.select({"A1", "A2"});
  const bool a1 = r.profile.enabled["A1"];
  r.key(Qt::Key_Space, Qt::AltModifier);
  r.key(Qt::Key_Delete, Qt::ShiftModifier);
  CHECK(r.profile.enabled["A1"] == a1);
  CHECK(ModListViewActions::calls.size() == 1);

  // Ctrl+Enter opens the folder of one mod, the numpad's too
  ModListViewActions::calls.clear();
  r.select({"A1"});
  CHECK(r.key(Qt::Key_Return, Qt::ControlModifier));
  CHECK(r.key(Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier));
  CHECK(ModListViewActions::calls == (QStringList{"explore A1", "explore A1"}));
  r.select({"A1", "A2"});
  r.key(Qt::Key_Return, Qt::ControlModifier);
  CHECK(ModListViewActions::calls.size() == 2);

  // Ctrl+arrows move the selected mods
  r.select({"A1"});
  CHECK(r.key(Qt::Key_Down, Qt::ControlModifier));
  CHECK(r.order() == "Early SepA A2 A1 SepB B1 DLC Backup Overwrite");
  CHECK(r.selected() == "A1" && r.nameOf(v.currentIndex()) == "A1");
  CHECK(r.key(Qt::Key_Up, Qt::ControlModifier));
  CHECK(r.order() == "Early SepA A1 A2 SepB B1 DLC Backup Overwrite");
  r.select({"A1", "A2"});
  CHECK(r.key(Qt::Key_Down, Qt::ControlModifier));
  CHECK(r.order() == "Early SepA SepB A1 A2 B1 DLC Backup Overwrite");
  CHECK(r.selected() == "A1 A2");
  // upside down, "up" on screen is a higher priority
  v.sortByColumn(ModList::COL_PRIORITY, Qt::DescendingOrder);
  r.select({"B1"});
  CHECK(r.key(Qt::Key_Up, Qt::ControlModifier));
  CHECK(r.order() == "Early SepA SepB A1 A2 DLC B1 Backup Overwrite");
  // sorted by name, they move nothing
  v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
  const QString before = r.order();
  r.select({"B1"});
  r.key(Qt::Key_Up, Qt::ControlModifier);
  CHECK(r.order() == before);
}

void keyboardSeparators()
{
  Rig r("keysep");
  ModListView& v = *r.view;
  // Shift+Enter opens and closes a separator
  r.select({"SepA"});
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  r.key(Qt::Key_Enter, Qt::ShiftModifier);
  CHECK(v.isExpanded(r.at("SepA", 0)));
  // on a mod it closes its separator and goes there
  r.select({"A2"});
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  CHECK(r.nameOf(v.currentIndex()) == "SepA");
  CHECK(v.selectionModel()->isSelected(r.at("SepA", 0)));
  // grouped by category, Ctrl+Enter on a heading opens nothing
  const QModelIndex heading = r.groupByPage();
  v.selectionModel()->clearSelection();
  v.selectionModel()->select(heading, QItemSelectionModel::Select |
                                          QItemSelectionModel::Rows);
  v.selectionModel()->setCurrentIndex(heading, QItemSelectionModel::NoUpdate);
  ModListViewActions::calls.clear();
  r.key(Qt::Key_Return, Qt::ControlModifier);
  CHECK(ModListViewActions::calls.isEmpty());
}

void copying()
{
  Rig r("copying");
  ModListView& v = *r.view;
  QApplication::clipboard()->setText("old");
  r.select({"SepA", "A1"});
  QTest::keyClick(&v, Qt::Key_C, Qt::ControlModifier);
  QCoreApplication::processEvents();
  const QString text = QApplication::clipboard()->text();
  CHECK(text.contains("[SepA]") && text.contains("A1") && !text.contains("[A1]"));
  // grouped, a heading is copied in brackets
  const QModelIndex heading = r.groupByPage().siblingAtColumn(ModList::COL_NAME);
  v.selectionModel()->clearSelection();
  v.selectionModel()->select(heading, QItemSelectionModel::Select |
                                          QItemSelectionModel::Rows);
  QTest::keyClick(&v, Qt::Key_C, Qt::ControlModifier);
  QCoreApplication::processEvents();
  CHECK(QApplication::clipboard()->text() == "[" + heading.data().toString() + "]");
}

// ---- the context menu

void contextMenu()
{
  Rig r("contextmenu");
  ModListView& v = *r.view;
  emit v.customContextMenuRequested(QPoint(20, v.viewport()->height() - 5));
  CHECK(ModListContextMenu::shown == QStringList{"global"});
  ModListContextMenu::shown.clear();
  emit v.customContextMenuRequested(r.centre("A1"));
  CHECK(ModListContextMenu::shown == QStringList{QString("mod %1").arg(r.id("A1"))});

  // the list changing under an open menu closes it, queued
  int kind                 = 0;
  ModListContextMenu::hook = [&](ModListContextMenu* menu) {
    if (kind == 0) {
      r.list->notifyChange(-1);
    } else {
      emit r.list->layoutAboutToBeChanged();
      emit r.list->layoutChanged();
    }
    CHECK(!menu->wasClosed);
    QCoreApplication::processEvents();
    CHECK(menu->wasClosed);
  };
  emit v.customContextMenuRequested(r.centre("A1"));
  kind = 1;
  emit v.customContextMenuRequested(r.centre("A1"));
  CHECK(ModListContextMenu::shown.size() == 3);
  ModListContextMenu::hook = {};

  kit::DialogCloser boxes;
  ModListContextMenu::throwKind = 1;
  emit v.customContextMenuRequested(r.centre("A1"));
  ModListContextMenu::throwKind = 2;
  emit v.customContextMenuRequested(r.centre("A1"));
  CHECK(boxes.texts.size() == 2);
  CHECK(boxes.texts.size() == 2 && boxes.texts[0] == "Exception: menu broke" &&
        boxes.texts[1] == "Unknown exception");
}

// ---- drops

void droppedFolder()
{
  Rig r("droppedfolder");
  ModListView& v      = *r.view;
  const QString outer = kit::scratch("modlistview-outside");
  const QString from  = outer + "/New stuff";
  kit::write(from + "/file.txt");
  Answers answers;
  const auto drop = [&](const QString& path, int priority = -1) {
    r.core->calls.clear();
    ModListViewActions::calls.clear();
    answers.errors.clear();
    emit r.list->externalFolderDropped(QUrl::fromLocalFile(path), priority);
  };

  // what holds the mods or the instance is refused
  drop(r.root);
  CHECK(answers.errors.size() == 1 && answers.errors[0].contains("can't be copied"));
  CHECK(r.core->calls.isEmpty() && answers.prompts.isEmpty());
  drop(r.root + "/MODS");
  CHECK(answers.errors.size() == 1 && r.core->calls.isEmpty());
  InstanceManager::singleton().current = outer + "/inst/deep";
  drop(outer + "/inst");
  CHECK(answers.errors.size() == 1 && r.core->calls.isEmpty());
  InstanceManager::singleton().current = QString();

  // the question is cancelled
  answers.names = {"<cancel>"};
  drop(from);
  CHECK(answers.proposed.last() == "New stuff");
  CHECK(answers.prompts.last().contains("New stuff"));
  CHECK(r.core->calls.isEmpty());
  // an emptied name is no name: the one proposed stays and is used
  answers.names = {""};
  const int asked = answers.prompts.size();
  drop(from);
  CHECK(answers.prompts.size() == asked + 1);
  CHECK(r.core->calls.value(0) == "create New stuff 0");
  // a name that exists, or a reserved one
  answers.names = {"A1"};
  drop(from);
  CHECK(answers.errors == QStringList{"A mod with this name already exists."});
  CHECK(r.core->calls.isEmpty());
  answers.names = {"overwrite"};
  drop(from);
  CHECK(answers.errors == QStringList{"reserved:overwrite"});
  CHECK(r.core->calls.isEmpty());

  // the mod can't be made: nothing is copied
  r.core->createFails = true;
  answers.names       = {"Made"};
  drop(from);
  CHECK(r.core->calls == QStringList{"create Made 0"});
  CHECK(ModListViewActions::calls.isEmpty());
  r.core->createFails = false;

  // copied: kept, refreshed, put at the dropped priority and selected
  answers.names = {"Copied mod"};
  drop(from, 2);
  CHECK(ModListViewActions::calls.size() == 1 &&
        ModListViewActions::calls[0] ==
            QString("copy %1 %2").arg(from, r.root + "/mods/Copied mod"));
  CHECK(r.core->calls ==
        (QStringList{"create Copied mod 0", "finish 1", "refresh"}));
  CHECK(r.profile.getModPriority(r.id("Copied mod")) == 2);
  CHECK(r.host.calls.contains("priority Copied mod 2"));

  // failed with nothing copied: a new mod goes away and the error is shown
  ModListViewActions::copyResult = ModListViewActions::CopyResult::Failed;
  ModListViewActions::copyWrites = {};
  answers.names                  = {"Broken"};
  drop(from);
  CHECK(answers.errors.size() == 1 && answers.errors[0].contains("disk on fire"));
  CHECK(!QDir(r.root + "/mods/Broken").exists());
  CHECK(r.core->calls == (QStringList{"create Broken 0", "refresh"}));
  // a replaced mod is put back
  r.core->replacedByNew = true;
  answers.names         = {"Replaced"};
  drop(from);
  CHECK(r.core->calls == (QStringList{"create Replaced 0", "finish 0", "refresh"}));
  // merged into a folder that was there: it stays as it was
  r.core->replacedByNew = false;
  r.core->createdIsNew  = false;
  answers.names         = {"Empty"};
  drop(from);
  CHECK(QDir(r.root + "/mods/Empty").exists());
  CHECK(r.core->calls == (QStringList{"create Empty 0", "refresh"}));
  ModListViewActions::copyWrites = {"old.txt"};
  answers.names                  = {"Merged"};
  drop(from);
  CHECK(r.core->calls == (QStringList{"create Merged 0", "finish 1", "refresh"}));
  CHECK(QFile::exists(r.root + "/mods/Merged/old.txt"));
  // cancelled: no error
  ModListViewActions::copyResult = ModListViewActions::CopyResult::Cancelled;
  ModListViewActions::copyWrites = {};
  r.core->createdIsNew           = true;
  answers.names                  = {"Stopped"};
  drop(from);
  CHECK(answers.errors.isEmpty());
  CHECK(!QDir(r.root + "/mods/Stopped").exists());
  Q_UNUSED(v);
}

void droppedArchives()
{
  Rig r("droppedarchives");
  ModList* list = r.list.get();
  const QUrl url = QUrl::fromLocalFile("C:/x/a.zip");
  const auto send = [&] {
    r.core->calls.clear();
    emit list->downloadArchiveDropped(3, 4);
    emit list->externalArchiveDropped(url, 5);
    emit list->downloadArchivesDropped({"a", "b"}, 6);
    emit list->externalArchivesDropped({"c", "d"}, 7);
    // after the drop has ended
    CHECK(r.core->calls.isEmpty());
    QCoreApplication::processEvents();
  };
  send();
  CHECK(r.core->calls ==
        (QStringList{"download 3 4", "archive C:/x/a.zip 5 0", "downloads a+b 6",
                     "archives c+d 7"}));
  // while installs are refused the single ones are dropped
  r.core->refuse = true;
  send();
  CHECK(r.core->calls == (QStringList{"downloads a+b 6", "archives c+d 7"}));

  emit list->clearOverwrite();
  CHECK(ModListViewActions::calls == QStringList{"clearOverwrite"});
}

void dragging()
{
  Rig r("dragging");
  ModListView& v      = *r.view;
  const QString outer = kit::scratch("modlistview-archives");
  kit::write(outer + "/one.zip");
  QMimeData archive;
  archive.setUrls({QUrl::fromLocalFile(outer + "/one.zip")});
  QSignalSpy entered(&v, &ModListView::dragEntered);
  QSignalSpy dropped(&v, &ModListView::dropEntered);
  const auto enter = [&](const QMimeData* data, const QPoint& pos) {
    QDragEnterEvent e(pos, Qt::CopyAction | Qt::MoveAction, data, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(v.viewport(), &e);
    return e.isAccepted();
  };
  const auto move = [&](const QMimeData* data, const QPoint& pos,
                        Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction) {
    QDragMoveEvent e(pos, actions, data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(v.viewport(), &e);
    return e.isAccepted();
  };
  const auto drop = [&](const QMimeData* data, const QPoint& pos) {
    QDropEvent e(pos, Qt::CopyAction | Qt::MoveAction, data, Qt::LeftButton,
                 Qt::NoModifier);
    QApplication::sendEvent(v.viewport(), &e);
    return e.isAccepted();
  };
  const QPoint onMod = r.centre("A2");

  CHECK(enter(&archive, onMod));
  CHECK(entered.count() == 1);
  CHECK(Peek::hint(v) != nullptr && Peek::hint(v)->isVisible());
  QDragLeaveEvent leave;
  QApplication::sendEvent(v.viewport(), &leave);
  CHECK(!Peek::hint(v)->isVisible());

  // below the rows, where the list has no place for it: taken, as the last mods
  const QPoint below(60, v.viewport()->height() - 4);
  enter(&archive, below);
  CHECK(move(&archive, onMod));
  CHECK(!Peek::atEnd(v));
  v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
  enter(&archive, below);
  const bool accepted = move(&archive, below);
  CHECK(accepted);
  // the model refusing the place (it takes no links)
  CHECK(move(&archive, below, Qt::LinkAction));
  CHECK(Peek::atEnd(v));
  r.core->calls.clear();
  CHECK(drop(&archive, below));
  CHECK(!Peek::atEnd(v));
  CHECK(!Peek::hint(v)->isVisible());
  CHECK(r.core->calls.isEmpty());
  QCoreApplication::processEvents();
  wait(30);
  CHECK(r.core->calls ==
        QStringList{QString("archives %1 -1").arg(outer + "/one.zip")});

  // a drag of mods onto a place: the by-priority tree learns where
  v.sortByColumn(ModList::COL_PRIORITY, Qt::AscendingOrder);
  r.select({"B1"});
  std::unique_ptr<QMimeData> mods(r.list->mimeData({r.source("B1", 0)}));
  enter(mods.get(), onMod);
  move(mods.get(), r.centre("A1"));
  // during the move the selection is hidden from the tree
  CHECK(!Peek::selectedIndexes(v).isEmpty());
  Peek::dragging(v, true);
  CHECK(Peek::selectedIndexes(v).isEmpty());
  Peek::dragging(v, false);
  const int before = dropped.count();
  drop(mods.get(), r.centre("A1"));
  CHECK(dropped.count() == before + 1);
  const int a1 = r.profile.getModPriority(r.id("A1"));
  const int b1 = r.profile.getModPriority(r.id("B1"));
  CHECK(std::abs(a1 - b1) == 1);

  // an archive dropped on a place goes through the model
  r.core->calls.clear();
  enter(&archive, onMod);
  move(&archive, onMod);
  drop(&archive, onMod);
  QCoreApplication::processEvents();
  CHECK(r.core->calls.size() == 1 && r.core->calls[0].contains("one.zip"));

  // mods dragged while sorted by name are warned about, and not moved
  v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
  const QString order = r.order();
  std::unique_ptr<QMimeData> again(r.list->mimeData({r.source("A2", 0)}));
  enter(again.get(), r.centre("A1"));
  move(again.get(), r.centre("A1"));
  CHECK(r.order() == order);
}

void hovering()
{
  Rig r("hovering");
  ModListView& v = *r.view;
  // the offscreen platform has a cursor of its own: the user's is never moved
  if (QGuiApplication::platformName() != "offscreen") {
    CHECK(false);
    return;
  }
  const auto fire = [&] {
    QCursor::setPos(v.viewport()->mapToGlobal(r.centre("SepA")));
    Peek::startOpenTimer(v);
    // The timer stops after the view processes the hover, even for a no-op.
    CHECK(QTest::qWaitFor([&v] { return !Peek::openTimerActive(v); }, 5000));
  };
  v.collapse(r.at("SepA", 0));
  // not dragging: nothing
  fire();
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  r.settings->interface().setAutoCollapseOnHover(false);
  Peek::setDragState(v, true);
  fire();
  CHECK(v.isExpanded(r.at("SepA", 0)));
  fire();
  CHECK(v.isExpanded(r.at("SepA", 0)));
  r.settings->interface().setAutoCollapseOnHover(true);
  fire();
  CHECK(!v.isExpanded(r.at("SepA", 0)));
  fire();
  CHECK(v.isExpanded(r.at("SepA", 0)));
  Peek::setDragState(v, false);
}

// ---- the saved layout

void layout()
{
  {
    Rig r("layout");
    ModListView& v   = *r.view;
    QHeaderView* h   = v.header();
    // the first layout: a few columns hidden, the name stretched
    for (int c : {ModList::COL_CONTENT, ModList::COL_MODID, ModList::COL_GAME,
                  ModList::COL_INSTALLTIME, ModList::COL_NOTES}) {
      CHECK(h->isSectionHidden(c));
    }
    CHECK(!h->isSectionHidden(ModList::COL_NAME));
    CHECK(h->sectionResizeMode(ModList::COL_NAME) == QHeaderView::Stretch);

    FilterList::last->calls.clear();
    v.restoreState(*r.settings);
    CHECK(FilterList::last->calls == QStringList{"restore"});
    const int order[] = {ModList::COL_PRIORITY, ModList::COL_NAME, ModList::COL_FLAGS,
                         ModList::COL_CONFLICTFLAGS, ModList::COL_VERSION};
    for (int position = 0; position < 5; ++position) {
      CHECK(h->visualIndex(order[position]) == position);
      CHECK(!h->isSectionHidden(order[position]));
    }
    CHECK(h->isSectionHidden(ModList::COL_CATEGORY));
    CHECK(h->isSectionHidden(ModList::COL_NOTES));
    CHECK(h->sectionSize(ModList::COL_PRIORITY) == 52);
    CHECK(h->sectionSize(ModList::COL_CONFLICTFLAGS) == 170);
    CHECK(h->sectionSize(ModList::COL_VERSION) == 140);
    CHECK(h->sectionResizeMode(ModList::COL_NAME) == QHeaderView::Stretch);

    // once only: the user's choices stay
    h->setSectionHidden(ModList::COL_NOTES, false);
    h->setSectionHidden(ModList::COL_FLAGS, true);
    h->resizeSection(ModList::COL_VERSION, 111);
    r.ui.groupCombo->setCurrentIndex(1);
    FilterList::last->calls.clear();
    v.saveState(*r.settings);
    CHECK(FilterList::last->calls == QStringList{"save"});
    r.ui.groupCombo->setCurrentIndex(0);
    h->setSectionHidden(ModList::COL_NOTES, true);
    h->resizeSection(ModList::COL_VERSION, 150);
    v.restoreState(*r.settings);
    CHECK(!h->isSectionHidden(ModList::COL_NOTES));
    CHECK(h->isSectionHidden(ModList::COL_FLAGS));
    CHECK(h->sectionSize(ModList::COL_VERSION) == 111);
    CHECK(r.ui.groupCombo->currentIndex() == 1);

    // a column of no width isn't searched; resizing tells the proxy
    h->setSectionHidden(ModList::COL_NOTES, false);
    h->resizeSection(ModList::COL_NOTES, 40);
    h->resizeSection(ModList::COL_NOTES, 0);
    r.mod("A1")->m_comments = "needle";
    r.ui.groupCombo->setCurrentIndex(0);
    r.ui.modFilterEdit->setText("needle");
    CHECK(!v.isModVisible(r.id("A1")));
    h->resizeSection(ModList::COL_NOTES, 90);
    v.invalidateFilter();
    CHECK(v.isModVisible(r.id("A1")));
    // saveState() keeps the columns, and restoreState() brings them back
    v.saveState(*r.settings);
    h->resizeSection(ModList::COL_NOTES, 20);
    v.restoreState(*r.settings);
    CHECK(h->sectionSize(ModList::COL_NOTES) == 90);
  }
  {
    // an older Fluent layout with Flags hidden shows it once, after the name
    Options o;
    Rig r("layout-flags", o);
    QHeaderView* h = r.view->header();
    QSettings ini(r.settings->filename(), QSettings::IniFormat);
    ini.setValue("Settings/fluent_v4_mod_columns_applied", true);
    ini.sync();
    h->setSectionResizeMode(ModList::COL_FLAGS, QHeaderView::Interactive);
    h->setSectionHidden(ModList::COL_FLAGS, true);
    r.view->restoreState(*r.settings);
    CHECK(!h->isSectionHidden(ModList::COL_FLAGS));
    CHECK(h->visualIndex(ModList::COL_FLAGS) ==
          h->visualIndex(ModList::COL_NAME) + 1);
    CHECK(h->sectionSize(ModList::COL_FLAGS) == 72);
    h->setSectionHidden(ModList::COL_FLAGS, true);
    r.view->restoreState(*r.settings);
    CHECK(h->isSectionHidden(ModList::COL_FLAGS));
  }
  {
    // an instance made from a Wabbajack list shows the author's categories and notes
    Options o;
    o.wabbajackLayout = true;
    Rig r("layout-wabbajack", o);
    r.view->restoreState(*r.settings);
    QHeaderView* h = r.view->header();
    CHECK(!h->isSectionHidden(ModList::COL_CATEGORY));
    CHECK(!h->isSectionHidden(ModList::COL_NOTES));
    CHECK(h->sectionSize(ModList::COL_CATEGORY) == 150);
    CHECK(h->sectionSize(ModList::COL_NOTES) == 160);
  }
}

// ---- what only unusual lists reach

// a style whose check boxes take no room
class NoBoxStyle : public QProxyStyle
{
public:
  NoBoxStyle() : QProxyStyle("Fusion") {}
  QRect subElementRect(SubElement element, const QStyleOption* option,
                       const QWidget* widget) const override
  {
    if (element == SE_ItemViewItemCheckIndicator) {
      return {};
    }
    return QProxyStyle::subElementRect(element, option, widget);
  }
};

// a one-column model whose mark colour the test changes without telling anyone
class MarkModel : public QAbstractListModel
{
public:
  QColor mark;
  int rowCount(const QModelIndex& parent = {}) const override
  {
    return parent.isValid() ? 0 : 3;
  }
  QVariant data(const QModelIndex& index, int role) const override
  {
    return role == Qt::UserRole + 1 && index.row() == 1 ? QVariant(mark) : QVariant();
  }
};

void switchAnimations()
{
  Rig r("switchanimations");
  ModListView& v = *r.view;
  // as the themes give the switch its colors
  for (const char* name : {"switchOnColor", "switchOffColor", "switchBorderColor",
                           "switchKnobOnColor", "switchKnobOffColor"}) {
    v.setProperty(name, QColor(Qt::magenta));
  }
  auto* delegate = v.itemDelegate();
  const auto running = [&] {
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return delegate->findChildren<QVariantAnimation*>().size();
  };
  const auto toggle = [&](const QString& name) {
    r.profile.enabled[name] = !r.profile.enabled[name];
    v.viewport()->grab();
  };
  v.viewport()->grab();
  CHECK(running() == 0);
  // toggled: the switch slides; toggled again on its way, one animation still
  toggle("A1");
  CHECK(running() == 1);
  auto* first = delegate->findChildren<QVariantAnimation*>().value(0);
  QPointer<QVariantAnimation> old(first);
  toggle("A1");
  CHECK(running() == 1);
  CHECK(old.isNull());
  // a refresh renumbers the mods: what was sliding stops
  toggle("B1");
  CHECK(running() == 2);
  r.list->notifyChange(-1);
  CHECK(running() == 0);

  // animations switched off: it jumps
  v.viewport()->grab();
  FluentMotion::setEnabled(false);
  toggle("A1");
  CHECK(running() == 0);
  FluentMotion::setEnabled(true);

  // a style without room for a switch draws none
  NoBoxStyle style;
  v.setStyle(&style);
  v.viewport()->grab();
  toggle("A1");
  CHECK(running() == 0);
  v.setStyle(nullptr);
}

void unusualLists()
{
  // before setup() the list groups nothing
  {
    ModListView bare(nullptr);
    CHECK(bare.groupByMode() == ModListView::GroupByMode::NONE);
  }

  Rig r("unusual");
  ModListView& v = *r.view;

  // nothing selected: the toggle has nothing to do
  r.core->calls.clear();
  const QStringList hostCalls = r.host.calls;
  v.selectionModel()->clearSelection();
  CHECK(Peek::toggle(v));
  CHECK(r.host.calls == hostCalls);

  // several indexes at once
  const QModelIndexList sources{r.source("A1"), r.source("B1")};
  const QModelIndexList shown = Peek::toView(v, sources);
  CHECK(shown.size() == 2 && r.nameOf(shown.value(0)) == "A1" &&
        r.nameOf(shown.value(1)) == "B1");

  // the filter edge when the list sits in no card
  r.card->setProperty("fluentCard", false);
  r.card->setProperty("filterActive", QVariant());
  Peek::filterActive(v, true);
  CHECK(!r.ui.clearFiltersButton->isHidden());
  CHECK(!r.card->property("filterActive").isValid());
  r.card->setProperty("fluentCard", true);
  Peek::filterActive(v, true);
  CHECK(r.card->property("filterActive").toBool());
  Peek::filterActive(v, false);
  CHECK(!r.card->property("filterActive").toBool());
  CHECK(r.ui.clearFiltersButton->isHidden());

  // a drag of the mouse goes on to the tree (no press on an arrow)
  QMouseEvent moved(QEvent::MouseMove, QPointF(r.centre("A1")),
                    v.viewport()->mapToGlobal(QPointF(r.centre("A1"))), Qt::NoButton,
                    Qt::NoButton, Qt::NoModifier);
  moved.ignore();
  Peek::move(v, &moved);
  CHECK(v.selectionModel()->selectedRows().isEmpty());

  const auto dragTo = [&](const QMimeData* data, const QPoint& pos,
                          Qt::DropActions moveActions) {
    QDragEnterEvent enter(pos, Qt::CopyAction | Qt::MoveAction, data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(v.viewport(), &enter);
    QDragMoveEvent move(pos, moveActions, data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(v.viewport(), &move);
  };
  const auto dropAt = [&](const QMimeData* data, const QPoint& pos) {
    QDropEvent e(pos, Qt::CopyAction | Qt::MoveAction, data, Qt::LeftButton,
                 Qt::NoModifier);
    QApplication::sendEvent(v.viewport(), &e);
  };
  // a drop on empty space below the rows
  {
    r.select({"Early"});
    std::unique_ptr<QMimeData> mods(r.list->mimeData({r.source("Early", 0)}));
    QSignalSpy dropped(&v, &ModListView::dropEntered);
    const QPoint below(60, v.viewport()->height() - 4);
    CHECK(!v.indexAt(below).isValid());
    dragTo(mods.get(), below, Qt::CopyAction | Qt::MoveAction);
    dropAt(mods.get(), below);
    CHECK(dropped.count() == 1);
  }

  // archives kept for the end of the list, but the drop brings none after all
  {
    const QString outer = kit::scratch("modlistview-unusual");
    kit::write(outer + "/one.zip");
    QMimeData archive;
    archive.setUrls({QUrl::fromLocalFile(outer + "/one.zip")});
    v.sortByColumn(ModList::COL_NAME, Qt::AscendingOrder);
    const QPoint below(60, v.viewport()->height() - 4);
    dragTo(&archive, below, Qt::LinkAction);
    CHECK(Peek::atEnd(v));
    QMimeData none;
    none.setText("not an archive");
    r.core->calls.clear();
    dropAt(&none, below);
    wait(30);
    CHECK(!Peek::atEnd(v));
    CHECK(r.core->calls.isEmpty());
    v.sortByColumn(ModList::COL_PRIORITY, Qt::AscendingOrder);
  }

  // the next and previous mod step over a group's heading
  {
    const QModelIndex heading = r.groupByPage();
    CHECK(heading.isValid());
    v.expandAll();
    QStringList forward, back;
    for (const char* name : {"Early", "A1", "A2", "B1", "DLC"}) {
      const auto next = v.nextMod(r.id(name));
      const auto prev = v.prevMod(r.id(name));
      CHECK(next && prev);
      if (next && prev) {
        const auto n = ModInfo::getByIndex(*next);
        const auto p = ModInfo::getByIndex(*prev);
        CHECK(!n->isOverwrite() && !n->isBackup() && !n->isSeparator());
        CHECK(!p->isOverwrite() && !p->isBackup() && !p->isSeparator());
        forward << n->name();
        back << p->name();
      }
    }
    forward.removeDuplicates();
    back.removeDuplicates();
    CHECK(forward.size() > 2 && back.size() > 2);

    // a double click on a heading opens no mod
    wait(200);
    ModListViewActions::calls.clear();
    emit v.doubleClicked(heading);
    CHECK(ModListViewActions::calls.isEmpty());
    r.ui.groupCombo->setCurrentIndex(0);
  }

  // a sort proxy over nothing: nothing to decide about branches
  {
    const bool decorated = v.rootIsDecorated();
    ModListSortProxy empty(&r.profile, r.core.get());
    ModListSortProxy*& used = Peek::sortProxy(v);
    ModListSortProxy* real  = used;
    used                    = &empty;
    v.setRootIsDecorated(!decorated);
    Peek::updateBranches(v);
    CHECK(v.rootIsDecorated() == !decorated);
    used = real;
    Peek::updateBranches(v);
    CHECK(v.rootIsDecorated() == decorated);
  }

  // a plugin list that marks its scroll bar reads the marks again
  {
    MarkModel marks;
    marks.mark = Qt::red;
    r.ui.espList->setModel(&marks);
    auto* bar = new ViewMarkingScrollBar(r.ui.espList, Qt::UserRole + 1);
    r.ui.espList->setVerticalScrollBar(bar);
    bar->resize(16, 200);
    const auto has = [&](const QColor& color) {
      const QImage image = bar->grab().toImage();
      for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
          if (image.pixelColor(x, y).rgb() == color.rgb()) {
            return true;
          }
        }
      }
      return false;
    };
    CHECK(has(Qt::red));
    marks.mark = Qt::magenta;
    CHECK(!has(Qt::magenta));
    Peek::markersAndPlugins(v);
    CHECK(has(Qt::magenta));
    r.ui.espList->setModel(nullptr);
  }

  // a folder dropped on an instance with no overwrite folder set
  {
    const QString outer = kit::scratch("modlistview-nooverwrite");
    kit::write(outer + "/stuff/file.txt");
    Answers answers;
    r.core->noOverwrite = true;
    r.core->calls.clear();
    emit r.list->externalFolderDropped(QUrl::fromLocalFile(outer + "/stuff"), -1);
    CHECK(answers.errors.isEmpty() && answers.prompts.size() == 1);
    CHECK(r.core->calls.isEmpty());
    r.core->noOverwrite = false;
  }
}

// the columns saved by an earlier run are there when the list is set up
void savedColumns()
{
  QString ini;
  {
    Rig r("savedcolumns-first");
    QHeaderView* h = r.view->header();
    h->setSectionHidden(ModList::COL_CATEGORY, false);
    h->setSectionHidden(ModList::COL_PRIORITY, true);
    h->setSectionResizeMode(ModList::COL_CATEGORY, QHeaderView::Interactive);
    h->resizeSection(ModList::COL_CATEGORY, 133);
    CHECK(h->sectionSize(ModList::COL_CATEGORY) == 133);
    r.view->saveState(*r.settings);
    CHECK(r.settings->sync() == QSettings::NoError);
    ini = kit::scratch("modlistview-savedini") + "/ModOrganizer.ini";
    CHECK(QFile::copy(r.settings->filename(), ini));
  }
  Options o;
  o.ini = ini;
  Rig r("savedcolumns-again", o);
  QHeaderView* h = r.view->header();
  CHECK(!h->isSectionHidden(ModList::COL_CATEGORY));
  CHECK(h->isSectionHidden(ModList::COL_PRIORITY));
  CHECK(h->sectionSize(ModList::COL_CATEGORY) == 133);
}

#include "modlistview_paint.inc"
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  app.setStyle("Fusion");
  QApplication::setDoubleClickInterval(120);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("modlistview_test");
  g_root = kit::scratch("modlistview");
  app.setProperty("dataPath", g_root);
  GlobalSettings::setApplicationDirectory(g_root);
  FluentMotion::setEnabled(true);
  // the offscreen platform has no fonts of its own: Windows' text and icon fonts, so
  // that what the list writes and draws can be seen
  const QString fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
  for (const char* file : {"segoeui.ttf", "seguisb.ttf", "seguisym.ttf", "SegoeIcons.ttf",
                           "segmdl2.ttf"}) {
    QFontDatabase::addApplicationFont(fonts + file);
  }
  QApplication::setFont(QFont("Segoe UI", 9));
  CHECK(FluentIcons::hasGlyphFont());
  ModListViewActions::describe = [](const QModelIndexList& indices) {
    QStringList names;
    for (const auto& i : indices) {
      names << ModInfo::getByIndex(i.data(ModList::IndexRole).toInt())->name();
    }
    names.sort();
    return names.join(' ');
  };

  const std::pair<const char*, void (*)()> parts[] = {
      {"grouping", grouping},
      {"noSeparators", noSeparators},
      {"perProfile", perProfileSeparators},
      {"navigation", navigation},
      {"scrolling", scrolling},
      {"counting", counting},
      {"filters", filters},
      {"markers", markers},
      {"pluginHighlight", pluginHighlight},
      {"rowContents", rowContents},
      {"painting", painting},
      {"mouse", mouse},
      {"doubleClicks", doubleClicks},
      {"committing", committing},
      {"keyboard", keyboard},
      {"keyboardSeparators", keyboardSeparators},
      {"copying", copying},
      {"contextMenu", contextMenu},
      {"droppedFolder", droppedFolder},
      {"droppedArchives", droppedArchives},
      {"dragging", dragging},
      {"hovering", hovering},
      {"layout", layout},
      {"statusPills", statusPills},
      {"statusBand", statusBand},
      {"statusColumn", statusColumn},
      {"iconDelegate", iconDelegate},
      {"flagIcons", flagIcons},
      {"conflictIcons", conflictIcons},
      {"contentIcons", contentIconDelegate},
      {"versionIcons", versionIcons},
      {"counters", counters},
      {"switchAnimations", switchAnimations},
      {"unusualLists", unusualLists},
      {"savedColumns", savedColumns},
      {"markBar", markBar},
      {"dropCard", dropCard}};
  const QByteArray only = qgetenv("MO2R_MLV_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  TestMod::collection().clear();
  TestMod::reindex();
  return kit::finish("modlistview_test");
}
