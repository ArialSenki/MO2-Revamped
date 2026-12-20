// MO2 Revamped: tests for nexusinterface.cpp, nxmaccessmanager.cpp, nexusoauth.cpp and the
// stand-in addresses of nexusoauthcore.cpp (not shipped): the requests NexusInterface sends
// (the URL, headers and body of each kind, the answers and the errors, the rate limits and the
// queue), the API key and sign-in checks of NXMAccessManager, the browser sign-in of NexusOAuth
// (PKCE, the loopback redirect, the token requests, the refresh and the sign-out) and the SSO
// sign-in. Nexus' servers are replaced by a server on 127.0.0.1 (NexusOAuthCore::setTestServer,
// nexustest_net.h), the browser by a function that visits the loopback address, the SSO service by
// a WebSocket server; nothing goes to the real network. The Windows credentials use a prefix of
// this test's own and are removed at the end. Dialogs run on the private desktop.
// Build and run: coverage.ps1 -Only organizer -OnlyTests nexus_test
#include "apiuseraccount.h"
#include "instancemanager.h"
#include "nexustest_net.h"
#include "nexustest_receiver.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingsutilities.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"
#include "../shell_seam.h"

#include <utility.h>

#include <QApplication>
#include <QCommandLinkButton>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QUrlQuery>

#include <optional>

// the tests reach into the objects they test (their timers, queues and state)
#define private public
#include "nexusinterface.h"
#include "nexusoauth.h"
#include "nexusoauthcore.h"
#include "nxmaccessmanager.h"
#include "persistentcookiejar.h"
#include "selectiondialog.h"
#include "ui_selectiondialog.h"
#undef private
#include "pluginhost.h"
#include "plugincontainer.h"

using namespace MOBase;
using namespace nxtest;
namespace core = NexusOAuthCore;

void setExceptionHandlers() {}

// ---- what settings.cpp and nexusinterface.cpp ask of the rest of the program

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

QString SelfUpdater::revampedVersionString()
{
  return QStringLiteral("1.2.3-test");
}

namespace
{
QString g_root;
Server* g_server      = nullptr;
Settings* g_settings  = nullptr;
QString g_openedUrl;
bool g_shellWorks = true;
int g_shellCalls  = 0;

BOOL WINAPI fakeShellExecute(SHELLEXECUTEINFOW* info)
{
  ++g_shellCalls;
  g_openedUrl = QString::fromWCharArray(info->lpFile);
  if (!g_shellWorks) {
    ::SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
  }
  info->hProcess = nullptr;
  return TRUE;
}

// ---- games

class Game : public uitest::FakeGame
{
public:
  QString m_short, m_nexus;
  QStringList m_valid;
  Game(QString name, QString shortName, QString nexus, QStringList valid = {})
      : FakeGame(std::move(name)), m_short(std::move(shortName)), m_nexus(std::move(nexus)),
        m_valid(std::move(valid))
  {}
  QString gameShortName() const override { return m_short; }
  QString gameNexusName() const override { return m_nexus; }
  QStringList validShortNames() const override { return m_valid; }
};

Game g_skyrimse("Skyrim Special Edition", "SkyrimSE", "skyrimspecialedition", {"Skyrim", "Nope"});
Game g_skyrim("Skyrim", "Skyrim", "skyrim");
Game g_fo4("Fallout 4", "Fallout4", "fallout4");
std::vector<IPluginGame*> g_games{&g_skyrimse, &g_skyrim, &g_fo4};

// ---- helpers

void reset()
{
  for (auto& s : g_server->held) {
    if (s) {
      s->abort();
    }
  }
  g_server->held.clear();
  g_server->routes.clear();
  g_server->seen.clear();
  pump(5);
  kit::logLines().clear();
}

Headers rl(int day = 2400, int hour = 95)
{
  return {{"X-RL-Daily-Limit", "2500"},
          {"X-RL-Daily-Remaining", QByteArray::number(day)},
          {"X-RL-Hourly-Limit", "100"},
          {"X-RL-Hourly-Remaining", QByteArray::number(hour)}};
}

Server::Handler answer(int status, QByteArray body, Headers headers = {})
{
  return [=](QTcpSocket* s, const Req&) {
    Server::json(s, status, body, headers);
  };
}

Server::Handler ok(QByteArray body)
{
  return answer(200, body, rl());
}

// the request is received and never answered
Server::Handler silent()
{
  return [](QTcpSocket* s, const Req&) {
    g_server->held.push_back(s);
  };
}

// the connection is closed with no answer
Server::Handler cut()
{
  return [](QTcpSocket* s, const Req&) {
    s->abort();
  };
}

void route(const QByteArray& method, const QByteArray& path, Server::Handler h)
{
  g_server->routes[method + " " + path] = std::move(h);
}

APIUserAccount account(bool premium = false, int day = 2500, int hour = 100)
{
  APILimits limits;
  limits.maxDailyRequests        = 2500;
  limits.remainingDailyRequests  = day;
  limits.maxHourlyRequests       = 100;
  limits.remainingHourlyRequests = hour;
  return APIUserAccount()
      .apiKey("key123")
      .id("42")
      .name("tester")
      .type(premium ? APIUserAccountTypes::Premium : APIUserAccountTypes::Regular)
      .limits(limits);
}

std::unique_ptr<NexusInterface> makeNexus(bool login = true, bool premium = false)
{
  auto n = std::make_unique<NexusInterface>(g_settings);
  n->setGamePluginSource([] {
    return g_games;
  });
  if (login) {
    n->getAccessManager()->setLinkedAccount(account(premium));
  }
  return n;
}

const NexusEvent* waitEvent(NexusReceiver& rx, int id, int ms = 20000)
{
  waitFor(
      [&] {
        return rx.forID(id) != nullptr;
      },
      ms);
  return rx.forID(id);
}

bool header(const Req* r, const char* name, const QByteArray& value)
{
  return r && r->header(name) == value;
}

// the queue goes on at once instead of waiting for the time a 429 or the used-up requests gave
void hurry(NexusInterface& n)
{
  if (n.m_PausedUntil.isValid() && n.m_ResumeTimer && n.m_ResumeTimer->isActive() &&
      n.m_ResumeTimer->remainingTime() > 150) {
    n.m_PausedUntil = QDateTime::currentDateTimeUtc().addMSecs(20);
    n.m_ResumeTimer->start(60);
  }
}

bool waitHurrying(NexusInterface& n, const std::function<bool()>& done, int ms = 20000)
{
  return waitFor(
      [&] {
        hurry(n);
        return done();
      },
      ms);
}

// ---- static helpers

void staticHelpers()
{
  // the refusals Nexus gives as codes
  CHECK(NexusInterface::knownProblem("IS_OWN_MOD").contains("own mod"));
  CHECK(NexusInterface::knownProblem("IS_OWN_CONTENT") == NexusInterface::knownProblem("IS_OWN_MOD"));
  CHECK(NexusInterface::knownProblem("NOT_DOWNLOADED_MOD").contains("downloaded"));
  CHECK(NexusInterface::knownProblem("TOO_SOON_AFTER_DOWNLOAD").contains("15 minutes"));
  CHECK(NexusInterface::knownProblem("ALREADY_ENDORSED").contains("already endorsed"));
  CHECK(NexusInterface::knownProblem("ALREADY_ABSTAINED").contains("chose not"));
  CHECK(NexusInterface::knownProblem("UNAUTHORIZED").contains("Sign in"));
  CHECK(NexusInterface::knownProblem("whatever").isEmpty());
  CHECK(NexusInterface::knownProblem("").isEmpty());
  for (const char* code : {"IS_OWN_MOD", "NOT_DOWNLOADED_MOD", "TOO_SOON_AFTER_DOWNLOAD",
                           "ALREADY_ENDORSED", "ALREADY_ABSTAINED", "UNAUTHORIZED"}) {
    CHECK(NexusInterface::problemCode(NexusInterface::knownProblem(code)) == code);
  }
  CHECK(NexusInterface::problemCode(NexusInterface::knownProblem("IS_OWN_CONTENT")) == "IS_OWN_MOD");
  CHECK(NexusInterface::problemCode("").isEmpty());
  CHECK(NexusInterface::problemCode("some other text").isEmpty());

  // the limits
  const APILimits d = NexusInterface::defaultAPILimits();
  CHECK(d.maxDailyRequests == 2500 && d.remainingDailyRequests == 2500);
  CHECK(d.maxHourlyRequests == 100 && d.remainingHourlyRequests == 100);
  const QList<QNetworkReply::RawHeaderPair> headers{{"X-RL-Daily-Limit", "2000"},
                                                    {"x-rl-daily-remaining", "1500"},
                                                    {"X-RL-HOURLY-LIMIT", "90"},
                                                    {"X-RL-Hourly-Remaining", "80"},
                                                    {"X-Other", "1"}};
  const APILimits p = NexusInterface::parseLimits(headers);
  CHECK(p.maxDailyRequests == 2000 && p.remainingDailyRequests == 1500);
  CHECK(p.maxHourlyRequests == 90 && p.remainingHourlyRequests == 80);
  // a header that isn't there keeps the base's value
  APILimits base;
  base.maxDailyRequests = 7;
  const APILimits q = NexusInterface::parseLimits(
      QList<QNetworkReply::RawHeaderPair>{{"X-RL-Hourly-Remaining", "3"}}, base);
  CHECK(q.maxDailyRequests == 7 && q.remainingHourlyRequests == 3 && q.maxHourlyRequests == 0);
  CHECK(NexusInterface::parseLimits(QList<QNetworkReply::RawHeaderPair>{}).maxDailyRequests == 2500);

  // the reset times
  QDateTime hourly, daily;
  NexusInterface::readResetTimes({{"X-RL-Hourly-Reset", "2026-11-18T02:00:00+00:00"},
                                  {"X-RL-Daily-Reset", "2026-11-19 00:00:00 +0100"},
                                  {"X-Other", "2026-11-19"}},
                                 hourly, daily);
  CHECK(hourly == QDateTime(QDate(2026, 11, 18), QTime(2, 0), QTimeZone::UTC));
  CHECK(daily == QDateTime(QDate(2026, 11, 18), QTime(23, 0), QTimeZone::UTC));
  QDateTime none1, none2;
  NexusInterface::readResetTimes({{"X-RL-Hourly-Reset", "not a date"}}, none1, none2);
  CHECK(!none1.isValid() && !none2.isValid());

  // when the queue goes on after a 429
  const QDateTime now(QDate(2026, 11, 18), QTime(10, 0, 0), QTimeZone::UTC);
  CHECK(NexusInterface::resumeTimeAfter429({{"Retry-After", "30"}}, false, 1, now) == now.addSecs(30));
  CHECK(NexusInterface::resumeTimeAfter429({{"retry-after", "Wed, 18 Nov 2026 10:05:00 GMT"}}, false, 1, now) ==
        now.addSecs(300));
  // never past two hours
  CHECK(NexusInterface::resumeTimeAfter429({{"Retry-After", "86400"}}, false, 1, now) ==
        now.addSecs(2 * 3600));
  // used up: the hourly reset, else the daily one
  CHECK(NexusInterface::resumeTimeAfter429({{"X-RL-Hourly-Reset", "2026-11-18T10:20:00+00:00"},
                                            {"X-RL-Daily-Reset", "2026-11-19T00:00:00+00:00"}},
                                           true, 1, now) == now.addSecs(1200));
  CHECK(NexusInterface::resumeTimeAfter429({{"X-RL-Hourly-Reset", "2026-11-18T09:00:00+00:00"},
                                            {"X-RL-Daily-Reset", "2026-11-18T11:00:00+00:00"}},
                                           true, 1, now) == now.addSecs(3600));
  // nothing usable (not a number, not a date, a time that has passed): 15 s, 30 s, 1 min... up to 5
  CHECK(NexusInterface::resumeTimeAfter429({{"Retry-After", "soon"}}, false, 1, now) == now.addSecs(15));
  CHECK(NexusInterface::resumeTimeAfter429({}, false, 2, now) == now.addSecs(30));
  CHECK(NexusInterface::resumeTimeAfter429({{"Retry-After", "0"}}, false, 3, now) == now.addSecs(60));
  CHECK(NexusInterface::resumeTimeAfter429({}, false, 5, now) == now.addSecs(240));
  CHECK(NexusInterface::resumeTimeAfter429({}, false, 6, now) == now.addSecs(300));
  CHECK(NexusInterface::resumeTimeAfter429({}, false, 50, now) == now.addSecs(300));
  CHECK(NexusInterface::resumeTimeAfter429({}, true, 1, now) == now.addSecs(15));

  // when the queue goes on after the requests are used up
  const QDateTime t1(QDate(2026, 11, 18), QTime(10, 20, 0), QTimeZone::UTC);
  const QDateTime t2(QDate(2026, 11, 18), QTime(10, 3, 0), QTimeZone::UTC);
  CHECK(NexusInterface::resumeTimeWhenUsedUp(now.addSecs(600), now.addSecs(7200), now) ==
        now.addSecs(605));
  CHECK(NexusInterface::resumeTimeWhenUsedUp(now.addSecs(-5), now.addSecs(7200), now) ==
        now.addSecs(7205));
  CHECK(NexusInterface::resumeTimeWhenUsedUp({}, {}, t1) ==
        QDateTime(QDate(2026, 11, 18), QTime(11, 5), QTimeZone::UTC));
  CHECK(NexusInterface::resumeTimeWhenUsedUp({}, now.addSecs(-5), t2) ==
        QDateTime(QDate(2026, 11, 18), QTime(10, 5), QTimeZone::UTC));

  // the API's address
  CHECK(NexusInterface::apiBaseFor("", false) == "https://api.nexusmods.com");
  CHECK(NexusInterface::apiBaseFor("http://127.0.0.1:9", true) == "http://127.0.0.1:9");
  CHECK(kit::logHas("test address http://127.0.0.1:9"));
  CHECK(NexusInterface::apiBaseFor("http://127.0.0.1:9", false) == "https://api.nexusmods.com");
  CHECK(kit::logHas("only a dev build takes it"));
  CHECK(NexusInterface::apiBaseFor("http://evil.example", true) == "https://api.nexusmods.com");
  CHECK(kit::logHas("only an http address on 127.0.0.1 or localhost"));
  // with the test server set, that is where the API is
  CHECK(NexusInterface::apiBase() == g_server->base());
  CHECK(core::setTestServer(""));
  CHECK(NexusInterface::apiBase() == "https://api.nexusmods.com");
  CHECK(core::tokenUrl() == core::TokenUrl && core::revokeUrl() == core::RevokeUrl &&
        core::userInfoUrl() == core::UserInfoUrl);
  CHECK(!core::setTestServer("https://evil.example"));
  CHECK(core::testServer().isEmpty());
  CHECK(core::setTestServer(g_server->base() + "/"));
  CHECK(core::testServer() == g_server->base());
  CHECK(core::tokenUrl() == g_server->base() + "/oauth/token");
  CHECK(core::revokeUrl() == g_server->base() + "/oauth/revoke");
  CHECK(core::userInfoUrl() == g_server->base() + "/oauth/userinfo");

  // an API user
  CHECK(localizedUserAccountType(APIUserAccountTypes::Premium) == "Premium");
  CHECK(localizedUserAccountType(APIUserAccountTypes::Regular) == "Regular");
  CHECK(localizedUserAccountType(APIUserAccountTypes::None) == "None");
  CHECK(localizedUserAccountType(static_cast<APIUserAccountTypes>(9)) == "None");
}

// ---- file names

void fileNames()
{
  QString name, version;
  int id = 0, month = 0;
  CHECK(NexusInterface::parseCurrentNexusFileName("Some Mod 541 2.3.8.1 2026-10-30T02-01Z luvfLW3w9.zip", name,
                                                  id, version, &month));
  CHECK(name == "Some Mod" && id == 541 && version == "2.3.8.1" && month == 10);
  CHECK(NexusInterface::parseCurrentNexusFileName("Some Mod 541 2.3.8.1 2026-10-30T02-01Z luvfLW3w9.7z", name,
                                                  id, version));
  CHECK(!NexusInterface::parseCurrentNexusFileName("SkyUI-3863-5-2SE.7z", name, id, version));
  CHECK(!NexusInterface::parseCurrentNexusFileName("Some Mod 0 2.3 2026-10-30T02-01Z x.zip", name, id, version));

  // the current form
  NexusInterface::interpretNexusFileName("Some Mod 541 2.3.8.1 2026-10-30T02-01Z luvfLW3w9.zip", name, id,
                                         false);
  CHECK(name == "Some Mod" && id == 541);
  // the older form, with the id between dashes
  NexusInterface::interpretNexusFileName("SkyUI-3863-5-2SE.7z", name, id, false);
  CHECK(name == "SkyUI" && id == 3863);
  NexusInterface::interpretNexusFileName("Some Mod V1.2-1234-1-2-3.zip", name, id, false);
  CHECK(name == "Some Mod" && id == 1234);
  // a number inside a date isn't an id
  NexusInterface::interpretNexusFileName("Mod-2026-10-30-x.zip", name, id, false);
  CHECK(id == -1);
  // no id: the name from the file name's letters (the version at its end and the extension go)
  NexusInterface::interpretNexusFileName("red4ext-1.31.1.zip", name, id, false);
  CHECK(name == "red4ext" && id == -1);
  NexusInterface::interpretNexusFileName("cet_1_38_1.7z", name, id, false);
  CHECK(name == "cet" && id == -1);
  // nothing left but digits: the old guess (the letters it starts with)
  NexusInterface::interpretNexusFileName("a-1.zip", name, id, false);
  CHECK(!name.isEmpty());
  NexusInterface::interpretNexusFileName("name-.zip", name, id, false);
  CHECK(name == "name");
  NexusInterface::interpretNexusFileName("12345.zip", name, id, false);
  CHECK(name == "12345.zip");
  NexusInterface::interpretNexusFileName("", name, id, false);
  CHECK(name.isEmpty() && id == -1);
}
// ---- the requests

void basicRequests()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  QSignalSpy changed(nexus.get(), &NexusInterface::requestsChanged);
  const QByteArray mod = "/v1/games/skyrimspecialedition/mods/123";
  route("GET", mod, ok(R"({"mod_id":123,"name":"The Mod"})"));

