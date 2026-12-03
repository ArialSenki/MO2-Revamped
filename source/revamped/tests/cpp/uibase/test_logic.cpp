// MO2 Revamped: tests for the small pieces of uibase that are plain logic (not shipped):
// ExecutableInfo and the forced-load setting, the plugin requirements (against stand-ins for
// IOrganizer, IPluginGame and IPluginDiagnose), the error code names (every entry of the table
// is read from errorcodes.cpp and looked up), ModRepositoryFileInfo's copy, Exception::what,
// the version schemes and orderings that test_versioninfo doesn't reach, and the plugin
// interfaces' Qt boilerplate (tr() of IOrganizer and IModRepositoryBridge).
// Build and run: powershell -File run.ps1 -Only logic   (from this folder)
#include "test_common.h"
#include "test_fakes.h"

#include <errorcodes.h>
#include <exceptions.h>
#include <delayedfilewriter.h>
#include <executableinfo.h>
#include <imodrepositorybridge.h>
#include <iplugininstaller.h>
#include <ipluginmodpage.h>
#include <ipluginpreview.h>
#include <iplugintool.h>
#include <moassert.h>
#include <moddatachecker.h>
#include <scopeguard.h>
#include <modrepositoryfileinfo.h>
#include <versioninfo.h>

#include <QFile>
#include <QLocale>
#include <QRegularExpression>

using namespace MOBase;
using uitest::FakeDiagnose;
using uitest::FakeGame;
using uitest::FakePlugin;
using uitest::FakeOrganizer;

static void executables()
{
  // the forced load setting: off by default, chained setters
  ExecutableForcedLoadSetting s("game.exe", "hook.dll");
  CHECK(!s.enabled() && !s.forced());
  CHECK_STR(s.process(), "game.exe");
  CHECK_STR(s.library(), "hook.dll");
  CHECK(&s.withEnabled() == &s && s.enabled());
  CHECK(&s.withForced() == &s && s.forced());
  s.withEnabled(false).withForced(false);
  CHECK(!s.enabled() && !s.forced());
  s.withForced(true);
  CHECK(s.forced() && !s.enabled());

  // an executable that exists: its folder is the working directory
  const QString dir = uitest::scratchDir("logic");
  QFile f(dir + "/tool.exe");
  CHECK(f.open(QIODevice::WriteOnly));
  f.close();
  ExecutableInfo info("Tool", QFileInfo(dir + "/tool.exe"));
  CHECK(info.isValid());
  CHECK_STR(info.title(), "Tool");
  CHECK_STR(info.binary().fileName(), "tool.exe");
  CHECK(info.arguments().isEmpty());
  CHECK_STR(info.workingDirectory().absolutePath(), QDir(dir).absolutePath());
  CHECK_STR(info.steamAppID(), "");
  CHECK(!info.isCustom());

  // chained: arguments in order, a working directory, an app id, custom
  CHECK(&info.withArgument("-a") == &info);
  info.withArgument("--b=c d");
  CHECK(info.arguments() == (QStringList{"-a", "--b=c d"}));
  info.withWorkingDirectory(QDir(dir + "/work"));
  CHECK_STR(info.workingDirectory().path(), dir + "/work");
  info.withSteamAppId("489830");
  CHECK_STR(info.steamAppID(), "489830");
  CHECK(&info.asCustom() == &info);
  CHECK(info.isCustom());

  // one that doesn't: not valid, no working directory
  ExecutableInfo missing("Missing", QFileInfo(dir + "/nothing.exe"));
  CHECK(!missing.isValid());
  CHECK(missing.workingDirectory().path() == QDir(QString()).path());
  CHECK_STR(missing.title(), "Missing");
}

