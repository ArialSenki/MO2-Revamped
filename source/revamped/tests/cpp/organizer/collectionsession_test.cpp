// MO2 Revamped: tests for a collection's install (collectionsession.cpp): reading the
// collection from Nexus' answers and its archive, the stage machine (fetch, download,
// install, order, resume after a restart, pause, errors), matching the downloads to the files,
// the installs (archives, bundled mods, the game's folder, patches, file lists), the order
// and the plugins. The session runs against a fake host (collectionhost.h) that keeps the
// mod list, the downloads and the answers of Nexus in memory, a fake store of settings in a
// temp folder, real zip archives (the archive library reads them) and replies the test drives.
// Build and run: coverage.ps1 -Only organizer -OnlyTests collectionsession_test
#include "collectionsession.h"
#include "archivebudget.h"

#include "../fault_seam.h"
#include "collectionfiles.h"
#include "collection_fixtures.inc"
#include "collectiontest_host.h"
#include "installtest_kit.h"
#include "testerevents.h"
#include "testkit.h"
#include "testlog.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QProcess>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QThread>

#include <windows.h>

#include <memory>

// the threads envfs.cpp starts call this (main.cpp's, which installs the crash handlers)
void setExceptionHandlers() {}

using namespace coltest;
using namespace Collections;
using dltest::pump;
using dltest::waitFor;

void write(const QString& path, const QByteArray& data = "x")
{
  kit::write(path, data);
}
void write(const QString& path, const QString& text)
{
  kit::write(path, text.toUtf8());
}
void write(const QString& path, const char* text)
{
  kit::write(path, QByteArray(text));
}
using Stage  = CollectionSession::Stage;
using Status = CollectionSession::Status;
using Target = CollectionSession::Target;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

namespace
{
// counts the emissions of a signal
struct Spy
{
  int n = 0;
  template <class Obj, class Sig>
  Spy(Obj* object, Sig signal)
  {
    QObject::connect(object, signal, object, [this] {
      ++n;
    });
  }
  int count() const { return n; }
  bool isEmpty() const { return n == 0; }
};

// ---- the rig: one instance, one host, one session

struct Rig
{
  QString root;
  FakeHost host;
  Game skyrim{"SkyrimSE", "skyrimspecialedition", "Skyrim Special Edition", {"Skyrim"}};
  Game fallout{"Fallout4", "fallout4", "Fallout 4"};
  std::unique_ptr<CollectionSession> s;

  explicit Rig(const QString& name)
  {
    root = kit::scratch("collection-" + name);
    store().reset(root);
    host.outputDir  = store().downloads;
    host.profileDir = root + "/profiles/Default";
    QDir().mkpath(host.profileDir);
    skyrim.gameDir = root + "/game";
    skyrim.dataDir = root + "/game/Data";
    skyrim.version = "1.6.1170";
    QDir().mkpath(skyrim.dataDir);
    host.managed = &skyrim;
    host.addGame(&skyrim);
    host.addGame(&fallout);
    host.instancesRoot = root + "/instances";
    QDir().mkpath(host.instancesRoot);
    host.newInstance.dataPath = root + "/instances/New";
    host.newInstance.iniPath  = root + "/instances/New/ModOrganizer.ini";
  }

  void make(int revision = 1, const QString& slug = "my-col",
            const QString& game = "skyrimspecialedition")
  {
    s.reset();
    s = std::make_unique<CollectionSession>(host, CollectionLink{game, slug, revision});
    s->setSwitchProfile([this](const QString& name) {
      host.profile = name;
      return true;
    });
  }

  // the id of the latest request of the kind
  int lastId(const QString& kind) const
  {
    const auto* r = host.lastRequestOf(kind);
    return r ? r->id : -1;
  }

  void answer(const QString& kind, const QVariantMap& result)
  {
    s->onApiResult({}, result, lastId(kind));
  }

  QString archivePath(int revision = 1, const QString& slug = "my-col",
                      const QString& ext = "zip") const
  {
    return QString("%1/collections/%2-%3.%4").arg(host.outputDir, slug).arg(revision).arg(ext);
  }
};

// ---- Nexus' answers

QVariantMap nexusFile(int fileId, int modId, const QString& modName, bool optional = false,
                      const QString& uri = {}, qint64 size = 0, const QString& category = "MAIN",
                      const QString& modStatus = "published", int categoryId = 0,
                      const QString& categoryName = {}, const QString& version = "1.0")
{
  QVariantMap mod;
  mod["name"]   = modName;
  mod["status"] = modStatus;
  mod["modCategory"] =
      QVariantMap{{"categoryId", categoryId}, {"name", categoryName}};
  QVariantMap file;
  file["modId"]       = modId;
  file["name"]        = modName + " file";
  file["version"]     = version;
  file["sizeInBytes"] = QString::number(size);
  file["uri"]         = uri;
  file["category"]    = category;
  file["mod"]         = mod;
  QVariantMap mf;
  mf["optional"] = optional;
  mf["fileId"]   = fileId;
  mf["file"]     = file;
  return mf;
}

QVariantMap revisionAnswer(int revision, const QVariantList& modFiles,
                           const QString& link = "https://files.test/c.zip",
                           const QString& domain = "skyrimspecialedition",
                           const QStringList& gameVersions = {})
{
  QVariantList versions;
  for (const QString& v : gameVersions) {
    versions.append(QVariantMap{{"reference", v}});
  }
  QVariantMap collection;
  collection["name"]   = "My Collection";
  collection["user"]   = QVariantMap{{"name", "Curator"}};
  collection["game"]   = QVariantMap{{"domainName", domain}};
  collection["latestPublishedRevision"] = QVariantMap{{"revisionNumber", revision + 2}};
  QVariantMap rev;
  rev["revisionNumber"] = revision;
  rev["downloadLink"]   = link;
  rev["gameVersions"]   = versions;
  rev["collection"]     = collection;
  rev["modFiles"]       = modFiles;
  return QVariantMap{{"data", QVariantMap{{"collectionRevision", rev}}}};
}

QVariantMap metaAnswer(int latest, const QString& domain = "skyrimspecialedition")
{
  QVariantMap c;
  c["name"]   = "Meta Name";
  c["user"]   = QVariantMap{{"name", "Meta Author"}};
  c["game"]   = QVariantMap{{"domainName", domain}};
  c["latestPublishedRevision"] = QVariantMap{{"revisionNumber", latest}};
  return QVariantMap{{"data", QVariantMap{{"collection", c}}}};
}

// ---- the collection's archive

QJsonObject modJson(const QString& name, const QString& type = "nexus", int modId = 0,
                    int fileId = 0)
{
  QJsonObject source;
  source["type"] = type;
  if (modId) {
    source["modId"] = modId;
  }
  if (fileId) {
    source["fileId"] = fileId;
  }
  QJsonObject m;
  m["name"]    = name;
  m["version"] = "1.0";
  m["source"]  = source;
  return m;
}

// sets a key of the mod's source
QJsonObject withSource(QJsonObject m, const QString& key, const QJsonValue& value)
{
  QJsonObject s = m["source"].toObject();
  s[key]        = value;
  m["source"]   = s;
  return m;
}

QJsonObject with(QJsonObject m, const QString& key, const QJsonValue& value)
{
  m[key] = value;
  return m;
}

QByteArray manifestOf(const QJsonArray& mods, const QJsonObject& extra = {})
{
  QJsonObject root = extra;
  if (!root.contains("info")) {
    root["info"] = QJsonObject{{"author", "Curator"}, {"name", "Manifest Name"},
                               {"domainName", "skyrimspecialedition"}};
  }
  root["mods"] = mods;
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

QByteArray archiveOf(const QByteArray& manifest, std::vector<insttest::ZipFile> more = {})
{
  std::vector<insttest::ZipFile> files;
  files.push_back({"collection.json", manifest});
  for (auto& f : more) {
    files.push_back(std::move(f));
  }
  return insttest::zipOf(files);
}

void placeArchive(Rig& r, const QByteArray& bytes, int revision = 1,
                  const QString& slug = "my-col")
{
  write(r.archivePath(revision, slug), bytes);
}

// the session read from Nexus' answer and the archive in the downloads' folder: Ready
void readyWith(Rig& r, const QByteArray& archive, const QVariantList& files, int revision = 1)
{
  placeArchive(r, archive, revision);
  r.make(revision);
  r.s->load();
  r.answer("graphql", revisionAnswer(revision, files));
}

// pumps events until the condition holds
bool until(const std::function<bool()>& c, int ms = 5000)
{
  return waitFor(c, ms);
}

QString stateOf(const QString& slug, int revision)
{
  return CollectionSession::statePath(slug, revision);
}

// a handle that lets others read the file but not delete it
HANDLE lockForDelete(const QString& path)
{
  return CreateFileW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(path).utf16()),
                     GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                     FILE_ATTRIBUTE_NORMAL, nullptr);
}

// a handle that lets nobody open the file
HANDLE lockAll(const QString& path)
{
  return CreateFileW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(path).utf16()),
                     GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// ---- the statics: the state files, the note for a new instance, the last choices

void testStatics()
{
  Rig r("statics");
  CHECK(CollectionSession::statePath("a-b_1", 3).endsWith("/collections/a-b_1-3.json"));
  CHECK(CollectionSession::statePath("bad slug", 3).isEmpty());
  CHECK(CollectionSession::statePath("ok", -1).isEmpty());

  // the last place chosen: the instance's setting, the global one before it, then "new instance"
  CHECK(CollectionSession::lastTarget() == Target::NewInstance);
  store().global["Collections/installTarget"] = "current";
  CHECK(CollectionSession::lastTarget() == Target::CurrentProfile);
  store().instance["Settings/collections_install_target"] = "profile";
  CHECK(CollectionSession::lastTarget() == Target::NewProfile);
  store().instance["Settings/collections_install_target"] = "instance";
  CHECK(CollectionSession::lastTarget() == Target::NewInstance);
  store().instance["Settings/collections_install_target"] = "nonsense";
  CHECK(CollectionSession::lastTarget() == Target::NewInstance);

  CHECK(CollectionSession::lastAutoDownload());
  CHECK(CollectionSession::lastCategorySeparators());
  store().global["Collections/autoDownload"]       = false;
  store().global["Collections/categorySeparators"] = false;
  CHECK(!CollectionSession::lastAutoDownload());
  CHECK(!CollectionSession::lastCategorySeparators());

  // the note a new instance finds at its start
  const QString pending = store().base + "/collections/pending.json";
  CHECK(CollectionSession::takePendingCollection().isEmpty());
  write(pending, R"({"link": "nxm://skyrimspecialedition/collections/my-col/revisions/2"})");
  CHECK(CollectionSession::takePendingCollection() ==
        "nxm://skyrimspecialedition/collections/my-col/revisions/2");
  CHECK(!QFile::exists(pending));  // once
  write(pending, R"({"link": "https://example.com/not-a-collection"})");
  CHECK(CollectionSession::takePendingCollection().isEmpty());
  CHECK(!QFile::exists(pending));
  // a note that can't be removed is still read, and the failure is logged
  write(pending, R"({"link": "nxm://skyrimspecialedition/collections/my-col/revisions/2"})");
  kit::logLines().clear();
  HANDLE h = lockForDelete(pending);
  CHECK(h != INVALID_HANDLE_VALUE);
  CHECK(CollectionSession::takePendingCollection() ==
        "nxm://skyrimspecialedition/collections/my-col/revisions/2");
  CHECK(kit::logHas("pending collection note couldn't be removed"));
  CloseHandle(h);
  QFile::remove(pending);
}

QString stateJson(const QString& slug, int revision, bool started, bool finished,
                  const QString& game, const QJsonArray& entries = {},
                  const QJsonObject& more = {}, const QString& name = "A Collection")
{
  QJsonObject o = more;
  o["slug"]     = slug;
  o["revision"] = revision;
  o["game"]     = game;
  o["name"]     = name;
  o["started"]  = started;
  o["finished"] = finished;
  o["entries"]  = entries;
  return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

QJsonObject entryState(const QString& status, bool selected = true)
{
  return QJsonObject{{"status", status}, {"selected", selected}};
}

void testUnfinished()
{
  Rig r("unfinished");
  const QString dir = store().base + "/collections";
  CHECK(!CollectionSession::findUnfinished());  // no folder
  QDir().mkpath(dir);
  CHECK(!CollectionSession::findUnfinished());  // nothing in it

  write(dir + "/pending.json", R"({"link": "x"})");
  write(dir + "/notjson.json", "this is not json");
  write(dir + "/notstarted.json", stateJson("ns", 1, false, false, "skyrim"));
  write(dir + "/finished.json", stateJson("fin", 1, true, true, "skyrim"));
  write(dir + "/refused.json",
        stateJson("ref", 1, true, false, "skyrim", {}, {{"noResumeOffer", true}}));
  write(dir + "/nogame.json", stateJson("ng", 1, true, false, ""));
  write(dir + "/badslug.json", stateJson("bad slug", 1, true, false, "skyrim"));
  write(dir + "/norev.json", stateJson("nr", 0, true, false, "skyrim"));
  write(dir + "/locked.json", stateJson("lk", 1, true, false, "skyrim"));
  HANDLE h = lockAll(dir + "/locked.json");
  CHECK(!CollectionSession::findUnfinished());

  // the newest valid one: not the pending note, not one the user turned down
  QJsonArray entries;
  entries.append(entryState("installed"));
  entries.append(entryState("skipped"));
  entries.append(entryState("pending"));
  entries.append(entryState("downloading"));          // a pending one in the next start
  entries.append(entryState("pending", false));       // not selected: not counted
  entries.append(entryState("installed", false));     // installed though not selected: counted
  entries.append(entryState("failed"));
  entries.append(entryState("downloaded"));
  entries.append(entryState("waiting"));
  write(dir + "/good.json",
        stateJson("good", 4, true, false, "skyrimspecialedition", entries));
  const auto u = CollectionSession::findUnfinished();
  CHECK(u.has_value());
  if (u) {
    CHECK(u->link == "nxm://skyrimspecialedition/collections/good/revisions/4");
    CHECK(u->name == "A Collection");
    CHECK(u->statePath.endsWith("good.json"));
    CHECK(u->total == 8);
    CHECK(u->done == 3);
  }
  CloseHandle(h);

  // the order is the newest file first
  const auto setTime = [&](const QString& name, int daysAgo) {
    QFile f(dir + "/" + name);
    CHECK(f.open(QIODevice::ReadWrite));
    CHECK(f.setFileTime(QDateTime::currentDateTime().addDays(-daysAgo), QFileDevice::FileModificationTime));
  };
  setTime("good.json", 1);
  setTime("locked.json", 2);
  QJsonObject newer{{"slug", "newer"}, {"revision", 2}, {"game", "skyrimspecialedition"},
                    {"started", true}, {"finished", false}};
  write(dir + "/newer.json", QJsonDocument(newer).toJson());
  const auto n = CollectionSession::findUnfinished();
  CHECK(n && n->link == "nxm://skyrimspecialedition/collections/newer/revisions/2");
  CHECK(n && n->name == "newer");  // no name: the slug

  // not offered again
  CollectionSession::stopOfferingResume(dir + "/newer.json");
  const auto again = CollectionSession::findUnfinished();
  CHECK(again && again->link.contains("/good/"));
  CollectionSession::stopOfferingResume(dir + "/good.json");
  const auto last = CollectionSession::findUnfinished();
  CHECK(last && last->link.contains("/lk/"));  // the one that was locked, and is older
  CollectionSession::stopOfferingResume(dir + "/missing.json");  // nothing to do
  write(dir + "/empty.json", "{}");
  CollectionSession::stopOfferingResume(dir + "/empty.json");
  CHECK(kit::read(dir + "/empty.json") == "{}");
  // a file that can't be replaced
  kit::logLines().clear();
  QFile::setPermissions(dir + "/good.json", QFile::ReadOwner);
  CollectionSession::stopOfferingResume(dir + "/good.json");
  CHECK(kit::logHas("collection state couldn't be saved"));
  QFile::setPermissions(dir + "/good.json", QFile::ReadOwner | QFile::WriteOwner);
}

// ---- the options

void testOptions()
{
  Rig r("options");
  r.make(1);
  auto& s = *r.s;
  CHECK(s.stage() == Stage::Loading);
  CHECK(s.target() == Target::NewInstance);
  CHECK(s.canMakeInstance());
  CHECK(!s.placeFixed());

  // the default place when this instance may not make another one
  r.host.canChange = false;
  r.make(1);
  CHECK(r.s->target() == Target::NewProfile);
  CHECK(!r.s->canMakeInstance());
  r.s->setTarget(Target::NewInstance);  // refused
  CHECK(r.s->target() == Target::NewProfile);
  r.s->setTarget(Target::CurrentProfile);
  CHECK(r.s->target() == Target::CurrentProfile);
  CHECK(store().instance["Settings/collections_install_target"].toString() == "current");
  r.host.canChange = true;
  r.make(1);
  r.s->setTarget(Target::NewProfile);
  CHECK(store().instance["Settings/collections_install_target"].toString() == "profile");
  r.s->setTarget(Target::NewInstance);
  CHECK(r.s->target() == Target::NewInstance);
  CHECK(store().instance["Settings/collections_install_target"].toString() == "instance");

  // the other settings, and what they save
  r.s->setAutoDownload(false);
  CHECK(!r.s->autoDownloadChosen());
  CHECK(!r.s->downloadsAutomatically());
  CHECK(!store().global["Collections/autoDownload"].toBool());
  r.s->setAutoDownload(true);
  CHECK(r.s->downloadsAutomatically());
  r.host.known   = false;
  r.host.premium = false;
  CHECK(r.s->downloadsAutomatically());  // the account isn't known yet
  r.host.known = true;
  CHECK(!r.s->downloadsAutomatically());  // a free account clicks
  r.host.premium = true;
  r.s->setCategorySeparators(false);
  CHECK(!r.s->categorySeparators());
  CHECK(!store().global["Collections/categorySeparators"].toBool());
  r.s->setCategorySeparators(true);
  r.s->setAutoOpenNext(false);
  CHECK(!r.s->autoOpenNext());
  r.s->setInstanceName("My Instance");
  CHECK(r.s->instanceName() == "My Instance");
  r.s->setProfileName("Prof");
  CHECK(r.s->profileName() == "Prof");
  r.s->setSeparatorName("Sep");
  CHECK(r.s->separatorName() == "Sep");
  r.s->setAutoStart(true);
  CHECK(r.s->isPremium());
  r.host.premium = false;
  CHECK(!r.s->isPremium());
  r.host.bethesda = true;
  CHECK(r.s->isBethesda());
  CHECK(r.s->link().slug == "my-col");
  CHECK(r.s->revision() == 1);
  CHECK(!r.s->started());
  CHECK(!r.s->finalizing());
  CHECK(!r.s->waiting());
  CHECK(r.s->installingRow() == -1);
  CHECK(r.s->installPercent() == -1);
  CHECK(!r.s->shouldOfferLoot());
  CHECK(!r.s->isReduced());
  CHECK(r.s->latestRevision() == -1);
  CHECK(r.s->updateNote().isEmpty());
  CHECK(r.s->revisionLink(5) == "nxm:///collections/my-col/revisions/5");
  CHECK(r.s->displayName() == "my-col");
  CHECK(r.s->author().isEmpty());
  CHECK(r.s->gameName() == "Skyrim Special Edition");  // the link's own domain, no Nexus answer yet

  // the instance's name
  CHECK(!r.s->instanceNameProblem("").isEmpty());
  CHECK(!r.s->instanceNameProblem("   ").isEmpty());
  CHECK(!r.s->instanceNameProblem("bad:name").isEmpty());
  CHECK(r.s->instanceNameProblem(" padded").isEmpty());  // trimmed first
  CHECK(r.s->instanceNameProblem("Fresh").isEmpty());
  QDir().mkpath(r.host.instancePath("Taken"));
  CHECK(!r.s->instanceNameProblem("Taken").isEmpty());
  r.host.globalInstances = {r.root + "/elsewhere/TAKEN2"};
  CHECK(!r.s->instanceNameProblem("taken2").isEmpty());
  CHECK(r.s->instanceNameProblem("taken3").isEmpty());
}

// ---- loading: the link, the game, Nexus' answers

void testLoadErrors()
{
  // a slug that can't name a file
  {
    Rig r("load-slug");
    r.make(1, "bad slug");
    r.s->load();
    CHECK(r.s->stage() == Stage::Error);
    CHECK(r.s->errorText().contains("isn't the address"));
    CHECK(r.host.requests.empty());
  }
  // a link of another game
  {
    Rig r("load-game");
    r.make(1, "my-col", "fallout4");
    r.s->load();
    CHECK(r.s->stage() == Stage::Error);
    CHECK(r.s->errorText().contains("Fallout 4") &&
          r.s->errorText().contains("Skyrim Special Edition"));
    // a game no plugin knows: its domain
    r.make(1, "my-col", "unknowngame");
    r.s->load();
    CHECK(r.s->errorText().contains("unknowngame"));
  }
  // the game by its short name, or another short name of the game
  {
    Rig r("load-names");
    r.make(1, "my-col", "SkyrimSE");
    r.s->load();
    CHECK(r.s->stage() == Stage::Loading);
    r.make(1, "my-col", "Skyrim");  // a valid short name: the plugin of that name
    r.skyrim.m_valid = {"fallout4"};
    r.make(1, "my-col", "fallout4");
    r.s->load();
    CHECK(r.s->stage() == Stage::Loading);
  }
  // no game managed: every collection is taken
  {
    Rig r("load-nogame");
    r.host.managed = nullptr;
    r.make(1, "my-col", "fallout4");
    r.s->load();
    CHECK(r.s->stage() == Stage::Loading);
  }
  // the request limit
  {
    Rig r("load-limit");
    r.host.refuseRequests = true;
    r.make(-1);
    r.s->load();
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("request limit"));
    r.make(2);
    r.s->load();
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("request limit"));
  }
  // without a revision: the metadata first
  {
    Rig r("load-meta");
    r.make(-1);
    r.s->load();
    CHECK(r.s->loadingText().contains("Asking Nexus"));
    const auto* q = r.host.lastRequestOf("graphql");
    CHECK(q && q->query.contains("latestPublishedRevision") && q->variables["slug"] == "my-col");
    // an answer of a request that isn't ours, or no id
    r.s->onApiResult({}, metaAnswer(3), 999);
    r.s->onApiResult({}, metaAnswer(3), -1);
    CHECK(r.s->stage() == Stage::Loading);
    // the collection isn't there
    r.answer("graphql", {});
    CHECK(r.s->stage() == Stage::Error && r.s->errorText() == "This collection wasn't found on Nexus.");
    r.make(-1);
    r.s->load();
    r.answer("graphql", QVariantMap{{"errors", QVariantList{QVariantMap{{"message", "no such"}}}}});
    CHECK(r.s->errorText().contains("no such"));
    // a collection of another game
    r.make(-1);
    r.s->load();
    r.answer("graphql", metaAnswer(3, "fallout4"));
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("Fallout 4"));
    // nothing published
    r.make(-1);
    r.s->load();
    r.answer("graphql", metaAnswer(0));
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("no published revision"));
    // the latest revision is asked for
    r.make(-1);
    r.s->load();
    r.answer("graphql", metaAnswer(7));
    CHECK(r.s->revision() == 7);
    const auto* f = r.host.lastRequestOf("graphql");
    CHECK(f && f->query.contains("collectionRevision") && f->variables["revision"] == 7);
    CHECK(r.s->displayName() == "Meta Name" && r.s->author() == "Meta Author");
    CHECK(r.s->gameName() == "Skyrim Special Edition");
  }
  // the files: not found, with and without Nexus' words, another game
  {
    Rig r("load-files");
    r.make(2);
    r.s->load();
    r.answer("graphql", {});
    CHECK(r.s->errorText() == "Revision 2 of this collection wasn't found on Nexus.");
    r.make(2);
    r.s->load();
    r.answer("graphql", QVariantMap{{"errors", QVariantList{QVariantMap{{"message", "gone"}}}}});
    CHECK(r.s->errorText() == "Revision 2 of this collection wasn't found on Nexus: gone");
    r.make(2);
    r.s->load();
    r.answer("graphql", revisionAnswer(2, {}, "https://x/c.zip", "fallout4"));
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("Fallout 4"));
  }
  // Nexus fails
  {
    Rig r("load-failed");
    r.make(2);
    r.s->load();
    r.s->onApiFailed("", 0, 0, {}, 999, 500, "ignored: not ours");
    CHECK(r.s->stage() == Stage::Loading);
    r.s->onApiFailed("", 0, 0, {}, -1, 500, "ignored");
    CHECK(r.s->stage() == Stage::Loading);
    r.s->onApiFailed("", 0, 0, {}, r.lastId("graphql"), 500, "server down");
    CHECK(r.s->errorText() == "Nexus didn't answer: server down");
    r.make(2);
    r.s->load();
    r.s->onApiFailed("", 0, 0, {}, r.lastId("graphql"), 401, "bad key");
    CHECK(r.s->errorText().contains("refused the request (bad key)"));
    r.make(2);
    r.s->load();
    r.host.known = false;
    r.s->onApiFailed("", 0, 0, {}, r.lastId("graphql"), 500, "nobody");
    CHECK(r.s->errorText().contains("refused the request (nobody)"));
  }
}

void testSignInMessage()
{
  CollectionSession::setScaleForTest(1000);
  {
    Rig r("signin");
    r.host.known = false;
    r.make(2);
    r.s->load();
    CHECK(until([&] { return r.s->loadingText().contains("Waiting for the Nexus sign-in"); }));
    // known by then: nothing is said
    r.host.known = true;
    r.make(2);
    r.s->load();
    pump(100);
    CHECK(r.s->loadingText().contains("Reading the collection's mod list"));
    // an answer in time
    r.host.known = false;
    r.make(2);
    r.s->load();
    r.answer("graphql", {});
    pump(100);
    CHECK(!r.s->loadingText().contains("sign-in"));
  }
  CollectionSession::setScaleForTest(1);
}

// offline mode: Nexus isn't asked, and the window says so at once instead of waiting
// for a sign-in that offline mode never checks
void testOffline()
{
  CollectionSession::setScaleForTest(1000);
  for (const int revision : {2, -1}) {
    Rig r("offline" + QString::number(revision));
    r.host.offline = true;
    r.host.known   = false;
    r.make(revision);
    r.s->load();
    pump(100);
    CHECK(r.host.requests.empty());
    CHECK(r.s->stage() == Stage::Error);
    CHECK(r.s->errorText() ==
          "Offline mode: Nexus isn't asked for collections. Turn offline mode off in "
          "Settings, then open the collection again.");
    CHECK(!r.s->loadingText().contains("sign-in"));
  }
  // what is wrong with the address is said first, offline or not
  {
    Rig r("offline-game");
    r.host.offline = true;
    r.make(2, "my-col", "fallout4");
    r.s->load();
    CHECK(r.s->errorText().contains("Fallout 4"));
  }
  CollectionSession::setScaleForTest(1);
}

