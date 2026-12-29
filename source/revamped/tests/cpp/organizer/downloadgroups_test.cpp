// MO2 Revamped: tests for what the Downloads tab groups by (not shipped):
// DownloadGroups' categories, assignments and collapsed groups, the sidecar
// file they are kept in, and the collections that say where a file came from
// (downloadgroups.cpp).
// Build and run: run.ps1 in this folder (it runs moc on the header).
#include "downloadgroups.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <cstdio>

#include <windows.h>

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QString g_root;
int g_case = 0;

QString newFolder()
{
  const QString dir = g_root + "/c" + QString::number(++g_case);
  QDir().mkpath(dir);
  return dir;
}

void put(const QString& path, const QByteArray& bytes)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (f.open(QIODevice::WriteOnly)) {
    f.write(bytes);
  }
}

QJsonObject sidecar(const QString& folder)
{
  QFile f(folder + "/downloadgroups.json");
  return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object()
                                     : QJsonObject();
}

struct Counter
{
  int changes = 0;
  explicit Counter(DownloadGroups& g)
  {
    QObject::connect(&g, &DownloadGroups::changed, [this] { ++changes; });
  }
};

QByteArray collection(const QString& name, const QString& slug, const QJsonArray& entries)
{
  return QJsonDocument(QJsonObject{{"name", name}, {"slug", slug}, {"entries", entries}})
      .toJson();
}

void testCategories()
{
  const QString folder = newFolder();
  DownloadGroups g;
  Counter c(g);
  g.setInstanceFolder(folder);
  CHECK(g.grouped() && g.categories().isEmpty());

  CHECK(g.addCategory("  Skins "));
  CHECK(g.categories() == QStringList({"Skins"}));
  CHECK(!g.addCategory("skins") && !g.addCategory("   ") && !g.addCategory(""));
  CHECK(g.addCategory("Audio"));
  CHECK(g.hasCategory("AUDIO") && !g.hasCategory("Nope"));
  CHECK(c.changes == 2);

  // downloads in a category, by file name without case
  g.setCategory({"A.zip", "b.ZIP"}, "Skins");
  CHECK(g.categoryOf("a.zip") == "Skins" && g.categoryOf("B.zip") == "Skins");
  CHECK(g.categoryOf("c.zip").isEmpty());
  CHECK(c.changes == 3);
  g.setCategory({"a.zip"}, "Skins");  // already there: nothing changes
  CHECK(c.changes == 3);
  g.setCategory({"a.zip"}, "NoSuchCategory");
  CHECK(g.categoryOf("a.zip") == "Skins" && c.changes == 3);
  g.setCategory({"a.zip"}, "Audio");
  CHECK(g.categoryOf("a.zip") == "Audio" && c.changes == 4);
  g.setCategory({"b.zip", "never.zip"}, "");  // out of its category
  CHECK(g.categoryOf("b.zip").isEmpty() && c.changes == 5);
  g.setCategory({"never.zip"}, "");
  CHECK(c.changes == 5);

  // renaming moves the downloads and the collapsed state
  g.setCollapsed("cat:Audio", true);
  CHECK(g.isCollapsed("cat:Audio"));
  CHECK(!g.renameCategory("Nope", "X") && !g.renameCategory("Audio", "  "));
  CHECK(!g.renameCategory("Audio", "skins"));  // taken
  CHECK(g.renameCategory("Audio", "Sound"));
  CHECK(g.categoryOf("a.zip") == "Sound" && g.isCollapsed("cat:Sound") && !g.isCollapsed("cat:Audio"));
  CHECK(g.renameCategory("Sound", "SOUND"));  // only in case
  CHECK(g.categories() == QStringList({"Skins", "SOUND"}) && g.categoryOf("a.zip") == "SOUND");
  const int before = c.changes;

  // removing sends its downloads back to where they came from
  g.removeCategory("Nope");
  CHECK(c.changes == before);
  g.removeCategory("SOUND");
  CHECK(g.categoryOf("a.zip").isEmpty() && !g.isCollapsed("cat:SOUND") && c.changes == before + 1);
  CHECK(g.categories() == QStringList({"Skins"}));

  // a deleted download is forgotten without a signal
  g.setCategory({"z.zip"}, "Skins");
  const int now = c.changes;
  g.forget("Z.ZIP");
  g.forget("not-there.zip");
  CHECK(g.categoryOf("z.zip").isEmpty() && c.changes == now);

  // grouping on and off
  g.setGrouped(false);
  g.setGrouped(false);
  CHECK(!g.grouped() && c.changes == now + 1);
  g.setGrouped(true);
  CHECK(g.grouped());

  // collapsing
  g.setCollapsed("nexus", true);
  g.setCollapsed("nexus", true);
  CHECK(g.isCollapsed("nexus"));
  g.setCollapsed("nexus", false);
  g.setCollapsed("nexus", false);
  CHECK(!g.isCollapsed("nexus"));
}