static void requirements()
{
  FakeOrganizer org;
  FakeGame skyrim("Skyrim Special Edition");

  // one plugin
  auto one = PluginRequirementFactory::pluginDependency(QString("Other Plugin"));
  auto p   = one->check(&org);
  CHECK(p.has_value());
  if (p) {
    CHECK_STR(p->shortDescription(),
              "This plugin can only be enabled if the 'Other Plugin' plugin is installed and enabled.");
    CHECK_STR(p->longDescription(), p->shortDescription());
  }
  org.enabled.insert("Other Plugin");
  CHECK(!one->check(&org).has_value());

  // one of several
  auto some = PluginRequirementFactory::pluginDependency(QStringList{"A", "B", "C"});
  p         = some->check(&org);
  CHECK(p.has_value());
  if (p) {
    CHECK_STR(p->shortDescription(), "One of the following plugins must be enabled: A, B, C.");
  }
  org.enabled.insert("B");
  CHECK(!some->check(&org).has_value());
  org.enabled.remove("B");
  org.enabled.insert("C");
  CHECK(!some->check(&org).has_value());
  // a list of one reads as the single message
  auto listOfOne = PluginRequirementFactory::pluginDependency(QStringList{"Solo"});
  p              = listOfOne->check(&org);
  CHECK(p && p->shortDescription().contains("'Solo' plugin is installed"));

  // the game
  auto game = PluginRequirementFactory::gameDependency(QString("Skyrim Special Edition"));
  p         = game->check(&org);  // no game managed
  CHECK(p.has_value());
  if (p) {
    CHECK_STR(p->shortDescription(),
              "This plugin can only be enabled for the following game(s): Skyrim Special Edition.");
  }
  org.game = &skyrim;
  CHECK(!game->check(&org).has_value());
  FakeGame fo("Fallout 4");
  org.game = &fo;
  CHECK(game->check(&org).has_value());
  // any of several, in any case
  auto games = PluginRequirementFactory::gameDependency(
      QStringList{"Skyrim", "SKYRIM SPECIAL EDITION"});
  org.game = &skyrim;
  CHECK(!games->check(&org).has_value());
  org.game = &fo;
  p        = games->check(&org);
  CHECK(p && p->shortDescription().endsWith("Skyrim, SKYRIM SPECIAL EDITION."));

  // a diagnosis: nothing active is fine, otherwise every problem is reported
  FakeDiagnose diag;
  auto diagnose = PluginRequirementFactory::diagnose(&diag);
  CHECK(!diagnose->check(&org).has_value());
  diag.problems = {3};
  p             = diagnose->check(&org);
  CHECK(p && p->shortDescription() == "short 3" && p->longDescription() == "full 3");
  diag.problems = {1, 2};
  p             = diagnose->check(&org);
  CHECK(p && p->shortDescription() == "short 1\nshort 2" &&
        p->longDescription() == "full 1\nfull 2");

  // a function and a description
  bool answer = false;
  auto basic  = PluginRequirementFactory::basic(
      [&](IOrganizer* o) {
        return o == &org && answer;
      },
      "Needs the answer");
  p = basic->check(&org);
  CHECK(p && p->shortDescription() == "Needs the answer" &&
        p->longDescription() == "Needs the answer");
  answer = true;
  CHECK(!basic->check(&org).has_value());

  // a problem with its own long text
  IPluginRequirement::Problem withLong("short", "long text");
  CHECK_STR(withLong.shortDescription(), "short");
  CHECK_STR(withLong.longDescription(), "long text");
}

