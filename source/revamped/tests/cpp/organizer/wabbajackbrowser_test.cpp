// MO2 Revamped: tests for the gallery of Wabbajack's lists (wabbajackbrowser.cpp, not
// shipped): reading the index, the repositories and the report (and keeping them for an
// hour), the filters and the details, the links and pictures, and the download of a list's
// file: its parts and their checks, the file already there, one in use or replaced, the
// failures and stopping it. The network is a stand-in the test answers (collectionui_fakes.h),
// the settings too, and no web address is opened. Files are real, in the temp folder.
// wabbajackbrowser.cpp is part of this source. Offscreen (its own clipboard). One scenario
// waits through the retries of a damaged part (about 20 s).
// Build and run: coverage.ps1 -Only organizer -OnlyTests wabbajackbrowser_test
#include "wabbajackbrowser.h"

#include "collectionui_answers.h"
#include "downloadtest_net.h"
#include "settings.h"
#include "testkit.h"
#include "testlog.h"
#include "wabbajackdownloads.h"
#include "wabbajacklist.h"

#include <utility.h>

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QImage>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QTest>
#include <QTreeWidget>

#include <zlib.h>

#include <windows.h>

// the threads envfs.cpp starts call this (main.cpp's, which installs the crash handlers)
void setExceptionHandlers() {}

namespace
{
QStringList g_browsed;
}

// the browser: only the address is kept
struct TestDesktop
{
  static bool openUrl(const QUrl& url)
  {
    g_browsed << url.toString();
    return true;
  }
};

#define QDesktopServices TestDesktop
#include "wabbajackbrowser.cpp"
#undef QDesktopServices

using namespace colui;
using Wabbajack::ListBrowser;
using Wabbajack::XxHash64;
using Wabbajack::hashToBase64;

namespace
{
// ---- the network: every request waits for the test's answer

struct Asked
{
  QString url;
  QPointer<dltest::ManualReply> reply;
  QByteArray agent;
};
std::vector<Asked> g_asked;

// the newest request whose address contains `part`, nullptr when there is none
dltest::ManualReply* asked(const QString& part)
{
  for (auto it = g_asked.rbegin(); it != g_asked.rend(); ++it) {
    if (it->url.contains(part) && it->reply) {
      return it->reply;
    }
  }
  return nullptr;
}

int times(const QString& part)
{
  int n = 0;
  for (const auto& a : g_asked) {
    n += a.url.contains(part) ? 1 : 0;
  }
  return n;
}

bool serve(const QString& part, const QByteArray& body,
           QNetworkReply::NetworkError error = QNetworkReply::NoError)
{
  dltest::ManualReply* r = asked(part);
  if (r == nullptr || r->isFinished()) {
    return false;
  }
  if (!body.isEmpty()) {
    r->push(body);
  }
  if (!r->isFinished()) {
    r->finish(error);
  }
  pump(20);
  return true;
}

QByteArray json(const QJsonArray& a)
{
  return QJsonDocument(a).toJson(QJsonDocument::Compact);
}
QByteArray json(const QJsonObject& o)
{
  return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

QByteArray gzip(const QByteArray& data)
{
  z_stream z{};
  deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8,
               Z_DEFAULT_STRATEGY);
  QByteArray out(int(deflateBound(&z, uLong(data.size()))) + 64, 0);
  z.next_in   = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
  z.avail_in  = uInt(data.size());
  z.next_out  = reinterpret_cast<Bytef*>(out.data());
  z.avail_out = uInt(out.size());
  deflate(&z, Z_FINISH);
  out.resize(int(z.total_out));
  deflateEnd(&z);
  return out;
}

QString hashOf(const QByteArray& data)
{
  return hashToBase64(XxHash64::of(data.constData(), std::size_t(data.size())));
}

// ---- a list's file on Wabbajack's server

const QByteArray FileData = "0123456789ABCDEFGHIJ";
const int PartSize        = 8;

QByteArray part(int index)
{
  return FileData.mid(index * PartSize, PartSize);
}

// its definition; the parts out of order
QJsonObject definition()
{
  QJsonArray parts;
  for (int i : {2, 0, 1}) {
    parts.append(QJsonObject{{"Index", i},
                             {"Offset", i * PartSize},
                             {"Size", int(part(i).size())},
                             {"Hash", hashOf(part(i))}});
  }
  return {{"Size", int(FileData.size())}, {"Hash", hashOf(FileData)}, {"Parts", parts}};
}

// ---- the gallery

QJsonObject list(const QString& title, const QString& game = "skyrimspecialedition",
                 bool official = true, const QJsonObject& more = {},
                 const QJsonObject& links = {})
{
  QJsonObject l{{"machineURL", title.toLower().replace(' ', '_')},
                {"download", "https://wabbajack.b-cdn.net/" + QString(title).remove(' ') +
                                 ".wabbajack_1234"}};
  for (auto it = links.begin(); it != links.end(); ++it) {
    l[it.key()] = it.value();
  }
  QJsonObject o{{"title", title},
                {"author", "Author of " + title},
                {"description", "What " + title + " is"},
                {"game", game},
                {"version", "1.0"},
                {"official", official},
                {"links", l},
                {"download_metadata",
                 QJsonObject{{"Hash", hashOf(FileData)},
                             {"Size", int(FileData.size())},
                             {"SizeOfArchives", 1000},
                             {"SizeOfInstalledFiles", 2000},
                             {"NumberOfArchives", 3}}}};
  for (auto it = more.begin(); it != more.end(); ++it) {
    o[it.key()] = it.value();
  }
  return o;
}

struct Rig
{
  QString root;
  Settings settings;
  dltest::FakeGame skyrim{"SkyrimSE", "skyrimspecialedition", "Skyrim Special Edition"};
  QPointer<ListBrowser> w;
  QStringList opened;
  QStringList inUse;
  // what open() found in the file
  QList<QByteArray> openedData;