  // a description: the URL, the headers and the answer
  const int id = nexus->requestDescription("SkyrimSE", 123, &rx, QVariant("ud"), "subm");
  const auto* e = waitEvent(rx, id);
  CHECK(e && e->kind == "description" && e->game == "skyrimspecialedition" && e->modID == 123);
  CHECK(e && e->user == "ud" && e->result.toMap()["name"] == "The Mod");
  const Req* r = g_server->last("GET", mod);
  CHECK(header(r, "apikey", "key123"));
  CHECK(header(r, "application-name", "MO2 Revamped"));
  CHECK(header(r, "application-version", "1.2.3-test"));
  CHECK(header(r, "protocol-version", "1.0.0"));
  CHECK(header(r, "content-type", "application/json"));
  CHECK(r && r->header("authorization").isEmpty());
  const QByteArray agent = r ? r->header("user-agent") : QByteArray();
  CHECK(agent.startsWith("MO2-Revamped/1.2.3-test (based on Mod Organizer 2.5"));
  CHECK(agent.contains("module: subm") && agent.contains("x64"));
  // the answer's counts are the user's now, and the change is announced
  CHECK(nexus->getAPIUserAccount().limits().remainingDailyRequests == 2400);
  CHECK(nexus->getAPIUserAccount().limits().remainingHourlyRequests == 95);
  CHECK(changed.count() >= 1);
  CHECK(nexus->getAPIStats().requestsQueued == 0);

  // no module: the user agent names none
  const int id2 = nexus->requestModInfo("SkyrimSE", 123, &rx, QVariant(), "");
  const auto* e2 = waitEvent(rx, id2);
  CHECK(e2 && e2->kind == "modinfo" && e2->modID == 123);
  CHECK(!g_server->last("GET", mod)->header("user-agent").contains("module:"));

  // the requests with a game given (the receiver is told, even when the game isn't the first)
  const int id3 = nexus->requestDescription("x", 123, &rx, QVariant(), "s", &g_skyrimse);
  CHECK(waitEvent(rx, id3));
  const int id4 = nexus->requestModInfo("x", 123, &rx, QVariant(), "s", &g_skyrimse);
  CHECK(waitEvent(rx, id4));

  // the files of a mod, and for an update check
  route("GET", mod + "/files", ok(R"({"files":[{"file_id":1}]})"));
  const int f1 = nexus->requestFiles("SkyrimSE", 123, &rx, QVariant("f"), "s");
  const auto* ef = waitEvent(rx, f1);
  CHECK(ef && ef->kind == "files" && ef->result.toMap()["files"].toList().size() == 1);
  const int f2 = nexus->requestFiles("x", 123, &rx, QVariant("f"), "s", &g_skyrimse);
  CHECK(waitEvent(rx, f2));
  const int u1 = nexus->requestUpdates(123, &rx, QVariant("u"), "SkyrimSE", "s");
  const auto* eu = waitEvent(rx, u1);
  CHECK(eu && eu->kind == "updates" && eu->modID == 123 && eu->user == "u");

  // the file's info
  route("GET", mod + "/files/456", ok(R"({"file_id":456,"name":"F"})"));
  const int fi = nexus->requestFileInfo("SkyrimSE", 123, 456, &rx, QVariant("i"), "s");
  const auto* efi = waitEvent(rx, fi);
  CHECK(efi && efi->kind == "fileinfo" && efi->fileID == 456 && efi->result.toMap()["name"] == "F");
  // an empty game name is the managed game
  const int fi2 = nexus->requestFileInfo("", 123, 456, &rx, QVariant("i"), "s");
  CHECK(waitEvent(rx, fi2) && waitEvent(rx, fi2)->kind == "fileinfo");

  // the checks for updates, by period
  const QByteArray updated = "/v1/games/skyrimspecialedition/mods/updated";
  route("GET", updated, ok(R"([{"mod_id":1}])"));
  const std::pair<NexusInterface::UpdatePeriod, QByteArray> periods[] = {
      {NexusInterface::DAY, "period=1d"},
      {NexusInterface::WEEK, "period=1w"},
      {NexusInterface::MONTH, "period=1m"},
      {NexusInterface::NONE, "period="}};
  for (const auto& [period, query] : periods) {
    const int p = nexus->requestUpdateInfo("SkyrimSE", period, &rx, QVariant("p"), "s");
    const auto* ep = waitEvent(rx, p);
    CHECK(ep && ep->kind == "updateinfo" && ep->game == "skyrimspecialedition");
    CHECK(g_server->last("GET", updated)->query() == query);
  }
  const int p2 = nexus->requestUpdateInfo("x", NexusInterface::DAY, &rx, QVariant(), "s", &g_skyrimse);
  CHECK(waitEvent(rx, p2));

  // the game's own page of the API
  route("GET", "/v1/games/skyrimspecialedition", ok(R"({"id":1704,"name":"Skyrim SE"})"));
  const int g1 = nexus->requestGameInfo("SkyrimSE", &rx, QVariant("g"), "s");
  const auto* eg = waitEvent(rx, g1);
  CHECK(eg && eg->kind == "gameinfo" && eg->result.toMap()["id"] == 1704);
  const int g2 = nexus->requestGameInfo("x", &rx, QVariant("g"), "s", &g_skyrimse);
  CHECK(waitEvent(rx, g2));

  // the endorsements and the tracked mods
  route("GET", "/v1/user/endorsements", ok(R"([{"mod_id":1,"status":"Endorsed"}])"));
  const int en = nexus->requestEndorsementInfo(&rx, QVariant("e"), "s");
  const auto* een = waitEvent(rx, en);
  CHECK(een && een->kind == "endorsements" && een->result.toList().size() == 1);
  route("GET", "/v1/user/tracked_mods", ok(R"([{"mod_id":1,"domain_name":"skyrim"}])"));
  const int tr = nexus->requestTrackingInfo(&rx, QVariant("t"), "s");
  const auto* etr = waitEvent(rx, tr);
  CHECK(etr && etr->kind == "trackedmods" && etr->result.toList().size() == 1);

  // the hash lookup
  QByteArray hash = QByteArray::fromHex("0123456789abcdef0123456789abcdef");
  const QByteArray md5 = "/v1/games/skyrimspecialedition/mods/md5_search/0123456789abcdef0123456789abcdef";
  route("GET", md5, ok(R"([{"mod":{"mod_id":5}}])"));
  const int m1 = nexus->requestInfoFromMd5("SkyrimSE", hash, &rx, QVariant("m"), "s");
  const auto* em = waitEvent(rx, m1);
  CHECK(em && em->kind == "md5" && em->result.toList().size() == 1);
  const int m2 = nexus->requestInfoFromMd5("x", hash, &rx, QVariant("m"), "s", &g_skyrimse);
  CHECK(waitEvent(rx, m2) && waitEvent(rx, m2)->kind == "md5");
  // Nexus doesn't know the file: the caller is told with the code, quietly
  route("GET", md5, answer(404, R"({"message":"No Mod Found"})", rl()));
  kit::logLines().clear();
  const int m3 = nexus->requestInfoFromMd5("SkyrimSE", hash, &rx, QVariant("m"), "s");
  const auto* em3 = waitEvent(rx, m3);
  CHECK(em3 && em3->kind == "failed" && em3->errorCode == 404);
  CHECK(!kit::logHas("error:"));
  // another error of the same request is told too
  route("GET", md5, answer(500, R"({"error":"down"})"));
  const int m4 = nexus->requestInfoFromMd5("SkyrimSE", hash, &rx, QVariant("m"), "s");
  const auto* em4 = waitEvent(rx, m4);
  CHECK(em4 && em4->kind == "failed" && em4->errorCode == 500 && em4->message == "down");
}