static void interfaces()
{
  // the plugin data path of IOrganizer, set from MO
  CHECK_STR(IOrganizer::getPluginDataPath(), "");
  MOBase::details::setPluginDataPath("C:/MO2/plugins/data");
  CHECK_STR(IOrganizer::getPluginDataPath(), "C:/MO2/plugins/data");
  MOBase::details::setPluginDataPath("");
  CHECK_STR(IOrganizer::getPluginDataPath(), "");

  // the Qt boilerplate of the interfaces: translations fall back to the source text
  CHECK_STR(IOrganizer::tr("a text"), "a text");
  {
    FakeOrganizer org;
    CHECK(org.metaObject() != nullptr);
    CHECK_STR(org.tr("other"), "other");
    CHECK(org.managedGame() == nullptr);
    CHECK(org.profileName().isEmpty());
    CHECK(!org.isPluginEnabled("x"));
  }

  struct Bridge : IModRepositoryBridge
  {
    using IModRepositoryBridge::IModRepositoryBridge;
    void requestDescription(QString, int, QVariant) override {}
    void requestFiles(QString, int, QVariant) override {}
    void requestFileInfo(QString, int, int, QVariant) override {}
    void requestDownloadURL(QString, int, int, QVariant) override {}
    void requestToggleEndorsement(QString, int, QString, bool, QVariant) override {}
  };
  QObject parent;
  Bridge b(&parent);
  CHECK(b.parent() == &parent);
  CHECK_STR(b.tr("text"), "text");
  Bridge orphan;
  CHECK(orphan.parent() == nullptr);

  // the Qt boilerplate of a few more classes
  CHECK_STR(ModRepositoryFileInfo::tr("text"), "text");
  CHECK_STR(DelayedFileWriterBase::tr("text"), "text");

  // what a plugin that overrides nothing says
  {
    FakePlugin p;
    CHECK_STR(p.localizedName(), "plugin name");
    CHECK_STR(p.master(), "");
    CHECK(p.requirements().empty());
    CHECK(p.enabledByDefault());
  }
  // and a game plugin, which can't have requirements or be disabled, and its defaults
  {
    FakeGame g("Skyrim Special Edition");
    CHECK(g.requirements().empty());
    CHECK(g.enabledByDefault());
    CHECK_STR(g.displayGameName(), "Skyrim Special Edition");
    CHECK(g.secondaryDataDirectories().isEmpty());
    CHECK(g.executables().isEmpty());
    CHECK_STR(g.steamAPPId(), "");
    CHECK(g.primaryPlugins().isEmpty() && g.enabledPlugins().isEmpty());
    CHECK(g.gameVariants().isEmpty());
    CHECK_STR(g.lootGameName(), g.gameShortName());
    CHECK(g.primarySources().isEmpty() && g.validShortNames().isEmpty());
    CHECK_STR(g.gameNexusName(), "");
    CHECK(g.iniFiles().isEmpty() && g.DLCPlugins().isEmpty() && g.CCPlugins().isEmpty());
    CHECK(g.loadOrderMechanism() == IPluginGame::LoadOrderMechanism::None);
    CHECK(g.sortMechanism() == IPluginGame::SortMechanism::NONE);
    CHECK(g.nexusModOrganizerID() == 0);
    CHECK_STR(g.getSupportURL(), "");
  }

  // the other plugin interfaces: what a plugin that overrides only what is pure does
  {
    struct Tool : IPluginTool
    {
      bool init(IOrganizer*) override { return true; }
      QString name() const override { return "tool"; }
      QString author() const override { return {}; }
      QString description() const override { return {}; }
      VersionInfo version() const override { return {}; }
      QList<PluginSetting> settings() const override { return {}; }
      QString displayName() const override { return "A Tool"; }
      QString tooltip() const override { return {}; }
      QIcon icon() const override { return {}; }
      void display() const override {}
      QWidget* parent() const { return parentWidget(); }
    };
    struct Page : IPluginModPage
    {
      bool init(IOrganizer*) override { return true; }
      QString name() const override { return "page"; }
      QString author() const override { return {}; }
      QString description() const override { return {}; }
      VersionInfo version() const override { return {}; }
      QList<PluginSetting> settings() const override { return {}; }
      QString displayName() const override { return {}; }
      QIcon icon() const override { return {}; }
      QUrl pageURL() const override { return {}; }
      bool useIntegratedBrowser() const override { return false; }
      bool handlesDownload(const QUrl&, const QUrl&, ModRepositoryFileInfo&) const override
      {
        return false;
      }
      QWidget* parent() const { return parentWidget(); }
    };
    struct Installer : IPluginInstaller
    {
      bool init(IOrganizer*) override { return true; }
      QString name() const override { return "installer"; }
      QString author() const override { return {}; }
      QString description() const override { return {}; }
      VersionInfo version() const override { return {}; }
      QList<PluginSetting> settings() const override { return {}; }
      unsigned int priority() const override { return 1; }
      bool isManualInstaller() const override { return false; }
      bool isArchiveSupported(std::shared_ptr<const IFileTree>) const override
      {
        return false;
      }
      QWidget* parent() const { return parentWidget(); }
    };
    struct Preview : IPluginPreview
    {
      bool init(IOrganizer*) override { return true; }
      QString name() const override { return "preview"; }
      QString author() const override { return {}; }
      QString description() const override { return {}; }
      VersionInfo version() const override { return {}; }
      QList<PluginSetting> settings() const override { return {}; }
      std::set<QString> supportedExtensions() const override { return {}; }
      QWidget* genFilePreview(const QString&, const QSize&) const override
      {
        return nullptr;
      }
    };
    struct Checker : ModDataChecker
    {
      CheckReturn dataLooksValid(std::shared_ptr<const IFileTree>) const override
      {
        return CheckReturn::INVALID;
      }
    };

    QWidget* const widget = reinterpret_cast<QWidget*>(quintptr(0x1000));  // never used
    Tool tool;
    CHECK_STR(tool.localizedName(), "A Tool");
    tool.setParentWidget(widget);
    CHECK(tool.parent() == widget);
    Page page;
    page.setParentWidget(widget);
    CHECK(page.parent() == widget);
    Installer installer;
    installer.onInstallationStart("a.7z", false, nullptr);
    installer.onInstallationEnd(IPluginInstaller::RESULT_FAILED, nullptr);
    installer.setParentWidget(widget);
    CHECK(installer.parent() == widget);
    Preview preview;
    CHECK(!preview.supportsArchives());
    CHECK(preview.genDataPreview("x", "a.txt", QSize(10, 10)) == nullptr);
    Checker checker;
    CHECK(checker.fix(nullptr) == nullptr);
  }

  // a game plugin travels in a QVariant
  {
    FakeGame g("Skyrim");
    const QVariant v = QVariant::fromValue(static_cast<const IPluginGame*>(&g));
    CHECK(v.value<const IPluginGame*>() == &g);
  }

  // a copied scope guard takes over: the function runs once, when the copy goes
  {
    int runs = 0;
    {
      auto first = MakeGuard([&] {
        ++runs;
      });
      {
        auto second(first);
        CHECK(runs == 0);
      }
      CHECK(runs == 1);
    }
    CHECK(runs == 1);
  }
  // what the guarded function throws stays in the guard
  {
    bool reached = false;
    {
      auto guard = MakeGuard([&] {
        reached = true;
        throw std::runtime_error("from a guard");
      });
    }
    CHECK(reached);
  }

  // an assertion that fails is logged and (with no debugger) goes on
  if (!IsDebuggerPresent()) {
    int after = 0;
    MO_ASSERT(after == 0);
    MO_ASSERT(after == 1);
    ++after;
    CHECK(after == 1);
  }

  // an exception says what it was made with
  Exception e(QString::fromUtf8("failed: caf\xC3\xA9"));
  CHECK(std::string(e.what()) == "failed: caf\xC3\xA9");
  CHECK_STR(e.what(), QString::fromUtf8("failed: caf\xC3\xA9"));
  bool caught = false;
  try {
    throw Exception("thrown");
  } catch (const std::exception& ex) {
    caught = std::string(ex.what()) == "thrown";
  }
  CHECK(caught);
}

