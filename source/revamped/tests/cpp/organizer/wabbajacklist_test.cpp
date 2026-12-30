// MO2 Revamped: tests for wabbajacklist.cpp (reading a .wabbajack: the zip, the modlist's JSON as a
// stream, the archives' sources, the directives' types, what is counted, the games' table) with
// .wabbajack files made here and opened by the archive library MO2 uses.
// Build and run: coverage.ps1 -Only organizer -OnlyTests wabbajacklist_test
#include "wabbajacklist.h"

#include "../fault_seam.h"
#include "testkit.h"
#include "testlog.h"
#include "wabbajack_testkit.h"

#include <iplugingame.h>

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>

#include <atomic>
#include <thread>

namespace wj = Wabbajack;
using namespace wjkit;

namespace
{

QString g_work;

// where this test's files go
QString at(const QString& name)
{
  return QDir(g_work).filePath(name);
}

// a game plugin that only has names
class NamedGame : public MOBase::IPluginGame
{
public:
  QString m_name, m_nexus;
  NamedGame(QString name, QString nexus) : m_name(std::move(name)), m_nexus(std::move(nexus)) {}

  QString gameName() const override { return m_name; }
  QString gameNexusName() const override { return m_nexus; }
  QString displayGameName() const override { return m_name; }
  QString gameShortName() const override { return {}; }
  QStringList validShortNames() const override { return {}; }
  bool init(MOBase::IOrganizer*) override { return {}; }
  QString name() const override { return {}; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  void detectGame() override {}
  void initializeProfile(const QDir&, ProfileSettings) const override {}
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    return {};
  }
  bool isInstalled() const override { return {}; }
  QIcon gameIcon() const override { return {}; }
  QDir gameDirectory() const override { return {}; }
  QDir dataDirectory() const override { return {}; }
  void setGamePath(const QString&) override {}
  QDir documentsDirectory() const override { return {}; }
  QDir savesDirectory() const override { return {}; }
  QList<MOBase::ExecutableForcedLoadSetting> executableForcedLoads() const override
  {
    return {};
  }
  void setGameVariant(const QString&) override {}
  QString binaryName() const override { return {}; }
  int nexusGameID() const override { return {}; }
  bool looksValid(QDir const&) const override { return {}; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

std::optional<wj::ModList> readRaw(const QByteArray& json, QString* error, bool keep = true,
                                   const std::atomic_bool* cancel = nullptr,
                                   const wj::ListReadLimits& limits = {})
{
  Spec s;
  s.useRaw     = true;
  s.rawModlist = json;
  return wj::readModList(s.write(at("raw.wabbajack")), error, keep, cancel, limits);
}

// ---- the files ---------------------------------------------------------------------------

void testListFile()
{
  const QString real = at("real.wabbajack");
  write(real, "x");
  CHECK(wj::isListFile(real));
  write(at("UPPER.WABBAJACK"), "x");
  CHECK(wj::isListFile(at("UPPER.WABBAJACK")));
  CHECK(!wj::isListFile(at("missing.wabbajack")));
  write(at("other.zip"), "x");
  CHECK(!wj::isListFile(at("other.zip")));
  QDir().mkpath(at("folder.wabbajack"));
  CHECK(!wj::isListFile(at("folder.wabbajack")));
}

void testGames()
{
  const auto info = wj::gameInfo("skyrimspecialedition");
  CHECK(info.has_value());
  CHECK(info->wabbajackName == "SkyrimSpecialEdition");
  CHECK(info->nexusDomain == "skyrimspecialedition");
  CHECK(info->mo2Name == "Skyrim Special Edition");
  CHECK(wj::gameInfo("Terraria")->nexusDomain.isEmpty());
  CHECK(!wj::gameInfo("NoSuchGame").has_value());
  CHECK(!wj::gameInfo("").has_value());
  CHECK(wj::gameInfo("FalloutNewVegas")->nexusDomain == "newvegas");

  NamedGame flat("Something", "skyrimspecialedition");
  NamedGame vr("Skyrim Odd VR", "skyrimspecialedition");
  NamedGame exact("skyrim special edition", "other");
  NamedGame fo4("Fallout 4", "fallout4");
  NamedGame fo4vr("Fallout 4 VR", "fallout4");
  NamedGame none("Terraria", "");
  const std::vector<MOBase::IPluginGame*> all = {&fo4, &vr, &flat, &none};

  // by MO2's name first
  CHECK(wj::findGamePlugin("SkyrimSpecialEdition", {&flat, &exact}) == &exact);
  // then by the Nexus site, the VR and the flat game apart
  CHECK(wj::findGamePlugin("SkyrimSpecialEdition", all) == &flat);
  CHECK(wj::findGamePlugin("SkyrimVR", all) == &vr);
  CHECK(wj::findGamePlugin("SkyrimVR", {&flat}) == nullptr);
  CHECK(wj::findGamePlugin("Fallout4", {&fo4vr, &fo4}) == &fo4);
  CHECK(wj::findGamePlugin("Fallout4VR", {&fo4}) == nullptr);
  CHECK(wj::findGamePlugin("Fallout4VR", {&fo4, &fo4vr}) == &fo4vr);
  // no Nexus site: only the name
  CHECK(wj::findGamePlugin("Terraria", all) == &none);
  NamedGame other("Not Terraria", "");
  CHECK(wj::findGamePlugin("Terraria", {&other}) == nullptr);
  CHECK(wj::findGamePlugin("NoSuchGame", all) == nullptr);
  CHECK(wj::findGamePlugin("Oblivion", {}) == nullptr);
}

// ---- the zip -----------------------------------------------------------------------------

void testZip()
{
  QString error;
  CHECK(!wj::readModList(at("nothing-here.wabbajack"), &error).has_value());
  CHECK(error.contains("couldn't be opened"));
  // no error pointer: nothing breaks
  CHECK(!wj::readModList(at("nothing-here.wabbajack"), nullptr).has_value());

  write(at("garbage.wabbajack"), QByteArray(500, 'z'));
  error.clear();
  CHECK(!wj::readModList(at("garbage.wabbajack"), &error).has_value());
  CHECK(error.contains("no modlist"));

  // a zip with no modlist
  write(at("nolist.wabbajack"), zipOf({{"readme.txt", "hi"}, {"folder/", {}}}));
  error.clear();
  CHECK(!wj::readModList(at("nolist.wabbajack"), &error).has_value());
  CHECK(error.contains("no modlist"));

  // the old name, and any case; a folder named like the list is nothing
  {
    Spec s;
    s.modlistName = "ModList.JSON";
    s.archives.append(archiveOf("a", "a.7z", withType("HttpDownloader, Wabbajack.Lib", {{"Url", "http://x.test/a.7z"}})));
    auto list = wj::readModList(s.write(at("old.wabbajack")), &error);
    CHECK(list && list->name == "Test List" && list->archives.size() == 1);
  }
  {
    // both: the new name wins
    Spec s;
    s.modlistName = "MODLIST";
    auto files = zipOf({{"modlist/", {}},
                        {"modlist.json", "{\"Name\":\"old\"}"},
                        {"MODLIST", "{\"Name\":\"new\"}"},
                        {"modlist-IMAGE.png", "png"}});
    write(at("both.wabbajack"), files);
    auto list = wj::readModList(at("both.wabbajack"), &error);
    CHECK(list && list->name == "new" && list->image == "png");
  }
  // the image
  {
    Spec s;
    s.image = "\x89PNG-not-really";
    auto list = wj::readModList(s.write(at("image.wabbajack")), &error);
    CHECK(list && list->image == s.image);
  }
  // an image over 32 MB is left out, over 64 MB isn't even written
  {
    Spec s;
    s.image = QByteArray(40 * 1024 * 1024, 'i');
    auto list = wj::readModList(s.write(at("bigimage.wabbajack")), &error);
    CHECK(list && list->image.isEmpty());
    s.image = QByteArray(65 * 1024 * 1024, 'i');
    list    = wj::readModList(s.write(at("hugeimage.wabbajack")), &error);
    CHECK(list && list->image.isEmpty());
  }
  // 7z.dll can't be loaded (a broken install), or there is no temporary folder: said
  {
    Spec s;
    const QString whole = s.write(at("broken-install.wabbajack"));
    {
      faultseam::NoArchiveLibrary none;
      error.clear();
      CHECK(!wj::readModList(whole, &error).has_value());
      CHECK(error == "the archive library couldn't be loaded");
    }
    const QByteArray tmp  = qgetenv("TMP");
    const QByteArray temp = qgetenv("TEMP");
    qputenv("TMP", "Q:\\no\\such\\temp");
    qputenv("TEMP", "Q:\\no\\such\\temp");
    error.clear();
    CHECK(!wj::readModList(whole, &error).has_value());
    qputenv("TMP", tmp);
    qputenv("TEMP", temp);
    CHECK(error == "no temporary folder could be made");
    CHECK(wj::readModList(whole, &error).has_value());
  }
  // a modlist the zip says is over 4 GB (a zip bomb) isn't written out
  {
    QByteArray zip = zipOf({{"modlist", "{}"}});
    // the entry's sizes, in both of its headers, go into zip64 fields: 0x1'0000'0001
    // bytes once unpacked, the two stored ones
    QByteArray extra;
    put16(extra, 1);  // zip64
    put16(extra, 16);
    put32(extra, 1);
    put32(extra, 1);
    put32(extra, 2);
    put32(extra, 0);
    const QByteArray all(8, '\xff');
    const qsizetype central = zip.indexOf("PK\x01\x02");
    zip.replace(central + 20, 8, all);
    zip[central + 30] = char(extra.size());
    zip.insert(central + 46 + 7, extra);
    zip.replace(18, 8, all);
    zip[28] = char(extra.size());
    zip.insert(30 + 7, extra);
    const qsizetype end = zip.lastIndexOf("PK\x05\x06");
    QByteArray where;
    put32(where, quint32(46 + 7 + extra.size()));
    put32(where, quint32(central + extra.size()));
    zip.replace(end + 12, 8, where);
    write(at("huge.wabbajack"), zip);
    error.clear();
    CHECK(!wj::readModList(at("huge.wabbajack"), &error).has_value());
    std::printf("huge: %s\n", qPrintable(error));
    CHECK(error == "its modlist is too large");
  }
  // stopped: before the extraction ends
  {
    Spec s;
    std::atomic_bool stop(true);
    error.clear();
    CHECK(!wj::readModList(s.write(at("stopped.wabbajack")), &error, true, &stop).has_value());
    CHECK(error == "stopped");
    std::atomic_bool go(false);
    CHECK(wj::readModList(s.write(at("stopped.wabbajack")), &error, true, &go).has_value());
  }
  // the temporary folder's drive fills up while the modlist is extracted, or the
  // extracted modlist can't be read: said, and the list file is left as it is
  {
    Spec s;
    const QString whole   = s.write(at("disk-error.wabbajack"));
    const QByteArray kept = kit::read(whole);
    {
      faultseam::FailWrites full(L"archive.dll", L"\\modlist");
      error.clear();
      CHECK(!wj::readModList(whole, &error).has_value());
      CHECK(full.failed() > 0);
      CHECK(error == "its modlist couldn't be extracted");
    }
    {
      faultseam::FailReads reads(L"Qt6Core.dll", L"\\modlist");
      error.clear();
      CHECK(!wj::readModList(whole, &error).has_value());
      CHECK(reads.failed() > 0);
      CHECK(error == "its modlist couldn't be read");
    }
    {
      // taken by another program (a virus scanner) as soon as it was extracted
      faultseam::FailImport<HANDLE, LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                            DWORD, HANDLE>
          opens("CreateFileW", L"Qt6Core.dll", INVALID_HANDLE_VALUE,
                ERROR_SHARING_VIOLATION,
                [](LPCWSTR name, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) {
                  const std::wstring n = name != nullptr ? name : L"";
                  return n.size() >= 8 && _wcsicmp(n.c_str() + n.size() - 8, L"\\modlist") == 0;
                });
      error.clear();
      CHECK(!wj::readModList(whole, &error).has_value());
      CHECK(opens.failed() > 0);
      CHECK(error == "its modlist couldn't be read");
    }
    CHECK(kit::read(whole) == kept);
    CHECK(wj::readModList(whole, &error).has_value());
  }
}

// ---- the top of the list -----------------------------------------------------------------

void testListLimits()
{
  QString error;
  const auto invalid = readRaw(
      R"({"Archives":[{"Size":-5},{"Size":1.5},{"Size":"bad"},{"Size":1e30}]})",
      &error);
  CHECK(invalid && invalid->archives.size() == 4);
  if (invalid) {
    for (const auto& a : invalid->archives) {
      CHECK(a.size == 0);
    }
  }
  CHECK(!readRaw(R"({"Archives":[{"Size":9223372036854775807},{"Size":1}]})",
                 &error));
  CHECK(!readRaw(R"({"Directives":[{"Size":-1}]})", &error));
  CHECK(!readRaw(R"({"Directives":[{"Size":true}]})", &error));
  CHECK(!readRaw(R"({"Directives":[{"Size":"invalid"}]})", &error));
  const auto sizes = readRaw(
      R"({"Directives":[{},{"Size":null},{"Size":0},{"Size":"0"},{"Size":12}]})",
      &error);
  CHECK(sizes && sizes->directives.size() == 5);
  if (sizes && sizes->directives.size() == 5) {
    CHECK(!sizes->directives[0].hasSize && !sizes->directives[1].hasSize);
    CHECK(sizes->directives[2].hasSize && sizes->directives[2].size == 0);
    CHECK(sizes->directives[3].hasSize && sizes->directives[3].size == 0);
    CHECK(sizes->directives[4].hasSize && sizes->directives[4].size == 12);
  }
  CHECK(!readRaw(R"({"Directives":[{"Size":68719476737}]})", &error));
  const QByteArray directives = "{\"Directives\":[" +
      QByteArray("{\"Size\":68719476736},").repeated(16);
  const auto exact = readRaw(directives + "{\"Size\":0}]}", &error);
  CHECK(exact && exact->installSize == wj::DownloadLimits::maxBytes);
  CHECK(!readRaw(directives + "{\"Size\":1}]}", &error, false));
  CHECK(!readRaw("{\"Archives\":[" +
                     QByteArray("{},").repeated(wj::DownloadLimits::maxArchives) + "{}]}",
                 &error, false));
  CHECK(error.contains("too many archives"));

  // Use smaller ceilings with the same reader and zip path as a real list.
  wj::ListReadLimits limits;
  auto bounded = [&](const QByteArray& json, bool keep = true) {
    error.clear();
    return readRaw(json, &error, keep, nullptr, limits);
  };

  // Escapes split a token into parser callbacks. Count decoded bytes once.
  limits.maxKeyBytes = limits.maxStringBytes = 4;
  const auto escaped = bounded(R"({"Na\u006de":"a\u0062cd"})");
  CHECK(escaped && escaped->name == "abcd");
  CHECK(!bounded(R"({"Na\u006dex":"a"})"));
  CHECK(!bounded(R"({"Name":"a\u0062cde"})"));
  CHECK(!bounded(R"({"X":{"abcde":0}})"));
  CHECK(!bounded(R"({"X":["abcde"]})"));
  // Two value slots (32 each) plus four decoded key and four value bytes.
  limits.maxMetadataBytes = 80;
  CHECK(bounded(R"({"Na\u006de":"a\u0062cd"})").has_value());
  --limits.maxMetadataBytes;
  CHECK(!bounded(R"({"Na\u006de":"a\u0062cd"})"));

  limits = {};
  limits.maxArrayElements = limits.maxObjectMembers = 2;
  const auto streamed = bounded(
      R"({"Archives":[{},{},{}],"Directives":[{"FileStates":[{},{}],"Size":0},{},{}]})");
  CHECK(streamed && streamed->archives.size() == 3 && streamed->directiveCount == 3);
  CHECK(!bounded(R"({"Directives":[{"FileStates":[{},{},{}]}]})"));
  CHECK(!bounded(R"({"Archives":[{"State":{"Headers":["x",null,[]]}}]})"));
  CHECK(!bounded(R"({"Extra":[1,2,3]})"));
  CHECK(!bounded(R"({"Archives":[{"State":{"A":0,"B":0,"C":0}}]})"));
  CHECK(!bounded(R"({"A":[],"B":[],"C":[]})"));

  limits = {};
  limits.maxDirectives  = 2;
  limits.maxStringBytes = 3;
  for (const bool keep : {false, true}) {
    const auto atLimit = bounded(R"({"Directives":[{},{"Size":0}]})", keep);
    CHECK(atLimit && atLimit->directiveCount == 2 && atLimit->installSize == 0 &&
          atLimit->directives.size() == (keep ? 2u : 0u));
    // The third entry must be refused before its fields are materialized.
    CHECK(!bounded(R"({"Directives":[{},{}],"Directives":[{"To":"long"}]})", keep));
    CHECK(error.contains("too many directives"));
    CHECK(!bounded(R"({"Directives":[null,"a\u0062",{}]})", keep));
    CHECK(error.contains("too many directives"));
  }

  // A fresh per-element budget for each record, shared by its entire subtree.
  limits = {};
  limits.maxElementBytes = 256;
  CHECK(bounded(R"({"Directives":[{},{},{}]})").has_value());
  CHECK(!bounded(R"({"Directives":[{"To":"x"}]})"));
  CHECK(error.contains("too large"));
  CHECK(!bounded(R"({"Extra":[[1,2,3],[4,5,6]]})"));

  // The list-wide budget includes the records themselves, even in preview,
  // without Size, or with a zero Size. Archives and directives share it.
  limits = {};
  limits.maxMetadataBytes = 1024;
  for (const bool keep : {false, true}) {
    CHECK(bounded(R"({"Directives":[{},{"Size":0},{"Size":null}]})", keep).has_value());
    CHECK(!bounded(R"({"Directives":[{},{},{},{}]})", keep));
    CHECK(!bounded(R"({"Directives":[{"Size":0},{"Size":0},{"Size":0},{"Size":0}]})",
                   keep));
    CHECK(bounded(R"({"Archives":[{}],"Directives":[{}]})", keep).has_value());
    CHECK(!bounded(R"({"Archives":[{}],"Directives":[{},{}]})", keep));
    CHECK(error.contains("too large"));
  }
}

void testTop()
{
  QString error;
  Spec s;
  s.top.insert("IsNSFW", true);
  auto list = wj::readModList(s.write(at("top.wabbajack")), &error);
  CHECK(list.has_value());
  CHECK(list->name == "Test List" && list->author == "Tester" && list->description == "A list for tests");
  CHECK(list->version == "1.2.3" && list->wabbajackVersion == "4.0" && list->game == "SkyrimSpecialEdition");
  CHECK(list->website == "https://example.test" && list->readme == "https://example.test/readme");
  CHECK(list->community == "https://example.test/chat" && list->nsfw);

  // values of the wrong type are empty, others are ignored, and containers at the top are skipped
  auto raw = readRaw(
      "\xEF\xBB\xBF{\"Name\":5,\"Author\":null,\"IsNSFW\":\"yes\",\"Tags\":[\"a\",{\"b\":[1,2.5,true,null]}],"
      "\"Extra\":{\"x\":{\"y\":[[]]}},\"Unknown\":\"v\",\"Version\":\"7\",\"Archives\":5,"
      "\"Directives\":{\"k\":1}}",
      &error);
  CHECK(raw.has_value());
  CHECK(raw->name.isEmpty() && raw->author.isEmpty() && !raw->nsfw && raw->version == "7");
  CHECK(raw->archives.empty() && raw->directives.empty());

  // a list that is an array, a scalar, empty containers
  CHECK(readRaw("[1,2,[3]]", &error).has_value());
  CHECK(readRaw("{}", &error).has_value());
  CHECK(readRaw("{\"Archives\":[],\"Directives\":[]}", &error).has_value());
  CHECK(readRaw("\"text\"", &error).has_value());

  // not JSON, cut short, too deep
  error.clear();
  CHECK(!readRaw("{\"Name\":", &error).has_value());
  CHECK(error.contains("not valid JSON"));
  CHECK(!readRaw("not json at all", &error).has_value());
  CHECK(!readRaw(QByteArray(300, '[') + QByteArray(300, ']'), &error).has_value());
  CHECK(!readRaw("", &error).has_value());
}

// ---- the archives ------------------------------------------------------------------------

void testArchives()
{
  QString error;
  Spec s;
  auto add = [&](const QByteArray& content, const QString& name, const QJsonObject& state) {
    s.archives.append(archiveOf(content, name, state));
  };
  add("nexus", "nexus.7z", withType("NexusDownloader, Wabbajack.Lib", {{"GameName", "SkyrimSpecialEdition"}, {"ModID", 12}, {"FileID", 34}, {"Name", "A mod"}, {"Author", "Me"}, {"Version", "2"}}));
  add("nexus2", "nexus2.7z", withType("Nexus", {{"Game", "Fallout4"}, {"ModID", "56"}, {"FileID", 78.0}}));
  add("game", "Skyrim.esm", withType("GameFileSourceDownloader, Wabbajack.Lib", {{"Game", "SkyrimSpecialEdition"}, {"GameFile", "Data\\Skyrim.esm"}, {"GameVersion", "1.6.1"}}));
  add("http", "http.7z", withType("HttpDownloader, Wabbajack.Lib", {{"Url", "https://example.test/a.7z"}, {"Headers", QJsonArray{"Referer: x", 5, "Agent: y"}}}));
  add("http2", "http2.7z", withType("HTTPDownloader", {{"URL", "https://example.test/b.7z"}, {"Headers", 5}}));
  add("cdn", "cdn.7z", withType("WabbajackCDNDownloader+State, Wabbajack.Lib", {{"Url", "https://authored-files.wabbajack.org/x"}}));
  add("gd", "gd.7z", withType("GoogleDriveDownloader", {{"Id", "driveid"}}));
  add("mega", "mega.7z", withType("MegaDownloader", {{"Url", "https://mega.test/x"}, {"Headers", QJsonArray{"A: b"}}}));
  add("mf", "mf.7z", withType("MediaFireDownloader", {{"Url", "https://mf.test/x"}}));
  add("moddb", "moddb.7z", withType("ModDBDownloader", {{"Url", "https://moddb.test/x"}}));
  add("ll", "ll.7z", withType("LoversLabOAuthDownloader", {{"IPS4Url", "https://ll.test/x"}, {"Name", "N"}, {"Author", "A"}, {"Version", "V"}}));
  add("ll2", "ll2.7z", withType("VectorPlexusDownloader", {{"URL", "https://vp.test/x"}}));
  add("ta", "ta.7z", withType("TESAllianceDownloader", {}));
  add("manual", "manual.7z", withType("ManualDownloader", {{"Url", "https://manual.test/x"}, {"Prompt", "Click it"}}));
  add("beth", "beth.7z", withType("BethesdaNetDownloader", {{"Name", "Bethesda mod"}}));
  add("unknown", "unknown.7z", withType("StrangeDownloader, Wabbajack.Lib", {}));
  add("untyped", "untyped.7z", QJsonObject{{"Url", "x"}});
  add("nostate", "nostate.7z", QJsonObject{});
  // no State object, a State that isn't one, a hash that isn't one, an archive that isn't one
  s.archives.append(QJsonObject{{"Hash", "AAAA"}, {"Name", "nostate2.7z"}, {"Size", 3}});
  s.archives.append(QJsonObject{{"Hash", b64("badstate")}, {"Name", "badstate.7z"}, {"State", 5}});
  s.archives.append(QJsonObject{{"Hash", 5}, {"Name", "numhash.7z"}, {"Size", "12"}});
  s.archives.append(QJsonObject{{"Name", "nohash.7z"}, {"Size", 1.0e3}, {"Meta", "[General]"}});
  s.archives.append(QJsonObject{{"Hash", QJsonValue()}, {"Name", "nullhash.7z"}});
  s.archives.append(5);
  s.archives.append("a string");
  s.archives.append(QJsonArray{1, 2});

  auto list = wj::readModList(s.write(at("archives.wabbajack")), &error, false);
  CHECK(list.has_value());
  if (!list) {
    return;
  }
  auto find = [&](const char* name) -> const wj::Archive* {
    for (const wj::Archive& a : list->archives) {
      if (a.name == name) {
        return &a;
      }
    }
    return nullptr;
  };
  const wj::Archive* a = find("nexus.7z");
  CHECK(a && a->source == wj::Source::Nexus && a->nexusGame == "SkyrimSpecialEdition" && a->modId == 12 &&
        a->fileId == 34 && a->modName == "A mod" && a->author == "Me" && a->version == "2" &&
        a->hash == hash64("nexus") && a->size == 5 && !a->badHash && a->sourceType == "NexusDownloader");
  a = find("nexus2.7z");
  CHECK(a && a->nexusGame == "Fallout4" && a->modId == 56 && a->fileId == 78);
  a = find("Skyrim.esm");
  CHECK(a && a->source == wj::Source::GameFile && a->game == "SkyrimSpecialEdition" &&
        a->gameFile == "Data\\Skyrim.esm" && a->gameVersion == "1.6.1");
  a = find("http.7z");
  CHECK(a && a->source == wj::Source::Http && a->url == "https://example.test/a.7z" &&
        a->headers == QStringList({"Referer: x", "Agent: y"}));
  a = find("http2.7z");
  CHECK(a && a->source == wj::Source::Http && a->url == "https://example.test/b.7z" && a->headers.isEmpty());
  a = find("cdn.7z");
  CHECK(a && a->source == wj::Source::WabbajackCdn && a->sourceType == "WabbajackCDNDownloader");
  a = find("gd.7z");
  CHECK(a && a->source == wj::Source::GoogleDrive && a->url == "driveid");
  a = find("mega.7z");
  CHECK(a && a->source == wj::Source::Mega && a->url == "https://mega.test/x" && a->headers.isEmpty());
  a = find("mf.7z");
  CHECK(a && a->source == wj::Source::MediaFire && a->url == "https://mf.test/x");
  a = find("moddb.7z");
  CHECK(a && a->source == wj::Source::ModDB);
  a = find("ll.7z");
  CHECK(a && a->source == wj::Source::LoversLab && a->url == "https://ll.test/x" && a->modName == "N" &&
        a->author == "A" && a->version == "V");
  a = find("ll2.7z");
  CHECK(a && a->source == wj::Source::LoversLab && a->url == "https://vp.test/x");
  a = find("ta.7z");
  CHECK(a && a->source == wj::Source::LoversLab && a->url.isEmpty());
  a = find("manual.7z");
  CHECK(a && a->source == wj::Source::Manual && a->url == "https://manual.test/x" && a->prompt == "Click it");
  a = find("beth.7z");
  CHECK(a && a->source == wj::Source::Bethesda && a->modName == "Bethesda mod");
  a = find("unknown.7z");
  CHECK(a && a->source == wj::Source::Unknown && a->sourceType == "StrangeDownloader");
  a = find("untyped.7z");
  CHECK(a && a->source == wj::Source::Unknown && a->sourceType.isEmpty());
  CHECK(find("nostate.7z")->source == wj::Source::Unknown);
  a = find("nostate2.7z");
  CHECK(a && a->badHash && a->hash == 0 && a->size == 3);
  CHECK(find("badstate.7z") && find("badstate.7z")->source == wj::Source::Unknown);
  a = find("numhash.7z");
  CHECK(a && a->badHash && a->size == 12);
  a = find("nohash.7z");
  CHECK(a && !a->badHash && a->hash == 0 && a->size == 1000 && a->meta == "[General]");
  CHECK(find("nullhash.7z") && !find("nullhash.7z")->badHash);
  // the ones that aren't objects are skipped
  CHECK(list->archives.size() == 23);
  CHECK(list->unknownTypes == QStringList({"?", "StrangeDownloader"}));
  CHECK(list->directives.empty());
}

// ---- the directives ----------------------------------------------------------------------

void testDirectives()
{
  QString error;
  Spec s;
  const QByteArray mo   = "ModOrganizer release";
  const QByteArray arc  = "an archive";
  const QByteArray plug = "a plugin archive";
  s.archives.append(archiveOf(mo, "MO2.7z", withType("NexusDownloader", {{"ModID", 1}, {"FileID", 2}})));
  s.archives.append(archiveOf(arc, "arc.7z", withType("HttpDownloader", {{"Url", "http://x.test/a"}})));
  s.archives.append(archiveOf(plug, "plug.7z", withType("HttpDownloader", {{"Url", "http://x.test/p"}})));

  auto& d = s.directives;
  d.append(fromArchive(mo, {"ModOrganizer.exe"}, "ModOrganizer.exe", "mo-exe"));
  d.append(fromArchive(mo, {"plugins\\core.py"}, "plugins\\core\\core.py", "mo-plugin"));
  d.append(fromArchive(arc, {"a.txt"}, "mods\\A\\a.txt", "aaaa"));
  d.append(fromArchive(arc, {"b.txt", "inner.txt"}, "mods/B/b.exe", "bbbbbb"));
  d.append(fromArchive(plug, {"p.py"}, "plugins\\extra\\p.py", "pppp"));
  d.append(fromArchive(plug, {"p2.py"}, "plugins\\p2.py", "pppp"));
  d.append(fromArchive(plug, {"p3.py"}, "plugins", "pppp"));
  d.append(fromArchive(arc, {"x"}, "profiles\\Default\\modlist.txt", "x"));
  d.append(fromArchive(arc, {"x"}, "profiles\\Default\\loadorder.txt", "x"));
  d.append(fromArchive(arc, {"x"}, "profiles\\Second\\plugins.txt", "x"));
  d.append(fromArchive(arc, {"x"}, "profiles\\root.txt", "x"));
  d.append(fromArchive(arc, {"x"}, "profiles\\", "x"));
  d.append(fromArchive(arc, {"x"}, "profiles", "x"));
  d.append(fromArchive(arc, {"x"}, "mods\\C\\very\\long\\path\\that\\goes\\on\\and\\on\\c.dds", "x", "PatchedFromArchive, Wabbajack.Lib"));
  d.append(fromArchive(arc, {"x"}, "mods\\C\\t.dds", "x", "TransformedTexture"));
  d.append(QJsonObject{{"$type", "InlineFile, Wabbajack.Lib"}, {"Hash", "AAAAAAAAAAA="}, {"Size", 7}, {"To", "mods\\I\\i.ini"}, {"SourceDataID", "id-1"}});
  d.append(QJsonObject{{"$type", "RemappedInlineFile"}, {"Size", 8}, {"To", "ModOrganizer.ini"}, {"SourceDataID", "id-2"}});
  d.append(QJsonObject{{"$type", "ArchiveMeta"}, {"Size", 100}, {"To", "downloads\\x.meta"}, {"SourceDataID", "id-3"}});
  d.append(QJsonObject{{"$type", "PropertyFile"}, {"Size", 9}, {"To", "banner.png"}, {"SourceDataID", "id-4"}});
  d.append(QJsonObject{{"$type", "CreateBSA, Wabbajack.Lib"}, {"Size", 0}, {"To", "mods\\B\\B.bsa"}, {"TempID", "tmp-1"},
                       {"State", QJsonObject{{"$type", "BSAState, Wabbajack.Lib"}, {"Version", 105}}},
                       {"FileStates", QJsonArray{QJsonObject{{"Path", "a.txt"}}}}, {"Ignored", true}});
  d.append(QJsonObject{{"$type", "MergedPatch, Wabbajack.Lib"}, {"Size", 11}, {"To", "mods\\M\\M.esp"}, {"PatchID", "patch-1"},
                       {"Sources", QJsonArray{QJsonObject{{"RelativePath", "mods\\A\\a.txt"}}}}});
  d.append(QJsonObject{{"$type", "TransformedTexture, Wabbajack.Lib"}, {"Size", 12}, {"To", "mods\\T\\t.dds"},
                       {"ArchiveHashPath", QJsonArray{b64(arc), "t.dds"}}, {"ImageState", QJsonObject{{"Width", 4}}}});
  d.append(QJsonObject{{"$type", "InlineFile"}, {"To", "plain.txt"}});  // no data id at all
  d.append(QJsonObject{{"$type", "NewKind"}, {"Size", 13}, {"To", "x"}});
  d.append(QJsonObject{{"To", "typeless"}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"Hash", 5}, {"To", "a"}, {"ArchiveHashPath", QJsonArray{1, "x"}}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"To", "b"}, {"ArchiveHashPath", QJsonArray{"AAAA", "x"}}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"To", "c"}, {"ArchiveHashPath", QJsonArray{b64(arc), 5, "ok", 6}}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"To", "d"}, {"ArchiveHashPath", QJsonArray{}}});
  d.append(QJsonObject{{"$type", "FromArchive"}, {"To", "e"}, {"ArchiveHashPath", "text"}});
  d.append(5);
  d.append(QJsonArray{});

  auto list = wj::readModList(s.write(at("directives.wabbajack")), &error, true);
  CHECK(list.has_value());
  if (!list) {
    return;
  }
  CHECK(list->directiveCount == 30);
  CHECK(list->directives.size() == size_t(list->directiveCount));
  using T = wj::DirectiveType;
  CHECK(list->byType[int(T::FromArchive)].count == 18);
  CHECK(list->byType[int(T::PatchedFromArchive)].count == 1);
  CHECK(list->byType[int(T::TransformedTexture)].count == 2 + 1 - 1 + 0);
  CHECK(list->byType[int(T::InlineFile)].count == 2);
  CHECK(list->byType[int(T::RemappedInlineFile)].count == 1);
  CHECK(list->byType[int(T::ArchiveMeta)].count == 1 && list->byType[int(T::ArchiveMeta)].size == 100);
  CHECK(list->byType[int(T::PropertyFile)].count == 1);
  CHECK(list->byType[int(T::CreateBSA)].count == 1);
  CHECK(list->byType[int(T::MergedPatch)].count == 1);
  CHECK(list->byType[int(T::Unknown)].count == 2);
  CHECK(list->unknownTypes == QStringList({"?", "NewKind"}));
  CHECK(list->profiles == QStringList({"Default", "Second"}));
  CHECK(list->extraPlugins == QStringList({"extra", "p2.py"}));
  CHECK(list->archives[0].isModOrganizer && !list->archives[1].isModOrganizer);
  CHECK(list->archives[0].uses == 2 && list->archives[1].uses > 5);
  CHECK(list->modOrganizerFiles.count == 2);
  CHECK(list->modOrganizerFiles.size == QByteArray("mo-exe").size() + QByteArray("mo-plugin").size());
  CHECK(list->directives[0].modOrganizerFile && list->directives[1].modOrganizerFile);
  CHECK(!list->directives[2].modOrganizerFile);
  CHECK(list->directives[3].to == "mods\\B\\b.exe");
  CHECK(list->directives[3].archivePath == QStringList({"b.txt", "inner.txt"}));
  CHECK(list->programs.contains("mods\\b\\b.exe") && list->programs.contains("modorganizer.exe"));
  CHECK(list->longestPath > 40);
  // what the install writes: everything but the .meta files and Mod Organizer's own
  qint64 size = 0;
  for (const auto& dir : list->directives) {
    if (dir.type != T::ArchiveMeta && !dir.modOrganizerFile) {
      size += dir.size;
    }
  }
  CHECK(list->installSize == size);
  // the data of each kind
  auto byTo = [&](const char* to) -> const wj::Directive* {
    for (const auto& dir : list->directives) {
      if (dir.to == to) {
        return &dir;
      }
    }
    return nullptr;
  };
  const wj::Directive* dir = byTo("mods\\I\\i.ini");
  CHECK(dir && dir->dataId == "id-1" && dir->hash == 0 && !dir->badHash);
  dir = byTo("ModOrganizer.ini");
  CHECK(dir && dir->dataId == "id-2" && !dir->badHash && dir->type == T::RemappedInlineFile);
  dir = byTo("downloads\\x.meta");
  CHECK(dir && dir->dataId == "id-3");
  dir = byTo("banner.png");
  CHECK(dir && dir->dataId == "id-4");
  dir = byTo("mods\\B\\B.bsa");
  CHECK(dir && dir->dataId == "tmp-1" && dir->extra.contains("BSAState") && dir->extra.contains("FileStates") &&
        !dir->extra.contains("Ignored"));
  dir = byTo("mods\\M\\M.esp");
  CHECK(dir && dir->dataId == "patch-1" && dir->extra.contains("Sources"));
  dir = byTo("mods\\T\\t.dds");
  CHECK(dir && dir->extra.contains("ImageState") && dir->type == T::TransformedTexture);
  dir = byTo("mods\\C\\very\\long\\path\\that\\goes\\on\\and\\on\\c.dds");
  CHECK(dir && dir->type == T::PatchedFromArchive);
  dir = byTo("plain.txt");
  CHECK(dir && dir->dataId.isEmpty() && dir->archiveHash == 0);
  dir = byTo("a");
  CHECK(dir && dir->badHash);
  dir = byTo("b");
  CHECK(dir && dir->badHash);
  dir = byTo("c");
  CHECK(dir && !dir->badHash && dir->archivePath == QStringList({"ok"}));
  dir = byTo("d");
  CHECK(dir && !dir->badHash && dir->archiveHash == 0);
  dir = byTo("e");
  CHECK(dir && dir->archiveHash == 0);
  // the same list without the directives kept
  auto lean = wj::readModList(at("directives.wabbajack"), &error, false);
  CHECK(lean && lean->directives.empty() && lean->directiveCount == list->directiveCount);
  CHECK(lean->installSize == list->installSize && lean->archives[0].isModOrganizer);
}