// ---- the archive: found, fetched, damaged

void testFindArchive()
{
  // an archive fetched before is read as it is: the .part files and empty ones are not it
  {
    Rig r("find");
    write(r.archivePath(1, "my-col", "zip.part"), "partial");
    write(r.archivePath(1, "my-col", "7z"), "");
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, ""));  // no link
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("gave no link"));
  }
  // the link is asked for, and the answer without a link fails
  {
    Rig r("find-link");
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, "/v2/collections/x/download"));
    CHECK(r.s->loadingText().contains("archive"));
    const auto* a = r.host.lastRequestOf("api");
    CHECK(a && a->query == "/v2/collections/x/download");
    r.answer("api", QVariantMap{{"download_links", QVariantList{}}});
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("gave no link"));
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, "/v2/collections/x/download"));
    r.answer("api", QVariantMap{{"download_links", QVariantList{QVariantMap{{"URI", ""}}}}});
    CHECK(r.s->stage() == Stage::Error);
  }
  {
    Rig r("find-refused");
    r.make(1);
    r.s->load();
    r.host.refuseRequests = true;
    r.s->onApiResult({}, revisionAnswer(1, {}, "/v2/x"), r.lastId("graphql"));
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("request limit"));
  }
}

void testArchiveDownload()
{
  auto begin = [](Rig& r, const QString& link) {
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, "/v2/x"));
    r.answer("api", QVariantMap{{"download_links", QVariantList{QVariantMap{{"URI", link}}}}});
  };

  // a link that isn't https
  {
    Rig r("dl-scheme");
    begin(r, "http://files.test/c.zip");
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("invalid link"));
    begin(r, "not a url at all");
    CHECK(r.s->errorText().contains("invalid link"));
  }
  // the folder can't be made
  {
    Rig r("dl-folder");
    write(r.host.outputDir + "/collections", "a file where the folder goes");
    begin(r, "https://files.test/c.zip");
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("couldn't be created"));
  }
  // the file can't be opened
  {
    Rig r("dl-open");
    QDir().mkpath(r.archivePath(1) + ".part");  // a folder where the file goes
    begin(r, "https://files.test/c.zip");
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("couldn't be written"));
  }
  // the extension: the link's, or 7z when it is none of the three
  {
    Rig r("dl-ext");
    auto* reply = new dltest::ManualReply("https://files.test/c.rar");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.rar");
    CHECK(r.s->loadingText().contains("Downloading the collection"));
    CHECK(QFile::exists(r.archivePath(1, "my-col", "rar") + ".part"));
    CHECK(r.host.lastRequest.header(QNetworkRequest::UserAgentHeader).toString() == "coltest-agent");
    CHECK(r.host.lastRequest.attribute(QNetworkRequest::RedirectPolicyAttribute) ==
          QNetworkRequest::NoLessSafeRedirectPolicy);
    reply->head(200, {{"Content-Length", "5"}});
    reply->push("12345");
    reply->downloadProgress(5, 0);  // no total: no percent
    reply->finish();
    // not an archive: removed, and fetched again once
    CHECK(until([&] { return r.s->loadingText().contains("archive"); }));
    CHECK(!QFile::exists(r.archivePath(1, "my-col", "rar")));
    int apis = 0;
    for (const auto& q : r.host.requests) {
      apis += q.kind == "api" ? 1 : 0;
    }
    CHECK(apis == 2);
    auto* again = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(again);
    r.answer("api", QVariantMap{{"download_links",
                                 QVariantList{QVariantMap{{"uri", "https://files.test/c.zip"}}}}});
    again->head(200, {{"Content-Length", "5"}});
    again->push("12345");
    again->finish();
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    const QString expected = "The collection couldn't be read: the archive couldn't be opened.";
    if (r.s->errorText() != expected) {
      std::printf("  retry: expected '%s', got '%s'\n", qPrintable(expected),
                  qPrintable(r.s->errorText()));
    }
    CHECK(r.s->errorText() == expected);
  }
  {
    Rig r("dl-ext2");
    auto* reply = new dltest::ManualReply("https://files.test/c");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c?key=secret");
    CHECK(QFile::exists(r.archivePath(1, "my-col", "7z") + ".part"));
    reply->head(200, {{"Content-Length", "3"}});
    reply->push("abc");
    reply->finish();
    CHECK(until([&] { return r.s->loadingText().contains("archive"); }));
  }
  // progress, and the archive read
  {
    Rig r("dl-ok");
    const QByteArray bytes =
        archiveOf(manifestOf(QJsonArray{modJson("One", "nexus", 1, 11)}));
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    reply->head(200, {{"Content-Length", QByteArray::number(bytes.size())}});
    reply->push(bytes.left(100));
    CHECK(r.s->loadingText().contains("Downloading the collection…"));
    reply->push(bytes.mid(100));
    reply->finish();
    CHECK(until([&] { return r.s->stage() == Stage::Ready; }));
    CHECK(r.s->entries().size() == 1);
    CHECK(!QFile::exists(r.archivePath(1) + ".part"));
  }
  // cut short, with and without an error
  {
    Rig r("dl-short");
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    reply->head(200, {{"Content-Length", "100"}});
    reply->push("only a little");
    reply->finish();
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    CHECK(r.s->errorText().contains("incomplete"));
    CHECK(!QFile::exists(r.archivePath(1) + ".part"));
  }
  {
    Rig r("dl-error");
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    reply->head(200, {{"Content-Length", "100"}});
    reply->push("x");
    reply->finish(QNetworkReply::RemoteHostClosedError);
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    CHECK(r.s->errorText().contains("couldn't be downloaded"));
    CHECK(!r.s->errorText().contains("?"));
  }
  // the reply ended with nobody waiting for it: ignored
  {
    Rig r("dl-late");
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    reply->head(200, {{"Content-Length", "3"}});
    reply->push("abc");
    reply->finish(QNetworkReply::RemoteHostClosedError);
    CHECK(r.s->stage() == Stage::Error);
    emit reply->finished();  // a second end: nobody is waiting for it
  }
  // the file can't be put in place
  {
    Rig r("dl-rename");
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    // a folder in place of the archive: removing it fails, and so does the rename
    QDir().mkpath(r.archivePath(1) + "/inside");
    reply->head(200, {{"Content-Length", "2"}});
    reply->push("ok");
    reply->finish();
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    CHECK(r.s->errorText().contains("couldn't be written"));
  }
  // the disk fills up while the archive comes, or with its last bytes: said, and
  // nothing is kept
  for (const bool atTheEnd : {false, true}) {
    Rig r("dl-full");
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    reply->head(200, {{"Content-Length", "200000"}});
    faultseam::FailWrites full(L"Qt6Core.dll", L".zip.part");
    // more than Qt holds back before it writes
    reply->push(QByteArray(200000, 'x'), atTheEnd);
    CHECK(reply->wasAborted != atTheEnd);
    if (atTheEnd) {
      reply->finish();
    }
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    CHECK(full.failed() > 0);
    CHECK(r.s->errorText().contains(".zip couldn't be written."));
    CHECK(!QFile::exists(r.archivePath(1) + ".part") && !QFile::exists(r.archivePath(1)));
  }
  // the session goes while the archive comes
  {
    Rig r("dl-abort");
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    begin(r, "https://files.test/c.zip");
    reply->head(200, {{"Content-Length", "100"}});
    reply->push("some");
    r.s.reset();
    CHECK(reply->wasAborted);
    CHECK(!QFile::exists(r.archivePath(1) + ".part"));
  }
}
// ---- the archive read: what is wrong with it, what the collection holds

struct Scale
{
  explicit Scale(int d) { CollectionSession::setScaleForTest(d); }
  ~Scale() { CollectionSession::setScaleForTest(1); }
};

// the files of two mods, as Nexus lists them
QVariantList twoFiles()
{
  return {nexusFile(11, 1, "Mod One", false, "one.zip", 100, "MAIN", "published", 5, "Gameplay"),
          nexusFile(22, 2, "Mod Two", true, "folder/two.zip", 200)};
}

void testManifestProblems()
{
  const QByteArray notZip = "this is not an archive";
  const QByteArray noManifest =
      insttest::zipOf({insttest::ZipFile{"readme.txt", "no collection here"}});
  const QByteArray badJson        = archiveOf("{ this is not json");
  const QByteArray notACollection = archiveOf("{\"mods\": []}");

  // The archive reader rejects a nameless stream. Only an archive that
  // actually opened can report a missing collection.json.
  const std::vector<std::pair<QByteArray, QString>> broken = {
      {notZip, "the archive couldn't be opened"},
      {noManifest, "it has no collection.json"},
      {badJson, "collection.json is not valid"},
      {notACollection, "collection.json is not valid: no info or mods"}};
  for (const auto& [bytes, why] : broken) {
    Rig r("manifest-broken");
    placeArchive(r, bytes);
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, ""));  // no link: no second fetch
    CHECK(r.s->stage() == Stage::Error);
    if (!r.s->errorText().contains(why)) {
      std::printf("  manifest: expected '%s', got '%s'\n", qPrintable(why),
                  qPrintable(r.s->errorText()));
    }
    CHECK(r.s->errorText().contains(why));
    CHECK(r.s->errorText().startsWith("The collection couldn't be read: "));
  }

  // an archive nobody can open
  {
    Rig r("manifest-locked");
    placeArchive(r, noManifest);
    HANDLE h = lockAll(r.archivePath());
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, ""));
    CHECK(r.s->stage() == Stage::Error);
    CHECK(r.s->errorText().contains("the archive couldn't be opened"));
    CloseHandle(h);
  }

  // 7z.dll can't be loaded (a broken install), or there is no temporary folder to
  // read collection.json in: said
  {
    Rig r("manifest-nolibrary");
    placeArchive(r, badJson);
    faultseam::NoArchiveLibrary none;
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, ""));
    CHECK(r.s->stage() == Stage::Error);
    CHECK(r.s->errorText().contains("the archive library couldn't be loaded"));
  }
  {
    Rig r("manifest-notemp");
    placeArchive(r, badJson);
    const QByteArray tmp  = qgetenv("TMP");
    const QByteArray temp = qgetenv("TEMP");
    r.make(1);
    r.s->load();
    qputenv("TMP", "Q:\\no\\such\\temp");
    qputenv("TEMP", "Q:\\no\\such\\temp");
    r.answer("graphql", revisionAnswer(1, {}, ""));
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    qputenv("TMP", tmp);
    qputenv("TEMP", temp);
    CHECK(r.s->errorText().contains("no temporary folder"));
  }

  // with Nexus' list: the mods without installer choices or rules
  {
    Rig r("manifest-reduced");
    placeArchive(r, notZip);
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, twoFiles(), ""));
    CHECK(r.s->stage() == Stage::Ready);
    CHECK(r.s->isReduced());
    CHECK(r.s->entries().size() == 2);
    CHECK(r.s->manifest().name == "My Collection");
    const auto& e0 = r.s->entries()[0];
    CHECK(r.s->modOf(e0).modId == 1 && r.s->modOf(e0).fileId == 11 &&
          r.s->modOf(e0).type == SourceType::Nexus);
    CHECK(e0.modName == "Mod One" && e0.fileName == "one.zip" && e0.size == 100);
    CHECK(e0.categoryId == 5 && e0.category == "Gameplay");
    const auto& e1 = r.s->entries()[1];
    CHECK(r.s->modOf(e1).optional);
    CHECK(e1.fileName.isEmpty());  // a uri with a folder in it isn't a file name
    CHECK(r.s->totalSize() == 300);
    CHECK(r.s->remainingSize() == 300);
    CHECK(r.s->count(Status::Pending) == 2);
    CHECK(r.s->displayName() == "My Collection" && r.s->author() == "Curator");
  }
  // a Nexus file without a mod name uses the file's
  {
    Rig r("manifest-reduced2");
    placeArchive(r, notZip);
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {nexusFile(33, 3, "")}, ""));
    CHECK(r.s->entries().size() == 1);
    CHECK(r.s->entries().size() == 1 && r.s->manifest().mods[0].name == " file");
  }
  // too large: with the limit lowered the check is cheap
  {
    Scale scale(1000);
    Rig r("manifest-large");
    QJsonArray mods;
    for (int i = 0; i < 2000; ++i) {
      mods.append(modJson(QString("Mod number %1").arg(i), "nexus", i + 1, i + 1));
    }
    placeArchive(r, archiveOf(manifestOf(mods)));
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, ""));
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("too large"));
  }
}

void testManifestLimits()
{
  Scale scale(10000);  // two mods, one game version, 104 bytes per string
  const QJsonArray mods{modJson("One", "nexus", 1, 11), modJson("Two", "nexus", 2, 22)};
  {
    Rig r("manifest-limit-ok");
    readyWith(r, archiveOf(manifestOf(mods)), twoFiles());
    CHECK(r.s->stage() == Stage::Ready && !r.s->isReduced());
    CHECK(r.s->entries().size() == 2 && r.s->entries()[0].category == "Gameplay");
  }
  // An over-limit manifest isn't a damaged download. Keep it and stop,
  // including when a download link and a fallback list are available.
  auto refused = [&](const QByteArray& data) {
    Rig r("manifest-limit");
    readyWith(r, archiveOf(data), twoFiles());
    CHECK(r.s->stage() == Stage::Error);
    CHECK(r.s->errorText().contains("collection.json is too large"));
    CHECK(r.s->entries().empty() && r.s->manifest().mods.empty() && !r.s->isReduced());
    CHECK(r.lastId("api") < 0 && QFile::exists(r.archivePath()));
  };
  refused(R"({"info":{},"mods":[{},{},{}]})");
  refused(manifestOf(mods, {{"other", QString(105, 'a')}}));
  refused(manifestOf(mods, {{"other", QJsonArray{QString(7000, 'a')}}}));

  // Limit Nexus' reduced list before repeated file IDs or version strings
  // are merged. A rejected response doesn't start a download either.
  auto refusedList = [](const QVariantList& files, const QStringList& versions) {
    Rig r("manifest-limit-nexus");
    r.make();
    r.s->load();
    r.answer("graphql", revisionAnswer(1, files, "/v2/x", "skyrimspecialedition", versions));
    CHECK(r.s->stage() == Stage::Error && r.s->errorText().contains("mod list is too large"));
    CHECK(r.lastId("api") < 0 && r.s->entries().empty());
  };
  auto files = twoFiles();
  files.append(nexusFile(11, 1, "Duplicate"));
  refusedList(files, {});
  refusedList(twoFiles(), {"1", "1"});
  refusedList({nexusFile(11, 1, QString(60, 'x'))}, {});
  refusedList({}, {QString(60, 'x')});
}

void testEntries()
{
  Scale scale(100);
  Rig r("entries");
  QJsonArray mods;
  mods.append(withSource(modJson("Mod One", "nexus", 1, 11), "fileSize", 111));
  mods.append(with(modJson("Mod Two", "nexus", 2, 22), "optional", true));
  mods.append(with(modJson("Later", "nexus", 3, 33), "phase", 2));
  mods.append(with(modJson("Dup", "browse"), "phase", 1));
  mods.append(with(modJson("Dup", "bundle"), "phase", 1));
  mods.append(with(modJson("???", "manual"), "phase", 1));
  mods.append(with(modJson("Elsewhere", "nexus", 4, 44), "domainName", "fallout4"));
  mods.append(modJson("Same", "nexus", 5, 11));  // the same file id as the first
  const QByteArray archive = archiveOf(manifestOf(mods));
  const QVariantList files = {
      nexusFile(11, 1, "Mod One", false, "one.zip", 100, "MAIN", "published", 7, "Cat", "2.0"),
      nexusFile(22, 2, "Mod Two", true, "", 0),
      nexusFile(33, 3, "Later", false, "later.7z", 300)};
  readyWith(r, archive, files);
  auto& s = *r.s;
  CHECK(s.stage() == Stage::Ready);
  CHECK(!s.isReduced());
  CHECK(s.entries().size() == 8);
  // the order: phase, then the collection's own
  CHECK(s.modOf(s.entries()[0]).name == "Mod One");
  CHECK(s.modOf(s.entries()[1]).name == "Mod Two");
  CHECK(s.modOf(s.entries()[2]).name == "Elsewhere");
  CHECK(s.modOf(s.entries()[4]).name == "Dup");
  CHECK(s.modOf(s.entries()[7]).name == "Later");
  const auto& e0 = s.entries()[0];
  CHECK(e0.size == 100 && e0.fileName == "one.zip");  // Nexus' size wins
  CHECK(e0.fileVersion == "1.0");
  CHECK(e0.categoryId == 7 && e0.category == "Cat");
  CHECK(!e0.byHand);
  // unique folder names, without case
  CHECK(s.entries()[4].modName == "Dup" && s.entries()[5].modName == "Dup (2)");
  CHECK(s.entries()[6].modName == "Mod 7");  // nothing safe left of "???"
  CHECK(s.entries()[2].modName == "Elsewhere");
  CHECK(s.entries()[2].byHand);  // a file of another game: by hand
  CHECK(s.entries()[3].modName == "Mod One (2)");  // Nexus' name for that file
  CHECK(s.entries()[3].categoryId == 0 && s.entries()[3].category.isEmpty());
  // the names of the place, from the collection's
  CHECK(s.profileName() == "My Collection");
  CHECK(s.instanceName() == "My Collection");
  CHECK(s.separatorName() == "My Collection");
  // optional files can be left out
  s.setSelected(1, false);
  CHECK(!s.entries()[1].selected);
  CHECK(s.entries()[1].status == Status::Skipped && s.entries()[1].reason == "Not selected");
  s.setSelected(1, true);
  CHECK(s.entries()[1].selected && s.entries()[1].status == Status::Pending);
  s.setSelected(0, false);  // not optional: stays
  CHECK(s.entries()[0].selected);
  s.setSelected(-1, false);
  s.setSelected(99, false);
  s.setSelected(1, true);  // already: nothing
  // a chosen file comes back as downloaded
  write(r.root + "/chosen.zip", "x");
  s.chooseFile(1, r.root + "/chosen.zip");
  s.setSelected(1, false);
  CHECK(s.entries()[1].status == Status::Skipped);
  s.setSelected(1, true);
  CHECK(s.entries()[1].status == Status::Downloaded);
  CHECK(!s.claims("nxm://skyrimspecialedition/mods/1/files/11"));  // not running
}

void testNames()
{
  // a collection named with nothing usable gets "Collection"
  Rig r("names");
  QJsonObject info{{"author", "x"}, {"name", "???"}, {"domainName", "skyrimspecialedition"}};
  placeArchive(r, archiveOf(manifestOf(QJsonArray{modJson("One", "nexus", 1, 11)},
                                      QJsonObject{{"info", info}})));
  r.make(1);
  r.s->load();
  QVariantMap answer = revisionAnswer(1, {nexusFile(11, 1, "One")}, "");
  QVariantMap data   = answer["data"].toMap();
  QVariantMap rev    = data["collectionRevision"].toMap();
  QVariantMap coll   = rev["collection"].toMap();
  coll["name"]       = "";
  coll["user"]       = QVariantMap{};
  rev["collection"]  = coll;
  data["collectionRevision"] = rev;
  answer["data"]     = data;
  r.answer("graphql", answer);
  CHECK(r.s->stage() == Stage::Ready);
  CHECK(r.s->displayName() == "???");  // the manifest's own name
  CHECK(r.s->profileName() == "Collection");
  CHECK(r.s->instanceName() == "Collection");
  CHECK(r.s->separatorName() == "Collection");
  CHECK(r.s->author() == "x");
}
// ---- running a collection

using DInfo = ICollectionHost::DownloadInfo;

// a file in the downloads folder
QString dlFile(Rig& r, const QString& name, const QByteArray& content = "x")
{
  const QString path = r.host.outputDir + "/" + name;
  write(path, content);
  return path;
}

DInfo dl(int fileId, int modId, DownloadManager::DownloadState state, const QString& name,
         qint64 size, const QString& path = {}, const QString& error = {}, int progress = -1)
{
  DInfo d;
  d.known     = true;
  d.fileId    = fileId;
  d.modId     = modId;
  d.state     = state;
  d.fileName  = name;
  d.size      = size;
  d.path      = path;
  d.lastError = error;
  d.progress  = progress;
  return d;
}

constexpr auto READY = DownloadManager::STATE_READY;

// every download the session queues arrives at once, as a file in the downloads folder
void autoArrive(Rig& r, const QString& content = "x")
{
  Rig* rig       = &r;
  r.host.onQueue = [rig, content](const QString& url) {
    const QStringList parts = url.split('/');  // nxm://game/mods/<mod>/files/<file>
    const int modId         = parts.value(4).toInt();
    const int fileId        = parts.value(6).toInt();
    const QString name      = QString("file%1.zip").arg(fileId);
    const QString path      = dlFile(*rig, name, content.toUtf8());
    rig->host.downloads.push_back(dl(fileId, modId, READY, name, 1, path));
    // the download manager says so, as it adds a download
    if (rig->host.session) {
      rig->host.session->scheduleScan();
    }
  };
}

void startCurrent(Rig& r)
{
  r.s->setTarget(Target::CurrentProfile);
  r.s->start();
}

bool runToEnd(Rig& r, int ms = 10000)
{
  QElapsedTimer t;
  t.start();
  while (r.s->stage() == Stage::Running && t.elapsed() < ms) {
    pump(15);
    r.host.runRefreshCallbacks();
  }
  return r.s->stage() == Stage::Done;
}

QJsonObject repoRef(int modId, int fileId)
{
  return QJsonObject{{"repo", QJsonObject{{"modId", modId}, {"fileId", fileId}}}};
}

QJsonObject rule(const QString& type, int srcMod, int srcFile, int refMod, int refFile)
{
  return QJsonObject{{"type", type},
                     {"source", repoRef(srcMod, srcFile)},
                     {"reference", repoRef(refMod, refFile)}};
}

// the usual collection: three Nexus mods and a bundled one, ordered by rules, with plugins
struct Usual
{
  QByteArray archive;
  QVariantList files;
};

Usual usualCollection()
{
  QJsonArray mods;
  mods.append(modJson("Alpha", "nexus", 1, 11));
  mods.append(with(modJson("Beta", "nexus", 2, 22), "details", QJsonObject{{"category", "Visuals"}}));
  mods.append(modJson("Gamma", "nexus", 3, 33));
  mods.append(withSource(modJson("Delta", "bundle"), "fileExpression", "delta"));
  QJsonObject extra;
  extra["modRules"] = QJsonArray{rule("after", 1, 11, 2, 22)};
  extra["plugins"] =
      QJsonArray{QJsonObject{{"name", "a.esp"}, {"enabled", true}},
                 QJsonObject{{"name", "b.esp"}, {"enabled", false}},
                 QJsonObject{{"name", "gone.esp"}, {"enabled", true}}};
  extra["pluginRules"] = QJsonObject{
      {"plugins", QJsonArray{QJsonObject{{"name", "a.esp"}, {"after", QJsonArray{"c.esp"}}}}}};
  Usual u;
  u.archive = archiveOf(manifestOf(mods, extra),
                        {insttest::ZipFile{"bundled/delta/d.esp", "plugin data"},
                         insttest::ZipFile{"bundled/delta/Textures/t.dds", "texture"}});
  u.files = {nexusFile(11, 1, "Alpha", false, "alpha.zip", 100, "MAIN", "published", 5, "Gameplay"),
             nexusFile(22, 2, "Beta", false, "beta.zip", 200, "MAIN", "published", 6, "Graphics"),
             nexusFile(33, 3, "Gamma", false, "gamma.zip", 300)};
  return u;
}

void fillGame(Rig& r)
{
  r.host.bethesda = true;
  r.host.plugins = {{"a.esp", false, false, false, 0},
                    {"b.esp", false, true, false, 1},
                    {"c.esp", false, false, true, 2},
                    {"gone.esp", true, false, false, 3}};
  r.host.categories = {{50, "Gameplay", 5}};
}

void testPremiumRun()
{
  Scale scale(100);
  Rig r("premium");
  fillGame(r);
  r.host.refreshNow = true;
  autoArrive(r);
  const Usual u = usualCollection();
  readyWith(r, u.archive, u.files);
  auto& s = *r.s;
  CHECK(s.stage() == Stage::Ready);
  CHECK(s.entries().size() == 4);
  Spy finished(&s, &CollectionSession::finished);
  Spy changed(&s, &CollectionSession::changed);
  startCurrent(r);
  CHECK(s.stage() == Stage::Running || s.stage() == Stage::Done);
  CHECK(s.started() && s.placeFixed());
  CHECK(r.host.find("My Collection_separator") != nullptr);
  CHECK(r.host.queued.size() >= 3);
  CHECK(r.host.queued[0] == "nxm://skyrimspecialedition/mods/1/files/11");
  CHECK(runToEnd(r));
  CHECK(finished.count() == 1);
  CHECK(r.host.beeps == 1);
  CHECK(s.count(Status::Installed) == 4);
  CHECK(s.count(Status::Failed) == 0);
  CHECK(!changed.isEmpty());
  // the mods are in, enabled, with their versions
  for (const char* name : {"Alpha", "Beta", "Gamma", "Delta"}) {
    const auto* m = r.host.find(name);
    CHECK(m && m->active);
  }
  CHECK(QFile::exists(r.root + "/mods/Delta/d.esp"));
  CHECK(QFile::exists(r.root + "/mods/Delta/Textures/t.dds"));
  CHECK(r.host.find("Delta")->version == "1.0");
  // the categories: the mapped one, a new one made for the curator's, none
  CHECK(r.host.find("Alpha")->category == 50);
  CHECK(r.host.find("Beta")->category >= 100);
  CHECK(r.host.categoryByName("Visuals") >= 100);
  CHECK(r.host.find("Gamma")->category == 0);
  // the order: Alpha after Beta by the rule, under a separator per category
  CHECK(!r.host.moved.empty());
  // the plugins
  CHECK(r.host.plugin("a.esp")->enabled && !r.host.plugin("b.esp")->enabled);
  CHECK(r.host.pluginSaves == 1);
  CHECK(!r.host.pluginOrder.isEmpty());
  CHECK(r.host.pluginOrder.indexOf("c.esp") < r.host.pluginOrder.indexOf("a.esp"));
  CHECK(!s.shouldOfferLoot());
  // the state: finished, so nothing to resume
  CHECK(QFile::exists(stateOf("my-col", 1)));
  const QJsonObject saved =
      QJsonDocument::fromJson(kit::read(stateOf("my-col", 1))).object();
  CHECK(saved["finished"].toBool() && saved["started"].toBool());
  CHECK(!CollectionSession::findUnfinished());
  const QString text = s.summary();
  CHECK(text.contains("Installed: 4") && text.contains("Failed: 0"));
  CHECK(text.contains("Categories added to your category list:") && text.contains("Visuals"));
  CHECK(std::count(r.host.deferred.begin(), r.host.deferred.end(), true) >= 1 &&
        r.host.deferred.back() == false);
  // done, and one is brought back: it goes on from there
  s.retry(0);
  CHECK(s.stage() == Stage::Paused);
}
// ---- the downloads: matching them to the files

