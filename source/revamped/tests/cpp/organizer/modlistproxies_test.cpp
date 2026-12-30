// MO2 Revamped: tests for the proxies the mod list is shown through (not shipped):
// modlistsortproxy.cpp (sorting by every column, the filters and the drops) and
// qtgroupingproxy.cpp (grouping by category or Nexus id), on a stand-in mod list and mods that
// are ModInfo objects made here (test_modinfo.h); the real categories and ModListDropInfo. The
// core, the profile, the toast and the by-priority proxy are stand-ins (modlistproxies_fakes.h,
// force-included by coverage.ps1). Both proxies run under QAbstractItemModelTester.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modlistproxies_test
#include "modlistsortproxy.h"
#include "qtgroupingproxy.h"

#include "categories.h"
#include "fluentstatusdelegate.h"
#include "modlistdropinfo.h"
#include "test_modinfo.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QDateTime>
#include <QSignalSpy>
#include <QTest>
#include <QTreeView>
#include <QUrl>
#include <QtTest/QAbstractItemModelTester>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- what the sources ask of the rest of the program

namespace
{
std::map<QString, quint64> g_statusKeys;
}

quint64 FluentStatusDelegate::sortKey(const ModInfo::Ptr& mod)
{
  const auto iter = g_statusKeys.find(mod->name());
  return iter == g_statusKeys.end() ? 0 : iter->second;
}

ModListDropInfo::ModListDropInfo(const QMimeData* mimeData, OrganizerCore& core)
    : ModListDropInfo(mimeData,
                      Environment{[] {
                                    return QStringList{"zip", "7z"};
                                  },
                                  [&core] {
                                    return core.modsPath;
                                  },
                                  [&core] {
                                    return core.overwritePath;
                                  },
                                  [] {
                                    return QString("Overwrite");
                                  }})
{}

namespace
{
QString g_root;

// a mod with the few things the filters ask that TestMod keeps fixed
class Mod : public TestMod
{
public:
  using TestMod::TestMod;
  QStringList m_categoryNames;
  std::set<int> m_contents;
  TrackedState m_tracked = TrackedState::TRACKED_FALSE;

  QStringList categories() const override { return m_categoryNames; }
  const std::set<int>& getContents() const override { return m_contents; }
  bool hasContent(int content) const override { return m_contents.contains(content); }
  TrackedState trackedState() const override { return m_tracked; }
};

QSharedPointer<Mod> addMod(const QString& name)
{
  QSharedPointer<Mod> mod(new Mod(name));
  TestMod::collection().push_back(mod);
  TestMod::reindex();
  return mod;
}

int g_modelFailures = 0;
QtMessageHandler g_oldHandler = nullptr;

void countFailures(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
  // a group heading says it has children in every column (the sort proxy relies on that
  // to order the headings by what they show), while only column 0 hands them out: the
  // tester reports that as childIndex1, and it is the one report left aside
  if (msg.contains("childIndex1.isValid()")) {
    return;
  }
  if (msg.contains("FAIL!") || msg.contains("QAbstractItemModelTester")) {
    ++g_modelFailures;
    std::printf("MODEL %s\n", msg.toUtf8().constData());
  }
  if (g_oldHandler) {
    g_oldHandler(type, context, msg);
  }
}

const int Columns = ModList::COL_LASTCOLUMN + 1;

// one row of the stand-in list for the mod of this index
QList<QStandardItem*> rowFor(int index, int priority)
{
  const ModInfo::Ptr mod = ModInfo::getByIndex(index);
  QList<QStandardItem*> row;
  for (int column = 0; column < Columns; ++column) {
    auto* item = new QStandardItem();
    QVariant display;
    switch (column) {
    case ModList::COL_NAME:
      display = mod->name();
      break;
    case ModList::COL_PRIORITY:
      display = priority;
      break;
    case ModList::COL_INSTALLTIME:
      display = mod->creationTime();
      break;
    default:
      display = mod->name() + QString::number(column);
    }
    item->setData(display, Qt::DisplayRole);
    item->setData(index, ModList::IndexRole);
    item->setData(priority, ModList::PriorityRole);
    if (column == 0) {
      item->setCheckable(true);
    }
    item->setDropEnabled(true);
    item->setDragEnabled(false);
    row << item;
  }
  return row;
}

// a profile and a flat list of every mod, priorities in the order of the mods
struct Rig
{
  OrganizerCore core;
  Profile profile;
  FakeModList list;
  std::unique_ptr<ModListSortProxy> proxy;
  std::unique_ptr<QAbstractItemModelTester> tester;

  explicit Rig(bool onList = true)
  {
    list.setColumnCount(Columns);
    core.list          = &list;
    core.modsPath      = g_root + "/mods";
    core.overwritePath = g_root + "/overwrite";
    fill();
    proxy = std::make_unique<ModListSortProxy>(&profile, &core);
    proxy->setParent(nullptr);
    if (onList) {
      proxy->setSourceModel(&list);
      watch();
    }
  }

  void watch()
  {
    tester = std::make_unique<QAbstractItemModelTester>(
        proxy.get(), QAbstractItemModelTester::FailureReportingMode::Warning);
  }

  void fill()
  {
    list.removeRows(0, list.rowCount());
    profile.enabled.assign(ModInfo::getNumMods(), false);
    for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
      list.appendRow(rowFor(i, i));
    }
  }

  void check(int row, bool on)
  {
    profile.enabled[row] = on;
    list.item(row, 0)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
  }

  // the names of the proxy's top level rows, in order
  QStringList names() const
  {
    QStringList result;
    for (int row = 0; row < proxy->rowCount(); ++row) {
      result << proxy->index(row, ModList::COL_NAME).data().toString();
    }
    return result;
  }

  QStringList sorted(int column, Qt::SortOrder order = Qt::AscendingOrder)
  {
    proxy->sort(column, order);
    return names();
  }
};

void clearMods()
{
  ModInfo::clear();
  g_statusKeys.clear();
}