void postRequests()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  const QByteArray base = "/v1/games/skyrimspecialedition/mods/123";

  // endorse and abstain
  route("POST", base + "/endorse", ok(R"({"status":"Endorsed"})"));
  route("POST", base + "/abstain", ok(R"({"status":"Abstained"})"));
  const int e1 = nexus->requestToggleEndorsement("SkyrimSE", 123, "1.4", true, &rx, QVariant("x"), "s");
  const auto* ee1 = waitEvent(rx, e1);
  CHECK(ee1 && ee1->kind == "endorsed" && ee1->result.toMap()["status"] == "Endorsed");
  CHECK(QJsonDocument::fromJson(g_server->last("POST", base + "/endorse")->body).object() == QJsonObject{{"Version", "1.4"}});
  CHECK(header(g_server->last("POST", base + "/endorse"), "content-type", "application/json"));
  const int e2 = nexus->requestToggleEndorsement("SkyrimSE", 123, "1.4", false, &rx, QVariant("x"), "s");
  CHECK(waitEvent(rx, e2));
  CHECK(g_server->hits("POST", base + "/abstain") == 1);
  const int e3 = nexus->requestToggleEndorsement("x", 123, "1.5", true, &rx, QVariant("x"), "s", &g_skyrimse);
  CHECK(waitEvent(rx, e3));

  // the Modding Tools page ("site") has no game plugin: its name goes as it is
  route("POST", "/v1/games/site/mods/2612/endorse", ok(R"({"status":"Endorsed"})"));
  const int s1 = nexus->requestToggleEndorsement("SITE", 2612, "1.1.0", true, &rx, QVariant("x"), "s");
  const auto* es1 = waitEvent(rx, s1);
  CHECK(es1 && es1->kind == "endorsed" && es1->game == "site" && es1->modID == 2612);
  CHECK(QJsonDocument::fromJson(g_server->last("POST", "/v1/games/site/mods/2612/endorse")->body).object() ==
        QJsonObject{{"Version", "1.1.0"}});
  const int s2 = nexus->requestToggleEndorsement("site", 2612, "1.1.0", true, &rx, QVariant("x"), "s", nullptr);
  CHECK(waitEvent(rx, s2) && waitEvent(rx, s2)->kind == "endorsed");

  // a refusal by code in the message
  route("POST", base + "/endorse", answer(403, R"({"message":"NOT_DOWNLOADED_MOD"})", rl()));
  const int e4 = nexus->requestToggleEndorsement("SkyrimSE", 123, "1.4", true, &rx, QVariant("x"), "s");
  const auto* ee4 = waitEvent(rx, e4);
  CHECK(ee4 && ee4->kind == "failed" && ee4->errorCode == 403);
  CHECK(ee4 && NexusInterface::problemCode(ee4->message) == "NOT_DOWNLOADED_MOD");

  // tracking and un-tracking, and what Nexus says about it
  const QByteArray tracked = "/v1/user/tracked_mods";
  route("POST", tracked, ok(R"({"message":"User 42 is now Tracking Mod: 123"})"));
  const int t1 = nexus->requestToggleTracking("SkyrimSE", 123, true, &rx, QVariant("t"), "s");
  const auto* et1 = waitEvent(rx, t1);
  CHECK(et1 && et1->kind == "tracking" && et1->tracked && et1->modID == 123);
  CHECK(g_server->last("POST", tracked)->query() == "domain_name=skyrimspecialedition");
  CHECK(QJsonDocument::fromJson(g_server->last("POST", tracked)->body).object() == QJsonObject{{"mod_id", 123}});
  route("POST", tracked, ok(R"({"message":"User 42 is already Tracking Mod: 123"})"));
  const int t2 = nexus->requestToggleTracking("x", 123, true, &rx, QVariant("t"), "s", &g_skyrimse);
  CHECK(waitEvent(rx, t2) && waitEvent(rx, t2)->tracked);
  route("DELETE", tracked, ok(R"({"message":"User 42 is no longer tracking 123"})"));
  const int t3 = nexus->requestToggleTracking("SkyrimSE", 123, false, &rx, QVariant("t"), "s");
  const auto* et3 = waitEvent(rx, t3);
  CHECK(et3 && et3->kind == "tracking" && !et3->tracked);
  CHECK(QJsonDocument::fromJson(g_server->last("DELETE", tracked)->body).object() == QJsonObject{{"mod_id", 123}});
  route("DELETE", tracked, ok(R"({"message":"Users is not tracking mod. Unable to untrack."})"));
  const int t4 = nexus->requestToggleTracking("SkyrimSE", 123, false, &rx, QVariant("t"), "s");
  const auto* et4 = waitEvent(rx, t4);
  CHECK(et4 && et4->kind == "tracking" && !et4->tracked);
  // any other message: nobody is told, the counts still count
  route("DELETE", tracked, ok(R"({"message":"something else"})"));
  const int t5 = nexus->requestToggleTracking("SkyrimSE", 123, false, &rx, QVariant("t"), "s");
  pump(400);
  CHECK(rx.forID(t5) == nullptr);
  CHECK(nexus->m_ActiveRequest.empty());

  // GraphQL and the API's paths
  route("POST", "/v2/graphql", ok(R"({"data":{"x":1}})"));
  QObject::connect(nexus.get(), &NexusInterface::nxmApiV2Available, &rx, &NexusReceiver::nxmApiV2Available);
  QObject::connect(nexus.get(), &NexusInterface::nxmRequestFailed, &rx, &NexusReceiver::nxmRequestFailed);
  QJsonObject vars;
  vars.insert("slug", "abc");
  const int q1 = nexus->requestGraphQL("query($slug:String){x}", vars, QVariant("q"), "s");
  const auto* eq1 = waitEvent(rx, q1);
  CHECK(eq1 && eq1->kind == "apiv2" && eq1->result.toMap()["data"].toMap()["x"] == 1);
  const Req* gq = g_server->last("POST", "/v2/graphql");
  CHECK(gq && QJsonDocument::fromJson(gq->body).object()["variables"].toObject()["slug"] == "abc");
  CHECK(header(gq, "apikey", "key123"));
  route("GET", "/v2/collections/abc/download_link", ok(R"({"url":"http://x"})"));
  const int a1 = nexus->requestApiPath("/v2/collections/abc/download_link", QVariant("a"), "s");
  const auto* ea1 = waitEvent(rx, a1);
  CHECK(ea1 && ea1->kind == "apiv2" && ea1->result.toMap()["url"] == "http://x");
  CHECK(nexus->requestApiPath("v2/nothing", QVariant(), "s") == -1);
  CHECK(nexus->requestApiPath("//evil.example/x", QVariant(), "s") == -1);
  CHECK(nexus->requestApiPath("", QVariant(), "s") == -1);
}

void downloadLinks()
{
  reset();
  const QByteArray link = "/v1/games/skyrimspecialedition/mods/123/files/456/download_link";
  route("GET", link, ok(R"([{"name":"CDN","URI":"http://cdn/x"}])"));
  ModRepositoryFileInfo info("skyrimspecialedition", 123, 456);
  info.nexusKey          = "SECRETKEY";
  info.nexusExpires      = 1893456000;
  info.nexusDownloadUser = 42;
  const QVariant withInfo = QVariant::fromValue(static_cast<QObject*>(&info));

  {
    // Premium: the link needs no key
    auto nexus = makeNexus(true, true);
    NexusReceiver rx;
    const int id = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, QVariant("d"), "s");
    const auto* e = waitEvent(rx, id);
    CHECK(e && e->kind == "downloadurl" && e->fileID == 456 && e->result.toList().size() == 1);
    CHECK(g_server->last("GET", link)->query().isEmpty());
    const int id2 = nexus->requestDownloadURL("x", 123, 456, &rx, QVariant("d"), "s", &g_skyrimse);
    CHECK(waitEvent(rx, id2));
  }
  {
    // not Premium: the nxm link's own key and expiry, for the account that clicked it
    auto nexus = makeNexus(true, false);
    NexusReceiver rx;
    const int id = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, withInfo, "s");
    CHECK(waitEvent(rx, id) && waitEvent(rx, id)->kind == "downloadurl");
    CHECK(g_server->last("GET", link)->query() == "key=SECRETKEY&expires=1893456000");
    // the key stays out of the log and of the errors
    route("GET", link, answer(500, "", rl()));
    kit::logLines().clear();
    const int id2 = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, withInfo, "s");
    const auto* e2 = waitEvent(rx, id2);
    CHECK(e2 && e2->kind == "failed" && e2->errorCode == 500 && !e2->message.contains("SECRETKEY"));
    for (const auto& line : kit::logLines()) {
      CHECK(line.find("SECRETKEY") == std::string::npos);
    }
    route("GET", link, ok(R"([])"));

    // the link of another account, or without a key, or without the file's info
    info.nexusDownloadUser = 7;
    g_server->clear();
    const int id3 = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, withInfo, "s");
    const auto* e3 = waitEvent(rx, id3);
    CHECK(e3 && e3->kind == "failed" && e3->errorCode == QNetworkReply::ContentOperationNotPermittedError);
    CHECK(e3 && e3->message.contains("another Nexus account"));
    CHECK(g_server->hits("GET", link) == 0);
    info.nexusDownloadUser = 42;
    info.nexusKey.clear();
    const int id4 = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, withInfo, "s");
    CHECK(waitEvent(rx, id4) && waitEvent(rx, id4)->kind == "failed");
    info.nexusKey = "SECRETKEY";
    info.nexusExpires = 0;
    const int id5 = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, withInfo, "s");
    CHECK(waitEvent(rx, id5) && waitEvent(rx, id5)->kind == "failed");
    const int id6 = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, QVariant("no info"), "s");
    CHECK(waitEvent(rx, id6) && waitEvent(rx, id6)->kind == "failed");
    // and the queue goes on after each of them
    info.nexusExpires = 1893456000;
    const int id7 = nexus->requestDownloadURL("SkyrimSE", 123, 456, &rx, withInfo, "s");
    CHECK(waitEvent(rx, id7) && waitEvent(rx, id7)->kind == "downloadurl");
  }
}
void throttledAndMissing()
{
  reset();
  NexusReceiver rx;
  {
    // Nexus' counts are low: only what the user needs goes on (downloads and the checks of the key)
    auto nexus = makeNexus();
    nexus->setUserAccount(account(false, 100, 100));
    CHECK(nexus->requestModInfo("SkyrimSE", 1, &rx, QVariant(), "s") == -1);
    CHECK(kit::logHas("fewer than"));
    CHECK(nexus->requestUpdateInfo("SkyrimSE", NexusInterface::DAY, &rx, QVariant(), "s") == -1);
    CHECK(nexus->requestUpdates(1, &rx, QVariant(), "SkyrimSE", "s") == -1);
    CHECK(nexus->requestToggleEndorsement("SkyrimSE", 1, "1", true, &rx, QVariant(), "s") == -1);
    CHECK(nexus->requestToggleTracking("SkyrimSE", 1, true, &rx, QVariant(), "s") == -1);
    CHECK(nexus->requestGameInfo("SkyrimSE", &rx, QVariant(), "s") == -1);
    CHECK(nexus->requestGraphQL("{x}", {}, QVariant(), "s") == -1);
    CHECK(nexus->requestApiPath("/v2/x", QVariant(), "s") == -1);
    CHECK(nexus->getAPIStats().requestsQueued == 0);
  }
  {
    auto nexus = makeNexus();
    QByteArray hash = "h";
    // a game no plugin has: the receiver is told at once, with an id like any request's
    const int ids[] = {
        nexus->requestDescription("nogame", 1, &rx, QVariant("u"), "s", nullptr),
        nexus->requestFiles("nogame", 1, &rx, QVariant("u"), "s", nullptr),
        nexus->requestFileInfo("nogame", 1, 2, &rx, QVariant("u"), "s"),
        nexus->requestDownloadURL("nogame", 1, 2, &rx, QVariant("u"), "s"),
        nexus->requestDownloadURL("nogame", 1, 2, &rx, QVariant("u"), "s", nullptr),
        nexus->requestToggleEndorsement("nogame", 1, "1", true, &rx, QVariant("u"), "s", nullptr),
        nexus->requestToggleTracking("nogame", 1, true, &rx, QVariant("u"), "s", nullptr),
        nexus->requestGameInfo("nogame", &rx, QVariant("u"), "s", nullptr),
        nexus->requestUpdateInfo("nogame", NexusInterface::DAY, &rx, QVariant("u"), "s", nullptr),
        nexus->requestInfoFromMd5("nogame", hash, &rx, QVariant("u"), "s"),
        nexus->requestInfoFromMd5("nogame", hash, &rx, QVariant("u"), "s", nullptr)};
    for (const int id : ids) {
      const auto* e = waitEvent(rx, id);
      CHECK(e && e->kind == "failed" && e->errorCode == 0 && e->message == "No game plugin for nogame.");
      CHECK(e && e->user == "u" && e->game == "nogame");
    }
    CHECK(kit::logHas("No game plugin for nogame."));
    // for a mod of a game with no plugin: logged, not told
    CHECK(nexus->requestModInfo("nogame", 1, &rx, QVariant(), "s", nullptr) == -1);
    CHECK(kit::logHas("no game plugin for 'nogame'"));
    // the managed game is taken for a name no plugin has (mod level), but not for the strict requests
    const int viaManaged = nexus->requestDescription("nogame", 1, &rx, QVariant("m"), "s");
    const auto* em = waitEvent(rx, viaManaged);
    CHECK(em && em->kind == "failed" && em->game == "skyrimspecialedition");
    // with no managed game, there is none to take
    qApp->setProperty("managed_game", QVariant());
    const int none = nexus->requestDescription("nogame", 1, &rx, QVariant("n"), "s");
    const auto* en = waitEvent(rx, none);
    CHECK(en && en->kind == "failed" && en->message == "No game plugin for nogame.");
    CHECK(nexus->requestUpdates(1, &rx, QVariant(), "nogame", "s") == -1);
    CHECK(kit::logHas("requestUpdates can't find plugin for nogame"));
    CHECK(nexus->requestFileInfo("", 1, 2, &rx, QVariant("u"), "s") != -1);
    CHECK(nexus->getGameURL("nogame").isEmpty());
    CHECK(kit::logHas("getGameURL can't find plugin for nogame"));
    qApp->setProperty("managed_game", QVariant::fromValue(static_cast<IPluginGame*>(&g_skyrimse)));
  }
}

void gameNames()
{
  reset();
  auto nexus = makeNexus();
  CHECK(nexus->getGameURL("SkyrimSE") == "https://www.nexusmods.com/skyrimspecialedition");
  CHECK(nexus->getGameURL("skyrim") == "https://www.nexusmods.com/skyrim");
  CHECK(nexus->getModURL(123, "SkyrimSE") == "https://www.nexusmods.com/skyrimspecialedition/mods/123");
  Game nameless("Nameless", "Nameless", "");
  g_games.push_back(&nameless);
  CHECK(nexus->getGameURL("Nameless").isEmpty());
  g_games.pop_back();
  const auto choices = nexus->getGameChoices(&g_skyrimse);
  CHECK(choices.size() == 2);
  CHECK(choices.size() == 2 && choices[0].first == "SkyrimSE" && choices[0].second == "Skyrim Special Edition");
  CHECK(choices.size() == 2 && choices[1].first == "Skyrim" && choices[1].second == "Skyrim");
  CHECK(nexus->getGameChoices(&g_fo4).size() == 1);
  // an unknown name is the managed game; an empty one too
  CHECK(nexus->getGameURL("whatever") == "https://www.nexusmods.com/skyrimspecialedition");
  CHECK(nexus->getGameURL("") == "https://www.nexusmods.com/skyrimspecialedition");
}

void errorReplies()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  const QByteArray mod = "/v1/games/skyrimspecialedition/mods/";
  const auto fail = [&](int modID, Server::Handler h, const char* note) -> const NexusEvent* {
    route("GET", mod + QByteArray::number(modID), std::move(h));
    const int id = nexus->requestModInfo("SkyrimSE", modID, &rx, QVariant(), "s");
    const auto* e = waitEvent(rx, id);
    if (!e) {
      std::printf("  no answer: %s\n", note);
    }
    return e;
  };

  // Nexus' own error text
  kit::logLines().clear();
  auto* e = fail(1, answer(500, R"({"error":"boom"})", rl()), "error");
  CHECK(e && e->kind == "failed" && e->errorCode == 500 && e->message == "boom" && e->modID == 1);
  CHECK(kit::logHas("request (", false));
  CHECK(kit::logHas("Nexus answered 500"));
  // a refusal with a code in the message
  e = fail(2, answer(403, R"({"message":"IS_OWN_MOD"})", rl()), "own mod");
  CHECK(e && e->errorCode == 403 && NexusInterface::problemCode(e->message) == "IS_OWN_MOD");
  // JSON without those: the reply's own error text, which names no query
  e = fail(3, answer(404, R"({"message":"just text"})", rl()), "text");
  CHECK(e && e->errorCode == 404 && e->message.contains("server replied") && !e->message.contains("?"));
  // a page of something in between
  e = fail(4, answer(502, "<html>bad gateway</html>"), "page");
  CHECK(e && e->errorCode == 502 && e->message.contains("server replied"));
  // JSON that isn't an object
  e = fail(5, answer(500, "[1,2]"), "array");
  CHECK(e && e->errorCode == 500);
  // nothing in the body
  e = fail(6, answer(503, ""), "empty");
  CHECK(e && e->errorCode == 503);
  // no answer at all: the connection closes
  e = fail(7, cut(), "cut");
  CHECK(e && e->kind == "failed" && e->errorCode == 0 && !e->message.isEmpty());
  // 401 with no sign-in to renew: told as any other
  e = fail(8, answer(401, R"({"message":"Please provide a valid API Key"})", rl()), "401");
  CHECK(e && e->errorCode == 401);

  // an answer that is fine for HTTP but says nothing
  e = fail(9, answer(200, ""), "empty ok");
  CHECK(e && e->errorCode == 0 && e->message == "empty response");
  e = fail(10, answer(200, "", {{"NexusErrorInfo", "the info"}}), "info");
  CHECK(e && e->message == "the info");
  e = fail(11, answer(200, "null"), "null");
  CHECK(e && e->message == "empty response");
  e = fail(12, answer(200, "<html>not json"), "html");
  CHECK(e && e->message == "invalid response");

  // the key of a download link stays out of the error
  e = fail(13, ok(R"({"ok":true})"), "ok");
  CHECK(e && e->kind == "modinfo");

  // the stray slots: with no sender, or one that isn't a reply or a timer
  kit::logLines().clear();
  QMetaObject::invokeMethod(nexus.get(), "requestError", Qt::DirectConnection,
                            Q_ARG(QNetworkReply::NetworkError, QNetworkReply::NoError));
  QMetaObject::invokeMethod(nexus.get(), "requestTimeout", Qt::DirectConnection);
  QMetaObject::invokeMethod(nexus.get(), "requestFinished", Qt::DirectConnection);
  CHECK(kit::logHas("invalid sender type"));
  QTimer stray;
  QObject::connect(&stray, SIGNAL(timeout()), nexus.get(), SLOT(requestTimeout()));
  stray.setSingleShot(true);
  stray.start(1);
  pump(50);
  CHECK(nexus->m_ActiveRequest.empty());
}

void timeouts()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  const QByteArray path = "/v1/games/skyrimspecialedition/mods/21";
  route("GET", path, silent());
  const int id = nexus->requestModInfo("SkyrimSE", 21, &rx, QVariant("w"), "s");
  CHECK(waitFor([&] {
    return g_server->hits("GET", path) == 1;
  }));
  CHECK(nexus->m_ActiveRequest.size() == 1);
  CHECK(nexus->m_ActiveRequest.front().m_Timeout->interval() == 60000);
  // a timer that isn't one of the requests' goes off meanwhile: nothing is cut off
  QTimer stray;
  QObject::connect(&stray, SIGNAL(timeout()), nexus.get(), SLOT(requestTimeout()));
  stray.setSingleShot(true);
  stray.start(1);
  pump(50);
  CHECK(nexus->m_ActiveRequest.size() == 1 && rx.forID(id) == nullptr);
  kit::logLines().clear();
  // the minute is up: the request is cut off and the receiver told
  nexus->m_ActiveRequest.front().m_Timeout->setInterval(1);
  const auto* e = waitEvent(rx, id);
  CHECK(e && e->kind == "failed" && e->user == "w");
  CHECK(kit::logHas("Operation canceled"));
  CHECK(nexus->m_ActiveRequest.empty());
}

void queueOfRequests()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  const QByteArray path = "/v1/games/skyrimspecialedition/mods/31/files";
  route("GET", path, silent());
  std::vector<int> ids;
  for (int i = 0; i < 9; ++i) {
    ids.push_back(nexus->requestFiles("SkyrimSE", 31, &rx, QVariant(i), "s"));
  }
  CHECK(waitFor([&] {
    return g_server->hits("GET", path) == 6;
  }));
  pump(100);
  // six at a time, the others wait their turn
  CHECK(g_server->hits("GET", path) == 6);
  CHECK(nexus->m_ActiveRequest.size() == 6);
  CHECK(nexus->getAPIStats().requestsQueued == 3);
  // the six are answered (the server cuts them), and the others follow
  route("GET", path, ok(R"({"files":[]})"));
  for (auto& s : g_server->held) {
    if (s) {
      s->abort();
    }
  }
  g_server->held.clear();
  CHECK(waitFor([&] {
    return static_cast<int>(rx.events.size()) == 9;
  }));
  // (Qt sends a request again that its connection lost before an answer: all nine get through)
  CHECK(rx.count("files") + rx.count("failed") == 9 && rx.count("files") >= 3);
  CHECK(nexus->getAPIStats().requestsQueued == 0 && nexus->m_ActiveRequest.empty());
}

void loginStates()
{
  reset();
  NexusReceiver rx;
  const QByteArray path = "/v1/games/skyrimspecialedition/mods/41/files";
  route("GET", path, ok(R"({"files":[]})"));
  {
    // not checked yet: the request waits for the sign-in and the interface says so
    auto nexus = makeNexus(false);
    QSignalSpy need(nexus.get(), &NexusInterface::needLogin);
    const int id = nexus->requestFiles("SkyrimSE", 41, &rx, QVariant(), "s");
    CHECK(need.count() == 1);
    pump(100);
    CHECK(rx.forID(id) == nullptr && g_server->hits("GET", path) == 0);
    CHECK(nexus->getAPIStats().requestsQueued == 1);
    // the account arrives, and the requests go
    nexus->getAccessManager()->setLinkedAccount(account());
    nexus->loginCompleted();
    CHECK(waitEvent(rx, id));
  }
  {
    // the check was refused: the user is told, the request still goes (it will be refused too)
    auto nexus = makeNexus(false);
    nexus->getAccessManager()->refuseValidation();
    kit::logLines().clear();
    const int id = nexus->requestFiles("SkyrimSE", 41, &rx, QVariant(), "s");
    CHECK(kit::logHas("You must authorize"));
    CHECK(waitEvent(rx, id));
  }
  {
    // a check is still running: nothing goes before its answer
    auto nexus = makeNexus(false);
    route("GET", "/v1/users/validate", silent());
    auto* am = nexus->getAccessManager();
    am->apiCheck("key123");
    CHECK(waitFor([&] {
      return g_server->hits("GET", "/v1/users/validate") == 1;
    }));
    am->refuseValidation();
    CHECK(am->validateAttempted() && am->validateWaiting());
    const int id = nexus->requestFiles("SkyrimSE", 41, &rx, QVariant(), "s");
    pump(100);
    CHECK(rx.forID(id) == nullptr);
    CHECK(nexus->getAPIStats().requestsQueued == 1);
    am->clearApiKey();
    pump(50);
    am->setTopLevelWidget(nullptr);
  }
  route("GET", "/v1/users/validate", ok(""));
}

