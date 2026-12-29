// MO2 Revamped: tests for the decisions of the download manager that downloadrules.cpp
// doesn't hold (downloadlogic.cpp, not shipped): the .meta file read and written, the
// rows of the list, which game and pending download a link is for, pausing, resuming and
// removing, progress and stalls, Nexus' answers turned into file information and the texts
// of how a reply ended. Build and run: coverage.ps1 -Only organizer -OnlyTests downloadlogic_test
#include "downloadlogic.h"

#include "bbcode.h"
#include "testkit.h"

#include <QCoreApplication>
#include <QDir>
#include <QHttp2Configuration>
#include <QRegularExpression>
#include <QSettings>

using namespace DownloadLogic;
using kit::write;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

namespace
{
QString g_dir;
using S = DownloadManager;

QVariantMap file(const QString& fileName, const QString& name, const QString& version, int category,
                 int id, qint64 uploaded, const QString& description = "d")
{
  return {{"file_name", fileName},
          {"name", name},
          {"version", version},
          {"category_id", category},
          {"file_id", id},
          {"uploaded_timestamp", uploaded},
          {"description", description}};
}

void testMeta()
{
  // a file with a .meta: every key, the defaults for those missing
  write(g_dir + "/a.7z", "data");
  write(g_dir + "/a.7z.meta",
        "[General]\nremoved=true\npaused=true\nuninstalled=true\ninstalled=true\n"
        "url=\"http://x/a;http://y/a\"\ngameName=skyrimse\nmodID=3\nfileID=4\nname=A\nmodName=M\n"
        "description=D\nversion=1.0\nnewestVersion=1.1\ncategory=5\nfileCategory=2\n"
        "repository=Other\nsourceList= list \n");
  auto m = readMeta(g_dir + "/a.7z");
  CHECK(m.removed && m.paused && m.uninstalled && m.installed);
  CHECK(m.url == "http://x/a;http://y/a" && m.gameName == "skyrimse" && m.modID == 3 &&
        m.fileID == 4);
  CHECK(m.name == "A" && m.modName == "M" && m.description == "D" && m.version == "1.0" &&
        m.newestVersion == "1.1");
  CHECK(m.category == 5 && m.fileCategory == 2 && m.repository == "Other" &&
        m.sourceList == "list");
  CHECK(m.created.isValid());

  // no .meta: defaults
  write(g_dir + "/b.7z", "x");
  m = readMeta(g_dir + "/b.7z");
  CHECK(!m.removed && !m.paused && m.version == "0" && m.newestVersion == "0" &&
        m.repository == "Nexus" && m.url.isEmpty() && m.userData.isEmpty());
  // no file either: the date is not valid
  CHECK(!fileCreated(QFileInfo(g_dir + "/missing.7z")).isValid());
  CHECK(fileCreated(QFileInfo(g_dir + "/b.7z")).isValid());

  // flags
  setMetaFlags(g_dir + "/b.7z.meta", {{"installed", true}, {"uninstalled", false}});
  m = readMeta(g_dir + "/b.7z");
  CHECK(m.installed && !m.uninstalled);

  // everything written is read back
  MetaFields f;
  f.gameName     = "fallout4";
  f.modID        = 9;
  f.fileID       = 8;
  f.urls         = {"https://a/1", "https://b/2"};
  f.name         = "N";
  f.description  = "Desc";
  f.modName      = "Mod";
  f.version      = "2.0";
  f.newestVersion = "2.1";
  f.fileTime     = QDateTime::fromMSecsSinceEpoch(1700000000000);
  f.fileCategory = 3;
  f.category     = 6;
  f.repository   = "Nexus";
  f.userData     = {{"k", "v"}};
  f.state        = S::STATE_PAUSED;
  f.hidden       = true;
  writeMeta(g_dir + "/c.7z.meta", f);
  write(g_dir + "/c.7z", "x");
  m = readMeta(g_dir + "/c.7z");
  CHECK(m.gameName == "fallout4" && m.modID == 9 && m.fileID == 8 &&
        m.url == "https://a/1;https://b/2" && m.name == "N" && m.description == "Desc");
  CHECK(m.modName == "Mod" && m.version == "2.0" && m.newestVersion == "2.1" &&
        m.fileCategory == 3 && m.category == 6 && m.repository == "Nexus");
  CHECK(m.userData.value("k") == "v" && m.paused && m.removed && !m.installed &&
        !m.uninstalled);
  CHECK(QSettings(g_dir + "/c.7z.meta", QSettings::IniFormat).value("fileTime").toDateTime() ==
        f.fileTime);
  const auto savedTime = f.fileTime;
  f.fileTime = {};
  writeMeta(g_dir + "/c.7z.meta", f);
  CHECK(QSettings(g_dir + "/c.7z.meta", QSettings::IniFormat).value("fileTime").toDateTime() ==
        savedTime);
  ++f.fileID;
  writeMeta(g_dir + "/c.7z.meta", f);
  CHECK(!QSettings(g_dir + "/c.7z.meta", QSettings::IniFormat).value("fileTime").toDateTime().isValid());

  // installed / uninstalled / error states
  f.state  = S::STATE_INSTALLED;
  f.hidden = false;
  writeMeta(g_dir + "/c.7z.meta", f);
  m = readMeta(g_dir + "/c.7z");
  CHECK(m.installed && !m.uninstalled && !m.paused && !m.removed);
  f.state = S::STATE_UNINSTALLED;
  writeMeta(g_dir + "/c.7z.meta", f);
  m = readMeta(g_dir + "/c.7z");
  CHECK(!m.installed && m.uninstalled && !m.paused);
  f.state = S::STATE_ERROR;
  writeMeta(g_dir + "/c.7z.meta", f);
  CHECK(readMeta(g_dir + "/c.7z").paused);
  f.state = S::STATE_READY;
  writeMeta(g_dir + "/c.7z.meta", f);
  CHECK(!readMeta(g_dir + "/c.7z").paused);

  CHECK(stateForKind(DownloadRules::Kind::Paused) == S::STATE_PAUSED);
  CHECK(stateForKind(DownloadRules::Kind::Uninstalled) == S::STATE_UNINSTALLED);
  CHECK(stateForKind(DownloadRules::Kind::Installed) == S::STATE_INSTALLED);
  CHECK(stateForKind(DownloadRules::Kind::Ready) == S::STATE_READY);
}

void testRows()
{
  CHECK(fileTypeString(1) == "Main" && fileTypeString(2) == "Update" &&
        fileTypeString(3) == "Optional" && fileTypeString(4) == "Old" &&
        fileTypeString(5) == "Miscellaneous" && fileTypeString(6) == "Deleted" &&
        fileTypeString(7) == "Archived" && fileTypeString(0) == "Unknown" &&
        fileTypeString(99) == "Unknown");
  CHECK(!isInfoIncomplete(true, "Nexus", 0, 0));
  CHECK(!isInfoIncomplete(false, "Other", 0, 0));
  CHECK(isInfoIncomplete(false, "Nexus", 0, 5));
  CHECK(isInfoIncomplete(false, "Nexus", 5, 0));
  CHECK(!isInfoIncomplete(false, "Nexus", 5, 5));
  CHECK(displayName("Mod", "Main", "1.0") == "Mod (Main, v1.0)");

  const std::map<QString, GameNames> games = {
      {"SkyrimSE", {"SkyrimSE", "skyrimspecialedition", "Skyrim Special Edition"}},
      {"Skyrim", {"Skyrim", "skyrim", "Skyrim"}},
      {"SkyrimVR", {"SkyrimVR", "skyrimspecialedition", "Skyrim VR"}}};
  const GameLookup lookup = [&](const QString& g) -> std::optional<GameNames> {
    const auto it = games.find(g);
    if (it == games.end()) {
      return std::nullopt;
    }
    return it->second;
  };
  const QStringList names = {"Missing", "SkyrimSE", "Skyrim", "SkyrimVR"};
  CHECK(matchGameByNexusName("SKYRIMSPECIALEDITION", names, lookup, false) ==
        QString("SkyrimSE"));
  CHECK(matchGameByNexusName("skyrimspecialedition", names, lookup, true) ==
        QString("SkyrimVR"));
  CHECK(matchGameByNexusName("skyrim", names, lookup, true) == QString("Skyrim"));
  CHECK(!matchGameByNexusName("fallout", names, lookup, false).has_value());
  CHECK(!matchGameByNexusName("fallout", {}, lookup, true).has_value());

  CHECK(matchLinkGame("skyrim", names, lookup) == QString("Skyrim"));
  CHECK(matchLinkGame("SKYRIMVR", names, lookup) == QString("SkyrimVR"));   // by short name
  CHECK(matchLinkGame("skyrimspecialedition", names, lookup) == QString("SkyrimSE"));
  CHECK(!matchLinkGame("fallout", names, lookup).has_value());
  CHECK(!matchLinkGame("skyrim", {"Missing"}, lookup).has_value());

  const std::vector<GameNames> plugins = {games.at("Skyrim"), games.at("SkyrimSE")};
  CHECK(linkGameDisplayName("SkyrimSE", plugins) == "Skyrim Special Edition");
  CHECK(linkGameDisplayName("skyrimspecialedition", plugins) == "Skyrim Special Edition");
  CHECK(linkGameDisplayName("fallout", plugins) == "fallout");
  CHECK(linkGameDisplayName("fallout", {}) == "fallout");

  const QVector<Pending> pending = {{"SkyrimSE", 1, 2}, {"Skyrim", 1, 2}, {"SkyrimSE", 3, 4}};
  CHECK(findPending(pending, "skyrimse", 1, 2) == 0);
  CHECK(findPending(pending, "SKYRIM", 1, 2) == 1);
  CHECK(findPending(pending, "SkyrimSE", 3, 4) == 2);
  CHECK(findPending(pending, "SkyrimSE", 3, 5) == -1);
  CHECK(findPending(pending, "SkyrimSE", 4, 4) == -1);
  CHECK(findPending(pending, "Fallout4", 1, 2) == -1);
  CHECK(findPending({}, "SkyrimSE", 1, 2) == -1);

  // the "already started" texts: name, mod name or none; file name, download name or none
  MOBase::ModRepositoryFileInfo info("g", 7, 8);
  info.name     = "Name";
  info.fileName = "remote.7z";
  auto texts    = alreadyStartedTexts(info, "local.7z");
  CHECK(texts.first == "download requested is already started (mod 7: Name, file 8: remote.7z)");
  CHECK(texts.second.contains("Mod 7:\tName") && texts.second.contains("File 8:\tremote.7z"));
  info.name.clear();
  info.modName = "ModName";
  info.fileName.clear();
  texts = alreadyStartedTexts(info, "local.7z");
  CHECK(texts.first == "download requested is already started (mod 7: ModName, file 8: local.7z)");
  CHECK(texts.second.contains("ModName") && texts.second.contains("local.7z"));
  info.modName.clear();
  texts = alreadyStartedTexts(info, "");
  CHECK(texts.first == "download requested is already started (mod 7: <blank>, file 8: <blank>)");
  CHECK(texts.second.contains("Mod 7:\tunknown") && texts.second.contains("File 8:\tunknown"));

  CHECK(alreadyQueuedText(5, 6) ==
        "There is already a download queued for this file.\n\nMod 5\nFile 6");
}

void testStates()
{
  CHECK(pauseAction(S::STATE_DOWNLOADING, true) == PauseAction::StartPausing);
  CHECK(pauseAction(S::STATE_DOWNLOADING, false) == PauseAction::SetPaused);
  CHECK(pauseAction(S::STATE_FETCHINGMODINFO, false) == PauseAction::SetReady);
  CHECK(pauseAction(S::STATE_FETCHINGFILEINFO, true) == PauseAction::SetReady);
  CHECK(pauseAction(S::STATE_FETCHINGMODINFO_MD5, false) == PauseAction::SetReady);
  CHECK(pauseAction(S::STATE_READY, true) == PauseAction::None);
  CHECK(pauseAction(S::STATE_PAUSED, true) == PauseAction::None);

  CHECK(alreadyComplete(100, 100, true, true, S::STATE_DOWNLOADING));
  CHECK(alreadyComplete(100, 150, true, true, S::STATE_PAUSED));
  CHECK(!alreadyComplete(100, 50, true, true, S::STATE_PAUSED));
  CHECK(!alreadyComplete(100, 100, false, true, S::STATE_PAUSED));
  CHECK(!alreadyComplete(100, 100, true, false, S::STATE_PAUSED));
  CHECK(!alreadyComplete(100, 100, true, true, S::STATE_ERROR));

  CHECK(isFetching(S::STATE_STARTED) && isFetching(S::STATE_PAUSING) &&
        !isFetching(S::STATE_CANCELED) && !isFetching(S::STATE_PAUSED) &&
        !isFetching(S::STATE_ERROR) && isFetching(S::STATE_FETCHINGMODINFO) &&
        isFetching(S::STATE_FETCHINGFILEINFO) && isFetching(S::STATE_FETCHINGMODINFO_MD5) &&
        !isFetching(S::STATE_READY) && !isFetching(S::STATE_NOFETCH));

  CHECK(removeVerdict(true, S::STATE_READY) == RemoveVerdict::ReadOnly);
  CHECK(removeVerdict(true, S::STATE_DOWNLOADING) == RemoveVerdict::ReadOnly);
  CHECK(removeVerdict(false, S::STATE_STARTED) == RemoveVerdict::Active);
  CHECK(removeVerdict(false, S::STATE_DOWNLOADING) == RemoveVerdict::Active);
  CHECK(removeVerdict(false, S::STATE_READY) == RemoveVerdict::Ok);
  CHECK(removeVerdict(false, S::STATE_PAUSED) == RemoveVerdict::Ok);

  CHECK(removalPath("C:/dl", "a.7z", S::STATE_READY, "C:/dl/a.7z.unfinished") == "C:/dl/a.7z");
  CHECK(removalPath("C:/dl", "a.7z", S::STATE_PAUSED, "C:/dl/a.7z.unfinished") ==
        "C:/dl/a.7z.unfinished");
  CHECK(removalPath("C:/dl", "a.7z", S::STATE_ERROR, "C:/dl/x") == "C:/dl/x");

  const std::vector<ListedDownload> listed = {{1, S::STATE_READY},       {2, S::STATE_INSTALLED},
                                              {3, S::STATE_UNINSTALLED}, {4, S::STATE_PAUSED},
                                              {5, S::STATE_DOWNLOADING}};
  CHECK(chosenForRemoval(-1, listed) == (std::vector<unsigned int>{1, 2, 3}));
  CHECK(chosenForRemoval(-2, listed) == (std::vector<unsigned int>{2}));
  CHECK(chosenForRemoval(-3, listed) == (std::vector<unsigned int>{3}));
  CHECK(chosenForRemoval(-1, {}).empty());
}

void testFolder()
{
  const auto filters = nameFilters({"7Z", "Zip"});
  CHECK(filters == (std::vector<std::wstring>{L".7z", L".zip", L".unfinished"}));
  CHECK(nameFilters({}) == (std::vector<std::wstring>{L".unfinished"}));

  write(g_dir + "/orph/a.7z");
  write(g_dir + "/orph/a.7z.meta");
  write(g_dir + "/orph/gone.7z.meta");
  write(g_dir + "/orph/b.7z.unfinished.meta");
  write(g_dir + "/orph/b.7z.unfinished");
  const auto orphans = orphanedMetaFiles(g_dir + "/orph");
  CHECK(orphans.size() == 1 && orphans[0].endsWith("gone.7z.meta"));
  CHECK(orphanedMetaFiles(g_dir + "/no/such/folder").isEmpty());

  const auto listed = namesWithoutUnfinished({L"a.7z", L"b.7z.unfinished", L".unfinished",
                                              L"c.unfinished.unfinished"});
  CHECK(listed.count(L"b.7z") == 1 && listed.count(L"a.7z") == 1 &&
        listed.count(L"b.7z.unfinished") == 1);
  CHECK(listed.count(L"") == 0);                           // ".unfinished" alone is no archive
  CHECK(listed.count(L"c.unfinished") == 1);               // only the last ending is cut
  CHECK(namesWithoutUnfinished({}).empty());

  auto n = parseNexusName("Cool Mod-1234-1-2-3-1700000000");
  CHECK(n.matched && n.name == "Cool Mod" && n.modID == 1234 && n.version == "1.2.3");
  n = parseNexusName("plain archive");
  CHECK(!n.matched && n.name == "plain archive" && n.modID == 0 && n.version.isEmpty());
  CHECK(!parseNexusName("a-12-1.0-123").matched);   // the upload time has 9 to 11 digits

  // 1970-01-01 as a FILETIME, and a later date
  FILETIME epoch;
  epoch.dwHighDateTime = 0x019DB1DE;
  epoch.dwLowDateTime  = 0xD53E8000;
  CHECK(fromFileTime(epoch) == QDateTime::fromMSecsSinceEpoch(0));
  FILETIME later = epoch;
  later.dwLowDateTime += 10000;   // 1 ms
  CHECK(fromFileTime(later) == QDateTime::fromMSecsSinceEpoch(1));
}

void testRequests()
{
  const auto request = downloadRequest(QUrl("https://cdn.example/a.7z"), "Agent/1");
  CHECK(request.url() == QUrl("https://cdn.example/a.7z"));
  CHECK(request.header(QNetworkRequest::UserAgentHeader) == "Agent/1");
  CHECK(request.attribute(QNetworkRequest::CacheSaveControlAttribute) == false);
  CHECK(request.attribute(QNetworkRequest::CacheLoadControlAttribute) ==
        static_cast<int>(QNetworkRequest::AlwaysNetwork));
  CHECK(request.http2Configuration().sessionReceiveWindowSize() == 16777215 &&
        request.http2Configuration().streamReceiveWindowSize() == 16777215);

  auto resume = request;
  addResumeHeaders(resume, false, 1234);
  CHECK(resume.rawHeader("Range") == "bytes=1234-");
  CHECK(!resume.attribute(QNetworkRequest::Http2AllowedAttribute).isValid());
  addResumeHeaders(resume, true, 0);
  CHECK(resume.rawHeader("Range") == "bytes=0-");
  CHECK(resume.attribute(QNetworkRequest::Http2AllowedAttribute) == false);

  CHECK(isWebAddress(QUrl("http://h/x")) && isWebAddress(QUrl("HTTPS://h/x")));
  CHECK(!isWebAddress(QUrl("ftp://h/x")) && !isWebAddress(QUrl("http:///x")) &&
        !isWebAddress(QUrl("file://server/share/x.7z")) && !isWebAddress(QUrl("x.7z")));

  CHECK(!firstNonWebScheme({"http://a/b", "https://c/d"}).has_value());
  CHECK(!firstNonWebScheme({}).has_value());
  CHECK(firstNonWebScheme({"http://a/b", "file://server/x"}) == QString("file"));
  CHECK(firstNonWebScheme({"relative/path.7z"}) == QString("?"));
  CHECK(firstNonWebScheme({"FTP://a/b"}) == QString("ftp"));

  auto plan = planResume({}, 0, false);
  CHECK(plan.kind == ResumeKind::NoUrls);
  plan = planResume({""}, 0, true);
  CHECK(plan.kind == ResumeKind::NoUrls && plan.currentUrl == 0);
  plan = planResume({"https://a/1", "https://b/2"}, 0, false);
  CHECK(plan.kind == ResumeKind::Web && plan.currentUrl == 0 && plan.url == QUrl("https://a/1"));
  // a failed one moves on, round the list
  plan = planResume({"https://a/1", "https://b/2"}, 0, true);
  CHECK(plan.kind == ResumeKind::Web && plan.currentUrl == 1 && plan.url.host() == "b");
  plan = planResume({"https://a/1", "https://b/2"}, 1, true);
  CHECK(plan.currentUrl == 0);
  // an address that is no web address is skipped; the encoded form is read as it is
  plan = planResume({"file://srv/x.7z", "https://b/a%20b"}, 0, false);
  CHECK(plan.kind == ResumeKind::Web && plan.currentUrl == 1 &&
        plan.url.toEncoded() == "https://b/a%20b");
  // none of them is one
  plan = planResume({"file://srv/x.7z", "ftp://h/y"}, 0, false);
  CHECK(plan.kind == ResumeKind::NotWeb && plan.url.scheme() == "ftp" && plan.currentUrl == 1);
  plan = planResume({"file://srv/x.7z"}, 0, false);
  CHECK(plan.kind == ResumeKind::NotWeb && plan.url.scheme() == "file");
}

void testProgress()
{
  CHECK(progressPercent(0, 50, 100) == 50);
  CHECK(progressPercent(100, 50, 100) == 75);
  CHECK(progressPercent(0, 100, 100) == 100);
  CHECK(speedOf(1000, 1000) == 1000.0);
  CHECK(speedOf(500, 250) == 2000.0);
  CHECK(remainingMs(100.0, 1000, 0) == 10000);
  CHECK(remainingMs(0.0, 1000, 0) == 0);
  CHECK(remainingMs(-5.0, 1000, 0) == 0);
  // a server that gives no length (chunked): Qt reports a total of -1; no
  // negative percentage or time, and no division by zero on a resume at 1 byte
  CHECK(progressPercent(0, 5000, -1) == 0);
  CHECK(progressPercent(1, 5000, -1) == 0);
  CHECK(progressPercent(4000, 5000, -1) == 0);
  CHECK(remainingMs(100.0, -1, 5000) == 0);

  CHECK(progressShown(10, 11, 0, 0));
  CHECK(!progressShown(10, 10, 100, 0));
  CHECK(progressShown(10, 10, 250, 0));
  CHECK(!progressShown(10, 10, 1249, 1000));
  CHECK(progressShown(10, 10, 1250, 1000));

  const QString text = progressText(42, 1024.0 * 1024.0, 5000);
  CHECK(text.startsWith("42% - ") && text.contains(" - ~"));
}

void testStalls()
{
  auto entry = [](bool receiving, bool headers, const char* host, qint64 elapsed, qint64 last) {
    StallEntry e;
    e.receiving  = receiving;
    e.hasHeaders = headers;
    e.host       = host;
    e.elapsed    = elapsed;
    e.lastDataAt = last;
    return e;
  };
  CHECK(checkStalled({}).empty());
  const std::vector<StallEntry> entries = {
      entry(false, true, "a", 999999, 0),      // 0: not receiving
      entry(true, true, "a", 70000, 5000),     // 1: 65 s of silence
      entry(true, true, "a", 70000, 69000),    // 2: data a second ago
      entry(true, false, "x", 10000, 0),       // 3: no answer yet, but x is served to 4
      entry(true, true, "X", 10000, 9000),     // 4: x has data
      entry(true, false, "y", 70000, 0),       // 5: nobody else on y: silent for 70 s
      entry(true, false, "z", 10000, 0),       // 6: z's other download went quiet long ago
      entry(true, true, "z", 100000, 1000),    // 7
      entry(true, false, "w", 20000, 0),       // 8: other hosts don't count, not silent enough
      entry(true, false, "a", 70000, 0),       // 9: a has data (2) so it waits in the queue
  };
  const auto v = checkStalled(entries);
  CHECK(v.size() == entries.size());
  CHECK(v[0].action == StallAction::None);
  CHECK(v[1].action == StallAction::Stop && v[1].quiet == 65000);
  CHECK(v[2].action == StallAction::None && v[2].quiet == 0);
  CHECK(v[3].action == StallAction::Restart);
  CHECK(v[4].action == StallAction::None);
  CHECK(v[5].action == StallAction::Stop && v[5].quiet == 70000);
  CHECK(v[6].action == StallAction::None);
  CHECK(v[7].action == StallAction::Stop);
  CHECK(v[8].action == StallAction::None);
  CHECK(v[9].action == StallAction::Restart);
}

void testAnswers()
{
  CHECK(alternativeLocalName("2_Mod.7z") == "Mod.7z");
  CHECK(alternativeLocalName("Mod.7z") == "Mod.7z");
  CHECK(alternativeLocalName("12_3_Mod.7z") == "3_Mod.7z");
  CHECK(alternativeLocalName("_Mod.7z") == "_Mod.7z");

  const QVariantList files = {file("Other.7z", "O", "1", 1, 10, 100),
                              file("My Mod.7z", "M", "2.0", 2, 11, 200)};
  CHECK(findRemoteFile(files, "", "nothing", "nothing") == -1);
  CHECK(findRemoteFile(files, "Other.7z", "x", "x") == 0);
  CHECK(findRemoteFile(files, "", "My Mod.7z", "") == 1);
  CHECK(findRemoteFile(files, "", "My_Mod.7z", "") == 1);          // spaces as "_"
  CHECK(findRemoteFile(files, "", "x", "My Mod.7z") == 1);
  CHECK(findRemoteFile(files, "", "x", "My_Mod.7z") == 1);
  CHECK(findRemoteFile(files, "My_Mod.7z", "x", "x") == 1);
  CHECK(findRemoteFile({}, "a", "b", "c") == -1);

  MOBase::ModRepositoryFileInfo info("g", 1, 2);
  info.newestVersion.parse("9.9");
  applyMatchedFile(info, files[1].toMap());
  CHECK(info.name == "M" && info.version.canonicalString() == "2.0.0.0" && info.fileCategory == 2 &&
        info.fileID == 11 && info.fileName == "My Mod.7z" &&
        info.fileTime == QDateTime::fromSecsSinceEpoch(200) &&
        info.description == BBCode::convertToHTML("d"));
  // no valid version: the newest one
  QVariantMap noVersion = file("a", "A", "", 1, 5, 1);
  applyMatchedFile(info, noVersion);
  CHECK(info.version.canonicalString() == "9.9.0.0");

  MOBase::ModRepositoryFileInfo chosen("g", 1, 2);
  applyChosenFile(chosen, file("c", "C", "3.1", 4, 77, 5));
  CHECK(chosen.name == "C" && chosen.version.canonicalString() == "3.1.0.0" &&
        chosen.fileCategory == 4 && chosen.fileID == 77 && chosen.fileName.isEmpty());

  // the files to choose from: the newest first, no removed or archived ones
  const QVariantList many = {file("old", "", "", 1, 1, 100), file("gone", "", "", 6, 2, 900),
                             file("new", "", "", 3, 3, 500), file("arch", "", "", 7, 4, 800),
                             file("mid", "", "", 1, 5, 300)};
  const auto choices = choosableFiles(many);
  CHECK(choices.size() == 3 && choices[0].fileName == "new" && choices[1].fileName == "mid" &&
        choices[2].fileName == "old");
  CHECK(choices[0].data.toMap()["file_id"] == 3);
  CHECK(choosableFiles({}).empty());

  MOBase::ModRepositoryFileInfo desc("g", 1, 2);
  applyDescription(desc, {{"category_id", 12}, {"name", "  <b>Nice</b> Mod  "}},
                   [](const QString& html) {
                     QString plain = html;
                     plain.remove(QRegularExpression("<[^>]*>"));
                     return plain;
                   });
  CHECK(desc.categoryID == 12 && desc.modName == "Nice Mod");

  MOBase::ModRepositoryFileInfo res("g", 1, 2);
  res.newestVersion.parse("5.0");
  applyFileInfoResult(res, file("f.7z", "F", "1.5", 3, 9, 1234, "[b]x[/b]"));
  CHECK(res.name == "F" && res.version.canonicalString() == "1.5.0.0" && res.fileName == "f.7z" &&
        res.fileCategory == 3 && res.fileTime == QDateTime::fromSecsSinceEpoch(1234) &&
        res.description == BBCode::convertToHTML("[b]x[/b]") && res.repository == "Nexus");
  applyFileInfoResult(res, file("f.7z", "F", "", 3, 9, 1234));
  CHECK(res.version.canonicalString() == "5.0.0.0");
}

QVariant md5(const QString& fileName, int category, int fileID = 1)
{
  return QVariantMap{{"file_details", QVariantMap{{"file_name", fileName},
                                                  {"category_id", category},
                                                  {"file_id", fileID},
                                                  {"name", "N" + QString::number(fileID)},
                                                  {"version", "1.0"},
                                                  {"mod_version", "7.0"},
                                                  {"description", "[i]d[/i]"}}},
                     {"mod", QVariantMap{{"mod_id", 33}, {"name", "ModN"}, {"category_id", 4}}}};
}

void testMd5()
{
  // one result: it; none: none
  CHECK(chooseMd5Result({md5("x.7z", 6)}, "other.7z") == 0);
  CHECK(chooseMd5Result({}, "a.7z") == -1);
  // several: the one with the file's name (ignoring case), if only one
  CHECK(chooseMd5Result({md5("a.7z", 1), md5("B.7Z", 1), md5("c.7z", 1)}, "b.7z") == 1);
  // two of that name: the only active one
  CHECK(chooseMd5Result({md5("b.7z", 6), md5("b.7z", 1)}, "b.7z") == 1);
  CHECK(chooseMd5Result({md5("b.7z", 1), md5("b.7z", 7), md5("b.7z", 1)}, "b.7z") == -1);
  // none of that name: the only active one
  CHECK(chooseMd5Result({md5("x", 6), md5("y", 1), md5("z", 7)}, "b.7z") == 1);
  // several active ones, no name: none
  CHECK(chooseMd5Result({md5("x", 1), md5("y", 3)}, "b.7z") == -1);
  // none active: none
  CHECK(chooseMd5Result({md5("x", 6), md5("y", 7)}, "b.7z") == -1);

  MOBase::ModRepositoryFileInfo info("g", 0, 0);
  auto applied = applyMd5Result(info, md5("remote.7z", 3, 21).toMap(), "SkyrimSE");
  CHECK(!applied.descriptionMissing && applied.remoteFileName.isEmpty());
  CHECK(info.name == "N21" && info.fileID == 21 && info.version.canonicalString() == "1.0.0.0" &&
        info.fileCategory == 3 && info.modID == 33 && info.modName == "ModN" &&
        info.categoryID == 4 && info.gameName == "SkyrimSE" &&
        info.description == BBCode::convertToHTML("[i]d[/i]"));
  // no description: asked for again, by the remote name; no version: the mod's
  QVariantMap bare = md5("remote.7z", 3, 22).toMap();
  QVariantMap details = bare["file_details"].toMap();
  details.remove("description");
  details["version"] = "";
  bare["file_details"] = details;
  applied = applyMd5Result(info, bare, "Fallout4");
  CHECK(applied.descriptionMissing && applied.remoteFileName == "remote.7z");
  CHECK(info.version.canonicalString() == "7.0.0.0" && info.gameName == "Fallout4");
}

void testServersAndLinks()
{
  QVariantList servers = {QVariantMap{{"short_name", "none"}, {"URI", "https://n/x"}},
                          QVariantMap{{"short_name", "B"}, {"URI", "https://b/x"}},
                          QVariantMap{{"short_name", "A"}, {"URI", "https://a/x"}}};
  const ServerList::container preferred = {ServerInfo("A", false, QDate(), 3, {}),
                                           ServerInfo("B", true, QDate(), 1, {})};
  sortServers(servers, preferred);
  CHECK(servers[0].toMap()["short_name"] == "A" && servers[1].toMap()["short_name"] == "B" &&
        servers[2].toMap()["short_name"] == "none");
  QVariantList none;
  sortServers(none, preferred);
  CHECK(none.isEmpty());

  QVariantList mixed = {QVariantMap{{"URI", "https://a/x"}}, QVariantMap{{"URI", "http://b/x"}},
                        QVariantMap{{"URI", "file://srv/x"}}, QVariantMap{{"URI", "HTTPS://c/x"}},
                        QVariantMap{{"URI", "x.7z"}}, QVariantMap{{"URI", "https:///x"}},
                        QVariantMap{}};
  CHECK(httpsLinks(mixed) == QStringList({"https://a/x", "HTTPS://c/x"}));
  CHECK(httpsLinks({}).isEmpty());

  const std::vector<ResumableDownload> downloads = {
      {1, 2, "SkyrimSE", S::STATE_PAUSED},        {1, 2, "SkyrimSE", S::STATE_READY},
      {1, 2, "SkyrimSE", S::STATE_CANCELING},     {1, 2, "SkyrimSE", S::STATE_CANCELED},
      {9, 2, "SkyrimSE", S::STATE_PAUSED},        {1, 9, "SkyrimSE", S::STATE_PAUSED},
      {1, 2, "Fallout4", S::STATE_PAUSED},        {1, 2, "skyrimspecialedition", S::STATE_ERROR}};
  CHECK(findResumable(downloads, 1, 2, "skyrimse", "x") == 0);
  CHECK(findResumable(downloads, 1, 2, "x", "SKYRIMSE") == 0);
  CHECK(findResumable(downloads, 1, 2, "fallout4", "x") == 6);
  CHECK(findResumable(downloads, 1, 2, "x", "skyrimspecialedition") == 7);
  CHECK(findResumable(downloads, 1, 2, "oblivion", "morrowind") == -1);
  CHECK(findResumable(downloads, 5, 5, "skyrimse", "skyrimse") == -1);
  CHECK(findResumable({}, 1, 2, "a", "b") == -1);

  CHECK(requestFailureReport(true, 403) == FailureReport::Refused);
  CHECK(requestFailureReport(true, 410) == FailureReport::Refused);
  CHECK(requestFailureReport(false, 403) == FailureReport::Failed);
  CHECK(requestFailureReport(true, QNetworkReply::ContentOperationNotPermittedError) ==
        FailureReport::AsGiven);
  CHECK(requestFailureReport(false, QNetworkReply::ContentOperationNotPermittedError) ==
        FailureReport::Failed);
  CHECK(requestFailureReport(true, 500) == FailureReport::Failed);

  CHECK(requestFailedAction(S::STATE_FETCHINGMODINFO_MD5, 2, 1, 1) == RequestFailed::NextGame);
  CHECK(requestFailedAction(S::STATE_FETCHINGMODINFO_MD5, 3, 1, 2) == RequestFailed::NextGame);
  CHECK(requestFailedAction(S::STATE_FETCHINGMODINFO_MD5, 1, 1, 1) == RequestFailed::QueryByName);
  CHECK(requestFailedAction(S::STATE_FETCHINGMODINFO_MD5, 0, 1, 2) == RequestFailed::QueryByName);
  CHECK(requestFailedAction(S::STATE_STARTED, 0, 5, 5) == RequestFailed::Remove);
  CHECK(requestFailedAction(S::STATE_DOWNLOADING, 0, 5, 5) == RequestFailed::Remove);
  CHECK(requestFailedAction(S::STATE_FETCHINGMODINFO, 0, 5, 5) == RequestFailed::Ready);
  CHECK(requestFailedAction(S::STATE_FETCHINGFILEINFO, 0, 5, 5) == RequestFailed::Ready);
  CHECK(requestFailedAction(S::STATE_DOWNLOADING, 0, 5, 6) == RequestFailed::None);
}

void testReplyTexts()
{
  auto f = describeFailure(false, false, false, 200, "Connection closed", 2);
  CHECK(f.logged == "Connection closed (2)" && f.text == f.logged && f.lastError == f.logged);
  // Qt's "no error": in words, short or empty
  f = describeFailure(true, true, false, 200, "Unknown error", 0);
  CHECK(f.logged == "the connection ended before the whole file came" && f.text == f.logged &&
        f.lastError == f.logged);
  f = describeFailure(true, false, false, 200, "Unknown error", 0);
  CHECK(f.logged == "the server sent no data" && f.lastError == "the server sent no data");
  // stalled: the log has Qt's text, the message and the tool tip the stall's
  f = describeFailure(false, false, true, 200, "Operation canceled", 5);
  CHECK(f.logged == "Operation canceled (5)" && f.text == "the server stopped sending data" &&
        f.lastError == "the server stopped sending data");
  // a refused range
  f = describeFailure(true, false, false, 416, "x", 0);
  CHECK(f.logged == "the server sent no data" && f.text == "the server sent no data" &&
        f.lastError == "the server refused to continue the download");
  // a stall wins over the status
  f = describeFailure(true, false, true, 416, "x", 0);
  CHECK(f.lastError == "the server stopped sending data");

  CHECK(isNexusHost("cf-files.nexusmods.com") && isNexusHost("NEXUSMODS.COM") &&
        isNexusHost("a.nexus-cdn.com"));
  CHECK(!isNexusHost("example.com") && !isNexusHost("nexusmods.com.evil.org") && !isNexusHost(""));
  CHECK(linkRefusedText(true).startsWith("Nexus refused the download link"));
  CHECK(linkRefusedText(false).startsWith("The server refused the download link"));

  const QVariantList map = {QVariantMap{{"URI", "https://a/x"}, {"short_name", "A"}},
                            QVariantMap{{"URI", "https://b/x"}, {"short_name", "B"}}};
  auto speed = serverSpeed(map, "https://b/x", 10, 5000, 1000);
  CHECK(speed && speed->shortName == "B" && speed->bytesPerSecond == 400);
  CHECK(!serverSpeed(map, "https://b/x", 5, 5000, 1000).has_value());   // too short to tell
  CHECK(!serverSpeed(map, "https://c/x", 100, 5000, 1000).has_value());
  CHECK(!serverSpeed({}, "https://a/x", 100, 5000, 1000).has_value());
}

void testFinish()
{
  // nothing went wrong
  auto f = finishFlags(S::STATE_DOWNLOADING, false, false, false);
  CHECK(!f.canceling && !f.pauseFirst && !f.tellWriteFailed && !f.tellLinkRefused &&
        !f.tellWebPage);
  // a failed write: paused first, and told (writeData() told it already when pausing)
  f = finishFlags(S::STATE_DOWNLOADING, true, false, false);
  CHECK(f.pauseFirst && f.tellWriteFailed && !f.tellLinkRefused && !f.tellWebPage);
  f = finishFlags(S::STATE_PAUSING, true, false, false);
  CHECK(f.pauseFirst && !f.tellWriteFailed);
  // a refused link is told; a web page too, unless the link was refused
  f = finishFlags(S::STATE_DOWNLOADING, false, true, true);
  CHECK(f.pauseFirst && f.tellLinkRefused && !f.tellWebPage);
  f = finishFlags(S::STATE_DOWNLOADING, false, false, true);
  CHECK(f.pauseFirst && !f.tellLinkRefused && f.tellWebPage);
  // canceled ones: nothing, whatever happened
  for (State canceled : {S::STATE_CANCELING, S::STATE_CANCELED}) {
    f = finishFlags(canceled, true, true, true);
    CHECK(f.canceling && !f.pauseFirst && !f.tellWriteFailed && !f.tellLinkRefused &&
          !f.tellWebPage);
  }

  CHECK(endCanFail(S::STATE_DOWNLOADING, false));
  CHECK(endCanFail(S::STATE_ERROR, false));
  CHECK(!endCanFail(S::STATE_DOWNLOADING, true));
  CHECK(!endCanFail(S::STATE_PAUSING, false));
  CHECK(!endCanFail(S::STATE_PAUSED, false));

  CHECK(finishPath(S::STATE_CANCELED) == FinishPath::Cancel);
  CHECK(finishPath(S::STATE_PAUSED) == FinishPath::Pause);
  CHECK(finishPath(S::STATE_ERROR) == FinishPath::Pause);
  CHECK(finishPath(S::STATE_PAUSING) == FinishPath::Pause);
  CHECK(finishPath(S::STATE_DOWNLOADING) == FinishPath::Complete);
  CHECK(finishPath(S::STATE_CANCELING) == FinishPath::Complete);

  CHECK(outOfRetries(true, 0) && !outOfRetries(true, 1) && !outOfRetries(false, 0));
  CHECK(willRetry(true, 2) && !willRetry(true, 0) && !willRetry(false, 2));
}

void testRename()
{
  CHECK(renameTarget("C:/dl/a.7z", S::STATE_DOWNLOADING) == "C:/dl/a.7z.unfinished");
  CHECK(renameTarget("a.7z", S::STATE_PAUSING) == "a.7z.unfinished");
  CHECK(renameTarget("a.7z", S::STATE_STARTED) == "a.7z.unfinished");
  CHECK(renameTarget("a.7z", S::STATE_FETCHINGMODINFO) == "a.7z");
  CHECK(renameTarget("a.7z", S::STATE_READY) == "a.7z");

  const QString dl = g_dir + "/rename";
  write(dl + "/x.7z.unfinished.meta", "[General]\nname=1\n");
  // the meta follows the file
  CHECK(renameMetaFile(dl + "/x.7z.unfinished.meta", dl + "/x.7z"));
  CHECK(QFile::exists(dl + "/x.7z.meta") && !QFile::exists(dl + "/x.7z.unfinished.meta"));
  // no old path, a missing meta, the same name in another case: nothing
  CHECK(!renameMetaFile("", dl + "/y.7z"));
  CHECK(!renameMetaFile(dl + "/none.meta", dl + "/y.7z"));
  CHECK(!renameMetaFile(dl + "/X.7Z.META", dl + "/x.7z"));
  CHECK(QFile::exists(dl + "/x.7z.meta"));
  // a target that is there already: the rename fails
  write(dl + "/z.7z.meta");
  write(dl + "/w.7z.meta");
  CHECK(!renameMetaFile(dl + "/w.7z.meta", dl + "/z.7z"));
}

void testFinding()
{
  const QString dl = g_dir + "/finddl";
  QDir().mkpath(dl);
  const QString other = g_dir + "/elsewhere";
  const std::vector<ArchiveEntry> entries = {
      {dl + "/a.7z", "a.7z", false},
      {dl + "/b.7z.unfinished", "b.7z", false},
      {other + "/ro/c.7z", "c.7z", true},
      {other + "/d.7z", "d.7z", false}};

  CHECK(indexByName(entries, "b.7z") == 1 && indexByName(entries, "B.7z") == -1 &&
        indexByName(entries, "zz") == -1 && indexByName({}, "a") == -1);

  CHECK(indexByArchive(entries, "") == -1);
  CHECK(indexByArchive(entries, QDir::toNativeSeparators(dl + "/A.7Z")) == 0);
  CHECK(indexByArchive(entries, dl + "/b.7z") == -1);
  CHECK(indexByArchive(entries, dl + "/b.7z.unfinished") == 1);
  CHECK(indexByArchive({}, "x") == -1);

  // a bare name: by name
  CHECK(indexByArchivePath(entries, dl, "a.7z") == 0);
  CHECK(indexByArchivePath(entries, dl, "nothing.7z") == -1);
  // a full path inside the downloads folder: by path, then by name (an archive whose
  // file is called otherwise, as a paused one is)
  CHECK(indexByArchivePath(entries, dl, dl + "/a.7z") == 0);
  CHECK(indexByArchivePath(entries, dl, QDir::toNativeSeparators(dl + "/A.7Z")) == 0);
  CHECK(indexByArchivePath(entries, dl, dl + "/b.7z") == 1);
  CHECK(indexByArchivePath(entries, dl, dl + "/nothing.7z") == -1);
  // outside the folder: only a read-only source's archive, by its full path
  CHECK(indexByArchivePath(entries, dl, other + "/ro/c.7z") == 2);
  CHECK(indexByArchivePath(entries, dl, other + "/ro/C.7Z") == 2);
  CHECK(indexByArchivePath(entries, dl, other + "/d.7z") == -1);
  CHECK(indexByArchivePath(entries, dl, other + "/ro/zzz.7z") == -1);
  CHECK(indexByArchivePath({}, dl, dl + "/a.7z") == -1);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  g_dir = kit::scratch("downloadlogic");

  testMeta();
  testRows();
  testStates();
  testFolder();
  testRequests();
  testProgress();
  testStalls();
  testAnswers();
  testMd5();
  testServersAndLinks();
  testReplyTexts();
  testFinish();
  testRename();
  testFinding();
  return kit::finish("downloadlogic_test");
}