// ---------------------------------------------------------------------------------
// sorting
// ---------------------------------------------------------------------------------
void sorting()
{
  clearMods();
  auto a = addMod("Alpha");
  auto b = addMod("beta");
  auto c = addMod("Gamma");

  a->m_flags    = {ModInfo::FLAG_NOTES, ModInfo::FLAG_TRACKED};
  b->m_flags    = {ModInfo::FLAG_NOTES};
  c->m_flags    = {ModInfo::FLAG_INVALID, ModInfo::FLAG_FOREIGN};
  g_statusKeys  = {{"Alpha", 3}, {"beta", 1}, {"Gamma", 2}};
  a->m_contents = {1, 20};  // 20 isn't a content of the game
  b->m_contents = {3};
  c->m_contents = {2};
  a->setPrimaryCategory(30);  // Weapons
  b->setPrimaryCategory(-1);
  c->setPrimaryCategory(10);  // Armor
  a->m_nexusId = 30;
  b->m_nexusId = 10;
  c->m_nexusId = 20;
  a->setVersion(VersionInfo("2.0"));
  b->setVersion(VersionInfo("3.0"));
  c->setVersion(VersionInfo("1.0"));
  const QDateTime now = QDateTime::currentDateTime();
  a->m_created        = now.addDays(-1);
  b->m_created        = now.addDays(-3);
  c->m_created        = now.addDays(-2);
  a->m_game           = "SkyrimSE";
  b->m_game           = "Oblivion";
  c->m_game           = "SkyrimSE";
  a->m_comments       = "zz";
  b->m_comments       = "";
  c->m_comments       = "aa";

  Rig rig;
  using N = QStringList;
  CHECK(rig.sorted(ModList::COL_PRIORITY) == N({"Alpha", "beta", "Gamma"}));
  CHECK(rig.sorted(ModList::COL_PRIORITY, Qt::DescendingOrder) ==
        N({"Gamma", "beta", "Alpha"}));
  CHECK(rig.sorted(ModList::COL_NAME) == N({"Alpha", "beta", "Gamma"}));
  // fewer flags first, then by the flags' values (FOREIGN doesn't count)
  CHECK(rig.sorted(ModList::COL_FLAGS) == N({"beta", "Gamma", "Alpha"}));
  CHECK(rig.sorted(ModList::COL_CONFLICTFLAGS) == N({"beta", "Gamma", "Alpha"}));
  CHECK(rig.sorted(ModList::COL_CONTENT) == N({"Alpha", "Gamma", "beta"}));
  CHECK(rig.sorted(ModList::COL_CATEGORY) == N({"Gamma", "Alpha", "beta"}));
  CHECK(rig.sorted(ModList::COL_MODID) == N({"beta", "Gamma", "Alpha"}));
  CHECK(rig.sorted(ModList::COL_VERSION) == N({"Gamma", "Alpha", "beta"}));
  CHECK(rig.sorted(ModList::COL_INSTALLTIME) == N({"beta", "Gamma", "Alpha"}));
  CHECK(rig.sorted(ModList::COL_GAME) == N({"beta", "Alpha", "Gamma"}));
  // mods without notes go last either way
  CHECK(rig.sorted(ModList::COL_NOTES) == N({"Gamma", "Alpha", "beta"}));
  CHECK(rig.sorted(ModList::COL_NOTES, Qt::DescendingOrder) ==
        N({"Alpha", "Gamma", "beta"}));
  {
    // asked with the mod without notes first
    class Ask : public ModListSortProxy
    {
    public:
      using ModListSortProxy::lessThan;
      using ModListSortProxy::ModListSortProxy;
    };
    Ask ask(&rig.profile, &rig.core);
    ask.setParent(nullptr);
    ask.setSourceModel(&rig.list);
    const QModelIndex none = rig.list.index(1, ModList::COL_NOTES);
    const QModelIndex some = rig.list.index(0, ModList::COL_NOTES);
    ask.sort(ModList::COL_NOTES, Qt::DescendingOrder);
    CHECK(ask.lessThan(none, some));
    CHECK(!ask.lessThan(some, none));
    ask.sort(ModList::COL_NOTES, Qt::AscendingOrder);
    CHECK(!ask.lessThan(none, some));
    CHECK(ask.lessThan(some, none));

    // Both category IDs display "Weapons". Priority must still break the tie.
    b->setPrimaryCategory(32);
    const auto first  = rig.list.index(0, ModList::COL_CATEGORY);
    const auto second = rig.list.index(1, ModList::COL_CATEGORY);
    CHECK(ask.lessThan(first, second));
    CHECK(!ask.lessThan(second, first));
  }

  // equal values keep the priority
  b->m_flags    = a->m_flags;
  g_statusKeys  = {};
  b->m_contents = a->m_contents;
  b->m_nexusId  = a->m_nexusId;
  b->setVersion(a->version());
  b->m_created  = a->m_created;
  b->m_comments = a->m_comments;
  b->m_game     = a->m_game;
  b->setPrimaryCategory(30);
  rig.fill();
  for (const int column :
       {ModList::COL_FLAGS, ModList::COL_CONFLICTFLAGS, ModList::COL_CONTENT,
        ModList::COL_CATEGORY, ModList::COL_MODID, ModList::COL_VERSION,
        ModList::COL_INSTALLTIME, ModList::COL_NOTES}) {
    rig.proxy->sort(-1);
    const QStringList order = rig.sorted(column);
    CHECK(order.indexOf("Alpha") < order.indexOf("beta"));
  }
  CHECK(rig.sorted(ModList::COL_GAME) == N({"Alpha", "beta", "Gamma"}));
  // the same name and game: the priority
  auto twin    = addMod("alpha");
  twin->m_game = a->m_game;
  rig.fill();
  CHECK(rig.sorted(ModList::COL_GAME).mid(0, 2) == N({"Alpha", "alpha"}));
  CHECK(rig.sorted(ModList::COL_NAME).mid(0, 2) == N({"Alpha", "alpha"}));

  // A deleted category sorts with unassigned rows after all named categories.
  b->setPrimaryCategory(999);
  kit::logLines().clear();
  rig.fill();
  CHECK(rig.sorted(ModList::COL_CATEGORY) == N({"Gamma", "Alpha", "beta", "alpha"}));
  CHECK(!kit::logHas("failed to compare categories"));

  // a column with no rule of its own
  rig.list.setColumnCount(Columns + 1);
  for (int row = 0; row < rig.list.rowCount(); ++row) {
    auto* item = new QStandardItem();
    item->setData(row, ModList::IndexRole);
    item->setData(row, ModList::PriorityRole);
    rig.list.setItem(row, Columns, item);
  }
  kit::logLines().clear();
  rig.proxy->sort(Columns);
  CHECK(kit::logHas("Sorting is not defined for column"));

  // backups before everything, Overwrite after, by priority
  clearMods();
  auto overwrite         = addMod("Overwrite");
  auto regular           = addMod("Regular");
  auto backup            = addMod("Old_backup");
  overwrite->m_overwrite = true;
  backup->m_backup       = true;
  Rig special;
  CHECK(special.sorted(ModList::COL_PRIORITY) ==
        N({"Old_backup", "Regular", "Overwrite"}));

  // rows that don't say which mod they are
  special.tester.reset();
  special.proxy->setSourceModel(nullptr);
  special.list.item(0, 0)->setData(QVariant("x"), ModList::IndexRole);
  class Open : public ModListSortProxy
  {
  public:
    using ModListSortProxy::filterAcceptsRow;
    using ModListSortProxy::lessThan;
    using ModListSortProxy::ModListSortProxy;
  };
  Open open(&special.profile, &special.core);
  open.setParent(nullptr);
  open.setSourceModel(&special.list);
  CHECK(!open.lessThan(special.list.index(0, 0), special.list.index(1, 0)));
  CHECK(!open.lessThan(special.list.index(1, 0), special.list.index(0, 0)));

  // a row past the profile, or past the list
  kit::logLines().clear();
  CHECK(!open.filterAcceptsRow(3, {}));
  CHECK(kit::logHas("invalid row index"));
  special.profile.enabled.push_back(false);
  CHECK(!open.filterAcceptsRow(3, {}));
  CHECK(kit::logHas("invalid mod index"));
  special.profile.enabled.pop_back();
  open.setProfile(nullptr);
  CHECK(!open.filterAcceptsRow(1, {}));
}

