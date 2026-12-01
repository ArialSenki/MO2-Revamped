// MO2 Revamped: tests for four small organizer files (not shipped): the API user account
// and its limits (apiuseraccount.cpp), the helpers that walk and map model indexes through
// proxies (modelutils.cpp), the cookie jar kept in a file (persistentcookiejar.cpp) and
// the table the Nexus categories are dragged onto (categoriestable.cpp). Real models and
// views; the drops are real QDropEvents. Build and run: run.ps1 in this folder.
#include "../drag_seam.h"
#include "testkit.h"
#include "testlog.h"

#include "apiuseraccount.h"
#include "categoriestable.h"
#include "modelutils.h"
#include "persistentcookiejar.h"

#include <QApplication>
#include <QDropEvent>
#include <QLabel>
#include <QTimer>
#include <QListWidget>
#include <QMimeData>
#include <QNetworkCookie>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QTreeView>
#include <QUrl>

namespace
{
void account()
{
  CHECK(localizedUserAccountType(APIUserAccountTypes::Regular) == "Regular");
  CHECK(localizedUserAccountType(APIUserAccountTypes::Premium) == "Premium");
  CHECK(localizedUserAccountType(APIUserAccountTypes::None) == "None");
  CHECK(localizedUserAccountType(static_cast<APIUserAccountTypes>(99)) == "None");

  APIUserAccount a;
  CHECK(!a.isValid());
  CHECK(a.type() == APIUserAccountTypes::None);
  CHECK(!a.isOAuth());
  CHECK(!a.exhausted());   // not signed in: nothing to be out of
  APILimits limits;
  limits.maxDailyRequests       = 2500;
  limits.remainingDailyRequests = 150;
  limits.maxHourlyRequests      = 100;
  limits.remainingHourlyRequests = 20;
  a.apiKey("key").id("42").name("modder").type(APIUserAccountTypes::Premium).limits(limits);
  CHECK(a.isValid());
  CHECK(a.apiKey() == "key");
  CHECK(a.id() == "42");
  CHECK(a.name() == "modder");
  CHECK(a.type() == APIUserAccountTypes::Premium);
  CHECK(a.limits().maxDailyRequests == 2500);
  CHECK(a.remainingRequests() == 150);   // the larger of the two
  CHECK(a.shouldThrottle());
  CHECK(!a.exhausted());

  limits.remainingDailyRequests = 5000;
  a.limits(limits);
  CHECK(!a.shouldThrottle());
  limits.remainingDailyRequests  = 0;
  limits.remainingHourlyRequests = 0;
  a.limits(limits);
  CHECK(a.exhausted());

  // signed in with the website rather than a key
  APIUserAccount oauth;
  oauth.oauth(true);
  CHECK(oauth.isValid());
  CHECK(oauth.isOAuth());
  CHECK(oauth.apiKey().isEmpty());
  CHECK(oauth.exhausted());   // limits all zero
}

QStandardItem* row(QStandardItem* parent, const QString& text)
{
  auto* item = new QStandardItem(text);
  parent->appendRow(item);
  return item;
}

void models()
{
  QStandardItemModel model;
  auto* root = model.invisibleRootItem();
  auto* a    = row(root, "a");
  row(a, "a1");
  auto* a2 = row(a, "a2");
  row(a2, "a2x");
  row(root, "b");
  auto* c = row(root, "c");
  row(c, "c1");

  const auto flat = MOShared::flatIndex(&model);
  CHECK(flat.size() == 7);
  QStringList names;
  for (const auto& i : flat) {
    names << i.data().toString();
  }
  CHECK(names == QStringList({"a", "a1", "a2", "a2x", "b", "c", "c1"}));
  CHECK(MOShared::flatIndex(&model, 0, a->index()).size() == 3);

  // what a tree shows depends on what is expanded
  QTreeView view;
  view.setModel(&model);
  CHECK(MOShared::visibleIndex(&view).size() == 3);   // a, b, c
  view.expand(a->index());
  CHECK(MOShared::visibleIndex(&view).size() == 5);
  view.expand(a2->index());
  CHECK(MOShared::visibleIndex(&view).size() == 6);
  view.expandAll();
  CHECK(MOShared::visibleIndex(&view).size() == 7);

  // proxies stacked in front of the model: a filter and a sort
  QSortFilterProxyModel filter;
  filter.setSourceModel(&model);
  filter.setFilterRegularExpression("^(?!b$).*");   // everything except b
  QSortFilterProxyModel sorter;
  sorter.setSourceModel(&filter);
  sorter.sort(0, Qt::DescendingOrder);
  QTreeView proxied;
  proxied.setModel(&sorter);
  proxied.expandAll();

  // a view with no proxy has nothing to convert to
  CHECK(!MOShared::indexModelToView(a->index(), &view).isValid());
  // an index of another model
  QStandardItemModel other;
  other.appendRow(new QStandardItem("o"));
  CHECK(!MOShared::indexModelToView(other.index(0, 0), &proxied).isValid());

  const auto viewIndex = MOShared::indexModelToView(c->index(), &proxied);
  CHECK(viewIndex.isValid());
  CHECK(viewIndex.data().toString() == "c");
  CHECK(viewIndex.row() == 0);   // sorted descending: c, a
  CHECK(MOShared::indexViewToModel(viewIndex, &model) == c->index());
  // b is filtered out: it has no place in the view
  QModelIndex bIndex = model.indexFromItem(model.item(1));
  CHECK(bIndex.data().toString() == "b");
  CHECK(!MOShared::indexModelToView(bIndex, &proxied).isValid());

  // lists
  const auto views = MOShared::indexModelToView(QModelIndexList{a->index(), c->index(), bIndex}, &proxied);
  CHECK(views.size() == 3);
  CHECK(views[0].isValid() && views[1].isValid() && !views[2].isValid());
  const auto models = MOShared::indexViewToModel(
      QModelIndexList{views[0], views[1], views[0], views[2], QModelIndex()}, &model);
  CHECK(models.size() == 2);   // each once, the invalid ones left out
  CHECK(models[0] == a->index() && models[1] == c->index());
  // an index of the model itself passes through, one of another model doesn't
  CHECK(MOShared::indexViewToModel(a->index(), &model) == a->index());
  CHECK(!MOShared::indexViewToModel(other.index(0, 0), &model).isValid());
}

void cookies(const QString& dir)
{
  const QString file = dir + "/cookies.dat";
  QNetworkCookie one("session", "abc");
  one.setDomain("example.com");
  one.setPath("/");
  QNetworkCookie two("theme", "dark");
  two.setDomain("example.com");
  two.setPath("/");
  {
    PersistentCookieJar jar(file);   // nothing to restore: not a problem
    CHECK(jar.setCookiesFromUrl({one, two}, QUrl("https://example.com/")));
    CHECK(jar.cookiesForUrl(QUrl("https://example.com/")).size() == 2);
  }   // saved when it goes
  CHECK(kit::logHas("save "));
  CHECK(QFileInfo::exists(file));
  {
    PersistentCookieJar jar(file);   // restored
    CHECK(jar.cookiesForUrl(QUrl("https://example.com/")).size() == 2);
    jar.clear();
    CHECK(jar.cookiesForUrl(QUrl("https://example.com/")).isEmpty());
  }
  {
    PersistentCookieJar jar(file);   // the cleared jar was saved
    CHECK(jar.cookiesForUrl(QUrl("https://example.com/")).isEmpty());
  }

  // no temporary file to write through
  {
    const QByteArray oldTmp  = qgetenv("TMP");
    const QByteArray oldTemp = qgetenv("TEMP");
    {
      PersistentCookieJar jar(file);
      qputenv("TMP", "Z:\\no\\such\\temp");
      qputenv("TEMP", "Z:\\no\\such\\temp");
    }
    qputenv("TMP", oldTmp);
    qputenv("TEMP", oldTemp);
    CHECK(kit::logHas("couldn't create temporary file"));
  }

  // the old file can't be removed: another program has it open
  {
    HANDLE h = ::CreateFileW(QDir::toNativeSeparators(file).toStdWString().c_str(), GENERIC_READ, 0,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    {
      PersistentCookieJar jar(dir + "/other.dat");   // a different file for restore
      (void)jar;
    }
    ::CloseHandle(h);
  }
  {
    HANDLE h = INVALID_HANDLE_VALUE;
    {
      PersistentCookieJar jar(file);
      h = ::CreateFileW(QDir::toNativeSeparators(file).toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    CHECK(kit::logHas("failed to remove"));
    ::CloseHandle(h);
  }

  // a folder that isn't there: it can't be written
  {
    PersistentCookieJar jar(dir + "/no/such/folder/cookies.dat");
  }
  CHECK(kit::logHas("failed to write"));
}

// the Nexus categories dragged onto the table
struct Table : CategoriesTable
{
  using CategoriesTable::dropEvent;
};

QListWidgetItem* nexusItem(QListWidget& list, const QString& name, const QVariant& id)
{
  auto* item = new QListWidgetItem(name);
  item->setData(Qt::UserRole, id);
  list.addItem(item);
  return item;
}

QVariantList entry(const QString& name, int id)
{
  return {name, id};
}

void drops()
{
  Table table;
  table.setColumnCount(4);
  table.setRowCount(3);
  QListWidget list;
  list.setObjectName("nexusCategoryList");
  list.setSelectionMode(QAbstractItemView::MultiSelection);

  // what counts as the source: the list, a widget in it, nothing else
  CHECK(CategoriesTable::nexusCategoryList(&list) == &list);
  CHECK(CategoriesTable::nexusCategoryList(list.viewport()) == &list);
  QLabel label;
  CHECK(CategoriesTable::nexusCategoryList(&label) == nullptr);
  CHECK(CategoriesTable::nexusCategoryList(nullptr) == nullptr);
  QListWidget stranger;
  stranger.setObjectName("somethingElse");
  CHECK(CategoriesTable::nexusCategoryList(&stranger) == nullptr);
  QObject notAWidget;
  CHECK(CategoriesTable::nexusCategoryList(&notAWidget) == nullptr);

  // a drop that has no source (no drag is going on) is ignored
  {
    QMimeData mime;
    QDropEvent event(QPointF(10, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    event.setAccepted(true);
    table.dropEvent(&event);
    CHECK(!event.isAccepted());
  }

  // a real drop of the list's selection onto a row, and below the last row
  {
    Table target;
    target.setColumnCount(4);
    target.setRowCount(2);
    QListWidget nexus;
    nexus.setObjectName("nexusCategoryList");
    nexusItem(nexus, "Cloaks", 10)->setSelected(true);
    dragseam::DragFrom drag(nexus.viewport());
    QMimeData mime;
    const int y = target.rowViewportPosition(1) + 2;
    for (const Qt::DropActions actions :
         {Qt::DropActions(Qt::CopyAction | Qt::MoveAction), Qt::DropActions(Qt::MoveAction)}) {
      QDropEvent event(QPointF(10, y), actions, &mime, Qt::LeftButton, Qt::NoModifier);
      event.setDropAction(Qt::MoveAction);
      event.ignore();
      target.dropEvent(&event);
      CHECK(event.isAccepted());
      CHECK(event.dropAction() == (actions & Qt::CopyAction ? Qt::CopyAction : Qt::MoveAction));
      CHECK(target.item(1, 3) != nullptr && target.item(1, 3)->text() == "Cloaks");
      CHECK(target.item(0, 3) == nullptr);
    }
    QDropEvent below(QPointF(10, 5000), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    below.accept();
    target.dropEvent(&below);
    CHECK(!below.isAccepted());
  }

  // rows the table doesn't have
  CHECK(!table.assignNexusCategories(&list, -1));
  CHECK(!table.assignNexusCategories(&list, 3));

  // nothing usable selected: no id, a bad id, no name, nothing at all
  CHECK(!table.assignNexusCategories(&list, 0));
  nexusItem(list, "No id", QVariant())->setSelected(true);
  nexusItem(list, "Bad id", -3)->setSelected(true);
  nexusItem(list, "   ", 9)->setSelected(true);
  CHECK(!table.assignNexusCategories(&list, 0));
  CHECK(table.item(0, 3) == nullptr);

  // a good one onto the first row, which has no mapping cell yet; the same id twice counts once
  nexusItem(list, "Armour", 5)->setSelected(true);
  nexusItem(list, "Armour twin", 5)->setSelected(true);
  CHECK(table.assignNexusCategories(&list, 0));
  CHECK(table.item(0, 3) != nullptr);
  CHECK(table.item(0, 3)->text() == "Armour");
  CHECK(table.item(0, 3)->data(Qt::UserRole).toList().size() == 1);

  // moved to another row: it leaves the first, and the damaged entries of the rows it
  // leaves are cleaned out
  auto* second = new QTableWidgetItem();
  second->setData(Qt::UserRole, QVariantList{QVariant::fromValue(entry("Armour", 5)),
                                             QVariant::fromValue(entry("Weapons", 6)),
                                             QVariant::fromValue(entry("Broken", -1)),
                                             QVariant::fromValue(entry(" ", 7)),
                                             QVariant::fromValue(QVariantList{"short"})});
  table.setItem(1, 3, second);
  table.setItem(2, 0, new QTableWidgetItem("another column"));   // the row has no mapping cell
  CHECK(table.assignNexusCategories(&list, 2));
  CHECK(table.item(2, 3)->text() == "Armour");
  CHECK(table.item(0, 3)->text().isEmpty());
  CHECK(table.item(1, 3)->text() == "Weapons");
  CHECK(table.item(1, 3)->data(Qt::UserRole).toList().size() == 1);

  // onto a row that has some: the new one goes after them, once; damaged ones go
  table.item(2, 3)->setData(
      Qt::UserRole, QVariantList{QVariant::fromValue(entry("Other", 8)), QVariant::fromValue(entry("Other twin", 8)),
                                 QVariant::fromValue(entry("Bad", 0)), QVariant::fromValue(QVariantList{"short"}),
                                 QVariant::fromValue(entry("Armour", 5))});
  nexusItem(list, "Cloaks", 10)->setSelected(true);
  table.setSortingEnabled(true);
  CHECK(table.assignNexusCategories(&list, 2));
  CHECK(table.isSortingEnabled());   // as it was
  CHECK(table.item(2, 3)->data(Qt::UserRole).toList().size() == 4);   // the twin stays in the list, the name is shown once
  CHECK(table.item(2, 3)->text() == "Other, Armour, Cloaks");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("small_test");
  const QString dir = kit::scratch("small");

  account();
  models();
  cookies(dir);
  drops();
  return kit::finish("small_test");
}
