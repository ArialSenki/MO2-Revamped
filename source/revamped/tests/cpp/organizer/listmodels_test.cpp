// MO2 Revamped: tests for three of the lists' models (not shipped):
// modlistbypriorityproxy.cpp (the mod list as a tree of separators, both ways up, and where
// a drop lands), pluginlistsortproxy.cpp (the plugin list's sorting, search and drops) and
// modinfodialogconflictsmodels.cpp (the conflict lists of a mod's window). The mods are
// ModInfo objects made here (test_modinfo.h), the real ModListDropInfo reads the drags;
// the core, the profile, the plugin list and the rest are stand-ins (listmodels_fakes.h,
// force-included by coverage.ps1).
// A window is shown for the drop message, so the test runs on the private desktop.
// Build and run: coverage.ps1 -Only organizer -OnlyTests listmodels_test
#include "modinfodialogconflictsmodels.h"
#include "modlistbypriorityproxy.h"
#include "pluginlistsortproxy.h"

#include "modlistdropinfo.h"
#include "modrules.h"
#include "test_modinfo.h"
#include "testkit.h"
#include "testlog.h"

#include <filterwidget.h>

#include <QAbstractProxyModel>
#include <QApplication>
#include <QCollator>
#include <QDir>
#include <QLineEdit>
#include <QMainWindow>
#include <QPersistentModelIndex>
#include <QSignalSpy>
#include <QTest>
#include <QTreeView>
#include <QUrl>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- what the sources ask of the rest of the program

namespace
{
QString g_root;
}

ModListDropInfo::ModListDropInfo(const QMimeData* mimeData, OrganizerCore&)
    : ModListDropInfo(mimeData,
                      Environment{[] {
                                    return QStringList{"zip", "7z"};
                                  },
                                  [] {
                                    return g_root + "/mods";
                                  },
                                  [] {
                                    return g_root + "/overwrite";
                                  },
                                  [] {
                                    return QString("Overwrite");
                                  }})
{}

// the questions the conflict lists ask about a file (modinfodialog.cpp)
namespace
{
QStringList g_asked;
bool ask(const char* what, bool archive, const QString& file)
{
  g_asked << QString("%1 %2 %3").arg(what).arg(archive).arg(file);
  return !archive;
}
}  // namespace

bool canHideFile(bool a, const QString& f)
{
  return ask("hide", a, f);
}
bool canUnhideFile(bool a, const QString& f)
{
  return ask("unhide", a, f);
}
bool canRunFile(bool a, const QString& f)
{
  return ask("run", a, f);
}
bool canOpenFile(bool a, const QString& f)
{
  return ask("open", a, f);
}
bool canExploreFile(bool a, const QString& f)
{
  return ask("explore", a, f);
}
bool canPreviewFile(const PluginContainer&, bool a, const QString& f)
{
  return ask("preview", a, f);
}

namespace
{

// ---------------------------------------------------------------- the mod list

// the flat list the proxy is put on, which notes the drops it is asked about
class SourceList : public QStandardItemModel
{
public:
  using QStandardItemModel::QStandardItemModel;

  mutable QStringList asked;
  QStringList drops;

  // as ModList: the same columns whatever the parent
  int columnCount(const QModelIndex& = {}) const override
  {
    return QStandardItemModel::columnCount();
  }

  bool canDropMimeData(const QMimeData*, Qt::DropAction, int row, int,
                       const QModelIndex& parent) const override
  {
    asked << QString("%1 %2").arg(row).arg(
        parent.isValid() ? parent.data().toString() : "-");
    return true;
  }

  bool dropMimeData(const QMimeData*, Qt::DropAction, int row, int column,
                    const QModelIndex& parent) override
  {
    drops << QString("%1 %2 %3").arg(row).arg(column).arg(parent.isValid());
    return true;
  }

  using QStandardItemModel::layoutAboutToBeChanged;
  using QStandardItemModel::layoutChanged;
};

enum
{
  A,
  S1,
  B,
  C,
  S2,
  S3,
  Bk,
  Ov,
  ModCount
};

struct ModRig
{
  OrganizerCore core;
  Profile profile;
  SourceList list;
  ModListByPriorityProxy proxy{&profile, core};

