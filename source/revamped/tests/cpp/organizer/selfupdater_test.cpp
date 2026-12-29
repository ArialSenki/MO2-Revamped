// MO2 Revamped: tests for selfupdater.cpp (not shipped): the channel of a release, when
// GitHub is asked and when the answer kept from the day before is read, and which releases
// newer than this build are told about. GitHub's releases() is defined here and only hands
// out what the test set; the global settings' folder is in the temp folder, and the
// settings are a stand-in (selfupdater_fakes.h, force-included by coverage.ps1).
// selfupdater_test is built with the product's own version, whatever it is. The same file
// is built as other versions: a development one (selfupdaterdev_test, selfupdater_dev.h),
// the published beta 18 (selfupdaterbeta18_test) and the release 2.0.0
// (selfupdaterstable_test).
// Build and run: coverage.ps1 -Only organizer -OnlyTests selfupdater_test,
// selfupdaterdev_test,selfupdaterbeta18_test,selfupdaterstable_test
#include "selfupdater.h"

#include "revampedversion.h"

#include "testkit.h"
#include "testlog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include <functional>
#include <stdexcept>

using namespace MOBase;

#ifndef SELFUPDATER_TEST_NAME
#define SELFUPDATER_TEST_NAME "selfupdater_test"
#endif

void setExceptionHandlers() {}

// ---------------------------------------------------------------- GitHub

namespace
{
QStringList g_asked;
QJsonArray g_answer;
bool g_throw = false;
bool g_defer = false;
std::function<void(const QJsonArray&)> g_pending;
}  // namespace

GitHub::GitHub(const char*) : m_AccessManager(nullptr) {}

GitHub::~GitHub() = default;

void GitHub::releases(const Repository& repo,
                      const std::function<void(const QJsonArray&)>& callback)
{
  g_asked << repo.owner + "/" + repo.project;
  if (g_throw) {
    throw std::runtime_error("no network");
  }
  if (g_defer) {
    g_pending = callback;
    return;
  }
  callback(g_answer);
}

namespace
{
QString g_root;
QString g_cache;

QJsonObject release(const QString& tag, const QString& published = "2026-01-01T00:00:00Z",
                    bool prerelease = false, bool draft = false)
{
  return {{"tag_name", tag},
          {"name", "Release " + tag},
          {"body", "notes of " + tag},
          {"html_url", "https://example.invalid/" + tag},
          {"published_at", published},
          {"prerelease", prerelease},
          {"draft", draft},
          {"assets", "not kept"}};
}

QStringList tags(const SelfUpdater& updater)
{
  QStringList result;
  for (const auto& info : updater.newerReleases()) {
    result << info.tag;
  }
  return result;
}

void setCache(const QJsonArray& releases, int ageSeconds)
{
  kit::write(g_cache, QJsonDocument(releases).toJson());
  QFile f(g_cache);
  f.open(QIODevice::ReadWrite);
  f.setFileTime(QDateTime::currentDateTime().addSecs(-ageSeconds),
                QFileDevice::FileModificationTime);
}

struct Rig
{
  NexusInterface nexus;
  SelfUpdater updater{&nexus};
  int told = 0;

  Rig()
  {
    QObject::connect(&updater, &SelfUpdater::updateAvailable, [this] {
      ++told;
    });
  }

