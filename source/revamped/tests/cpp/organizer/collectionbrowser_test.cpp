// MO2 Revamped: tests for the collections' gallery (collectionbrowser.cpp, not shipped): the
// queries it sends (games in parts, search, adult content, order, pages), what it shows of the
// answers, choosing a game, opening a collection and its page, the pictures, and every way
// Nexus can fail to answer. Nexus, the settings and the network are stand-ins
// (collectionui_fakes.h) and no web address is opened (the browser is a program that doesn't
// exist). Offscreen (its own clipboard). It waits 15 s for the sign-in notice.
// Build and run: coverage.ps1 -Only organizer -OnlyTests collectionbrowser_test
#include "collectionbrowser.h"

#include "collectionui_answers.h"
#include "downloadtest_net.h"
#include "nexusinterface.h"
#include "settings.h"
#include "testkit.h"
#include "testlog.h"

#include <utility.h>

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QAbstractItemView>
#include <QComboBox>
#include <QImage>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTest>
#include <QTreeWidget>
#include <QWheelEvent>

// the threads envfs.cpp starts call this (main.cpp's, which installs the crash handlers)
void setExceptionHandlers() {}

using namespace colui;

namespace
{
std::vector<QString> g_urls;
std::vector<QByteArray> g_agents;
QByteArray g_picture;

QByteArray png()
{
  QImage image(64, 64, QImage::Format_ARGB32);
  image.fill(Qt::blue);
  QByteArray data;
  QBuffer buffer(&data);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  return data;
}

bool browsed(const QString& part)
{
  for (const auto& line : kit::logLines()) {
    const QString l = QString::fromStdString(line);
    if (l.contains("mo2r-test-no-browser") && l.contains(part)) {
      return true;
    }
  }
  return false;
}

NexusInterface& nexus()
{
  return NexusInterface::instance();
}

// a collection as Nexus lists it
QVariantMap node(const QString& slug, const QString& name,
                 const QString& domain = "skyrimspecialedition", int revision = 2,
                 const QString& image = {})
{
  QVariantMap c;
  c["slug"]             = slug;
  c["name"]             = name;
  c["summary"]          = "About <b>" + name + "</b>";
  c["endorsements"]     = 1234;
  c["totalDownloads"]   = 1;
  c["adultContent"]     = false;
  c["game"]             = QVariantMap{{"domainName", domain}, {"name", "Nexus " + domain}};
  c["category"]         = QVariantMap{{"name", "Visuals"}};
  c["tileImage"]        = QVariantMap{{"thumbnailUrl", image}};
  c["user"]             = QVariantMap{{"name", "Curator"}};
  c["latestPublishedRevision"] = QVariantMap{
      {"revisionNumber", revision},
      {"modCount", 1},
      {"totalSize", "1048576"},
      {"updatedAt", "2026-03-02T10:00:00Z"},
      {"gameVersions", QVariantList{QVariantMap{{"reference", "1.6"}}}}};
  return c;
}

QVariantMap listing(int total, const QVariantList& nodes)
{
  return QVariantMap{{"totalCount", total}, {"nodes", nodes}};
}

QVariant answer(const QVariantMap& data, const QString& error = {})
{
  QVariantMap a{{"data", data}};
  if (!error.isEmpty()) {
    a["errors"] = QVariantList{QVariantMap{{"message", error}}};
  }
  return a;
}

QVariant page(int total, const QVariantList& nodes, const QString& error = {})
{
  return answer({{"collectionsV2", listing(total, nodes)}}, error);
}

void send(int id, const QVariant& result)
{
  emit nexus().nxmApiV2Available({}, result, id);
  pump(20);
}

void fail(int id, const QString& error)
{
  emit nexus().nxmRequestFailed({}, 0, 0, {}, id, 500, error);
  pump(20);
}

std::vector<CollectionBrowser::Game> twoGames()
{
  return {{"skyrimspecialedition", "Skyrim SE"}, {"fallout4", "Fallout 4"}};
}

struct Rig
{
  QPointer<CollectionBrowser> w;
  QStringList opened;