void redirects()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  const QByteArray mod = "/v1/games/skyrimspecialedition/mods/";
  // a redirect within the API is followed
  route("GET", mod + "51", [](QTcpSocket* s, const Req&) {
    Server::send(s, 301, "", {{"Location", g_server->base().toUtf8() + "/v1/games/skyrimspecialedition/mods/52"}});
  });
  route("GET", mod + "52", ok(R"({"mod_id":52})"));
  const int id = nexus->requestModInfo("SkyrimSE", 51, &rx, QVariant(), "s");
  const auto* e = waitEvent(rx, id);
  CHECK(e && e->kind == "modinfo" && e->result.toMap()["mod_id"] == 52);
  // a redirect to another address isn't: the key would go along
  route("GET", mod + "53", [](QTcpSocket* s, const Req&) {
    Server::send(s, 301, "", {{"Location", "http://localhost:" + QByteArray::number(g_server->serverPort()) + "/elsewhere"}});
  });
  route("GET", "/elsewhere", ok(R"({"leaked":true})"));
  kit::logLines().clear();
  const int id2 = nexus->requestModInfo("SkyrimSE", 53, &rx, QVariant(), "s");
  const auto* e2 = waitEvent(rx, id2);
  CHECK(e2 && e2->kind == "failed");
  CHECK(g_server->hits("GET", "/elsewhere") == 0);
  // an answer of 301 with no address to go to
  int hits = 0;
  route("GET", mod + "54", [&hits](QTcpSocket* s, const Req&) {
    if (++hits < 3) {
      Server::send(s, 301, "", {});
    } else {
      Server::json(s, 200, R"({"mod_id":54})", rl());
    }
  });
  const int id3 = nexus->requestModInfo("SkyrimSE", 54, &rx, QVariant(), "s");
  const auto* e3 = waitEvent(rx, id3, 5000);
  // (Qt ends it with an error, and the request isn't sent again and again)
  CHECK(e3 && e3->kind == "failed" && e3->errorCode == 301 && hits == 1);
  CHECK(e2 && e2->errorCode == 301);
  // and it says why, in words
  e2 = waitEvent(rx, id2);
  CHECK(e2 && e2->message == "Nexus redirected the request to another address.");
}
void rateLimits()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  QSignalSpy paused(nexus.get(), &NexusInterface::requestsPaused);
  const QByteArray path = "/v1/games/skyrimspecialedition/mods/71/files";
  Headers slow = rl(2000, 80);
  slow.push_back(std::pair<QByteArray, QByteArray>("Retry-After", "30"));

  // three requests answered with 429: the queue waits as long as Nexus said, once for all
  int calls = 0;
  route("GET", path, [&calls, slow](QTcpSocket* s, const Req&) {
    if (++calls <= 3) {
      Server::json(s, 429, R"({"message":"slow down"})", slow);
    } else {
      Server::json(s, 200, R"({"files":[]})", rl());
    }
  });
  std::vector<int> ids;
  for (int i = 0; i < 3; ++i) {
    ids.push_back(nexus->requestFiles("SkyrimSE", 71, &rx, QVariant(i), "s"));
  }
  CHECK(waitFor([&] {
    return calls >= 3 && nexus->m_ActiveRequest.empty();
  }));
  CHECK(paused.count() == 1);
  const QDateTime until = nexus->pausedUntil();
  CHECK(until.isValid());
  CHECK(until > QDateTime::currentDateTimeUtc().addSecs(25) && until < QDateTime::currentDateTimeUtc().addSecs(31));
  CHECK(until >= paused.first().first().toDateTime());
  CHECK(nexus->getAPIStats().requestsQueued == 3);
  CHECK(rx.events.empty());
  CHECK(kit::logHas("Nexus answered 429"));
  // the counts of the 429 are the user's
  CHECK(nexus->getAPIUserAccount().limits().remainingDailyRequests == 2000);
  // the wait is over: one request goes alone, and the others once Nexus answered it
  CHECK(waitHurrying(*nexus, [&] {
    return rx.count("files") == 3;
  }));
  CHECK(calls == 6 && rx.count("failed") == 0);
  CHECK(!nexus->pausedUntil().isValid());
  CHECK(!nexus->m_Probing);

  // always 429: after six waits the request fails, told as what it is
  for (const bool used : {false, true}) {
    rx.events.clear();
    int again = 0;
    Headers h = used ? rl(0, 0) : rl(2000, 80);
    h.push_back(std::pair<QByteArray, QByteArray>("Retry-After", "1"));
    route("GET", path, [&again, h](QTcpSocket* s, const Req&) {
      ++again;
      Server::json(s, 429, "{}", h);
    });
    kit::logLines().clear();
    const int id = nexus->requestFiles("SkyrimSE", 71, &rx, QVariant("x"), "s");
    CHECK(waitHurrying(*nexus, [&] {
      return rx.forID(id) != nullptr;
    }));
    const auto* e = rx.forID(id);
    CHECK(e && e->kind == "failed" && e->errorCode == 429);
    CHECK(again == 7);
    CHECK(kit::logHas(used ? "All API requests have been consumed" : "too quickly"));
    CHECK(nexus->m_ActiveRequest.empty());
    nexus->setUserAccount(account());
    nexus->m_PausedUntil = QDateTime();
    nexus->m_Probing     = false;
  }
}

void usedUp()
{
  reset();
  auto nexus = makeNexus();
  NexusReceiver rx;
  QSignalSpy paused(nexus.get(), &NexusInterface::requestsPaused);
  const QByteArray path = "/v1/games/skyrimspecialedition/mods/72/files";
  route("GET", path, ok(R"({"files":[]})"));

  // the hourly count starts again at a time Nexus gave: the queue waits for it, once
  nexus->setUserAccount(account(false, 0, 0));
  QDateTime now        = QDateTime::currentDateTimeUtc();
  nexus->m_HourlyReset = now.addSecs(3600);
  nexus->m_DailyReset  = now.addSecs(7200);
  const int id1        = nexus->requestFiles("SkyrimSE", 72, &rx, QVariant(), "s");
  CHECK(paused.count() == 1);
  CHECK(kit::logHas("have been used up"));
  CHECK(std::abs(nexus->pausedUntil().secsTo(now.addSecs(3605))) <= 2);
  const int id2 = nexus->requestFiles("SkyrimSE", 72, &rx, QVariant(), "s");
  CHECK(paused.count() == 1 && nexus->getAPIStats().requestsQueued == 2);
  // a timer that went off a moment early: the next call sets it again
  nexus->m_ResumeTimer->stop();
  nexus->loginCompleted();
  CHECK(nexus->m_ResumeTimer->isActive());
  CHECK(waitHurrying(*nexus, [&] {
    return rx.forID(id1) && rx.forID(id2);
  }));
  CHECK(rx.count("files") == 2 && !nexus->pausedUntil().isValid());
  CHECK(kit::logHas("Nexus requests go on"));

  // else the daily count's time, else five minutes past the next full hour
  nexus->setUserAccount(account(false, 0, 0));
  nexus->m_HourlyReset = {};
  now                  = QDateTime::currentDateTimeUtc();
  nexus->m_DailyReset  = now.addSecs(7200);
  const int id3        = nexus->requestFiles("SkyrimSE", 72, &rx, QVariant(), "s");
  CHECK(paused.count() == 2 && std::abs(nexus->pausedUntil().secsTo(now.addSecs(7205))) <= 2);
  CHECK(waitHurrying(*nexus, [&] {
    return rx.forID(id3) != nullptr;
  }));
  nexus->setUserAccount(account(false, 0, 0));
  nexus->m_DailyReset = {};
  const int id4       = nexus->requestFiles("SkyrimSE", 72, &rx, QVariant(), "s");
  CHECK(paused.count() == 3);
  now = QDateTime::currentDateTimeUtc();
  CHECK(nexus->pausedUntil() > now && nexus->pausedUntil() <= now.addSecs(3900));
  CHECK(nexus->pausedUntil().time().minute() == 5);
  CHECK(waitHurrying(*nexus, [&] {
    return rx.forID(id4) != nullptr;
  }));
}