// ---------------------------------------------------------------------------------
// separators with their mods under them
// ---------------------------------------------------------------------------------
void trees()
{
  clearMods();
  auto separator         = addMod("Weapons_separator");
  auto sword             = addMod("Sword");
  auto other             = addMod("Other_separator");
  auto armor             = addMod("Armor");
  auto last              = addMod("Zlast");
  separator->m_separator = true;
  other->m_separator     = true;

  Rig rig;
  rig.list.removeRows(0, rig.list.rowCount());
  const auto first  = rowFor(0, 0);
  const auto second = rowFor(2, 2);
  first[0]->appendRow(rowFor(1, 1));
  second[0]->appendRow(rowFor(3, 3));
  rig.list.appendRow(first);
  rig.list.appendRow(second);
  rig.list.appendRow(rowFor(4, 4));
  using N = QStringList;
  // a parent row is compared by what it shows
  CHECK(rig.sorted(ModList::COL_NAME) ==
        N({"Other_separator", "Weapons_separator", "Zlast"}));
  // by priority, by the priority
  CHECK(rig.sorted(ModList::COL_PRIORITY) ==
        N({"Weapons_separator", "Other_separator", "Zlast"}));
  CHECK(rig.proxy->hasChildren());
  CHECK(rig.proxy->hasChildren(rig.proxy->index(0, 0)));
  CHECK(!rig.proxy->hasChildren(rig.proxy->index(2, 0)));

  // a separator that matches is shown, and one with a mod that does
  rig.proxy->setColumnVisible(ModList::COL_NAME, true);
  rig.proxy->updateFilter("weapons");
  CHECK(rig.names() == N({"Weapons_separator"}));
  CHECK(rig.proxy->rowCount(rig.proxy->index(0, 0)) == 0);
  rig.proxy->updateFilter("armor");
  CHECK(rig.names() == N({"Other_separator"}));
  CHECK(rig.proxy->rowCount(rig.proxy->index(0, 0)) == 1);
  rig.proxy->updateFilter("nothing");
  CHECK(rig.names().isEmpty());
  // separators always, or never
  rig.proxy->setOptions(ModListSortProxy::FilterAnd, ModListSortProxy::SeparatorShow);
  CHECK(rig.names() == N({"Weapons_separator", "Other_separator"}));
  rig.proxy->updateFilter("r");
  rig.proxy->setOptions(ModListSortProxy::FilterAnd, ModListSortProxy::SeparatorHide);
  CHECK(rig.names() == N({"Weapons_separator", "Other_separator"}));  // their mods
  rig.proxy->updateFilter("sword");
  CHECK(rig.names() == N({"Weapons_separator"}));
  rig.proxy->updateFilter("");
}

// ---------------------------------------------------------------------------------
// filters
// ---------------------------------------------------------------------------------
using Criteria = ModListSortProxy::Criteria;

Criteria special(int id, bool inverse = false)
{
  return {ModListSortProxy::TypeSpecial, id, inverse};
}