  // keep: the folder of the scenario before, with its cache
  explicit Rig(const QString& name, bool keep = false)
  {
    root = keep ? QDir::tempPath() + "/mo2r-orgtest-wjb-" + name
                : kit::scratch("wjb-" + name);
    settings.file           = root + "/ModOrganizer.ini";
    Settings::current()     = &settings;
    GlobalSettings::folder() = root;
    GlobalSettings::values().clear();
    g_asked.clear();
    g_browsed.clear();
    kit::logLines().clear();
  }

  ~Rig()
  {
    delete w.data();
    pump(20);
    Settings::current() = nullptr;
  }

  QString downloads() const { return root + "/downloads"; }
  QString lists(const QString& file = {}) const
  {
    return downloads() + "/Wabbajack lists" + (file.isEmpty() ? "" : "/" + file);
  }

  void open(bool managed = true)
  {
    w = new ListBrowser(
        {&skyrim}, managed ? &skyrim : nullptr, downloads(),
        [this](const QString& path) {
          opened << path;
          openedData << kit::read(path);
        },
        [this](const QString& path) {
          return inUse.contains(QFileInfo(path).fileName());
        },
        nullptr);
    w->show();
    pump(20);
  }

  // answers the summary, the index and one repository with these lists
  void gallery(const QJsonArray& entries, const QJsonArray& report = {})
  {
    CHECK(serve("modListSummary.json", json(report)));
    CHECK(serve("repositories.json",
                json(QJsonObject{{"repo", "https://raw.githubusercontent.com/repo.test/modlists.json"},
                                 {"other", "https://other.test/unlisted.json"},
                                 {"bad", "http://repo.test/insecure.json"}})));
    CHECK(serve("repo.test/modlists.json", json(entries)));
    pump(40);
  }

  // the gallery read, with these lists
  void ready(const QJsonArray& entries = QJsonArray{list("Alpha")})
  {
    open();
    gallery(entries);
  }

  QTreeWidget* tree() const { return w->findChild<QTreeWidget*>(); }
  QStringList titles() const
  {
    QStringList t;
    for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
      t << tree()->topLevelItem(i)->text(0);
    }
    return t;
  }
  QString selected() const
  {
    const auto rows = tree()->selectedItems();
    return rows.isEmpty() ? QString() : rows.first()->text(0);
  }
  void select(const QString& title)
  {
    for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
      if (tree()->topLevelItem(i)->text(0) == title) {
        tree()->setCurrentItem(tree()->topLevelItem(i));
      }
    }
    pump(20);
  }
  QPushButton* button(const QString& text) const
  {
    for (auto* b : w->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    return nullptr;
  }
  // the install button, whatever it says
  QPushButton* installButton() const
  {
    QPushButton* b = button("Open the list");
    return b ? b : button("Downloading the list…");
  }
  QString status() const
  {
    return w->findChild<QLabel*>("instanceDetailCaption")->text();
  }
  bool says(const QString& text) const { return shows(w, text); }
  QComboBox* game() const { return w->findChild<QComboBox*>(); }
  QCheckBox* box(const QString& text) const
  {
    for (auto* c : w->findChildren<QCheckBox*>()) {
      if (c->text() == text) {
        return c;
      }
    }
    return nullptr;
  }
  // a click on "Open the list", then the server's definition
  void fetch(const QJsonObject& d = definition())
  {
    installButton()->click();
    pump(20);
    CHECK(serve("definition.json.gz", gzip(json(d))));
  }
  void serveParts()
  {
    for (int i = 0; i < 3; ++i) {
      CHECK(serve(QString("/parts/%1").arg(i), part(i)));
    }
  }
};

// ---- reading the gallery