void bridge()
{
  reset();
  auto nexus = makeNexus(true, true);
  NexusBridge bridge(nullptr, "bridge");
  const QByteArray mod = "/v1/games/skyrimspecialedition/mods/123";
  Headers resets = rl();
  resets.push_back(std::pair<QByteArray, QByteArray>("X-RL-Hourly-Reset", "2030-01-01T11:00:00+00:00"));
  resets.push_back(std::pair<QByteArray, QByteArray>("X-RL-Daily-Reset", "2030-01-02 00:00:00 +0000"));
  route("GET", mod, answer(200, R"({"mod_id":123})", resets));
  QStringList seen;
  QObject::connect(&bridge, &NexusBridge::descriptionAvailable, [&](QString g, int m, QVariant u, QVariant r) {
    seen << QString("description %1 %2 %3 %4").arg(g).arg(m).arg(u.toString()).arg(r.toMap()["mod_id"].toInt());
  });
  bridge.requestDescription("SkyrimSE", 123, QVariant("bu"));
  CHECK(waitFor([&] {
    return seen.size() == 1;
  }));
  CHECK(seen[0] == "description skyrimspecialedition 123 bu 123");
  // the times Nexus gave for its next counts are kept
  CHECK(nexus->m_HourlyReset == QDateTime(QDate(2030, 1, 1), QTime(11, 0), QTimeZone::UTC));
  CHECK(nexus->m_DailyReset == QDateTime(QDate(2030, 1, 2), QTime(0, 0), QTimeZone::UTC));

  // the files, with their descriptions as HTML
  route("GET", mod + "/files",
        ok(R"({"files":[{"file_name":"a.zip","name":"A","description":"[b]bold[/b]","version":"1.5","category_id":2,"file_id":9,"size":1234},{"file_id":10}]})"));
  struct Info
  {
    QString uri, name, description;
    VersionInfo version;
    int category, file;
    size_t size;
  };
  std::vector<Info> infos;
  QObject::connect(&bridge, &NexusBridge::filesAvailable,
                   [&](QString, int, QVariant, const QList<ModRepositoryFileInfo*>& list) {
                     for (auto* f : list) {
                       infos.push_back({f->uri, f->name, f->description, f->version, f->categoryID,
                                        f->fileID, f->fileSize});
                     }
                   });
  bridge.requestFiles("SkyrimSE", 123, QVariant());
  CHECK(waitFor([&] {
    return infos.size() == 2;
  }));
  CHECK(infos[0].uri == "a.zip" && infos[0].name == "A" && infos[0].description.contains("bold"));
  CHECK(infos[0].version == VersionInfo("1.5") && infos[0].category == 2 && infos[0].file == 9 && infos[0].size == 1234);
  CHECK(infos[1].file == 10 && infos[1].uri.isEmpty());

  route("GET", mod + "/files/9", ok(R"({"file_id":9})"));
  QObject::connect(&bridge, &NexusBridge::fileInfoAvailable, [&](QString, int, int f, QVariant, QVariant) {
    seen << QString("fileinfo %1").arg(f);
  });
  bridge.requestFileInfo("SkyrimSE", 123, 9, QVariant());
  route("GET", mod + "/files/9/download_link", ok(R"([{"URI":"http://x"}])"));
  QObject::connect(&bridge, &NexusBridge::downloadURLsAvailable, [&](QString, int, int f, QVariant, QVariant) {
    seen << QString("url %1").arg(f);
  });
  bridge.requestDownloadURL("SkyrimSE", 123, 9, QVariant());
  route("POST", mod + "/endorse", ok(R"({"status":"Endorsed"})"));
  QObject::connect(&bridge, &NexusBridge::endorsementToggled, [&](QString, int m, QVariant, QVariant) {
    seen << QString("endorsed %1").arg(m);
  });
  bridge.requestToggleEndorsement("SkyrimSE", 123, "1.0", true, QVariant());
  route("POST", "/v1/user/tracked_mods", ok(R"({"message":"User 1 is now Tracking Mod: 123"})"));
  QObject::connect(&bridge, &NexusBridge::trackingToggled, [&](QString, int m, QVariant, bool t) {
    seen << QString("tracking %1 %2").arg(m).arg(t);
  });
  bridge.requestToggleTracking("SkyrimSE", 123, true, QVariant());
  route("GET", "/v1/games/skyrimspecialedition", ok(R"({"id":1})"));
  QObject::connect(&bridge, &NexusBridge::gameInfoAvailable, [&](QString, QVariant, QVariant) {
    seen << "gameinfo";
  });
  bridge.requestGameInfo("SkyrimSE", QVariant());
  CHECK(waitFor([&] {
    return seen.size() == 6;
  }));
  CHECK(seen.contains("fileinfo 9") && seen.contains("url 9") && seen.contains("endorsed 123"));
  CHECK(seen.contains("tracking 123 1") && seen.contains("gameinfo"));

  // a failure
  route("GET", mod, answer(500, R"({"error":"down"})"));
  QStringList failed;
  QObject::connect(&bridge, &NexusBridge::requestFailed, [&](QString, int m, int, QVariant, int code, QString msg) {
    failed << QString("%1 %2 %3").arg(m).arg(code).arg(msg);
  });
  bridge.requestDescription("SkyrimSE", 123, QVariant());
  CHECK(waitFor([&] {
    return failed.size() == 1;
  }));
  CHECK(failed[0] == "123 500 down");

  // the answers of other requests than its own aren't passed on
  int count = 0;
  QObject::connect(&bridge, &NexusBridge::endorsementsAvailable, [&](QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::trackedModsAvailable, [&](QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::descriptionAvailable, [&](QString, int, QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::filesAvailable, [&](QString, int, QVariant, const QList<ModRepositoryFileInfo*>&) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::fileInfoAvailable, [&](QString, int, int, QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::downloadURLsAvailable, [&](QString, int, int, QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::endorsementToggled, [&](QString, int, QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::trackingToggled, [&](QString, int, QVariant, bool) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::gameInfoAvailable, [&](QString, QVariant, QVariant) {
    ++count;
  });
  QObject::connect(&bridge, &NexusBridge::requestFailed, [&](QString, int, int, QVariant, int, QString) {
    ++count;
  });
  const int stranger = 987654;
  bridge.nxmDescriptionAvailable("g", 1, {}, {}, stranger);
  bridge.nxmFilesAvailable("g", 1, {}, {}, stranger);
  bridge.nxmFileInfoAvailable("g", 1, 2, {}, {}, stranger);
  bridge.nxmDownloadURLsAvailable("g", 1, 2, {}, {}, stranger);
  bridge.nxmEndorsementsAvailable({}, {}, stranger);
  bridge.nxmEndorsementToggled("g", 1, {}, {}, stranger);
  bridge.nxmTrackedModsAvailable({}, {}, stranger);
  bridge.nxmTrackingToggled("g", 1, {}, true, stranger);
  bridge.nxmGameInfoAvailable("g", {}, {}, stranger);
  bridge.nxmRequestFailed("g", 1, 2, {}, stranger, 0, "x");
  CHECK(count == 0);
  // and the ones it asked for are, once
  bridge.m_RequestIDs.insert(stranger);
  bridge.nxmEndorsementsAvailable({}, {}, stranger);
  bridge.nxmEndorsementsAvailable({}, {}, stranger);
  bridge.m_RequestIDs.insert(stranger);
  bridge.nxmTrackedModsAvailable({}, {}, stranger);
  CHECK(count == 2);
}

void lifecycle()
{
  reset();
  CHECK(!NexusInterface::exists());
  {
    auto nexus = makeNexus();
    CHECK(NexusInterface::exists() && &NexusInterface::instance() == nexus.get());
    // with no list of its own, the games are the plugin container's
    {
      PluginContainer container{std::unique_ptr<IPluginHost>()};
      nexus->setGamePluginSource({});
      nexus->setPluginContainer(&container);
      // none is loaded: no game is known (not even a managed one, here)
      const QVariant managed = qApp->property("managed_game");
      qApp->setProperty("managed_game", QVariant());
      kit::logHas("", true);
      CHECK(nexus->getModURL(5, "Skyrim") == "/mods/5");
      CHECK(kit::logHas("getGameURL can't find plugin for Skyrim"));
      qApp->setProperty("managed_game", managed);
    }
    nexus->setPluginContainer(nullptr);
    // the links of nxm:// go to whoever downloads
    QSignalSpy links(nexus.get(), &NexusInterface::requestNXMDownload);
    QNetworkReply* r = nexus->getAccessManager()->get(QNetworkRequest(QUrl("nxm://skyrim/mods/1/files/2")));
    CHECK(links.count() == 1 && links[0][0].toString() == "nxm://skyrim/mods/1/files/2");
    r->deleteLater();
    // the cache and the cookies
    nexus->setCacheDirectory(g_root + "/cache");
    CHECK(nexus->getAccessManager()->cache() != nullptr);
    nexus->clearCache();
    nexus->cleanup();
    CHECK(!NexusInterface::exists());
  }
  CHECK(!NexusInterface::exists());
}

// ---- the sign-in's tokens

struct TokenReply
{
  int status   = 200;
  QByteArray body;
  bool cut     = false;
  bool silent  = false;
};

TokenReply g_token;
std::vector<QByteArray> g_tokenBodies;
std::vector<QByteArray> g_revokeBodies;
QByteArray g_userInfo;
int g_userInfoStatus = 200;

QByteArray tokenJson(const QString& access, const QString& refresh = {}, int expiresIn = 3600)
{
  QJsonObject o;
  o.insert("access_token", access);
  if (!refresh.isEmpty()) {
    o.insert("refresh_token", refresh);
  }
  o.insert("expires_in", expiresIn);
  return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

void installOAuthRoutes()
{
  g_token = {};
  g_tokenBodies.clear();
  g_revokeBodies.clear();
  route("POST", "/oauth/token", [](QTcpSocket* s, const Req& r) {
    g_tokenBodies.push_back(r.body);
    if (g_token.cut) {
      s->abort();
    } else if (g_token.silent) {
      g_server->held.push_back(s);
    } else {
      Server::json(s, g_token.status, g_token.body);
    }
  });
  route("POST", "/oauth/revoke", [](QTcpSocket* s, const Req& r) {
    g_revokeBodies.push_back(r.body);
    Server::json(s, 200, "");
  });
  route("GET", "/oauth/userinfo", [](QTcpSocket* s, const Req&) {
    Server::json(s, g_userInfoStatus, g_userInfo);
  });
}

void storeSession(const QString& refresh, const QString& access, int accessSeconds)
{
  GlobalSettings::setNexusOAuthTokens(
      refresh, core::packAccess(access, QDateTime::currentDateTimeUtc().addSecs(accessSeconds)));
}

QByteArray form(const QByteArray& body, const char* key)
{
  return QUrlQuery(QString::fromUtf8(body)).queryItemValue(key, QUrl::FullyDecoded).toUtf8();
}

void oauthRequests()
{
  reset();
  installOAuthRoutes();
  NexusOAuth::setClientIdForTest(QString("mo2r-test"));
  NexusReceiver rx;
  const QByteArray path = "/v1/games/skyrimspecialedition/mods/61/files";
  const auto signedIn = [] {
    auto nexus = makeNexus(false);
    nexus->getAccessManager()->setLinkedAccount(account().oauth(true));
    return nexus;
  };

  {
    // a token that is good goes as a bearer, in place of the key
    storeSession("R1", "A1", 3600);
    auto nexus = signedIn();
    route("GET", path, ok(R"({"files":[]})"));
    const int id = nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
    CHECK(waitEvent(rx, id));
    const Req* r = g_server->last("GET", path);
    CHECK(header(r, "authorization", "Bearer A1") && r->header("apikey").isEmpty());
    CHECK(g_tokenBodies.empty());
  }
  {
    // Nexus refuses the token (401): it is renewed and the request goes again, once
    storeSession("R1", "A1", 3600);
    g_server->clear();
    g_token.body = tokenJson("A2", "R2");
    auto nexus   = signedIn();
    route("GET", path, [](QTcpSocket* s, const Req& r) {
      if (r.header("authorization") == "Bearer A1") {
        Server::json(s, 401, R"({"message":"expired"})");
      } else {
        Server::json(s, 200, R"({"files":[{"file_id":1}]})", rl());
      }
    });
    const int id = nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
    const auto* e = waitEvent(rx, id);
    CHECK(e && e->kind == "files");
    CHECK(g_server->hits("GET", path) == 2);
    CHECK(header(g_server->last("GET", path), "authorization", "Bearer A2"));
    CHECK(g_tokenBodies.size() == 1);
    CHECK(form(g_tokenBodies[0], "grant_type") == "refresh_token");
    CHECK(form(g_tokenBodies[0], "refresh_token") == "R1" && form(g_tokenBodies[0], "client_id") == "mo2r-test");
    QString refresh, access;
    CHECK(GlobalSettings::nexusOAuthTokens(refresh, access) && refresh == "R2");
    QString token;
    QDateTime expires;
    CHECK(core::unpackAccess(access, token, expires) && token == "A2");
  }
  {
    // refused again after the renewal: told, not tried a third time
    storeSession("R1", "A1", 3600);
    g_server->clear();
    g_tokenBodies.clear();
    auto nexus = signedIn();
    route("GET", path, answer(401, R"({"message":"no"})"));
    const int id = nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
    const auto* e = waitEvent(rx, id);
    CHECK(e && e->kind == "failed" && e->errorCode == 401);
    CHECK(g_server->hits("GET", path) == 2);
  }
  {
    // a token that is about to expire is renewed before the request
    storeSession("R2", "A2", 10);
    g_server->clear();
    g_tokenBodies.clear();
    g_token.body = tokenJson("A3");
    auto nexus   = signedIn();
    route("GET", path, ok(R"({"files":[]})"));
    const int id = nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
    const int id2 = nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
    CHECK(waitEvent(rx, id) && waitEvent(rx, id2));
    CHECK(g_tokenBodies.size() == 1);
    CHECK(header(g_server->last("GET", path), "authorization", "Bearer A3"));
    // Nexus didn't rotate the refresh token: the old one stays
    QString refresh, access;
    CHECK(GlobalSettings::nexusOAuthTokens(refresh, access) && refresh == "R2");
  }
  {
    // Nexus can't be reached to renew it: the requests wait, the reason is logged once
    for (int round = 0; round < 2; ++round) {
      storeSession("R2", "A2", 10);
      g_server->clear();
      g_tokenBodies.clear();
      g_token.cut = true;
      kit::logLines().clear();
      auto nexus = signedIn();
      route("GET", path, ok(R"({"files":[]})"));
      nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
      nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
      CHECK(waitFor([&] {
        return !g_tokenBodies.empty() && !nexus->m_WaitingForToken;
      }));
      pump(100);
      CHECK(g_tokenBodies.size() == 1 && g_server->hits("GET", path) == 0);
      CHECK(nexus->getAPIStats().requestsQueued == 2);
      CHECK(kit::logHas("Couldn't reach Nexus to renew") == (round == 0));
    }
    g_token.cut = false;
  }
  {
    // Nexus ends the session (the refresh is refused): the requests go through the usual checks
    storeSession("R2", "A2", 10);
    g_token.status = 400;
    g_token.body   = R"({"error":"invalid_grant"})";
    auto nexus     = signedIn();
    QSignalSpy ended(nexus->getAccessManager()->oauth(), &NexusOAuth::sessionEnded);
    route("GET", path, ok(R"({"files":[]})"));
    nexus->requestFiles("SkyrimSE", 61, &rx, QVariant(), "s");
    CHECK(waitFor([&] {
      return ended.count() == 1;
    }));
    CHECK(!nexus->getAccessManager()->oauth()->hasSession());
    QString refresh, access;
    CHECK(!GlobalSettings::nexusOAuthTokens(refresh, access));
    g_token = {};
  }
  GlobalSettings::clearNexusOAuthTokens();
  NexusOAuth::setClientIdForTest(std::nullopt);
}
// ---- the browser sign-in

struct Browser
{
  QUrl url;
  quint16 port = 0;
  QString state;
  QString challenge;
  QString redirectUri;
};

Browser openedBrowser()
{
  Browser b;
  b.url = QUrl(g_openedUrl);
  QUrlQuery q(b.url);
  b.state       = q.queryItemValue("state", QUrl::FullyDecoded);
  b.challenge   = q.queryItemValue("code_challenge", QUrl::FullyDecoded);
  b.redirectUri = q.queryItemValue("redirect_uri", QUrl::FullyDecoded);
  b.port        = static_cast<quint16>(QUrl(b.redirectUri).port());
  return b;
}

QByteArray getRequest(quint16 port, const QString& target, const QString& host = {})
{
  return QString("GET %1 HTTP/1.1\r\nHost: %2\r\n\r\n")
      .arg(target, host.isEmpty() ? QString("127.0.0.1:%1").arg(port) : host)
      .toUtf8();
}

// what the browser gets for a request to the loopback address
QByteArray visit(quint16 port, const QByteArray& request, int waitMs = 5000)
{
  QTcpSocket socket;
  socket.connectToHost("127.0.0.1", port);
  if (!waitFor(
          [&] {
            return socket.state() == QAbstractSocket::ConnectedState;
          },
          waitMs)) {
    return {};
  }
  socket.write(request);
  QByteArray all;
  waitFor(
      [&] {
        all += socket.readAll();
        return socket.state() == QAbstractSocket::UnconnectedState;
      },
      waitMs);
  return all + socket.readAll();
}

void startSignIn(NexusOAuth& o)
{
  g_openedUrl.clear();
  g_shellWorks = true;
  o.signIn();
}

void oauthSignIn()
{
  reset();
  installOAuthRoutes();
  GlobalSettings::clearNexusOAuthTokens();

  {
    // a build with no client id has no sign-in
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    CHECK(!NexusOAuth::available() && NexusOAuth::clientId().isEmpty());
    QSignalSpy finished(&o, &NexusOAuth::signInFinished);
    QSignalSpy changed(&o, &NexusOAuth::sessionChanged);
    o.signIn();
    CHECK(finished.count() == 1 && !finished[0][0].toBool());
    CHECK(finished[0][1].toString().contains("no Nexus sign-in"));
    CHECK(!o.signInActive() && !o.hasSession() && o.accessToken().isEmpty() && !o.tokenFresh());
    int called = 0;
    o.ensureFreshToken([&](bool ok, const QString& m) {
      ++called;
      CHECK(!ok && m == "Not signed in to Nexus.");
    });
    o.ensureFreshToken({});
    CHECK(called == 1);
    o.cancelSignIn();
    o.signOut();
    CHECK(changed.count() == 1);
    pump(50);
    CHECK(g_revokeBodies.empty() && g_tokenBodies.empty());
  }

  NexusOAuth::setClientIdForTest(QString("mo2r-test"));
  CHECK(NexusOAuth::available() && NexusOAuth::clientId() == "mo2r-test");
  g_token.body = tokenJson("AT1", "RT1", 3600);
  {
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    QSignalSpy progress(&o, &NexusOAuth::signInProgress);
    QSignalSpy finished(&o, &NexusOAuth::signInFinished);
    QSignalSpy changed(&o, &NexusOAuth::sessionChanged);
    g_shellCalls = 0;
    startSignIn(o);
    CHECK(o.signInActive() && g_shellCalls == 1 && progress.count() == 2);
    const Browser b = openedBrowser();
    CHECK(g_openedUrl.startsWith(core::AuthorizeUrl));
    const QUrlQuery q(b.url);
    CHECK(q.queryItemValue("client_id") == "mo2r-test" && q.queryItemValue("response_type") == "code");
    CHECK(q.queryItemValue("code_challenge_method") == "S256");
    CHECK(b.redirectUri == QString("http://127.0.0.1:%1").arg(b.port) && b.port != 0);
    // started once: a second try while it waits does nothing
    o.signIn();
    CHECK(g_shellCalls == 1);

    // what isn't the redirect is refused, and the sign-in goes on waiting
    CHECK(visit(b.port, getRequest(b.port, "/favicon.ico")).startsWith("HTTP/1.1 404"));
    CHECK(visit(b.port, "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n").startsWith("HTTP/1.1 400"));
    const QByteArray wrongState = visit(b.port, getRequest(b.port, "/?code=zzz&state=WRONG"));
    CHECK(wrongState.startsWith("HTTP/1.1 400") && wrongState.contains("Sign-in refused"));
    CHECK(visit(b.port, getRequest(b.port, "/?code=zzz&state=" + b.state, "evil.example")).startsWith("HTTP/1.1 400"));
    CHECK(o.signInActive() && finished.count() == 0);
    CHECK(kit::logHas("an answer that wasn't for this sign-in was refused"));

    // a connection that has sent nothing yet (a browser's preconnect) is closed when the answer comes
    QTcpSocket idle;
    idle.connectToHost("127.0.0.1", b.port);
    CHECK(waitFor([&] {
      return idle.state() == QAbstractSocket::ConnectedState;
    }));
    pump(50);
    // the request comes in pieces
    QTcpSocket part;
    part.connectToHost("127.0.0.1", b.port);
    CHECK(waitFor([&] {
      return part.state() == QAbstractSocket::ConnectedState;
    }));
    part.write(QString("GET /?code=GOODCODE&state=%1").arg(b.state).toUtf8());
    pump(100);
    CHECK(part.bytesAvailable() == 0 && o.signInActive());
    part.write(QString("&x=1 HTTP/1.1\r\nHost: 127.0.0.1:%1\r\n\r\n").arg(b.port).toUtf8());
    CHECK(waitFor([&] {
      return finished.count() == 1;
    }));
    CHECK(waitFor([&] {
      return part.state() == QAbstractSocket::UnconnectedState;
    }));
    const QByteArray page = part.readAll();
    CHECK(page.startsWith("HTTP/1.1 200") && page.contains("Signed in to Nexus Mods"));
    CHECK(finished[0][0].toBool() && finished[0][1].toString() == "Signed in.");
    CHECK(waitFor([&] {
      return idle.state() != QAbstractSocket::ConnectedState;
    }));
    CHECK(changed.count() == 1 && o.hasSession() && !o.signInActive());
    CHECK(o.accessToken() == "AT1" && o.tokenFresh() && o.m_refreshTimer.isActive());
    // the code went to the token endpoint with the verifier of the challenge the browser got
    CHECK(g_tokenBodies.size() == 1);
    CHECK(form(g_tokenBodies[0], "grant_type") == "authorization_code");
    CHECK(form(g_tokenBodies[0], "code") == "GOODCODE" && form(g_tokenBodies[0], "client_id") == "mo2r-test");
    CHECK(form(g_tokenBodies[0], "redirect_uri") == b.redirectUri);
    CHECK(core::challengeS256(QString::fromUtf8(form(g_tokenBodies[0], "code_verifier"))) == b.challenge);
    QString refresh, access;
    CHECK(GlobalSettings::nexusOAuthTokens(refresh, access) && refresh == "RT1");
    // nothing listens any more
    CHECK(visit(b.port, getRequest(b.port, "/?code=x&state=y"), 500).isEmpty());
    // the log has no secret
    for (const auto& line : kit::logLines()) {
      CHECK(line.find("GOODCODE") == std::string::npos && line.find("AT1") == std::string::npos);
    }
    o.signOut();
    CHECK(waitFor([&] {
      return g_revokeBodies.size() == 2;
    }));
  }

  {
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    QSignalSpy finished(&o, &NexusOAuth::signInFinished);
    // Nexus tells the browser it didn't give access
    startSignIn(o);
    Browser b = openedBrowser();
    const QByteArray denied = visit(b.port, getRequest(b.port, "/?error=access_denied&state=" + b.state));
    CHECK(denied.startsWith("HTTP/1.1 200") && denied.contains("Not signed in"));
    CHECK(finished.count() == 1 && !finished[0][0].toBool());
    CHECK(finished[0][1].toString() == "Access wasn't allowed on Nexus.");
    CHECK(!o.signInActive());
    startSignIn(o);
    b = openedBrowser();
    visit(b.port, getRequest(b.port, "/?error=server_error&error_description=it%20broke&state=" + b.state));
    CHECK(finished.count() == 2);
    CHECK(finished[1][1].toString() == "Nexus answered: server_error: it broke");

    // the token endpoint's answers to the code
    struct Case
    {
      int status;
      QByteArray body;
      bool cut;
      const char* expect;
    };
    const Case cases[] = {
        {200, "", true, "Nexus didn't give access:"},
        {400, R"({"error":"invalid_grant","error_description":"bad code"})", false, "invalid_grant: bad code"},
        {502, "<html>bad gateway</html>", false, "HTTP code 502"},
        {200, R"({"access_token":"onlyaccess"})", false, "Nexus gave no refresh token"},
        {200, R"({"foo":1})", false, "invalid_response"},
        {200, "garbage", false, "invalid_response"}};
    int expected = 2;
    for (const auto& c : cases) {
      g_token.status = c.status;
      g_token.body   = c.body;
      g_token.cut    = c.cut;
      startSignIn(o);
      b = openedBrowser();
      visit(b.port, getRequest(b.port, "/?code=THECODE&state=" + b.state));
      CHECK(waitFor([&] {
        return finished.count() == expected + 1;
      }));
      ++expected;
      CHECK(finished.count() == expected && !finished[expected - 1][0].toBool());
      CHECK(finished[expected - 1][1].toString().contains(c.expect));
      CHECK(!o.hasSession() && !o.signInActive());
      for (const auto& line : kit::logLines()) {
        CHECK(line.find("THECODE") == std::string::npos && line.find("onlyaccess") == std::string::npos);
      }
    }
    g_token = {};
    g_token.body = tokenJson("AT1", "RT1", 3600);

    // cancelled while waiting for the browser, and while waiting for the tokens
    startSignIn(o);
    b = openedBrowser();
    o.cancelSignIn();
    CHECK(finished.count() == expected + 1 && finished[expected][1].toString() == "Cancelled.");
    CHECK(!o.signInActive() && visit(b.port, getRequest(b.port, "/"), 500).isEmpty());
    ++expected;
    g_token.silent = true;
    startSignIn(o);
    b = openedBrowser();
    visit(b.port, getRequest(b.port, "/?code=C&state=" + b.state));
    CHECK(o.signInActive());
    o.cancelSignIn();
    CHECK(finished.count() == expected + 1 && finished[expected][1].toString() == "Cancelled.");
    CHECK(!o.signInActive());
    ++expected;
    g_token.silent = false;

    // nobody answers
    startSignIn(o);
    o.m_signInTimeout.setInterval(1);
    o.m_signInTimeout.start();
    CHECK(waitFor([&] {
      return finished.count() == expected + 1;
    }));
    CHECK(finished[expected][1].toString().contains("No answer from the browser"));
    CHECK(kit::logHas("got no answer"));
    o.m_signInTimeout.setInterval(std::chrono::seconds(core::SignInTimeoutSeconds));
    ++expected;

    // the browser can't be opened
    g_shellWorks = false;
    g_openedUrl.clear();
    o.signIn();
    CHECK(finished.count() == expected + 1 && finished[expected][1].toString() == "The browser couldn't be opened.");
    CHECK(!o.signInActive());
    g_shellWorks = true;
    ++expected;
  }

  {
    // more connections than a browser opens are refused, silent ones don't stay, and a sign-in
    // that is still waiting when the object goes is cleaned up
    auto am       = std::make_unique<NXMAccessManager>(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am->oauth();
    startSignIn(o);
    const Browser b = openedBrowser();
    std::vector<std::unique_ptr<QTcpSocket>> sockets;
    for (int i = 0; i < 9; ++i) {
      sockets.push_back(std::make_unique<QTcpSocket>());
      sockets.back()->connectToHost("127.0.0.1", b.port);
      if (i < 8) {
        CHECK(waitFor([&] {
          return sockets.back()->state() == QAbstractSocket::ConnectedState;
        }));
        pump(10);
      }
    }
    // the ninth is turned away
    CHECK(waitFor([&] {
      pump(10);
      return sockets[8]->state() == QAbstractSocket::UnconnectedState;
    }));
    CHECK(sockets[0]->state() == QAbstractSocket::ConnectedState);
    // after fifteen seconds without a word, they close
    CHECK(waitFor(
        [&] {
          return sockets[0]->state() != QAbstractSocket::ConnectedState;
        },
        20000));
    // a connection that sends something is kept as long as it is read
    sockets.push_back(std::make_unique<QTcpSocket>());
    sockets.back()->connectToHost("127.0.0.1", b.port);
    CHECK(waitFor([&] {
      return sockets.back()->state() == QAbstractSocket::ConnectedState;
    }));
    pump(50);
    am.reset();
    CHECK(waitFor([&] {
      return sockets.back()->state() != QAbstractSocket::ConnectedState;
    }));
  }
  NexusOAuth::setClientIdForTest(std::nullopt);
  GlobalSettings::clearNexusOAuthTokens();
}
// ---- the refresh and the sign-out

void oauthRefresh()
{
  reset();
  installOAuthRoutes();
  NexusOAuth::setClientIdForTest(QString("mo2r-test"));
  GlobalSettings::clearNexusOAuthTokens();
  std::vector<std::pair<bool, QString>> answers;
  const NexusOAuth::TokenCallback record = [&answers](bool ok, const QString& m) {
    answers.push_back({ok, m});
  };

  {
    // no session
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    am.oauth()->ensureFreshToken(record);
    CHECK(answers.size() == 1 && !answers[0].first && answers[0].second == "Not signed in to Nexus.");
  }
  {
    // a token that is good: no request, the refresh is set for later (once)
    storeSession("R1", "A1", 3600);
    answers.clear();
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    CHECK(o.hasSession() && o.tokenFresh() && o.accessToken() == "A1");
    o.ensureFreshToken(record);
    o.ensureFreshToken(record);
    o.ensureFreshToken({});
    CHECK(answers.size() == 2 && answers[0].first && answers[1].first);
    CHECK(o.m_refreshTimer.isActive() && g_tokenBodies.empty());
    // the refresh goes ahead of the expiry: the timer starts it
    g_token.body = tokenJson("A2", "R2", 3600);
    o.m_refreshTimer.start(1);
    CHECK(waitFor([&] {
      return !g_tokenBodies.empty() && !o.m_refresh;
    }));
    CHECK(o.accessToken() == "A2");
    // a generation that is no longer the token's leaves it
    const quint64 generation = o.tokenGeneration();
    o.invalidateAccessToken(generation - 1);
    CHECK(o.accessToken() == "A2");
    o.invalidateAccessToken(generation);
    CHECK(o.accessToken().isEmpty() && !o.tokenFresh());
    // the timer with the session gone does nothing
    o.signOut();
    g_tokenBodies.clear();
    o.m_refreshTimer.start(1);
    pump(100);
    CHECK(g_tokenBodies.empty());
  }
  {
    // a token that is about to expire: one refresh for everyone who asks
    storeSession("R1", "A1", 5);
    answers.clear();
    g_tokenBodies.clear();
    g_token.body = tokenJson("B1", "R9", 3600);
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    CHECK(o.hasSession() && !o.tokenFresh() && o.accessToken().isEmpty());
    const quint64 before = o.tokenGeneration();
    o.ensureFreshToken(record);
    o.ensureFreshToken(record);
    o.ensureFreshToken({});
    CHECK(waitFor([&] {
      return answers.size() == 2;
    }));
    CHECK(answers[0].first && answers[1].first && g_tokenBodies.size() == 1);
    CHECK(o.accessToken() == "B1" && o.tokenGeneration() == before + 1);
    QString refresh, access;
    CHECK(GlobalSettings::nexusOAuthTokens(refresh, access) && refresh == "R9");
  }
  {
    // no answer from Nexus: the session stays, and the next try waits (30 s, doubling, 15 minutes at most)
    storeSession("R1", "A1", 5);
    answers.clear();
    g_tokenBodies.clear();
    g_token.cut = true;
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    QSignalSpy ended(&o, &NexusOAuth::sessionEnded);
    o.ensureFreshToken(record);
    CHECK(waitFor([&] {
      return answers.size() == 1;
    }));
    CHECK(!answers[0].first && answers[0].second.contains("Couldn't reach Nexus to renew the sign-in"));
    CHECK(o.m_refreshBackoffSeconds == 30 && o.m_refreshTimer.isActive() && o.hasSession());
    // asked again within the wait: told, nothing sent
    o.ensureFreshToken(record);
    o.ensureFreshToken({});
    CHECK(answers.size() == 2 && !answers[1].first && answers[1].second.contains("trying again at"));
    CHECK(g_tokenBodies.size() == 1);
    // the wait is over, and it fails again: twice as long
    o.m_refreshRetryAt = QDateTime::currentDateTimeUtc().addSecs(-1);
    o.ensureFreshToken(record);
    CHECK(waitFor([&] {
      return answers.size() == 3;
    }));
    CHECK(o.m_refreshBackoffSeconds == 60 && g_tokenBodies.size() == 2);
    o.m_refreshBackoffSeconds = 800;
    o.m_refreshRetryAt        = QDateTime::currentDateTimeUtc().addSecs(-1);
    o.ensureFreshToken(record);
    CHECK(waitFor([&] {
      return answers.size() == 4;
    }));
    CHECK(o.m_refreshBackoffSeconds == 900);
    // Nexus answers again: the wait is forgotten
    g_token.cut  = false;
    g_token.body = tokenJson("C1", "", 3600);
    o.m_refreshRetryAt = QDateTime::currentDateTimeUtc().addSecs(-1);
    o.ensureFreshToken(record);
    CHECK(waitFor([&] {
      return answers.size() == 5;
    }));
    CHECK(answers[4].first && o.m_refreshBackoffSeconds == 0 && !o.m_refreshRetryAt.isValid());
    CHECK(ended.count() == 0);
  }
  {
    // Nexus refuses the refresh token: the session ends
    struct Case
    {
      int status;
      QByteArray body;
      bool ends;
      const char* expect;
    };
    const Case cases[] = {
        {400, R"({"error":"invalid_grant"})", true, "Nexus ended the sign-in"},
        {401, R"({"error":"invalid_client"})", true, "Nexus ended the sign-in"},
        {200, R"({"error":"unauthorized_client"})", true, "Nexus ended the sign-in"},
        {400, "<html>proxy</html>", false, "(400)"},
        {500, "{}", false, "(500)"},
        {200, R"({"nothing":1})", false, "(200)"},
        {503, R"({"error":"temporarily_unavailable"})", false, "(503)"}};
    for (const auto& c : cases) {
      storeSession("R1", "A1", 5);
      answers.clear();
      g_token.status = c.status;
      g_token.body   = c.body;
      g_token.cut    = false;
      NXMAccessManager am(nullptr, g_settings, "2.5.2");
      NexusOAuth& o = *am.oauth();
      QSignalSpy ended(&o, &NexusOAuth::sessionEnded);
      QSignalSpy changed(&o, &NexusOAuth::sessionChanged);
      o.ensureFreshToken(record);
      CHECK(waitFor([&] {
        return answers.size() == 1;
      }));
      CHECK(!answers[0].first && answers[0].second.contains(c.expect));
      CHECK((ended.count() == 1) == c.ends && (changed.count() == 1) == c.ends);
      CHECK(o.hasSession() == !c.ends);
      QString refresh, access;
      CHECK(GlobalSettings::nexusOAuthTokens(refresh, access) == !c.ends);
      CHECK((o.m_refreshBackoffSeconds == 30) == !c.ends);
    }
    g_token = {};
  }
  {
    // an access token that can't be read is dropped, the session stays
    GlobalSettings::setNexusOAuthTokens("R5", "not a packed token");
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    CHECK(am.oauth()->hasSession() && am.oauth()->accessToken().isEmpty());
  }
  {
    // the sign-out: both tokens are revoked at Nexus and go from here at once
    storeSession("R1", "A1", 3600);
    g_revokeBodies.clear();
    answers.clear();
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    QSignalSpy changed(&o, &NexusOAuth::sessionChanged);
    o.signOut();
    CHECK(!o.hasSession() && o.accessToken().isEmpty() && changed.count() == 1);
    QString refresh, access;
    CHECK(!GlobalSettings::nexusOAuthTokens(refresh, access));
    CHECK(waitFor([&] {
      return g_revokeBodies.size() == 2;
    }));
    for (const auto& body : g_revokeBodies) {
      const bool refreshToken = form(body, "token_type_hint") == "refresh_token";
      CHECK(form(body, "token") == (refreshToken ? "R1" : "A1"));
      CHECK(refreshToken || form(body, "token_type_hint") == "access_token");
      CHECK(form(body, "client_id") == "mo2r-test");
    }
    CHECK(form(g_revokeBodies[0], "token_type_hint") != form(g_revokeBodies[1], "token_type_hint"));
    pump(100);
  }
  {
    // only a refresh token, a refresh still going and a sign-in still waiting
    GlobalSettings::setNexusOAuthTokens("R7", "");
    g_revokeBodies.clear();
    answers.clear();
    g_token.silent = true;
    g_tokenBodies.clear();
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    NexusOAuth& o = *am.oauth();
    o.ensureFreshToken(record);
    CHECK(waitFor([&] {
      return g_tokenBodies.size() == 1;
    }));
    startSignIn(o);
    QSignalSpy finished(&o, &NexusOAuth::signInFinished);
    CHECK(o.signInActive());
    o.signOut();
    CHECK(answers.size() == 1 && !answers[0].first && answers[0].second == "Signed out of Nexus.");
    CHECK(finished.count() == 1 && finished[0][1].toString() == "Cancelled.");
    CHECK(waitFor([&] {
      return g_revokeBodies.size() == 1;
    }));
    CHECK(form(g_revokeBodies[0], "token") == "R7");
    pump(100);
    g_token.silent = false;
  }
  NexusOAuth::setClientIdForTest(std::nullopt);
  GlobalSettings::clearNexusOAuthTokens();
}
// ---- the access manager

void accessManagerBasics()
{
  reset();
  {
    // no settings, so no cookie jar of its own
    NXMAccessManager am(nullptr, nullptr, "2.5.2");
    CHECK(am.MOVersion() == "2.5.2");
    am.clearCookies();
    CHECK(kit::logHas("failed to clear cookies"));
    am.setTopLevelWidget(nullptr);
    QWidget w;
    am.setTopLevelWidget(&w);

    // the user agent
    const QString agent = am.userAgent("module");
    CHECK(agent.startsWith("MO2-Revamped/1.2.3-test (based on Mod Organizer 2.5.2; Windows_NT "));
    CHECK(agent.contains("; module: module; x64) Qt/"));
    CHECK(!am.userAgent().contains("module:"));

    // nxm links go to the download manager and the reply is empty
    QSignalSpy links(&am, &NXMAccessManager::requestNXMDownload);
    QNetworkReply* r1 = am.get(QNetworkRequest(QUrl("nxm://skyrimspecialedition/mods/1/files/2?key=k&expires=1&user_id=3")));
    CHECK(links.count() == 1 && links[0][0].toString() == "nxm://skyrimspecialedition/mods/1/files/2?key=k&expires=1&user_id=3");
    CHECK(waitFor([&] {
      return r1->isFinished();
    }));
    CHECK(r1->error() != QNetworkReply::NoError);
    QNetworkReply* r2 = am.post(QNetworkRequest(QUrl("nxm://skyrimspecialedition/mods/1")), QByteArray("x"));
    QNetworkReply* r3 = am.deleteResource(QNetworkRequest(QUrl("nxm://skyrimspecialedition/mods/1")));
    CHECK(links.count() == 1);
    CHECK(waitFor([&] {
      return r2->isFinished() && r3->isFinished();
    }));
    // a normal address goes where it says
    route("GET", "/plain", ok("hello"));
    QNetworkReply* r4 = am.get(QNetworkRequest(QUrl(g_server->base() + "/plain")));
    CHECK(waitFor([&] {
      return r4->isFinished();
    }));
    CHECK(r4->readAll() == "hello");
    for (auto* r : {r1, r2, r3, r4}) {
      r->deleteLater();
    }
  }
  {
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    am.clearCookies();
    CHECK(qobject_cast<PersistentCookieJar*>(am.cookieJar()) != nullptr);
    // the linked account is applied without a check
    QSignalSpy got(&am, &NXMAccessManager::credentialsReceived);
    am.setLinkedAccount(account(true));
    CHECK(am.validated() && got.count() == 1);
    am.clearApiKey();
    CHECK(!am.validated() && got.count() == 2 && !got[1][0].value<APIUserAccount>().isValid());
    CHECK(!am.validateAttempted() && !am.validateWaiting());
    am.refuseValidation();
    CHECK(am.validateAttempted());
  }
}

struct Check
{
  QSignalSpy* ok  = nullptr;
  QSignalSpy* bad = nullptr;
  QSignalSpy* got = nullptr;
};

// runs a check of the API key against the stand-in until it ends
void runCheck(NXMAccessManager& am, const QString& key, int& okCount, QString& message, bool force = true)
{
  QSignalSpy ok(&am, &NXMAccessManager::validateSuccessful);
  QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
  am.apiCheck(key, force);
  waitFor([&] {
    return ok.count() + bad.count() > 0;
  });
  okCount = ok.count();
  message = bad.count() ? bad[0][0].toString() : QString();
}

void apiKeyValidation()
{
  reset();
  const QByteArray validate = "/v1/users/validate";
  g_settings->setInstanceValue("Settings/validation_timeouts", "5 5 5");
  GlobalSettings::clearNexusApiKey();
  {
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    QSignalSpy got(&am, &NXMAccessManager::credentialsReceived);
    route("GET", validate,
          answer(200, R"({"user_id":42,"key":"key123","name":"tester","is_premium":true,"email":"x@y"})", rl(1500, 60)));
    int ok = 0;
    QString msg;
    runCheck(am, "key123", ok, msg);
    CHECK(ok == 1 && msg.isEmpty() && am.validated());
    CHECK(got.count() == 1);
    const auto user = got[0][0].value<APIUserAccount>();
    CHECK(user.id() == "42" && user.name() == "tester" && user.apiKey() == "key123");
    CHECK(user.type() == APIUserAccountTypes::Premium && !user.isOAuth());
    CHECK(user.limits().remainingDailyRequests == 1500 && user.limits().remainingHourlyRequests == 60);
    const Req* r = g_server->last("GET", validate);
    CHECK(header(r, "apikey", "key123") && header(r, "application-name", "MO2 Revamped"));
    CHECK(r && r->header("user-agent").startsWith("MO2-Revamped/"));
    // checked already: said so, nothing sent; forced: sent again
    QSignalSpy again(&am, &NXMAccessManager::validateSuccessful);
    am.apiCheck("key123");
    CHECK(again.count() == 1 && !again[0][0].toBool() && g_server->hits("GET", validate) == 1);
    runCheck(am, "key123", ok, msg);
    CHECK(g_server->hits("GET", validate) == 2);
    // a check that is running isn't started again
    route("GET", validate, silent());
    am.apiCheck("key123", true);
    kit::logLines().clear();
    am.apiCheck("key123", true);
    CHECK(waitFor([&] {
      return g_server->hits("GET", validate) == 3;
    }));
    pump(50);
    CHECK(g_server->hits("GET", validate) == 3);
    CHECK(am.validateWaiting() && !am.validated());
    am.m_validator.start("other", NexusKeyValidator::Retry);
    CHECK(kit::logHas("trying to start while ongoing"));
    // the attempts, as the progress dialog sees them
    CHECK(am.m_validator.currentAttempt() != nullptr && am.m_validator.lastAttempt() == nullptr);
    CHECK(am.m_validator.currentAttempt()->timeout() == std::chrono::seconds(5));
    CHECK(am.m_validator.currentAttempt()->elapsed().isValid());
    am.setTopLevelWidget(nullptr);
    CHECK(!am.validateWaiting() && !am.validateAttempted());
    CHECK(am.m_validator.lastAttempt() != nullptr && am.m_validator.lastAttempt()->result() == ValidationAttempt::Cancelled);
  }

  {
    // with no settings the attempts have their own waits (10, 15 and 20 s)
    NXMAccessManager am(nullptr, nullptr, "2.5.2");
    route("GET", validate, silent());
    g_server->clear();
    am.apiCheck("k", true);
    CHECK(am.m_validator.currentAttempt() && am.m_validator.currentAttempt()->timeout() == std::chrono::seconds(10));
    CHECK(waitFor([&] {
      return g_server->hits("GET", validate) == 1;
    }));
    am.m_validator.cancel();
    route("GET", validate, ok(R"({"user_id":3,"key":"k","name":"n"})"));
    int okCount = 0;
    QString msg;
    runCheck(am, "k", okCount, msg);
    CHECK(okCount == 1);
  }
  {
    // the progress dialog shows while it checks, follows the window it is given, and shows again for the next check
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, silent());
    g_server->clear();
    am.apiCheck("k", true);
    CHECK(waitFor([&] {
      return g_server->hits("GET", validate) == 1;
    }));
    CHECK(!am.validated() && am.m_ProgressDialog != nullptr);
    QWidget window;
    am.setTopLevelWidget(&window);
    CHECK(am.m_ProgressDialog->parentWidget() == &window);
    route("GET", validate, answer(401, "{}"));
    am.m_validator.cancel();
    am.apiCheck("k", true);
    CHECK(waitFor([&] {
      return am.validateAttempted();
    }));
    CHECK(am.m_ProgressDialog != nullptr);
    am.setTopLevelWidget(nullptr);
  }

  struct Case
  {
    int status;
    QByteArray body;
    bool hard;
    int hits;
    const char* expect;
  };
  const Case cases[] = {
      {401, R"({"message":"Please provide a valid API Key"})", true, 1, "Nexus refused the API key"},
      {403, R"({"message":"forbidden"})", true, 1, "(403)"},
      {403, "<html>blocked</html>", false, 3, "403"},
      {500, R"({"message":"Server melted"})", false, 3, "Server melted"},
      {500, "", false, 3, "(500)"},
      {200, "<html>not json", true, 1, "Invalid JSON"},
      {200, R"({"name":"x"})", true, 1, "Bad response"},
      {200, R"({"user_id":1,"key":"","name":"x"})", true, 1, "API key is empty"},
      {200, "{}", true, 1, "Bad response"}};
  for (const auto& c : cases) {
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, answer(c.status, c.body, rl()));
    g_server->clear();
    QSignalSpy attempts(&am, &NXMAccessManager::validateFailed);
    int ok = 0;
    QString msg;
    runCheck(am, "badkey", ok, msg);
    CHECK(ok == 0 && !msg.isEmpty() && msg.contains(c.expect));
    CHECK(g_server->hits("GET", validate) == c.hits);
    CHECK(am.validateAttempted() && !am.validated() && !am.validateWaiting());
    if (c.hits == 1) {
      CHECK(am.m_validator.lastAttempt() && am.m_validator.lastAttempt()->httpStatus() == c.status);
    }
    am.setTopLevelWidget(nullptr);
  }
  {
    // an answer that isn't one: the connection is cut; each attempt is told
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, cut());
    int ok = 0;
    QString msg;
    runCheck(am, "k", ok, msg);
    CHECK(ok == 0 && !msg.isEmpty());
    CHECK(am.m_validator.lastAttempt() && am.m_validator.lastAttempt()->httpStatus() == 0);
    am.setTopLevelWidget(nullptr);
  }
  {
    // one try only
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, answer(500, "{}"));
    g_server->clear();
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    am.m_validator.start("k", NexusKeyValidator::OneShot);
    CHECK(waitFor([&] {
      return bad.count() == 1;
    }));
    CHECK(g_server->hits("GET", validate) == 1);
    am.setTopLevelWidget(nullptr);
  }
  {
    // Zero timeout can expire before a packet is sent. Count completed
    // attempts directly and verify that no request stays active.
    g_settings->setInstanceValue("Settings/validation_timeouts", "0 0 0");
    int completed = 0;
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    const auto notify = am.m_validator.attemptFinished;
    am.m_validator.attemptFinished = [&](const ValidationAttempt& attempt) {
      ++completed;
      CHECK(!attempt.running() && attempt.result() == ValidationAttempt::SoftError);
      if (notify) {
        notify(attempt);
      }
    };
    route("GET", validate, silent());
    int ok = 0;
    QString msg;
    runCheck(am, "k", ok, msg);
    CHECK(ok == 0 && msg == "Timed out");
    CHECK(completed == 3 && !am.m_validator.isActive());
    am.setTopLevelWidget(nullptr);
  }
  {
    // Give each request time to reach the local server. An immediate abort
    // can otherwise cancel the transfer before it ever leaves Qt's queue.
    g_settings->setInstanceValue("Settings/validation_timeouts", "1 1 1");
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, silent());
    g_server->clear();
    int ok = 0;
    QString msg;
    runCheck(am, "k", ok, msg);
    CHECK(ok == 0 && msg == "Timed out");
    CHECK(am.m_validator.lastAttempt() && !am.m_validator.lastAttempt()->running());
    CHECK(waitFor([&] {
      return g_server->hits("GET", validate) == 3;
    }));
    am.setTopLevelWidget(nullptr);
    g_settings->setInstanceValue("Settings/validation_timeouts", "5 5 5");
  }
  {
    // something in between answers with its own certificate
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, silent());
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    am.apiCheck("k", true);
    CHECK(waitFor([&] {
      return !am.findChildren<QNetworkReply*>().isEmpty() && g_server->hits("GET", validate) >= 1;
    }));
    const auto replies = am.findChildren<QNetworkReply*>();
    emit replies.first()->sslErrors({QSslError(QSslError::SelfSignedCertificate)});
    CHECK(bad.count() == 1 && bad[0][0].toString().contains("secure connection to Nexus was intercepted"));
    CHECK(kit::logHas("nexus: ssl errors"));
    am.setTopLevelWidget(nullptr);
  }
  {
    // cancelled while waiting: it ends quietly, and can start again
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", validate, silent());
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    am.apiCheck("k", true);
    CHECK(waitFor([&] {
      return g_server->hits("GET", validate) >= 1;
    }));
    am.m_validator.cancel();
    pump(100);
    CHECK(bad.count() == 0 && !am.validateAttempted() && !am.validateWaiting());
    am.m_validator.cancel();
    route("GET", validate, ok(R"({"user_id":1,"key":"k","name":"n"})"));
    int okCount = 0;
    QString msg;
    runCheck(am, "k", okCount, msg);
    CHECK(okCount == 1);
    am.setTopLevelWidget(nullptr);
  }
  {
    // offline: nothing is sent
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    g_server->clear();
    g_settings->network().setOfflineMode(true);
    am.apiCheck("k", true);
    CHECK(!am.validateAttempted() && g_server->seen.empty());
    CHECK(am.startStoredCheck() == false);
    g_settings->network().setOfflineMode(false);
  }
  {
    // what is stored: an API key, or nothing
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    CHECK(!am.startStoredCheck());
    CHECK(GlobalSettings::setNexusApiKey("stored-key"));
    route("GET", validate, ok(R"({"user_id":7,"key":"stored-key","name":"stored"})"));
    QSignalSpy good(&am, &NXMAccessManager::validateSuccessful);
    CHECK(am.startStoredCheck(true));
    CHECK(waitFor([&] {
      return good.count() == 1;
    }));
    CHECK(header(g_server->last("GET", validate), "apikey", "stored-key"));
    CHECK(am.startStoredCheck());
    CHECK(good.count() == 2 && !good[1][0].toBool());
    GlobalSettings::clearNexusApiKey();
  }
}

void oauthValidation()
{
  reset();
  installOAuthRoutes();
  NexusOAuth::setClientIdForTest(QString("mo2r-test"));
  g_settings->setInstanceValue("Settings/validation_timeouts", "5 5 5");
  g_userInfo       = R"({"sub":"u-77","name":"Nex","membership_roles":["premium"]})";
  g_userInfoStatus = 200;
  const QByteArray validate = "/v1/users/validate";

  {
    // a good token: the user comes from the userinfo endpoint
    storeSession("R1", "A1", 3600);
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    QSignalSpy got(&am, &NXMAccessManager::credentialsReceived);
    QSignalSpy ok(&am, &NXMAccessManager::validateSuccessful);
    CHECK(am.startStoredCheck(true));
    CHECK(waitFor([&] {
      return ok.count() == 1;
    }));
    const auto user = got[0][0].value<APIUserAccount>();
    CHECK(user.isOAuth() && user.id() == "u-77" && user.name() == "Nex" && user.type() == APIUserAccountTypes::Premium);
    CHECK(header(g_server->last("GET", "/oauth/userinfo"), "authorization", "Bearer A1"));
    // already valid: said so; one that is running isn't started again
    CHECK(am.startStoredCheck());
    CHECK(ok.count() == 2 && !ok[1][0].toBool());
    // the check of an account that is Valid and forced goes again
    CHECK(am.startStoredCheck(true));
    CHECK(waitFor([&] {
      return ok.count() == 3;
    }));
    g_userInfoStatus = 200;
    g_userInfo       = R"({"sub":"u-78","name":"Reg","membership_roles":["supporter"]})";
    am.setTopLevelWidget(nullptr);
    am.m_validationState = NXMAccessManager::NotChecked;
    CHECK(am.startStoredCheck());
    CHECK(waitFor([&] {
      return ok.count() == 4;
    }));
    CHECK(got.last()[0].value<APIUserAccount>().type() == APIUserAccountTypes::Regular);
    // a check that is running isn't started again
    g_userInfoStatus = 200;
    route("GET", "/oauth/userinfo", silent());
    am.m_validationState = NXMAccessManager::NotChecked;
    CHECK(am.startStoredCheck());
    CHECK(waitFor([&] {
      return g_server->hits("GET", "/oauth/userinfo") >= 4;
    }));
    kit::logLines().clear();
    CHECK(am.startStoredCheck());
    am.m_validator.startOAuth(NexusKeyValidator::Retry);
    CHECK(kit::logHas("trying to start while ongoing"));
    am.setTopLevelWidget(nullptr);
    installOAuthRoutes();
  }
  {
    // a check while the progress dialog is up shows it again
    storeSession("R1", "A1", 3600);
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", "/oauth/userinfo", silent());
    g_server->clear();
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return g_server->hits("GET", "/oauth/userinfo") == 1;
    }));
    CHECK(!am.validated() && am.m_ProgressDialog != nullptr);
    am.m_validator.cancel();
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return g_server->hits("GET", "/oauth/userinfo") == 2;
    }));
    am.setTopLevelWidget(nullptr);
    installOAuthRoutes();
  }
  {
    // offline: nothing is sent
    storeSession("R1", "A1", 3600);
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    g_server->clear();
    g_settings->network().setOfflineMode(true);
    CHECK(am.startStoredCheck(true));
    CHECK(g_server->seen.empty() && !am.validateAttempted());
    g_settings->network().setOfflineMode(false);
  }
  {
    // 401: the token is dropped and renewed, and the next try goes through
    storeSession("R1", "A1", 3600);
    g_token.body = tokenJson("A2", "R2");
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    int calls = 0;
    route("GET", "/oauth/userinfo", [&calls](QTcpSocket* s, const Req&) {
      if (++calls == 1) {
        Server::json(s, 401, R"({"error":"invalid_token"})");
      } else {
        Server::json(s, 200, g_userInfo);
      }
    });
    QSignalSpy ok(&am, &NXMAccessManager::validateSuccessful);
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return ok.count() == 1;
    }));
    CHECK(calls == 2 && g_tokenBodies.size() == 1);
    CHECK(header(g_server->last("GET", "/oauth/userinfo"), "authorization", "Bearer A2"));
    am.setTopLevelWidget(nullptr);
  }
  struct Case
  {
    int status;
    QByteArray body;
    int hits;
    const char* expect;
  };
  const Case cases[] = {{403, R"({"error":"forbidden"})", 1, "Nexus refused the sign-in"},
                        {500, "oops", 3, "(500)"},
                        {200, "{}", 1, "Bad response"},
                        {403, "<html>blocked</html>", 3, "403"}};
  for (const auto& c : cases) {
    storeSession("R1", "A1", 3600);
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    g_server->clear();
    route("GET", "/oauth/userinfo", answer(c.status, c.body));
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return bad.count() == 1;
    }));
    CHECK(bad[0][0].toString().contains(c.expect));
    CHECK(g_server->hits("GET", "/oauth/userinfo") == c.hits);
    am.setTopLevelWidget(nullptr);
  }
  {
    // cut off: no answer at all
    storeSession("R1", "A1", 3600);
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    route("GET", "/oauth/userinfo", cut());
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return bad.count() == 1;
    }));
    am.setTopLevelWidget(nullptr);
  }
  {
    // Nexus ends the session while the check waits for a token: the check fails, signed out; a
    // stored API key takes over
    storeSession("R1", "A1", 5);
    CHECK(GlobalSettings::setNexusApiKey("fallback-key"));
    g_token.status = 400;
    g_token.body   = R"({"error":"invalid_grant"})";
    route("GET", validate, ok(R"({"user_id":9,"key":"fallback-key","name":"fb"})"));
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    QSignalSpy got(&am, &NXMAccessManager::credentialsReceived);
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return g_server->hits("GET", validate) == 1;
    }));
    CHECK(waitFor([&] {
      return got.count() >= 2;
    }));
    CHECK(bad.count() == 1 && bad[0][0].toString().contains("Nexus ended the sign-in"));
    CHECK(!am.oauth()->hasSession());
    GlobalSettings::clearNexusApiKey();
    am.setTopLevelWidget(nullptr);
    g_token = {};
  }
  {
    // cancelled while a token is being renewed: the late answer is ignored
    storeSession("R1", "A1", 5);
    g_tokenBodies.clear();
    g_token.silent = true;
    NXMAccessManager am(nullptr, g_settings, "2.5.2");
    QSignalSpy bad(&am, &NXMAccessManager::validateFailed);
    am.startStoredCheck(true);
    CHECK(waitFor([&] {
      return g_tokenBodies.size() == 1;
    }));
    CHECK(am.validateWaiting());
    g_server->clear();
    am.m_validator.cancel();
    CHECK(!am.validateWaiting() && !am.validateAttempted());
    CHECK(g_server->hits("GET", "/oauth/userinfo") == 0);
    // now Nexus answers
    for (auto& s : g_server->held) {
      if (s) {
        Server::json(s, 200, tokenJson("A9", "R9"));
      }
    }
    g_server->held.clear();
    pump(300);
    CHECK(g_server->hits("GET", "/oauth/userinfo") == 0 && bad.count() == 0);
    g_token = {};
    // one try only
    installOAuthRoutes();
    g_token.body = tokenJson("A9", "R9");
    g_server->clear();
    am.m_validator.startOAuth(NexusKeyValidator::OneShot);
    CHECK(waitFor([&] {
      return g_server->hits("GET", "/oauth/userinfo") == 1;
    }));
    am.setTopLevelWidget(nullptr);
  }
  NexusOAuth::setClientIdForTest(std::nullopt);
  GlobalSettings::clearNexusOAuthTokens();
}
// ---- the SSO sign-in