static void fileInfo()
{
  ModRepositoryFileInfo a("Skyrim", 266, 12);
  CHECK(a.nexusExpires == 0 && a.nexusDownloadUser == 0);  // made, not left as they were
  a.name              = "File";
  a.uri               = "https://example.com/f";
  a.description       = "d";
  a.version           = VersionInfo("1.2.3");
  a.newestVersion     = VersionInfo("1.3");
  a.categoryID        = 5;
  a.modName           = "Mod";
  a.nexusKey          = "key";
  a.nexusExpires      = 1234;
  a.nexusDownloadUser = 77;
  a.fileSize          = 4294967296ull;
  a.fileName          = "file.7z";
  a.fileCategory      = 3;
  a.fileTime          = QDateTime(QDate(2026, 11, 26), QTime(1, 2, 3), QTimeZone::UTC);
  a.repository        = "Nexus";
  a.userData          = QVariantMap{{"k", 1}};

  QObject parent;
  a.setParent(&parent);
  ModRepositoryFileInfo b(a);
  CHECK(b.parent() == &parent);
  CHECK_STR(b.name, "File");
  CHECK_STR(b.uri, "https://example.com/f");
  CHECK_STR(b.description, "d");
  CHECK(b.version == a.version);
  CHECK_STR(b.newestVersion.displayString(), "1.3");
  CHECK(b.categoryID == 5);
  CHECK_STR(b.modName, "Mod");
  CHECK_STR(b.gameName, "Skyrim");
  CHECK_STR(b.nexusKey, "key");
  CHECK(b.modID == 266 && b.fileID == 12);
  CHECK(b.nexusExpires == 1234 && b.nexusDownloadUser == 77);
  CHECK(b.fileSize == 4294967296ull);
  CHECK_STR(b.fileName, "file.7z");
  CHECK(b.fileCategory == 3);
  CHECK(b.fileTime == a.fileTime);
  CHECK_STR(b.repository, "Nexus");
  CHECK(b.userData == a.userData);
  a.setParent(nullptr);  // the stack objects stay out of the parent's children
  b.setParent(nullptr);
}