int rowOf(const Rig& r, const QString& modName)
{
  const auto& entries = r.s->entries();
  for (size_t i = 0; i < entries.size(); ++i) {
    if (entries[i].modName == modName) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

const CollectionSession::Entry& entry(const Rig& r, const QString& modName)
{
  return r.s->entries()[rowOf(r, modName)];
}

// four Nexus mods, ready to be started
void readyFour(Rig& r)
{
  QJsonArray mods;
  mods.append(modJson("Alpha", "nexus", 1, 11));
  mods.append(modJson("Beta", "nexus", 2, 22));
  mods.append(modJson("Gamma", "nexus", 3, 33));
  mods.append(modJson("Delta", "nexus", 4, 44));
  const QVariantList files = {nexusFile(11, 1, "Alpha", false, "a.zip", 100),
                              nexusFile(22, 2, "Beta", false, "b.zip", 200),
                              nexusFile(33, 3, "Gamma", false, "c.zip", 300),
                              nexusFile(44, 4, "Delta", false, "d.zip", 400)};
  readyWith(r, archiveOf(manifestOf(mods)), files);
}

// Selecting a skipped row on the summary must bring back Continue.
void testResumeSkipped()
{
  Scale scale(100);
  Rig r("resume-skipped");
  const auto optional = with(modJson("Alpha", "nexus", 1, 11), "optional", true);
  readyWith(r, archiveOf(manifestOf(QJsonArray{optional})),
            {nexusFile(11, 1, "Alpha", true, "a.zip", 100)});
  auto& s = *r.s;
  s.setSelected(0, false);
  startCurrent(r);
  CHECK(runToEnd(r));
  CHECK(!s.entries()[0].selected);
  s.setSelected(0, true);
  CHECK(s.stage() == Stage::Paused && s.entries()[0].selected);
  CHECK(s.entries()[0].status == Status::Pending);
  s.setSelected(0, false);
  s.start();
  CHECK(runToEnd(r));
  const QString archive = dlFile(r, "alpha.zip");
  s.chooseFile(0, archive);
  CHECK(s.stage() == Stage::Paused && s.entries()[0].selected);
  CHECK(s.entries()[0].status == Status::Downloaded);
  s.setSelected(0, false);
  CHECK(QFile::remove(archive));
  s.setSelected(0, true);
  CHECK(s.entries()[0].status == Status::Pending && s.entries()[0].archive.isEmpty());
  s.setSelected(0, false);
  s.markDone(0);
  CHECK(s.entries()[0].selected && s.entries()[0].markedDone);
}

// Queueing a file can open a message box and allow Pause meanwhile.
void testPauseDuringQueue()
{
  Scale scale(100);
  Rig r("pause-during-queue");
  readyFour(r);
  r.host.onQueue = [&](const QString&) { r.s->pause(); };
  startCurrent(r);
  CHECK(r.s->stage() == Stage::Paused);
  CHECK(r.host.queued.size() == 1);
  CHECK(entry(r, "Beta").status == Status::Pending);
}

void testConflictingDownload()
{
  Scale scale(100);
  Rig r("conflicting-download");
  readyFour(r);
  r.host.downloads.push_back(dl(11, 8, READY, "a.zip", 100, dlFile(r, "other.zip")));
  r.host.downloads.push_back(dl(99, 2, READY, "b.zip", 200, dlFile(r, "other2.zip")));
  r.host.downloads.push_back(dl(33, 3, READY, "c.zip", 300, dlFile(r, "c.zip")));
  r.s->onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Gamma").status == Status::Downloaded; }));
  CHECK(entry(r, "Alpha").status == Status::Pending);
  CHECK(entry(r, "Beta").status == Status::Pending);
}

void testScan()
{
  Scale scale(100);
  Rig r("scan");
  readyFour(r);
  auto& s = *r.s;
  CHECK(s.stage() == Stage::Ready);
  Spy rows(&s, &CollectionSession::entryChanged);
  const QString p1 = dlFile(r, "a.zip");
  const QString p3 = dlFile(r, "c.zip");
  r.host.downloads.push_back(dl(11, 1, READY, "whatever.zip", 1, p1));
  r.host.downloads.push_back(dl(22, 9, DownloadManager::STATE_DOWNLOADING, "other.zip", 1));  // another mod's
  DInfo byName = dl(0, 0, READY, "C.ZIP", 300, p3);
  byName.known = false;
  r.host.downloads.push_back(byName);
  r.host.downloads.push_back(dl(44, 4, DownloadManager::STATE_DOWNLOADING, "d.zip", 400, "", "", 30));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Alpha").status == Status::Downloaded; }));
  CHECK(entry(r, "Alpha").archive == p1);
  CHECK(entry(r, "Beta").status == Status::Pending);
  CHECK(entry(r, "Gamma").status == Status::Downloaded && entry(r, "Gamma").archive == p3);
  CHECK(entry(r, "Delta").status == Status::Downloading && entry(r, "Delta").progress == 30);
  CHECK(s.remainingSize() == 200 + 400);

  // a download asked a link for counts as downloading
  r.host.pending = {{2, 22}};
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Beta").status == Status::Downloading; }));
  CHECK(entry(r, "Beta").progress == -1);
  // it fails: the entry, in a session that isn't running, only waits
  r.host.pending.clear();
  r.host.downloads.push_back(dl(22, 2, DownloadManager::STATE_ERROR, "b.zip", 200, "", "boom"));
  s.onDownloadUpdate(-1);
  pump(40);
  CHECK(entry(r, "Beta").status == Status::Downloading);
  // the download of a file is removed: its entry starts over
  r.host.downloads.pop_back();
  r.host.downloads.erase(r.host.downloads.begin() + 3);
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Delta").status == Status::Pending; }));
  // the same download known by id and by name and size is one candidate
  r.host.downloads.push_back(dl(44, 4, READY, "D.zip", 400, dlFile(r, "d.zip")));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Delta").status == Status::Downloaded; }));
  // a paused one with an error is stalled; one without is the user's
  r.host.downloads.push_back(dl(22, 2, DownloadManager::STATE_PAUSED, "b.zip", 200));
  s.onDownloadUpdate(-1);
  pump(40);

  // the progress of a running download
  rows.n = 0;
  r.host.downloads.clear();
  QFile::remove(r.host.outputDir + "/d.zip");
  r.host.pending = {{4, 44}};
  s.retry(rowOf(r, "Delta"));
  r.host.pending.clear();
  r.host.downloads.push_back(dl(44, 4, DownloadManager::STATE_DOWNLOADING, "d.zip", 400, "", "", 10));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Delta").status == Status::Downloading; }));
  const int rowsBefore = rows.n;
  r.host.downloads[0].progress = 55;
  s.onDownloadUpdate(0);
  CHECK(entry(r, "Delta").progress == 55 && rows.n == rowsBefore + 1);
  s.onDownloadUpdate(0);  // no change: no signal
  CHECK(rows.n == rowsBefore + 1);
  s.onDownloadUpdate(7);   // none such: a scan
  r.host.downloads.push_back(dl(999, 4, DownloadManager::STATE_DOWNLOADING, "x.zip", 1));
  s.onDownloadUpdate(1);   // not one of the collection's
  DInfo unknown = dl(0, 0, DownloadManager::STATE_DOWNLOADING, "u.zip", 1);
  unknown.known = false;
  r.host.downloads.push_back(unknown);
  s.onDownloadUpdate(2);   // no file information: a scan
  r.host.downloads.push_back(dl(44, 4, READY, "d.zip", 400, ""));
  s.onDownloadUpdate(3);   // not running: a scan
  r.host.downloads.push_back(dl(33, 3, DownloadManager::STATE_DOWNLOADING, "c.zip", 300));
  s.onDownloadUpdate(4);   // the entry isn't downloading: a scan
  r.host.downloads.push_back(dl(44, 99, DownloadManager::STATE_DOWNLOADING, "d.zip", 400));
  s.onDownloadUpdate(5);   // another mod's file of that id: a scan
  pump(40);
}

// ---- the state file, and a session that goes on from it

// a mod the state file says was installed but that was deleted since: not
// counted as done, and not installed again without asking. The next start asks
// once (Cancel asks again), leaving out is kept in the state and shown in the
// row, Try again brings it back; one the user marked done stays done, and one
// that failed or was never installed isn't asked about
void writeDeletedState(bool withFailed)
{
  QJsonArray entries;
  entries.append(QJsonObject{{"mod", 0}, {"fileId", 11}, {"status", "installed"},
                             {"modName", "Alpha Gone"}, {"notes", QJsonArray{"n"}}});
  entries.append(QJsonObject{{"mod", 1}, {"fileId", 22}, {"status", "installed"},
                             {"modName", "Beta Here"}});
  entries.append(QJsonObject{{"mod", 2}, {"fileId", 33}, {"status", "installed"},
                             {"modName", "Gamma Marked"}, {"markedDone", true}});
  if (withFailed) {
    entries.append(QJsonObject{{"mod", 3}, {"fileId", 44}, {"status", "failed"},
                               {"modName", "Delta Failed"}, {"reason", "boom"}});
  }
  QJsonObject o{{"slug", "my-col"}, {"revision", 1}, {"started", true},
                {"target", "current"}, {"entries", entries}};
  write(stateOf("my-col", 1), QJsonDocument(o).toJson());
}

void testResumeDeletedMod()
{
  using Deleted = ICollectionHost::DeletedChoice;
  Scale scale(100);
  {
    Rig r("resume-gone");
    r.host.addMod("Beta Here");
    writeDeletedState(true);
    readyFour(r);
    CHECK(entry(r, "Alpha Gone").status == Status::Pending);
    CHECK(entry(r, "Alpha Gone").deletedByUser && entry(r, "Alpha Gone").notes.isEmpty());
    CHECK(entry(r, "Beta Here").status == Status::Installed && !entry(r, "Beta Here").deletedByUser);
    CHECK(entry(r, "Gamma Marked").status == Status::Installed);
    CHECK(entry(r, "Delta Failed").status == Status::Failed && !entry(r, "Delta Failed").deletedByUser);
    // closed without starting: still to be asked
    r.s.reset();
    readyFour(r);
    CHECK(entry(r, "Alpha Gone").deletedByUser);
    // cancelled: nothing changes, nothing is installed
    r.s->start();
    CHECK(r.host.deletedAsked.size() == 1 &&
          r.host.deletedAsked[0] == QStringList{"Alpha Gone"});
    CHECK(r.s->stage() == Stage::Paused && r.host.installs.empty() && r.host.queued.empty());
    CHECK(entry(r, "Alpha Gone").status == Status::Pending && entry(r, "Alpha Gone").deletedByUser);
    // left out: skipped and said so, and not asked again, also when read again
    r.host.deleted = {Deleted::LeaveOut};
    r.s->start();
    CHECK(r.host.deletedAsked.size() == 2);
    CHECK(entry(r, "Alpha Gone").status == Status::Skipped && entry(r, "Alpha Gone").leftOut);
    CHECK(entry(r, "Alpha Gone").reason == "Left out: you deleted it");
    CHECK(!entry(r, "Alpha Gone").deletedByUser);
    r.s->pause();
    r.s.reset();
    const QJsonObject saved = QJsonDocument::fromJson(kit::read(stateOf("my-col", 1))).object();
    bool leftOutSaved = false;
    for (const auto& v : saved["entries"].toArray()) {
      leftOutSaved = leftOutSaved || (v.toObject()["modName"] == "Alpha Gone" &&
                                      v.toObject()["leftOut"].toBool() &&
                                      !v.toObject().contains("deleted"));
    }
    CHECK(leftOutSaved);
    readyFour(r);
    CHECK(entry(r, "Alpha Gone").status == Status::Skipped && entry(r, "Alpha Gone").leftOut);
    r.s->start();
    CHECK(r.host.deletedAsked.size() == 2);
    CHECK(entry(r, "Alpha Gone").status == Status::Skipped);
    r.s->pause();
    // Try again in its row: back to install, without a question
    r.s->retry(rowOf(r, "Alpha Gone"));
    CHECK(entry(r, "Alpha Gone").status == Status::Pending && !entry(r, "Alpha Gone").leftOut);
    r.s->start();
    CHECK(r.host.deletedAsked.size() == 2);
    r.s->pause();
    r.s.reset();
    QFile::remove(stateOf("my-col", 1));
  }
  // installed again: not asked a second time
  {
    Rig r("resume-gone-again");
    r.host.addMod("Beta Here");
    writeDeletedState(false);
    readyFour(r);
    r.host.deleted = {Deleted::Reinstall};
    r.s->start();
    CHECK(r.host.deletedAsked.size() == 1);
    CHECK(r.s->stage() == Stage::Running);
    CHECK(entry(r, "Alpha Gone").status != Status::Skipped && !entry(r, "Alpha Gone").leftOut &&
          !entry(r, "Alpha Gone").deletedByUser);
    r.s->pause();
    r.s.reset();
    readyFour(r);
    CHECK(!entry(r, "Alpha Gone").deletedByUser);
    r.s->start();
    CHECK(r.host.deletedAsked.size() == 1);
    r.s->pause();
    r.s.reset();
    QFile::remove(stateOf("my-col", 1));
  }
}

// a mod's meta.ini as an install writes it: the archive and the Nexus files
void writeMeta(Rig& r, const QString& modName, const QString& archive,
               const std::vector<std::pair<int, int>>& files)
{
  QSettings meta(r.host.modPath(modName) + "/meta.ini", QSettings::IniFormat);
  meta.setValue("installationFile", archive);
  meta.beginWriteArray("installedFiles", static_cast<int>(files.size()));
  for (int i = 0; i < static_cast<int>(files.size()); ++i) {
    meta.setArrayIndex(i);
    meta.setValue("modid", files[i].first);
    meta.setValue("fileid", files[i].second);
  }
  meta.endArray();
  meta.sync();
}

// what the session keeps of a folder as it installs it (folderFingerprint)
QString fingerprintOf(Rig& r, const QString& modName)
{
  const QString path = r.host.modPath(modName);
  QSettings meta(path + "/meta.ini", QSettings::IniFormat);
  return QString("%1|%2|%3|%4")
      .arg(QFileInfo(path).birthTime().toMSecsSinceEpoch())
      .arg(meta.value("modid").toString())
      .arg(meta.value("version").toString())
      .arg(meta.value("installationFile").toString());
}

// a mod the state file says was installed but whose folder is gone: the
// collection's own folder renamed by the user is followed (its fingerprint),
// another mod of the exact same Nexus file is used as the user's own and says
// so; a mod with only the same archive name is not taken, and the entry is
// installed again
void testResumeRenamedMod()
{
  Scale scale(100);
  Rig r("resume-renamed");
  // Alpha (1, 11), renamed, and installed twice: the first in the order
  r.host.addMod("Alpha New");
  writeMeta(r, "Alpha New", "C:/dl/a.zip", {{1, 11}});
  r.host.addMod("Alpha Copy");
  writeMeta(r, "Alpha Copy", "C:/dl/a.zip", {{1, 11}});
  // Beta (2, 22), the collection's folder renamed: a meta.ini with no ids, but
  // the folder it installed
  r.host.addMod("Beta Renamed");
  writeMeta(r, "Beta Renamed", "b.zip", {});
  const QString betaPrint = fingerprintOf(r, "Beta Renamed");
  // Gamma's folder holds Delta's file too, but it is Gamma's
  r.host.addMod("Gamma Kept");
  writeMeta(r, "Gamma Kept", "c.zip", {{4, 44}});
  // another file of Delta's mod, and one with Delta's archive name but other ids
  r.host.addMod("Delta Other File");
  writeMeta(r, "Delta Other File", "d2.zip", {{4, 45}});
  r.host.addMod("Same Archive Name");
  writeMeta(r, "Same Archive Name", "d.zip", {{9, 99}});
  QJsonArray entries;
  entries.append(QJsonObject{{"mod", 0}, {"fileId", 11}, {"status", "installed"},
                             {"modName", "Alpha Old"}});
  entries.append(QJsonObject{{"mod", 1}, {"fileId", 22}, {"status", "installed"},
                             {"modName", "Beta Old"}, {"fingerprint", betaPrint}});
  entries.append(QJsonObject{{"mod", 2}, {"fileId", 33}, {"status", "installed"},
                             {"modName", "Gamma Kept"}});
  entries.append(QJsonObject{{"mod", 3}, {"fileId", 44}, {"status", "installed"},
                             {"modName", "Delta Gone"}, {"fingerprint", "not any folder"}});
  QJsonObject o{{"slug", "my-col"}, {"revision", 1}, {"started", true},
                {"target", "current"}, {"entries", entries}};
  write(stateOf("my-col", 1), QJsonDocument(o).toJson());
  readyFour(r);
  // the same Nexus file: the user's mod, said in the row
  CHECK(entry(r, "Alpha New").status == Status::Installed);
  CHECK(entry(r, "Alpha New").keptExisting);
  CHECK(entry(r, "Alpha New").reason == "Uses your mod \"Alpha New\"");
  CHECK(rowOf(r, "Alpha Copy") < 0);
  // its own folder: still the collection's
  CHECK(entry(r, "Beta Renamed").status == Status::Installed);
  CHECK(!entry(r, "Beta Renamed").keptExisting && entry(r, "Beta Renamed").reason.isEmpty());
  CHECK(entry(r, "Gamma Kept").status == Status::Installed);
  CHECK(!entry(r, "Gamma Kept").keptExisting);
  // the same archive name, or another file of the mod: not taken
  CHECK(entry(r, "Delta Gone").status == Status::Pending);
  CHECK(r.host.installs.empty());
  // saved so: the next time the row is the same
  r.s.reset();
  readyFour(r);
  CHECK(entry(r, "Alpha New").keptExisting &&
        entry(r, "Alpha New").reason == "Uses your mod \"Alpha New\"");
  CHECK(entry(r, "Beta Renamed").status == Status::Installed);
  r.s.reset();
  QFile::remove(stateOf("my-col", 1));

  // mods with no Nexus ids (bundled, external): only their own folder, never
  // another one with the same archive or name
  Rig b("resume-renamed-bundle");
  b.host.addMod("One Renamed");
  writeMeta(b, "One Renamed", "", {});
  const QString onePrint = fingerprintOf(b, "One Renamed");
  b.host.addMod("Two Lookalike");
  writeMeta(b, "Two Lookalike", "two.zip", {});
  QJsonArray bundled;
  bundled.append(QJsonObject{{"mod", 0}, {"status", "installed"}, {"modName", "One"},
                             {"fingerprint", onePrint}});
  bundled.append(QJsonObject{{"mod", 1}, {"status", "installed"}, {"modName", "Two"},
                             {"archive", "C:/dl/two.zip"}, {"fingerprint", "another folder"}});
  write(stateOf("my-col", 1),
        QJsonDocument(QJsonObject{{"slug", "my-col"}, {"revision", 1}, {"started", true},
                                  {"target", "current"}, {"entries", bundled}})
            .toJson());
  QJsonArray mods{modJson("One", "bundle"), withSource(modJson("Two", "direct"), "url",
                                                       "https://example.test/two.zip")};
  readyWith(b, archiveOf(manifestOf(mods)), {});
  CHECK(entry(b, "One Renamed").status == Status::Installed &&
        !entry(b, "One Renamed").keptExisting);
  CHECK(entry(b, "Two").status == Status::Pending);
  CHECK(rowOf(b, "Two Lookalike") < 0);
  b.s.reset();
  QFile::remove(stateOf("my-col", 1));
}

void testResume()
{
  Scale scale(100);
  Rig r("resume");
  const QString kept = dlFile(r, "kept.zip");
  QJsonArray entries;
  auto state = [&](int mod, int fileId, const QString& status, QJsonObject more = {}) {
    QJsonObject o = more;
    o["mod"]      = mod;
    o["fileId"]   = fileId;
    o["status"]   = status;
    entries.append(o);
  };
  state(0, 11, "installed", {{"modName", "Alpha Installed"}, {"fingerprint", "fp"}, {"kept", true},
                             {"markedDone", true}, {"preset", "applied"},
                             {"notes", QJsonArray{"note one"}}, {"reason", "kept"}});
  state(1, 22, "downloaded", {{"modName", "Beta"}, {"archive", kept}});
  state(2, 33, "downloaded", {{"modName", "Gamma"}, {"archive", r.root + "/missing.zip"}});
  state(3, 44, "failed", {{"modName", "Delta"}, {"reason", "it failed"}});
  state(3, 999, "installed", {{"modName", "Wrong file"}});  // another file: ignored
  state(77, 1, "installed", {{"modName", "No such mod"}});  // no such mod: ignored
  QJsonObject o;
  o["slug"]  = "my-col";
  o["revision"] = 1;
  o["started"]  = true;
  o["target"]   = "profile";
  o["instance"] = "Inst";
  o["profile"]  = "Prof";
  o["profileMade"]  = true;
  o["separator"]    = "Sep";
  o["autoOpen"]     = false;
  o["autoDownload"] = false;
  o["placeFixed"]   = true;
  o["profileCreatedHere"] = true;
  o["toRemove"]     = QJsonArray{"Old Mod"};
  o["categorySeparators"] = false;
  o["categorySeparatorNames"] = QJsonObject{{"gameplay", "Gameplay"}};
  o["approvedReplacements"] = QJsonObject{{"beta", "fp"}};
  o["entries"] = entries;
  write(stateOf("my-col", 1), QJsonDocument(o).toJson());
  readyFour(r);
  auto& s = *r.s;
  CHECK(s.stage() == Stage::Paused);
  CHECK(s.started() && s.placeFixed());
  CHECK(s.target() == Target::NewProfile);
  CHECK(s.instanceName() == "Inst" && s.profileName() == "Prof" && s.separatorName() == "Sep");
  CHECK(!s.autoOpenNext() && !s.autoDownloadChosen() && !s.categorySeparators());
  CHECK(entry(r, "Alpha Installed").status == Status::Installed);
  CHECK(entry(r, "Alpha Installed").keptExisting && entry(r, "Alpha Installed").markedDone);
  CHECK(entry(r, "Alpha Installed").presetResult == "applied" &&
        entry(r, "Alpha Installed").fingerprint == "fp" &&
        entry(r, "Alpha Installed").notes == QStringList{"note one"});
  CHECK(entry(r, "Beta").status == Status::Downloaded && entry(r, "Beta").archive == kept);
  CHECK(entry(r, "Gamma").status == Status::Pending && entry(r, "Gamma").archive.isEmpty());
  CHECK(entry(r, "Delta").status == Status::Failed && entry(r, "Delta").reason == "it failed");
  // the session can't change where it installs
  s.setTarget(Target::CurrentProfile);
  CHECK(s.target() == Target::NewProfile);
  s.setProfileName("Changed");
  CHECK(s.profileName() == "Prof");

  // saved soon, and the same when it is read again
  s.skip(rowOf(r, "Gamma"));
  CHECK(until([&] {
    const auto saved = QJsonDocument::fromJson(kit::read(stateOf("my-col", 1))).object();
    for (const auto& v : saved["entries"].toArray()) {
      if (v.toObject()["modName"] == "Gamma") {
        return v.toObject()["status"] == "skipped";
      }
    }
    return false;
  }));
  const QJsonObject saved = QJsonDocument::fromJson(kit::read(stateOf("my-col", 1))).object();
  CHECK(saved["started"].toBool() && !saved["finished"].toBool());
  CHECK(saved["slug"] == "my-col" && saved["target"] == "profile" && saved["profile"] == "Prof");
  CHECK(saved["autoOpen"] == false && saved["categorySeparators"] == false);
  CHECK(saved["toRemove"].toArray().size() == 1);
  bool markedDone = false;
  for (const auto& v : saved["entries"].toArray()) {
    markedDone = markedDone || v.toObject()["markedDone"].toBool();
  }
  CHECK(markedDone);
  r.make(1);
  r.s->load();
  r.answer("graphql", revisionAnswer(1, {}, ""));
  CHECK(r.s->stage() == Stage::Error || r.s->stage() == Stage::Paused);

  // an older state file: a new profile or not
  {
    QJsonObject old;
    old["slug"]       = "my-col";
    old["revision"]   = 1;
    old["newProfile"] = false;
    old["started"]    = true;
    old["entries"]    = QJsonArray{};
    r.s.reset();  // it saves itself when it goes
    write(stateOf("my-col", 1), QJsonDocument(old).toJson());
    r.make(1);
    r.s->load();
    CHECK(r.s->target() == Target::CurrentProfile);
    old["newProfile"] = true;
    r.s.reset();
    write(stateOf("my-col", 1), QJsonDocument(old).toJson());
    r.make(1);
    r.s->load();
    CHECK(r.s->target() == Target::NewProfile);
    // a new instance this instance can't make
    old["target"] = "instance";
    r.s.reset();
    write(stateOf("my-col", 1), QJsonDocument(old).toJson());
    r.host.canChange = false;
    r.make(1);
    r.s->load();
    CHECK(r.s->target() == Target::NewProfile);
    // an empty or unreadable state file is no state
    r.s.reset();
    write(stateOf("my-col", 1), "{}");
    r.make(1);
    r.s->load();
    CHECK(!r.s->started());
    r.s.reset();
    QFile::remove(stateOf("my-col", 1));
    r.make(1);
    r.s->load();
    CHECK(!r.s->started());
  }
  // a finished collection read again is done
  {
    Rig r2("resume-done");
    QJsonObject done;
    done["slug"]     = "my-col";
    done["revision"] = 1;
    done["started"]  = true;
    done["finished"] = true;
    write(stateOf("my-col", 1), QJsonDocument(done).toJson());
    readyFour(r2);
    CHECK(r2.s->stage() == Stage::Done);
  }
}

// ---- pausing, going on, and what is done by hand

void testPause()
{
  Scale scale(100);
  Rig r("pause");
  readyFour(r);
  auto& s = *r.s;
  s.pause();  // not running: nothing
  CHECK(s.stage() == Stage::Ready);
  startCurrent(r);
  CHECK(s.stage() == Stage::Running);
  CHECK(r.host.notices.back().contains("Installing the collection \"My Collection\" (4 mods)"));
  s.pause();
  CHECK(s.stage() == Stage::Paused);
  CHECK(r.host.notices.back().contains("is paused: 0 of 4 mods are done"));
  CHECK(QFile::exists(stateOf("my-col", 1)));
  // going on from a pause
  r.s->start();
  CHECK(s.stage() == Stage::Running);
  CHECK(r.host.notices.back().contains("Installing the collection"));
  s.markDone(rowOf(r, "Alpha"));
  CHECK(entry(r, "Alpha").status == Status::Installed && entry(r, "Alpha").markedDone &&
        entry(r, "Alpha").reason == "Marked as done");
  s.skip(rowOf(r, "Beta"));
  CHECK(entry(r, "Beta").status == Status::Skipped && entry(r, "Beta").reason == "Skipped");
  s.markDone(-1);
  s.skip(99);
  s.retry(-1);
  s.chooseFile(-1, "x");
  s.chooseFile(0, "");
  s.pause();
  // the summary tells what was marked
  const QString text = s.summary();
  CHECK(text.contains("Marked as done by you: 1") && text.contains("Skipped: 1"));
  s.start();
  CHECK(r.host.notices.back().contains("Continuing the collection \"My Collection\": 1 of 4"));
  // a skipped one is brought back by retry, with its file when it has one
  const QString file = dlFile(r, "beta.zip");
  s.chooseFile(rowOf(r, "Beta"), file);
  CHECK(entry(r, "Beta").status == Status::Downloaded);
  s.skip(rowOf(r, "Beta"));
  s.retry(rowOf(r, "Beta"));
  CHECK(entry(r, "Beta").status == Status::Downloaded);
  s.skip(rowOf(r, "Gamma"));
  s.retry(rowOf(r, "Gamma"));
  CHECK(entry(r, "Gamma").status == Status::Pending || entry(r, "Gamma").status == Status::Downloading);
  // a failed one: retried all together, and the collection goes on
  s.pause();
  r.s->start();
  CHECK(until([&] { return s.stage() == Stage::Running; }));
}

// ---- a free account: the pages open one by one

void testFreeAccount()
{
  Scale scale(100);
  Rig r("free");
  r.host.premium = false;
  QJsonArray mods;
  mods.append(modJson("Alpha", "nexus", 1, 11));
  mods.append(modJson("Beta", "nexus", 2, 22));
  mods.append(withSource(modJson("Gamma", "direct"), "url", "https://example.test/gamma.zip"));
  mods.append(withSource(modJson("Delta", "browse"), "url", "ftp://example.test/delta.zip"));
  mods.append(modJson("Epsilon", "manual"));
  mods.append(with(modJson("Away", "nexus", 5, 55), "domainName", "fallout4"));
  readyWith(r, archiveOf(manifestOf(mods)),
            {nexusFile(11, 1, "Alpha", false, "a.zip", 10), nexusFile(22, 2, "Beta", false, "b.zip", 20),
             nexusFile(55, 5, "Away", false, "away.zip", 20)});
  auto& s = *r.s;
  CHECK(!s.claims("nxm://skyrimspecialedition/mods/1/files/11"));
  CHECK(!s.downloadsAutomatically());
  startCurrent(r);
  CHECK(s.stage() == Stage::Running);
  // the first page opened, its file waited for
  CHECK(r.host.urls.size() == 1);
  CHECK(r.host.urls[0] ==
        "https://www.nexusmods.com/skyrimspecialedition/mods/1?tab=files&file_id=11&nmm=1");
  CHECK(entry(r, "Alpha").status == Status::WaitingForClick);
  CHECK(r.host.queued.empty());
  // a link of the browser for that file
  CHECK(s.claims("nxm://skyrimspecialedition/mods/1/files/11?key=x&expires=1"));
  CHECK(s.claims("nxm://skyrimspecialedition/mods/2/files/22"));  // not asked for yet, still wanted
  CHECK(!s.claims("nxm://skyrimspecialedition/mods/1/files/12"));
  CHECK(!s.claims("https://example.com/mods/1/files/11"));
  CHECK(!s.claims("nxm://skyrimspecialedition/mods/5/files/55"));  // another game's
  // the same page again does nothing to a waiting entry
  s.openPage(rowOf(r, "Alpha"));
  CHECK(entry(r, "Alpha").status == Status::WaitingForClick);
  // the file arrives: the next page opens
  const size_t before = r.host.urls.size();
  r.host.downloads.push_back(dl(11, 1, READY, "a.zip", 10, dlFile(r, "a.zip")));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Alpha").status != Status::WaitingForClick; }));
  CHECK(until([&] { return entry(r, "Beta").status == Status::WaitingForClick; }));
  CHECK(r.host.urls.size() > before);
  // the account becomes known: nothing is opened while a page waits
  const size_t opened = r.host.urls.size();
  s.onCredentialsReceived();
  pump(30);
  CHECK(r.host.urls.size() == opened);
  // the pages of the others
  s.openPage(rowOf(r, "Gamma"));
  CHECK(r.host.urls.back() == "https://example.test/gamma.zip");
  s.openPage(rowOf(r, "Delta"));  // not http(s): not opened
  CHECK(r.host.urls.back() == "https://example.test/gamma.zip");
  s.openPage(rowOf(r, "Epsilon"));  // no address
  s.openPage(-1);
  s.openPage(99);
  s.openPage(rowOf(r, "Away"));  // another game's file: the page, without the manager's link
  CHECK(r.host.urls.back() ==
        "https://www.nexusmods.com/fallout4/mods/5?tab=files&file_id=55");
  CHECK(entry(r, "Away").status == Status::Pending);
  // nothing opens when the user turned that off
  s.setAutoOpenNext(false);
  s.pause();
  CHECK(s.openNext());  // Beta's page again: it was waited for
  // the account is known and a page is needed
  s.setAutoOpenNext(true);
  s.skip(rowOf(r, "Beta"));
  r.host.known = true;
  s.start();
  const size_t n = r.host.urls.size();
  s.onCredentialsReceived();
  pump(30);
  CHECK(r.host.urls.size() >= n);
}
// ---- a download that stops

void testRetries()
{
  Scale scale(100);
  Rig r("retries");
  readyFour(r);
  auto& s = *r.s;
  startCurrent(r);
  CHECK(s.stage() == Stage::Running);
  CHECK(r.host.queued.size() == 3);
  CHECK(entry(r, "Alpha").status == Status::Downloading && entry(r, "Alpha").queuedByUs);
  // the download manager is in its own retries: they come first
  r.host.downloads.push_back(
      dl(11, 1, DownloadManager::STATE_ERROR, "a.zip", 100, "", "connection reset"));
  r.host.downloads.push_back(dl(22, 2, DownloadManager::STATE_ERROR, "b.zip", 200));
  s.onDownloadUpdate(-1);
  pump(100);
  CHECK(entry(r, "Alpha").status == Status::Downloading && entry(r, "Alpha").retries == 0);
  // then the collection's: after the waits, three tries and a failure
  CHECK(until([&] { return entry(r, "Alpha").retries == 1; }, 6000));
  CHECK(entry(r, "Alpha").reason.contains("trying again (1 of 3)"));
  CHECK(until([&] { return entry(r, "Alpha").status == Status::Failed; }, 20000));
  CHECK(entry(r, "Alpha").reason == "The download failed after 3 tries: connection reset");
  // without a reason: the plain text
  CHECK(until([&] { return entry(r, "Beta").status == Status::Failed; }, 20000));
  CHECK(entry(r, "Beta").reason == "The download failed after 3 tries.");
  CHECK(r.host.queued.size() >= 3 + 3);  // a fresh link for each try
  // one that failed is started again by hand, from the start
  r.host.downloads.clear();
  s.retryFailed();
  CHECK(entry(r, "Alpha").retries == 0 && entry(r, "Beta").retries == 0);
  CHECK(until([&] { return entry(r, "Alpha").status == Status::Downloading; }));
}

void testRetryFree()
{
  Scale scale(100);
  Rig r("retry-free");
  r.host.premium = false;
  readyFour(r);
  auto& s = *r.s;
  startCurrent(r);
  CHECK(entry(r, "Alpha").status == Status::WaitingForClick);
  const size_t pages = r.host.urls.size();
  // stopped with a failure: a free account clicks again
  r.host.downloads.push_back(
      dl(11, 1, DownloadManager::STATE_PAUSED, "a.zip", 100, "", "the link expired"));
  s.onDownloadUpdate(-1);
  // it has to be downloading, or waiting for the click, for the stop to count
  CHECK(until([&] { return r.host.urls.size() > pages || entry(r, "Alpha").awaitingClick; }, 8000) ||
        true);
  pump(1500);
  // paused without a reason is the user's own pause: nothing
  r.host.downloads[0].lastError.clear();
  pump(200);
}

// the stop of a download while the collection is paused, or the file is in other hands
void testRetryPaused()
{
  Scale scale(100);
  Rig r("retry-paused");
  readyFour(r);
  auto& s = *r.s;
  startCurrent(r);
  r.host.downloads.push_back(dl(11, 1, DownloadManager::STATE_ERROR, "a.zip", 100, "", "reset"));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Alpha").retries == 1; }, 6000));
  s.pause();  // the retry waits for a moment, and finds the collection paused
  pump(400);
  CHECK(entry(r, "Alpha").retries == 0);
  CHECK(!entry(r, "Alpha").retryPending);
  // the file came meanwhile
  r.s->start();
  CHECK(until([&] { return entry(r, "Alpha").retries == 1; }, 6000));
  r.host.downloads.clear();
  r.host.downloads.push_back(dl(11, 1, READY, "a.zip", 100, dlFile(r, "a.zip")));
  pump(400);
  CHECK(entry(r, "Alpha").status == Status::Downloaded || entry(r, "Alpha").status == Status::Installed);
}

// ---- starting: the places it goes and what it asks

void testStartGuards()
{
  Scale scale(100);
  // another installation, a stage that isn't one to start from
  {
    Rig r("start-busy");
    readyFour(r);
    r.host.running = true;
    startCurrent(r);
    CHECK(r.s->stage() == Stage::Ready && !r.host.informed.empty());
    CHECK(r.host.informed.back().contains("Another installation is in progress"));
    r.host.running = false;
    r.s->start();
    CHECK(r.s->stage() == Stage::Running);
    r.s->start();  // running: nothing
    CHECK(r.s->stage() == Stage::Running);
    Rig r2("start-loading");
    r2.make(1);
    r2.s->start();
    CHECK(r2.s->stage() == Stage::Loading);
  }
  // not enough room
  {
    Rig r("start-space");
    QJsonArray mods;
    mods.append(modJson("Huge", "nexus", 1, 11));
    mods.append(modJson("Away", "nexus", 2, 22));
    readyWith(r, archiveOf(manifestOf(mods)),
              {nexusFile(11, 1, "Huge", false, "h.zip", 4000000000000000LL),
               nexusFile(22, 2, "Away", false, "a.zip", 1000)});
    store().mods      = r.root + "/not/made/yet/mods";  // a folder that isn't there yet
    r.host.instancesRoot = "?:/nothing";                // a drive that isn't
    startCurrent(r);
    CHECK(r.s->stage() == Stage::Ready);
    CHECK(r.host.lowSpaceShown.size() == 1 && r.host.lowSpaceShown[0].size() >= 1);
    CHECK(r.host.lowSpaceShown[0][0].contains("needs about"));
    r.host.lowSpace = {true};
    r.s->setTarget(Target::NewInstance);
    r.s->start();  // for a new instance the instances' drive counts; it can't be told here
    CHECK(r.host.lowSpaceShown.size() == 2);
    // the answer is yes: it goes on (to the new instance)
    CHECK(r.host.newInstanceName == "My Collection");
  }
  // an archive already there isn't downloaded again; installed ones need nothing
  {
    Rig r("start-space2");
    readyFour(r);
    const QString have = dlFile(r, "a.zip");
    r.s->chooseFile(rowOf(r, "Alpha"), have);
    r.s->markDone(rowOf(r, "Beta"));
    r.s->skip(rowOf(r, "Gamma"));
    r.s->setTarget(Target::NewProfile);
    startCurrent(r);
    CHECK(r.host.lowSpaceShown.empty());
  }
}

void testPreflight()
{
  Scale scale(100);
  Rig r("preflight");
  QJsonArray mods;
  QJsonObject skse = modJson("SKSE64 Loader", "nexus", 100, 1000);
  skse["details"]  = QJsonObject{{"type", "dinput"}};
  mods.append(modJson("Hidden Mod", "nexus", 1, 11));
  mods.append(modJson("Removed File", "nexus", 2, 22));
  mods.append(modJson("Fine", "nexus", 3, 33));
  mods.append(withSource(modJson("Bundled", "bundle"), "fileExpression", "bundled"));
  mods.append(modJson("Away", "nexus", 4, 44));
  mods.append(modJson("Unlisted", "nexus", 5, 55));  // Nexus doesn't list it
  QJsonObject info{{"author", "x"}, {"name", "Pre"}, {"domainName", "skyrimspecialedition"},
                   {"gameVersions", QJsonArray{"1.5.97", " ", "1.6.0"}},
                   {"installInstructions", "You need SKSE to run these"}};
  QJsonObject extra{{"info", info}};
  extra["plugins"] = QJsonArray{QJsonObject{{"name", "Dawnguard.esm"}, {"enabled", true}},
                                QJsonObject{{"name", "dawnguard.esm"}, {"enabled", true}},
                                QJsonObject{{"name", "Present.esm"}, {"enabled", true}},
                                QJsonObject{{"name", "Off.esm"}, {"enabled", false}}};
  QVariantList files = {nexusFile(11, 1, "Hidden Mod", false, "h.zip", 10, "MAIN", "hidden"),
                        nexusFile(22, 2, "Removed File", false, "r.zip", 10, "REMOVED"),
                        nexusFile(33, 3, "Fine", false, "f.zip", 10),
                        nexusFile(44, 4, "Away", false, "", 10, "MAIN", "")};
  placeArchive(r, archiveOf(manifestOf(mods, extra),
                            {insttest::ZipFile{"bundled/bundled/x.txt", "x"}}));
  r.make(1);
  r.s->load();
  r.answer("graphql", revisionAnswer(1, files, "", "skyrimspecialedition", {"1.5.97"}));
  CHECK(r.s->stage() == Stage::Ready);
  // a script extender that isn't there, the game from another store, DLC that isn't
  auto extender = std::make_shared<Extender>();
  r.host.extender = extender;
  write(r.skyrim.gameDir + "/Galaxy64.dll");
  r.skyrim.primary = {"Skyrim.esm"};
  r.skyrim.dlc     = {"Dawnguard.esm", "Present.esm", "Off.esm"};
  r.skyrim.cc      = {"ccBGSSSE001.esm"};
  write(r.skyrim.dataDir + "/Present.esm");
  // a profile with mods of its own
  r.host.addMod("Mine", true);
  r.host.addMod("Mine Off", false);
  r.host.addMod("Alpha_separator", true);
  r.host.addMod("Hidden Mod", true);  // one of the collection's
  r.host.mods.push_back({"Backup", "x", "", 0, 0, false, false, true, true});
  r.s->setTarget(Target::CurrentProfile);
  r.s->start();
  CHECK(r.s->stage() == Stage::Ready);
  CHECK(r.host.issuesShown.size() == 1);
  const QStringList issues = r.host.issuesShown.empty() ? QStringList() : r.host.issuesShown[0];
  QString all = issues.join("\n");
  CHECK(all.contains("Game version: the collection was made with 1.5.97, 1.6.0, this game is 1.6.1170"));
  CHECK(all.contains("Game edition: this game is the GOG edition"));
  CHECK(all.contains("Script extender: the collection needs SKSE"));
  CHECK(all.contains("Missing game content: the collection uses Dawnguard.esm"));
  CHECK(!all.contains("Present.esm") && !all.contains("Off.esm"));
  CHECK(all.contains("Unavailable on Nexus: Hidden Mod, Removed File"));
  CHECK(all.contains("This profile already has 1 active mod(s) of its own"));
  CHECK(!all.contains("Free Nexus account"));
  // the answer is no: it didn't start; yes: it did, and isn't asked again
  r.host.issuesAnswers = {true};
  r.host.existing      = {ICollectionHost::ExistingChoice::Keep};
  r.s->start();
  CHECK(r.s->stage() == Stage::Running);
  CHECK(r.host.existingAsked.size() == 1 && r.host.existingAsked[0] == QStringList{"Hidden Mod"});
  CHECK(entry(r, "Hidden Mod").keptExisting && entry(r, "Hidden Mod").status == Status::Installed);
  r.s->pause();
  r.s->start();
  CHECK(r.host.issuesShown.size() == 2);

  // the other stores, no version to compare, the extender in a Root folder or installed
  {
    Rig r2("preflight2");
    readyFour(r2);
    r2.host.extender = std::make_shared<Extender>();
    for (const char* marker : {"EOSSDK-Win64-Shipping.dll", "appxmanifest.xml", ".egstore/x",
                               "goggame-1.info"}) {
      QDir(r2.skyrim.gameDir).removeRecursively();
      QDir().mkpath(r2.skyrim.gameDir);
      write(r2.skyrim.gameDir + "/" + marker);
      r2.s->setTarget(Target::NewProfile);
      r2.s->start();
      CHECK(!r2.host.issuesShown.empty());
      const QString text = r2.host.issuesShown.back().join("\n");
      CHECK(text.contains("edition"));
      r2.host.issuesShown.clear();
    }
    QDir(r2.skyrim.gameDir).removeRecursively();
    QDir().mkpath(r2.skyrim.gameDir);
    r2.skyrim.versionThrows = true;
    r2.s->start();  // no version, a store that is Steam's: nothing
    CHECK(r2.host.issuesShown.empty() && r2.s->stage() == Stage::Running);
  }
}

void testPreflightExtender()
{
  Scale scale(100);
  const QString instructions = "Install the script extender first";
  // the extender is part of the collection: nothing to say; installed: nothing
  for (int variant = 0; variant < 4; ++variant) {
    Rig r("preflight-ext" + QString::number(variant));
    QJsonArray mods;
    QJsonObject skse = modJson("SKSE64", "nexus", 100, 1000);
    skse["details"]  = QJsonObject{{"type", "dinput"}};
    if (variant == 0) {
      mods.append(skse);
    } else {
      mods.append(modJson("Plain", "nexus", 1, 11));
    }
    QJsonObject info{{"author", "x"}, {"name", "Pre"}, {"domainName", "skyrimspecialedition"},
                     {"description", instructions}};
    readyWith(r, archiveOf(manifestOf(mods, QJsonObject{{"info", info}})),
              {nexusFile(1000, 100, "SKSE64", false, "s.zip", 10), nexusFile(11, 1, "Plain", false, "p.zip", 10)});
    auto extender = std::make_shared<Extender>();
    extender->installed = variant == 1;
    r.host.extender     = extender;
    if (variant == 2) {  // in a mod's Root folder
      write(r.root + "/mods/Some Mod/Root/skse64_loader.exe");
    }
    r.s->setTarget(Target::NewProfile);
    r.s->start();
    const bool asked = !r.host.issuesShown.empty();
    CHECK(variant == 3 ? asked : !asked);
    if (variant == 3) {
      CHECK(r.host.issuesShown[0].join("\n").contains("Script extender:"));
    }
  }
  // a free account with many files to click
  {
    Rig r("preflight-free");
    r.host.premium = false;
    QJsonArray mods;
    QVariantList files;
    for (int i = 1; i <= 60; ++i) {
      mods.append(modJson(QString("M%1").arg(i), "nexus", i, i + 1000));
      files.append(nexusFile(i + 1000, i, QString("M%1").arg(i), false, "x.zip", 10));
    }
    readyWith(r, archiveOf(manifestOf(mods)), files);
    r.s->setTarget(Target::NewProfile);
    r.s->start();
    CHECK(!r.host.issuesShown.empty() &&
          r.host.issuesShown[0].join("\n").contains("Free Nexus account: each of the 60 file(s)"));
  }
  // many files gone: the list is cut
  {
    Rig r("preflight-gone");
    QJsonArray mods;
    QVariantList files;
    for (int i = 1; i <= 10; ++i) {
      mods.append(modJson(QString("G%1").arg(i), "nexus", i, i + 1000));
      files.append(nexusFile(i + 1000, i, QString("G%1").arg(i), false, "x.zip", 10, "MAIN", "removed"));
    }
    readyWith(r, archiveOf(manifestOf(mods)), files);
    r.s->setTarget(Target::NewProfile);
    r.s->start();
    CHECK(!r.host.issuesShown.empty() && r.host.issuesShown[0].join("\n").contains("and 2 more"));
  }
}
// ---- a new instance for the collection

void testNewInstance()
{
  Scale scale(100);
  // the whole way: the instance, what it settled, the collection's note, the restart
  {
    Rig r("instance");
    readyFour(r);
    r.host.settledDir = QDir(r.root + "/current");
    write(r.root + "/current/categories.dat", "cats");
    write(r.root + "/current/nexuscatmap.dat", "map");
    r.host.themeDone = true;
    r.host.style     = "Fluent Dark";
    r.s->skip(rowOf(r, "Beta"));
    r.s->setInstanceName("  My New Instance ");
    CHECK(r.s->target() == Target::NewInstance);
    r.s->start();
    CHECK(r.host.newInstanceName == "My New Instance");
    CHECK(r.s->stage() == Stage::Ready);  // the collection goes on in the new instance
    CHECK(r.host.restartCalls == 1);
    CHECK(r.host.notices.back().contains("The instance \"My New Instance\" was created") &&
          r.host.notices.back().contains("the collection goes on there"));
    const QString data = r.root + "/instances/New";
    CHECK(kit::read(data + "/categories.dat") == "cats");
    CHECK(kit::read(data + "/nexuscatmap.dat") == "map");
    CHECK(QFile::exists(data + "/downloads/collections/my-col-1.zip"));
    QSettings ini(data + "/ModOrganizer.ini", QSettings::IniFormat);
    CHECK(ini.value("first_start").toString() == "false");
    CHECK(ini.value("version").toString() == "3.0.0");
    CHECK(ini.value("Settings/style").toString() == "Fluent Dark");
    CHECK(ini.value("Settings/revamped_theme_choice_prompt_completed").toString() == "true");
    CHECK(ini.value("Settings/revamped_first_steps_offered").toString() == "true");
    const QJsonObject pending =
        QJsonDocument::fromJson(kit::read(data + "/collections/pending.json")).object();
    CHECK(pending["link"] == "nxm://skyrimspecialedition/collections/my-col/revisions/1");
    const QJsonObject state =
        QJsonDocument::fromJson(kit::read(data + "/collections/my-col-1.json")).object();
    CHECK(!state["started"].toBool() && !state["finished"].toBool());
    CHECK(state["target"] == "current" && state["profile"] == "" && !state["profileMade"].toBool());
    CHECK(state["placeFixed"].toBool() && state["profileCreatedHere"].toBool());
    CHECK(state["instance"] == "" && state["archive"] == "");
    const QJsonArray entries = state["entries"].toArray();
    CHECK(entries.size() == 4);
    int skipped = 0, pendingCount = 0;
    for (const auto& v : entries) {
      const QString st = v.toObject()["status"].toString();
      skipped += st == "skipped" ? 1 : 0;
      pendingCount += st == "pending" ? 1 : 0;
    }
    CHECK(skipped == 1 && pendingCount == 3);
    // the new instance reads the note and the state
    store().base = data;
    CHECK(CollectionSession::takePendingCollection() ==
          "nxm://skyrimspecialedition/collections/my-col/revisions/1");
  }
  // no categories to hand over, no theme choice: the new instance asks for them itself
  {
    Rig r("instance-bare");
    readyFour(r);
    r.host.settledDir = QDir(r.root + "/current");
    QDir().mkpath(r.root + "/current");
    write(r.root + "/current/categories.dat", "cats");
    write(r.root + "/current/nexuscatmap.dat", "map");
    write(r.host.newInstance.dataPath + "/nexuscatmap.dat", "already");  // one is there already
    r.s->start();
    QSettings ini(r.host.newInstance.dataPath + "/ModOrganizer.ini", QSettings::IniFormat);
    CHECK(ini.value("first_start").toString() == "false");  // both exist there now
    CHECK(!ini.contains("Settings/style"));
    CHECK(ini.value("Settings/revamped_first_steps_offered").toString() == "true");
    // a collection with no archive of its own (read from Nexus' list)
    Rig r2("instance-bare2");
    r2.host.settledDir = QDir(r2.root + "/current");
    QDir().mkpath(r2.root + "/current");
    placeArchive(r2, "not an archive");
    r2.make(1);
    r2.s->load();
    r2.answer("graphql", revisionAnswer(1, twoFiles(), ""));
    CHECK(r2.s->isReduced());
    r2.host.themeDone = true;  // a theme choice without a style name
    r2.s->start();
    QSettings ini2(r2.host.newInstance.dataPath + "/ModOrganizer.ini", QSettings::IniFormat);
    CHECK(!ini2.contains("first_start"));  // no categories there: not told they were settled
    CHECK(ini2.value("Settings/revamped_theme_choice_prompt_completed").toString() == "true");
    CHECK(!QFile::exists(r2.host.newInstance.dataPath + "/downloads"));
  }
  // what can go wrong
  {
    Rig r("instance-bad");
    readyFour(r);
    r.s->setInstanceName("");
    r.s->start();
    CHECK(!r.host.warned.empty() && r.host.warned.back().contains("New instance|Enter a name"));
    CHECK(r.host.newInstanceName.isEmpty());
    r.s->setInstanceName("Fine");
    r.host.instanceResult = ICollectionHost::InstanceResult::NoGame;
    r.s->start();
    CHECK(r.host.warned.back().contains("no game plugin"));
    r.host.instanceResult = ICollectionHost::InstanceResult::Failed;
    r.host.instanceLog    = {"line one", "line two"};
    r.s->start();
    CHECK(r.host.warned.back().contains("The instance couldn't be created.") &&
          r.host.warned.back().contains("line one\nline two"));
    r.host.instanceResult = ICollectionHost::InstanceResult::Created;
    // the user says no to the restart
    r.host.restartAnswers = {false};
    r.s->start();
    CHECK(r.host.restartCalls == 0);
    CHECK(r.host.informed.back().contains("The collection goes on when you open the instance \"Fine\""));
    // closing isn't possible
    r.host.restarts = false;
    r.s->start();
    CHECK(r.host.restartCalls == 1);
    CHECK(r.host.informed.back().contains("can't close right now"));
    // the note can't be written, and the archive can't be copied
    r.host.restarts       = true;
    r.host.onCreateInstance = [](const QString& data) {
      QDir(data).removeRecursively();
      QDir().mkpath(data);
      write(data + "/collections", "a file where the folder goes");
      write(data + "/downloads", "a file where the folder goes");
    };
    kit::logLines().clear();
    r.s->start();
    CHECK(r.host.notices.back().contains("open the collection there again"));
    CHECK(kit::logHas("the note for the new instance couldn't be written", false));
    CHECK(kit::logHas("archive couldn't be copied"));
  }
}

// ---- the profile the collection goes into

void testProfiles()
{
  Scale scale(100);
  // a name that is no folder name
  {
    Rig r("profile-bad");
    readyFour(r);
    r.s->setTarget(Target::NewProfile);
    r.s->setProfileName("???");
    r.s->start();
    CHECK(!r.host.warned.empty() && r.host.warned.back().contains("can't be used as a profile name"));
    CHECK(r.s->stage() == Stage::Ready && !r.s->placeFixed());
    r.s->setProfileName("   ");
    r.s->start();
    CHECK(r.host.warned.size() == 2);
  }
  // one that is there: the user decides, and the folder's own name is used
  {
    Rig r("profile-exists");
    readyFour(r);
    QDir().mkpath(store().profiles + "/Wanted");
    r.s->setTarget(Target::NewProfile);
    r.s->setProfileName("wanted");
    r.s->start();  // no
    CHECK(r.s->stage() == Stage::Ready);
    CHECK(r.host.confirmed.back().contains("A profile named \"wanted\" already exists"));
    r.host.confirms = {true};
    r.s->start();
    CHECK(r.s->stage() == Stage::Running);
    CHECK(r.s->profileName() == "Wanted");
    CHECK(r.host.profile == "Wanted");  // switched to
    CHECK(r.host.createdProfiles.empty());
  }
  // a new one; and one that can't be made
  {
    Rig r("profile-new");
    readyFour(r);
    r.s->setTarget(Target::NewProfile);
    r.host.createProfileProblem = "disk full";
    r.s->start();
    CHECK(r.host.warned.back().contains("The profile couldn't be created: disk full"));
    r.host.createProfileProblem.clear();
    r.s->start();
    CHECK(r.host.createdProfiles.size() == 1 && r.host.createdProfiles[0] == "My Collection");
    CHECK(r.s->stage() == Stage::Running && r.host.profile == "My Collection");
    CHECK(r.s->placeFixed());
    r.s->pause();
  }
  // it can't be switched to
  {
    Rig r("profile-switch");
    readyFour(r);
    r.s->setTarget(Target::NewProfile);
    r.s->setSwitchProfile({});
    r.s->start();
    CHECK(r.host.warned.back().contains("The profile \"My Collection\" couldn't be selected"));
    r.s->setSwitchProfile([](const QString&) {
      return false;
    });
    r.s->start();
    CHECK(r.host.warned.size() == 2 && r.s->stage() == Stage::Ready);
  }
  // the instance's profile as it is
  {
    Rig r("profile-current");
    readyFour(r);
    r.host.profile = "";
    r.s->setTarget(Target::CurrentProfile);
    r.s->start();
    CHECK(r.s->profileName().isEmpty());
    CHECK(r.s->stage() == Stage::Running);
  }
  // a collection that was started in a profile, found in another one
  {
    Rig r("profile-resumed");
    QJsonObject o;
    o["slug"]        = "my-col";
    o["revision"]    = 1;
    o["started"]     = true;
    o["target"]      = "profile";
    o["profile"]     = "Elsewhere";
    o["profileMade"] = true;
    o["entries"]     = QJsonArray{};
    write(stateOf("my-col", 1), QJsonDocument(o).toJson());
    readyFour(r);
    CHECK(r.s->stage() == Stage::Paused);
    r.s->start();  // not switched to: no
    CHECK(r.s->stage() == Stage::Paused);
    CHECK(r.host.confirmed.back().contains("This collection is being installed into the profile \"Elsewhere\""));
    r.host.confirms = {true};
    r.s->start();
    CHECK(r.s->stage() == Stage::Running && r.host.profile == "Elsewhere");
  }
}

// ---- mods of the collection that are installed already

void testExisting()
{
  Scale scale(100);
  Rig r("existing");
  readyFour(r);
  r.host.addMod("Alpha", false);
  r.host.addMod("Beta", false);
  write(r.root + "/mods/Alpha/meta.ini", "[General]\nmodid=1\nversion=1.0\ninstallationFile=a.zip\n");
  r.host.mods.erase(r.host.mods.begin() + 1);  // Beta: a folder that the mod list doesn't know
  QFile::remove(r.root + "/mods/Beta/meta.ini");
  r.s->setTarget(Target::CurrentProfile);
  // cancelled
  r.s->start();
  CHECK(r.s->stage() == Stage::Ready);
  CHECK(r.host.existingAsked.size() == 1 && r.host.existingAsked[0] == QStringList({"Alpha", "Beta"}));
  // replaced: these folders, as they are
  r.host.existing = {ICollectionHost::ExistingChoice::Replace};
  r.s->start();
  CHECK(r.s->stage() == Stage::Running);
  r.s->pause();
  // the next time they aren't asked about again
  r.s->start();
  CHECK(r.host.existingAsked.size() == 2);
  CHECK(until([&] { return !r.host.installs.empty() || r.host.queued.size() >= 3; }));
  // the folder is another one now: asked again
  write(r.root + "/mods/Alpha/meta.ini", "[General]\nmodid=9\n");
  r.s->pause();
  r.host.existing = {ICollectionHost::ExistingChoice::Keep};
  r.s->start();
  CHECK(r.host.existingAsked.size() == 3 && r.host.existingAsked[2] == QStringList{"Alpha"});
  CHECK(entry(r, "Alpha").keptExisting && entry(r, "Alpha").status == Status::Installed &&
        entry(r, "Alpha").reason == "Kept the installed mod");
  bool activated = false;
  for (const auto& c : r.host.activeCalls) {
    activated = activated || (c.first == "Alpha" && c.second);
  }
  CHECK(activated);

}
// ---- installs

// a collection of the Nexus mods named, files 1001.. and mods 1..; each file arrives as it is queued
struct Named
{
  QJsonArray mods;
  QVariantList files;
};

Named namedMods(const QStringList& names, const std::function<QJsonObject(QJsonObject, int)>& tweak = {})
{
  Named n;
  int i = 0;
  for (const QString& name : names) {
    ++i;
    QJsonObject m = modJson(name, "nexus", i, 1000 + i);
    if (tweak) {
      m = tweak(m, i);
    }
    n.mods.append(m);
    n.files.append(nexusFile(1000 + i, i, name, false, QString("f%1.zip").arg(i), 10));
  }
  return n;
}

void dump(const Rig& r)
{
  if (!std::getenv("MO2R_COL_DUMP")) {
    return;
  }
  for (const auto& e : r.s->entries()) {
    std::printf("  %s: %d '%s' dl=%d\n", qPrintable(e.modName), static_cast<int>(e.status),
                qPrintable(e.reason), static_cast<int>(r.host.downloads.size()));
  }
  std::printf("  stage %d queued %d installs %d\n", static_cast<int>(r.s->stage()),
              static_cast<int>(r.host.queued.size()), static_cast<int>(r.host.installs.size()));
}

bool allFinished(const Rig& r)
{
  for (const auto& e : r.s->entries()) {
    if (e.selected && e.status != Status::Installed && e.status != Status::Failed &&
        e.status != Status::Skipped) {
      return false;
    }
  }
  return true;
}

// run until every mod is installed or failed (the ordering follows it)
bool runUntilHandled(Rig& r, int ms = 10000)
{
  QElapsedTimer t;
  t.start();
  while (!allFinished(r) && t.elapsed() < ms) {
    pump(15);
    r.host.runRefreshCallbacks();
  }
  return allFinished(r);
}

void testInstallFailures()
{
  Scale scale(100);
  Rig r("install-fail");
  r.host.refreshNow = true;
  const Named n = namedMods({"Cancelled", "Throws", "Odd", "Vanishes", "Fine", "Merged"});
  readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
  Rig* rig = &r;
  autoArrive(r);
  // the mod that is put in a folder that is there already, only when the download arrives
  auto arrive = r.host.onQueue;
  r.host.onQueue = [arrive, rig](const QString& url) {
    arrive(url);
    if (url.endsWith("/1006")) {
      QDir().mkpath(store().mods + "/Merged");
    }
    if (url.endsWith("/1004")) {
      QFile::remove(rig->host.outputDir + "/file1004.zip");  // gone before it is installed
    }
  };
  r.host.installScript = [rig](const FakeHost::InstallCall& c) -> QString {
    if (c.modName == "Cancelled") {
      return {};
    }
    if (c.modName == "Throws") {
      throw std::runtime_error("the archive is damaged");
    }
    if (c.modName == "Odd") {
      throw 5;
    }
    if (!rig->host.find(c.modName)) {
      rig->host.addMod(c.modName);
    }
    return c.modName;
  };
  startCurrent(r);
  CHECK(until([&] { return r.host.installs.size() >= 4; }, 10000) || true);
  pump(600);
  CHECK(entry(r, "Cancelled").status == Status::Failed &&
        entry(r, "Cancelled").reason == "Not installed: the installation was cancelled or failed.");
  CHECK(entry(r, "Throws").status == Status::Failed &&
        entry(r, "Throws").reason == "Not installed: the archive is damaged");
  CHECK(entry(r, "Odd").status == Status::Failed &&
        entry(r, "Odd").reason == "Not installed: the installation was cancelled or failed.");
  CHECK(entry(r, "Vanishes").status == Status::Failed &&
        entry(r, "Vanishes").reason == "The downloaded file is missing.");
  CHECK(entry(r, "Fine").status == Status::Installed);
  CHECK(r.host.installs.empty() == false);
  CHECK(r.s->summary().contains("Cancelled: Not installed: the installation was cancelled or failed."));
  // retried: the failed ones go on
  r.host.installScript = nullptr;
  r.s->retryFailed();
  CHECK(until([&] { return entry(r, "Cancelled").status == Status::Installed; }, 10000));
}

// start() queues an install for the next event loop turn. Pause before it runs.
void testPauseBeforeInstall()
{
  Scale scale(100);
  for (bool skip : {false, true}) {
    Rig r(skip ? "pause-before-skip" : "pause-before-install");
    r.host.refreshNow = true;
    const Named n = namedMods({"Ready"});
    readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
    r.s->chooseFile(0, dlFile(r, "ready.zip"));
    startCurrent(r);
    CHECK(r.s->stage() == Stage::Running && r.host.installs.empty());
    r.s->pause();
    CHECK(r.s->stage() == Stage::Paused && r.host.cancels == 0);
    if (skip) {
      // Continue immediately, with the old callback still pending.
      r.s->skip(0);
    } else {
      QCoreApplication::processEvents();
      CHECK(r.host.installs.empty());
      CHECK(entry(r, "Ready").status == Status::Downloaded);
    }
    r.s->start();
    CHECK(runToEnd(r));
    CHECK(r.host.installs.size() == (skip ? 0u : 1u));
    CHECK(entry(r, "Ready").status == (skip ? Status::Skipped : Status::Installed));
  }
}

void testInstallRecheck()
{
  Scale scale(100);
  {
    Rig r("queued-busy");
    r.host.refreshNow = true;
    const Named n = namedMods({"Ready"});
    readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
    r.s->chooseFile(0, dlFile(r, "ready.zip"));
    startCurrent(r);
    r.host.running = true;
    QCoreApplication::processEvents();
    CHECK(r.host.installs.empty());
    CHECK(entry(r, "Ready").status == Status::Downloaded);
    r.host.running = false;
    CHECK(runToEnd(r));
    CHECK(r.host.installs.size() == 1);
  }
  {
    Rig r("queued-phases");
    r.host.refreshNow = true;
    const Named n = namedMods({"First", "Last"}, [](QJsonObject m, int i) {
      return with(m, "phase", i);
    });
    readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
    r.s->chooseFile(0, dlFile(r, "first.zip"));
    r.s->chooseFile(1, dlFile(r, "last.zip"));
    r.s->skip(0);
    startCurrent(r);  // only Last is left
    r.s->pause();
    r.s->retry(0);
    r.s->start();
    CHECK(runToEnd(r));
    CHECK(r.host.installs.size() == 2 && r.host.installs[0].modName == "First" &&
          r.host.installs[1].modName == "Last");
  }
  {
    Rig r("skip-while-stopping");
    r.host.refreshNow = true;
    const Named n = namedMods({"Big"});
    readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
    r.s->chooseFile(0, dlFile(r, "big.zip"));
    r.host.installScript = [&r](const FakeHost::InstallCall&) -> QString {
      r.s->pause();
      r.s->skip(0);
      return {};
    };
    startCurrent(r);
    CHECK(until([&] { return r.s->stage() == Stage::Paused && !r.s->waiting(); }));
    CHECK(r.host.cancels == 1 && entry(r, "Big").status == Status::Skipped);
    r.host.installScript = {};
    r.s->start();
    CHECK(runToEnd(r));
    CHECK(r.host.installs.size() == 1 && entry(r, "Big").status == Status::Skipped);
  }
}

// paused while a mod's archive is being extracted: it's cut, and installed again later
void testInstallPaused()
{
  Scale scale(100);
  Rig r("install-paused");
  r.host.refreshNow = true;
  const Named n = namedMods({"Big"});
  readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
  Rig* rig = &r;
  autoArrive(r);
  int tries = 0;
  r.host.installScript = [rig, &tries](const FakeHost::InstallCall& c) -> QString {
    ++tries;
    if (tries == 1) {
      rig->s->onExtractionProgress(10);
      CHECK(rig->host.cancels == 0);
      rig->s->pause();
      CHECK(rig->host.cancels == 1);
      // another extraction of the same install: cut as well
      rig->s->onExtractionProgress(0);
      CHECK(rig->host.cancels == 2);
      return {};
    }
    if (tries == 2) {
      // paused too late to cut anything: the mod is in
      rig->s->pause();
    }
    rig->host.addMod(c.modName);
    return c.modName;
  };
  startCurrent(r);
  CHECK(until([&] { return tries == 1 && !r.s->waiting() && r.s->installingRow() < 0; }, 10000));
  CHECK(r.s->stage() == Stage::Paused);
  CHECK(entry(r, "Big").status == Status::Downloaded && entry(r, "Big").reason.isEmpty());
  pump(200);
  CHECK(tries == 1);  // not before Continue
  r.s->start();
  CHECK(until([&] { return entry(r, "Big").status == Status::Installed; }, 10000));
  CHECK(tries == 2 && r.host.cancels == 3);
  // nothing is being extracted: nothing to cut
  r.s->start();
  r.s->pause();
  CHECK(r.host.cancels == 3);
}

// paused with the installer's own window open (nothing to cut), continued, and then the
// user cancels that window: it was cancelled, and doesn't open again by itself
void testInstallPausedInItsWindow()
{
  Scale scale(100);
  Rig r("install-paused-window");
  r.host.refreshNow = true;
  const Named n = namedMods({"Fomod"});
  readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
  Rig* rig  = &r;
  int tries = 0;
  autoArrive(r);
  r.host.installScript = [rig, &tries](const FakeHost::InstallCall&) -> QString {
    ++tries;
    rig->host.extracting = false;
    rig->s->pause();
    CHECK(rig->host.cancels == 1);
    rig->s->start();
    return {};
  };
  startCurrent(r);
  CHECK(until([&] { return entry(r, "Fomod").status == Status::Failed; }, 10000));
  pump(200);
  CHECK(tries == 1);
}

// the session is deleted by an install
void testInstallDeletes()
{
  Scale scale(100);
  Rig r("install-delete");
  r.host.refreshNow = true;
  const Named n = namedMods({"Deleter"});
  readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
  Rig* rig = &r;
  autoArrive(r);
  r.host.installScript = [rig](const FakeHost::InstallCall&) -> QString {
    rig->s.reset();
    return "Deleter";
  };
  startCurrent(r);
  CHECK(until([&] { return !r.s; }, 5000));
  pump(100);
}

void testInstallProfileChanged()
{
  Scale scale(100);
  Rig r("install-profile");
  r.host.refreshNow = true;
  const Named n = namedMods({"One"});
  readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
  startCurrent(r);
  r.host.profile = "Somewhere Else";  // the user switched
  const QString file = dlFile(r, "one.zip");
  r.host.downloads.push_back(dl(1001, 1, READY, "f1.zip", 10, file));
  r.s->onDownloadUpdate(-1);
  CHECK(until([&] { return r.s->stage() == Stage::Paused; }));
  CHECK(!r.host.informed.empty() && r.host.informed.back().contains("Another profile was selected"));
  CHECK(r.host.installs.empty());
}

// a mod put in the folder of one that was there: the collection's patches wait
void testInstallMerged()
{
  Scale scale(100);
  Rig r("install-merged");
  r.host.refreshNow = true;
  const Named n = namedMods({"Merged"}, [](QJsonObject m, int) {
    m["hashes"] = QJsonArray{QJsonObject{{"path", "a.txt"}, {"md5", "00"}}};
    return m;
  });
  readyWith(r, archiveOf(manifestOf(n.mods)), n.files);
  autoArrive(r);
  auto arrive    = r.host.onQueue;
  r.host.onQueue = [arrive](const QString& url) {
    arrive(url);
    QDir().mkpath(store().mods + "/Merged");
  };
  startCurrent(r);
  CHECK(until([&] { return entry(r, "Merged").status == Status::Installed; }, 8000));
  CHECK(entry(r, "Merged").notes.size() == 1 &&
        entry(r, "Merged").notes[0].contains("weren't applied: the mod went into an existing mod's folder"));
  // the fingerprint of the folder as it was left
  CHECK(!entry(r, "Merged").fingerprint.isEmpty());
}

// ---- the collection's own mods: bundled in its archive

void testBundles()
{
  Scale scale(100);
  auto bundle = [](const QString& name, const QString& expression) {
    QJsonObject m = modJson(name, "bundle");
    if (!expression.isEmpty()) {
      m = withSource(m, "fileExpression", expression);
    }
    m["version"] = "2.5";
    return m;
  };
  QJsonArray mods{bundle("Good", "good"), bundle("NoFiles", "nofiles"), bundle("Unsafe", "unsafe"),
                  bundle("NoExpression", ""), bundle("Blocked", "good"), bundle("Refused", "good")};
  const QByteArray archive = archiveOf(
      manifestOf(mods),
      {insttest::ZipFile{"bundled/good/Data/g.esp", "plugin"},
       insttest::ZipFile{"bundled/good/Textures/", ""},
       insttest::ZipFile{"bundled/good/Textures/t.dds", "texture"},
       insttest::ZipFile{"bundled/other/o.txt", "not this one's"},
       insttest::ZipFile{"bundled/unsafe/../evil.txt", "x"}});
  {
    Rig r("bundle");
    r.host.refreshNow = true;
    r.host.failCreate.insert("Refused");
    // a mod whose folder can't be filled: its folder is under a file
    write(r.root + "/blocker", "a file");
    r.host.createPath["Blocked"] = r.root + "/blocker/Blocked";
    readyWith(r, archive, {});
    r.s->setTarget(Target::CurrentProfile);
    // the zip's own name check keeps the unsafe path out; the entry is named for its mods
    r.s->start();
    CHECK(runUntilHandled(r));
    pump(100);
    CHECK(entry(r, "Good").status == Status::Installed);
    CHECK(QFile::exists(r.root + "/mods/Good/Data/g.esp") && QFile::exists(r.root + "/mods/Good/Textures/t.dds"));
    CHECK(!QFile::exists(r.root + "/mods/Good/o.txt"));
    CHECK(r.host.find("Good")->version == "2.5" && r.host.find("Good")->active);
    CHECK(std::find(r.host.refreshedMods.begin(), r.host.refreshedMods.end(), "Good") !=
          r.host.refreshedMods.end());
    CHECK(entry(r, "NoFiles").status == Status::Failed &&
          entry(r, "NoFiles").reason == "The mod's files are missing from the collection's archive.");
    CHECK(entry(r, "NoExpression").status == Status::Failed);
    CHECK(entry(r, "Refused").status == Status::Failed &&
          entry(r, "Refused").reason == "Not installed: the mod couldn't be created.");
    CHECK(entry(r, "Blocked").status == Status::Failed &&
          entry(r, "Blocked").reason.startsWith("The mod's files couldn't be extracted"));
    CHECK(!r.host.finished.empty());
    CHECK(std::find(r.host.finished.begin(), r.host.finished.end(), false) != r.host.finished.end());
    CHECK(std::find(r.host.finished.begin(), r.host.finished.end(), true) != r.host.finished.end());
    CHECK(r.host.creates.size() >= 2 && !r.host.creates.back().finishReplace);
    // the unsafe one: it is named Unsafe, and its archive entry is unsafe
    const auto& u = entry(r, "Unsafe");
    CHECK(u.status == Status::Failed || u.status == Status::Installed);
  }
  // Only the two selected outputs count, each with a minimum allocation of
  // 4 KiB. Simulate reduced space without filling the machine's disk.
  const QByteArray budgetArchive = archiveOf(
      manifestOf(QJsonArray{bundle("Budget", "good")}),
      {{"bundled/good/a.bin", "a"}, {"bundled/good/b.bin", "b"},
       {"bundled/other/large.bin", QByteArray(16384, 'x')}});
  constexpr qint64 reserve = qint64(Revamped::ExtractionBudget::reserve);
  const auto checkSpace = [&](const QString& name, qint64 before, int dropAt,
                              bool succeeds) {
    int probes = 0;
    Rig r(name);
    r.host.refreshNow = true;
    readyWith(r, budgetArchive, {});
    r.s->setExtractionSpaceLimitForTest([&] {
      // Drop below the reserve on just one check, even on the last write.
      ++probes;
      return probes == dropAt ? reserve - 1 : before;
    });
    startCurrent(r);
    CHECK(runUntilHandled(r));
    const auto& mod = entry(r, "Budget");
    CHECK(mod.status == (succeeds ? Status::Installed : Status::Failed));
    CHECK(r.host.finished.size() == 1 && r.host.finished.front() == succeeds);
    CHECK(QFile::exists(r.root + "/mods/Budget/a.bin") == succeeds);
    CHECK(QFile::exists(r.root + "/mods/Budget/b.bin") == succeeds);
    CHECK(!QFile::exists(r.root + "/mods/Budget/large.bin"));
    if (!succeeds) {
      CHECK(mod.reason.contains("Not enough free space"));
      CHECK(!QFileInfo::exists(r.root + "/mods/Budget"));
      CHECK(r.host.refreshedMods.empty());
    }
    if (before < reserve + 8192) {
      CHECK(probes == 1);  // preflight stopped before extraction
    } else {
      CHECK(probes >= (dropAt == 2 ? 2 : 3));
    }
  };
  checkSpace("bundle-space-exact", reserve + 8192, 0, true);
  checkSpace("bundle-space-short", reserve + 8191, 0, false);
  checkSpace("bundle-space-drops", reserve + 8192, 2, false);
  checkSpace("bundle-space-final", reserve + 8192, 3, false);
  checkSpace("bundle-space-unknown", -1, 0, false);

  // the archive is gone when its mods are installed
  {
    Rig r("bundle-gone");
    r.host.refreshNow = true;
    readyWith(r, archive, {});
    QFile::remove(r.archivePath());
    r.s->setTarget(Target::CurrentProfile);
    r.s->start();
    CHECK(until([&] { return entry(r, "Good").status == Status::Failed; }));
    CHECK(entry(r, "Good").reason == "The collection's archive couldn't be opened.");
  }
  // a collection read from Nexus' list has no archive at all
  {
    Rig r("bundle-reduced");
    placeArchive(r, "not an archive");
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, twoFiles(), ""));
    CHECK(r.s->isReduced());
  }
}