// the programs and DLLs the list leaves for the game's folder, which the install
// question names (sorted, once each, without sources, symbols or other folders)
void testGameFolderPrograms()
{
  QString error;
  Spec s;
  const QByteArray arc = "manual files";
  s.archives.append(archiveOf(arc, "skse.7z", withType("HttpDownloader", {{"Url", "http://x.test/s"}})));
  auto& d = s.directives;
  d.append(fromArchive(arc, {"a"}, "__Files Requiring Manual Install\\skse64_loader.exe", "a"));
  d.append(fromArchive(arc, {"b"}, "__Files Requiring Manual Install\\skse64_1_6_1170.dll", "b"));
  d.append(fromArchive(arc, {"c"}, "__Files Requiring Manual Install\\Data\\Scripts\\Actor.pex", "c"));
  d.append(fromArchive(arc, {"d"}, "__Files Requiring Manual Install\\src\\skse64\\x.dll", "d"));
  d.append(fromArchive(arc, {"e"}, "__Files Requiring Manual Install\\skse64_loader.pdb", "e"));
  d.append(fromArchive(arc, {"f"}, "Game Folder Files/dinput8.dll", "f"));
  d.append(fromArchive(arc, {"g"}, "manual game files\\plugins\\Engine.ASI", "g"));
  d.append(fromArchive(arc, {"h"}, "Game Folder Files\\DINPUT8.dll", "h"));
  d.append(fromArchive(arc, {"i"}, "__Geck Patcher\\FNVpatch.exe", "i"));
  d.append(fromArchive(arc, {"j"}, "mods\\SKSE\\skse64_loader.exe", "j"));
  d.append(fromArchive(arc, {"k"}, "Game Folder Files", "k"));
  auto list = wj::readModList(s.write(at("gamefolder.wabbajack")), &error, false);
  CHECK(list.has_value());
  if (!list) {
    return;
  }
  CHECK(list->gameFolderPrograms ==
        QStringList({"DINPUT8.dll", "plugins\\Engine.ASI", "skse64_1_6_1170.dll",
                     "skse64_loader.exe"}));

  // a list without such folders names none
  Spec plain;
  plain.archives.append(archiveOf(arc, "skse.7z", withType("HttpDownloader", {{"Url", "http://x.test/s"}})));
  plain.directives.append(fromArchive(arc, {"a"}, "mods\\A\\a.dll", "a"));
  auto none = wj::readModList(plain.write(at("nogamefolder.wabbajack")), &error, false);
  CHECK(none && none->gameFolderPrograms.isEmpty());
}