void ssoLogin()
{
  reset();
  using L = NexusSSOLogin;
  CHECK(L::stateToString(L::ConnectingToSSO, "") == "Connecting to Nexus...");
  CHECK(L::stateToString(L::WaitingForToken, "") == "Waiting for Nexus...");
  CHECK(L::stateToString(L::WaitingForBrowser, "").startsWith("Opened Nexus in browser.\n"));
  CHECK(L::stateToString(L::Finished, "") == "Finished.");
  CHECK(L::stateToString(L::Timeout, "").startsWith("No answer from Nexus.\n"));
  CHECK(L::stateToString(L::ClosedByRemote, "").startsWith("Nexus closed the connection.\n"));
  CHECK(L::stateToString(L::Cancelled, "") == "Cancelled.");
  CHECK(L::stateToString(L::Error, "the text") == "the text");
  CHECK(L::stateToString(L::Error, "") == QString::number(static_cast<int>(L::Error)));
  CHECK(L::stateToString(static_cast<L::States>(99), "") == "99");

  std::vector<std::pair<int, QString>> states;
  QStringList keys;
  const auto hook = [&](L& login) {
    login.stateChanged = [&](L::States s, QString e) {
      states.push_back({static_cast<int>(s), e});
    };
    login.keyChanged = [&](QString k) {
      keys.push_back(k);
    };
  };
  const auto last = [&] {
    return states.empty() ? -1 : states.back().first;
  };

  {
    // this build has no application registered at Nexus: it doesn't start
    L login;
    hook(login);
    login.start();
    CHECK(states.size() == 1 && last() == L::Error && states[0].second.contains("no Nexus SSO registration"));
    CHECK(!login.isActive());
    login.cancel();
    // no callbacks set: nothing to tell
    L bare;
    bare.start();
    bare.cancel();
  }

  SsoServer sso;
  L::setTestEndpoints(sso.url(), g_server->base() + "/sso", "mo2r-slug");
  {
    // both answers: the page opens in the browser, the key comes
    states.clear();
    keys.clear();
    sso.onMessage = [](QWebSocket* c, const QString& m) {
      const QJsonObject o = QJsonDocument::fromJson(m.toUtf8()).object();
      if (o["protocol"].toInt() == 2 && !o["id"].toString().isEmpty()) {
        c->sendTextMessage(R"({"success":true,"data":{"connection_token":"tok"}})");
        QTimer::singleShot(50, c, [c] {
          c->sendTextMessage(R"({"success":true,"data":{"api_key":"SSOKEY"}})");
        });
      }
    };
    L login;
    hook(login);
    g_openedUrl.clear();
    login.start();
    CHECK(login.isActive() && last() == L::ConnectingToSSO);
    CHECK(waitFor([&] {
      return last() == L::Finished;
    }));
    CHECK(!login.isActive() && keys == QStringList({"SSOKEY"}));
    CHECK(states[1].first == L::WaitingForToken && states[2].first == L::WaitingForBrowser);
    // the browser was sent to the page with the session's id
    const QJsonObject hello = QJsonDocument::fromJson(sso.received.last().toUtf8()).object();
    CHECK(g_openedUrl == g_server->base() + "/sso?id=" + hello["id"].toString() + "&application=mo2r-slug");
    pump(100);
    login.cancel();   // nothing running
  }
  {
    // Nexus says it can't
    states.clear();
    sso.onMessage = [](QWebSocket* c, const QString&) {
      c->sendTextMessage(R"({"success":false,"error":"nope"})");
    };
    L login;
    hook(login);
    login.start();
    CHECK(waitFor([&] {
      return last() == L::Error;
    }));
    CHECK(states.back().second == "Nexus sign-in couldn't start: nope" && !login.isActive());
  }
  {
    // Nexus closes the connection
    states.clear();
    sso.onMessage = nullptr;
    sso.onConnect = [](QWebSocket* c) {
      QTimer::singleShot(30, c, [c] {
        c->close();
      });
    };
    L login;
    hook(login);
    login.start();
    CHECK(waitFor([&] {
      return last() == L::ClosedByRemote;
    }));
    CHECK(!login.isActive());
    sso.onConnect = nullptr;
  }
  {
    // nobody answers
    states.clear();
    sso.onMessage = nullptr;
    L login;
    hook(login);
    login.start();
    CHECK(waitFor([&] { return last() == L::WaitingForToken; }));
    login.m_timeout.start(1);
    CHECK(waitFor([&] {
      return last() == L::Timeout;
    }));
    CHECK(!login.isActive());
  }
  {
    // cancelled while it waits
    states.clear();
    L login;
    hook(login);
    login.start();
    CHECK(login.isActive());
    login.cancel();
    CHECK(last() == L::Cancelled && !login.isActive());
    pump(50);
  }
  {
    // A connect that gives no signal expires once. Retry on the same object.
    states.clear();
    L stalled;
    hook(stalled);
    stalled.start();
    CHECK(QMetaObject::invokeMethod(&stalled.m_timeout, "timeout", Qt::DirectConnection));
    CHECK(!stalled.isActive() && last() == L::Error);
    CHECK(states.back().second.contains("timed out"));
    const auto count = states.size();
    CHECK(QMetaObject::invokeMethod(&stalled.m_timeout, "timeout", Qt::DirectConnection));
    emit stalled.m_socket.connected();
    emit stalled.m_socket.textMessageReceived("{}");
    CHECK(states.size() == count);
    stalled.start();
    CHECK(waitFor([&] { return last() == L::WaitingForToken; }));
    stalled.cancel();
    CHECK(last() == L::Cancelled && !stalled.isActive());
  }
  {
    // the connection can't be made: the socket says it closed
    states.clear();
    L::setTestEndpoints("ws://127.0.0.1:1", g_server->base() + "/sso", "mo2r-slug");
    L login;
    hook(login);
    login.start();
    CHECK(waitFor([&] {
      return last() == L::ClosedByRemote || last() == L::Error;
    }));
    CHECK(!login.isActive());
    // an error of the socket while it connects ends it with the socket's words; a later one says nothing
    states.clear();
    L other;
    hook(other);
    other.start();
    emit other.m_socket.errorOccurred(QAbstractSocket::ConnectionRefusedError);
    CHECK(last() == L::Error && !other.isActive());
    const auto count = states.size();
    emit other.m_socket.errorOccurred(QAbstractSocket::ConnectionRefusedError);
    CHECK(states.size() == count);
    pump(100);
    L::setTestEndpoints(sso.url(), g_server->base() + "/sso", "mo2r-slug");
  }
  {
    // a certificate that isn't Nexus': it closes and the user is told once; later errors say nothing
    states.clear();
    L login;
    hook(login);
    login.start();
    emit login.m_socket.sslErrors({QSslError(QSslError::SelfSignedCertificate), QSslError(QSslError::HostNameMismatch)});
    CHECK(last() == L::Error && states.back().second.contains("secure connection to Nexus was intercepted"));
    CHECK(!login.isActive());
    const auto count = states.size();
    emit login.m_socket.sslErrors({QSslError(QSslError::SelfSignedCertificate)});
    CHECK(states.size() == count);
    pump(50);
  }
  // back to Nexus' own addresses and no application
  L::setTestEndpoints("", "", "");
  {
    states.clear();
    L login;
    hook(login);
    login.start();
    CHECK(last() == L::Error);
  }
}