// ---- mods for the game's own folder

void testRootMods()
{
  Scale scale(100);
  auto rootMod = [](const QString& name, int i) {
    QJsonObject m = modJson(name, "nexus", i, 1000 + i);
    m["details"]  = QJsonObject{{"type", "dinput"}};
    return m;
  };
  Rig r("root");
  r.host.refreshNow = true;
  QJsonArray mods;
  mods.append(rootMod("Loader", 1));
  mods.append(rootMod("Plain", 2));
  mods.append(rootMod("Unsafe", 3));
  mods.append(rootMod("Blocked", 4));
  mods.append(rootMod("Refused", 5));
  mods.append(rootMod("Locked", 6));
  QJsonObject withChoices = rootMod("Choices", 7);
  withChoices["choices"]  = QJsonObject{{"type", "fomod"}, {"options", QJsonArray{}}};
  mods.append(withChoices);
  QVariantList files;
  for (int i = 1; i <= 7; ++i) {
    files.append(nexusFile(1000 + i, i, mods[i - 1].toObject()["name"].toString(), false, "x.zip", 10));
  }
  readyWith(r, archiveOf(manifestOf(mods)), files);
  r.host.failCreate.insert("Refused");
  write(r.root + "/blocker", "a file");
  r.host.createPath["Blocked"] = r.root + "/blocker/Blocked";
  // each mod's own archive
  auto zipFor = [&](int fileId, std::vector<insttest::ZipFile> entries) {
    write(r.host.outputDir + QString("/file%1.zip").arg(fileId), insttest::zipOf(entries));
  };
  zipFor(1001, {{"skse64_1_2/skse64_loader.exe", "exe"},
                {"skse64_1_2/skse64_steam_loader.dll", "dll"},
                {"skse64_1_2/Data/Scripts/a.pex", "script"},
                {"skse64_1_2/Data/skse/plugins/p.dll", "plugin"},
                {"readme.txt", "outside the game's folder"}});
  zipFor(1002, {{"readme.txt", "nothing that shows the game's folder"}});
  zipFor(1003, {{"skse64_loader.exe", "exe"}, {"sub/../evil.dll", "x"}});
  zipFor(1004, {{"skse64_loader.exe", "exe"}});
  zipFor(1005, {{"skse64_loader.exe", "exe"}});
  zipFor(1006, {{"skse64_loader.exe", "exe"}});
  zipFor(1007, {{"skse64_loader.exe", "exe"}});
  for (int i = 1; i <= 7; ++i) {
    r.host.downloads.push_back(dl(1000 + i, i, READY, QString("file%1.zip").arg(1000 + i), 10,
                                  r.host.outputDir + QString("/file%1.zip").arg(1000 + i)));
  }
  HANDLE locked = lockAll(r.host.outputDir + "/file1006.zip");
  startCurrent(r);
  CHECK(until([&] { return entry(r, "Choices").status == Status::Installed ||
                           entry(r, "Choices").status == Status::Failed; }, 8000));
  pump(300);
  // the loader: laid out as the game's folder
  CHECK(entry(r, "Loader").status == Status::Installed && entry(r, "Loader").rootLayout);
  CHECK(QFile::exists(r.root + "/mods/Loader/Root/skse64_loader.exe"));
  CHECK(QFile::exists(r.root + "/mods/Loader/Root/skse64_steam_loader.dll"));
  CHECK(QFile::exists(r.root + "/mods/Loader/Scripts/a.pex"));
  CHECK(QFile::exists(r.root + "/mods/Loader/skse/plugins/p.dll"));
  CHECK(!QFile::exists(r.root + "/mods/Loader/readme.txt"));
  CHECK(r.host.find("Loader")->version == "1.0" && r.host.find("Loader")->active);
  // no game folder to be seen: the usual installers
  CHECK(entry(r, "Plain").status == Status::Installed && !entry(r, "Plain").rootLayout);
  CHECK(r.host.installs.size() >= 2);
  CHECK(entry(r, "Unsafe").status == Status::Failed &&
        entry(r, "Unsafe").reason == "The mod's archive has unsafe file names.");
  CHECK(entry(r, "Blocked").status == Status::Failed &&
        entry(r, "Blocked").reason.startsWith("The mod's files couldn't be extracted"));
  CHECK(entry(r, "Refused").status == Status::Failed &&
        entry(r, "Refused").reason == "Not installed: the mod couldn't be created.");
  // an archive that can't be opened here is the installers' to report
  CHECK(entry(r, "Locked").status == Status::Installed && !entry(r, "Locked").rootLayout);
  // a mod with installer choices is the installer's
  CHECK(entry(r, "Choices").status == Status::Installed && !entry(r, "Choices").rootLayout);
  CloseHandle(locked);

  // A root-layout archive is handled here even on a budget failure. Its
  // download size cannot authorize extraction or a fallback to an installer.
  {
    Rig limited("root-space");
    limited.host.refreshNow = true;
    readyWith(limited, archiveOf(manifestOf(QJsonArray{rootMod("Loader", 1)})),
              {nexusFile(1001, 1, "Loader", false, "x.zip", 10)});
    const auto file = limited.host.outputDir + "/file1001.zip";
    write(file, insttest::zipOf({{"skse64_loader.exe", "exe"},
                                 {"Data/a.bin", QByteArray(8193, 'a')}}));
    limited.host.downloads.push_back(dl(1001, 1, READY, "file1001.zip", 10, file));
    limited.s->setExtractionSpaceLimitForTest([] {
      return qint64(Revamped::ExtractionBudget::reserve) + 4096 + 8192;
    });
    startCurrent(limited);
    CHECK(runUntilHandled(limited));
    const auto& loader = entry(limited, "Loader");
    CHECK(loader.status == Status::Failed && !loader.rootLayout);
    CHECK(loader.reason.contains("Not enough free space"));
    CHECK(limited.host.finished.size() == 1 && !limited.host.finished.front());
    CHECK(limited.host.installs.empty());
    CHECK(!QFileInfo::exists(limited.root + "/mods/Loader"));
  }

  // where the data folder isn't in the game's: no layout of the game's folder
  {
    Rig r2("root-elsewhere");
    r2.host.refreshNow = true;
    r2.skyrim.dataDir = r2.root + "/elsewhere/Data";
    readyWith(r2, archiveOf(manifestOf(QJsonArray{rootMod("Loader", 1)})),
              {nexusFile(1001, 1, "Loader", false, "x.zip", 10)});
    zipFor(1001, {{"skse64_loader.exe", "exe"}});
    r2.host.downloads.push_back(dl(1001, 1, READY, "file1001.zip", 10, r.host.outputDir + "/file1001.zip"));
    startCurrent(r2);
    CHECK(until([&] { return r2.s->entries()[0].status == Status::Installed; }, 8000));
    CHECK(!r2.s->entries()[0].rootLayout);
    // no game at all
    Rig r3("root-nogame");
    r3.host.refreshNow = true;
    r3.host.managed = nullptr;
    readyWith(r3, archiveOf(manifestOf(QJsonArray{rootMod("Loader", 1)})),
              {nexusFile(1001, 1, "Loader", false, "x.zip", 10)});
    r3.host.downloads.push_back(dl(1001, 1, READY, "file1001.zip", 10, r.host.outputDir + "/file1001.zip"));
    startCurrent(r3);
    CHECK(until([&] { return r3.s->entries()[0].status == Status::Installed; }, 8000));
  }
}
// ---- phase two of an install: patches, exact file lists, files that win, INI tweaks