void testSidecar()
{
  const QString folder = newFolder();
  {
    DownloadGroups g;
    g.setInstanceFolder(folder);
    g.addCategory("Skins");
    g.addCategory("Audio");
    g.setCategory({"A.zip"}, "Skins");
    g.setCollapsed("cat:Skins", true);
    g.setCollapsed("list:Big Pack", true);
    g.setGrouped(false);
    // written when the instance changes, the timer fires, or at the end
    g.flush();
    const QJsonObject o = sidecar(folder);
    CHECK(o.value("version").toInt() == 1 && !o.value("grouped").toBool(true));
    CHECK(o.value("categories").toArray().size() == 2);
    CHECK(o.value("assigned").toObject().value("a.zip") == "Skins");
    CHECK(o.value("collapsed").toArray().size() == 2);
  }

  // read again
  {
    DownloadGroups g;
    g.setInstanceFolder(folder);
    CHECK(!g.grouped() && g.categories() == QStringList({"Skins", "Audio"}));
    CHECK(g.categoryOf("a.ZIP") == "Skins" && g.isCollapsed("cat:Skins") && g.isCollapsed("list:Big Pack"));
    // the same folder written another way isn't a reload
    g.addCategory("Extra");
    g.setInstanceFolder(folder + "/../" + QFileInfo(folder).fileName());
    CHECK(g.hasCategory("Extra"));
  }

  // the destructor writes what the timer hadn't
  {
    DownloadGroups g;
    g.setInstanceFolder(folder);
    CHECK(g.hasCategory("Extra"));
  }

  // a damaged sidecar is no sidecar; entries that don't fit are dropped
  const QString bad = newFolder();
  put(bad + "/downloadgroups.json", "{ nope");
  {
    DownloadGroups g;
    g.setInstanceFolder(bad);
    CHECK(g.grouped() && g.categories().isEmpty());
  }
  const QString odd = newFolder();
  put(odd + "/downloadgroups.json",
      R"({"grouped": true, "categories": ["One", " one ", "", "Two"],
          "assigned": {"x.zip": "One", "y.zip": "Missing", "z.zip": "Two"}, "collapsed": ["a", "b"]})");
  {
    DownloadGroups g;
    g.setInstanceFolder(odd);
    CHECK(g.categories() == QStringList({"One", "Two"}));
    CHECK(g.categoryOf("x.zip") == "One" && g.categoryOf("y.zip").isEmpty() && g.categoryOf("z.zip") == "Two");
    CHECK(g.isCollapsed("a") && g.isCollapsed("b"));
  }

  // switching instance writes the old one and reads the new one
  const QString one = newFolder();
  const QString two = newFolder();
  {
    DownloadGroups g;
    g.setInstanceFolder(one);
    g.addCategory("InOne");
    g.setInstanceFolder(two);
    CHECK(g.categories().isEmpty());
    CHECK(sidecar(one).value("categories").toArray().size() == 1);
    g.addCategory("InTwo");
    g.setInstanceFolder(one);
    CHECK(g.categories() == QStringList({"InOne"}));
  }

  // a folder that isn't there: nothing is saved, no crash
  {
    DownloadGroups g;
    g.setInstanceFolder(g_root + "/does/not/exist");
    g.addCategory("Lost");
    g.flush();
    CHECK(g.hasCategory("Lost") && !QFileInfo::exists(g_root + "/does/not/exist/downloadgroups.json"));
  }
  // no folder at all
  {
    DownloadGroups g;
    g.addCategory("Floating");
    g.flush();
    CHECK(g.hasCategory("Floating"));
    g.refreshLists();
    CHECK(g.listOf(1, 2, "x.zip").isEmpty());
  }

  // a burst of changes is one write, after the timer
  {
    const QString timed = newFolder();
    DownloadGroups g;
    g.setInstanceFolder(timed);
    g.addCategory("Timed");
    CHECK(!QFileInfo::exists(timed + "/downloadgroups.json"));
    QElapsedTimer wait;
    wait.start();
    while (wait.elapsed() < 2000 && !QFileInfo::exists(timed + "/downloadgroups.json")) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    CHECK(QFileInfo::exists(timed + "/downloadgroups.json"));
  }
}