  void check() { updater.testForUpdate(Settings::instance()); }
};

void reset()
{
  QFile::remove(g_cache);
  QDir(g_cache).removeRecursively();
  g_asked.clear();
  g_answer                       = {};
  g_throw                        = false;
  g_defer                        = false;
  g_pending                      = {};
  Settings::instance()           = Settings();
  kit::logLines().clear();
}

void testChannels()
{
  using C = UpdateChannel;
  const auto of = &SelfUpdater::channelOf;
  CHECK(of("v1.2.0", false) == C::Stable);
  CHECK(of("v1.2.0", true) == C::Beta);
  CHECK(of("v1.2.0-beta.1", false) == C::Beta);
  CHECK(of("1.2.0-RC.2", false) == C::Beta);
  CHECK(of("1.2.0-alpha.1", false) == C::Dev);
  CHECK(of("1.2.0-dev.1", true) == C::Dev);
  CHECK(of("1.2.0-devel", false) == C::Dev);
  CHECK(of("1.2.0-Test.3", false) == C::Dev);
  CHECK(of("1.2.0-preview.1", false) == C::Dev);
  CHECK(of("1.2.0-nightly", false) == C::Dev);
  // letters around the word make it another word
  CHECK(of("1.2.0-devon", false) == C::Stable);
  CHECK(of("1.2.0-abeta", false) == C::Stable);
  CHECK(SelfUpdater::buildChannel() == of(SelfUpdater::revampedVersionString(), false));
  CHECK(SelfUpdater::revampedVersionString() == MO2R_VERSION_STRING);
}

void testBasics()
{
  reset();
  Rig rig;
  CHECK(rig.updater.getVersion().isValid());
  CHECK(rig.updater.newerReleases().empty());
  auto* container = reinterpret_cast<PluginContainer*>(&rig);
  rig.updater.setPluginContainer(container);
  CHECK(rig.nexus.container == container);
  rig.updater.setUserInterface(nullptr);
}

// asks GitHub, which answers these releases
void answer(Rig& rig, const QJsonArray& releases)
{
  QFile::remove(g_cache);
  g_answer = releases;
  rig.check();
}

#if !defined(SELFUPDATER_DEV) && !defined(SELFUPDATER_BETA18) && \
    !defined(SELFUPDATER_STABLE)
void testWhenAsked()
{
  reset();
  Rig rig;
  Settings::instance().m_network.offline = true;
  rig.check();
  CHECK(kit::logHas("in offline mode"));
  Settings::instance().m_network.offline = false;
  Settings::instance().m_check           = false;
  rig.check();
  CHECK(kit::logHas("disabled"));
  Settings::instance().m_check = true;
  CHECK(g_asked.isEmpty());

  // a file stands in for GitHub in the tester's hands
  const QString file = g_root + "/releases.json";
  kit::write(file, QJsonDocument(QJsonArray{release("v9.0.0")}).toJson());
  qputenv("MO2_REVAMPED_UPDATE_TEST", file.toUtf8());
  rig.check();
  CHECK(tags(rig.updater) == QStringList{"v9.0.0"});
  CHECK(kit::logHas("update check reads releases from"));
  qputenv("MO2_REVAMPED_UPDATE_TEST", (g_root + "/missing.json").toUtf8());
  rig.check();
  CHECK(kit::logHas("update check: can't read"));
  qunsetenv("MO2_REVAMPED_UPDATE_TEST");
  CHECK(g_asked.isEmpty());
  CHECK(!QFile::exists(g_cache));

  // GitHub is asked, and only what the check reads is kept
  g_answer = {release("v9.1.0")};
  rig.check();
  CHECK(g_asked == QStringList{"ArialSenki/MO2-Revamped"});
  CHECK(tags(rig.updater) == QStringList{"v9.1.0"});
  const auto kept = QJsonDocument::fromJson(kit::read(g_cache)).array();
  CHECK(kept.size() == 1);
  const auto entry = kept[0].toObject();
  CHECK(entry.size() == 7 && !entry.contains("assets"));
  CHECK(entry["tag_name"] == "v9.1.0" && entry["body"] == "notes of v9.1.0");

  // within a day the kept answer is read
  setCache({release("v9.2.0")}, 3600);
  g_asked.clear();
  rig.check();
  CHECK(g_asked.isEmpty());
  CHECK(tags(rig.updater) == QStringList{"v9.2.0"});
  CHECK(kit::logHas("GitHub was asked 60 min ago"));

  // an older one, one from the future or an empty one: GitHub is asked again
  g_answer = {release("v9.3.0")};
  for (const int age : {25 * 3600, -3600}) {
    setCache({release("v9.2.0")}, age);
    g_asked.clear();
    rig.check();
    CHECK(g_asked.size() == 1);
    CHECK(tags(rig.updater) == QStringList{"v9.3.0"});
  }
  setCache({}, 10);
  g_asked.clear();
  rig.check();
  CHECK(g_asked.size() == 1);

  // GitHub doesn't answer: the last answer, however old
  g_answer = {};
  setCache({release("v9.4.0")}, 48 * 3600);
  rig.check();
  CHECK(tags(rig.updater) == QStringList{"v9.4.0"});
  CHECK(kit::logHas("GitHub didn't answer"));
  QFile::remove(g_cache);
  rig.check();
  CHECK(!kit::logHas("GitHub didn't answer"));
  CHECK(tags(rig.updater) == QStringList{"v9.4.0"});  // nothing known: unchanged

  // an answer that can't be kept
  QDir().mkpath(g_cache);
  g_answer = {release("v9.5.0")};
  rig.check();
  CHECK(tags(rig.updater) == QStringList{"v9.5.0"});
  CHECK(kit::logHas("can't keep GitHub's answer"));
  QDir(g_cache).removeRecursively();

  g_throw = true;
  rig.check();
  CHECK(kit::logHas("Unable to connect to github.com"));
}

void testPendingCheck()
{
  reset();
  Rig rig;
  g_defer = true;
  rig.check();
  Settings::instance().m_channel = UpdateChannel::Stable;
  rig.check();
  CHECK(g_asked.size() == 1 && g_pending);
  if (g_pending) {
    g_pending({release("v999.0.0-rc.1"), release("v998.0.0")});
  }
  CHECK(rig.told == 1 && tags(rig.updater) == QStringList{"v998.0.0"});

  // A failure to start the request must not leave the check stuck.
  g_defer = false;
  g_throw = true;
  setCache({release("v997.0.0")}, 48 * 3600);
  rig.check();
  CHECK(tags(rig.updater) == QStringList{"v997.0.0"});
  g_throw = false;
  g_answer = {release("v996.0.0")};
  rig.check();
  CHECK(g_asked.size() == 3 && tags(rig.updater) == QStringList{"v996.0.0"});
}

void testSharedCache()
{
  for (const bool success : {true, false}) {
    reset();
    Rig other;
    {
      Rig owner;
      g_defer = true;
      owner.check();
      other.check();
      CHECK(g_asked.size() == 1 && g_pending && other.told == 0);
      if (success && g_pending) {
        g_pending({release("v999.0.0")});
        CHECK(owner.told == 1);
      }
      // The first instance closes, with or without a usable answer.
      g_pending = {};
    }
    g_defer = false;
    g_answer = {release("v998.0.0")};
    QEventLoop loop;
    QObject::connect(&other.updater, &SelfUpdater::updateAvailable, &loop, &QEventLoop::quit);
    QTimer::singleShot(4000, &loop, &QEventLoop::quit);
    loop.exec();
    CHECK(other.told == 1);
    CHECK(g_asked.size() == (success ? 1 : 2));
    CHECK(tags(other.updater) == QStringList{success ? "v999.0.0" : "v998.0.0"});
    CHECK(!QFile::exists(g_cache + ".lock"));
  }
}

void testLateReply()
{
  for (const bool offline : {false, true}) {
    for (const bool fallback : {false, true}) {
      reset();
      Rig rig;
      const QJsonArray newer{release("v999.0.0")};
      if (fallback) {
        setCache(newer, 48 * 3600);
      }
      g_defer = true;
      rig.check();
      CHECK(g_pending && rig.told == 0);
      if (!g_pending) {
        continue;
      }
      if (offline) {
        Settings::instance().m_network.offline = true;
      } else {
        Settings::instance().m_check = false;
      }
      g_pending(fallback ? QJsonArray{} : newer);
      CHECK(rig.told == 0);
      CHECK(rig.updater.newerReleases().empty());
      CHECK(QFile::exists(g_cache) == fallback);
    }
  }
}

// whatever version revampedversion.h says: itself and what is older are not told of
void testReleases()
{
  reset();
  const QString own = "v" + SelfUpdater::revampedVersionString();
  Rig rig;
  for (const auto channel :
       {UpdateChannel::Stable, UpdateChannel::Beta, UpdateChannel::Dev}) {
    Settings::instance().m_channel = channel;
    answer(rig, {release(own), release("v1.0.0")});
    CHECK(rig.updater.newerReleases().empty());
    answer(rig, {release(own), release("v999.0.0")});
    CHECK(tags(rig.updater) == QStringList{"v999.0.0"});

    // A final release replaces its RC even if the user chose Stable. Once
    // installed, neither that RC nor the final release should be offered.
    const auto suffix = own.indexOf("-rc.");
    const QString finalTag = suffix > 0 ? own.left(suffix) : own;
    const QString rcTag = suffix > 0 ? own : finalTag + "-rc.7";
    answer(rig, {release(rcTag), release(finalTag, "2026-01-01T00:00:00Z", false, true)});
    CHECK(rig.updater.newerReleases().empty());
    answer(rig, {release(rcTag), release(finalTag)});
    CHECK(tags(rig.updater) == (suffix > 0 ? QStringList{finalTag} : QStringList{}));
  }
}
#elif defined(SELFUPDATER_BETA18)
// the beta 18 that is published
void testReleases()
{
  reset();
  CHECK(SelfUpdater::buildChannel() == UpdateChannel::Beta);
  const QString own = "v" + SelfUpdater::revampedVersionString();
  Rig rig;
  const auto check = [&](const QJsonArray& releases) {
    QFile::remove(g_cache);
    g_answer = releases;
    rig.check();
  };

  // newest first; drafts, builds of a wider channel and tags that aren't versions are
  // left out; beta.100 comes after beta.99
  check({release("v1.1.0-beta.99"), release(own), release("v1.1.0"),
         release("v1.1.0-beta.100"), release("v1.1.0-beta.1"),
         release("v1.2.0-dev.1"), release("v2.0.0", "", false, true),
         release("nonsense")});
  CHECK(tags(rig.updater) ==
        QStringList{"v1.1.0", "v1.1.0-beta.100", "v1.1.0-beta.99"});
  CHECK(rig.told == 1);
  CHECK(kit::logHas("update available:"));
  const auto& info = rig.updater.newerReleases().front();
  CHECK(info.name == "Release v1.1.0" && info.notes == "notes of v1.1.0");
  CHECK(info.url == "https://example.invalid/v1.1.0");
  CHECK(info.published == QDateTime::fromString("2026-01-01T00:00:00Z", Qt::ISODate));
  CHECK(!info.prerelease && info.channel == UpdateChannel::Stable);

  // the stable channel hears of releases only
  Settings::instance().m_channel = UpdateChannel::Stable;
  check({release("v1.1.0-beta.100"), release("v3.0.0", "", true), release("v1.0.0")});
  CHECK(rig.updater.newerReleases().empty());
  CHECK(rig.told == 2);  // what the last check showed no longer applies
  CHECK(kit::logHas("this version is newer than the latest release"));
  check({release("v1.0.0")});
  CHECK(rig.told == 2);

  Settings::instance().m_channel = UpdateChannel::Beta;
  check({release(own)});
  CHECK(rig.updater.newerReleases().empty());
  CHECK(kit::logHas("is up to date"));
  // nothing of this channel at all
  check({release("v9.0.0-dev.1")});
  CHECK(kit::logHas("is up to date"));

  Settings::instance().m_channel = UpdateChannel::Dev;
  check({release("v9.0.0-dev.1"), release("v9.0.0-beta.1")});
  CHECK(tags(rig.updater) == QStringList{"v9.0.0-beta.1", "v9.0.0-dev.1"});
}

// what its users are told when 2.0.0 comes out
void testUpgrade()
{
  using C = UpdateChannel;
  reset();
  Rig rig;
  for (const auto channel : {C::Stable, C::Beta, C::Dev}) {
    Settings::instance().m_channel = channel;
    answer(rig, {release("v2.0.0")});
    CHECK(tags(rig.updater) == QStringList{"v2.0.0"});
    answer(rig, {release("v2.0.0", "2026-01-01T00:00:00Z", false, true)});
    CHECK(rig.updater.newerReleases().empty());

    // Keep checking their parsed order after the product header moves past RC.7.
    // An RC tag remains a beta even when GitHub's prerelease flag is false.
    answer(rig, {release("v2.0.0-rc.7"), release("v2.0.0")});
    QStringList expected{"v2.0.0"};
    if (channel != C::Stable) {
      expected << "v2.0.0-rc.7";
    }
    CHECK(tags(rig.updater) == expected);
  }
  // marked as a pre-release on GitHub, the stable channel does not see it
  Settings::instance().m_channel = C::Stable;
  answer(rig, {release("v2.0.0", "2026-01-01T00:00:00Z", true)});
  CHECK(rig.updater.newerReleases().empty());
  Settings::instance().m_channel = C::Beta;
  answer(rig, {release("v2.0.0", "2026-01-01T00:00:00Z", true)});
  CHECK(tags(rig.updater) == QStringList{"v2.0.0"});

  answer(rig, {release("v1.1.0-beta.20"), release("v2.0.0"), release("v2.0.0-rc.1")});
  CHECK(tags(rig.updater) ==
        QStringList({"v2.0.0", "v2.0.0-rc.1", "v1.1.0-beta.20"}));

  // an answer of an hour ago is read without asking; a day later GitHub is asked
  g_answer = {release("v2.0.0")};
  setCache({release("v1.1.0-beta.18")}, 3600);
  g_asked.clear();
  rig.check();
  CHECK(g_asked.isEmpty());
  CHECK(rig.updater.newerReleases().empty());
  setCache({release("v1.1.0-beta.18")}, 25 * 3600);
  rig.check();
  CHECK(g_asked.size() == 1);
  CHECK(tags(rig.updater) == QStringList{"v2.0.0"});
}
#elif defined(SELFUPDATER_STABLE)
void testReleases()
{
  using C = UpdateChannel;
  reset();
  CHECK(SelfUpdater::buildChannel() == C::Stable);
  Rig rig;
  for (const auto channel : {C::Stable, C::Beta, C::Dev}) {
    Settings::instance().m_channel = channel;
    answer(rig, {release("v2.0.0-rc.7"), release("v2.0.0")});
    CHECK(rig.updater.newerReleases().empty() && rig.told == 0);
  }
  Settings::instance().m_channel = C::Stable;
  answer(rig, {release("v2.0.0"), release("v1.1.0-beta.99"), release("v2.5.0-beta.1")});
  CHECK(rig.updater.newerReleases().empty());
  answer(rig, {release("2.0.0")});
  CHECK(rig.updater.newerReleases().empty());
  answer(rig, {release("v2.0.1"), release("v2.1.0"), release("v2.1.0-beta.1")});
  CHECK(tags(rig.updater) == QStringList({"v2.1.0", "v2.0.1"}));
  Settings::instance().m_channel = C::Beta;
  answer(rig, {release("v2.1.0-beta.1")});
  CHECK(tags(rig.updater) == QStringList{"v2.1.0-beta.1"});
}
#else
// this build is a development version: what came out before it is not newer
void testReleases()
{
  reset();
  CHECK(SelfUpdater::buildChannel() == UpdateChannel::Dev);
  Settings::instance().m_channel = UpdateChannel::Dev;
  Rig rig;
  const auto check = [&](const QJsonArray& releases) {
    QFile::remove(g_cache);
    g_answer = releases;
    rig.check();
  };
  const QString own = SelfUpdater::revampedVersionString();

  // published: betas and releases are newer only when they came out after it
  check({release("V" + own, "2026-05-10T00:00:00Z"),
         release("v1.1.0-beta.18", "2026-05-01T00:00:00Z"),
         release("v1.1.0-beta.19", "2026-05-20T00:00:00Z"),
         release("v1.1.0-beta.20", ""),
         release("v1.1.0-dev.9", "2026-05-01T00:00:00Z")});
  CHECK(tags(rig.updater) == QStringList{"v1.1.0-beta.19", "v1.1.0-dev.9"});

  // never published (a local build): development builds only
  check({release("v1.1.0-beta.19", "2026-05-20T00:00:00Z"),
         release("v1.1.0-dev.9", "2026-05-01T00:00:00Z"),
         release("v1.1.0", "2026-06-01T00:00:00Z")});
  CHECK(tags(rig.updater) == QStringList{"v1.1.0-dev.9"});

  // A draft cannot establish a publication date or hide a real one.
  check({release("v" + own, "2026-05-10T00:00:00Z", true, true),
         release("v2.0.0", "2026-05-20T00:00:00Z")});
  CHECK(rig.updater.newerReleases().empty());
  check({release("v" + own, "2026-05-10T00:00:00Z"),
         release("v" + own, "", true, true),
         release("v2.0.0", "2026-05-20T00:00:00Z")});
  CHECK(tags(rig.updater) == QStringList{"v2.0.0"});

  // 2.0.0 is newer for this build only when it came out after it
  check({release("v" + own, "2026-05-10T00:00:00Z"),
         release("v2.0.0", "2026-05-20T00:00:00Z")});
  CHECK(tags(rig.updater) == QStringList{"v2.0.0"});
  check({release("v" + own, "2026-05-10T00:00:00Z"),
         release("v2.0.0", "2026-05-01T00:00:00Z")});
  CHECK(rig.updater.newerReleases().empty());
}
#endif
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);
  kit::captureLog(SELFUPDATER_TEST_NAME);
  g_root                 = kit::scratch(SELFUPDATER_TEST_NAME);
  GlobalSettings::folder = g_root;
  g_cache                = g_root + "/update-releases.json";
  qunsetenv("MO2_REVAMPED_UPDATE_TEST");

  testChannels();
  testBasics();
#if !defined(SELFUPDATER_DEV) && !defined(SELFUPDATER_BETA18) && \
    !defined(SELFUPDATER_STABLE)
  testWhenAsked();
  testPendingCheck();
  testSharedCache();
  testLateReply();
#endif
  testReleases();
#ifdef SELFUPDATER_BETA18
  testUpgrade();
#endif

  QDir(g_root).removeRecursively();
  return kit::finish(SELFUPDATER_TEST_NAME);
}