// ---- long values, read in blocks ---------------------------------------------------------

QByteArray bigString(int n, char c = 'x')
{
  return QByteArray(n, c);
}

void testStream()
{
  QString error;
  const int block = 4 * 1024 * 1024;

  // strings, keys and numbers that cross the 4 MB blocks, at the top and inside elements
  QByteArray json = "{\"Name\":\"" + bigString(block + 1000, 'n') + "\",\"" + bigString(block + 500, 'k') +
                    "\":1,\"Description\":\"short\",\"Archives\":[";
  json += "{\"Hash\":\"" + b64("big").toUtf8() + "\",\"Name\":\"" + bigString(block + 10, 'a') + "\",\"Size\":5,\"Meta\":\"" +
          bigString(block / 2) + "\",\"State\":{\"$type\":\"HttpDownloader\",\"Url\":\"" + bigString(block) +
          "\"}},";
  json += "\"" + bigString(block + 5, 's') + "\",";
  json += "{\"" + bigString(block + 1, 'q') + "\":7,\"Name\":\"after\",\"Size\":12345678901234},";
  json += "5.5,true,null,{\"Name\":\"last\",\"State\":{\"$type\":\"MegaDownloader\",\"Url\":\"u\"}}";
  json += "],\"Directives\":[{\"$type\":\"InlineFile\",\"To\":\"" + bigString(block) +
          "\",\"Size\":3,\"SourceDataID\":\"x\"}]}";
  auto list = readRaw(json, &error);
  CHECK(list.has_value());
  if (list) {
    CHECK(list->name.size() == block + 1000);
    CHECK(list->description == "short");
    CHECK(list->archives.size() == 3);
    CHECK(list->archives[0].name.size() == block + 10 && list->archives[0].meta.size() == block / 2);
    CHECK(list->archives[0].url.size() == block);
    CHECK(list->archives[1].name == "after" && list->archives[1].size == 12345678901234LL);
    CHECK(list->archives[2].name == "last");
    CHECK(list->directives.size() == 1 && list->directives[0].to.size() == block);
  }

  // a number across a block's end: its start is a few bytes before it
  const QByteArray head = "{\"Pad\":\"";
  const QByteArray tail = "\",\"N\":123456789012345,\"Archives\":[{\"Name\":\"n\",\"Size\":98765432109876}],\"Directives\":[]}";
  const int padLen      = block - 4 - int(head.size()) - int(QByteArray("\",\"N\":").size());
  auto split            = readRaw(head + bigString(padLen) + tail, &error);
  CHECK(split && split->archives.size() == 1 && split->archives[0].size == 98765432109876LL);
  // numbers of every kind, as sizes and as names
  auto numbers = readRaw("{\"Archives\":[{\"Name\":\"u\",\"Size\":18446744073709551615,\"X\":1.5e3,\"Y\":-3,\"Z\":true,\"W\":null},"
                         "{\"Name\":\"d\",\"Size\":2.9e3},{\"Name\":\"s\",\"Size\":\"4096\"},{\"Name\":\"t\",\"Size\":true},"
                         "{\"Name\":18446744073709551615},{\"Name\":-5},{\"Name\":1.5}]}",
                         &error);
  CHECK(numbers && numbers->archives.size() == 7);
  if (numbers && numbers->archives.size() == 7) {
    CHECK(numbers->archives[1].size == 2900 && numbers->archives[2].size == 4096 && numbers->archives[3].size == 0);
    CHECK(numbers->archives[4].name == "18446744073709551615" && numbers->archives[5].name == "-5" &&
          numbers->archives[6].name.isEmpty());
  }
  // text that isn't UTF-8 is taken as it is
  auto latin = readRaw("{\"Name\":\"caf\xe9 \xff\"}", &error);
  CHECK(latin && latin->name.contains("caf"));
  // a name with escapes and unicode
  auto esc = readRaw("{\"Name\":\"a\\n\\u00e9\\ud83d\\ude00\\\"\"}", &error);
  CHECK(esc && esc->name.startsWith("a\n"));
}