  ModRig()
  {
    ModInfo::forgetMods({});
    TestMod::collection().clear();
    const QStringList names{"A", "S1", "B", "C", "S2", "S3", "Bk", "Overwrite"};
    for (int i = 0; i < names.size(); ++i) {
      auto mod = TestMod::add(names[i]);
      if (names[i].startsWith('S')) {
        mod->m_separator = true;
        mod->m_regular   = false;
      }
      mod->m_backup           = i == Bk;
      mod->m_overwrite        = i == Ov;
      profile.byPriority[i]   = i;
      auto* name              = new QStandardItem(names[i]);
      auto* other             = new QStandardItem(QString("%1 info").arg(names[i]));
      list.appendRow({name, other});
    }
    proxy.setSourceModel(&list);
  }

  // the names of a level of the tree
  QStringList names(const QModelIndex& parent = {}) const
  {
    QStringList result;
    for (int row = 0; row < proxy.rowCount(parent); ++row) {
      result << proxy.index(row, 0, parent).data().toString();
    }
    return result;
  }

  QModelIndex find(const QString& name, const QModelIndex& parent = {}) const
  {
    for (int row = 0; row < proxy.rowCount(parent); ++row) {
      const QModelIndex index = proxy.index(row, 0, parent);
      if (index.data() == name) {
        return index;
      }
      if (const QModelIndex child = find(name, index); child.isValid()) {
        return child;
      }
    }
    return {};
  }
};

std::unique_ptr<QMimeData> modDrag(std::initializer_list<int> rows)
{
  auto data = std::make_unique<QMimeData>();
  QByteArray encoded;
  QDataStream stream(&encoded, QIODevice::WriteOnly);
  for (int row : rows) {
    stream << row << 0 << QMap<int, QVariant>();
  }
  data->setData("application/x-qabstractitemmodeldatalist", encoded);
  data->setText(ModListDropInfo::ModText);
  return data;
}

void testTree()
{
  ModRig rig;
  auto& p = rig.proxy;
  CHECK(rig.names() == QStringList{"Bk", "A", "S1", "S2", "S3", "Overwrite"});
  const QModelIndex s1 = rig.find("S1");
  CHECK(rig.names(s1) == QStringList{"B", "C"});
  CHECK(p.hasChildren(QModelIndex()));
  CHECK(p.hasChildren(s1));
  CHECK(!p.hasChildren(rig.find("S2")));
  CHECK(!p.hasChildren(rig.find("A")));
  CHECK(p.rowCount(rig.find("A")) == 0);
  CHECK(p.columnCount(QModelIndex()) == 2);
  CHECK(p.columnCount(s1) == 2);

  const QModelIndex c = rig.find("C");
  CHECK(p.parent(c) == s1);
  CHECK(!p.parent(s1).isValid());
  CHECK(!p.parent(QModelIndex()).isValid());
  CHECK(p.mapToSource(c).row() == C);
  CHECK(!p.mapToSource(QModelIndex()).isValid());
  CHECK(p.mapFromSource(rig.list.index(C, 1)) == c.siblingAtColumn(1));
  CHECK(!p.mapFromSource(QModelIndex()).isValid());
  CHECK(!p.index(20, 0).isValid());
  CHECK(!p.index(0, 5).isValid());

  // the other way up: a separator holds what comes after it from the top
  p.setSortOrder(Qt::DescendingOrder);
  CHECK(rig.names() == QStringList{"Overwrite", "S3", "S2", "S1", "Bk"});
  CHECK(rig.names(rig.find("S3")).isEmpty());
  CHECK(rig.names(rig.find("S2")) == QStringList{"C", "B"});
  CHECK(rig.names(rig.find("S1")) == QStringList{"A"});
  p.setSortOrder(Qt::AscendingOrder);

  // priorities change: a persistent index follows its mod to its new place
  const QPersistentModelIndex a = rig.find("A");
  const QPersistentModelIndex b = rig.find("B");
  CHECK(b.parent().data() == "S1");
  rig.profile.byPriority[A] = B;
  rig.profile.byPriority[B] = A;
  QSignalSpy changed(&p, &QAbstractItemModel::layoutChanged);
  emit rig.list.layoutAboutToBeChanged();
  emit rig.list.layoutChanged();
  CHECK(changed.count() == 1);
  CHECK(rig.names() == QStringList{"Bk", "B", "S1", "S2", "S3", "Overwrite"});
  CHECK(a.data() == "A" && a.parent().data() == "S1");
  CHECK(b.data() == "B" && !b.parent().isValid() && b.row() == 1);
  // the same order again: nothing to rebuild
  p.setSortOrder(Qt::AscendingOrder);
  CHECK(changed.count() == 1);

  // a removed row resets the whole proxy
  QSignalSpy reset(&p, &QAbstractItemModel::modelReset);
  rig.list.removeRow(Ov);
  CHECK(reset.count() == 1);
  rig.list.appendRow({new QStandardItem("Overwrite"), new QStandardItem()});
  rig.list.clear();
  CHECK(reset.count() >= 2);

  // another profile, another source (the old one is left alone)
  Profile other;
  other.byPriority = rig.profile.byPriority;
  p.setProfile(&other);
  SourceList second;
  second.setColumnCount(2);
  for (int i = 0; i < ModCount; ++i) {
    second.appendRow({new QStandardItem(QString::number(i)), new QStandardItem()});
  }
  p.setSourceModel(&second);
  const int resets = reset.count();
  rig.list.clear();
  CHECK(reset.count() == resets);
  CHECK(p.rowCount() == 6);
  p.setSourceModel(nullptr);

  // without a source, a change of order builds nothing
  ModListByPriorityProxy bare(&other, rig.core);
  bare.setSortOrder(Qt::DescendingOrder);
  CHECK(bare.rowCount() == 0);
}

void testDataChanged()
{
  ModRig rig;
  auto& p = rig.proxy;
  QSignalSpy spy(&p, &QAbstractItemModel::dataChanged);
  const auto spans = [&] {
    QStringList result;
    for (const auto& args : spy) {
      const auto from = args[0].value<QModelIndex>();
      const auto to   = args[1].value<QModelIndex>();
      result << QString("%1 %2.%3-%4.%5")
                    .arg(from.parent().isValid() ? from.parent().data().toString() : "-")
                    .arg(from.row())
                    .arg(from.column())
                    .arg(to.row())
                    .arg(to.column());
    }
    spy.clear();
    return result;
  };

  rig.list.item(C, 0)->setText("C!");
  CHECK(spans() == QStringList{"S1 1.0-1.0"});
  // with no second corner, the row to its last column
  emit rig.list.dataChanged(rig.list.index(B, 0), QModelIndex());
  CHECK(spans() == QStringList{"S1 0.0-0.1"});
  // rows of a range lie under different separators: one change for each level
  emit rig.list.dataChanged(rig.list.index(A, 0), rig.list.index(C, 1));
  CHECK(spans() == QStringList{"- 0.0-5.1", "S1 0.0-1.1"});
  emit rig.list.dataChanged(QModelIndex(), QModelIndex());
  CHECK(spy.isEmpty());
}

void testDrops()
{
  ModRig rig;
  auto& p            = rig.proxy;
  const auto can     = [&](const QMimeData* data, int row, const QModelIndex& parent) {
    rig.list.asked.clear();
    return p.canDropMimeData(data, Qt::MoveAction, row, 0, parent);
  };
  const auto dropped = [&](const QMimeData* data, int row, const QModelIndex& parent) {
    rig.list.drops.clear();
    const bool result = p.dropMimeData(data, Qt::MoveAction, row, 0, parent);
    return result ? rig.list.drops.join(";") : QString("refused");
  };
  const auto onto = [&](ModListView::DropPosition position, bool expanded) {
    p.onDropEnter(nullptr, expanded, position);
  };

  kit::write(g_root + "/mods/A/file.txt");
  QMimeData files;
  files.setUrls({QUrl::fromLocalFile(g_root + "/mods/A/file.txt")});
  QMimeData nothing;

  // ascending: Bk A S1(B C) S2 S3 Overwrite
  const QModelIndex s1 = rig.find("S1");
  CHECK(can(&nothing, 0, {}));
  CHECK(can(&files, -1, rig.find("A")));
  // a separator can't go into a separator; onto a mod it can
  CHECK(!can(modDrag({S2}).get(), -1, s1));
  CHECK(can(modDrag({S2}).get(), -1, rig.find("A")));
  // mods can't be put into the separator they are in already
  CHECK(!can(modDrag({A, B}).get(), -1, s1));
  CHECK(can(modDrag({A}).get(), -1, s1));
  // dragged with a separator first, anywhere, the end included
  CHECK(can(modDrag({S3, S2}).get(), 6, {}));
  CHECK(!can(modDrag({A}).get(), 6, {}));
  CHECK(can(modDrag({A}).get(), 5, {}));
  CHECK(can(modDrag({C}).get(), 0, rig.find("S2")));

  CHECK(dropped(&files, -1, s1) == QString("%1 0 0").arg(S1));
  CHECK(dropped(&files, 2, {}) == "-1 0 0");
  const auto mods = modDrag({C});
  CHECK(dropped(mods.get(), 1, {}) == QString("%1 0 0").arg(A));
  // below an open separator: at its start, not after its last mod
  onto(ModListView::BelowItem, true);
  CHECK(dropped(mods.get(), 3, {}) == QString("%1 0 0").arg(B));
  onto(ModListView::BelowItem, false);
  CHECK(dropped(mods.get(), 3, {}) == QString("%1 0 0").arg(S2));
  CHECK(dropped(mods.get(), 6, {}) == QString("%1 0 0").arg(ModCount));
  // inside a separator, before a mod, or past its end: before what follows it
  CHECK(dropped(mods.get(), 1, s1) == QString("%1 0 0").arg(C));
  CHECK(dropped(mods.get(), 2, s1) == QString("%1 0 0").arg(S2));
  // onto a separator: at its end
  CHECK(dropped(mods.get(), -1, s1) == QString("%1 0 0").arg(S2));
  CHECK(dropped(mods.get(), -1, {}) == "-1 0 0");

  // descending: Overwrite S3 S2(C B) S1(A) Bk
  p.setSortOrder(Qt::DescendingOrder);
  const QModelIndex d2 = rig.find("S2");
  const QModelIndex d1 = rig.find("S1");
  CHECK(!can(mods.get(), 0, {}));  // nothing goes above Overwrite
  CHECK(rig.list.asked.isEmpty());
  CHECK(can(mods.get(), 1, {}));
  CHECK(can(modDrag({A, S1}).get(), 2, {}));
  CHECK(dropped(mods.get(), 0, {}) == "refused");
  CHECK(dropped(mods.get(), 1, {}) == QString("%1 0 0").arg(Ov));
  // below a separator with mods: after its last one when it is closed, or above the
  // next item
  onto(ModListView::OnItem, false);
  CHECK(dropped(mods.get(), 3, {}) == QString("%1 0 0").arg(B));
  onto(ModListView::BelowItem, true);
  CHECK(dropped(mods.get(), 3, {}) == QString("%1 0 0").arg(S2));
  onto(ModListView::AboveItem, true);
  CHECK(dropped(mods.get(), 3, {}) == QString("%1 0 0").arg(B));
  // above the first mod of a separator: the separator
  CHECK(dropped(mods.get(), 0, d2) == QString("%1 0 0").arg(S2));
  onto(ModListView::BelowItem, true);
  CHECK(dropped(mods.get(), 1, d2) == QString("%1 0 0").arg(C));
  CHECK(dropped(mods.get(), 3, d2) == QString("%1 0 0").arg(S1));
  CHECK(dropped(mods.get(), 2, d1) == QString("%1 0 0").arg(Bk));
  // onto a separator: its last mod, or itself when it is empty
  CHECK(dropped(mods.get(), -1, d2) == QString("%1 0 0").arg(B));
  CHECK(dropped(mods.get(), -1, rig.find("S3")) == QString("%1 0 0").arg(S3));

  // a separator can be dropped at the end too: below the lowest priority, above
  // the backups shown there
  const int end = rig.proxy.rowCount();
  CHECK(can(modDrag({S3}).get(), end, {}));
  CHECK(can(modDrag({S2, B, C}).get(), end, {}));
  CHECK(!can(mods.get(), end, {}));              // a mod stays refused there
  CHECK(dropped(modDrag({S3}).get(), end, {}) == QString("%1 0 0").arg(A));
  CHECK(dropped(modDrag({S3}).get(), end - 1, {}) != "refused");
}

// where dragged separators end up: the drop as the proxy hands it on, then the
// priorities as ModList and the profile apply it (modrules.cpp)
void testDropAtEnd()
{
  // priorities from the top of the list down, in descending priority, the backup
  // and Overwrite (whose priorities don't move) left out
  const auto after = [](std::initializer_list<int> dragged, int row) {
    ModRig rig;
    rig.proxy.setSortOrder(Qt::DescendingOrder);
    rig.proxy.onDropEnter(nullptr, false, ModListView::BelowItem);
    rig.list.drops.clear();
    const auto data = modDrag(dragged);
    if (!rig.proxy.canDropMimeData(data.get(), Qt::MoveAction, row, 0, {}) ||
        !rig.proxy.dropMimeData(data.get(), Qt::MoveAction, row, 0, {})) {
      return QString("refused");
    }
    const int target = rig.list.drops.value(0).section(' ', 0, 0).toInt();
    std::map<int, unsigned int> byPriority = rig.profile.byPriority;
    const auto priorityOf = [&](int mod) {
      for (const auto& [priority, index] : byPriority) {
        if (static_cast<int>(index) == mod) {
          return priority;
        }
      }
      return -1;
    };
    ModRules::moveGroup(
        std::vector<int>(dragged), priorityOf(target), priorityOf,
        [&](int mod, int& priority) {
          const auto changes = ModRules::planMove(byPriority, priorityOf(mod),
                                                  priority, 6, mod);
          std::map<int, int> next;
          for (const auto& [p, index] : byPriority) {
            next[static_cast<int>(index)] = p;
          }
          for (const auto& change : changes) {
            next[change.index] = change.priority;
          }
          byPriority.clear();
          for (const auto& [index, p] : next) {
            byPriority[p] = index;
          }
          return !changes.empty();
        },
        [](int, int, int) {});
    QStringList names;
    for (auto it = byPriority.rbegin(); it != byPriority.rend(); ++it) {
      if (it->second != Bk && it->second != Ov) {
        names << rig.list.item(it->second, 0)->text();
      }
    }
    return names.join(",");
  };
  // as it starts, from the top: S3 S2 C B S1 A; the root rows are
  // Overwrite S3 S2 S1 Bk
  CHECK(after({S3}, 5) == "S2,C,B,S1,A,S3");
  CHECK(after({S3}, 4) == "S2,C,B,S1,A,S3");  // above the backup
  CHECK(after({S1}, 5) == "S3,S2,C,B,A,S1");
  // a closed separator is dragged with its mods: they keep their order
  CHECK(after({S2, C, B}, 5) == "S3,S1,A,S2,C,B");
  CHECK(after({S3, S2, C, B}, 5) == "S1,A,S3,S2,C,B");
}

// ---------------------------------------------------------------- the plugin list

void testPluginSort()
{
  PluginList list;
  list.plugins = {{"Skyrim.esm", 0, "00"},
                  {"update.esm", 2, "FE:001"},
                  {"Armor Pack.esp", 1, "02"},
                  {"weapons.esp", 3, "01"}};
  const QList<QStringList> flags = {{"a", "b"}, {}, {"a", "a"}, {"a", "b"}};
  for (int i = 0; i < 4; ++i) {
    QList<QStandardItem*> row;
    for (int column = 0; column <= PluginList::COL_LASTCOLUMN; ++column) {
      auto* item = new QStandardItem(list.plugins[i].name);
      item->setData(QVariantList(flags[i].begin(), flags[i].end()), Qt::UserRole + 1);
      row << item;
    }
    list.appendRow(row);
  }

  PluginListSortProxy proxy;
  proxy.setSourceModel(&list);
  const auto order = [&](int column, Qt::SortOrder o = Qt::AscendingOrder) {
    proxy.sort(column, o);
    QString result;
    for (int row = 0; row < proxy.rowCount(); ++row) {
      result += QString::number(proxy.mapToSource(proxy.index(row, 0)).row());
    }
    return result;
  };
  CHECK(order(PluginList::COL_NAME) == "2013");
  CHECK(order(PluginList::COL_PRIORITY) == "0213");
  CHECK(order(PluginList::COL_MODINDEX) == "0321");
  // by flags: the fewest first, then by name of flag
  CHECK(order(PluginList::COL_FLAGS) == "1203");

  // the search: words that must all be there, alternatives with |, ; or OR
  FilterWidget::setOptions({});
  const auto shown = [&](const QString& filter) {
    proxy.updateFilter(filter);
    proxy.sort(PluginList::COL_PRIORITY);
    QStringList result;
    for (int row = 0; row < proxy.rowCount(); ++row) {
      result << proxy.index(row, 0).data().toString();
    }
    return result.join(",");
  };
  const QString all = "Skyrim.esm,Armor Pack.esp,update.esm,weapons.esp";
  CHECK(shown("") == all);
  CHECK(shown("esm") == "Skyrim.esm,update.esm");
  CHECK(shown("PACK armor") == "Armor Pack.esp");
  CHECK(shown("pack weapons").isEmpty());
  CHECK(shown("pack|weapons") == "Armor Pack.esp,weapons.esp");
  CHECK(shown("pack || weapons ; sky") == "Skyrim.esm,Armor Pack.esp,weapons.esp");
  CHECK(shown("pack OR sky") == "Skyrim.esm,Armor Pack.esp");
  CHECK(shown(" | ; ") == all);
  CHECK(shown("pack| ") == "Armor Pack.esp");
  CHECK(proxy.filterMatchesPlugin("big pack"));
  CHECK(!proxy.filterMatchesPlugin("none"));
  proxy.updateFilter("");
  CHECK(proxy.filterMatchesPlugin("anything"));

  // the same words again change nothing
  proxy.updateFilter("esp");
  QSignalSpy removed(&proxy, &QAbstractItemModel::rowsRemoved);
  proxy.updateFilter("esp");
  CHECK(removed.isEmpty());

  // as a regular expression, with the options the other searches use
  FilterWidget::setOptions({true, false, false, false});
  CHECK(shown("^[sw].*\\.es") == "Skyrim.esm,weapons.esp");
  CHECK(shown("(") == all);  // still being typed
  CHECK(shown("") == all);
  CHECK(proxy.filterMatchesPlugin("x"));
  CHECK(shown("^sky") == "Skyrim.esm");
  CHECK(proxy.filterMatchesPlugin("SKY") && !proxy.filterMatchesPlugin("a sky"));
  FilterWidget::setOptions({true, true, false, false});
  CHECK(shown("^sky").isEmpty());  // the same text, case now matters
  FilterWidget::setOptions({true, true, true, false});
  CHECK(shown("^ Sky # a comment") == "Skyrim.esm");
  FilterWidget::setOptions({});

  // put on a model that isn't the plugin list, a filter shows nothing
  QStandardItemModel other;
  other.appendRow(new QStandardItem("esp"));
  PluginListSortProxy elsewhere;
  elsewhere.setSourceModel(&other);
  CHECK(elsewhere.rowCount() == 1);
  elsewhere.updateFilter("esp");
  CHECK(elsewhere.rowCount() == 0);
  FilterWidget::setOptions({true, false, false, false});
  elsewhere.updateFilter("es");
  CHECK(elsewhere.rowCount() == 0);
  FilterWidget::setOptions({});
}

void testPluginDrops()
{
  PluginList list;
  list.plugins = {{"a.esp", 0, "00"}, {"b.esp", 1, "01"}, {"c.esp", 2, "02"}};
  for (const auto& plugin : list.plugins) {
    QList<QStandardItem*> row;
    for (int column = 0; column <= PluginList::COL_LASTCOLUMN; ++column) {
      row << new QStandardItem(plugin.name);
    }
    list.appendRow(row);
  }
  PluginListSortProxy proxy;
  proxy.setSourceModel(&list);
  QMimeData data;

  // sorted by name, a drop says why it can't be done; with no window of MO2 active too
  proxy.sort(PluginList::COL_NAME);
  models_test::messages.clear();
  CHECK(!proxy.dropMimeData(&data, Qt::MoveAction, 1, 0, {}));
  QMainWindow window;
  auto* tree = new QTreeView(&window);
  tree->setObjectName("espList");
  window.setCentralWidget(tree);
  window.show();
  window.activateWindow();
  CHECK(QTest::qWaitFor([&] {
    return QApplication::activeWindow() == &window;
  }));
  CHECK(!proxy.dropMimeData(&data, Qt::MoveAction, 1, 0, {}));
  const QString why = "Drag&Drop is only supported when sorting by priority or mod index";
  CHECK(models_test::messages == QStringList{why + " [0 1]", why + " [1 1]"});
  CHECK(list.drops.isEmpty());

  // onto an item
  proxy.sort(PluginList::COL_PRIORITY, Qt::AscendingOrder);
  CHECK(proxy.dropMimeData(&data, Qt::MoveAction, -1, -1, proxy.index(2, 0)));
  // between rows, going up and going down
  CHECK(proxy.dropMimeData(&data, Qt::MoveAction, 1, 0, {}));
  proxy.sort(PluginList::COL_MODINDEX, Qt::DescendingOrder);
  proxy.sort(PluginList::COL_PRIORITY, Qt::DescendingOrder);
  CHECK(proxy.dropMimeData(&data, Qt::MoveAction, 1, 0, {}));
  CHECK(proxy.dropMimeData(&data, Qt::MoveAction, 0, 0, {}));
  CHECK(list.drops == QStringList{"-1 -1 2", "1 0 -1", "2 0 -1", "-1 -1 -1"});
}

// ---------------------------------------------------------------- the conflict lists

ConflictItem item(const QString& before, const QString& name, const QString& after,
                  bool archive = false)
{
  return ConflictItem(before, name, after, 7, "c:/mods/x" + name, true, "alt", archive);
}

void testConflictItem()
{
  const ConflictItem i = item("old", "/a.dll", "new");
  CHECK(i.before() == "old");
  CHECK(i.relativeName() == "/a.dll");
  CHECK(i.after() == "new");
  CHECK(i.fileName() == "c:/mods/x/a.dll");
  CHECK(i.altOrigin() == "alt");
  CHECK(i.hasAlts());
  CHECK(!i.isArchive());
  CHECK(i.fileIndex() == 7);
  g_asked.clear();
  auto& container = *reinterpret_cast<PluginContainer*>(&g_root);
  CHECK(i.canHide() && i.canUnhide() && i.canRun() && i.canOpen() &&
        i.canExplore() && i.canPreview(container));
  const QString f = " 0 c:/mods/x/a.dll";
  CHECK(g_asked == QStringList{"hide" + f, "unhide" + f, "run" + f, "open" + f,
                               "explore" + f, "preview" + f});
  CHECK(!item("", "b", "", true).canHide());
}

// the selected files stay selected, the same ones, through the filter's proxy as in
// the dialog (Hide and Unhide act on the selection)
void testConflictSelection()
{
  QTreeView tree;
  tree.setSelectionMode(QAbstractItemView::ExtendedSelection);
  OverwriteConflictListModel model(&tree);
  for (int i = 0; i < 40; ++i) {
    // two columns whose orders differ, with files sharing a mod
    model.add(item(QString("m%1").arg((i * 7) % 5),
                   QString("/f%1.dds").arg((i * 13) % 40), ""));
  }
  model.finished();
  QLineEdit edit;
  MOBase::FilterWidget filter;
  filter.setEdit(&edit);
  filter.setList(&tree);
  filter.setUseSourceSort(true);
  auto* proxy = dynamic_cast<QAbstractProxyModel*>(tree.model());
  CHECK(proxy != nullptr);
  const auto selected = [&] {
    QStringList files;
    for (const QModelIndex& row : tree.selectionModel()->selectedRows()) {
      const auto* it =
          model.getItem(static_cast<std::size_t>(proxy->mapToSource(row).row()));
      files << it->relativeName() + " " + it->before();
    }
    files.sort();
    return files;
  };
  for (int row : {0, 1, 2, 9, 17, 39}) {
    tree.selectionModel()->select(proxy->index(row, 0),
                                  QItemSelectionModel::Select |
                                      QItemSelectionModel::Rows);
  }
  const QStringList before = selected();
  CHECK(before.size() == 6);
  for (const auto& [column, order] :
       {std::pair{0, Qt::AscendingOrder}, std::pair{0, Qt::DescendingOrder},
        std::pair{1, Qt::AscendingOrder}, std::pair{1, Qt::DescendingOrder}}) {
    proxy->sort(column, order);
    CHECK(selected() == before);
    // and the rows are shown in the order asked for, descending included
    QStringList shownRows;
    for (int row = 0; row < proxy->rowCount(); ++row) {
      shownRows << proxy->index(row, column).data().toString();
    }
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    CHECK(shownRows.size() == 40);
    CHECK(std::is_sorted(shownRows.begin(), shownRows.end(),
                         [&](const QString& a, const QString& b) {
                           return order == Qt::AscendingOrder
                                      ? collator.compare(a, b) < 0
                                      : collator.compare(a, b) > 0;
                         }));
  }
}

void testConflictModels()
{
  QTreeView tree;
  OverwriteConflictListModel model(&tree);
  CHECK(tree.model() == &model);
  CHECK(model.columnCount() == 2);
  CHECK(model.headerData(0, Qt::Horizontal, Qt::DisplayRole) == "File");
  CHECK(model.headerData(1, Qt::Horizontal, Qt::DisplayRole) == "Overwritten mods");
  CHECK(!model.headerData(2, Qt::Horizontal, Qt::DisplayRole).isValid());
  CHECK(!model.headerData(-1, Qt::Horizontal, Qt::DisplayRole).isValid());
  CHECK(!model.headerData(0, Qt::Horizontal, Qt::ToolTipRole).isValid());

  model.sort(0);  // nothing to sort yet
  model.reserve(3);
  model.add(item("m2", "/DLLs/file10.log", ""));
  model.add(item("m1", "/DLLs/file2.log", "", true));
  model.add(item("m3", "/b.txt", ""));
  model.finished();
  CHECK(model.rowCount() == 3);
  CHECK(model.rowCount(model.index(0, 0)) == 0);
  CHECK(!model.parent(model.index(0, 0)).isValid());
  const auto column = [&](int c) {
    QStringList result;
    for (int row = 0; row < model.rowCount(); ++row) {
      result << model.data(model.index(row, c), Qt::DisplayRole).toString();
    }
    return result.join(",");
  };
  // filled again, it keeps the order chosen: numbers by their value; a leading
  // separator isn't shown
  CHECK(column(0) == "b.txt,DLLs\\file2.log,DLLs\\file10.log");
  CHECK(column(1) == "m3,m1,m2");
  model.sort(1, Qt::DescendingOrder);
  CHECK(column(1) == "m3,m2,m1");
  CHECK(model.getItem(2) != nullptr && model.getItem(2)->before() == "m1");
  CHECK(model.getItem(3) == nullptr);

  // files in archives are in italics
  const QVariant font = model.data(model.index(2, 0), Qt::FontRole);
  CHECK(font.value<QFont>().italic());
  CHECK(!model.data(model.index(0, 0), Qt::FontRole).isValid());
  CHECK(!model.data(QModelIndex(), Qt::DisplayRole).isValid());
  CHECK(!model.data(model.index(9, 0), Qt::DisplayRole).isValid());
  CHECK(!model.data(model.index(0, -1), Qt::DisplayRole).isValid());
  CHECK(!model.data(model.index(0, 9), Qt::DisplayRole).isValid());
  CHECK(!model.data(model.index(0, 0), Qt::ToolTipRole).isValid());

  // with no column to sort by (or none of that number) the order stays, and so do the
  // persistent indexes
  const QPersistentModelIndex kept = model.index(1, 1);
  model.sort(-1);
  CHECK(kept.isValid() && kept.row() == 1 && kept.data() == "m2");
  model.sort(5);
  CHECK(kept.isValid() && kept.row() == 1);
  // sorting moves the items: the persistent indexes follow theirs
  model.sort(1, Qt::AscendingOrder);
  CHECK(kept.isValid() && kept.row() == 1 && kept.column() == 1 && kept.data() == "m2");
  model.sort(1, Qt::DescendingOrder);
  CHECK(kept.isValid() && kept.data() == "m2");

  model.clear();
  CHECK(model.rowCount() == 0);
  model.finished();
  CHECK(model.rowCount() == 0);

  OverwrittenConflictListModel overwritten(&tree);
  CHECK(overwritten.columnCount() == 2);
  CHECK(overwritten.headerData(1, Qt::Horizontal, Qt::DisplayRole) == "Providing mod");
  NoConflictListModel none(&tree);
  CHECK(none.columnCount() == 1);
  AdvancedConflictListModel advanced(&tree);
  CHECK(advanced.columnCount() == 3);
  CHECK(advanced.headerData(0, Qt::Horizontal, Qt::DisplayRole) == "Overwrites");
  advanced.add(item("b", "f", "a"));
  advanced.finished();
  CHECK(advanced.data(advanced.index(0, 0), Qt::DisplayRole) == "b");
  CHECK(advanced.data(advanced.index(0, 2), Qt::DisplayRole) == "a");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("listmodels_test");
  g_root = kit::scratch("listmodels");
  QDir().mkpath(g_root + "/mods");
  QDir().mkpath(g_root + "/overwrite");

  testTree();
  testDataChanged();
  testDrops();
  testDropAtEnd();
  testPluginSort();
  testPluginDrops();
  testConflictItem();
  testConflictModels();
  testConflictSelection();

  TestMod::collection().clear();
  QDir(g_root).removeRecursively();
  return kit::finish("listmodels_test");
}