void testLists()
{
  const QString folder = newFolder();
  DownloadGroups g;
  g.setInstanceFolder(folder);

  g.refreshLists();  // no collections folder
  CHECK(g.listOf(1, 2, "a.zip").isEmpty());

  put(folder + "/collections/old.json",
      collection("Old Pack", "old", QJsonArray{QJsonObject{{"modId", 10}, {"fileId", 100}},
                                              QJsonObject{{"modId", 11}, {"fileId", 110},
                                                          {"archive", "C:/dl/Shared.zip"}},
                                              QJsonObject{{"archive", "Plain.7z"}}}));
  put(folder + "/collections/new.json",
      collection("  New Pack  ", "new",
                 QJsonArray{QJsonObject{{"modId", 11}, {"fileId", 110}}}));
  put(folder + "/collections/slugonly.json",
      collection("", "slug-name", QJsonArray{QJsonObject{{"modId", 12}, {"fileId", 120}}}));
  put(folder + "/collections/nameless.json",
      collection("", "", QJsonArray{QJsonObject{{"modId", 13}, {"fileId", 130}}}));
  put(folder + "/collections/pending.json",
      collection("Pending", "pending", QJsonArray{QJsonObject{{"modId", 14}, {"fileId", 140}}}));
  put(folder + "/collections/broken.json", "not json at all");
  put(folder + "/collections/readme.txt", "x");
  const QDateTime base = QDateTime::currentDateTime().addDays(-1);
  for (const auto& [name, time] : {std::pair<QString, QDateTime>{"old", base},
                                    std::pair<QString, QDateTime>{"new", base.addSecs(60)}}) {
    QFile f(folder + "/collections/" + name + ".json");
    if (f.open(QIODevice::ReadWrite)) {
      f.setFileTime(time, QFileDevice::FileModificationTime);
    }
  }

  g.refreshLists();
  CHECK(g.listOf(10, 100, "x.zip") == "Old Pack");
  CHECK(g.listOf(11, 110, "x.zip") == "New Pack");  // the newest collection wins
  CHECK(g.listOf(12, 120, "x.zip") == "slug-name");
  CHECK(g.listOf(13, 130, "x.zip").isEmpty());      // no name, no slug
  CHECK(g.listOf(14, 140, "x.zip").isEmpty());      // pending.json is not a saved collection
  CHECK(g.listOf(0, 0, "plain.7Z") == "Old Pack");  // by archive name, without case, folders dropped
  CHECK(g.listOf(0, 110, "shared.zip") == "Old Pack");
  CHECK(g.listOf(99, 99, "nothing.zip").isEmpty());
  CHECK(g.listOf(-1, 5, "nothing.zip").isEmpty());

  // unchanged: not read again; a new collection is
  g.refreshLists();
  put(folder + "/collections/later.json",
      collection("Later", "later", QJsonArray{QJsonObject{{"modId", 20}, {"fileId", 200}}}));
  CHECK(g.listOf(20, 200, "x.zip").isEmpty());
  g.refreshLists();
  CHECK(g.listOf(20, 200, "x.zip") == "Later");
  QFile::remove(folder + "/collections/later.json");
  g.refreshLists();
  CHECK(g.listOf(20, 200, "x.zip").isEmpty());
}
void testMoreGroups()
{
  // no instance folder: nothing to read or write
  {
    DownloadGroups g;
    g.setInstanceFolder(newFolder());
    g.setInstanceFolder(QString());  // away from it again: nothing to load
    CHECK(g.grouped() && g.categories().isEmpty());
    CHECK(g.addCategory("Local only"));
    g.flush();
    g.refreshLists();
  }
  // removing a category leaves the other categories' downloads where they are
  {
    DownloadGroups g;
    g.setInstanceFolder(newFolder());
    g.addCategory("One");
    g.addCategory("Two");
    g.setCategory({"a.zip"}, "One");
    g.setCategory({"b.zip", "c.zip"}, "Two");
    g.removeCategory("One");
    CHECK(g.categoryOf("a.zip").isEmpty());
    CHECK(g.categoryOf("b.zip") == "Two" && g.categoryOf("c.zip") == "Two");
  }
  // Same modification time: use the path consistently for ids and names.
  {
    const QString folder = newFolder();
    DownloadGroups g;
    g.setInstanceFolder(folder);
    const QDateTime base = QDateTime::fromSecsSinceEpoch(1780000000);
    for (const QString& name : {QString("abc"), QString("xyz")}) {
      const QString path = folder + "/collections/" + name + ".json";
      put(path, collection(name, name, QJsonArray{QJsonObject{
                    {"modId", 9}, {"fileId", 3}, {"archive", "tie.zip"}}}));
      QFile f(path);
      CHECK(f.open(QIODevice::ReadWrite));
      CHECK(f.setFileTime(base, QFileDevice::FileModificationTime));
    }
    g.refreshLists();
    CHECK(g.listOf(9, 3, "x.zip") == "xyz");
    CHECK(g.listOf(0, 0, "tie.zip") == "xyz");
  }
  // a collection list another program holds open is skipped, the rest are read
  {
    const QString folder = newFolder();
    put(folder + "/collections/open.json",
        collection("Open", "open", QJsonArray{QJsonObject{{"modId", 1}, {"fileId", 10}}}));
    put(folder + "/collections/held.json",
        collection("Held", "held", QJsonArray{QJsonObject{{"modId", 2}, {"fileId", 20}}}));
    const HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(folder + "/collections/held.json").toStdWString().c_str(),
        GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    DownloadGroups g;
    g.setInstanceFolder(folder);
    g.refreshLists();
    CHECK(g.listOf(1, 10, "x.zip") == "Open");
    CHECK(held == INVALID_HANDLE_VALUE || g.listOf(2, 20, "x.zip").isEmpty());
    if (held != INVALID_HANDLE_VALUE) {
      ::CloseHandle(held);
      g.refreshLists();
      CHECK(g.listOf(2, 20, "x.zip") == "Held");
      CHECK(g.listOf(1, 10, "x.zip") == "Open");
    }
  }
}

}  // namespace

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  g_root = argc > 1 ? QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[1]))
                    : QDir::tempPath() + "/mo2r-downloadgroups-test";
  QDir(g_root).removeRecursively();
  QDir().mkpath(g_root);

  testCategories();
  testSidecar();
  testLists();
  testMoreGroups();
  std::printf("downloadgroups_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