void testGallery()
{
  Rig r("gallery");
  r.open();
  CHECK(r.status() == "Reading Wabbajack's gallery…");
  CHECK(!r.button("Refresh")->isEnabled() && !r.installButton()->isEnabled());
  CHECK(!r.button("Readme")->isVisibleTo(r.w));

  QJsonObject later = list("Beta", "fallout4", true,
                           {{"dateUpdated", "2026-05-01T10:00:00Z"},
                            {"force_down", true},
                            {"tags", QJsonArray{"Survival"}}});
  r.gallery({list("Zeta"), later, list("Gamma", "skyrimspecialedition", false),
             list("Adult", "skyrimspecialedition", true, {{"nsfw", true}}),
             list("Tool", "skyrimspecialedition", true, {{"utility_list", true}}),
             list(""),
             list("Delta", "unknowngame", true,
                  {{"download_metadata", QJsonObject{{"SizeOfArchives", 5}}}})},
            {QJsonObject{{"machineURL", "repo/zeta"}, {"has_failures", true}}});
  CHECK(times("insecure") == 0 && times("unlisted") == 0);
  CHECK(r.button("Refresh")->isEnabled());
  // official lists, not the adult or utility ones, sorted by name; the managed game
  // is chosen
  CHECK(r.game()->currentData().toString() == "skyrimspecialedition");
  CHECK((r.titles() == QStringList{"Zeta"}));
  CHECK(r.status() == "1 lists. Tick \"Unofficial lists\" to see the others too.");
  CHECK(r.game()->itemText(0) == "All games" &&
        r.game()->findText("Skyrim Special Edition (1)") > 0);

  r.game()->setCurrentIndex(0);
  emit r.game()->activated(0);
  CHECK((r.titles() == QStringList{"Beta", "Delta", "Zeta"}));
  CHECK(r.settings.kept.value("Settings/wabbajack_browser_game").toString().isEmpty());
  QTreeWidgetItem* beta = r.tree()->topLevelItem(0);
  CHECK(beta->text(3) == "Down for maintenance" && !beta->text(6).isEmpty());
  CHECK(beta->text(2) == "Author of Beta" && !beta->text(4).isEmpty() &&
        !beta->text(5).isEmpty());
  CHECK(r.tree()->topLevelItem(1)->text(1) == "unknowngame");
  // sizes and dates sort as numbers
  r.tree()->sortByColumn(6, Qt::DescendingOrder);
  CHECK(r.titles().first() == "Beta");
  r.tree()->sortByColumn(4, Qt::AscendingOrder);
  CHECK(r.titles().first() == "Delta");
  r.tree()->sortByColumn(0, Qt::AscendingOrder);

  // the filters, remembered
  r.box("Unofficial lists")->setChecked(true);
  CHECK((r.titles() == QStringList{"Beta", "Delta", "Gamma", "Zeta"}));
  CHECK(GlobalSettings::value("Wabbajack/showUnofficialLists").toBool());
  r.box("Adult lists")->setChecked(true);
  CHECK(r.titles().contains("Adult") && r.titles().size() == 5);
  CHECK(GlobalSettings::value("Wabbajack/showNsfwLists").toBool());
  r.box("Adult lists")->setChecked(false);

  // search: title, author, description, tags
  auto* search = r.w->findChild<QLineEdit*>();
  search->setText("zet");
  CHECK((r.titles() == QStringList{"Zeta"}));
  search->setText("author of gam");
  CHECK((r.titles() == QStringList{"Gamma"}));
  search->setText("what delta");
  CHECK((r.titles() == QStringList{"Delta"}));
  search->setText("survi");
  CHECK((r.titles() == QStringList{"Beta"}));
  search->setText("nothing like it");
  CHECK(r.titles().isEmpty() && !r.installButton()->isEnabled());
  CHECK(r.says("Choose a list."));
  search->clear();

  // details
  r.select("Beta");
  CHECK(r.says("Beta · by Author of Beta · version 1.0"));
  CHECK(r.says("Its author took it down for maintenance"));
  CHECK(r.says("Survival"));
  CHECK(r.says("MO2 Revamped has no game plugin for its game."));
  CHECK(!r.installButton()->isEnabled());
  emit r.tree()->itemActivated(r.tree()->currentItem(), 0);
  CHECK(times("definition.json.gz") == 0);
  r.select("Zeta");
  CHECK(r.says("Wabbajack's checks find archives of it that don't download any more"));
  CHECK(r.says("3 archives") && !r.says("no game plugin"));
  CHECK(r.installButton()->isEnabled());

  // another gallery, an hour old at most, is read from the file at the next opening
  CHECK(QFileInfo::exists(r.root + "/wabbajack-gallery.json"));
  delete r.w.data();
  g_asked.clear();
  r.open();
  CHECK(g_asked.empty());
  CHECK(r.box("Unofficial lists")->isChecked() && r.titles().contains("Zeta"));
  // Refresh and F5 ask again
  r.button("Refresh")->click();
  CHECK(times("repositories.json") == 1);
  QTest::keyClick(r.w.data(), Qt::Key_F5);
  CHECK(times("repositories.json") == 1);  // already reading
  // the index fails: the lists stay
  serve("modListSummary.json", {}, QNetworkReply::HostNotFoundError);
  serve("repositories.json", {}, QNetworkReply::HostNotFoundError);
  CHECK(r.titles().contains("Zeta") && r.button("Refresh")->isEnabled());
  CHECK(r.status().startsWith("Wabbajack's gallery can't be read: "));  // no longer "Reading"
  r.w->activateWindow();
  QTest::keyClick(r.w.data(), Qt::Key_F5);
  pump(20);
  CHECK(times("repositories.json") == 2);
  QTest::keyClick(r.w.data(), Qt::Key_F, Qt::ControlModifier);
  pump(20);
  CHECK(r.w->findChild<QLineEdit*>()->hasFocus());

  // an old cache is read again from the network
  delete r.w.data();
  kit::write(r.root + "/wabbajack-gallery.json",
             json(QJsonObject{{"time", 1000}, {"lists", QJsonArray{list("Old")}}}));
  g_asked.clear();
  r.open();
  CHECK(times("repositories.json") == 1 && r.titles().isEmpty());
}

void testGalleryFailures()
{
  {
    Rig r("noindex");
    r.open();
    serve("repositories.json", {}, QNetworkReply::HostNotFoundError);
    CHECK(r.status().startsWith("Wabbajack's gallery can't be read: The connection failed"));
    serve("modListSummary.json", "[]");
    CHECK(r.status().startsWith("Wabbajack's gallery can't be read: The connection failed"));
    CHECK(r.button("Refresh")->isEnabled() && r.titles().isEmpty());
  }
  {
    Rig r("norepo");
    r.open();
    serve("modListSummary.json", {}, QNetworkReply::ContentNotFoundError);
    serve("repositories.json",
          json(QJsonObject{{"repo", "https://raw.githubusercontent.com/repo.test/modlists.json"}}));
    serve("repo.test", {}, QNetworkReply::ContentNotFoundError);
    CHECK(r.status() ==
          "Wabbajack's gallery can't be read right now. Try Refresh in a while.");
  }
  // one repository of two doesn't answer: what came is shown and not kept
  {
    Rig r("onerepo");
    r.open();
    serve("modListSummary.json", "[]");
    serve("repositories.json",
          json(QJsonObject{{"a", "https://raw.githubusercontent.com/a.test/l.json"},
                           {"b", "https://raw.githubusercontent.com/b.test/l.json"}}));
    serve("a.test", json(QJsonArray{list("Alpha")}));
    CHECK(r.titles().isEmpty());
    serve("b.test", {}, QNetworkReply::TimeoutError);
    CHECK((r.titles() == QStringList{"Alpha"}));
    CHECK(!QFileInfo::exists(r.root + "/wabbajack-gallery.json"));
  }
  // the instance's own choice of game wins over the managed one
  {
    Rig r("kept");
    r.settings.kept.insert("Settings/wabbajack_browser_game", "fallout4");
    r.ready({list("Alpha"), list("Beta", "fallout4")});
    CHECK((r.titles() == QStringList{"Beta"}));
  }
  // an index far larger than a gallery's is dropped as it comes
  {
    Rig r("huge");
    r.open();
    dltest::ManualReply* index = asked("repositories.json");
    emit index->downloadProgress(qint64(65) << 20, -1);
    CHECK(index->wasAborted);
    serve("modListSummary.json", "[]");
    CHECK(r.status().startsWith("Wabbajack's gallery can't be read"));
  }
  // closing while it reads
  {
    Rig r("closing");
    r.open();
    r.button("Close")->click();
    CHECK(until([&] {
      return r.w.isNull();
    }));
  }
}