// ---- the dialogs

void progressDialog()
{
  reset();
  g_settings->setInstanceValue("Settings/validation_timeouts", "5 5");
  NXMAccessManager am(nullptr, g_settings, "2.5.2");
  NexusKeyValidator validator(g_settings, am);
  ValidationProgressDialog dlg(g_settings, validator);

  // nothing is going on
  dlg.start();
  CHECK(dlg.isVisible());
  CHECK(dlg.ui->progress->maximum() == 0 && dlg.ui->label->text() == "?");
  pump(250);

  // an attempt is waiting for Nexus
  route("GET", "/v1/users/validate", silent());
  validator.start("k", NexusKeyValidator::Retry);
  CHECK(waitFor([&] {
    return g_server->hits("GET", "/v1/users/validate") == 1;
  }));
  pump(250);
  CHECK(dlg.ui->label->text() == "Connecting to Nexus..." && dlg.ui->progress->maximum() == 5);
  // the first attempt failed, the second runs: the reason shows
  route("GET", "/v1/users/validate", answer(500, "{}"));
  g_settings->setInstanceValue("Settings/validation_timeouts", "0 5");
  validator.cancel();
  pump(50);
  NexusKeyValidator second(g_settings, am);
  ValidationProgressDialog dlg2(g_settings, second);
  second.start("k", NexusKeyValidator::Retry);
  route("GET", "/v1/users/validate", silent());
  CHECK(waitFor([&] {
    return second.lastAttempt() != nullptr && second.currentAttempt() != nullptr;
  }));
  dlg2.start();
  pump(250);
  CHECK(dlg2.ui->label->text().contains("Trying again..."));
  dlg2.stop();
  second.cancel();

  // the buttons and the window
  dlg.ui->hide->click();
  CHECK(!dlg.isVisible());
  dlg.start();
  QCloseEvent close;
  QApplication::sendEvent(&dlg, &close);
  CHECK(!close.isAccepted() && !dlg.isVisible());
  dlg.start();
  QWidget parent;
  dlg.setParentWidget(&parent);   // visible: stays so, over the new parent
  CHECK(dlg.isVisible() && dlg.parentWidget() == &parent);
  dlg.stop();
  dlg.setParentWidget(&parent);   // hidden: stays so
  CHECK(!dlg.isVisible());
  dlg.setParentWidget(nullptr);
  dlg.start();
  dlg.ui->cancel->click();
  pump(100);
  CHECK(!validator.isActive());
  dlg.stop();
  dlg.stop();
}