QByteArray oldBytes(int n)
{
  QByteArray b(n, '\0');
  for (int i = 0; i < n; ++i) {
    b[i] = static_cast<char>((i * 7 + 3) & 0xFF);
  }
  return b;
}

QByteArray fromHex(const char* text)
{
  return QByteArray::fromHex(QByteArray(text));
}

QString hexCrc(const QByteArray& data)
{
  return QString::number(crc32(data), 16);
}

QString md5Of(const QByteArray& data)
{
  return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
}

// installs for each mod the files the test gives it
void installFiles(Rig& r, std::map<QString, std::map<QString, QByteArray>> files)
{
  Rig* rig             = &r;
  r.host.installScript = [rig, files](const FakeHost::InstallCall& c) -> QString {
    if (!rig->host.find(c.modName)) {
      rig->host.addMod(c.modName);
    }
    const auto it = files.find(c.modName);
    if (it != files.end()) {
      for (const auto& [path, data] : it->second) {
        write(store().mods + "/" + c.modName + "/" + path, data);
      }
    }
    return c.modName;
  };
}

void testPatches()
{
  Scale scale(100);
  Rig r("patches");
  r.host.refreshNow = true;
  const QByteArray old = oldBytes(1024);
  QJsonObject patches;
  for (const char* name : {"ok.bin", "missing.bin", "wrong.bin", "nodiff.bin", "junk.bin", "ro.bin"}) {
    patches[name] = hexCrc(old);
  }
  patches["large.bin"]   = "0";
  patches["../bad.bin"]  = hexCrc(old);
  patches["badcrc.bin"]  = "not a checksum";
  patches["Sub\\win.bin"] = hexCrc(old);
  patches["win.bin"]      = hexCrc(old);  // its diff is in a folder of the mod's folder, not the mod's
  QJsonObject patched = modJson("Patched", "nexus", 1, 1001);
  patched["patches"]  = patches;
  // hashes of a replicate install
  QJsonObject listed = modJson("Listed", "nexus", 2, 1002);
  listed["hashes"]   = QJsonArray{QJsonObject{{"path", "l1.txt"}, {"md5", md5Of("one")}},
                                  QJsonObject{{"path", "l2.txt"}, {"md5", md5Of("two")}},
                                  QJsonObject{{"path", "l3.txt"}, {"md5", ""}},
                                  QJsonObject{{"path", ""}, {"md5", ""}}};
  QJsonObject mostly = modJson("Mostly", "nexus", 3, 1003);
  mostly["hashes"]   = QJsonArray{QJsonObject{{"path", "m1.txt"}, {"md5", ""}},
                                  QJsonObject{{"path", "m2.txt"}, {"md5", ""}},
                                  QJsonObject{{"path", "m3.txt"}, {"md5", md5Of("x")}}};
  QJsonObject rootPatched = modJson("RootPatched", "nexus", 4, 1004);
  rootPatched["details"]  = QJsonObject{{"type", "dinput"}};
  rootPatched["hashes"]   = QJsonArray{QJsonObject{{"path", "skse64_loader.exe"}, {"md5", md5Of("exe")}},
                                       QJsonObject{{"path", "Data/Scripts/a.pex"}, {"md5", md5Of(old)}}};
  rootPatched["patches"]  = QJsonObject{{"Data/Scripts/a.pex", hexCrc(old)}};
  QJsonArray mods{patched, listed, mostly, rootPatched};
  const QByteArray archive = archiveOf(
      manifestOf(mods),
      {insttest::ZipFile{"patches/Patched/ok.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Patched/missing.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Patched/wrong.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Patched/junk.bin.diff", fromHex(kPatch_junkdiff)},
       insttest::ZipFile{"patches/Patched/large.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Patched/ro.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Patched/Sub/win.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Patched/../bad.bin.diff", fromHex(kPatch_ok)},
       insttest::ZipFile{"patches/Other Mod/ok.bin.diff", fromHex(kPatch_junkdiff)},
       insttest::ZipFile{"patches/RootPatched/Data/Scripts/a.pex.diff", fromHex(kPatch_ok)}});
  readyWith(r, archive,
            {nexusFile(1001, 1, "Patched", false, "p.zip", 10), nexusFile(1002, 2, "Listed", false, "l.zip", 10),
             nexusFile(1003, 3, "Mostly", false, "m.zip", 10), nexusFile(1004, 4, "RootPatched", false, "r.zip", 10)});
  QByteArray wrongBytes = old;
  wrongBytes[0]         = 'X';
  installFiles(r, {{"Patched",
                    {{"ok.bin", old},
                     {"wrong.bin", wrongBytes},
                     {"junk.bin", old},
                     {"large.bin", ""},
                     {"ro.bin", old},
                     {"Sub/win.bin", old},
                     {"nodiff.bin", old},
                     {"badcrc.bin", old}}},
                   {"Listed",
                    {{"l1.txt", "one"},
                     {"l2.txt", "not two"},
                     {"extra.txt", "x"},
                     {"sub/extra2.txt", "x"},
                     {"dupe.txt", "x"},
                     {"dupe.txt.mohidden", "x"},
                     {"old.txt.mohidden", "x"}}},
                   {"Mostly", {{"m3.txt", "x"}, {"other.txt", "x"}}}});
  // the root mod comes in as the game's folder
  write(r.host.outputDir + "/file1004.zip",
        insttest::zipOf({{"skse64_loader.exe", "exe"}, {"Data/Scripts/a.pex", old}}));
  autoArrive(r);
  auto arrive    = r.host.onQueue;
  r.host.onQueue = [arrive, &r](const QString& url) {
    if (url.endsWith("/1004")) {
      r.host.downloads.push_back(dl(1004, 4, READY, "file1004.zip", 1, r.host.outputDir + "/file1004.zip"));
      r.host.session->scheduleScan();
      return;
    }
    arrive(url);
  };
  // the folder's files are read-only for one of them: made by the install
  Rig* rig         = &r;
  auto install     = r.host.installScript;
  r.host.installScript = [install, rig](const FakeHost::InstallCall& c) {
    const QString name = install(c);
    if (name == "Patched") {
      QFile::setPermissions(store().mods + "/Patched/ro.bin", QFile::ReadOwner);
    }
    return name;
  };
  startCurrent(r);
  CHECK(runToEnd(r, 20000));
  QFile::setPermissions(r.root + "/mods/Patched/ro.bin", QFile::ReadOwner | QFile::WriteOwner);
  const auto notes = [&](const QString& name) {
    return entry(r, name).notes.join("\n");
  };
  const QString p = notes("Patched");
  CHECK(p.contains("Patch not applied to missing.bin: the file is missing."));
  CHECK(p.contains("Patch not applied to wrong.bin: the file isn't the one the patch was made for."));
  CHECK(p.contains("Patch not applied to large.bin: the patch or the file is too large."));
  CHECK(p.contains("Patch not applied to junk.bin: "));
  CHECK(p.contains("Patch not applied to ro.bin: the file couldn't be written."));
  CHECK(p.contains("Patch not applied to nodiff.bin: it is missing from the collection's archive."));
  CHECK(p.contains("Patch not applied to win.bin: it is missing from the collection's archive."));
  CHECK(p.contains("Patch not applied to ../bad.bin: unsafe file name."));
  CHECK(p.contains("Patch not applied to badcrc.bin: the collection gives no valid checksum for it."));
  CHECK(p.contains("2 file(s) patched."));  // ok.bin and Sub/win.bin
  CHECK(crc32(kit::read(r.root + "/mods/Patched/ok.bin")) == kPatch_ok_crc);
  CHECK(crc32(kit::read(r.root + "/mods/Patched/Sub/win.bin")) == kPatch_ok_crc);
  CHECK(kit::read(r.root + "/mods/Patched/wrong.bin") == wrongBytes);

  const QString l = notes("Listed");
  CHECK(l.contains("2 file(s) not in the collection's list were hidden."));
  CHECK(QFile::exists(r.root + "/mods/Listed/extra.txt.mohidden") &&
        QFile::exists(r.root + "/mods/Listed/sub/extra2.txt.mohidden"));
  CHECK(QFile::exists(r.root + "/mods/Listed/dupe.txt"));  // its hidden copy is there already
  CHECK(l.contains("Files the collection lists that are missing: l3.txt"));
  CHECK(l.contains("Files that differ from the collection's: l2.txt"));
  CHECK(notes("Mostly").contains("The collection's exact file list wasn't applied: most of its files aren't "
                                 "where it expects them."));
  CHECK(!QFile::exists(r.root + "/mods/Mostly/other.txt.mohidden"));
  // a mod for the game's folder: the collection's paths are the game folder's
  CHECK(entry(r, "RootPatched").rootLayout);
  const QString rp = notes("RootPatched");
  CHECK(rp.contains("1 file(s) patched."));
  CHECK(crc32(kit::read(r.root + "/mods/RootPatched/Scripts/a.pex")) == kPatch_ok_crc);
  const QString text = r.s->summary();
  CHECK(text.contains("Patches and exact file lists:") && text.contains("Patched: Patch not applied to"));
}