// ---- links and pictures

void testLinksAndPictures()
{
  Rig r("links");
  QImage image(32, 32, QImage::Format_ARGB32);
  image.fill(Qt::green);
  QByteArray png;
  QBuffer buffer(&png);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");

  r.ready({list("Alpha", "skyrimspecialedition", true, {},
                {{"readme", "https://example.com/readme"},
                 {"websiteURL", "http://example.com/site"},
                 {"discordURL", "https://discord.gg/x"},
                 {"image", "https://raw.githubusercontent.com/img.test/a.png"}}),
           list("Beta", "skyrimspecialedition", true, {},
                {{"readme", "file:///C:/Windows/win.ini"},
                 {"websiteURL", "ms-settings:x"},
                 {"image", "http://192.168.1.1/p.png"}}),
           list("Gamma", "skyrimspecialedition", true, {},
                {{"image", "https://raw.githubusercontent.com/img.test/a.png"}}),
           list("Delta", "skyrimspecialedition", true, {},
                {{"image", "https://raw.githubusercontent.com/img.test/moved.png"}}),
           list("Eta", "skyrimspecialedition", true, {},
                {{"image", "https://raw.githubusercontent.com/img.test/huge.png"}})});
  r.select("Alpha");
  r.button("Readme")->click();
  r.button("Website")->click();
  r.button("Community")->click();
  CHECK((g_browsed == QStringList{"https://example.com/readme", "http://example.com/site",
                                  "https://discord.gg/x"}));
  r.select("Beta");
  CHECK(!r.button("Readme")->isVisibleTo(r.w) && !r.button("Website")->isVisibleTo(r.w) &&
        !r.button("Community")->isVisibleTo(r.w));

  // pictures: never from the local network, each address once
  CHECK(times("192.168") == 0 && times("img.test/a.png") == 1);
  CHECK(!g_asked.empty() && g_asked.back().agent.startsWith("MO2-Revamped/"));
  serve("img.test/a.png", png);
  const auto color = [&](const QString& title) {
    for (int i = 0; i < r.tree()->topLevelItemCount(); ++i) {
      if (r.tree()->topLevelItem(i)->text(0) == title) {
        const QImage shown =
            r.tree()->topLevelItem(i)->icon(0).pixmap(96, 54).toImage();
        return shown.isNull() ? QColor() : shown.pixelColor(shown.width() / 2,
                                                            shown.height() / 2);
      }
    }
    return QColor();
  };
  CHECK(color("Alpha") == QColor(Qt::green) && color("Gamma") == QColor(Qt::green));
  // only same-origin HTTPS redirects can continue
  dltest::ManualReply* moved = asked("moved.png");
  CHECK(moved != nullptr);
  int allowed = 0;
  QObject::connect(moved, &QNetworkReply::redirectAllowed, moved, [&] {
    ++allowed;
  });
  emit moved->redirected(QUrl("https://raw.githubusercontent.com/cdn.test/moved.png"));
  CHECK(allowed == 1 && !moved->wasAborted);
  emit moved->redirected(QUrl("http://cdn.test/moved.png"));
  CHECK(moved->wasAborted);
  // too large: stopped as it comes
  dltest::ManualReply* huge = asked("huge.png");
  emit huge->downloadProgress(9 * 1024 * 1024, -1);
  CHECK(huge->wasAborted);
  // filtered again: the picture it has, without another request
  r.w->findChild<QLineEdit*>()->setText("Alpha");
  CHECK(color("Alpha") == QColor(Qt::green) && times("img.test/a.png") == 1);
}

// a refresh that ends after a list was chosen keeps that list, wherever it now is, so
// "Open the list" never acts on another
void testSelectionKept()
{
  Rig r("selection");
  r.ready({list("Alpha"), list("Beta"), list("Gamma")});
  r.button("Refresh")->click();
  r.select("Beta");
  // the new gallery has a list that sorts before it, and a new version of it
  r.gallery({list("Aaron"), list("Alpha"),
             list("Beta", "skyrimspecialedition", true, {{"version", "2.0"}}),
             list("Gamma")});
  CHECK(r.selected() == "Beta" && r.says("Beta · by Author of Beta · version 2.0"));
  // filtering keeps it too, while it is shown
  r.w->findChild<QLineEdit*>()->setText("a");
  CHECK(r.selected() == "Beta");
  r.w->findChild<QLineEdit*>()->setText("gam");
  CHECK(r.selected() == "Gamma");
  r.w->findChild<QLineEdit*>()->clear();
  CHECK(r.selected() == "Gamma");
  // the chosen list gone from the gallery: none is chosen in its place
  r.select("Beta");
  r.button("Refresh")->click();
  r.gallery({list("Alpha"), list("Gamma")});
  CHECK(r.selected().isEmpty() && !r.installButton()->isEnabled());
  CHECK(r.says("Choose a list."));
  emit r.tree()->itemSelectionChanged();
  CHECK(!r.installButton()->isEnabled());
  // chosen again, it is the one downloaded
  r.select("Gamma");
  r.installButton()->click();
  CHECK(times("/Gamma.wabbajack_1234/definition.json.gz") == 1);
  r.button("Stop")->click();
}

// ---- the list's file