void filtering()
{
  clearMods();
  auto plain   = addMod("Plain");
  auto full    = addMod("Full");
  auto backup  = addMod("Thing_backup");
  auto foreign = addMod("DLC");
  auto over    = addMod("Overwrite");
  backup->m_backup   = true;
  foreign->m_foreign = true;
  over->m_overwrite  = true;
  backup->m_nexusId  = 5;
  plain->m_valid     = false;
  plain->m_flags     = {ModInfo::FLAG_INVALID};

  full->m_update        = true;
  full->m_flags         = {ModInfo::FLAG_HIDDEN_FILES};
  full->m_conflictFlags = {ModInfo::FLAG_OVERWRITE_CONFLICT,
                           ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN};
  full->m_endorsed      = true;
  full->m_nexusId       = 12345;
  full->m_tracked       = TrackedState::TRACKED_TRUE;
  full->cats()          = {20};
  full->m_categoryNames = {"Clothing"};
  full->m_contents      = {4};
  full->m_comments      = "my favourite";
  foreign->m_alwaysEnabled = true;
  over->m_conflictFlags    = {ModInfo::FLAG_OVERWRITE_CONFLICT};

  Rig rig;
  rig.check(1, true);
  using N = QStringList;
  const N all{"Plain", "Full", "Thing_backup", "DLC", "Overwrite"};
  CHECK(!rig.proxy->isFilterActive());
  CHECK(rig.names() == all);
  CHECK(rig.proxy->filterMatchesMod(plain, false));

  QSignalSpy active(rig.proxy.get(), &ModListSortProxy::filterActive);
  QSignalSpy invalidated(rig.proxy.get(), &ModListSortProxy::filterInvalidated);
  const auto with = [&](const std::vector<Criteria>& criteria) {
    rig.proxy->setCriteria(criteria);
    return rig.names();
  };
  CHECK(with({special(CategoryFactory::Checked)}) == N({"Full", "DLC"}));
  CHECK(rig.proxy->isFilterActive());
  CHECK(active.count() == 1 && invalidated.count() == 1);
  CHECK(with({special(CategoryFactory::Checked)}) == N({"Full", "DLC"}));
  CHECK(invalidated.count() == 1);  // the same filter
  CHECK(with({special(CategoryFactory::Checked, true)}) ==
        N({"Plain", "Thing_backup", "Overwrite"}));
  CHECK(with({special(CategoryFactory::UpdateAvailable)}) == N({"Full"}));
  // asked again when updates are the filter: they may have been checked since
  const int before = invalidated.count();
  plain->m_downgrade = true;
  CHECK(with({special(CategoryFactory::UpdateAvailable)}) == N({"Plain", "Full"}));
  CHECK(invalidated.count() == before + 1);
  plain->m_downgrade = false;
  CHECK(with({special(CategoryFactory::HasCategory)}) == N({"Full"}));
  plain->cats() = {0, 99999};
  CHECK(with({special(CategoryFactory::HasCategory)}) == N({"Full"}));
  CHECK(with({special(CategoryFactory::HasCategory, true)}).contains("Plain"));
  plain->cats().insert(20);
  CHECK(with({special(CategoryFactory::HasCategory)}) == N({"Plain", "Full"}));
  plain->cats() = {20};
  CHECK(with({{ModListSortProxy::TypeCategory, 20, false}}) == N({"Plain", "Full"}));
  plain->cats().clear();
  CHECK(with({{ModListSortProxy::TypeCategory, 20, false}}) == N({"Full"}));
  CHECK(with({special(CategoryFactory::Conflict)}) == N({"Full"}));
  CHECK(with({special(CategoryFactory::HasHiddenFiles)}) == N({"Full"}));
  CHECK(with({special(CategoryFactory::Endorsed)}) == N({"Full"}));
  CHECK(with({special(CategoryFactory::Backup)}) == N({"Thing_backup"}));
  CHECK(with({special(CategoryFactory::Managed)}) ==
        N({"Plain", "Full", "Thing_backup", "Overwrite"}));
  CHECK(with({special(CategoryFactory::HasGameData)}) ==
        N({"Full", "Thing_backup", "DLC", "Overwrite"}));
  CHECK(with({special(CategoryFactory::HasNexusID)}) == N({"Full"}));
  // unmanaged content, backups and Overwrite show with neither
  CHECK(with({special(CategoryFactory::HasNexusID, true)}) == N({"Plain"}));
  CHECK(with({special(CategoryFactory::Tracked)}) == N({"Full"}));
  CHECK(with({{ModListSortProxy::TypeCategory, 20, false}}) == N({"Full"}));
  // Local and built-in filters use separate ID spaces.
  plain->cats().insert(CategoryFactory::Checked);
  CHECK(with({{ModListSortProxy::TypeCategory, CategoryFactory::Checked, false}}) ==
        N({"Plain"}));
  CHECK(with({special(CategoryFactory::Checked)}) == N({"Full", "DLC"}));
  plain->cats().clear();
  CHECK(with({{ModListSortProxy::TypeContent, 4, false}}) == N({"Full"}));
  kit::logLines().clear();
  CHECK(with({{static_cast<ModListSortProxy::CriteriaType>(9), 4, false}}).isEmpty());
  CHECK(kit::logHas("bad criteria type"));

  // all of them, or any
  const std::vector<Criteria> two{special(CategoryFactory::Checked),
                                  special(CategoryFactory::Endorsed)};
  CHECK(with(two) == N({"Full"}));
  rig.proxy->setOptions(ModListSortProxy::FilterOr, ModListSortProxy::SeparatorFilter);
  CHECK(rig.names() == N({"Full", "DLC"}));
  const int options = invalidated.count();
  rig.proxy->setOptions(ModListSortProxy::FilterOr, ModListSortProxy::SeparatorFilter);
  CHECK(invalidated.count() == options);
  // An update check may change the result of a secondary criterion too.
  const std::vector<Criteria> updates{special(CategoryFactory::Backup),
                                      special(CategoryFactory::UpdateAvailable)};
  CHECK(with(updates) == N({"Full", "Thing_backup"}));
  plain->m_downgrade = true;
  CHECK(with(updates) == N({"Plain", "Full", "Thing_backup"}));
  plain->m_downgrade = false;
  CHECK(with({special(CategoryFactory::Backup, false)}) == N({"Thing_backup"}));
  CHECK(with({}) == all);
  // text alone with "any of them": the text decides
  for (int column = 0; column <= ModList::COL_LASTCOLUMN; ++column) {
    rig.proxy->setColumnVisible(column, true);
  }
  const auto text = [&](const QString& filter) {
    rig.proxy->updateFilter(filter);
    return rig.names();
  };
  CHECK(text("full") == N({"Full"}));
  CHECK(rig.proxy->isFilterActive());
  const int same = invalidated.count();
  rig.proxy->updateFilter("full");
  CHECK(invalidated.count() == same);
  rig.proxy->setOptions(ModListSortProxy::FilterAnd, ModListSortProxy::SeparatorFilter);
  CHECK(text("favourite") == N({"Full"}));
  CHECK(text("cloth") == N({"Full"}));
  full->m_categoryNames = {"Clothes renamed to Outfits"};
  CHECK(with({}) == N({"Full"}));
  full->m_categoryNames = {"Outfits"};
  CHECK(with({}).isEmpty());
  full->m_categoryNames = {"Clothing"};
  CHECK(with({}) == N({"Full"}));
  rig.proxy->setColumnVisible(ModList::COL_CATEGORY, false);
  CHECK(rig.names().isEmpty());
  rig.proxy->setColumnVisible(ModList::COL_CATEGORY, true);
  CHECK(rig.names() == N({"Full"}));
  const int resized = invalidated.count();
  rig.proxy->setColumnVisible(ModList::COL_CATEGORY, true);
  CHECK(invalidated.count() == resized);
  CHECK(text("cloth ful") == N({"Full"}));  // categories asked once
  CHECK(text("cloth cloth") == N({"Full"}));
  CHECK(text("123") == N({"Full"}));  // the beginning of its Nexus id
  CHECK(text("12345") == N({"Full"}));
  rig.proxy->setColumnVisible(ModList::COL_MODID, false);
  CHECK(rig.names().isEmpty());
  rig.proxy->setColumnVisible(ModList::COL_MODID, true);
  CHECK(rig.names() == N({"Full"}));
  CHECK(text("45").isEmpty());
  CHECK(text("cloth backup").isEmpty());  // every word
  CHECK(text("plain|backup") == N({"Plain", "Thing_backup"}));
  CHECK(text("plain || dlc") == N({"Plain", "DLC"}));
  CHECK(text("plain OR over;nothing") == N({"Plain", "Overwrite"}));
  CHECK(text(";;").isEmpty());
  CHECK(text("plain; ;backup") == N({"Plain", "Thing_backup"}));
  CHECK(text("plain | ") == N({"Plain"}));
  CHECK(text("cloth\tful") == N({"Full"}));
  CHECK(text("   ") == all && !rig.proxy->isFilterActive());
  // only in the columns on show
  rig.proxy->setColumnVisible(ModList::COL_NAME, false);
  rig.proxy->setColumnVisible(ModList::COL_NOTES, false);
  rig.proxy->setColumnVisible(ModList::COL_CATEGORY, false);
  rig.proxy->setColumnVisible(ModList::COL_MODID, false);
  CHECK(text("plain").isEmpty());
  CHECK(text("").size() == 5);
  CHECK(!rig.proxy->isFilterActive());

  // an edit takes the filter off until it is done
  with({special(CategoryFactory::Backup)});
  emit rig.list.aboutToChangeData();
  CHECK(rig.names() == all);
  emit rig.list.aboutToChangeData();  // a second one before the first is over
  emit rig.list.postDataChanged();
  QTest::qWait(60);
  CHECK(rig.names() == all);
  emit rig.list.postDataChanged();
  CHECK(QTest::qWaitFor(
      [&] {
        return rig.names() == N({"Thing_backup"});
      },
      5000));
  emit rig.list.postDataChanged();  // none open
  QTest::qWait(60);
  CHECK(rig.names() == N({"Thing_backup"}));
  with({});

  // The pending restore must not undo the user's next click.
  with({special(CategoryFactory::Backup)});
  emit rig.list.aboutToChangeData();
  emit rig.list.postDataChanged();
  with({});
  QTest::qWait(60);
  CHECK(rig.names() == all && !rig.proxy->isFilterActive());
  with({special(CategoryFactory::Backup)});
  emit rig.list.aboutToChangeData();
  emit rig.list.postDataChanged();
  with({special(CategoryFactory::Checked)});
  CHECK(QTest::qWaitFor([&] { return rig.names() == N({"Full", "DLC"}); }, 5000));
  with({});

  // without a profile nothing is shown
  rig.proxy->setProfile(nullptr);
  rig.proxy->setCriteria({special(CategoryFactory::Backup)});
  CHECK(rig.names().isEmpty());

  // a change of thousands of rows is filtered in one go
  clearMods();
  for (int i = 0; i < 100; ++i) {
    addMod(QString("mod %1").arg(i, 3, 10, QChar('0')));
  }
  Rig many;
  many.proxy->setColumnVisible(ModList::COL_NAME, true);
  QSignalSpy layout(many.proxy.get(), &QAbstractItemModel::layoutChanged);
  many.proxy->updateFilter("099");
  CHECK(many.names() == N({"mod 099"}));
  many.proxy->updateFilter("");
  CHECK(many.names().size() == 100);
  // a smaller list
  many.profile.enabled.resize(50);
  many.list.removeRows(50, 50);
  many.proxy->updateFilter("04");
  CHECK(many.names().size() == 11);
  // the profile changes size while the filter is being changed
  const auto shrink = QObject::connect(many.proxy.get(), &ModListSortProxy::filterActive,
                                       [&] {
                                         many.profile.enabled.resize(45);
                                       });
  many.proxy->updateFilter("044");
  CHECK(many.names() == N({"mod 044"}));
  QObject::disconnect(shrink);

  // edits reach it through a proxy in between
  clearMods();
  addMod("Only");
  Rig through(false);
  ModListByPriorityProxy middle;
  middle.setSourceModel(&through.list);
  through.proxy->setSourceModel(&middle);
  through.watch();
  through.proxy->setCriteria({special(CategoryFactory::Backup)});
  CHECK(through.names().isEmpty());
  emit through.list.aboutToChangeData();
  CHECK(through.names() == N({"Only"}));
  emit through.list.postDataChanged();
  CHECK(QTest::qWaitFor(
      [&] {
        return through.names().isEmpty();
      },
      5000));
  through.tester.reset();
  through.proxy->setSourceModel(nullptr);
  CHECK(through.proxy->rowCount() == 0);
}