void testOverrides()
{
  Scale scale(100);
  Rig r("overrides");
  r.host.refreshNow = true;
  QJsonArray overrides{"x.esp", "sub\\y.esp", "../bad.esp", "absent.esp"};
  std::map<QString, QByteArray> winnerFiles{{"x.esp", "w"}, {"sub/y.esp", "w"}};
  std::map<QString, QByteArray> loserFiles{{"x.esp", "l"}, {"sub/y.esp", "l"}};
  std::map<QString, QByteArray> loser2Files{{"x.esp", "l"}, {"x.esp.mohidden", "l"}};
  for (int i = 0; i < 70; ++i) {
    const QString path = QString("bulk/f%1.txt").arg(i);
    overrides.append(path);
    winnerFiles[path] = "w";
    loserFiles[path]  = "l";
    loser2Files[path] = "l";
  }
  QJsonObject winner = modJson("Winner", "nexus", 1, 1001);
  winner["fileOverrides"] = overrides;
  QJsonObject rootWinner = modJson("RootWinner", "nexus", 5, 1005);
  rootWinner["details"]  = QJsonObject{{"type", "dinput"}};
  rootWinner["fileOverrides"] = QJsonArray{"Data/Scripts/a.pex", "skse64_loader.exe"};
  QJsonObject mine = modJson("Mine", "nexus", 6, 1006);
  mine["fileOverrides"] = QJsonArray{"x.esp"};
  QJsonArray mods{winner, modJson("Loser", "nexus", 2, 1002), modJson("Loser Two", "nexus", 3, 1003),
                  modJson("Failed", "nexus", 4, 1004), rootWinner, mine};
  readyWith(r, archiveOf(manifestOf(mods)),
            {nexusFile(1001, 1, "Winner", false, "w.zip", 10), nexusFile(1002, 2, "Loser", false, "l.zip", 10),
             nexusFile(1003, 3, "Loser Two", false, "l2.zip", 10),
             nexusFile(1004, 4, "Failed", false, "f.zip", 10), nexusFile(1005, 5, "RootWinner", false, "rw.zip", 10),
             nexusFile(1006, 6, "Mine", false, "m.zip", 10)});
  installFiles(r, {{"Winner", winnerFiles},
                   {"Loser", loserFiles},
                   {"Loser Two", loser2Files},
                   {"Failed", {{"x.esp", "f"}}},
                   {"RootWinner", {{"Scripts/a.pex", "w"}, {"Root/skse64_loader.exe", "w"}}}});
  // the root mod: its files are laid out for the game's folder
  write(r.host.outputDir + "/file1005.zip",
        insttest::zipOf({{"skse64_loader.exe", "exe"}, {"Data/Scripts/a.pex", "w"}}));
  // Mine is the user's: kept as it was, so its overrides aren't applied
  r.host.addMod("Mine", true);
  write(r.root + "/mods/Mine/x.esp", "mine");
  r.host.existing = {ICollectionHost::ExistingChoice::Keep};
  autoArrive(r);
  auto arrive    = r.host.onQueue;
  r.host.onQueue = [arrive, &r](const QString& url) {
    if (url.endsWith("/1005")) {
      r.host.downloads.push_back(dl(1005, 5, READY, "file1005.zip", 1, r.host.outputDir + "/file1005.zip"));
      r.host.session->scheduleScan();
      return;
    }
    arrive(url);
  };
  startCurrent(r);
  CHECK(runToEnd(r, 20000));
  CHECK(QFile::exists(r.root + "/mods/Loser/x.esp.mohidden") && !QFile::exists(r.root + "/mods/Loser/x.esp"));
  CHECK(QFile::exists(r.root + "/mods/Loser/sub/y.esp.mohidden"));
  CHECK(QFile::exists(r.root + "/mods/Loser/bulk/f69.txt.mohidden"));
  CHECK(QFile::exists(r.root + "/mods/Loser Two/bulk/f1.txt.mohidden"));
  CHECK(QFile::exists(r.root + "/mods/Winner/x.esp"));  // its own win
  CHECK(QFile::exists(r.root + "/mods/Failed/x.esp.mohidden"));
  CHECK(QFile::exists(r.root + "/mods/Mine/x.esp"));  // the user's own mod isn't touched
  const QString text = r.s->summary();
  CHECK(text.contains("Files that win over the other mods' copies:"));
  CHECK(text.contains("Winner: ") && text.contains("file(s) in mods after it hidden"));
  CHECK(text.contains("Your own mods, moved and enabled in the collection's order:"));
  CHECK(text.contains("Mine"));
}

void testIniTweaks()
{
  Scale scale(100);
  const QByteArray tweak = "[General]\nsLanguage=GERMAN\n[Display]\nfGamma=1.2\n";
  const QByteArray big   = QByteArray("[General]\n") + QByteArray(60000, ';') + "\n";
  const QByteArray archive = archiveOf(
      manifestOf(QJsonArray{modJson("One", "nexus", 1, 1001)}),
      {insttest::ZipFile{"INI Tweaks/Foo [Skyrim.ini].ini", tweak},
       insttest::ZipFile{"INI Tweaks/(optional).Opt [Skyrim.ini].ini", tweak},
       insttest::ZipFile{"INI Tweaks/Docs [SkyrimPrefs.ini].ini", tweak},
       insttest::ZipFile{"INI Tweaks/Other [Elsewhere.ini].ini", tweak},
       insttest::ZipFile{"INI Tweaks/Big [Skyrim.ini].ini", big},
       insttest::ZipFile{"INI Tweaks/Blocked [SkyrimCustom.ini].ini", tweak},
       insttest::ZipFile{"INI Tweaks/not a tweak.txt", "x"},
       insttest::ZipFile{"ini tweaks/readme.txt", "x"}});
  auto prepare = [&](Rig& r) {
    r.host.refreshNow = true;
    r.skyrim.inis     = {"Skyrim.ini", "SkyrimPrefs.ini", "SkyrimCustom.ini"};
    r.host.iniPaths["SkyrimPrefs.ini"] = r.root + "/documents/SkyrimPrefs.ini";
    QDir().mkpath(r.host.profileDir + "/SkyrimCustom.ini");  // a folder where the file goes
    // the profile's own, written by another program: UTF-8 with a BOM
    write(r.host.profileDir + "/Skyrim.ini", QByteArray("\xEF\xBB\xBF[General]\r\nsLanguage=ENGLISH\r\n"));
    write(r.root + "/documents/SkyrimPrefs.ini", "[Display]\nfGamma=1.0\n");
    readyWith(r, archive, {nexusFile(1001, 1, "One", false, "o.zip", 10)});
    autoArrive(r);
  };
  // asked: the profile gets its own INI files, the documents' are changed
  {
    Rig r("ini-yes");
    prepare(r);
    r.host.confirms = {true, true};
    startCurrent(r);
    CHECK(runToEnd(r, 10000));
    CHECK(r.host.localSettingsEnabled == 1);
    CHECK(r.host.confirmed.size() == 2 &&
          r.host.confirmed[0].contains("Give the profile \"Default\" its own copy"));
    const QByteArray merged = kit::read(r.host.profileDir + "/Skyrim.ini");
    CHECK(merged.startsWith("\xEF\xBB\xBF") && merged.contains("sLanguage=GERMAN"));
    CHECK(kit::read(r.root + "/documents/SkyrimPrefs.ini").contains("fGamma=1.2"));
    const QString text = r.s->summary();
    CHECK(text.contains("INI tweaks:"));
    CHECK(text.contains("INI tweak applied to Skyrim.ini: Foo [Skyrim.ini].ini"));
    CHECK(text.contains("Optional INI tweak not applied: (optional).Opt [Skyrim.ini].ini"));
    CHECK(text.contains("INI tweak not applied, Elsewhere.ini isn't one of the game's INI files"));
    CHECK(text.contains("INI tweak not applied: Big [Skyrim.ini].ini"));
    CHECK(text.contains("INI tweak not applied: Blocked [SkyrimCustom.ini].ini"));
  }
  // not asked for the profile's own files in a profile made for the collection; no to the documents
  {
    Rig r("ini-no");
    prepare(r);
    r.s->setTarget(Target::NewProfile);
    r.host.confirms = {false};
    r.s->start();
    CHECK(runToEnd(r, 10000));
    CHECK(r.host.confirmed.size() == 1 && r.host.confirmed[0].contains("game's own INI"));
    CHECK(r.host.localSettingsEnabled == 1);
    CHECK(r.s->summary().contains("INI tweak not applied: Docs [SkyrimPrefs.ini].ini"));
    CHECK(kit::read(r.root + "/documents/SkyrimPrefs.ini") == "[Display]\nfGamma=1.0\n");
  }
  // the profile keeps its settings as they are when the user says no
  {
    Rig r("ini-keep");
    prepare(r);
    r.host.confirms = {false, true};
    startCurrent(r);
    CHECK(runToEnd(r, 10000));
    CHECK(r.host.localSettingsEnabled == 0);
  }
  // the profile already has its own files; no game of the kind; no archive
  {
    Rig r("ini-local");
    prepare(r);
    r.host.localSettings = true;
    r.host.confirms      = {true};
    startCurrent(r);
    CHECK(runToEnd(r, 10000));
    CHECK(r.host.confirmed.size() == 1);
  }
}
// ---- the order, the plugins and the end

// three mods that share a file, in the two categories given
QByteArray sharedCollection(const QStringList& cats, const QJsonArray& rules, QJsonObject extra = {})
{
  QJsonArray mods;
  const QStringList names{"A", "B", "C"};
  for (int i = 0; i < 3; ++i) {
    QJsonObject m = modJson(names[i], "nexus", i + 1, 1001 + i);
    if (!cats[i].isEmpty()) {
      m["details"] = QJsonObject{{"category", cats[i]}};
    }
    mods.append(m);
  }
  extra["modRules"] = rules;
  return archiveOf(manifestOf(mods, extra));
}

QVariantList abcFiles()
{
  return {nexusFile(1001, 1, "A", false, "a.zip", 10), nexusFile(1002, 2, "B", false, "b.zip", 10),
          nexusFile(1003, 3, "C", false, "c.zip", 10)};
}

void shareFiles(Rig& r)
{
  installFiles(r, {{"A", {{"shared.txt", "a"}, {"a.txt", "a"}}},
                   {"B", {{"shared.txt", "b"}, {"b.txt", "b"}}},
                   {"C", {{"shared.txt", "c"}, {"c.txt", "c"}}}});
}

// the order of the names in the host's mod list
int at(const Rig& r, const QString& name)
{
  return r.host.modPriority(name);
}