void testDownload()
{
  Rig r("download");
  r.ready();
  r.installButton()->click();
  pump(20);
  // from the current name of Wabbajack's server
  CHECK(times("https://authored-files.wabbajack.org/Alpha.wabbajack_1234/definition.json.gz") ==
        1);
  CHECK(r.status() == "Downloading Alpha's file…");
  CHECK(r.button("Stop") != nullptr && !r.button("Refresh")->isEnabled());
  CHECK(!r.installButton()->isEnabled() &&
        r.installButton()->text() == "Downloading the list…");
  // a second request while one runs does nothing
  emit r.tree()->itemActivated(r.tree()->currentItem(), 0);
  CHECK(times("definition.json.gz") == 1);
  CHECK(serve("definition.json.gz", gzip(json(definition()))));
  CHECK(times("/parts/0") == 1 && times("/parts/1") == 0);
  const QString target = r.lists("Alpha 1.0.wabbajack");
  CHECK(QFileInfo::exists(target + ".mo2r-part") && !QFileInfo::exists(target));
  dltest::ManualReply* first = asked("/parts/0");
  emit first->downloadProgress(4, 8);
  CHECK(r.w->findChild<QProgressBar*>()->value() == 200);
  r.serveParts();
  CHECK(until([&] {
    return r.w.isNull();
  }));
  CHECK(r.opened.size() == 1 && QFileInfo(r.opened[0]) == QFileInfo(target));
  CHECK(r.openedData[0] == FileData && kit::read(target) == FileData);
  CHECK((QDir(r.lists()).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot) ==
         QStringList{"Alpha 1.0.wabbajack"}));
}

// the file is already there
void testExisting()
{
  const QString file = "Alpha 1.0.wabbajack";
  {
    Rig r("same");
    r.ready();
    kit::write(r.lists(file), FileData);
    r.installButton()->click();
    CHECK(r.status() == "Checking the list's file that is already here…");
    CHECK(!r.installButton()->isEnabled() && !r.button("Refresh")->isEnabled());
    CHECK(r.button("Close") != nullptr);
    // no second check meanwhile
    emit r.tree()->itemActivated(r.tree()->currentItem(), 0);
    CHECK(until([&] {
      return r.w.isNull();
    }));
    CHECK(r.opened.size() == 1 && times("definition.json.gz") == 0);
  }
  // closed during the check: nothing opens
  {
    Rig r("closed-check");
    r.ready();
    kit::write(r.lists(file), FileData);
    r.installButton()->click();
    r.w->close();
    pump(300);
    CHECK(r.w.isNull() && r.opened.isEmpty() && times("definition.json.gz") == 0);
  }
  // removed (deleted) during the check
  {
    Rig r("deleted-check");
    r.ready();
    kit::write(r.lists(file), FileData);
    r.installButton()->click();
    delete r.w.data();
    pump(200);
    CHECK(r.opened.isEmpty());
  }
  // another file of that name and size: the new one replaces it, the old one is kept aside
  {
    Rig r("other");
    r.ready();
    const QByteArray other(FileData.size(), 'o');
    kit::write(r.lists(file), other);
    r.installButton()->click();
    CHECK(until([&] {
      return times("definition.json.gz") == 1;
    }));
    CHECK(serve("definition.json.gz", gzip(json(definition()))));
    r.serveParts();
    CHECK(r.opened.size() == 1 && r.openedData[0] == FileData);
    const QStringList aside = QDir(r.lists("replaced")).entryList(QDir::Files);
    CHECK(aside.size() == 1 &&
          kit::read(r.lists("replaced/" + aside.value(0))) == other);
  }
  // in use by an install: never touched, the new one beside it (same size, or not)
  for (const QByteArray& old : {QByteArray(FileData.size(), 'o'), QByteArray("short")}) {
    Rig r("inuse");
    r.inUse = {file};
    r.ready();
    kit::write(r.lists(file), old);
    r.installButton()->click();
    CHECK(until([&] {
      return times("definition.json.gz") == 1;
    }));
    CHECK(serve("definition.json.gz", gzip(json(definition()))));
    r.serveParts();
    CHECK(r.opened.size() == 1 && r.openedData[0] == FileData);
    CHECK(QFileInfo(r.opened.value(0)).fileName() != file &&
          QFileInfo(r.opened.value(0)).fileName().startsWith("Alpha 1.0 ("));
    CHECK(kit::read(r.lists(file)) == old);
    CHECK(!QFileInfo::exists(r.lists("replaced")));
  }
}

// what can't be done is said, and nothing is left behind
void testDownloadFailures()
{
  Rig r("failures");
  r.ready();
  const auto clean = [&] {
    return QDir(r.lists())
        .entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)
        .isEmpty();
  };
  const QString prefix = "The list's file couldn't be downloaded: ";

  r.installButton()->click();
  serve("definition.json.gz", {}, QNetworkReply::ContentNotFoundError);
  CHECK(r.status().startsWith(prefix) && r.installButton()->isEnabled());
  CHECK(r.button("Close") != nullptr && r.button("Refresh")->isEnabled());

  const auto refused = [&](const QByteArray& body, const QString& why) {
    r.installButton()->click();
    pump(20);
    CHECK(serve("definition.json.gz", body));
    CHECK(r.status().contains(why));
    CHECK(clean() && r.w->isVisible() && r.opened.isEmpty());
  };
  refused("not gzip", "doesn't understand");
  QJsonObject d = definition();
  d["Size"]     = 999;
  refused(gzip(json(d)), "doesn't understand");
  d         = definition();
  QJsonArray parts = d["Parts"].toArray();
  parts.removeAt(1);
  d["Parts"] = parts;
  refused(gzip(json(d)), "doesn't understand");
  d         = definition();
  d["Hash"] = hashOf("another file");
  refused(gzip(json(d)), "isn't the version the gallery shows");

  // each part right, the whole not (no hash in the definition, the gallery's counts)
  d = definition();
  d.remove("Hash");
  QJsonArray swapped;
  for (const QJsonValue& v : d["Parts"].toArray()) {
    QJsonObject p = v.toObject();
    if (p["Index"].toInt() == 1) {
      p["Hash"] = hashOf("XXXXXXXX");
    }
    swapped.append(p);
  }
  d["Parts"] = swapped;
  r.fetch(d);
  CHECK(serve("/parts/0", part(0)));
  CHECK(serve("/parts/1", "XXXXXXXX"));
  CHECK(serve("/parts/2", part(2)));
  CHECK(r.status().contains("arrived damaged (its hash differs)"));
  CHECK(clean() && r.opened.isEmpty());

  // the file can't be made: a folder has the part's name
  QDir().mkpath(r.lists("Alpha 1.0.wabbajack.mo2r-part"));
  r.fetch();
  CHECK(r.status().contains("can't be written."));
  QDir(r.lists("Alpha 1.0.wabbajack.mo2r-part")).removeRecursively();

  // the folder of the lists can't be made
  QDir(r.lists()).removeRecursively();
  kit::write(r.lists(), "a file where the folder goes");
  r.installButton()->click();
  CHECK(r.status().contains("can't be made."));
  QFile::remove(r.lists());
}