// stopped while it reads: another thread sets the flag when the extracted list shows up in the
// temp folder, long before the parser is done with a list this big
void testStopWhileReading()
{
  QString error;
  Spec s;
  s.useRaw = true;
  QByteArray json = "{\"Name\":\"big\",\"Archives\":[";
  const QByteArray one = "{\"Hash\":\"AAAAAAAAAAA=\",\"Name\":\"some archive name.7z\",\"Size\":123456,\"State\":{\"$type\":\"HttpDownloader\",\"Url\":\"http://example.test/a/b/c\"}},";
  const int count      = 400000;
  json.reserve(int(one.size()) * count + 100);
  for (int i = 0; i < count; ++i) {
    json += one;
  }
  json += "{}],\"Directives\":[]}";
  s.rawModlist = json;
  const QString list = s.write(at("stopreading.wabbajack"));
  bool sawCancelled  = false;
  for (int attempt = 0; attempt < 12 && !sawCancelled; ++attempt) {
    std::atomic_bool stop(false);
    std::atomic_bool done(false);
    std::thread watcher([&] {
      const qint64 want = json.size();
      while (!done.load()) {
        const auto dirs = QDir(QDir::tempPath()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo& d : dirs) {
          if (d.fileName().startsWith("wabbajacklist_test")) {
            if (QFileInfo(d.filePath() + "/modlist").size() >= want) {
              // the file has its full size a little before the extraction ends, and stopping
              // there says "stopped": each attempt waits longer, until it is being read
              QThread::msleep(attempt * 10);
              stop.store(true);
              return;
            }
          }
        }
        QThread::usleep(200);
      }
    });
    auto result = wj::readModList(list, &error, false, &stop);
    done.store(true);
    watcher.join();
    sawCancelled = !result.has_value() && error == "cancelled";
  }
  CHECK(sawCancelled);
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  // archive.dll loads dlls/7z.dll from the working folder
  QDir::setCurrent(QCoreApplication::applicationDirPath());
  kit::captureLog("wabbajacklist_test");
  g_work = kit::scratch("wabbajacklist");

  testListFile();
  testGames();
  testZip();
  testListLimits();
  testTop();
  testArchives();
  testDirectives();
  testGameFolderPrograms();
  testStream();
  testStopWhileReading();
  return kit::finish("wabbajacklist_test");
}