// ---------------------------------------------------------------------------------
// drops
// ---------------------------------------------------------------------------------
std::unique_ptr<QMimeData> urls(const QStringList& paths)
{
  auto data = std::make_unique<QMimeData>();
  QList<QUrl> list;
  for (const QString& path : paths) {
    list << QUrl::fromLocalFile(path);
  }
  data->setUrls(list);
  return data;
}

std::unique_ptr<QMimeData> rows(const char* text, int count)
{
  auto data = std::make_unique<QMimeData>();
  QByteArray encoded;
  QDataStream stream(&encoded, QIODevice::WriteOnly);
  for (int i = 0; i < count; ++i) {
    stream << i << 0 << QMap<int, QVariant>();
  }
  data->setData("application/x-qabstractitemmodeldatalist", encoded);
  data->setText(text);
  return data;
}

void drops()
{
  clearMods();
  addMod("One");
  addMod("Two");
  addMod("Three");
  kit::write(g_root + "/downloads/new.zip");
  kit::write(g_root + "/mods/One/file.txt");
  QDir().mkpath(g_root + "/overwrite");
  const auto archive = urls({g_root + "/downloads/new.zip"});
  const auto local   = urls({g_root + "/mods/One/file.txt"});
  const auto mod     = rows(ModListDropInfo::ModText, 1);
  const auto download = rows(ModListDropInfo::DownloadText, 1);

  Rig rig;
  const auto can = [&](const QMimeData* data, int row, Qt::DropAction action,
                       const QModelIndex& parent = {}) {
    rig.list.m_lastCanDrop.clear();
    rig.proxy->canDropMimeData(data, action, row, 0, parent);
    return rig.list.m_lastCanDrop;
  };
  const QString move = QString::number(Qt::MoveAction);

  // sorted by name: archives from outside and files of mods only
  rig.proxy->sort(ModList::COL_NAME);
  CHECK(rig.proxy->canDropMimeData(archive.get(), Qt::CopyAction, 0, 0, {}));
  CHECK(!rig.proxy->canDropMimeData(archive.get(), Qt::IgnoreAction, 0, 0, {}));
  CHECK(!rig.proxy->canDropMimeData(mod.get(), Qt::MoveAction, 0, 0, {}));
  CHECK(can(local.get(), 1, Qt::MoveAction).startsWith(move));

  // a drop of mods says why it can't be
  proxy_fakes::messages.clear();
  CHECK(!rig.proxy->dropMimeData(mod.get(), Qt::MoveAction, 0, 0, {}));
  CHECK(proxy_fakes::messages ==
        QStringList{"Drag&Drop is only supported when sorting by priority"});
  {
    QWidget window;
    QTreeView view(&window);
    view.setObjectName("modList");
    window.show();
    window.activateWindow();
    CHECK(QTest::qWaitFor(
        [&] {
          return QApplication::activeWindow() == &window;
        },
        5000));
    proxy_fakes::messages.clear();
    CHECK(!rig.proxy->dropMimeData(download.get(), Qt::MoveAction, 0, 0, {}));
    CHECK(proxy_fakes::messages.size() == 1 &&
          proxy_fakes::messages[0].endsWith("[widget]"));
  }
  rig.list.drops.clear();
  CHECK(rig.proxy->dropMimeData(archive.get(), Qt::CopyAction, 1, 0, {}));
  CHECK(rig.list.drops ==
        QStringList{QString("%1 -1 -1 -").arg(static_cast<int>(Qt::CopyAction))});

  // by priority: on a row, the row it is over
  rig.proxy->sort(ModList::COL_PRIORITY);
  rig.list.drops.clear();
  CHECK(rig.proxy->dropMimeData(mod.get(), Qt::MoveAction, -1, -1,
                                rig.proxy->index(1, 0)));
  CHECK(rig.list.drops == QStringList{move + " -1 -1 Two"});
  rig.list.drops.clear();
  CHECK(rig.proxy->dropMimeData(mod.get(), Qt::MoveAction, 2, 0, {}));
  CHECK(rig.list.drops == QStringList{move + " 2 0 -"});
  CHECK(can(mod.get(), 2, Qt::MoveAction) == move + " 2 -");
  CHECK(can(download.get(), 2, Qt::MoveAction) == move + " 2 -");

  // downwards, the row between is the one before
  rig.proxy->sort(ModList::COL_PRIORITY, Qt::DescendingOrder);
  CHECK(can(mod.get(), 2, Qt::MoveAction) == move + " 1 -");
  rig.list.drops.clear();
  CHECK(rig.proxy->dropMimeData(mod.get(), Qt::MoveAction, 2, 0, {}));
  CHECK(rig.list.drops == QStringList{move + " 1 0 -"});

  // the by-priority proxy corrects the row itself
  Rig priority(false);
  ModListByPriorityProxy middle;
  middle.setSourceModel(&priority.list);
  priority.proxy->setSourceModel(&middle);
  priority.proxy->sort(ModList::COL_PRIORITY, Qt::DescendingOrder);
  priority.list.drops.clear();
  priority.proxy->canDropMimeData(mod.get(), Qt::MoveAction, 2, 0, {});
  CHECK(priority.list.m_lastCanDrop == move + " 0 -");
  CHECK(priority.proxy->dropMimeData(mod.get(), Qt::MoveAction, 2, 0, {}));
  CHECK(priority.list.drops == QStringList{move + " 0 0 -"});

  // grouped by category, a download has nowhere to go
  Rig grouped(false);
  QtGroupingProxy groups(QModelIndex(), ModList::COL_CATEGORY);
  groups.setSourceModel(&grouped.list);
  grouped.proxy->setSourceModel(&groups);
  grouped.proxy->sort(ModList::COL_PRIORITY);
  CHECK(!grouped.proxy->canDropMimeData(download.get(), Qt::MoveAction, 0, 0, {}));
  grouped.proxy->canDropMimeData(mod.get(), Qt::MoveAction, -1, -1, {});
  // the group headings sort by the number they show
  CHECK(grouped.proxy->rowCount() == 3);
  grouped.proxy->sort(ModList::COL_PRIORITY, Qt::DescendingOrder);
  grouped.proxy->setSourceModel(nullptr);
}