// the codes and names of the table in errorcodes.cpp, read from the source
static void errorCodes()
{
  QString path = QString::fromUtf8(__FILE__);
  path         = QFileInfo(path).absolutePath() +
         "/../../../../upstream/modorganizer_super/uibase/src/errorcodes.cpp";
  QFile f(path);
  CHECK(f.open(QIODevice::ReadOnly));
  const QString text = QString::fromUtf8(f.readAll());
  static const QRegularExpression entry(R"re(\{(\d+), L"(\w+)"\})re");
  QRegularExpressionMatchIterator it = entry.globalMatch(text);
  int count                          = 0;
  DWORD previous                     = 0;
  QSet<DWORD> known;
  while (it.hasNext()) {
    const auto m          = it.next();
    const DWORD code      = m.captured(1).toULong();
    const QString name    = m.captured(2);
    ++count;
    CHECK(code > previous);  // sorted, which the lookup needs
    previous = code;
    known.insert(code);
    const QString got = QString::fromWCharArray(errorCodeName(code));
    if (got != name) {
      std::printf("FAIL errorCodeName(%lu): got \"%s\", expected \"%s\"\n", code,
                  got.toUtf8().constData(), name.toUtf8().constData());
      ++uitest::failures;
    } else {
      ++uitest::passed;
    }
  }
  CHECK(count > 1000);

  // what isn't in the table is unknown, not the next code's name
  int unknown = 0;
  for (DWORD code = 0; code < 12000; ++code) {
    if (!known.contains(code)) {
      ++unknown;
      if (QString::fromWCharArray(errorCodeName(code)) != "unknown error") {
        std::printf("FAIL errorCodeName(%lu) = \"%s\", expected unknown\n", code,
                    QString::fromWCharArray(errorCodeName(code)).toUtf8().constData());
        ++uitest::failures;
        break;
      }
    }
  }
  CHECK(unknown > 1000);
  ++uitest::passed;
  CHECK_STR(QString::fromWCharArray(errorCodeName(0xFFFFFFFF)), "unknown error");
  CHECK_STR(QString::fromWCharArray(errorCodeName(0x80070005)), "unknown error");
}