void fileNameDialog()
{
  QString name;
  int id = 0;
  const auto answerWith = [](int index) {
    QTimer::singleShot(300, [index] {
      auto* dialog = qobject_cast<SelectionDialog*>(QApplication::activeModalWidget());
      if (!dialog) {
        return;
      }
      const auto buttons = dialog->findChildren<QCommandLinkButton*>();
      if (index >= 0 && index < buttons.size()) {
        buttons[index]->click();
      } else if (index == -1) {
        dialog->reject();
      } else {
        dialog->ui->cancelButton->click();
      }
    });
  };

  // the numbers of the name are the choices
  answerWith(0);
  NexusInterface::interpretNexusFileName("Some_Mod-3863-1-2.7z", name, id, true);
  CHECK(id == 3863 && name == "Some Mod");
  answerWith(1);
  NexusInterface::interpretNexusFileName("Some_Mod-3863-1-2.7z", name, id, true);
  CHECK(id == 1);
  // the first number is the first choice with no name before it
  answerWith(0);
  NexusInterface::interpretNexusFileName("4711 Mod.zip", name, id, true);
  CHECK(id == 4711);
  // the dialog is closed with no choice
  answerWith(-1);
  NexusInterface::interpretNexusFileName("Some_Mod-3863-1-2.7z", name, id, true);
  CHECK(id == -1);
  CHECK(kit::logHas("user canceled mod ID selection"));
  answerWith(-2);
  NexusInterface::interpretNexusFileName("Some_Mod-3863-1-2.7z", name, id, true);
  CHECK(id == -1);
  // a choice with no data, next to choices with some, is a way out; choices can have icons
  QTimer::singleShot(300, [] {
    auto* dialog = qobject_cast<SelectionDialog*>(QApplication::activeModalWidget());
    if (dialog) {
      dialog->findChildren<QCommandLinkButton*>().last()->click();
    }
  });
  SelectionDialog selection("pick one", nullptr, QSize(24, 24));
  selection.addChoice("first", "the first", QVariant(1));
  selection.addChoice("none", "no data", QVariant());
  CHECK(selection.numChoices() == 2);
  CHECK(selection.exec() == QDialog::Rejected);
  CHECK(!selection.getChoiceData().isValid());
  // nothing to choose
  NexusInterface::interpretNexusFileName("NoNumbers.zip", name, id, true);
  CHECK(id == -1 && name == "NoNumbers");
  CHECK(kit::logHas("no possible mod IDs found"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("nexus_test");
  g_root = kit::scratch("nexus");
  GlobalSettings::setApplicationDirectory(g_root + "/global");
  setCredentialPrefix(QString("mo2r-nexus-test-%1_").arg(::GetCurrentProcessId()));
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  g_settings = &settings;
  Server server;
  g_server = &server;
  core::setTestServer(server.base());
  app.setProperty("managed_game", QVariant::fromValue(static_cast<IPluginGame*>(&g_skyrimse)));
  auto previous = shellseam::setShellExecute(&fakeShellExecute);

  struct Step
  {
    const char* name;
    void (*run)();
  };
  const Step steps[] = {{"staticHelpers", staticHelpers},     {"fileNames", fileNames},
                        {"basicRequests", basicRequests},     {"postRequests", postRequests},
                        {"downloadLinks", downloadLinks},     {"throttledAndMissing", throttledAndMissing},
                        {"gameNames", gameNames},             {"errorReplies", errorReplies},
                        {"timeouts", timeouts},               {"queueOfRequests", queueOfRequests},
                        {"loginStates", loginStates},         {"redirects", redirects},
                        {"rateLimits", rateLimits},           {"usedUp", usedUp},
                        {"oauthRequests", oauthRequests},     {"accessManagerBasics", accessManagerBasics},
                        {"apiKeyValidation", apiKeyValidation}, {"oauthValidation", oauthValidation},
                        {"oauthSignIn", oauthSignIn},         {"oauthRefresh", oauthRefresh},
                        {"ssoLogin", ssoLogin},               {"progressDialog", progressDialog},
                        {"fileNameDialog", fileNameDialog},
                        {"bridge", bridge},                   {"lifecycle", lifecycle}};
  // MO2R_NEXUS_ONLY=rateLimits,usedUp runs some of them
  const QStringList only = QString::fromLocal8Bit(qgetenv("MO2R_NEXUS_ONLY")).split(',', Qt::SkipEmptyParts);
  for (const auto& step : steps) {
    if (!only.isEmpty() && !only.contains(step.name)) {
      continue;
    }
    std::printf("-- %s\n", step.name);
    step.run();
  }

  shellseam::setShellExecute(previous);
  GlobalSettings::clearNexusApiKey();
  GlobalSettings::clearNexusOAuthTokens();
  return kit::finish("nexus_test");
}