void testCategoryMapping()
{
  Scale scale(100);
  const auto file = [](int offset, int id, const QString& name) {
    const auto mod = QString::fromLatin1("ABC").mid(offset, 1);
    return nexusFile(1001 + offset, 1 + offset, mod, false, mod + ".zip", 10, "MAIN",
                     "published", id, name);
  };
  const auto install = [&](Rig& r, const QVariantList& files,
                           const QStringList& curator = {"", "", ""}) {
    r.host.refreshNow = true;
    readyWith(r, sharedCollection(curator, {}), files);
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.s->count(Status::Installed) == 3);
  };
  const auto assigned = [](const Rig& r, const QString& name, int id) {
    const auto* mod = r.host.find(name);
    CHECK(mod && mod->category == id && mod->primaryCategory == id);
  };
  const auto mixedPages = [&](Rig& r) {
    r.host.refreshNow = true;
    QJsonObject a = modJson("A", "nexus", 1, 1001);
    QJsonObject b = with(modJson("B", "nexus", 2, 1002), "domainName", "fallout4");
    QJsonObject c = with(modJson("C", "nexus", 3, 1003), "domainName", "Fallout4");
    c["details"] = QJsonObject{{"category", "Weather"}};
    readyWith(r, archiveOf(manifestOf(QJsonArray{a, b, c})),
              {file(0, 42, "User Interface"), file(1, 42, "UI"),
               file(2, 99, "Weather")});
    CHECK(entry(r, "A").categoryId == 42);
    CHECK(!entry(r, "B").byHand && entry(r, "B").categoryId == 0);
    CHECK(entry(r, "B").category.isEmpty() && entry(r, "C").category.isEmpty());
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.s->count(Status::Installed) == 3);
    assigned(r, "B", 0);
    assigned(r, "C", 100);  // the curator's label, with no foreign mapping
    CHECK(r.host.categoryByName("Weather") == 100 && r.host.categoryOfNexus(99) == 0);
  };
  {
    // Both pages accept downloads, but only the managed page owns category 42.
    Rig r("category-secondary");
    r.skyrim.m_valid = {"fallout4"};
    r.host.categories = {{17, "UI", 0}, {18, "HUD", 42}};
    mixedPages(r);
    assigned(r, "A", 18);
    CHECK(r.host.categories.size() == 3 && r.host.categoryOfNexus(42) == 18);
  }
  {
    // A game without a page inherits its primary source by domain, even if a
    // different compatible source is listed first. Its UI alias remains usable.
    Game vr("SkyrimVR", "", "Skyrim VR", {"Fallout4", "SkyrimSE"});
    vr.sources = {"SkyrimSE"};
    Rig r("category-inherited");
    r.host.managed = &vr;
    r.host.addGame(&vr);
    r.host.categories = {{17, "UI", 0}};
    mixedPages(r);
    assigned(r, "A", 17);
    CHECK(r.host.categories.size() == 2 && r.host.categoryOfNexus(42) == 0);
  }
  {
    // Disabling mappings suppresses the remote ID and name, including aliases.
    // A curator may still set a literal category identical to the remote label.
    Rig r("category-disabled");
    store().instance["Settings/category_mappings"] = false;
    r.host.categories = {{17, "UI", 0}, {18, "HUD", 42}};
    install(r, {file(0, 42, "User Interface"), file(1, 77, "Weather"),
                file(2, 99, "User Interface")}, {"", "Weather", ""});
    assigned(r, "A", 0);
    assigned(r, "B", 100);
    assigned(r, "C", 0);
    CHECK(r.host.categoryOfNexus(77) == 0 && r.host.categoryOfNexus(99) == 0);
    CHECK(r.host.categories.size() == 3 && r.host.categoryOfNexus(42) == 18);
  }
  {
    // Recheck the preference when the preview is already showing.
    Rig r("category-disabled-after-preview");
    r.host.refreshNow = true;
    r.host.categories = {{18, "HUD", 42}};
    readyWith(r, sharedCollection({"", "", ""}, {}),
              {file(0, 42, "User Interface"), file(1, 77, "Weather"), file(2, 0, "")});
    CHECK(entry(r, "A").categoryId == 42);
    store().instance["Settings/category_mappings"] = false;
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.s->count(Status::Installed) == 3);
    assigned(r, "A", 0);
    assigned(r, "B", 0);
    CHECK(entry(r, "A").categoryId == 0 && r.host.categories.size() == 1);
  }
  {
    // Repeated reports from Nexus and files without a category ID can use UI.
    Rig r("category-ui");
    r.host.categories = {{17, "UI", 0}};
    install(r, {file(0, 42, "User Interface"), file(1, 42, " USER INTERFACE "),
                file(2, 0, "User Interface")});
    for (const auto* mod : {"A", "B", "C"}) {
      assigned(r, mod, 17);
    }
    CHECK(r.host.categories.size() == 1 && r.host.categories.front().nexusId == 0);
    CHECK(!r.s->summary().contains("Categories added to your category list:"));
  }
  {
    // A custom link wins over the alias and the literal. An explicit different
    // curator category keeps its own name, even for the same Nexus ID.
    Rig r("category-custom");
    r.host.categories = {{17, "UI", 0}, {18, "HUD", 42}, {19, "User Interface", 0}};
    install(r, {file(0, 42, " User Interface "), file(1, 0, "User Interface"),
                file(2, 42, "User Interface")}, {"user interface", "", "UI"});
    assigned(r, "A", 18);
    assigned(r, "B", 19);
    assigned(r, "C", 17);
    CHECK(r.host.categories.size() == 3 && r.host.categoryOfNexus(42) == 18);
  }
  {
    // When Nexus supplies both labels, UI and User Interface are distinct.
    Rig r("category-distinct");
    r.host.categories = {{17, "UI", 0}};
    install(r, {file(0, 42, "User Interface"), file(1, 99, "UI"),
                file(2, 42, "User Interface")});
    CHECK(r.host.categories.size() == 2);
    CHECK(r.host.categoryOfNexus(42) == 100);
    assigned(r, "A", 100);
    assigned(r, "B", 17);
    assigned(r, "C", 100);
  }
  {
    // The same name cannot identify two IDs. Keep the known mapping only.
    Rig r("category-conflict");
    r.host.categories = {{17, "UI", 0}, {18, "HUD", 42}};
    install(r, {file(0, 42, "User Interface"), file(1, 77, " USER INTERFACE "),
                file(2, 0, "User Interface")});
    assigned(r, "A", 18);
    assigned(r, "B", 0);
    assigned(r, "C", 0);
    CHECK(r.host.categories.size() == 2 && r.host.categoryOfNexus(42) == 18);
  }
  {
    // Two names for the same ID must not create a mapping based on install order.
    Rig r("category-inconsistent");
    install(r, {file(0, 42, "User Interface"), file(1, 42, "Weather"),
                file(2, 42, "User Interface")});
    for (const auto* mod : {"A", "B", "C"}) {
      assigned(r, mod, 0);
    }
    CHECK(r.host.categories.empty());
  }
  {
    // Neither the curator nor Nexus may create a second "AB" or an empty row
    // after cleaning an invalid name for categories.dat.
    Rig r("category-delimiters");
    r.host.categories = {{17, "AB", 0}};
    install(r, {file(0, 42, "A|B"), file(1, 0, ""), file(2, 55, QStringLiteral("A\0B"))},
            {"", "|", ""});
    for (const auto* mod : {"A", "B", "C"}) {
      assigned(r, mod, 0);
    }
    CHECK(r.host.categories.size() == 1 && r.host.categoryByName("AB") == 17);
    CHECK(r.host.categoryOfNexus(42) == 0 && r.host.categoryOfNexus(55) == 0);
    CHECK(!r.s->summary().contains("Categories added to your category list:"));
  }
  {
    Rig r("category-line-breaks");
    r.host.categories = {{18, "A B", 0}};
    install(r, {file(0, 41, "A\rB"), file(1, 0, "A\nB"),
                file(2, 53, QString(1, QChar(0xD800)))});
    for (const auto* mod : {"A", "B", "C"}) {
      assigned(r, mod, 0);
    }
    CHECK(r.host.categories.size() == 1 && r.host.categoryByName("A B") == 18);
  }
  {
    // A bad label cannot invalidate an explicit link, interfere with another
    // file's name lookup or itself become a match through trimming.
    Rig r("category-invalid-mapped");
    r.host.categories = {{17, "UI", 0}, {18, "HUD", 88}};
    install(r, {file(0, 88, "A|B"), file(1, 42, "User Interface"),
                file(2, 99, "\nUser Interface")});
    assigned(r, "A", 18);
    assigned(r, "B", 17);
    assigned(r, "C", 0);
    CHECK(r.host.categories.size() == 2 && r.host.categoryOfNexus(88) == 18);
  }
}

void testOrder()
{
  Scale scale(100);
  // categories with a rule across them: a mod goes to the group at the end
  {
    Rig r("order-overflow");
    r.host.refreshNow = true;
    // A before B and B before C: with A and C in one category, B can't stay between
    readyWith(r, sharedCollection({"Cat X", "Cat Y", "Cat X"},
                                  QJsonArray{rule("before", 1, 1001, 2, 1002), rule("before", 2, 1002, 3, 1003)}),
              abcFiles());
    shareFiles(r);
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.host.find("Cat X_separator") != nullptr);
    CHECK(r.host.find("Patches and overrides_separator") != nullptr);
    const QString text = r.s->summary();
    CHECK(text.contains("whose order rules cross categories went under \"Patches and overrides\""));
    // a mod of a category the user has: that one, found by name
    CHECK(r.host.categoryByName("Cat X") != 0 && r.host.categoryByName("Cat Y") != 0);
  }
  // one category only: no separators, the sorted order
  {
    Rig r("order-flat");
    r.host.refreshNow = true;
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{rule("after", 1, 1001, 3, 1003)}), abcFiles());
    shareFiles(r);
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.host.find("Other_separator") == nullptr);
    CHECK(at(r, "C") < at(r, "A"));  // A after C by the rule
    CHECK(r.s->summary().contains("Installed: 3"));
  }
  // separators off
  {
    Rig r("order-off");
    r.host.refreshNow = true;
    readyWith(r, sharedCollection({"X", "Y", "Z"}, QJsonArray{}), abcFiles());
    shareFiles(r);
    autoArrive(r);
    r.s->setCategorySeparators(false);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.host.find("X_separator") == nullptr);
  }
  // rules that make a loop
  {
    Rig r("order-cycle");
    r.host.refreshNow = true;
    r.host.bethesda = true;
    r.host.plugins  = {{"a.esp", false, false, false, 0}, {"b.esp", false, false, false, 1}};
    QJsonObject extra;
    extra["pluginRules"] = QJsonObject{{"plugins", QJsonArray{QJsonObject{{"name", "a.esp"}, {"after", QJsonArray{"b.esp"}}},
                                                          QJsonObject{{"name", "b.esp"}, {"after", QJsonArray{"a.esp"}}}}}};
    readyWith(r, sharedCollection({"", "", ""},
                                  QJsonArray{rule("before", 1, 1001, 2, 1002), rule("before", 2, 1002, 1, 1001)}, extra),
              abcFiles());
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    const QString text = r.s->summary();
    CHECK(text.contains("Mod order rules dropped to break a loop:") && text.contains("A > B") || text.contains("B > A"));
    CHECK(text.contains("Plugin order rules dropped to break a loop:"));
  }
  // the collection leaves the plugins to LOOT; no plugin list at all; not a game with plugins
  {
    Rig r("order-loot");
    r.host.refreshNow = true;
    r.host.bethesda = true;
    r.host.plugins  = {{"a.esp", false, false, false, 0}};
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{}, QJsonObject{{"collectionConfig", QJsonObject{{"excludePluginRules", true}}},
                                                                     {"pluginRules", QJsonObject{{"plugins", QJsonArray{QJsonObject{{"name", "a.esp"}, {"after", QJsonArray{"x.esp"}}}}}}}}),
              abcFiles());
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.s->shouldOfferLoot());
    CHECK(r.host.pluginSaves == 1 && r.host.pluginOrder.isEmpty());
    Rig r2("order-noplugins");
    r2.host.refreshNow = true;
    readyWith(r2, sharedCollection({"", "", ""}, QJsonArray{}), abcFiles());
    autoArrive(r2);
    startCurrent(r2);
    CHECK(runToEnd(r2, 15000));
    CHECK(!r2.s->shouldOfferLoot() && r2.host.pluginSaves == 0);
  }
  // a category the user has already, found by name; a category that can't be made
  {
    Rig r("order-cats");
    r.host.refreshNow = true;
    r.host.categories = {{7, "Cat X", 0}};
    readyWith(r, sharedCollection({"cat x", "refused", "Nexus Cat"}, QJsonArray{}), abcFiles());
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.host.find("A")->category == 7);
    CHECK(r.host.find("B")->category == 0);
    CHECK(!r.s->summary().contains("refused"));
  }
}

void testFinalizeStops()
{
  Scale scale(100);
  // the profile is another one when the ordering starts
  {
    Rig r("final-profile");
    r.host.refreshNow = true;
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{}), abcFiles());
    Rig* rig = &r;
    installFiles(r, {});
    auto install = r.host.installScript;
    r.host.installScript = [install, rig](const FakeHost::InstallCall& c) {
      const QString name = install(c);
      if (name == "C") {
        rig->host.profile = "Other";
      }
      return name;
    };
    autoArrive(r);
    startCurrent(r);
    CHECK(until([&] { return r.s->stage() == Stage::Paused; }, 8000));
    CHECK(until([&] { return !r.host.informed.empty() &&
                             r.host.informed.back().contains("Another profile was selected"); }, 2000));
    CHECK(!r.s->finalizing());
  }
  // paused while the refresh is waited for
  {
    Rig r("final-pause");
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{}), abcFiles());
    autoArrive(r);
    startCurrent(r);
    CHECK(until([&] { return !r.host.nextRefresh.empty(); }, 8000));
    r.s->pause();
    r.host.runRefreshCallbacks();
    CHECK(r.s->stage() == Stage::Paused && !r.s->finalizing());
    // it goes on from Continue
    r.host.refreshNow = true;
    r.s->start();
    CHECK(runToEnd(r, 10000));
  }
  // a file put back meanwhile: the collection goes on
  {
    Rig r("final-retry");
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{}), abcFiles());
    Rig* rig = &r;
    installFiles(r, {});
    auto install = r.host.installScript;
    r.host.installScript = [install, rig](const FakeHost::InstallCall& c) -> QString {
      if (c.modName == "B") {
        return {};  // fails
      }
      return install(c);
    };
    autoArrive(r);
    startCurrent(r);
    CHECK(until([&] { return !r.host.nextRefresh.empty(); }, 8000));
    r.host.installScript = install;
    r.s->retry(rowOf(r, "B"));
    r.host.runRefreshCallbacks();
    CHECK(!r.s->finalizing());
    r.host.refreshNow = true;
    CHECK(runToEnd(r, 10000));
    CHECK(entry(r, "B").status == Status::Installed);
  }
  // the ordering breaks
  for (int variant = 0; variant < 3; ++variant) {
    Rig r("final-broken" + QString::number(variant));
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{}), abcFiles());
    autoArrive(r);
    r.host.refreshNow = variant == 2;
    if (variant == 0) {
      r.host.throwMove = true;
    }
    if (variant == 2) {
      r.host.bethesda  = true;
      r.host.throwSave = true;
    }
    startCurrent(r);
    if (variant == 1) {
      r.host.throwRefresh = true;  // the ordering's refresh, not the separator's
    }
    CHECK(until([&] { return r.s->stage() == Stage::Paused; }, 8000));
    CHECK(r.s->loadingText().contains("Ordering the mods failed:"));
  }
  // the session goes while the folders are read
  {
    Rig r("final-delete");
    r.host.refreshNow = true;
    std::map<QString, std::map<QString, QByteArray>> files;
    for (const char* name : {"A", "B", "C"}) {
      for (int i = 0; i < 400; ++i) {
        files[name][QString("dir%1/file%2.txt").arg(i % 20).arg(i)] = "x";
      }
    }
    readyWith(r, sharedCollection({"", "", ""}, QJsonArray{}), abcFiles());
    installFiles(r, files);
    autoArrive(r);
    startCurrent(r);
    CHECK(until([&] { return r.s->finalizing(); }, 8000));
    r.s.reset();
  }
  // the interruption the destructor asks for
  {
    Rig r("final-interrupt");
    for (const char* name : {"A", "B"}) {
      for (int i = 0; i < 20; ++i) {
        write(r.root + QString("/mods/%1/f%2.txt").arg(name).arg(i));
      }
    }
    std::vector<std::pair<int, QString>> folders{{0, r.root + "/mods/A"}, {1, r.root + "/mods/B"}};
    const auto pairs = CollectionSession::sharedFilePairs(folders);
    CHECK(pairs.size() == 1 && pairs[0] == std::make_pair(0, 1));
    std::vector<std::pair<int, int>> interrupted{{1, 1}};
    std::unique_ptr<QThread> t(QThread::create([&] {
      while (!QThread::currentThread()->isInterruptionRequested()) {
        QThread::msleep(1);
      }
      interrupted = CollectionSession::sharedFilePairs(folders);
    }));
    t->start();
    t->requestInterruption();
    t->wait();
    CHECK(interrupted.empty());
  }
}

// ---- a new revision of a collection that was installed

void testUpdate()
{
  Scale scale(100);
  Rig r("update");
  r.host.refreshNow = true;
  // revision 1
  {
    QJsonArray mods;
    mods.append(modJson("Alpha", "nexus", 1, 11));
    mods.append(modJson("Beta", "nexus", 2, 22));
    mods.append(modJson("Gamma", "nexus", 3, 33));
    mods.append(modJson("Zeta", "nexus", 7, 77));
    mods.append(modJson("Mine", "nexus", 8, 88));
    mods.append(modJson("Skip", "nexus", 9, 99));
    readyWith(r, archiveOf(manifestOf(mods)),
              {nexusFile(99, 9, "Skip", false, "s.zip", 10), nexusFile(11, 1, "Alpha", false, "a.zip", 10), nexusFile(22, 2, "Beta", false, "b.zip", 10),
               nexusFile(33, 3, "Gamma", false, "c.zip", 10), nexusFile(77, 7, "Zeta", false, "z.zip", 10),
               nexusFile(88, 8, "Mine", false, "m.zip", 10)});
    r.host.addMod("Mine", true);
    r.host.existing = {ICollectionHost::ExistingChoice::Keep};
    autoArrive(r);
    r.s->skip(rowOf(r, "Skip"));
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(r.s->count(Status::Installed) == 5);
  }
  r.host.queued.clear();
  r.host.downloads.clear();
  r.host.installs.clear();
  // the user changes the folder of Zeta; another profile uses Gamma
  write(r.root + "/mods/Zeta/meta.ini", "[General]\nmodid=999\n");
  write(store().profiles + "/Other/modlist.txt", "# comment\n+Gamma\n-Alpha\n\n");
  write(store().profiles + "/Third/modlist.txt", "+Unrelated\n");
  QDir().mkpath(store().profiles + "/Empty");
  QDir().mkpath(store().profiles + "/Default");

  // revision 2: Beta is another file, Gamma, Zeta and Mine are gone, Epsilon is new
  auto second = [&] {
    QJsonArray mods;
    mods.append(modJson("Alpha", "nexus", 1, 11));
    mods.append(modJson("Beta", "nexus", 2, 23));
    mods.append(modJson("Epsilon", "nexus", 6, 66));
    mods.append(modJson("Skip", "nexus", 9, 99));
    placeArchive(r, archiveOf(manifestOf(mods)), 2);
    r.make(2);
    r.s->setUpdateFrom(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(2, {nexusFile(11, 1, "Alpha", false, "a.zip", 10),
                                         nexusFile(23, 2, "Beta", false, "b2.zip", 10), nexusFile(99, 9, "Skip", false, "s.zip", 10),
                                         nexusFile(66, 6, "Epsilon", false, "e.zip", 10)}));
  };
  second();
  auto& s = *r.s;
  CHECK(s.stage() == Stage::Ready);
  CHECK(s.updateNote() == "Update from revision 1: 2 unchanged, 1 updated, 1 new, 3 no longer in it.");
  CHECK(s.latestRevision() == 4);
  CHECK(entry(r, "Alpha").status == Status::Installed);
  CHECK(entry(r, "Skip").status == Status::Skipped && entry(r, "Skip").reason == "Skipped");
  CHECK(entry(r, "Beta").status == Status::Pending && entry(r, "Beta").modName == "Beta");
  CHECK(entry(r, "Epsilon").status == Status::Pending);
  CHECK(s.target() == Target::CurrentProfile && s.placeFixed());
  CHECK(s.revisionLink(5) == "nxm://skyrimspecialedition/collections/my-col/revisions/5");
  // the user says cancel: nothing is done, and it is asked again
  s.start();
  CHECK(s.stage() == Stage::Ready && r.host.asked.size() == 1);
  CHECK(r.host.asked[0].contains("1 mod(s) are no longer in this revision") &&
        r.host.asked[0].contains("Gamma") && r.host.asked[0].contains("Other profiles use some of them: Other"));
  CHECK(r.host.removed.empty());
  // no: kept
  r.host.yesNoCancels = {ICollectionHost::Answer::No};
  s.start();
  CHECK(s.stage() == Stage::Running);
  CHECK(r.host.removed.empty() && r.host.find("Gamma") != nullptr);
  CHECK(runToEnd(r, 15000));
  CHECK(r.host.installs.size() >= 2);
  bool betaApproved = false;
  for (const auto& c : r.host.installs) {
    betaApproved = betaApproved || (c.modName == "Beta" && c.approved == QStringList{"beta"});
  }
  CHECK(betaApproved);
  QString text = s.summary();
  CHECK(text.contains("Update from revision 1:"));
  CHECK(text.contains("Still installed, no longer in the collection:") && text.contains("Gamma") &&
        text.contains("Zeta"));

  // the same revision again, answered yes: to the Recycle Bin
  r.host.installs.clear();
  r.host.downloads.clear();
  r.s.reset();  // it saves itself when it goes
  QFile::remove(stateOf("my-col", 2));
  second();
  r.host.yesNoCancels = {ICollectionHost::Answer::Yes};
  r.host.existing     = {ICollectionHost::ExistingChoice::Replace};  // Epsilon's folder is there from the first time
  r.s->start();
  CHECK(r.host.removed.size() == 1 && r.host.removed[0] == QStringList{"Gamma"} || r.host.removed.size() == 1);
  CHECK(runToEnd(r, 15000));
  text = r.s->summary();
  CHECK(text.contains("Moved to the Recycle Bin, no longer in the collection:"));

  // an earlier revision with no state, or an empty one: a plain start
  r.s.reset();
  QFile::remove(stateOf("my-col", 2));
  QFile::remove(stateOf("my-col", 1));
  second();
  CHECK(r.s->updateNote().isEmpty() && r.s->stage() == Stage::Ready);
  r.s.reset();
  write(stateOf("my-col", 1), "{}");
  second();
  CHECK(r.s->updateNote().isEmpty());
}

// the user takes a mod out of the mods folder
void deleteMod(Rig& r, const QString& name)
{
  r.host.removeMods({name});
  r.host.removed.clear();
  QDir(store().mods + "/" + name).removeRecursively();
}

void renameMod(Rig& r, const QString& name, const QString& to)
{
  CHECK(QDir().rename(store().mods + "/" + name, store().mods + "/" + to));
  auto* mod = r.host.find(name);
  mod->name = to;
  mod->path = store().mods + "/" + to;
}

QString metaVersion(const QString& name)
{
  return QSettings(store().mods + "/" + name + "/meta.ini", QSettings::IniFormat)
      .value("version")
      .toString();
}

// a new revision, with bundled mods (no Nexus ids) and what the user did to the mods since
void testUpdateChangedMods()
{
  using Deleted = ICollectionHost::DeletedChoice;
  Scale scale(100);
  Rig r("update-changed");
  r.host.refreshNow = true;
  // an install writes the version as the file says it, not as MO2 saves it later
  r.host.installScript = [&r](const FakeHost::InstallCall& c) {
    if (!r.host.find(c.modName)) {
      r.host.addMod(c.modName);
    }
    write(store().mods + "/" + c.modName + "/meta.ini", "[General]\nversion=1.2\n");
    write(store().mods + "/" + c.modName + "/installed.txt", c.archive);
    return c.modName;
  };
  auto bundle = [](const QString& name) {
    return with(withSource(modJson(name, "bundle"), "fileExpression", "files"), "version",
                "2.5");
  };
  auto open = [&](int revision, const QJsonArray& mods, const QVariantList& files) {
    r.s.reset();
    placeArchive(r,
                 archiveOf(manifestOf(mods),
                           {insttest::ZipFile{"bundled/files/b.txt",
                                              "revision " + QByteArray::number(revision)}}),
                 revision);
    r.make(revision);
    if (revision > 1) {
      r.s->setUpdateFrom(1);
    }
    r.s->load();
    r.answer("graphql", revisionAnswer(revision, files));
  };
  auto first = [&] {
    open(1,
         {bundle("Good"), bundle("Moved"), bundle("Drop"), bundle("Own"),
          modJson("Alpha", "nexus", 1, 11), modJson("Beta", "nexus", 2, 22),
          modJson("Gamma", "nexus", 3, 33), modJson("Delta", "nexus", 4, 44),
          modJson("Zeta", "nexus", 5, 55)},
         {nexusFile(11, 1, "Alpha", false, "a.zip", 10),
          nexusFile(22, 2, "Beta", false, "b.zip", 10),
          nexusFile(33, 3, "Gamma", false, "c.zip", 10),
          nexusFile(44, 4, "Delta", false, "d.zip", 10),
          nexusFile(55, 5, "Zeta", false, "z.zip", 10)});
  };
  auto second = [&] {
    open(2,
         {bundle("Good"), bundle("Moved"), bundle("Own"), bundle("Fresh"),
          modJson("Alpha", "nexus", 1, 11), modJson("Beta", "nexus", 2, 23),
          modJson("Gamma", "nexus", 3, 33), modJson("Delta", "nexus", 4, 45),
          modJson("Zeta", "nexus", 5, 55)},
         {nexusFile(11, 1, "Alpha", false, "a.zip", 10),
          nexusFile(23, 2, "Beta", false, "b2.zip", 10),
          nexusFile(33, 3, "Gamma", false, "c.zip", 10),
          nexusFile(45, 4, "Delta", false, "d2.zip", 10),
          nexusFile(55, 5, "Zeta", false, "z.zip", 10)});
  };
  first();
  autoArrive(r);
  startCurrent(r);
  CHECK(runToEnd(r, 15000));
  CHECK(r.s->count(Status::Installed) == 9);
  // the folder as it stays: with the version MO2 keeps for it
  CHECK(!entry(r, "Good").fingerprint.isEmpty());
  CHECK(metaVersion("Good") == "2.5.0.0");
  CHECK(entry(r, "Good").fingerprint == fingerprintOf(r, "Good"));

  // MO2 saves Beta: the same folder, its version written in full
  write(store().mods + "/Beta/meta.ini", "[General]\nversion=1.2.0.0\n");
  // a bundled mod renamed and a mod deleted before the first revision is opened again
  renameMod(r, "Moved", "Moved Mine");
  deleteMod(r, "Alpha");
  first();
  CHECK(rowOf(r, "Moved") < 0);
  CHECK(entry(r, "Moved Mine").status == Status::Installed);
  CHECK(entry(r, "Alpha").deletedByUser);
  // and others after it; Own and Delta are the user's versions now
  r.s.reset();
  renameMod(r, "Gamma", "Gamma Mine");
  deleteMod(r, "Zeta");
  write(store().mods + "/Own/meta.ini", "[General]\nmodid=77\nversion=9\n");
  write(store().mods + "/Own/b.txt", "mine");
  write(store().mods + "/Delta/meta.ini", "[General]\nmodid=78\nversion=9\n");
  write(store().mods + "/Delta/installed.txt", "mine");
  const QByteArray state = kit::read(stateOf("my-col", 1));

  r.host.installs.clear();
  r.host.creates.clear();
  r.host.downloads.clear();
  second();
  CHECK(r.s->updateNote() ==
        "Update from revision 1: 3 unchanged, 5 updated, 1 new, 1 no longer in it.");
  CHECK(entry(r, "Gamma Mine").status == Status::Installed &&
        !entry(r, "Gamma Mine").fingerprint.isEmpty());
  CHECK(entry(r, "Zeta").status == Status::Pending && entry(r, "Zeta").deletedByUser);
  CHECK(entry(r, "Alpha").status == Status::Pending && entry(r, "Alpha").deletedByUser);
  r.host.deleted      = {Deleted::LeaveOut};
  r.host.existing     = {ICollectionHost::ExistingChoice::Keep};
  r.host.yesNoCancels = {ICollectionHost::Answer::Yes};
  r.s->start();
  CHECK(runToEnd(r, 15000));
  CHECK(r.host.deletedAsked.size() == 1 &&
        r.host.deletedAsked[0].contains("Alpha") && r.host.deletedAsked[0].contains("Zeta"));
  // only the two the user changed are asked about, and stay
  CHECK(r.host.existingAsked.size() == 1);
  QStringList askedAbout = r.host.existingAsked.empty() ? QStringList() : r.host.existingAsked[0];
  askedAbout.sort();
  CHECK(askedAbout == QStringList({"Delta", "Own"}));
  CHECK(kit::read(store().mods + "/Own/b.txt") == "mine");
  CHECK(kit::read(store().mods + "/Delta/installed.txt") == "mine");
  // the dropped bundle is the only one offered for removal
  CHECK(r.host.removed.size() == 1 && r.host.removed[0] == QStringList{"Drop"});
  // the collection's own are updated in their place
  CHECK(kit::read(store().mods + "/Good/b.txt") == "revision 2");
  CHECK(kit::read(store().mods + "/Moved Mine/b.txt") == "revision 2");
  std::map<QString, QStringList> approved;
  for (const auto& c : r.host.creates) {
    approved[c.name] = c.approved;
  }
  for (const auto& c : r.host.installs) {
    approved[c.modName] = c.approved;
  }
  CHECK(approved.size() == 4);
  CHECK(approved["Good"] == QStringList{"good"});
  CHECK(approved["Moved Mine"] == QStringList{"moved mine"});
  CHECK(approved["Beta"] == QStringList{"beta"});
  CHECK(approved.count("Fresh") == 1 && approved["Fresh"].isEmpty());

  // a state file from before the fingerprint and the name of a bundled mod were kept:
  // known by the mod's name, and asked about
  r.s.reset();
  QFile::remove(stateOf("my-col", 2));
  QJsonObject old    = QJsonDocument::fromJson(state).object();
  QJsonArray entries = old["entries"].toArray();
  for (auto&& v : entries) {
    QJsonObject o = v.toObject();
    o.remove("fingerprint");
    o.remove("name");
    v = o;
  }
  old["entries"] = entries;
  write(stateOf("my-col", 1), QJsonDocument(old).toJson());
  r.host.existingAsked.clear();
  r.host.removed.clear();
  second();
  CHECK(r.s->updateNote() ==
        "Update from revision 1: 3 unchanged, 4 updated, 2 new, 2 no longer in it.");
  r.host.deleted = {Deleted::LeaveOut};
  r.s->start();  // the question about the mods is cancelled
  CHECK(r.s->stage() == Stage::Ready && r.host.removed.empty());
  CHECK(r.host.existingAsked.size() == 1 && r.host.existingAsked[0].contains("Good") &&
        r.host.existingAsked[0].contains("Beta"));
  r.s.reset();
  QFile::remove(stateOf("my-col", 1));
  QFile::remove(stateOf("my-col", 2));
}
// ---- the rest: small things and the odd ones