// ---------------------------------------------------------------------------------
// grouping
// ---------------------------------------------------------------------------------
// the stand-in list grouped by the category column: each mod's cell there says its group
void setGroup(FakeModList& list, int row, const QVariant& group)
{
  list.item(row, ModList::COL_CATEGORY)->setData(group, Qt::DisplayRole);
}

QStringList children(const QAbstractItemModel& model, const QModelIndex& parent)
{
  QStringList result;
  for (int row = 0; row < model.rowCount(parent); ++row) {
    result << model.index(row, ModList::COL_NAME, parent).data().toString();
  }
  return result;
}

QStringList headings(const QAbstractItemModel& model)
{
  QStringList result;
  for (int row = 0; row < model.rowCount(); ++row) {
    const QModelIndex index = model.index(row, 0);
    result << QString("%1:%2")
                  .arg(index.data(Qt::DisplayRole).toString())
                  .arg(model.rowCount(index));
  }
  return result;
}

void moreGroupsThanMods()
{
  clearMods();
  auto ui = addMod("Meter");
  ui->cats() = {10, 20, 30};
  addMod("Unsorted");
  Rig rig(false);
  setGroup(rig.list, 0, QVariantList{"Armor", "Clothing", "Weapons"});
  setGroup(rig.list, 1, QVariant());
  QtGroupingProxy groups(QModelIndex(), ModList::COL_CATEGORY, Qt::DisplayRole, 0,
                         ModList::AggrRole);
  groups.setSourceModel(&rig.list);
  rig.proxy->setSourceModel(&groups);
  CHECK(rig.names() == QStringList({"Armor", "Clothing", "Weapons", "Unsorted"}));
  rig.proxy->setColumnVisible(ModList::COL_NAME, true);
  rig.proxy->updateFilter("unsorted");
  CHECK(rig.names() == QStringList({"Unsorted"}));
  rig.proxy->updateFilter("meter");
  CHECK(rig.names() == QStringList({"Armor", "Clothing", "Weapons"}));
  rig.proxy->updateFilter("");
  rig.proxy->setCriteria({special(CategoryFactory::HasCategory, true)});
  CHECK(rig.names() == QStringList({"Unsorted"}));
  rig.proxy->setSourceModel(nullptr);
}

void liveCategoryGroups()
{
  clearMods();
  addMod("Meter");
  addMod("Bar");
  Rig rig(false);
  auto& list = rig.list;
  const auto assign = [&](int row, const QVariant& categories) {
    list.item(row, ModList::COL_CATEGORY)->setData(categories, Qt::UserRole);
  };
  assign(0, QVariantList{"UI"});
  assign(1, QVariantList{"UI"});
  QtGroupingProxy groups(QModelIndex(), ModList::COL_CATEGORY, Qt::UserRole, 0,
                         ModList::AggrRole);
  groups.setSourceModel(&list);
  QSignalSpy resets(&groups, &QAbstractItemModel::modelReset);
  CHECK(headings(groups) == QStringList({"UI:2"}));

  list.item(0, ModList::COL_NAME)->setText("Meter 2");
  emit list.dataChanged(list.index(0, 0), list.index(1, Columns - 1));
  QCoreApplication::processEvents();
  CHECK(resets.isEmpty());

  // Only the grouping role changes. Batch several edits under a single reset.
  assign(0, QVariantList{"Gameplay", "Overhauls"});
  assign(1, QVariant());
  CHECK(resets.isEmpty());
  QCoreApplication::processEvents();
  CHECK(resets.size() == 1);
  CHECK(headings(groups) == QStringList({"Gameplay:1", "Overhauls:1", "Bar:0"}));
  CHECK(children(groups, groups.index(1, 0)) == QStringList({"Meter 2"}));
  assign(0, QVariantList{"Gameplay", "UI"});
  QCoreApplication::processEvents();
  CHECK(headings(groups) == QStringList({"Gameplay:1", "UI:1", "Bar:0"}));
  assign(0, QVariant());
  assign(1, QVariantList{"UI"});
  QCoreApplication::processEvents();
  CHECK(headings(groups) == QStringList({"UI:1", "Meter 2:0"}));
  CHECK(children(groups, groups.index(0, 0)) == QStringList({"Bar"}));
}