  explicit Rig(std::vector<CollectionBrowser::Game> games = twoGames(),
               const QStringList& domains = {"skyrimspecialedition"},
               bool allGames              = false)
  {
    nexus().requests.clear();
    nexus().refuse        = false;
    nexus().account.valid = true;
    GlobalSettings::values().clear();
    if (allGames) {
      GlobalSettings::setValue("Collections/browserAllGames", true);
    }
    kit::logLines().clear();
    g_urls.clear();
    w = new CollectionBrowser(std::move(games), domains,
                              [this](const QString& url) {
                                opened << url;
                              },
                              nullptr);
    w->show();
    pump(20);
  }

  ~Rig()
  {
    delete w.data();
    pump(20);
  }

  QTreeWidget* list() const { return w->findChild<QTreeWidget*>(); }
  QComboBox* game() const { return combo("Game"); }
  QComboBox* sort() const { return combo("Sort"); }
  QComboBox* combo(const QString& name) const
  {
    for (auto* c : w->findChildren<QComboBox*>()) {
      if (c->accessibleName() == name) {
        return c;
      }
    }
    return nullptr;
  }
  QLineEdit* search() const { return w->findChild<QLineEdit*>(); }
  QCheckBox* adult() const { return w->findChild<QCheckBox*>(); }
  QPushButton* button(const QString& text) const
  {
    for (auto* b : w->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    return nullptr;
  }
  QString details() const
  {
    return w->findChild<QLabel*>("collectionBrowserDetails")->text();
  }
  QString status() const
  {
    return w->findChild<QLabel*>("instanceDetailCaption")->text();
  }

  // the requests: one page of a game's collections, or a part of the overview
  static bool isPage(const NexusInterface::Request& r)
  {
    return r.variables.contains("filter");
  }
  std::vector<NexusInterface::Request> pages() const
  {
    std::vector<NexusInterface::Request> out;
    for (const auto& r : nexus().requests) {
      if (isPage(r)) {
        out.push_back(r);
      }
    }
    return out;
  }
  std::vector<NexusInterface::Request> overviews() const
  {
    std::vector<NexusInterface::Request> out;
    for (const auto& r : nexus().requests) {
      if (!isPage(r)) {
        out.push_back(r);
      }
    }
    return out;
  }
};

QString filterValue(const QJsonObject& filter, const QString& key)
{
  return filter.value(key).toArray().at(0).toObject().value("value").toVariant().toString();
}

// ---- one game: its pages

void testOneGame()
{
  Rig r;
  // the instance's game is chosen at the start: its page, and the games' counts
  CHECK(r.game()->currentData().toString() == "skyrimspecialedition");
  CHECK(r.pages().size() == 1 && r.overviews().size() == 1);
  QJsonObject vars = r.pages()[0].variables;
  CHECK(vars.value("offset").toInt() == 0 && vars.value("count").toInt() == 20);
  QJsonObject filter = vars.value("filter").toObject();
  CHECK(filterValue(filter, "gameDomain") == "skyrimspecialedition");
  CHECK(filterValue(filter, "adultContent") == "false");
  CHECK(!filter.contains("generalSearch"));
  CHECK(vars.value("sort").toArray().at(0).toObject().contains("endorsements"));
  CHECK(r.status() == "Searching…");
  CHECK(!r.button("Load more")->isEnabled());
  CHECK(!r.button("Open the collection")->isEnabled());
  CHECK(!r.button("Collection page")->isVisibleTo(r.w));

  // an answer of nobody's request is left alone
  send(999, page(1, {node("x", "X")}));
  send(-1, page(1, {node("x", "X")}));
  fail(999, "nope");
  fail(-1, "nope");
  CHECK(r.list()->topLevelItemCount() == 0 && r.status() == "Searching…");

  // the first page; a collection without a revision or a name in the address is left out
  QVariantList nodes{node("alpha", "Alpha"), node("", "Nameless"),
                     node("draft", "Draft", "skyrimspecialedition", 0),
                     node("adult", "Adult one")};
  QVariantMap adult  = nodes[3].toMap();
  adult["adultContent"] = true;
  nodes[3]              = adult;
  send(r.pages()[0].id, page(45, nodes, "one game failed"));
  CHECK(r.list()->topLevelItemCount() == 2);
  CHECK(r.status() == "2 of 45 collections");
  CHECK(r.button("Load more")->isEnabled() && r.button("Load more")->isVisibleTo(r.w));
  QTreeWidgetItem* first = r.list()->topLevelItem(0);
  CHECK(r.list()->currentItem() == first);
  CHECK(first->text(0) == "Alpha" && first->text(1) == "Skyrim SE" &&
        first->text(2) == "Curator" && first->text(3) == "2" && first->text(4) == "1");
  CHECK(!first->text(5).isEmpty() && !first->text(7).isEmpty());
  CHECK(first->toolTip(0).contains("&lt;b&gt;"));  // never markup
  CHECK(r.details().contains("Alpha · by Curator · revision 2 · Skyrim SE"));
  CHECK(r.details().contains("About <b>Alpha</b>"));
  CHECK(r.details().contains("1 mod · "));
  CHECK(r.details().contains("1,234 endorsements"));
  CHECK(r.details().contains("1 download · Visuals · game version 1.6"));
  CHECK(!r.details().contains("NSFW"));
  CHECK(r.button("Open the collection")->isEnabled());
  r.list()->setCurrentItem(r.list()->topLevelItem(1));
  CHECK(r.details().contains("Adult content (NSFW)."));

  // opening: the button, a double click; its page in the browser
  r.list()->setCurrentItem(first);
  r.button("Open the collection")->click();
  CHECK((r.opened == QStringList{"https://www.nexusmods.com/games/skyrimspecialedition/"
                                 "collections/alpha"}));
  emit r.list()->itemActivated(r.list()->topLevelItem(1), 0);
  r.list()->setCurrentItem(r.list()->topLevelItem(1));
  emit r.list()->itemActivated(r.list()->topLevelItem(1), 0);
  CHECK(r.opened.size() >= 2 && r.opened.back().endsWith("/collections/adult"));
  r.button("Collection page")->click();
  CHECK(browsed("/collections/adult"));
  // a selection made without moving the current row (a screen reader) is what opens
  r.list()->setCurrentItem(first, 0, QItemSelectionModel::NoUpdate);
  r.list()->clearSelection();
  r.list()->topLevelItem(0)->setSelected(true);
  r.button("Open the collection")->click();
  CHECK(r.opened.back().endsWith("/collections/alpha"));

  // Load more: the next twenty, one request at a time
  r.button("Load more")->click();
  CHECK(r.pages().size() == 2 && r.pages()[1].variables.value("offset").toInt() == 20);
  CHECK(!r.button("Load more")->isEnabled());
  // it fails: the rows stay, and it can be asked again
  fail(r.pages()[1].id, "timed out");
  CHECK(r.status() == "Nexus didn't answer: timed out");
  CHECK(r.list()->topLevelItemCount() == 2 && r.button("Load more")->isEnabled());
  r.button("Load more")->click();
  send(r.pages()[2].id, answer({{"collectionsV2", QVariant()}}, "complexity"));
  CHECK(r.status() == "Nexus didn't answer: complexity");
  CHECK(r.button("Load more")->isEnabled());
  r.button("Load more")->click();
  send(r.pages()[3].id, QVariant());
  CHECK(r.status() == "Nexus didn't answer: invalid response");
  r.button("Load more")->click();
  send(r.pages()[4].id, page(21, {node("beta", "Beta")}));
  CHECK(r.list()->topLevelItemCount() == 3 && r.status() == "3 of 21 collections");
  CHECK(!r.button("Load more")->isEnabled());
  // the first rows' details still are theirs
  r.list()->setCurrentItem(r.list()->topLevelItem(0));
  CHECK(r.details().startsWith("Alpha"));
}

// the search box, the order, adult content, Refresh and the keys
void testSearch()
{
  Rig r;
  send(r.pages()[0].id, page(1, {node("alpha", "Alpha")}));
  const auto sent = [&] {
    return r.pages().size();
  };
  CHECK(sent() == 1);
  // typing asks once it stops, not on every key
  QTest::keyClicks(r.search(), "sky");
  CHECK(sent() == 1);
  CHECK(until([&] {
    return sent() == 2;
  }, 2000));
  CHECK(filterValue(r.pages()[1].variables.value("filter").toObject(), "generalSearch") ==
        "sky");
  CHECK(r.list()->topLevelItemCount() == 0 && r.details().isEmpty());
  // the games' counts follow the search
  CHECK(filterValue(r.overviews().back().variables.value("f0").toObject(),
                    "generalSearch") == "sky");
  // Enter asks at once; the answer of the replaced request is dropped
  QTest::keyClicks(r.search(), "rim ");
  QTest::keyClick(r.search(), Qt::Key_Return);
  CHECK(sent() == 3 && r.w->isVisible());
  CHECK(filterValue(r.pages()[2].variables.value("filter").toObject(), "generalSearch") ==
        "skyrim");
  send(r.pages()[1].id, page(1, {node("old", "Old")}));
  CHECK(r.list()->topLevelItemCount() == 0);
  pump(600);
  CHECK(sent() == 3);
  // the clear button
  r.search()->clear();
  CHECK(until([&] {
    return sent() == 4;
  }, 2000));
  CHECK(!r.pages()[3].variables.value("filter").toObject().contains("generalSearch"));

  r.adult()->setChecked(true);
  CHECK(sent() == 5 &&
        !r.pages()[4].variables.value("filter").toObject().contains("adultContent"));

  // one game: another order asks for its page only
  const auto counts = r.overviews().size();
  r.sort()->setCurrentIndex(2);
  emit r.sort()->activated(2);
  CHECK(sent() == 6 && r.overviews().size() == counts);
  CHECK(r.pages()[5].variables.value("sort").toArray().at(0).toObject().contains(
      "updatedAt"));

  r.button("Refresh")->click();
  CHECK(sent() == 7 && r.overviews().size() == counts + 1);
  r.w->activateWindow();
  r.search()->clearFocus();
  QTest::keyClick(r.w.data(), Qt::Key_F5);
  pump(20);
  CHECK(sent() == 8);
  r.search()->setText("abc");
  QTest::keyClick(r.w.data(), Qt::Key_F, Qt::ControlModifier);
  pump(20);
  CHECK(r.search()->hasFocus() && r.search()->selectedText() == "abc");

  r.button("Close")->click();
  CHECK(until([&] {
    return r.w.isNull();
  }));
}

// ---- all games

void testAllGames()
{
  // seventeen games: two requests of at most fifteen
  std::vector<CollectionBrowser::Game> games{{"skyrimspecialedition", "Skyrim SE"},
                                             {"fallout4", "Fallout 4"},
                                             {"skyrim", "Skyrim"}};
  for (int i = 0; i < 14; ++i) {
    games.push_back({QString("zz%1").arg(i, 2, 10, QChar('0')),
                     QString("Zz %1").arg(i, 2, 10, QChar('0'))});
  }
  Rig r(games, {"skyrimspecialedition", "skyrim"}, true);
  CHECK(r.game()->currentData().toString().isEmpty());
  CHECK(r.game()->itemText(0) == "All games" && r.game()->count() == 18);
  CHECK(r.pages().empty() && r.overviews().size() == 2);
  CHECK(r.overviews()[0].variables.contains("f14") &&
        !r.overviews()[0].variables.contains("f15") &&
        r.overviews()[1].variables.contains("f16"));
  CHECK(r.overviews()[0].variables.value("count").toInt() == 6);
  CHECK(r.status() == "Searching…");

  // the games sorted by name: Fallout 4, Skyrim, Skyrim SE, Zz…
  QVariantMap first;
  first["g0"] = listing(9, {node("fo", "Wasteland", "fallout4")});
  first["g1"] = listing(2, {node("le", "Legendary", "skyrim")});
  first["g2"] = listing(7, {node("se", "Special", ""), node("", "none")});
  first["g3"] = listing(0, {});
  send(r.overviews()[0].id, answer(first));
  CHECK(r.list()->topLevelItemCount() == 0);  // waits for the other part
  // the other part fails: what came is shown, and why the rest didn't
  fail(r.overviews()[1].id, "server error");
  CHECK(r.list()->topLevelItemCount() == 3);
  // the instance's game first, then those it takes links for, then the rest
  QTreeWidgetItem* se = r.list()->topLevelItem(0);
  QTreeWidgetItem* le = r.list()->topLevelItem(1);
  QTreeWidgetItem* fo = r.list()->topLevelItem(2);
  CHECK(se->text(0) == "Skyrim SE · 7 collections");
  CHECK(le->text(0) == "Skyrim · 2 collections");
  CHECK(fo->text(0) == "Fallout 4 · 9 collections");
  CHECK(se->isExpanded() && se->childCount() == 2);
  CHECK(se->child(1)->text(0) == "Show all 7 of Skyrim SE's collections");
  // a collection without a game of its own is the section's
  CHECK(se->child(0)->text(1) == "Skyrim SE");
  CHECK(r.list()->currentItem() == se->child(0));
  CHECK(r.status() == "18 collections in 3 games. Choose a game to see all of its own. "
                      "Some games couldn't be read: server error");
  CHECK(!r.button("Load more")->isVisibleTo(r.w));
  // the box: how many each has; a game with none is left out, one that wasn't read stays
  CHECK(r.game()->itemText(0) == "All games (18)");
  CHECK(r.game()->findText("Fallout 4 (9)") > 0);
  CHECK(r.game()->findData("zz00") < 0);
  CHECK(r.game()->findData("zz13") > 0);

  // another game's collection: described, not opened
  r.list()->setCurrentItem(fo->child(0));
  CHECK(r.details().contains("It is for Fallout 4: open it from an instance for Fallout 4"));
  CHECK(!r.button("Open the collection")->isEnabled());
  CHECK(r.button("Collection page")->isVisibleTo(r.w));
  emit r.list()->itemActivated(fo->child(0), 0);
  CHECK(r.opened.isEmpty());
  r.button("Collection page")->click();
  CHECK(browsed("/games/fallout4/collections/fo"));

  // the sort asks for every game's again
  const auto before = r.overviews().size();
  r.sort()->setCurrentIndex(1);
  emit r.sort()->activated(1);
  CHECK(r.overviews().size() == before + 2 && r.pages().empty());
  CHECK(r.list()->topLevelItemCount() == 0);
  send(r.overviews()[2].id, answer(first));
  send(r.overviews()[3].id, answer({{"g15", listing(0, {})}}));
  CHECK(r.list()->topLevelItemCount() == 3);

  // a section's header opens its game
  emit r.list()->itemClicked(r.list()->topLevelItem(2), 0);
  CHECK(r.game()->currentData().toString() == "fallout4");
  CHECK(r.pages().size() == 1 &&
        filterValue(r.pages()[0].variables.value("filter").toObject(), "gameDomain") ==
            "fallout4");
  CHECK(!GlobalSettings::value("Collections/browserAllGames").toBool());
  // a late overview refreshes the counts and leaves the game's page alone
  send(r.pages()[0].id, page(1, {node("fo2", "Second", "fallout4")}));
  r.button("Refresh")->click();
  send(r.pages().back().id, page(1, {node("fo2", "Second", "fallout4")}));
  const auto n = r.overviews().size();
  send(r.overviews()[n - 2].id, answer({{"g0", listing(11, {})}}));
  send(r.overviews()[n - 1].id, answer({}));
  CHECK(r.game()->currentText() == "Fallout 4 (11)");
  CHECK(r.list()->topLevelItemCount() == 1);

  // and "All games" again: remembered for the next time
  r.game()->setCurrentIndex(0);
  CHECK(GlobalSettings::value("Collections/browserAllGames").toBool());
  CHECK(r.list()->topLevelItemCount() == 0);
  send(r.overviews()[r.overviews().size() - 2].id, answer(first));
  send(r.overviews().back().id, answer({}));
  // the "show all" row opens its game too, by Enter
  QTreeWidgetItem* rest = r.list()->topLevelItem(0)->child(1);
  emit r.list()->itemActivated(rest, 0);
  CHECK(r.game()->currentData().toString() == "skyrimspecialedition");
}

// Nexus gives nothing
void testOverviewFailures()
{
  {
    Rig r(twoGames(), {}, true);
    send(r.overviews()[0].id, answer({}));
    CHECK(r.status() == "Nexus didn't answer: invalid response");
    CHECK(r.list()->topLevelItemCount() == 0 && !r.button("Load more")->isVisibleTo(r.w));
    r.button("Refresh")->click();
    fail(r.overviews()[1].id, "offline");
    CHECK(r.status() == "Nexus didn't answer: offline");
    r.button("Refresh")->click();
    send(r.overviews()[2].id, answer({{"g0", QVariant()}, {"g1", QVariant()}}, "bad query"));
    CHECK(r.status() == "Nexus didn't answer: bad query");
    r.button("Refresh")->click();
    send(r.overviews()[3].id,
         answer({{"g0", listing(0, {})}, {"g1", listing(0, {})}}));
    CHECK(r.status() == "No collections found.");
    CHECK(r.list()->topLevelItemCount() == 0);
    CHECK(!r.button("Open the collection")->isEnabled());
    r.button("Open the collection")->click();
    CHECK(r.opened.isEmpty());
  }
  // one game shown: a failed count leaves its page as it is
  {
    Rig r;
    send(r.pages()[0].id, page(0, {}));
    CHECK(r.status() == "No collections found.");
    fail(r.overviews()[0].id, "offline");
    CHECK(r.status() == "No collections found.");
  }
  // the request limit
  {
    Rig r;
    nexus().refuse = true;
    r.button("Refresh")->click();
    CHECK(r.status().startsWith("Nexus can't be reached right now"));
    r.game()->setCurrentIndex(0);
    CHECK(r.status().startsWith("Nexus can't be reached right now"));
  }
  // no game to ask about; no instance game
  {
    Rig r({}, {});
    CHECK(r.status() == "None of the games MO2 Revamped has a plugin for is on Nexus.");
    CHECK(nexus().requests.empty());
  }
  {
    Rig r(twoGames(), {"morrowind"});
    CHECK(r.game()->currentData().toString().isEmpty());
  }
}

// ---- the pictures

void testPictures()
{
  g_picture = png();
  Rig r;
  const QString good = "https://media.nexusmods.com/a.png";
  const QString bad  = "https://media.nexusmods.com/missing.png";
  const QString out  = "https://example.com/c.png";
  send(r.pages()[0].id,
       page(4, {node("a", "A", "skyrimspecialedition", 1, good),
                node("b", "B", "skyrimspecialedition", 1, good),
                node("c", "C", "skyrimspecialedition", 1, bad),
                node("d", "D", "skyrimspecialedition", 1, out)}));
  pump(100);
  // each address once, only Nexus', saying who asks
  CHECK((g_urls == std::vector<QString>{good, bad}));
  CHECK(g_agents.size() >= 2 && g_agents.back() == "MO2-Revamped/0.0.0-test");
  const auto pixel = [&](int row) {
    const QImage i = r.list()->topLevelItem(row)->icon(0).pixmap(96, 54).toImage();
    return i.isNull() ? QColor() : i.pixelColor(i.width() / 2, i.height() / 2);
  };
  CHECK(pixel(0) == QColor(Qt::blue) && pixel(1) == QColor(Qt::blue));
  CHECK(pixel(2).alpha() == 0 && pixel(3).alpha() == 0);
  // a picture already read is shown without asking again
  r.button("Refresh")->click();
  send(r.pages().back().id,
       page(1, {node("a", "A", "skyrimspecialedition", 1, good)}));
  pump(60);
  CHECK(g_urls.size() == 2 && pixel(0) == QColor(Qt::blue));

  // A bad thumbnail must not suppress a later refresh of the same URL.
  // Two rows sharing it should still issue only one request per attempt.
  const QString retry = "https://media.nexusmods.com/retry.png";
  const auto rows = page(2, {node("e", "E", "skyrimspecialedition", 1, retry),
                             node("f", "F", "skyrimspecialedition", 1, retry)});
  g_picture = "not a picture";
  r.button("Refresh")->click();
  send(r.pages().back().id, rows);
  pump(60);
  CHECK((g_urls == std::vector<QString>{good, bad, retry}));
  CHECK(pixel(0).alpha() == 0 && pixel(1).alpha() == 0);

  g_picture = png();
  r.button("Refresh")->click();
  send(r.pages().back().id, rows);
  pump(60);
  CHECK((g_urls == std::vector<QString>{good, bad, retry, retry}));
  CHECK(pixel(0) == QColor(Qt::blue) && pixel(1) == QColor(Qt::blue));

  // The earlier result is no longer in the list or its cache.
  r.button("Refresh")->click();
  send(r.pages().back().id,
       page(1, {node("a", "A", "skyrimspecialedition", 1, good)}));
  CHECK(g_urls.size() == 5 && g_urls.back() == good);
  CHECK(pixel(0) == QColor(Qt::blue));

  // a picture too large is dropped before it is read whole
  g_picture = QByteArray(9 * 1024 * 1024, 'x');
  QImage got(1, 1, QImage::Format_ARGB32);
  bool done = false;
  TestNetworkManager net;
  CollectionImages::fetch(net, "https://nexusmods.com/big.png", r.w, [&](const QImage& i) {
    got  = i;
    done = true;
  });
  CHECK(until([&] {
    return done;
  }));
  CHECK(got.isNull());
  g_picture = png();
}

void testLatePicture()
{
  Rig r;
  const auto normal = testNetwork();
  QPointer<dltest::ManualReply> pending;
  int asked = 0;
  testNetwork() = [&](const QNetworkRequest& request) -> QNetworkReply* {
    ++asked;
    pending = new dltest::ManualReply(request.url().toString());
    return pending.data();
  };
  const QString url = "https://media.nexusmods.com/late.png";
  const auto rows = page(1, {node("a", "A", "skyrimspecialedition", 1, url)});
  send(r.pages().back().id, rows);
  CHECK(asked == 1 && pending);
  // A reply can go away without finished. No automatic retry.
  delete pending.data();
  pump(60);
  CHECK(asked == 1 && !pending);
  r.button("Refresh")->click();
  send(r.pages().back().id, rows);
  CHECK(asked == 2 && pending);

  // The replacement search is empty by the time the picture arrives.
  r.button("Refresh")->click();
  send(r.pages().back().id, page(0, {}));
  if (pending) {
    pending->push(png());
    pending->finish();
    pump(60);
  }
  CHECK(r.list()->topLevelItemCount() == 0 && !pending);
  r.button("Refresh")->click();
  send(r.pages().back().id, rows);
  CHECK(asked == 3 && pending);
  r.w->close();
  pump(60);
  CHECK(!r.w);
  if (pending) {
    delete pending.data();
  }
  testNetwork() = normal;
}

// the window as the user left it, and the wait for the sign-in
void testWindow()
{
  Settings settings;
  settings.file = kit::scratch("collectionbrowser") + "/ModOrganizer.ini";
  Settings::current() = &settings;
  QSize left;
  {
    Rig r;
    // a size that fits the offscreen screen, larger than the window's least
    r.w->resize(794, 578);
    left = r.w->size();
    r.w->close();
    pump(40);
  }
  {
    Rig r;
    CHECK(r.w->size() == left);
  }
  Settings::current() = nullptr;

  Rig r;
  nexus().account.valid = false;
  CHECK(r.status() == "Searching…");
  CHECK(until([&] {
    return r.status().startsWith("Waiting for the Nexus sign-in.");
  }, 17000));
}

// offline mode: nothing is asked of Nexus and the window says so (it said it was
// waiting for the Nexus sign-in, which offline mode never checks)
void testOffline()
{
  Settings settings;
  settings.file        = kit::scratch("collectionbrowser-offline") + "/ModOrganizer.ini";
  settings.net.offline = true;
  Settings::current()  = &settings;
  const QString notice = "Offline mode: Nexus isn't asked for collections.";
  {
    // one game, and a search
    Rig r;
    CHECK(nexus().requests.empty());
    CHECK(r.status().startsWith(notice));
    QTest::keyClicks(r.search(), "armor");
    QTest::keyClick(r.search(), Qt::Key_Return);
    pump(400);
    CHECK(nexus().requests.empty());
    CHECK(r.status().startsWith(notice));
    CHECK(r.list()->topLevelItemCount() == 0);
  }
  {
    // all games
    Rig r(twoGames(), {"skyrimspecialedition"}, true);
    CHECK(nexus().requests.empty());
    CHECK(r.status().startsWith(notice));
  }
  Settings::current() = nullptr;
}

// answers that come at awkward moments, and rows that bring no game of their own
void testOddMoments()
{
  {
    // "Load more" again while it is asked: one request; a collection without a game of
    // its own is the chosen one's
    Rig r;
    send(r.pages()[0].id, page(45, {node("nodom", "No domain", "")}));
    CHECK(r.list()->topLevelItem(0)->text(1) == "Skyrim SE");
    r.button("Load more")->click();
    emit r.button("Load more")->clicked();
    CHECK(r.pages().size() == 2);
  }
  {
    // the box's list open when the counts come: it isn't rebuilt under the cursor, and a
    // section of a game it doesn't hold opens nothing
    Rig r({{"skyrimspecialedition", "Skyrim SE"}, {"zz", "Zz"}},
          {"skyrimspecialedition"}, true);
    send(r.overviews()[0].id,
         answer({{"g0", listing(1, {node("se", "Special")})}, {"g1", listing(0, {})}}));
    CHECK(r.game()->findData("zz") < 0);
    r.button("Refresh")->click();
    r.game()->showPopup();
    pump(20);
    CHECK(r.game()->view()->isVisible());
    send(r.overviews()[1].id,
         answer({{"g0", listing(3, {node("se", "Special")})},
                 {"g1", listing(2, {node("z", "Zed", "zz")})}}));
    CHECK(r.game()->findData("zz") < 0 && r.game()->itemText(0) == "All games (1)");
    CHECK(r.list()->topLevelItemCount() == 2);
    r.game()->hidePopup();
    emit r.list()->itemClicked(r.list()->topLevelItem(1), 0);
    CHECK(r.game()->currentData().toString().isEmpty() && r.pages().empty());
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("collectionbrowser_test");
  QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
  MOBase::shell::SetUrlHandler("mo2r-test-no-browser.exe \"%1\"");
  testNetwork() = [](const QNetworkRequest& request) -> QNetworkReply* {
    const QString url = request.url().toString();
    g_urls.push_back(url);
    g_agents.push_back(request.header(QNetworkRequest::UserAgentHeader)
                           .toString()
                           .toUtf8());
    auto* reply = new dltest::ManualReply(url);
    QTimer::singleShot(0, reply, [reply, url] {
      if (url.contains("missing")) {
        reply->finish(QNetworkReply::ContentNotFoundError);
      } else {
        reply->push(g_picture);
        if (!reply->isFinished()) {
          reply->finish();
        }
      }
    });
    return reply;
  };

  testOneGame();
  testSearch();
  testAllGames();
  testOverviewFailures();
  testPictures();
  testLatePicture();
  testWindow();
  testOffline();
  testOddMoments();

  return kit::finish("collectionbrowser_test");
}