// a damaged part is asked for again, a few times
void testRetries()
{
  Rig r("retries");
  r.ready();
  r.fetch();
  CHECK(serve("/parts/0", "damaged!"));
  CHECK(times("/parts/0") == 1);
  CHECK(until([&] {
    return times("/parts/0") == 2;
  }, 4500));
  CHECK(serve("/parts/0", part(0)));
  // the count starts again for the next part, which never arrives whole
  for (int i = 1; i <= 3; ++i) {
    CHECK(serve("/parts/1", "short"));
    CHECK(until([&] {
      return times("/parts/1") == i + 1;
    }, 3000 * i + 1500));
  }
  CHECK(serve("/parts/1", "short"));
  CHECK(r.status().contains("A part of the list's file kept arriving damaged."));
  CHECK(!QFileInfo::exists(r.lists("Alpha 1.0.wabbajack.mo2r-part")));
  CHECK(r.opened.isEmpty() && r.installButton()->isEnabled());
}

// the old file is not lost when the new one can't take its place
void testReplaceFails()
{
  const QString file = "Alpha 1.0.wabbajack";
  // another program holds the old file
  {
    Rig r("held-old");
    r.ready();
    kit::write(r.lists(file), "old");
    HANDLE h = ::CreateFileW(r.lists(file).toStdWString().c_str(), GENERIC_READ,
                             FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    r.fetch();
    r.serveParts();
    // kept under a name of its own, which the removal of old part files leaves alone
    CHECK(r.status().contains("can't be replaced") && r.status().contains(".mo2r-kept"));
    CHECK(kit::read(r.lists(file)) == "old");
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    CHECK(!QFileInfo::exists(r.lists(file + ".mo2r-part")));
    CHECK(r.opened.isEmpty() && r.w->isVisible());
    // the next try stopped, or failed, before it wrote anything: the kept file stays
    r.installButton()->click();
    pump(20);
    r.button("Stop")->click();
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    r.installButton()->click();
    pump(20);
    CHECK(serve("definition.json.gz", {}, QNetworkReply::HostNotFoundError));
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    // one that gets as far as writing has a part file of its own: the kept one is
    // never opened, also when that download is stopped
    r.fetch();
    CHECK(serve("/parts/0", part(0)));
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    CHECK(QFileInfo::exists(r.lists(file + ".mo2r-part")));
    r.button("Stop")->click();
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    CHECK(!QFileInfo::exists(r.lists(file + ".mo2r-part")));
    // a second one that can't replace it is kept beside the first
    r.fetch();
    r.serveParts();
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    CHECK(kit::read(r.lists(file + ".2.mo2r-kept")) == FileData);
    CHECK(r.status().contains(".2.mo2r-kept"));
    ::CloseHandle(h);
    // or ends well
    r.fetch();
    r.serveParts();
    CHECK(until([&] {
      return r.w.isNull();
    }));
    CHECK(r.opened.size() == 1 && kit::read(r.lists(file)) == FileData);
    CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
    CHECK(!QFileInfo::exists(r.lists(file + ".mo2r-part")));
  }
  // a part file of this list already there (MO2 closed hard less than a week ago, or
  // another MO2 downloading it): never written over, the download takes another name
  {
    Rig r("part-taken");
    r.ready();
    kit::write(r.lists(file + ".mo2r-part"), "left");
    r.fetch();
    CHECK(serve("/parts/0", part(0)));
    CHECK(QFileInfo::exists(r.lists(file + ".2.mo2r-part")));
    CHECK(kit::read(r.lists(file + ".mo2r-part")) == "left");
    r.button("Stop")->click();
    CHECK(!QFileInfo::exists(r.lists(file + ".2.mo2r-part")));
  }
  // another program (a virus scanner) holds the new one: the old one stays in its place
  {
    Rig r("held-new");
    r.ready();
    kit::write(r.lists(file), "old");
    r.fetch();
    HANDLE h = ::CreateFileW(r.lists(file + ".mo2r-part").toStdWString().c_str(),
                             GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    r.serveParts();
    CHECK(r.status().contains("can't be replaced"));
    CHECK(kit::read(r.lists(file)) == "old");
    CHECK(QDir(r.lists("replaced")).entryList(QDir::Files).isEmpty());
    CHECK(kit::read(r.lists(file + ".mo2r-part")) == FileData);
    CHECK(r.opened.isEmpty());
    ::CloseHandle(h);
  }
}

// a part that can't reach the disk (the last one too, whose few bytes are still buffered
// when the write returns) fails the download: a file with a hole is never taken
void testWriteFails()
{
  const QString target = "Alpha 1.0.wabbajack";
  Rig r("write-fails");
  r.ready();
  r.fetch();
  CHECK(serve("/parts/0", part(0)));
  CHECK(serve("/parts/1", part(1)));
  // another handle holds a lock on the bytes of the last part: writing them fails
  HANDLE h = ::CreateFileW(r.lists(target + ".mo2r-part").toStdWString().c_str(),
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  OVERLAPPED at{};
  at.Offset = 2 * PartSize;
  CHECK(::LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, DWORD(part(2).size()), 0, &at));
  CHECK(serve("/parts/2", part(2)));
  CHECK(r.opened.isEmpty());
  CHECK(!r.w.isNull() && r.status().contains("The disk is full, or"));
  CHECK(!QFileInfo::exists(r.lists(target)));
  ::UnlockFileEx(h, 0, DWORD(part(2).size()), 0, &at);
  ::CloseHandle(h);
}

// part files that downloads left behind (MO2 closed hard, a crash, a file kept because
// the old one couldn't be replaced) go once they are a week old, when a download begins;
// one in use, and anything MO2 didn't name, stay
void testOldParts()
{
  Rig r("old-parts");
  r.ready();
  const auto aged = [&](const QString& name, int days) {
    kit::write(r.lists(name), "left");
    QFile f(r.lists(name));
    CHECK(f.open(QIODevice::ReadWrite));
    CHECK(f.setFileTime(QDateTime::currentDateTime().addDays(-days),
                        QFileDevice::FileModificationTime));
  };
  const QStringList gone{"Alpha 0.9.wabbajack.mo2r-part", "Alpha 0.9.wabbajack.2.mo2r-part",
                         "Other 3.wabbajack.17.mo2r-part", "Alpha 1.0.wabbajack.mo2r-part"};
  aged(gone[0], 30);
  aged(gone[1], 8);
  aged(gone[2], 400);
  aged(gone[3], 9);
  const QStringList stay{"Beta 1.0.wabbajack.mo2r-part",  // six days old
                         "Held.wabbajack.mo2r-part",      // in use
                         "notes.mo2r-part", "Mine.wabbajack.mine.mo2r-part",
                         "Mine.wabbajack.mo2r-part.bak", "Old.wabbajack",
                         // a whole file kept because the old one couldn't be replaced
                         "Kept 1.0.wabbajack.mo2r-kept", "Kept 1.0.wabbajack.2.mo2r-kept"};
  aged(stay[0], 6);
  for (int i = 1; i < stay.size(); ++i) {
    aged(stay[i], 30);
  }
  QDir().mkpath(r.lists("Folder.wabbajack.mo2r-part"));
  // another MO2 downloading into the same folder holds its part file open, as this one
  QFile held(r.lists(stay[1]));
  CHECK(held.open(QIODevice::ReadWrite));
  // outside the lists' folder nothing is looked at
  kit::write(r.downloads() + "/archive.wabbajack.mo2r-part", "a download's");
  {
    QFile f(r.downloads() + "/archive.wabbajack.mo2r-part");
    CHECK(f.open(QIODevice::ReadWrite));
    CHECK(f.setFileTime(QDateTime::currentDateTime().addDays(-30),
                        QFileDevice::FileModificationTime));
  }
  // nothing goes by looking at the gallery
  CHECK(QFileInfo::exists(r.lists(gone[0])));
  r.fetch();
  for (const QString& name : gone.mid(0, 3)) {
    CHECK(!QFileInfo::exists(r.lists(name)));
  }
  // the old one of this list went too, and the new download has its name
  CHECK(QFileInfo(r.lists(gone[3])).size() == FileData.size());
  for (const QString& name : stay) {
    CHECK(QFileInfo::exists(r.lists(name)));
  }
  CHECK(QFileInfo(r.lists("Folder.wabbajack.mo2r-part")).isDir());
  CHECK(QFileInfo::exists(r.downloads() + "/archive.wabbajack.mo2r-part"));
  r.button("Stop")->click();
}

// answers that come for a reading that is over, or for a window that is gone, change
// nothing
void testLateAnswers()
{
  // a newer reading: the older one's answers aren't taken
  {
    Rig r("stale");
    r.open();
    const auto older = [](int i) {
      return g_asked[std::size_t(i)].reply.data();
    };
    CHECK(g_asked.size() == 2);
    // the window asks again (its Refresh is off while one reading goes: said directly)
    emit r.button("Refresh")->clicked();
    CHECK(g_asked.size() == 4);
    older(0)->push("[]");
    older(0)->finish(QNetworkReply::NoError);
    older(1)->finish(QNetworkReply::HostNotFoundError);
    pump(20);
    CHECK(!r.says("can't be read") && r.titles().isEmpty());
    // an older repository's lists don't join the newer reading
    CHECK(serve("repositories.json",
                json(QJsonObject{{"repo", "https://raw.githubusercontent.com/old.test/modlists.json"}})));
    dltest::ManualReply* repository = asked("old.test/modlists.json");
    CHECK(repository != nullptr);
    emit r.button("Refresh")->clicked();
    repository->push(json(QJsonArray{list("Older")}));
    repository->finish(QNetworkReply::NoError);
    pump(20);
    r.gallery({list("Newer")});
    CHECK(r.titles() == QStringList{"Newer"});
  }
  // closed while the gallery is being read: its requests go with it, unheard
  {
    Rig r("gone");
    r.open();
    for (const auto& a : g_asked) {
      a.reply->setParent(a.reply->manager());
    }
    CHECK(g_asked.size() == 2 && g_asked[0].reply->parent() != nullptr);
    delete r.w.data();
    pump(40);
    CHECK(g_asked[0].reply.isNull() && g_asked[1].reply.isNull());
  }
  // the game MO2 manages has no list: another is shown first
  {
    Rig r("no-list-of-mine");
    r.ready({list("Vault", "fallout4")});
    CHECK(r.game()->currentData().toString() == "fallout4" ||
          r.game()->currentData().toString().isEmpty());
    CHECK(r.titles() == QStringList{"Vault"});
  }
  // hidden while the file already here is checked: nothing opens
  {
    Rig r("hidden-check");
    r.ready();
    kit::write(r.lists("Alpha 1.0.wabbajack"), FileData);
    r.installButton()->click();
    r.w->hide();
    pump(400);
    CHECK(!r.w.isNull() && r.opened.isEmpty() && times("definition.json.gz") == 0);
  }
}

// the new file can't take its place and the old one, set aside, can't go back: both are
// kept, and the log says where the old one is
void testPutBackFails()
{
  const QString file = "Alpha 1.0.wabbajack";
  Rig r("put-back");
  r.ready();
  kit::write(r.lists(file), "old");
  r.fetch();
  // something takes the name the moment the old file has left it
  static QString taken;
  taken = r.lists(file);
  MOBase::log::getDefault().setCallback([](MOBase::log::Entry e) {
    if (e.message.find("moved into") != std::string::npos) {
      QDir().mkpath(taken + "/something");
    }
    kit::onLog(e);
  });
  r.serveParts();
  MOBase::log::getDefault().setCallback(kit::onLog);
  CHECK(r.status().contains("can't be replaced"));
  CHECK(kit::logHas("couldn't be put back", false));
  const QStringList aside = QDir(r.lists("replaced")).entryList(QDir::Files);
  CHECK(aside.size() == 1 && kit::read(r.lists("replaced/" + aside.value(0))) == "old");
  CHECK(kit::read(r.lists(file + ".mo2r-kept")) == FileData);
  CHECK(r.opened.isEmpty() && r.w->isVisible());
}

// Stop, the title bar's X and Esc stop a download and keep the window
void testStop()
{
  const char* ways[] = {"button", "close", "escape"};
  for (const QString way : ways) {
    Rig r("stop-" + way);
    r.ready();
    r.fetch();
    CHECK(serve("/parts/0", part(0)));
    QPointer<dltest::ManualReply> running = asked("/parts/1");
    CHECK(running);
    if (way == "button") {
      r.button("Stop")->click();
    } else if (way == "close") {
      r.w->close();
    } else {
      QTest::keyClick(r.w.data(), Qt::Key_Escape);
    }
    pump(60);
    CHECK(!r.w.isNull() && r.w->isVisible());
    if (r.w.isNull()) {
      continue;
    }
    CHECK(r.status() == "Stopped.");
    CHECK(!QFileInfo::exists(r.lists("Alpha 1.0.wabbajack.mo2r-part")));
    CHECK(!QFileInfo::exists(r.lists("Alpha 1.0.wabbajack")));
    CHECK(r.button("Close") != nullptr && r.installButton()->isEnabled());
    CHECK(r.opened.isEmpty());
    // and the next one closes it
    if (way == "escape") {
      QTest::keyClick(r.w.data(), Qt::Key_Escape);
    } else {
      r.button("Close")->click();
    }
    CHECK(until([&] {
      return r.w.isNull();
    }));
  }
  // stopped while a retry waits: it never comes
  {
    Rig r("stop-retry");
    r.ready();
    r.fetch();
    CHECK(serve("/parts/0", "damaged!"));
    r.button("Stop")->click();
    pump(3400);
    CHECK(times("/parts/0") == 1);
  }
  // the window removed in the middle of a download (MO2 closing)
  {
    Rig r("removed");
    r.ready();
    r.fetch();
    CHECK(serve("/parts/0", part(0)));
    delete r.w.data();
    pump(40);
    CHECK(r.opened.isEmpty());
    // nothing half done stays behind
    CHECK(QDir(r.lists()).entryList(QDir::Files).isEmpty());
  }
}

// a name from the gallery makes a plain file name inside the lists' folder
void testNames()
{
  Rig r("names");
  r.ready({list("Evil", "skyrimspecialedition", true, {{"version", "..\\..\\2:0"}},
                {{"download",
                  "https://mirror.wabbajack.org/..%5C..%5Cx.wabbajack_1"}}),
           list("Plain: \"name\"?", "skyrimspecialedition", true, {{"version", ""}},
                {{"download", "https://mirror.wabbajack.org/file"}}),
           list("Elsewhere", "skyrimspecialedition", true, {},
                {{"download", "https://example.com/x.wabbajack"}})});
  r.select("Elsewhere");
  CHECK(!r.installButton()->isEnabled());
  emit r.tree()->itemActivated(r.tree()->currentItem(), 0);
  CHECK(r.status().contains("isn't on Wabbajack's servers") && g_asked.size() == 3);
  for (const QString title : {QString("Evil"), QString("Plain: \"name\"?")}) {
    r.select(title);
    r.fetch();
    const QStringList parts = QDir(r.lists()).entryList({"*.mo2r-part"}, QDir::Files);
    CHECK(parts.size() == 1);
    CHECK(!parts.value(0).contains('\\') && !parts.value(0).contains(':') &&
          !parts.value(0).startsWith('.'));
    if (title != "Evil") {
      CHECK(parts.value(0) == "Plain_ _name__.wabbajack.mo2r-part");
    }
    r.button("Stop")->click();
  }
  CHECK(!QFileInfo::exists(r.root + "/x.wabbajack.mo2r-part"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  app.setApplicationVersion("3.0");
  kit::captureLog("wabbajackbrowser_test");
  testNetwork() = [](const QNetworkRequest& request) -> QNetworkReply* {
    const QString url = request.url().toString(QUrl::FullyEncoded);
    auto* reply       = new dltest::ManualReply(request.url().toString());
    g_asked.push_back(
        {url, reply,
         request.header(QNetworkRequest::UserAgentHeader).toString().toUtf8()});
    return reply;
  };

  testGallery();
  testGalleryFailures();
  testSelectionKept();
  testLinksAndPictures();
  testDownload();
  testExisting();
  testDownloadFailures();
  testRetries();
  testReplaceFails();
  testWriteFails();
  testOldParts();
  testLateAnswers();
  testPutBackFails();
  testStop();
  testNames();

  return kit::finish("wabbajackbrowser_test");
}