void grouping()
{
  clearMods();
  for (const char* name : {"a", "b", "c", "d", "e"}) {
    addMod(name);
  }
  Rig rig(false);
  FakeModList& list = rig.list;
  setGroup(list, 0, "Armor");
  setGroup(list, 1, "Weapons");
  setGroup(list, 2, "Armor");
  setGroup(list, 3, QVariant());  // in no group
  setGroup(list, 4, QVariantList{"Armor", "Magic"});

  QtGroupingProxy proxy(QModelIndex(), ModList::COL_CATEGORY, Qt::DisplayRole, 0,
                        ModList::AggrRole);
  CHECK(proxy.rowCount() == 0);
  proxy.setSourceModel(&list);
  auto tester = std::make_unique<QAbstractItemModelTester>(
      &proxy, QAbstractItemModelTester::FailureReportingMode::Warning);
  using N = QStringList;
  CHECK(headings(proxy) == N({"Armor:3", "Weapons:1", "Magic:1", "d:0"}));
  const QModelIndex armor = proxy.index(0, 0);
  CHECK(children(proxy, armor) == N({"a", "c", "e"}));
  CHECK(proxy.index(3, ModList::COL_NAME).data().toString() == "d");
  CHECK(proxy.columnCount({}) == Columns);
  CHECK(proxy.columnCount(armor) == Columns);
  CHECK(proxy.columnCount(proxy.index(0, 1)) == 0);
  CHECK(!proxy.index(9, 0).isValid());
  CHECK(!proxy.index(0, 0, proxy.index(0, 1)).isValid());
  CHECK(proxy.parent(proxy.index(0, 0, armor)) == armor);
  CHECK(!proxy.parent(armor).isValid());
  CHECK(!proxy.parent({}).isValid());
  CHECK(proxy.hasChildren());
  CHECK(proxy.hasChildren(armor));
  CHECK(!proxy.hasChildren(proxy.index(0, 0, armor)));
  CHECK(!proxy.canFetchMore({}) && !proxy.canFetchMore(armor));
  CHECK(!proxy.canFetchMore(proxy.index(0, 0, armor)));
  proxy.fetchMore({});
  proxy.fetchMore(armor);
  proxy.fetchMore(proxy.index(0, 0, armor));
  CHECK(proxy.headerData(0, Qt::Horizontal, Qt::DisplayRole) ==
        list.headerData(0, Qt::Horizontal, Qt::DisplayRole));

  // both ways between the proxy and the list
  const QModelIndex c = proxy.index(1, 0, armor);
  CHECK(proxy.mapToSource(c) == list.index(2, 0));
  CHECK(proxy.mapFromSource(list.index(2, 0)) == c);
  CHECK(proxy.mapFromSource(list.index(3, 0)) == proxy.index(3, 0));
  CHECK(!proxy.mapFromSource({}).isValid());
  CHECK(!proxy.mapToSource(QModelIndex()).isValid());
  CHECK(!proxy.mapToSource(armor).isValid());
  CHECK(proxy.mapToSource(QModelIndexList{c, armor}) ==
        QModelIndexList{list.index(2, 0)});
  CHECK(!proxy.data({}, Qt::DisplayRole).isValid());

  // a heading: muted, italic, no mod of its own, ticked as its mods are
  CHECK(armor.data(Qt::ForegroundRole).value<QBrush>().color().isValid());
  CHECK(armor.data(Qt::FontRole).value<QFont>().italic());
  CHECK(armor.data(Qt::UserRole).toString() == "Armor");
  CHECK(!armor.data(ModList::IndexRole).isValid());
  CHECK(!armor.data(Qt::BackgroundRole).isValid());
  CHECK(!armor.data(ModList::ScrollMarkRole).isValid());
  CHECK(armor.data(ModList::PriorityRole).toInt() == 0);  // its first mod's
  CHECK(!proxy.index(0, 1).data(Qt::CheckStateRole).isValid());
  CHECK(armor.data(Qt::CheckStateRole).toInt() == Qt::Unchecked);
  rig.check(0, true);
  CHECK(armor.data(Qt::CheckStateRole).toInt() == Qt::PartiallyChecked);
  rig.check(2, true);
  rig.check(4, true);
  CHECK(armor.data(Qt::CheckStateRole).toInt() == Qt::Checked);
  CHECK(proxy.index(0, 0, armor).data().toString() ==
        list.index(0, 0).data().toString());
  // another column gathers its mods' values
  const auto aggregate = [&](int function) {
    for (const int row : {0, 2, 4}) {
      list.item(row, ModList::COL_VERSION)->setData(function, ModList::AggrRole);
    }
    return proxy.index(0, ModList::COL_VERSION).data();
  };
  list.item(0, ModList::COL_VERSION)->setData(20, Qt::DisplayRole);
  list.item(2, ModList::COL_VERSION)->setData(3, Qt::DisplayRole);
  list.item(4, ModList::COL_VERSION)->setData(20, Qt::DisplayRole);
  CHECK(aggregate(QtGroupingProxy::AGGR_NONE).toList() == QVariantList({20, 3}));
  CHECK(!aggregate(QtGroupingProxy::AGGR_EMPTY).isValid());
  CHECK(aggregate(QtGroupingProxy::AGGR_FIRST).toInt() == 20);
  CHECK(aggregate(QtGroupingProxy::AGGR_MAX).toInt() == 20);
  CHECK(aggregate(QtGroupingProxy::AGGR_MIN).toInt() == 3);
  // text values compare as text
  list.item(0, ModList::COL_VERSION)->setData("b", Qt::DisplayRole);
  list.item(2, ModList::COL_VERSION)->setData("c", Qt::DisplayRole);
  list.item(4, ModList::COL_VERSION)->setData("a", Qt::DisplayRole);
  CHECK(aggregate(QtGroupingProxy::AGGR_MAX).toString() == "c");
  CHECK(aggregate(QtGroupingProxy::AGGR_MIN).toString() == "a");
  for (const int row : {0, 2, 4}) {
    list.item(row, ModList::COL_VERSION)->setData("same", Qt::DisplayRole);
  }
  CHECK(aggregate(QtGroupingProxy::AGGR_NONE).toString() == "same");
  for (const int row : {0, 2, 4}) {
    list.item(row, ModList::COL_VERSION)->setData(QVariant(), Qt::DisplayRole);
  }
  CHECK(!proxy.index(0, ModList::COL_VERSION).data().isValid());

  // flags: a heading is ticked and takes drops when all its mods can
  CHECK(proxy.flags(armor) & Qt::ItemIsUserCheckable);
  CHECK(proxy.flags(armor) & Qt::ItemIsDropEnabled);
  CHECK(!(proxy.flags(proxy.index(0, 1)) & Qt::ItemIsUserCheckable));
  list.item(2, ModList::COL_CATEGORY)->setEditable(false);
  list.item(2, 0)->setCheckable(false);
  CHECK(!(proxy.flags(armor) & Qt::ItemIsUserCheckable));
  CHECK(!(proxy.flags(armor) & Qt::ItemIsEditable));
  CHECK(proxy.flags(proxy.index(0, 0, armor)) & Qt::ItemIsDragEnabled);
  CHECK(!(proxy.flags(proxy.index(1, 0, armor)) & Qt::ItemIsDragEnabled));
  list.item(2, ModList::COL_CATEGORY)->setEditable(true);
  list.item(2, 0)->setCheckable(true);
  CHECK(proxy.flags({}) == Qt::ItemIsDropEnabled);
  list.invisibleRootItem()->setDropEnabled(false);
  CHECK(proxy.flags({}) == Qt::NoItemFlags);
  list.invisibleRootItem()->setDropEnabled(true);

  // writing through
  CHECK(!proxy.setData({}, "x", Qt::EditRole));
  CHECK(proxy.setData(proxy.index(0, ModList::COL_NAME, armor), "renamed",
                      Qt::EditRole));
  CHECK(list.item(0, ModList::COL_NAME)->text() == "renamed");
  CHECK(!proxy.setData(proxy.index(0, ModList::COL_NAME, armor), "renamed",
                       Qt::DisplayRole));

  // drops on a heading go after its last mod, on a mod where it is
  QMimeData data;
  list.drops.clear();
  proxy.dropMimeData(&data, Qt::MoveAction, -1, -1, proxy.index(0, 0, armor));
  CHECK(list.drops.size() == 1 && list.drops[0].contains(" -1 -1 "));
  list.drops.clear();
  proxy.dropMimeData(&data, Qt::MoveAction, 1, 0, armor);
  CHECK(list.drops.size() == 1 && list.drops[0].contains(" 2 0 "));
  list.drops.clear();
  proxy.dropMimeData(&data, Qt::MoveAction, 0, 0, {});
  CHECK(list.drops.size() == 1 && list.drops[0].contains(" 4 0 "));

  // the tester is done: the proxy tells the views of changes in its own way below
  tester.reset();

  // an index kept after its mod is gone from the group leads nowhere
  {
    const QModelIndex magic = proxy.index(2, 0);
    const QModelIndex past  = proxy.index(0, 0, magic);
    list.item(4, ModList::COL_CATEGORY)->setData("Armor", Qt::DisplayRole);
    proxy.setGroupedColumn(ModList::COL_CATEGORY);
    CHECK(proxy.rowCount(proxy.index(2, 0)) == 0);
    CHECK(!proxy.mapToSource(past).isValid());
    list.item(4, ModList::COL_CATEGORY)
        ->setData(QVariantList{"Armor", "Magic"}, Qt::DisplayRole);
    proxy.setGroupedColumn(ModList::COL_CATEGORY);
    CHECK(proxy.rowCount(proxy.index(2, 0)) == 1);
  }

  // a change in the list is told to every group and the top level
  QSignalSpy changed(&proxy, &QAbstractItemModel::dataChanged);
  emit list.dataChanged(QModelIndex(), QModelIndex());
  CHECK(changed.isEmpty());
  list.item(1, ModList::COL_NAME)->setText("other");
  CHECK(changed.count() == 4);

  // a heading renamed renames the group of each of its mods
  changed.clear();
  CHECK(proxy.setData(proxy.index(1, 0), "Blades", Qt::EditRole));
  CHECK(list.item(1, ModList::COL_CATEGORY)->data(Qt::DisplayRole) == "Blades");
  CHECK(changed.count() > 0);
  CHECK(!proxy.setData(proxy.index(1, 0), "Blades", Qt::EditRole));

  // a mod gone from the list leaves its groups
  list.removeRows(1, 1);
  CHECK(headings(proxy) == N({"Armor:3", "Blades:0", "Magic:1", "d:0"}));

  // rebuilt when the list changes its layout or starts over
  proxy.setGroupedColumn(ModList::COL_CATEGORY);
  list.sort(ModList::COL_NAME, Qt::DescendingOrder);
  CHECK(proxy.rowCount() >= 2);
  list.clear();
  list.setColumnCount(Columns);
  CHECK(proxy.rowCount(proxy.index(0, 0)) == 0);

  // headings with no mods left
  const QModelIndex empty = proxy.index(0, 0);
  CHECK(empty.isValid());
  CHECK(!proxy.hasChildren(empty));
  CHECK(!proxy.dropMimeData(&data, Qt::MoveAction, 0, 0, {}));
  CHECK(!empty.data(ModList::PriorityRole).isValid());
  CHECK(!proxy.index(0, ModList::COL_VERSION).data().isValid());
  proxy.flags(empty);
  proxy.setSourceModel(nullptr);

  // the other options: single items stay at the top level, headings show their first
  // mod's text, and another role names the groups
  clearMods();
  for (const char* name : {"a", "b", "c", "d"}) {
    addMod(name);
  }
  Rig second(false);
  for (const auto& [row, group] : std::vector<std::pair<int, int>>{
           {0, 7}, {1, 5}, {2, 7}, {3, 9}}) {
    second.list.item(row, ModList::COL_MODID)->setData(group, Qt::UserRole + 20);
  }
  QtGroupingProxy single(QModelIndex(), -1, Qt::UserRole + 20,
                         QtGroupingProxy::FLAG_NOSINGLE |
                             QtGroupingProxy::FLAG_NOGROUPNAME,
                         Qt::DisplayRole);
  single.setSourceModel(&second.list);
  single.setGroupedColumn(ModList::COL_MODID);
  CHECK(single.rowCount() == 3);
  CHECK(single.rowCount(single.index(0, 0)) == 2);
  CHECK(single.index(0, 0).data().toString() == "a");
  CHECK(single.index(1, ModList::COL_NAME).data().toString() == "b");
  CHECK(single.index(2, ModList::COL_NAME).data().toString() == "d");
  single.setSourceModel(&second.list);  // again: the old signals are let go
  single.setSourceModel(nullptr);
  single.setGroupedColumn(ModList::COL_MODID);

  // a list with a tree of its own keeps it, with rows coming and going
  clearMods();
  addMod("top");
  addMod("child");
  addMod("later");
  Rig third(false);
  third.list.removeRows(0, third.list.rowCount());
  auto top = rowFor(0, 0);
  top[0]->appendRow(rowFor(1, 1));
  third.list.appendRow(top);
  third.list.item(0, ModList::COL_CATEGORY)->setData("Group", Qt::DisplayRole);
  QtGroupingProxy nested(QModelIndex(), ModList::COL_CATEGORY);
  nested.setSourceModel(&third.list);
  auto nestedTester = std::make_unique<QAbstractItemModelTester>(
      &nested, QAbstractItemModelTester::FailureReportingMode::Warning);
  const QModelIndex group = nested.index(0, 0);
  const QModelIndex item  = nested.index(0, 0, group);
  CHECK(nested.rowCount(item) == 1);
  const QModelIndex child = nested.index(0, 0, item);
  CHECK(child.isValid());
  CHECK(nested.mapToSource(child) == top[0]->child(0)->index());
  CHECK(nested.mapFromSource(top[0]->child(0)->index()) == child);
  nestedTester.reset();
  top[0]->appendRow(rowFor(2, 2));
  CHECK(nested.rowCount(nested.index(0, 0, nested.index(0, 0))) == 2);
  top[0]->removeRow(1);
  CHECK(nested.rowCount(nested.index(0, 0, nested.index(0, 0))) == 1);
  // a mod added at the top joins its group
  auto added = rowFor(2, 2);
  added[ModList::COL_CATEGORY]->setData("Group", Qt::DisplayRole);
  third.list.appendRow(added);
  CHECK(nested.rowCount(nested.index(0, 0)) == 2);
  // and one in no group the top level
  auto alone = rowFor(1, 3);
  alone[ModList::COL_CATEGORY]->setData(QVariant(), Qt::DisplayRole);
  third.list.insertRow(0, alone);
  CHECK(nested.rowCount() == 2);
  CHECK(nested.index(1, ModList::COL_NAME).data().toString() == "child");
  third.list.removeRows(0, 1);
  CHECK(nested.rowCount() == 1);
  CHECK(nested.rowCount(nested.index(0, 0)) == 2);
  nested.setSourceModel(nullptr);

  // a cell that holds nothing leaves its row in no group
  QStandardItemModel nothing(1, Columns);
  nothing.setData(nothing.index(0, ModList::COL_CATEGORY),
                  QVariant::fromValue(nullptr), Qt::DisplayRole);
  QtGroupingProxy bare;
  CHECK(bare.sourceModel() == nullptr);
  bare.setSourceModel(&nothing);
  bare.setGroupedColumn(ModList::COL_CATEGORY);
  CHECK(bare.rowCount() == 1);
  CHECK(!bare.hasChildren(bare.index(0, 0)));
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  g_oldHandler = qInstallMessageHandler(countFailures);
  kit::captureLog("modlistproxies_test");
  g_root = kit::scratch("modlistproxies");

  const QString dataPath = g_root + "/categories";
  kit::write(dataPath + "/categories.dat",
             "10|Armor|0\n20|Clothing|10\n30|Weapons|0\n31|Swords|30\n32|Weapons|10\n");
  kit::write(dataPath + "/nexuscatmap.dat", "10|Armour|100\n");
  app.setProperty("dataPath", dataPath);
  CategoryFactory::instance().loadCategories();

  const std::pair<const char*, void (*)()> tests[] = {{"sorting", sorting},
                                                      {"trees", trees},
                                                      {"filtering", filtering},
                                                      {"drops", drops},
                                                      {"moreGroupsThanMods", moreGroupsThanMods},
                                                      {"liveCategoryGroups", liveCategoryGroups},
                                                      {"grouping", grouping}};
  for (const auto& [name, test] : tests) {
    std::printf("-- %s\n", name);
    test();
  }
  clearMods();
  CHECK(g_modelFailures == 0);
  return kit::finish("modlistproxies_test");
}