static void versions()
{
  using V = VersionInfo;

  // numbers and letters: the hint letter, four numbers, shown without it
  {
    V v("n1.2.3.4");
    CHECK(v.scheme() == V::SCHEME_NUMBERSANDLETTERS);
    CHECK_STR(v.canonicalString(), "n1.2.3.4");
    CHECK_STR(v.displayString(), "1.2.3.4");
    CHECK_STR(v.displayString(2), "1.2.3.4");
    V back(v.canonicalString());
    CHECK(back == v);
  }
  // a date: shown as the system's short date; the canonical string keeps the numbers
  {
    V v("d2023.5.9");
    CHECK(v.scheme() == V::SCHEME_DATE);
    CHECK_STR(v.canonicalString(), "d2023.5.9.0");
    CHECK_STR(v.displayString(), QLocale::system().toString(QDate(2023, 5, 9), QLocale::ShortFormat));
    CHECK(V(v.canonicalString()) == v);
  }
  // not a date: the numbers
  {
    V v("d2023.13.40");
    CHECK(v.scheme() == V::SCHEME_DATE);
    CHECK_STR(v.displayString(), "2023.13.40");
    V feb("d2023.2.30");
    CHECK_STR(feb.displayString(), "2023.2.30");
  }
  // the release types in the display string
  CHECK_STR(V("1.0 alpha").displayString(), "1.0alpha");
  CHECK_STR(V("1.2.3beta").displayString(), "1.2.3beta");
  CHECK_STR(V("1.0rc1").displayString(), "1.0rc1");
  CHECK_STR(V("1.0 rc").displayString(), "1.0rc");
  CHECK_STR(V("1.1.0-beta.18").displayString(3), "1.1.0beta-.18");
  CHECK_STR(V(1, 0, 0, V::RELEASE_ALPHA).displayString(), "1.0alpha");
  CHECK_STR(V(1, 0, 0, V::RELEASE_BETA).displayString(), "1.0beta");
  CHECK_STR(V(1, 0, 0, V::RELEASE_CANDIDATE).displayString(), "1.0rc");
  CHECK_STR(V(1, 0, 0, V::RELEASE_PREALPHA).displayString(), "1.0 pre-alpha");
  CHECK_STR(V(1, 0, 0, V::RELEASE_ALPHA).canonicalString(), "1.0.0.0a");
  CHECK_STR(V(1, 0, 0, V::RELEASE_BETA).canonicalString(), "1.0.0.0b");

  // the fourth number decides when the first three are equal
  CHECK(V("1.0.0.1") < V("1.0.0.2"));
  CHECK(!(V("1.0.0.2") < V("1.0.0.1")));
  CHECK(V(1, 0, 0, 1, V::RELEASE_FINAL) < V(1, 0, 0, 2, V::RELEASE_FINAL));
  CHECK(V("2.5.10.3") > V("2.5.10.2"));
  CHECK(V("2.5.10.3") <= V("2.5.10.3"));
  CHECK(V("2.5.10.3") >= V("2.5.10.3"));
  CHECK(V("2.5.10.3") != V("2.5.10.4"));

  // MO2 Revamped's own releases, as the updater compares them
  const char* order[] = {"1.0.9",           "1.1.0-alpha.1", "1.1.0-alpha.12", "1.1.0-beta.1",
                         "1.1.0-beta.9",    "1.1.0-beta.10", "1.1.0-beta.18",  "1.1.0-rc.1",
                         "1.1.0-rc.2",      "1.1.0",         "1.1.1-beta.1",   "1.2.0"};
  for (size_t i = 0; i + 1 < std::size(order); ++i) {
    for (size_t j = i + 1; j < std::size(order); ++j) {
      CHECK(V(order[i]) < V(order[j]));
      CHECK(!(V(order[j]) < V(order[i])));
      CHECK(V(order[j]) > V(order[i]));
    }
  }
  // from the published beta 18 to 2.0.0
  const char* upgrade[] = {"1.1.0-beta.18", "2.0.0-beta.1", "2.0.0-rc.1", "2.0.0",
                           "2.0.1-beta.1"};
  for (size_t i = 0; i + 1 < std::size(upgrade); ++i) {
    for (size_t j = i + 1; j < std::size(upgrade); ++j) {
      CHECK(V(upgrade[i]) < V(upgrade[j]));
      CHECK(V(upgrade[j]) > V(upgrade[i]));
    }
  }
  CHECK(V("v2.0.0") == V("2.0.0"));
  CHECK(V("2.0.0") == V("2.0"));
  CHECK(V("1.1.0-beta.18") == V("1.1.0-beta.18"));
  CHECK(V("v1.1.0-beta.18") == V("1.1.0-beta.18"));
  // a dev build is not a release type of its own: its text decides among finals
  CHECK(V("1.1.0") < V("1.1.0-dev.3"));
  CHECK(V("1.1.0-beta.18") < V("1.1.0-dev.3"));
  CHECK(V("1.1.0-dev.3") < V("1.1.0-dev.10"));
  CHECK(!(V("1.1.0-dev.10") < V("1.1.0-dev.3")));
  CHECK(V("1.1.0-dev.9") < V("1.1.0-dev.10"));
  CHECK(V("1.1.0-dev.2") < V("1.1.0-dev.12"));
  CHECK(V("1.0 SE9") < V("1.0 SE10"));
  CHECK(!(V("1.0 SE9") < V("1.0 SE09")) && !(V("1.0 SE09") < V("1.0 SE9")));
  CHECK(V("1.0 SE") < V("1.0 SE1"));
  CHECK(V("1.0 SE1") < V("1.0 SEa"));
  CHECK(V("1.0 SE1a") < V("1.0 SE1b"));
  CHECK(V("1.0 SE1a2") < V("1.0 SE1a10"));
  // invalid is below everything valid, and equal to another invalid
  CHECK(V() < V("0.0.1"));
  CHECK(!(V("0.0.1") < V()));
  CHECK(!(V() < V()));
  // date versions are below regular ones, whatever the numbers
  CHECK(V("d2024.1.1") < V("0.0.1"));
  CHECK(!(V("0.0.1") < V("d2024.1.1")));
  CHECK(V("d2023.1.1") < V("d2024.1.1"));
  // decimals compare as numbers: 1.05 is before 1.5 (as 1.50)
  CHECK(V("1.05") < V("1.5"));
  CHECK(V("1.5") < V("1.10"));
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  executables();
  requirements();
  interfaces();
  fileInfo();
  errorCodes();
  versions();
  return uitest::finish("test_logic");
}