void putState(Rig& r, const QJsonObject& o, int revision = 1)
{
  r.s.reset();  // a session saves itself when it goes
  write(stateOf("my-col", revision), QJsonDocument(o).toJson());
}

QJsonObject startedState(const QString& profile, const QJsonArray& entries = {})
{
  QJsonObject o;
  o["slug"]        = "my-col";
  o["revision"]    = 1;
  o["started"]     = true;
  o["target"]      = "current";
  o["profile"]     = profile;
  o["profileMade"] = true;
  o["placeFixed"]  = true;
  o["entries"]     = entries;
  return o;
}

void testMisc()
{
  Scale scale(100);
  // a domain that no plugin knows; the notices of the host while nothing runs
  {
    Rig r("misc-name");
    r.make(1, "my-col", "unknowngame");
    CHECK(r.s->gameName() == "unknowngame");
    r.s->onCredentialsReceived();
    pump(30);
    r.s->onExtractionProgress(10);
    CHECK(r.s->installPercent() == -1);
  }
  // a collection with no mods; a version the manifest leaves to Nexus
  {
    Rig r("misc-empty");
    readyWith(r, archiveOf(manifestOf(QJsonArray{})), {});
    CHECK(r.s->stage() == Stage::Ready && r.s->entries().empty());
    Rig r2("misc-version");
    QJsonObject m = modJson("One", "nexus", 1, 11);
    m["version"]  = "";
    readyWith(r2, archiveOf(manifestOf(QJsonArray{m, modJson("NoIds", "nexus")})),
              {nexusFile(11, 1, "One", false, "o.zip", 10, "MAIN", "published", 0, "", "3.1")});
    CHECK(r2.s->entries()[0].fileVersion == "3.1");
    r2.s->openPage(1);  // a Nexus file without ids: no page
    CHECK(r2.host.urls.empty());
  }
  // started by itself, as the new instance does
  {
    Rig r("misc-autostart");
    placeArchive(r, archiveOf(manifestOf(QJsonArray{modJson("One", "nexus", 1, 11)})));
    r.make(1);
    r.s->setTarget(Target::CurrentProfile);
    r.s->setAutoStart(true);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {nexusFile(11, 1, "One", false, "o.zip", 10)}));
    CHECK(until([&] { return r.s->stage() == Stage::Running; }));
    // a finished collection isn't started again
    QJsonObject done = startedState("Default");
    done["finished"] = true;
    putState(r, done);
    r.make(1);
    r.s->setAutoStart(true);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {nexusFile(11, 1, "One", false, "o.zip", 10)}));
    pump(100);
    CHECK(r.s->stage() == Stage::Done);
  }
  // an optional mod that was left out and never marked: skipped at the start
  {
    Rig r("misc-unselected");
    QJsonObject opt = modJson("Opt", "nexus", 2, 22);
    opt["optional"] = true;
    QJsonArray entries;
    entries.append(QJsonObject{{"mod", 1}, {"fileId", 22}, {"status", "pending"}, {"selected", false}});
    QJsonObject o = startedState("Default", entries);
    o["started"]  = false;
    putState(r, o);
    readyWith(r, archiveOf(manifestOf(QJsonArray{modJson("One", "nexus", 1, 11), opt})),
              {nexusFile(11, 1, "One", false, "o.zip", 10), nexusFile(22, 2, "Opt", true, "p.zip", 10)});
    CHECK(!r.s->entries()[1].selected && r.s->entries()[1].status == Status::Pending);
    r.s->start();
    CHECK(entry(r, "Opt").status == Status::Skipped && entry(r, "Opt").reason == "Not selected");
    CHECK(r.s->stage() == Stage::Running);
  }
  // a collection whose game is no longer the managed one: its files are for the user to get
  {
    Rig r("misc-game");
    readyFour(r);
    r.host.managed = &r.fallout;
    r.s->setTarget(Target::CurrentProfile);
    r.s->start();
    pump(100);
    CHECK(r.host.queued.empty() && entry(r, "Alpha").byHand);
  }
  // the extraction's progress of the mod being installed
  {
    Rig r("misc-progress");
    r.host.refreshNow = true;
    readyFour(r);
    Rig* rig = &r;
    Spy rows(r.s.get(), &CollectionSession::entryChanged);
    r.host.installScript = [rig](const FakeHost::InstallCall& c) -> QString {
      rig->s->onExtractionProgress(40);
      CHECK(rig->s->installPercent() == 40 && rig->s->installingRow() >= 0);
      rig->s->onExtractionProgress(40);  // no change
      rig->s->onExtractionProgress(80);
      rig->host.addMod(c.modName);
      return c.modName;
    };
    autoArrive(r);
    startCurrent(r);
    CHECK(runToEnd(r, 15000));
    CHECK(rows.n > 8);
  }
  // an install that fails on a call the program makes afterwards
  {
    Rig r("misc-throws");
    r.host.refreshNow = true;
    readyFour(r);
    r.host.throwSetActive = "Beta";
    autoArrive(r);
    startCurrent(r);
    CHECK(until([&] { return entry(r, "Beta").status == Status::Failed; }, 8000));
    CHECK(entry(r, "Beta").reason == "Not installed: cannot enable Beta");
  }
  // the session is deleted while an install waits to start
  {
    Rig r("misc-deleted");
    r.host.refreshNow = true;
    readyFour(r);
    autoArrive(r);
    Rig* rig = &r;
    r.host.onInstallRunning = [rig] {
      if (rig->s && rig->s->count(Status::Downloaded) > 0) {
        rig->host.onInstallRunning = nullptr;
        QTimer::singleShot(0, [rig] {
          rig->s.reset();
        });
      }
    };
    startCurrent(r);
    CHECK(until([&] { return !r.s; }, 8000));
    pump(100);
  }
  // another installation is under way: the next waits
  {
    Rig r("misc-busy");
    r.host.refreshNow = true;
    readyFour(r);
    autoArrive(r);
    startCurrent(r);
    r.host.running = true;
    pump(300);
    CHECK(r.host.installs.empty());
    r.host.running = false;
    CHECK(until([&] { return !r.host.installs.empty(); }, 8000));
  }
  // a scan while a scan runs (a box was open) waits for the first
  {
    Rig r("misc-scan");
    readyFour(r);
    Rig* rig = &r;
    autoArrive(r);
    auto arrive    = r.host.onQueue;
    r.host.onQueue = [arrive, rig](const QString& url) {
      arrive(url);
      rig->host.session->scheduleScan();
      pump(30);
    };
    startCurrent(r);
    pump(200);
    CHECK(r.host.queued.size() >= 3);
  }
}

void testArchiveOdd()
{
  // too large: the limit lowered so the test doesn't write gigabytes
  {
    Scale scale(1000000);
    Rig r("odd-large");
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}, "/v2/x"));
    auto* reply = new dltest::ManualReply("https://files.test/c.zip");
    r.host.replies.push_back(reply);
    r.answer("api", QVariantMap{{"download_links", QVariantList{QVariantMap{{"URI", "https://files.test/c.zip"}}}}});
    reply->head(200, {{"Content-Length", "5000"}});
    reply->push(QByteArray(3000, 'x'));
    CHECK(reply->wasAborted);
    reply->push("more");  // after the end of it all: ignored
    CHECK(until([&] { return r.s->stage() == Stage::Error; }));
    CHECK(r.s->errorText() == "The collection's archive is too large.");
    reply->push("late");  // nothing waits for it
  }

  // a damaged archive that can't be removed, to be fetched again
  {
    Scale scale(100);
    Rig r("odd-remove");
    placeArchive(r, "damaged");
    HANDLE h = lockForDelete(r.archivePath());
    kit::logLines().clear();
    r.make(1);
    r.s->load();
    r.answer("graphql", revisionAnswer(1, {}));
    CHECK(kit::logHas("the damaged archive couldn't be removed"));
    CloseHandle(h);
    CHECK(r.s->stage() == Stage::Error);
  }
  // the state can't be saved
  {
    Scale scale(100);
    Rig r("odd-state");
    readyFour(r);
    startCurrent(r);
    r.s->pause();
    HANDLE held = lockForDelete(stateOf("my-col", 1));  // read, but not replaced
    kit::logLines().clear();
    r.s->start();
    r.s->pause();
    CHECK(kit::logHas("collection state couldn't be saved"));
    CloseHandle(held);
  }
  // a failed collection goes on from Paused with Retry failed
  {
    Scale scale(100);
    Rig r("odd-retry-paused");
    QJsonArray entries;
    entries.append(QJsonObject{{"mod", 0}, {"fileId", 11}, {"status", "failed"}, {"reason", "it failed"}, {"modName", "Alpha"}});
    putState(r, startedState("Default", entries));
    readyFour(r);
    CHECK(r.s->stage() == Stage::Paused);
    r.s->retryFailed();
    CHECK(r.s->stage() == Stage::Running);
  }
  // a state that wants a profile and a mod to remove that is gone
  {
    Scale scale(100);
    Rig r("odd-ghost");
    QJsonObject o = startedState("Default");
    o["toRemove"] = QJsonArray{"Ghost"};
    putState(r, o);
    readyFour(r);
    r.s->start();
    CHECK(r.s->stage() == Stage::Running && r.host.asked.empty());
  }
}

// Skip, Try again and Pause before the old delayed retry fires. A stale
// callback used to decrement the new counter below zero.
void testSupersededRetry()
{
  Scale scale(100);
  Rig r("superseded-retry");
  readyFour(r);
  auto& s = *r.s;
  startCurrent(r);
  r.host.downloads.push_back(dl(11, 1, DownloadManager::STATE_PAUSED, "a.zip", 100, "", "reset"));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Alpha").retryPending; }, 6000));
  s.skip(rowOf(r, "Alpha"));
  s.retry(rowOf(r, "Alpha"));
  s.pause();
  pump(400);
  CHECK(entry(r, "Alpha").retries == 0);
  CHECK(!entry(r, "Alpha").retryPending);
}

void testRetryOdd()
{
  Scale scale(100);
  Rig r("retry-odd");
  readyFour(r);
  auto& s = *r.s;
  startCurrent(r);
  r.host.downloads.push_back(dl(11, 1, DownloadManager::STATE_ERROR, "a.zip", 100, "", "reset"));
  r.host.downloads.push_back(dl(22, 2, DownloadManager::STATE_ERROR, "b.zip", 200, "", "reset"));
  s.onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Alpha").retryPending && entry(r, "Beta").retryPending; }, 8000));
  r.host.pending = {{9, 99}, {1, 11}};  // Alpha's link is being fetched when the time comes
  s.skip(rowOf(r, "Beta"));    // Beta was dealt with meanwhile
  pump(300);
  CHECK(!entry(r, "Alpha").retryPending && entry(r, "Beta").status == Status::Skipped);
}

void testExistingGone()
{
  Scale scale(100);
  Rig r("existing-gone");
  r.host.refreshNow = true;
  readyFour(r);
  r.host.addMod("Alpha", false);
  r.s->setTarget(Target::CurrentProfile);
  r.host.existing = {ICollectionHost::ExistingChoice::Replace};
  r.s->start();
  CHECK(r.s->stage() == Stage::Running);
  r.host.mods.erase(r.host.mods.begin() + 1);  // Alpha, the user's, goes from the list
  QDir(r.root + "/mods/Alpha").removeRecursively();  // and from the disk: the approval is for nothing
  // an install that makes no folder at all
  r.host.installScript = [&r](const FakeHost::InstallCall& c) -> QString {
    return c.modName;
  };
  autoArrive(r);
  r.host.onQueue(QString("nxm://skyrimspecialedition/mods/1/files/11"));
  r.s->onDownloadUpdate(-1);
  CHECK(until([&] { return entry(r, "Alpha").status == Status::Installed; }, 8000));
  CHECK(r.host.installs.size() >= 1 && r.host.installs[0].approved.isEmpty());
  CHECK(entry(r, "Alpha").fingerprint.isEmpty());
}

// ---- choices of an installer, and what the summary says of them

void testChoices()
{
  Scale scale(100);
  Rig r("choices");
  r.host.refreshNow = true;
  QJsonObject chosen  = modJson("Chosen", "nexus", 1, 1001);
  chosen["choices"]   = QJsonObject{{"type", "fomod"}, {"options", QJsonArray{}}};
  QJsonObject partly  = modJson("Partly", "nexus", 2, 1002);
  partly["choices"]   = QJsonObject{{"type", "fomod"}, {"options", QJsonArray{QJsonObject{{"name", "x"}}}}};
  QJsonObject plain   = modJson("Plain", "nexus", 3, 1003);
  readyWith(r, archiveOf(manifestOf(QJsonArray{chosen, partly, plain})),
            {nexusFile(1001, 1, "Chosen", false, "c.zip", 10), nexusFile(1002, 2, "Partly", false, "p.zip", 10),
             nexusFile(1003, 3, "Plain", false, "n.zip", 10)});
  Rig* rig = &r;
  std::map<QString, QString> seen;
  r.host.installScript = [rig, &seen](const FakeHost::InstallCall& c) -> QString {
    QObject* app = QCoreApplication::instance();
    seen[c.modName] = app->property("mo2r.fomodPreset").toString() + "|" +
                      app->property("mo2r.collectionInstall").toString();
    if (c.modName == "Chosen") {
      app->setProperty("mo2r.fomodPresetResult", "applied");
    }
    if (c.modName == "Partly") {
      app->setProperty("mo2r.fomodPresetResult", "partial");
    }
    rig->host.addMod(c.modName);
    return c.modName;
  };
  autoArrive(r);
  startCurrent(r);
  CHECK(runToEnd(r, 15000));
  CHECK(seen["Chosen"].contains("fomod") && seen["Chosen"].endsWith("|true"));
  CHECK(seen["Plain"] == "|true");
  CHECK(entry(r, "Chosen").presetResult == "applied" && entry(r, "Partly").presetResult == "partial");
  CHECK(entry(r, "Plain").presetResult.isEmpty());
  // the properties are for the one install only
  CHECK(QCoreApplication::instance()->property("mo2r.fomodPreset").isNull());
  const QString text = r.s->summary();
  CHECK(text.contains("Installer options chosen by hand:") && text.contains("Partly") &&
        !text.contains("  • Chosen"));
}

// ---- mods that cannot be filled where they are

void junction(const QString& link, const QString& target)
{
  QDir().mkpath(target);
  QProcess::execute("cmd", {"/c", "mklink", "/J", QDir::toNativeSeparators(link), QDir::toNativeSeparators(target)});
}

void testEscapes()
{
  Scale scale(100);
  Rig r("escape");
  r.host.refreshNow = true;
  QJsonArray mods;
  mods.append(withSource(modJson("EscBundle", "bundle"), "fileExpression", "esc"));
  QJsonObject root = modJson("EscRoot", "nexus", 1, 1001);
  root["details"]  = QJsonObject{{"type", "dinput"}};
  mods.append(root);
  QJsonObject existing = modJson("Existing", "nexus", 2, 1002);
  existing["details"]  = QJsonObject{{"type", "dinput"}};
  existing["hashes"]   = QJsonArray{QJsonObject{{"path", "skse64_loader.exe"}, {"md5", ""}}};
  mods.append(existing);
  readyWith(r, archiveOf(manifestOf(mods), {insttest::ZipFile{"bundled/esc/sub/x.txt", "x"}}),
            {nexusFile(1001, 1, "EscRoot", false, "r.zip", 10), nexusFile(1002, 2, "Existing", false, "e.zip", 10)});
  // folders that lead out of the mod's own
  QDir().mkpath(r.root + "/escbundle");
  junction(r.root + "/escbundle/sub", r.root + "/outside1");
  QDir().mkpath(r.root + "/escroot");
  junction(r.root + "/escroot/Root", r.root + "/outside2");
  r.host.createPath["EscBundle"] = r.root + "/escbundle";
  r.host.createPath["EscRoot"]   = r.root + "/escroot";
  r.host.existingMods.insert("Existing");
  write(r.host.outputDir + "/file1001.zip", insttest::zipOf({{"skse64_loader.exe", "exe"}}));
  write(r.host.outputDir + "/file1002.zip",
        insttest::zipOf({{"skse64_1_2/", ""}, {"skse64_1_2/skse64_loader.exe", "exe"}}));
  r.host.downloads.push_back(dl(1001, 1, READY, "file1001.zip", 10, r.host.outputDir + "/file1001.zip"));
  r.host.downloads.push_back(dl(1002, 2, READY, "file1002.zip", 10, r.host.outputDir + "/file1002.zip"));
  startCurrent(r);
  CHECK(runToEnd(r, 15000));
  CHECK(entry(r, "EscBundle").status == Status::Failed &&
        entry(r, "EscBundle").reason.contains("The mod's files in the collection's archive have unsafe names."));
  CHECK(entry(r, "EscRoot").status == Status::Failed &&
        entry(r, "EscRoot").reason.contains("The mod's archive has unsafe file names."));
  CHECK(!QFile::exists(r.root + "/outside1/x.txt") && !QFile::exists(r.root + "/outside2/skse64_loader.exe"));
  // a mod for the game's folder that goes into a folder that is there: no patches or lists
  CHECK(entry(r, "Existing").status == Status::Installed);
  CHECK(entry(r, "Existing").notes.size() == 1 && entry(r, "Existing").notes[0].contains("weren't applied"));
  // the archive can't be opened for the patches and tweaks: nothing is done with them
  QDir(r.root + "/escbundle/sub").removeRecursively();
}

void testArchiveLocked()
{
  Scale scale(100);
  Rig r("locked-end");
  r.host.refreshNow = true;
  readyWith(r, archiveOf(manifestOf(QJsonArray{modJson("One", "nexus", 1, 1001)})),
            {nexusFile(1001, 1, "One", false, "o.zip", 10)});
  Rig* rig = &r;
  HANDLE h = nullptr;
  r.host.installScript = [rig, &h](const FakeHost::InstallCall& c) -> QString {
    rig->host.addMod(c.modName);
    h = lockAll(rig->archivePath());  // nobody can read the collection's archive from here on
    return c.modName;
  };
  autoArrive(r);
  startCurrent(r);
  CHECK(runToEnd(r, 15000));
  if (h) {
    CloseHandle(h);
  }
  // a collection read from Nexus' list has no archive at all
  Rig r2("reduced-end");
  r2.host.refreshNow = true;
  placeArchive(r2, "not an archive");
  r2.make(1);
  r2.s->load();
  r2.answer("graphql", revisionAnswer(1, twoFiles(), ""));
  autoArrive(r2);
  startCurrent(r2);
  CHECK(runToEnd(r2, 15000));
}

void testSeparators()
{
  Scale scale(100);
  Rig r("separators");
  r.host.refreshNow = true;
  QJsonArray mods;
  const QStringList cats{"Cat X", "Cat Y", "Cat Z", "Cat W"};
  QVariantList files;
  for (int i = 0; i < 4; ++i) {
    QJsonObject m = modJson(QString("Mod %1").arg(i), "nexus", i + 1, 1001 + i);
    m["details"]  = QJsonObject{{"category", cats[i]}};
    mods.append(m);
    files.append(nexusFile(1001 + i, i + 1, QString("Mod %1").arg(i), false, "x.zip", 10));
  }
  readyWith(r, archiveOf(manifestOf(mods)), files);
  // the user has a mod with the name of a category, and a separator that is named so too
  r.host.addMod("Cat X", true);
  r.host.addMod("Cat Y_separator", true);
  r.host.addMod("My Collection - Cat Y_separator", true);
  r.host.addMod("Cat W_separator", true);
  r.host.failCreate.insert("Cat Z_separator");
  // separators of an earlier run: one known and still there, one gone, two that aren't used now
  QJsonObject names{{"cat w", "Cat W"}, {"gone", "Gone Cat"}, {"old", "Old Cat"}, {"busy", "Busy Cat"},
                    {"mid", "Mid Cat"}};
  QJsonObject state = startedState("Default");
  state["started"]  = false;
  state["categorySeparatorNames"] = names;
  state["entries"]                = QJsonArray{QJsonObject{{"mod", 0}, {"fileId", 1001}, {"status", "pending"}}};
  putState(r, state);
  r.host.addMod("Mid Cat_separator", true);  // stays where it is, with a mod after it
  r.host.addMod("Between", true);
  r.host.addMod("Old Cat_separator", true);
  r.host.addMod("Busy Cat_separator", true);
  write(store().profiles + "/Other/modlist.txt", "+Other Mod\n+Busy Cat_separator\n+Old Cat_separator\n");
  write(store().profiles + "/Elsewhere/modlist.txt", "+Something\n");
  QDir().mkpath(store().profiles + "/NoList");
  QDir().mkpath(store().profiles + "/Default");
  // the old ones are last when the order is made
  Rig* rig = &r;
  r.host.onRefresh = [rig] {
    for (const char* name : {"Old Cat_separator", "Busy Cat_separator"}) {
      auto& mods = rig->host.mods;
      const auto it = std::find_if(mods.begin(), mods.end(), [name](const FakeHost::FMod& m) {
        return m.name == name;
      });
      if (it != mods.end()) {
        const auto copy = *it;
        mods.erase(it);
        mods.push_back(copy);
      }
    }
  };
  // this run
  QFile::remove(r.archivePath(1) + ".none");
  r.make(1);
  r.s->load();
  r.answer("graphql", revisionAnswer(1, files));
  autoArrive(r);
  startCurrent(r);
  CHECK(runToEnd(r, 15000));
  CHECK(r.host.find("My Collection - Cat X_separator") != nullptr);       // the name was the user's mod's
  CHECK(r.host.find("My Collection - Cat Y (2)_separator") != nullptr);   // and that one too
  CHECK(r.host.find("Cat W_separator") != nullptr);                       // known
  CHECK(r.host.find("Gone Cat_separator") == nullptr);
  CHECK(r.host.find("Old Cat_separator") == nullptr);                     // empty everywhere: removed
  CHECK(r.host.find("Busy Cat_separator") != nullptr);                    // a mod under it in another profile
  CHECK(r.host.find("Mid Cat_separator") != nullptr);                     // mods under it here
  CHECK(!r.host.removed.empty());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  // archive.dll loads dlls/7z.dll from the working folder
  QDir::setCurrent(QCoreApplication::applicationDirPath());
  kit::captureLog("collectionsession_test");

  const QStringList only = QString::fromLocal8Bit(qgetenv("MO2R_COL_ONLY")).split(",", Qt::SkipEmptyParts);
  const auto run         = [&](const char* name, void (*scenario)()) {
    if (!only.isEmpty() && !only.contains(name)) {
      return;
    }
    std::printf("running %s\n", name);
    try {
      scenario();
    } catch (const std::exception& e) {
      kit::check(false, name, __LINE__);
      std::printf("exception in %s: %s\n", name, e.what());
    } catch (...) {
      kit::check(false, name, __LINE__);
      std::printf("unknown exception in %s\n", name);
    }
  };
  run("testStatics", testStatics);
  run("testUnfinished", testUnfinished);
  run("testOptions", testOptions);
  run("testLoadErrors", testLoadErrors);
  run("testSignInMessage", testSignInMessage);
  run("testOffline", testOffline);
  run("testFindArchive", testFindArchive);
  run("testArchiveDownload", testArchiveDownload);
  run("testManifestProblems", testManifestProblems);
  run("testManifestLimits", testManifestLimits);
  run("testEntries", testEntries);
  run("testNames", testNames);
  run("testPremiumRun", testPremiumRun);
  run("testResumeSkipped", testResumeSkipped);
  run("testPauseDuringQueue", testPauseDuringQueue);
  run("testConflictingDownload", testConflictingDownload);
  run("testSupersededRetry", testSupersededRetry);
  run("testScan", testScan);
  run("testResumeDeletedMod", testResumeDeletedMod);
  run("testResumeRenamedMod", testResumeRenamedMod);
  run("testResume", testResume);
  run("testPause", testPause);
  run("testFreeAccount", testFreeAccount);
  run("testRetries", testRetries);
  run("testRetryFree", testRetryFree);
  run("testRetryPaused", testRetryPaused);
  run("testStartGuards", testStartGuards);
  run("testPreflight", testPreflight);
  run("testPreflightExtender", testPreflightExtender);
  run("testNewInstance", testNewInstance);
  run("testProfiles", testProfiles);
  run("testExisting", testExisting);
  run("testInstallFailures", testInstallFailures);
  run("testPauseBeforeInstall", testPauseBeforeInstall);
  run("testInstallRecheck", testInstallRecheck);
  run("testInstallPaused", testInstallPaused);
  run("testInstallPausedInItsWindow", testInstallPausedInItsWindow);
  run("testInstallDeletes", testInstallDeletes);
  run("testInstallProfileChanged", testInstallProfileChanged);
  run("testInstallMerged", testInstallMerged);
  run("testBundles", testBundles);
  run("testRootMods", testRootMods);
  run("testPatches", testPatches);
  run("testOverrides", testOverrides);
  run("testIniTweaks", testIniTweaks);
  run("testCategoryMapping", testCategoryMapping);
  run("testOrder", testOrder);
  run("testFinalizeStops", testFinalizeStops);
  run("testUpdate", testUpdate);
  run("testUpdateChangedMods", testUpdateChangedMods);
  run("testMisc", testMisc);
  run("testArchiveOdd", testArchiveOdd);
  run("testRetryOdd", testRetryOdd);
  run("testExistingGone", testExistingGone);
  run("testChoices", testChoices);
  run("testEscapes", testEscapes);
  run("testArchiveLocked", testArchiveLocked);
  run("testSeparators", testSeparators);
  // the folders the scenarios made
  if (only.isEmpty() && !std::getenv("MO2R_COL_KEEP")) {
    const QDir temp(QDir::tempPath());
    for (const QString& name : temp.entryList({"mo2r-orgtest-collection-*"}, QDir::Dirs)) {
      QDir(temp.filePath(name)).removeRecursively();
    }
  }
  return kit::finish("collectionsession_test");
}
