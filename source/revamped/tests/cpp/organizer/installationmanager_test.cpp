// MO2 Revamped: tests for the installation manager itself (installationmanager.cpp, with the real
// installationdecisions.cpp, installslots.cpp, mergestaging.cpp and winrarfallback.cpp under it): real
// small zip archives made here, opened by the archive library MO2 uses, fake installer plugins and a
// fake host (installhost.h) standing in for the plugin container, the mod list, the settings and the
// windows. Build and run: coverage.ps1 -Only organizer -OnlyTests installationmanager_test
#include "installationmanager.h"

#include "../fault_seam.h"

#include "installtest_kit.h"
#include "archivebudget.h"
#include "questionboxmemory.h"
#include "installslots.h"
#include "shared/util.h"
#include "testerevents.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QTextDocument>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <thread>

#include <sddl.h>

// installationmanager.cpp reads the names Nexus gives as HTML through texteditor.cpp (a widget file): a
// plain document stands in for it here
QString htmlToPlainText(const QString& html)
{
  QTextDocument document;
  document.setHtml(html);
  return document.toPlainText();
}

using namespace insttest;
using MOBase::GuessedValue;
using MOBase::IPluginInstaller;
using kit::write;
using R = IPluginInstaller::EInstallResult;
using Act = IInstallHost::OverwriteAction;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

namespace
{
BoxCloser* g_closer = nullptr;
std::atomic<const char*> g_current{""};

bool ok(const InstallationResult& r)
{
  return static_cast<bool>(r);
}

bool exists(const QString& path)
{
  return QFileInfo::exists(path);
}

bool logged(const char* text)
{
  return kit::logHas(text, false);
}

HANDLE hold(const QString& path)
{
  // an antivirus may still be looking at a file just written
  HANDLE h = INVALID_HANDLE_VALUE;
  for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i) {
    h = CreateFileW(path.toStdWString().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
      ::Sleep(50);
    }
  }
  CHECK(h != INVALID_HANDLE_VALUE);
  return h;
}

// the rights of a file or folder, as an SDDL list
bool setRights(const QString& path, const wchar_t* sddl)
{
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd,
                                                            nullptr)) {
    return false;
  }
  const bool ok =
      SetFileSecurityW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                       DACL_SECURITY_INFORMATION, sd) != FALSE;
  LocalFree(sd);
  return ok;
}

void release(HANDLE h)
{
  if (h != INVALID_HANDLE_VALUE) {
    CloseHandle(h);
  }
}

// an install of its own: folders, a host with one simple installer, a manager
struct Env
{
  QString root, mods, downloads;
  FakeHost host;
  SimpleInstaller simple;
  std::unique_ptr<InstallationManager> mgr;
  std::vector<QString> replaced;

  explicit Env(const char* name)
  {
    g_current = name;
    root      = kit::scratch(name);
    mods      = root + "/mods";
    downloads = root + "/downloads";
    QDir().mkpath(mods);
    QDir().mkpath(downloads);
    host.plugins = {&simple};
    mgr          = std::make_unique<InstallationManager>(&host);
    mgr->setModsDirectory(mods);
    mgr->setDownloadDirectory(downloads);
    simple.setInstallationManager(mgr.get());
    QObject::connect(mgr.get(), &InstallationManager::modReplaced, [this](const QString f) {
      replaced.push_back(f);
    });
    g_closer->texts.clear();
    kit::logLines().clear();
  }

  QString zip(const QString& name, const std::vector<ZipFile>& files,
              const QByteArray& password = {}, const QString& folder = {})
  {
    const QString dir = folder.isEmpty() ? downloads : folder;
    QDir().mkpath(dir);
    write(dir + "/" + name, zipOf(files, password));
    return dir + "/" + name;
  }

  InstallationResult install(const QString& archive, const QString& modName = {}, int modID = 0)
  {
    GuessedValue<QString> name;
    if (!modName.isEmpty()) {
      name.update(modName, MOBase::GUESS_USER);
    }
    return mgr->install(archive, name, modID);
  }

  QString mod(const QString& name) const { return mods + "/" + name; }
  QVariant meta(const QString& modName, const QString& key) const
  {
    QSettings s(mods + "/" + modName + "/meta.ini", QSettings::IniFormat);
    return s.value(key);
  }
  QByteArray read(const QString& path) const { return kit::read(path); }
};

std::vector<ZipFile> simpleFiles()
{
  return {{"readme.txt", "hello"}, {"textures/", {}}, {"textures/a.dds", "dds"}};
}

// a mod folder that is installed already
void makeInstalled(Env& e, const QString& name, const QByteArray& meta = "")
{
  write(e.mod(name) + "/old.txt", "old");
  write(e.mod(name) + "/readme.txt", "old readme");
  if (!meta.isEmpty()) {
    write(e.mod(name) + "/meta.ini", meta);
  }
}

// the dialogs that wait for the user in a thread of their own: answers them by pressing the button
void waitFor(const std::function<bool()>& done, int ms = 10000)
{
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (!done() && std::chrono::steady_clock::now() < end) {
    QApplication::processEvents(QEventLoop::AllEvents, 20);
  }
}

// ---------------------------------------------------------------------------------------------
void testBasic()
{
  Env e("im-basic");
  const QString a = e.zip("Cool Mod-77-1-2.zip",
                          {{"readme.txt", "hello"},
                           {"textures/", {}},
                           {"textures/a.dds", "dds"},
                           {"INI Tweaks/x.ini", "i"}});
  e.mgr->notifyInstallationStart(a, false, nullptr);
  CHECK(e.simple.m_Starts.size() == 1 && !e.simple.m_StartMods[0]);
  CHECK(!e.mgr->isRunning());

  const auto r = e.install(a);
  CHECK(ok(r));
  CHECK(r.name() == "Cool Mod");
  CHECK(r.hasIniTweaks());
  CHECK(!r.merged() && !r.replaced() && !r.mergedOrReplaced());
  CHECK(e.read(e.mod("Cool Mod/readme.txt")) == "hello");
  CHECK(e.read(e.mod("Cool Mod/textures/a.dds")) == "dds");
  CHECK(e.meta("Cool Mod", "modid").toInt() == 77);
  CHECK(e.meta("Cool Mod", "version").toString() == "1.2");
  CHECK(e.meta("Cool Mod", "installationFile").toString() == "Cool Mod-77-1-2.zip");
  CHECK(!e.mgr->isRunning() && !e.mgr->wasCancelled());
  e.mgr->notifyInstallationEnd(r, nullptr);
  CHECK(e.simple.m_EndResults.size() == 1 && e.simple.m_EndResults[0] == R::RESULT_SUCCESS);
  // an installer that throws there (OMOD saving a plugin list that can't be replaced) is
  // reported, not let through to the event loop
  e.simple.m_ThrowOnEnd = true;
  e.mgr->notifyInstallationEnd(r, nullptr);
  e.simple.m_ThrowOnEnd = false;
  CHECK(e.simple.m_EndResults.size() == 2);
  CHECK(logged("Simple failed after the installation: the list stayed"));
  e.simple.m_EndResults.pop_back();
  // the installer the user turned off hears nothing
  e.host.disabled.insert(&e.simple);
  e.mgr->notifyInstallationStart(a, true, nullptr);
  e.mgr->notifyInstallationEnd(r, nullptr);
  CHECK(e.simple.m_Starts.size() == 1 && e.simple.m_EndResults.size() == 1);
  CHECK(e.mgr->getSupportedExtensions().contains("zip"));

  // an archive outside the downloads folder is known by its whole path; a mod id passed in wins
  Env f("im-basic2");
  const QString b = f.zip("Other.zip", simpleFiles(), {}, f.root + "/elsewhere");
  const auto r2   = f.install(b, "Given Name", 5);
  CHECK(r2 && r2.name() == "Given Name");
  CHECK(QDir::fromNativeSeparators(f.meta("Given Name", "installationFile").toString()) ==
        QDir::fromNativeSeparators(b));
  CHECK(f.meta("Given Name", "modid").toInt() == 5);
  // the mod id the file's name says is not the one passed in
  const QString c = f.zip("Named-9-1-0.zip", simpleFiles());
  const auto r3   = f.install(c, {}, 3);
  CHECK(r3 && f.meta("Named", "modid").toInt() == 3);
  CHECK(logged("passed mod id: 3, guessed id: 9"));
}

void testMetaFile()
{
  Env e("im-meta");
  e.host.categories[4] = 9;
  const QString a      = e.zip("Pack.zip", simpleFiles());
  write(a + ".meta",
        "[General]\ngameName=skyrimspecialedition\nmodID=555\nname=<b>Pretty</b> Name\n"
        "modName=Nice Mod\nversion=2.0\nnewestVersion=2.5\ncategory=4\nrepository=Nexus\n"
        "fileCategory=3\n");
  const auto r = e.install(a);
  CHECK(r && r.name() == "Nice Mod");
  CHECK(e.meta("Nice Mod", "modid").toInt() == 555);
  CHECK(e.meta("Nice Mod", "version").toString() == "2.0");
  CHECK(e.meta("Nice Mod", "newestVersion").toString() == "2.5");
  CHECK(e.meta("Nice Mod", "category").toString() == "9");
  CHECK(e.meta("Nice Mod", "nexusCategory").toInt() == 4);
  CHECK(e.meta("Nice Mod", "repository").toString() == "Nexus");
  CHECK(e.meta("Nice Mod", "nexusFileStatus").toInt() == 3);
  CHECK(e.meta("Nice Mod", "gameName").toString() == "skyrimspecialedition");
  CHECK(e.host.categoryGames == QStringList{"skyrimspecialedition"});

  // a Nexus category with no entry in the mapping: the install goes on without one
  Env f("im-meta2");
  const QString b = f.zip("Pack2.zip", simpleFiles());
  write(b + ".meta", "[General]\nmodID=1\nname=Plain\ncategory=7\n");
  const auto r2 = f.install(b);
  CHECK(r2 && f.meta("Plain", "category").toString() == "0");
  CHECK(f.meta("Plain", "nexusCategory").toInt() == 7);
  CHECK(logged("no mapping"));
  CHECK(f.host.categoryAsks == std::vector<int>{7});
  CHECK(f.host.categoryGames == QStringList{QString()});
}

void testInstalledCategories()
{
  // Nexus sync can complete while the installer is choosing files.
  Env late("im-category-late");
  const auto pending = late.zip("Pending.zip", simpleFiles());
  write(pending + ".meta",
        "[General]\nmodID=5\ngameName=SkyrimSE\ncategory=42\nrepository=Nexus\n");
  late.simple.m_Do = [&](auto&, auto&) {
    CHECK(late.host.categoryAsks.empty());
    late.host.categories[42] = 17;
  };
  CHECK(ok(late.install(pending, "Pending")));
  CHECK(late.host.categoryAsks == std::vector<int>{42});
  CHECK(late.host.categoryGames == QStringList{"SkyrimSE"});
  CHECK(late.meta("Pending", "category").toInt() == 17);
  CHECK(late.meta("Pending", "nexusCategory").toInt() == 42);

  // IDs belonging to another repository must not pick a local Nexus mapping.
  Env external("im-category-other");
  external.host.categories[42] = 17;
  const auto foreign = external.zip("External.zip", simpleFiles());
  write(foreign + ".meta", "[General]\nmodID=5\ncategory=42\nrepository=Other\n");
  CHECK(ok(external.install(foreign, "External")));
  CHECK(external.host.categoryAsks.empty());
  CHECK(external.meta("External", "category").toInt() == 0);
  CHECK(!external.meta("External", "nexusCategory").isValid());
  CHECK(external.meta("External", "repository").toString() == "Other");

  for (const auto action : {Act::Merge, Act::Replace}) {
    const bool merge = action == Act::Merge;
    // With no game in the download, resolve against the existing mod's page.
    // A missing local mapping must not erase the remote category.
    Env old(merge ? "im-category-old-merge" : "im-category-old-replace");
    makeInstalled(old, "Old", "[General]\ngameName=Fallout4\nmodid=5\ncategory=0\n");
    old.host.overwrites.push_back(IInstallHost::OverwriteAnswer{action, false});
    const auto legacy = old.zip("Old.zip", simpleFiles());
    write(legacy + ".meta", "[General]\nmodID=5\ncategory=42\nrepository=Nexus\n");
    CHECK(ok(old.install(legacy, "Old")));
    CHECK(old.host.categoryGames == QStringList{"Fallout4"});
    CHECK(old.meta("Old", "gameName").toString() == "Fallout4");
    CHECK(old.meta("Old", "category").toString() == "0");
    CHECK(old.meta("Old", "nexusCategory").toInt() == 42);

    Env e(merge ? "im-category-merge" : "im-category-replace");
    e.host.categories[42] = 17;
    makeInstalled(e, "Interface", "[General]\nmodid=64532\ncategory=\"48,9\"\nnotes=mine\n");
    e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{action, false});
    // A mod packed from another instance can carry root metadata. Its
    // nested files with the same name must still be extracted as usual.
    const auto archive = e.zip("Interface.zip",
        {{"Meta.ini", "[General]\ncategory=13\nnotes=author\n"},
         {"sub/meta.ini", "mod data"}, {"texture.dds", "new"}});
    write(archive + ".meta",
          "[General]\nmodID=64532\ngameName=SkyrimSE\ncategory=42\nrepository=Nexus\n");
    const auto result = e.install(archive, "Interface");
    CHECK(ok(result) && result.merged() == merge && result.replaced() == !merge);
    CHECK(e.meta("Interface", "category").toString() == "48,9");
    CHECK(e.meta("Interface", "notes").toString() == "mine");
    CHECK(e.meta("Interface", "nexusCategory").toInt() == 42);
    CHECK(e.read(e.mod("Interface/sub/meta.ini")) == "mod data");
    CHECK(e.read(e.mod("Interface/texture.dds")) == "new");
  }
}

// ---------------------------------------------------------------------------------------------
void testRefusals()
{
  Env e("im-refuse");
  // a file that is no archive
  write(e.downloads + "/tool.exe", "MZ");
  CHECK(e.install(e.downloads + "/tool.exe").result() == R::RESULT_FAILED);
  CHECK(logged("can't install .exe"));
  write(e.downloads + "/thing.omod", "x");
  CHECK(e.install(e.downloads + "/thing.omod").result() == R::RESULT_FAILED);
  CHECK(logged("OMOD"));

  // an archive nothing can open, and no installer taking its name
  write(e.downloads + "/broken.zip", "this is no zip file at all");
  e.host.script.failOpen = true;
  const auto r           = e.install(e.downloads + "/broken.zip");
  CHECK(r.result() == R::RESULT_NOTATTEMPTED);
  e.host.script.failOpen = false;
  CHECK(logged("None of the available installer plugins"));

  // installers that are all off, or not there
  Env f("im-refuse2");
  f.host.disabled.insert(&f.simple);
  CHECK(f.install(f.zip("a.zip", simpleFiles())).result() == R::RESULT_NOTATTEMPTED);
  f.host.plugins = {nullptr};
  CHECK(f.install(f.zip("b.zip", simpleFiles())).result() == R::RESULT_NOTATTEMPTED);
  CHECK(f.mgr->getSupportedExtensions().contains("7z"));
  f.host.plugins.clear();
  f.mgr->notifyInstallationStart("x", false, nullptr);
}

void testInvalidHandler()
{
  FakeHost host;
  host.script.invalid = true;
  bool thrown         = false;
  try {
    InstallationManager mgr(&host);
  } catch (const MOBase::MyException& e) {
    thrown = true;
    CHECK(QString(e.what()).contains("7z.dll") || QString(e.what()).contains("isn't valid") ||
          !QString(e.what()).isEmpty());
  }
  CHECK(thrown);
}

void testLogCallback()
{
  Env e("im-log");
  CHECK(static_cast<bool>(e.host.script.log));
  kit::logLines().clear();
  e.host.script.log(Archive::LogLevel::Debug, L"archive debug line");
  e.host.script.log(Archive::LogLevel::Info, L"archive info line");
  e.host.script.log(Archive::LogLevel::Warning, L"archive warning line");
  e.host.script.log(Archive::LogLevel::Error, L"archive error line");
  CHECK(logged("archive debug line") && logged("archive info line"));
  CHECK(logged("archive warning line") && logged("archive error line"));
}

// ---------------------------------------------------------------------------------------------
// the installers' loop
void testInstallers()
{
  Env e("im-installers");
  const QString a = e.zip("Pack.zip", simpleFiles());
  SimpleInstaller low;
  low.m_Name     = "Low";
  low.m_Priority = 1;
  low.m_Result   = R::RESULT_NOTATTEMPTED;
  SimpleInstaller high;
  high.m_Name     = "High";
  high.m_Priority = 50;
  high.m_Result   = R::RESULT_NOTATTEMPTED;
  e.host.plugins  = {&low, &e.simple, &high};
  // the highest priority first; an installer that doesn't attempt leaves it to the next
  const auto r = e.install(a);
  CHECK(r && high.m_Installs == 1 && e.simple.m_Installs == 1 && low.m_Installs == 0);

  // an installer that doesn't support the archive isn't asked to install
  e.simple.m_Supports = false;
  high.m_Supports     = false;
  low.m_Supports      = true;
  low.m_Result        = R::RESULT_SUCCESS;
  const auto r2       = e.install(e.zip("Pack2.zip", simpleFiles()));
  CHECK(r2 && high.m_Installs == 1 && e.simple.m_Installs == 1 && low.m_Installs == 1);
  e.simple.m_Supports = true;
  high.m_Supports     = true;

  // each result an installer can give
  struct Case
  {
    R given, expected;
    bool box;
  };
  const Case cases[] = {{R::RESULT_FAILED, R::RESULT_FAILED, true},
                        {R::RESULT_CANCELED, R::RESULT_CANCELED, false},
                        {R::RESULT_SUCCESSCANCEL, R::RESULT_SUCCESS, false},
                        {R::RESULT_CATEGORYREQUESTED, R::RESULT_CATEGORYREQUESTED, false}};
  int n = 0;
  for (const Case& c : cases) {
    Env f("im-installers2");
    f.simple.m_Result = c.given;
    g_closer->texts.clear();
    const auto r3 = f.install(f.zip(QString("c%1.zip").arg(n++), simpleFiles()));
    CHECK(r3.result() == c.expected);
    CHECK(c.box == !g_closer->texts.empty());
  }

  // a manual installer is asked after another one asked for it
  {
    Env f("im-installers3");
    SimpleInstaller auto1;
    auto1.m_Name     = "Auto";
    auto1.m_Priority = 90;
    auto1.m_Result   = R::RESULT_MANUALREQUESTED;
    SimpleInstaller auto2;
    auto2.m_Name     = "Auto 2";
    auto2.m_Priority = 80;
    f.simple.m_Manual   = true;
    f.simple.m_Priority = 5;
    f.host.plugins      = {&f.simple, &auto2, &auto1};
    const auto r4       = f.install(f.zip("m.zip", simpleFiles()));
    CHECK(r4 && auto1.m_Installs == 1 && auto2.m_Installs == 0 && f.simple.m_Installs == 1);
  }

  // an installer that finds the tree no longer an archive tree is left behind
  {
    Env f("im-installers4");
    f.simple.m_Do = [](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
      tree = std::make_shared<PlainTree>(nullptr, QString());
    };
    SimpleInstaller next;
    next.m_Name     = "Next";
    next.m_Priority = 1;
    f.host.plugins  = {&f.simple, &next};
    const auto r5   = f.install(f.zip("t.zip", simpleFiles()));
    CHECK(r5 && next.m_Installs == 0);
    CHECK(logged("incompatible"));
  }
}

// custom installers: by the tree, and by the name when the archive can't be opened
void testCustom()
{
  Env e("im-custom");
  CustomInstaller custom;
  custom.m_SupportsTree = true;
  e.host.plugins        = {&custom, &e.simple};
  e.simple.m_Result     = R::RESULT_FAILED;
  const QString a       = e.zip("Pack.zip", simpleFiles());
  auto r                = e.install(a, "Custom Mod");
  CHECK(r && custom.m_Installs == 1 && custom.m_LastArchive == a);
  CHECK(e.host.repositories.size() == 1 && e.host.repositories[0].first == "Custom Mod");
  CHECK(e.mgr->getSupportedExtensions().contains("zip"));

  // the extension isn't one of the installer's
  custom.m_Extensions = {"rar"};
  custom.m_Installs   = 0;
  e.simple.m_Result   = R::RESULT_SUCCESS;
  r                   = e.install(e.zip("Pack2.zip", simpleFiles()));
  CHECK(r && custom.m_Installs == 0 && e.simple.m_Installs == 1);

  // a custom installer that doesn't succeed
  Env f("im-custom2");
  CustomInstaller failing;
  failing.m_SupportsTree = true;
  failing.m_Result       = R::RESULT_FAILED;
  failing.m_Do           = [&] {
    // it set a mod aside, and the manager puts it back
    GuessedValue<QString> name;
    name.update("Aside", MOBase::GUESS_USER);
    write(f.mod("Aside") + "/keep.txt", "kept");
    f.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Replace, false});
    CHECK(ok(f.mgr->testOverwrite(name)));
    write(f.mod("Aside") + "/new.txt", "new");
  };
  f.host.plugins = {&failing};
  const auto r2  = f.install(f.zip("Pack.zip", simpleFiles()));
  CHECK(r2.result() == R::RESULT_FAILED);
  CHECK(exists(f.mod("Aside/keep.txt")) && !exists(f.mod("Aside/new.txt")));
  CHECK(f.mgr->replacedModRestored());
  // and one that succeeds discards what it set aside
  failing.m_Result = R::RESULT_SUCCESS;
  write(f.mod("Aside") + "/keep.txt", "kept");
  const auto r3 = f.install(f.zip("Pack3.zip", simpleFiles()));
  CHECK(r3.result() == R::RESULT_SUCCESS);
  CHECK(exists(f.mod("Aside/new.txt")) && !exists(f.mod("Aside/keep.txt")));

  // an archive that can't be opened goes to the installer that takes its name
  Env g("im-custom3");
  g.host.script.failOpen = true;
  CustomInstaller byName;
  byName.m_SupportsTree = false;
  byName.m_SupportsName = true;
  g.host.plugins        = {&byName, &g.simple};
  write(g.downloads + "/odd.zip", "odd");
  const auto r4 = g.install(g.downloads + "/odd.zip", "Odd");
  CHECK(r4 && byName.m_Installs == 1 && g.simple.m_Installs == 0);
  byName.m_SupportsName = false;
  CHECK(g.install(g.downloads + "/odd.zip", "Odd").result() == R::RESULT_NOTATTEMPTED);
}

// Stand in for 2.0.0's C# plugin. Never load a managed runtime or run code
// from an archive. Declining must stop the install, even in a collection.
void testCollectionScriptConsent()
{
  Env e("im-collection-consent");
  const auto previous = qApp->property("mo2r.collectionInstall");
  const auto restore  = qScopeGuard([&] {
    qApp->setProperty("mo2r.collectionInstall", previous);
  });
  qApp->setProperty("mo2r.collectionInstall", true);
  e.simple.m_Name   = "Fomod Installer C#";
  e.simple.m_Result = R::RESULT_CANCELED;
  e.simple.m_Do     = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>&) {
    CHECK(!qApp->property("mo2r.collectionInstall").toBool());
    QDialog prompt;
    prompt.setObjectName("FomodCSharpPredialog");
    QPushButton run("Install", &prompt);
    run.setDefault(true);
    prompt.show();
    CHECK(!run.isDefault() && !run.autoDefault());
  };
  const auto result = e.install(e.zip("Consent.zip", simpleFiles()), "Consent");
  CHECK(e.simple.m_Installs == 1);
  CHECK(result.result() == R::RESULT_CANCELED);
  CHECK(!exists(e.mod("Consent")));
  CHECK(qApp->property("mo2r.collectionInstall").toBool());

  // A second mod using XML still has the collection's ordinary workflow.
  e.simple.m_Name   = "Fomod Installer";
  e.simple.m_Result = R::RESULT_SUCCESS;
  e.simple.m_Do     = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>&) {
    CHECK(qApp->property("mo2r.collectionInstall").toBool());
  };
  CHECK(ok(e.install(e.zip("Normal.zip", simpleFiles()), "Normal")));
  CHECK(e.simple.m_Installs == 2);
}

// a collection's file that no installer recognises goes in as it is laid out
void testCollectionLayout()
{
  Env e("im-collection");
  e.simple.m_Result   = R::RESULT_NOTATTEMPTED;
  SimpleInstaller manual;
  manual.m_Name     = "Manual";
  manual.m_Manual   = true;
  manual.m_Priority = 1;
  manual.m_Result   = R::RESULT_MANUALREQUESTED;
  e.host.plugins    = {&e.simple, &manual};
  qApp->setProperty("mo2r.collectionInstall", true);
  std::vector<int> percents;
  QObject::connect(e.mgr.get(), &InstallationManager::extractionProgress,
                   [&](int p) { percents.push_back(p); });
  const auto r = e.install(e.zip("Tool.zip", {{"tool.exe", "MZ"}}), "Tool");
  qApp->setProperty("mo2r.collectionInstall", false);
  CHECK(r && exists(e.mod("Tool/tool.exe")));
  CHECK(manual.m_Installs == 0);
  CHECK(!percents.empty() && percents.front() == 0 && percents.back() == 100);

  // the manual installer outside a collection is asked
  Env f("im-collection2");
  f.simple.m_Result = R::RESULT_NOTATTEMPTED;
  SimpleInstaller manual2;
  manual2.m_Manual = true;
  manual2.m_Result = R::RESULT_SUCCESS;
  manual2.m_Priority = 1;
  f.host.plugins     = {&f.simple, &manual2};
  CHECK(ok(f.install(f.zip("Tool.zip", {{"tool.exe", "MZ"}}), "Tool")));
  CHECK(manual2.m_Installs == 1);
  // a collection's install where the tree of the archive isn't kept
  Env g("im-collection3");
  g.simple.m_Result = R::RESULT_NOTATTEMPTED;
  g.simple.m_Do     = [](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>&) {};
  SimpleInstaller manual3;
  manual3.m_Manual   = true;
  manual3.m_Result   = R::RESULT_SUCCESS;
  manual3.m_Priority = 1;
  g.host.plugins     = {&manual3};
  // an archive that doesn't open: no tree, the manual installer is the one asked
  g.host.script.failOpen = true;
  write(g.downloads + "/bad.zip", "x");
  qApp->setProperty("mo2r.collectionInstall", true);
  const auto r3 = g.install(g.downloads + "/bad.zip", "Bad");
  qApp->setProperty("mo2r.collectionInstall", false);
  CHECK(r3.result() == R::RESULT_NOTATTEMPTED);
}

// ---------------------------------------------------------------------------------------------
// A rejected metadata request is side-effect free. The next selection still
// works and an ordinary file is not limited by the wizard preview policy.
void testWizardInputLimits()
{
  Env e("im-wizard-limits");
  const QByteArray large(4 * 1024 * 1024 + 1, 'x');
  const auto zip = e.zip("Wizard.zip", {{"Outer/fomod/INFO.xml", large},
                                         {"Outer/fomod/ModuleConfig.xml", "<config/>"},
                                         {"Outer/data/asset.bin", large}});
  bool checked = false;
  e.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    const auto info = tree->find("Outer/fomod/INFO.xml");
    const auto xml = tree->find("Outer/fomod/ModuleConfig.xml");
    const auto asset = tree->find("Outer/data/asset.bin");
    CHECK(info && xml && asset);
    if (!info || !xml || !asset)
      return;
    const auto before = e.host.script.extracts;
    bool rejected = false;
    try {
      e.mgr->extractFiles({xml, info}, true);
    } catch (const MOBase::MyException& ex) {
      rejected = QString::fromUtf8(ex.what()).contains("metadata or preview");
    }
    CHECK(rejected && e.host.script.extracts == before);
    const QString valid = e.mgr->extractFile(xml, true);
    CHECK(!valid.isEmpty() && e.read(valid) == "<config/>");
    CHECK(!exists(QFileInfo(valid).dir().filePath("INFO.xml")));
    auto selection = tree->createOrphanTree();
    CHECK(selection->copy(asset, "asset.bin") != nullptr);
    tree = std::move(selection);
    checked = true;
  };
  CHECK(ok(e.install(zip, "Wizard")));
  CHECK(checked && QFileInfo(e.mod("Wizard/asset.bin")).size() == large.size());
  CHECK(!exists(e.mod("Wizard/Outer/fomod/INFO.xml")));
}

// A FOMOD inside a single wrapper must still have one wrapper when the ZIP
// spells the same folder differently in the XML and variant paths.
void testMixedCaseFomodArchive()
{
  Env e("im-mixed-case-fomod");
  const auto zip = e.zip("Mixed.zip", {{"Package/fomod/ModuleConfig.xml", "<config/>"},
                                        {"package/variants/One.esp", "first"},
                                        {"PACKAGE/VARIANTS/Two.esp", "second"}});
  e.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    CHECK(tree->size() == 1 && tree->at(0)->isDir());
    const auto xml = tree->find("package/FOMOD/ModuleConfig.xml");
    const auto one = tree->find("package/variants/One.esp");
    const auto two = tree->find("package/variants/Two.esp");
    CHECK(xml && one && two);
    if (!xml || !one || !two) {
      return;
    }
    CHECK(e.read(e.mgr->extractFile(xml, true)) == "<config/>");
    auto selection = tree->createOrphanTree();
    CHECK(selection->copy(two, "Chosen.esp") != nullptr);
    tree = std::move(selection);
  };
  CHECK(ok(e.install(zip, "Mixed")));
  CHECK(e.read(e.mod("Mixed/Chosen.esp")) == "second");
  CHECK(!exists(e.mod("Mixed/Package")));
}

// installers that extract and create files themselves
void testInstallerExtracts()
{
  Env e("im-extracts");
  const QString a = e.zip("Pack.zip",
                          {{"keep.txt", "keep"},
                           {"docs/", {}},
                           {"docs/guide.txt", "guide"},
                           {"docs/more/", {}},
                           {"docs/more/deep.txt", "deep"}});
  QStringList extracted;
  QString single;
  QString created;
  e.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    auto* im = e.mgr.get();
    const auto guide = tree->find("docs/guide.txt");
    const auto deep  = tree->find("docs/more/deep.txt");
    const auto docs  = tree->find("docs");
    single = im->extractFile(guide, true);
    // the folder is no file: only the other two are extracted
    extracted = im->extractFiles({docs, deep, tree->find("keep.txt")}, false);
    // a file the installer makes up
    auto entry = tree->addFile("made/by/installer.txt", true);
    created    = im->createFile(entry);
    write(created, "made");
    // one it makes and drops
    auto dropped = tree->addFile("dropped.txt", true);
    im->createFile(dropped);
    tree->erase(dropped);
    // a tree entry that is no longer in the tree
    tree->erase(tree->find("keep.txt"));
  };
  const auto r = e.install(a, "Extracts");
  CHECK(ok(r));
  CHECK(extracted.size() == 2);
  CHECK(!single.isEmpty());
  CHECK(e.read(e.mod("Extracts/made/by/installer.txt")) == "made");
  CHECK(!exists(e.mod("Extracts/dropped.txt")));
  CHECK(!exists(e.mod("Extracts/keep.txt")));
  CHECK(exists(e.mod("Extracts/docs/guide.txt")));
  // what was extracted to the temporary folder is gone
  CHECK(!exists(single));
  CHECK(!created.isEmpty() && QFileInfo(created).fileName().startsWith("mo2-install"));
}

// ---------------------------------------------------------------------------------------------
// the extraction: its window, its progress, its cancel and its failures
void testExtraction()
{
  // slow, with a window and its progress; the window is cancelled
  Env e("im-extract");
  e.host.script.extractMs = 6000;
  QTimer::singleShot(600, [] {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      auto* dlg = qobject_cast<QProgressDialog*>(w);
      if (dlg != nullptr && dlg->isVisible()) {
        dlg->close();
      }
    }
  });
  const auto r = e.install(e.zip("Slow.zip", simpleFiles()), "Slow");
  std::printf("slow cancelled: result %d\n", static_cast<int>(r.result()));
  CHECK(r.result() == R::RESULT_CANCELED);
  CHECK(e.mgr->wasCancelled());
  CHECK(!exists(e.mod("Slow")));

  // slow, to the end
  Env f("im-extract2");
  f.host.script.extractMs = 400;
  const auto r2           = f.install(f.zip("Slow.zip", simpleFiles()), "Slow");
  CHECK(r2 && exists(f.mod("Slow/readme.txt")));

  // the extraction's own message: a damaged file
  Env g("im-extract3");
  g.host.script.outcome = ArchiveScript::Outcome::FailWithMessage;
  g.host.script.message = "Headers Error";
  bool thrown           = false;
  try {
    g.install(g.zip("Bad.zip", simpleFiles()), "Bad");
  } catch (const MOBase::MyException& ex) {
    thrown = true;
    CHECK(QString(ex.what()).contains("Extraction failed: Headers Error"));
  }
  CHECK(thrown);
  CHECK(!exists(g.mod("Bad")));
  // a cannot-write message with the disk not full
  g.host.script.message = "cannot create file";
  thrown                = false;
  try {
    g.install(g.zip("Bad2.zip", simpleFiles()), "Bad2");
  } catch (const MOBase::MyException& ex) {
    thrown = true;
    CHECK(QString(ex.what()).contains("cannot create file"));
  }
  CHECK(thrown);
  // The reserve stops extraction before a write fails. A wizard can
  // select the same entry for more than one output. Count all copies.
  {
    using Budget = Revamped::ExtractionBudget;
    Budget limited(Budget::reserve + 8192);
    CHECK(limited.admit(4096, 2));
    CHECK(!limited.admit(1, 1));
    Budget big(1LL << 40);
    CHECK(!big.admit(UINT64_MAX, 2));
    CHECK(!big.admit(Budget::limit, 2));
    CHECK(big.admit(Budget::limit, 1));

    // Use numeric sizes rather than creating large fixtures on disk.
    constexpr quint64 gib = 1ULL << 30;
    CHECK(Budget::expansionLimit(-1) == Budget::limit);
    CHECK(Budget::expansionLimit(0) == gib);
    CHECK(Budget::expansionLimit(1) == gib);
    CHECK(Budget::expansionLimit(1LL << 20) == 4 * gib);
    CHECK(Budget::expansionLimit(32LL << 20) == Budget::limit);
    CHECK(Budget::expansionLimit(INT64_MAX) == Budget::limit);
    Budget compressed(1LL << 40, 1LL << 20);
    CHECK(!compressed.admit(2 * gib + 1, 2));
    CHECK(compressed.admit(2 * gib, 2));
    CHECK(!compressed.admit(1, 1));
    Budget roomy(1LL << 40, 3 * gib);
    CHECK(roomy.admit(80 * gib, 1));
    CHECK(roomy.admit(48 * gib, 1));
    Budget scarce(Budget::reserve + 8192, 1LL << 20);
    CHECK(!scarce.admit(8193, 1));
    CHECK(scarce.admit(4096, 2));
  }
  // With only 1 MiB free, reject before extraction and leave no partial mod.
  {
    faultseam::FailImport<BOOL, LPCWSTR, PULARGE_INTEGER, PULARGE_INTEGER, PULARGE_INTEGER>
        space("GetDiskFreeSpaceExW", L"Qt6Core.dll", TRUE, 0,
              [](LPCWSTR, PULARGE_INTEGER avail, PULARGE_INTEGER total,
                 PULARGE_INTEGER freeBytes) {
                for (PULARGE_INTEGER v : {avail, freeBytes}) {
                  if (v != nullptr) {
                    v->QuadPart = 1024 * 1024;
                  }
                }
                if (total != nullptr) {
                  total->QuadPart = 100ull << 30;
                }
                return true;
              });
    thrown = false;
    try {
      g.install(g.zip("Full.zip", simpleFiles()), "Full");
    } catch (const MOBase::MyException& ex) {
      thrown = true;
      CHECK(QString(ex.what()).contains("Not enough free space or extraction limit exceeded"));
    }
    CHECK(thrown && space.failed() > 0);
    CHECK(!exists(g.mod("Full")));
  }
  // no message, only the handler's last error
  g.host.script.outcome = ArchiveScript::Outcome::FailSilently;
  thrown                = false;
  try {
    g.install(g.zip("Bad3.zip", simpleFiles()), "Bad3");
  } catch (const MOBase::MyException& ex) {
    thrown = true;
    CHECK(QString(ex.what()).contains("Extraction failed"));
  }
  CHECK(thrown);
  // a message with a result that says success
  g.host.script.outcome = ArchiveScript::Outcome::MessageButOk;
  g.host.script.message = "Unexpected end";
  thrown                = false;
  try {
    g.install(g.zip("Bad4.zip", simpleFiles()), "Bad4");
  } catch (const MOBase::MyException&) {
    thrown = true;
  }
  CHECK(thrown);
  // an extraction cancelled in a thread without a window (a silent one)
  Env h("im-extract4");
  h.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    h.host.script.extractMs = 3000;
    std::thread([&] {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      h.mgr->cancelExtraction();
    }).detach();
    const QStringList got = h.mgr->extractFiles({tree->find("readme.txt")}, true);
    h.host.script.extractMs = 0;
    CHECK(got.isEmpty());
  };
  const auto r4 = h.install(h.zip("Silent.zip", simpleFiles()), "Silent");
  CHECK(r4.result() == R::RESULT_SUCCESS);
}

// ---------------------------------------------------------------------------------------------
// the question when the mod is installed already (testOverwrite() called as the installers call it)
void testOverwrite()
{
  Env e("im-overwrite");
  GuessedValue<QString> fresh;
  fresh.update("Fresh", MOBase::GUESS_USER);
  const auto r = e.mgr->testOverwrite(fresh);
  CHECK(r && exists(e.mod("Fresh")) && !r.merged() && !r.replaced());
  e.mgr->removeUnfinishedNewMod();
  CHECK(e.mgr->newModRemoved() && !exists(e.mod("Fresh")));
  e.mgr->removeUnfinishedNewMod();  // nothing is left to remove

  // installed, the guess differs in case, nobody answers
  makeInstalled(e, "Cool");
  GuessedValue<QString> name;
  name.update("cool", MOBase::GUESS_USER);
  CHECK(e.mgr->testOverwrite(name).result() == R::RESULT_CANCELED);
  CHECK(QString(name) == "Cool" && e.host.overwriteMods == std::vector<QString>{"Cool"});

  // chosen, but with no action
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::None, false});
  CHECK(e.mgr->testOverwrite(name).result() == R::RESULT_CANCELED);

  // merge, with and without a backup
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  auto merged = e.mgr->testOverwrite(name);
  CHECK(merged && merged.merged() && !merged.replaced());
  e.host.keepBackup = true;
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  merged = e.mgr->testOverwrite(name);
  CHECK(merged && merged.merged());
  CHECK(exists(e.mods + "/Cool_backup/old.txt"));
  CHECK(e.host.keepBackupSet == std::vector<bool>({false, false, true}));

  // a backup that can't be made: the installed mod is gone when it is copied
  e.host.onKeepBackupSet = [&] { QDir(e.mod("Cool")).removeRecursively(); };
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  const auto noBackup = e.mgr->testOverwrite(name);
  e.host.onKeepBackupSet = nullptr;
  CHECK(noBackup.result() == R::RESULT_CANCELED);
  CHECK(logged("Failed to create backup"));
  CHECK(!exists(e.mods + "/Cool_backup2"));  // the half-made copy is gone
  makeInstalled(e, "Cool");

  // a file of the installed mod that can't be copied (another program holds it):
  // the install is cancelled, the mod is as it was, only the copy made just now
  // goes (a read-only file and a folder in it too) and the file is named
  write(e.mod("Cool") + "/a_readonly.txt", "r");
  CHECK(QFile::setPermissions(e.mod("Cool") + "/a_readonly.txt", QFileDevice::ReadOwner));
  write(e.mod("Cool") + "/hidden.txt", "h");
  SetFileAttributesW(QDir::toNativeSeparators(e.mod("Cool") + "/hidden.txt").toStdWString().c_str(),
                     FILE_ATTRIBUTE_HIDDEN);
  write(e.mod("Cool") + "/sub/deeper/locked.txt", "l");
  HANDLE held = hold(e.mod("Cool") + "/sub/deeper/locked.txt");
  CHECK(held != INVALID_HANDLE_VALUE);
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  const auto heldBackup = e.mgr->testOverwrite(name);
  release(held);
  CHECK(heldBackup.result() == R::RESULT_CANCELED);
  CHECK(logged("locked.txt\" could not be copied"));
  CHECK(logged("the installed mod is unchanged"));
  CHECK(!exists(e.mods + "/Cool_backup2"));
  CHECK(exists(e.mods + "/Cool_backup/old.txt"));  // the earlier backup is kept
  CHECK(exists(e.mod("Cool") + "/sub/deeper/locked.txt"));
  CHECK(exists(e.mod("Cool") + "/a_readonly.txt"));

  // nothing held: every file is in the backup, the hidden one too
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  CHECK(e.mgr->testOverwrite(name).result() == R::RESULT_SUCCESS);
  CHECK(exists(e.mods + "/Cool_backup2/sub/deeper/locked.txt"));
  CHECK(exists(e.mods + "/Cool_backup2/hidden.txt"));
  CHECK(exists(e.mods + "/Cool_backup2/a_readonly.txt"));

  // the backup folder can't be made (a file has its name): nothing is removed
  write(e.mods + "/Cool_backup3", "not a folder");
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  CHECK(e.mgr->testOverwrite(name).result() == R::RESULT_CANCELED);
  CHECK(logged("Cool_backup3\" could not be created"));
  CHECK(QFileInfo(e.mods + "/Cool_backup3").isFile());
  CHECK(QFile::remove(e.mods + "/Cool_backup3"));
  QFile::setPermissions(e.mods + "/Cool_backup2/a_readonly.txt",
                        QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  CHECK(QDir(e.mods + "/Cool_backup2").removeRecursively());
  QFile::setPermissions(e.mod("Cool") + "/a_readonly.txt",
                        QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  CHECK(QFile::remove(e.mod("Cool") + "/a_readonly.txt"));
  CHECK(QFile::remove(e.mod("Cool") + "/hidden.txt"));
  CHECK(QDir(e.mod("Cool") + "/sub").removeRecursively());
  makeInstalled(e, "Cool");

  // the mods folder lets the backup be made, but no folder inside it: cancelled, the
  // half-made copy goes
  write(e.mod("Cool") + "/sub/s.txt", "s");
  CHECK(setRights(e.mods, L"D:P(D;CIIO;0x4;;;WD)(A;OICI;FA;;;WD)"));
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  const auto noFolder = e.mgr->testOverwrite(name);
  CHECK(setRights(e.mods, L"D:P(A;OICI;FA;;;WD)"));
  CHECK(noFolder.result() == R::RESULT_CANCELED);
  CHECK(logged("the folder can't be created"));
  CHECK(!exists(e.mods + "/Cool_backup2"));
  CHECK(exists(e.mod("Cool") + "/sub/s.txt"));

  // a copy that fails and can't be removed again (nothing in it may be deleted): the
  // user is told where it is
  write(e.mod("Cool") + "/sub/locked.txt", "l");
  HANDLE keeps = hold(e.mod("Cool") + "/sub/locked.txt");
  CHECK(keeps != INVALID_HANDLE_VALUE);
  CHECK(setRights(e.mods, L"D:P(D;OICIIO;SD;;;WD)(D;CIIO;0x40;;;WD)(A;OICI;FA;;;WD)"));
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, true});
  const auto stays = e.mgr->testOverwrite(name);
  release(keeps);
  CHECK(setRights(e.mods, L"D:P(A;OICI;FA;;;WD)"));
  CHECK(stays.result() == R::RESULT_CANCELED);
  CHECK(logged("The incomplete backup could not be removed"));
  CHECK(exists(e.mods + "/Cool_backup2"));
  {
    QStringList made = {e.mods + "/Cool_backup2"};
    QDirIterator it(e.mods + "/Cool_backup2",
                    QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      made << it.next();
    }
    for (const QString& path : made) {
      CHECK(setRights(path, L"D:P(A;OICI;FA;;;WD)"));
    }
  }
  CHECK(QDir(e.mods + "/Cool_backup2").removeRecursively());
  CHECK(QDir(e.mod("Cool") + "/sub").removeRecursively());
  makeInstalled(e, "Cool");

  // install beside the installed mod, under another name; the first try is asked for a
  // name that exists, and gives none
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Rename, true});
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Rename, false});
  e.host.texts.push_back(std::nullopt);
  e.host.texts.push_back(QString(""));
  e.host.probe = "Cool";
  const auto renamed = [&] {
    e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Rename, false});
    e.host.texts.push_back(QString("Cool Two"));
    return e.mgr->testOverwrite(name);
  };
  e.host.asked.clear();
  const auto rr = renamed();
  CHECK(rr && !rr.merged() && QString(name) == "Cool Two" && exists(e.mod("Cool Two")));
  CHECK(e.host.asked.size() == 3 && e.host.asked[0].value == "Cool (2)");
  CHECK(e.host.asked[0].problem.contains("already installed"));
  e.mgr->removeUnfinishedNewMod();
  e.host.probe = "Zed";
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Rename, false});
  e.host.texts.push_back(QString("Zed"));
  GuessedValue<QString> again;
  again.update("Cool", MOBase::GUESS_USER);
  e.host.asked.clear();
  CHECK(e.mgr->testOverwrite(again) && QString(again) == "Zed");
  CHECK(e.host.asked.size() == 1 && e.host.asked[0].problem.isEmpty());
  e.mgr->removeUnfinishedNewMod();
}

void testIncompleteZip()
{
  Env e("im-incomplete-zip");
  makeInstalled(e, "Library", "[General]\nversion=1.1.0.0\n");
  write(e.mod("Library/PAK_FILES/Library.pak"), "old");
  const auto archive = e.zip("Partial.ZIP", {{"Library.pak", "new"}, {"Missing.pak", "second"}});
  auto bytes = e.read(archive);
  const auto second = bytes.indexOf("PK\x03\x04", 4);
  CHECK(second > 0);
  e.mgr->setApprovedReplacements({"Library"});
  for (const auto& partial : {bytes.left(second), bytes.chopped(1)}) {
    write(archive, partial);
    CHECK(e.install(archive, "Library").result() == R::RESULT_FAILED);
    CHECK(e.read(e.mod("Library/PAK_FILES/Library.pak")) == "old");
    CHECK(exists(e.mod("Library/old.txt")));
    CHECK(e.meta("Library", "version").toString() == "1.1.0.0");
  }
  // The longest legal comment, with a second signature inside it.
  bytes.chop(2);
  bytes.append("\xff\xff", 2);
  bytes.append(QByteArray(65531, 'x'));
  bytes.append("PK\x05\x06", 4);
  write(archive, bytes);
  CHECK(ok(e.install(archive, "Complete")));
  CHECK(e.read(e.mod("Complete/Missing.pak")) == "second");
}

// Collection downloads can have a Nexus file ID but no version or parseable name.
void testReplaceCollectionArchive()
{
  Env e("im-collection-version");
  makeInstalled(e, "Library",
                "[General]\ngameName=baldursgate3\nmodid=9832\nversion=1.1.0.0\n"
                "installationFile=Original.zip\n[installedFiles]\nsize=1\n"
                "1\\modid=9832\n1\\fileid=78079\n");
  write(e.mod("Library/PAK_FILES/Library.pak"), "old");
  const auto a = e.zip("Renamed.zip", {{"Library.pak", "new"}});
  write(a + ".meta", "[General]\ngameName=baldursgate3\nmodID=9832\nfileID=78079\n");
  e.mgr->setApprovedReplacements({"Library"});
  const auto r = e.install(a, "Library", 9832);
  CHECK(ok(r) && r.replaced());
  CHECK(!exists(e.mod("Library/old.txt")));
  CHECK(e.read(e.mod("Library/PAK_FILES/Library.pak")) == "new");
  CHECK(!exists(e.mod("Library/Library.pak")));
  CHECK(e.meta("Library", "version").toString() == "1.1.0.0");
}

void testReplace()
{
  Env e("im-replace");
  makeInstalled(e, "Cool", "[General]\ncategory=5\nnotes=mine\n");
  e.host.installFiles["Cool"] = "Cool-old.zip";
  e.mgr->setApprovedReplacements({"COOL"});
  GuessedValue<QString> name;
  name.update("Cool", MOBase::GUESS_USER);
  const auto r = e.mgr->testOverwrite(name);
  CHECK(r && r.replaced() && !r.merged());
  CHECK(e.host.overwriteMods.empty());
  CHECK(!exists(e.mod("Cool/old.txt")));
  CHECK(e.meta("Cool", "notes").toString() == "mine");
  write(e.mod("Cool") + "/new.txt", "new");
  // put back: the version that was set aside returns and what the install put in its place goes
  e.mgr->restoreReplacedMod();
  CHECK(e.mgr->replacedModRestored());
  CHECK(exists(e.mod("Cool/old.txt")) && !exists(e.mod("Cool/new.txt")));
  e.mgr->restoreReplacedMod();  // nothing is set aside

  // replaced for good: the old version goes to the Recycle Bin and the old archive is told
  CHECK(e.mgr->testOverwrite(name).replaced());
  write(e.mod("Cool") + "/new.txt", "new");
  e.mgr->discardReplacedMod();
  CHECK(e.replaced == std::vector<QString>{"Cool-old.zip"});
  CHECK(e.host.recycled.size() == 1);
  CHECK(exists(e.mod("Cool/new.txt")) && !exists(e.mod("Cool/old.txt")));
  e.mgr->discardReplacedMod();

  // a Replace nobody finished is logged by the next question
  makeInstalled(e, "Cool");
  CHECK(e.mgr->testOverwrite(name).replaced());
  CHECK(e.mgr->testOverwrite(name).replaced());
  CHECK(logged("left unfinished"));
  e.mgr->restoreReplacedMod();

  // a mod without an install file: the old archive isn't told
  Env f("im-replace2");
  makeInstalled(f, "Cool");
  f.mgr->setApprovedReplacements({"cool"});
  GuessedValue<QString> n2;
  n2.update("Cool", MOBase::GUESS_USER);
  CHECK(f.mgr->testOverwrite(n2).replaced());
  f.mgr->discardReplacedMod();
  CHECK(f.replaced.empty());

  // the Recycle Bin fails: the old version stays where it is and is told
  Env g("im-replace3");
  makeInstalled(g, "Cool");
  g.mgr->setApprovedReplacements({"cool"});
  GuessedValue<QString> n3;
  n3.update("Cool", MOBase::GUESS_USER);
  CHECK(g.mgr->testOverwrite(n3).replaced());
  g.host.recycleFails = true;
  g.mgr->discardReplacedMod();
  CHECK(logged("Recycle Bin"));
  // ... and it is a leftover of the next start
  QStringList older;
  const QStringList left = g.mgr->replacedLeftovers(&older);
  CHECK(left.size() == 1 && older.isEmpty());
  // put back while another version is in place: that one is set aside first; the Recycle Bin
  // fails, and the leftover stays as it was
  CHECK(!g.mgr->restoreLeftover(left[0]));
  CHECK(!exists(g.mod("Cool/old.txt")));
  g.host.recycleFails = false;
  g.host.recycleFails = true;
  CHECK(!g.mgr->discardLeftover(g.mgr->replacedLeftovers()[0]));
  g.host.recycleFails = false;
  CHECK(g.mgr->restoreLeftover(g.mgr->replacedLeftovers()[0]));
  CHECK(exists(g.mod("Cool/old.txt")));
  CHECK(g.mgr->replacedLeftovers().isEmpty());
  // a leftover, with nothing in its place
  CHECK(g.mgr->testOverwrite(n3).replaced());
  g.host.recycleFails = true;
  g.mgr->discardReplacedMod();
  g.host.recycleFails = false;
  QDir(g.mod("Cool")).removeRecursively();
  const QStringList l2 = g.mgr->replacedLeftovers();
  CHECK(l2.size() == 1);
  if (l2.size() != 1) {
    return;
  }
  CHECK(g.mgr->restoreLeftover(l2[0]));
  // and one dropped for good
  CHECK(g.mgr->testOverwrite(n3).replaced());
  g.host.recycleFails = true;
  g.mgr->discardReplacedMod();
  g.host.recycleFails = false;
  const QStringList l3 = g.mgr->replacedLeftovers();
  CHECK(!l3.isEmpty() && g.mgr->discardLeftover(l3[0]));
}

// what stops a Replace
void testReplaceFailures()
{
  Env e("im-replace-fail");
  makeInstalled(e, "Cool");
  e.mgr->setApprovedReplacements({"cool"});
  GuessedValue<QString> name;
  name.update("Cool", MOBase::GUESS_USER);
  // the mod can't be set aside: one of its files is in use
  HANDLE h = hold(e.mod("Cool/old.txt"));
  CHECK(e.mgr->testOverwrite(name).result() == R::RESULT_CANCELED);
  release(h);
  CHECK(logged("could not be replaced"));
  CHECK(exists(e.mod("Cool/old.txt")));
  // the first place for the set-aside folders is blocked by a file
  write(e.root + "/.mo2-replaced", "a file");
  const auto r = e.mgr->testOverwrite(name);
  CHECK(r && r.replaced());
  e.mgr->restoreReplacedMod();
  // both are
  write(e.mods + "/.mo2-replaced", "a file");
  CHECK(e.mgr->testOverwrite(name).result() == R::RESULT_CANCELED);
  CHECK(logged("could not be replaced"));
  QFile::remove(e.mods + "/.mo2-replaced");
  QFile::remove(e.root + "/.mo2-replaced");

  // the folder for the new version can't be made (the mods folder turns into a file at that
  // moment), and the old version can't be put back either
  Env f("im-replace-fail2");
  makeInstalled(f, "Cool");
  f.mgr->setApprovedReplacements({"cool"});
  GuessedValue<QString> n2;
  n2.update("Cool", MOBase::GUESS_USER);
  f.host.onInstallFileAsked = [&](const QString&) {
    QDir(f.mods).removeRecursively();
    write(f.mods, "a file");
  };
  CHECK(f.mgr->testOverwrite(n2).result() == R::RESULT_CANCELED);
  CHECK(logged("folder for the new version"));
  CHECK(logged("could not be put back") || !g_closer->texts.empty());
  QFile::remove(f.mods);
  QDir().mkpath(f.mods);
  CHECK(f.mgr->replacedLeftovers().size() == 1);

  // the old version can't be put back: the new one has a file in use
  Env g("im-replace-fail3");
  makeInstalled(g, "Cool");
  g.mgr->setApprovedReplacements({"cool"});
  GuessedValue<QString> n3;
  n3.update("Cool", MOBase::GUESS_USER);
  CHECK(g.mgr->testOverwrite(n3).replaced());
  write(g.mod("Cool/new.txt"), "new");
  h = hold(g.mod("Cool/new.txt"));
  g.mgr->restoreReplacedMod();
  release(h);
  CHECK(!g.mgr->replacedModRestored());
  CHECK(logged("failed to put back"));
}

// ---------------------------------------------------------------------------------------------
void testMergeInstall()
{
  Env e("im-merge");
  makeInstalled(e, "Old Mod", "[General]\nversion=3.0\n");
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  const auto r = e.install(e.zip("Old Mod-1-1-0.zip", {{"new.txt", "new"}, {"readme.txt", "newer"}}));
  CHECK(r && r.merged());
  CHECK(exists(e.mod("Old Mod/old.txt")) && e.read(e.mod("Old Mod/readme.txt")) == "newer");
  CHECK(e.read(e.mod("Old Mod/new.txt")) == "new");
  CHECK(e.meta("Old Mod", "version").toString() == "3.0");
  CHECK(!e.mgr->mergedModUntouched());
  CHECK(e.mgr->mergeLeftovers().empty());

  // the folders for the extraction can't be made
  Env f("im-merge2");
  makeInstalled(f, "Old Mod");
  write(f.root + "/.mo2-merging", "a file");
  write(f.mods + "/.mo2-merging", "a file");
  f.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  const auto r2 = f.install(f.zip("Old Mod.zip", simpleFiles()));
  CHECK(r2.result() == R::RESULT_FAILED && f.mgr->mergedModUntouched());
  CHECK(logged("could not be created next to"));
  // the first of the two is enough
  QFile::remove(f.mods + "/.mo2-merging");
  f.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  CHECK(ok(f.install(f.zip("Old Mod.zip", simpleFiles()))));

  // the plan of the move can't be written
  Env g("im-merge3");
  makeInstalled(g, "Old Mod");
  g.host.script.afterExtract = [](const QString& dir) {
    QDir().mkpath(QFileInfo(dir).absolutePath() + "/moving.txt");
  };
  g.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  CHECK(g.install(g.zip("Old Mod.zip", simpleFiles())).result() == R::RESULT_FAILED);
  CHECK(g.mgr->mergeLeftovers().empty());
  g.host.script.afterExtract = nullptr;

  // a folder of the mod where the archive has a file: nothing moves, the mod is as it was
  Env h("im-merge4");
  write(h.mod("Old Mod/data/inner.txt"), "inner");
  h.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  const auto r4 = h.install(h.zip("Old Mod.zip", {{"data", "a file"}, {"other.txt", "x"}}));
  CHECK(r4.result() == R::RESULT_FAILED && h.mgr->mergedModUntouched());
  CHECK(exists(h.mod("Old Mod/data/inner.txt")) && !exists(h.mod("Old Mod/other.txt")));
  CHECK(logged("The mod is as it was before"));

  // the extraction fails, or is cancelled: the mod is as it was
  Env i("im-merge5");
  makeInstalled(i, "Old Mod");
  i.host.script.outcome = ArchiveScript::Outcome::FailWithMessage;
  i.host.script.message = "Headers Error";
  i.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  bool thrown = false;
  try {
    i.install(i.zip("Old Mod.zip", simpleFiles()));
  } catch (const MOBase::MyException&) {
    thrown = true;
  }
  CHECK(thrown && i.mgr->mergedModUntouched());
  CHECK(i.read(i.mod("Old Mod/readme.txt")) == "old readme");
  i.host.script.outcome      = ArchiveScript::Outcome::FailSilently;
  i.host.script.extractError = Archive::Error::ERROR_EXTRACT_CANCELLED;
  i.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  CHECK(i.install(i.zip("Old Mod2.zip", simpleFiles()), "Old Mod").result() == R::RESULT_CANCELED);
  CHECK(i.mgr->wasCancelled());
}

// a merge that stops half way and can't be undone: its folder stays for the next start
void testMergeLeftovers()
{
  Env e("im-merge6");
  write(e.mod("Old Mod/zzz/inside.txt"), "x");
  write(e.mod("Old Mod/old.txt"), "old");
  e.host.script.afterExtract = [&](const QString& dir) {
    for (int i = 0; i < 300; ++i) {
      write(dir + QString("/b%1.txt").arg(i, 4, 10, QChar('0')), "new");
    }
    write(dir + "/a-new.txt", "new a");
    write(dir + "/zzz", "a file where the mod has a folder");
  };
  std::atomic_bool stop{false};
  std::atomic<HANDLE> held{INVALID_HANDLE_VALUE};
  std::thread watcher([&] {
    while (!stop && held == INVALID_HANDLE_VALUE) {
      if (QFileInfo::exists(e.mod("Old Mod/a-new.txt"))) {
        held = hold(e.mod("Old Mod/a-new.txt"));
      }
    }
  });
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  const auto r = e.install(e.zip("Old Mod.zip", {{"x.txt", "x"}}), "Old Mod");
  stop         = true;
  watcher.join();
  const bool both = held != INVALID_HANDLE_VALUE;
  CHECK(r.result() == R::RESULT_FAILED);
  if (!both) {
    std::printf("the watcher was too slow, the failed undo was not tested\n");
    return;
  }
  CHECK(!e.mgr->mergedModUntouched());
  CHECK(logged("could not be put back as it was") || logged("undone: false"));
  const auto leftovers = e.mgr->mergeLeftovers();
  CHECK(leftovers.size() == 1 && leftovers[0].mod == "Old Mod");
  // while held, the merge can be neither finished nor undone
  CHECK(!e.mgr->undoMerge(leftovers[0]));
  CHECK(logged("could not be undone"));
  release(held);
  CHECK(e.mgr->undoMerge(leftovers[0]));
  CHECK(e.mgr->mergeLeftovers().empty());
  CHECK(exists(e.mod("Old Mod/old.txt")) && !exists(e.mod("Old Mod/a-new.txt")));

  // one that is finished: the files still waiting go into the mod
  const QString slot = QDir::cleanPath(e.root + "/.mo2-merging/9");
  write(slot + "/new/finish.txt", "finish");
  InstallSlots::writeManifest(slot, InstallSlots::MergeManifestName, e.mods, "Old Mod");
  write(slot + "/" + InstallSlots::MergePlanName, "finish.txt\n");
  const auto found = e.mgr->mergeLeftovers();
  CHECK(found.size() == 1);
  CHECK(e.mgr->finishMerge(found[0]));
  CHECK(e.read(e.mod("Old Mod/finish.txt")) == "finish");
  CHECK(e.mgr->mergeLeftovers().empty());
  // one that can't be finished: a folder of the mod is where its file goes
  const QString slot2 = QDir::cleanPath(e.root + "/.mo2-merging/10");
  write(slot2 + "/new/zzz", "a file");
  InstallSlots::writeManifest(slot2, InstallSlots::MergeManifestName, e.mods, "Old Mod");
  write(slot2 + "/" + InstallSlots::MergePlanName, "zzz\n");
  const auto found2 = e.mgr->mergeLeftovers();
  CHECK(found2.size() == 1 && !e.mgr->finishMerge(found2[0]));
  CHECK(logged("stopped at"));
}

// the list of a merge's files goes before the files: while it can't, all of it stays
void testMergePlanGoesFirst()
{
  Env e("im-merge9");
  write(e.mod("Old Mod/old.txt"), "old");
  const QString slot = QDir::cleanPath(e.root + "/.mo2-merging/1");
  const QString plan = slot + "/" + InstallSlots::MergePlanName;
  write(slot + "/new/old.txt", "new");
  InstallSlots::writeManifest(slot, InstallSlots::MergeManifestName, e.mods, "Old Mod");
  write(plan, "old.txt\n");
  const auto found = e.mgr->mergeLeftovers();
  CHECK(found.size() == 1);
  // readable, but not to be deleted
  const HANDLE h = ::CreateFileW(QDir::toNativeSeparators(plan).toStdWString().c_str(),
                                 GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  CHECK(!found.empty() && e.mgr->finishMerge(found[0]));
  CHECK(e.read(e.mod("Old Mod/old.txt")) == "new");
  CHECK(logged("the files of a merge could not be removed"));
  ::CloseHandle(h);
  CHECK(e.read(slot + "/old/old.txt") == "old");
  // asked again: it can still be undone
  CHECK(e.mgr->mergeLeftovers().size() == 1);
  CHECK(e.mgr->undoMerge(found[0]));
  CHECK(e.read(e.mod("Old Mod/old.txt")) == "old");
  CHECK(!exists(slot) && e.mgr->mergeLeftovers().empty());
}

// the values meant for meta.ini can't be kept beside the merge: said in the log, and the
// merge goes on
void testMergeMetaUnwritable()
{
  Env e("im-merge8");
  makeInstalled(e, "Old Mod", "[General]\nversion=3.0\n");
  QString blocked;
  e.host.script.afterExtract = [&](const QString& dir) {
    blocked = QFileInfo(dir).absolutePath() + "/" +
              QString(InstallSlots::MergeMetaName);
    QDir().mkpath(blocked);
  };
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  const auto r = e.install(e.zip("Old Mod-1-1-0.zip", {{"new.txt", "new"}}), "Old Mod");
  CHECK(r && r.merged());
  CHECK(!blocked.isEmpty() && logged("the install's values could not be kept in"));
  CHECK(e.read(e.mod("Old Mod/new.txt")) == "new");
  CHECK(e.read(e.mod("Old Mod/old.txt")) == "old");
}

// a merge that stopped half way and is finished later: meta.ini gets the archive and the
// version of that install, as when the merge ends at once
void testMergeFinishMeta()
{
  Env e("im-merge7");
  write(e.mod("Versioned/zzz/inside.txt"), "x");
  write(e.mod("Versioned/meta.ini"),
        "[General]\nversion=1.0\nmodid=1\ninstallationFile=Versioned-1-1-0.zip\n");
  e.host.script.afterExtract = [&](const QString& dir) {
    for (int i = 0; i < 300; ++i) {
      write(dir + QString("/b%1.txt").arg(i, 4, 10, QChar('0')), "new");
    }
    write(dir + "/a-new.txt", "new a");
    write(dir + "/zzz", "a file where the mod has a folder");
  };
  std::atomic_bool stop{false};
  std::atomic<HANDLE> held{INVALID_HANDLE_VALUE};
  std::thread watcher([&] {
    while (!stop && held == INVALID_HANDLE_VALUE) {
      if (QFileInfo::exists(e.mod("Versioned/a-new.txt"))) {
        held = hold(e.mod("Versioned/a-new.txt"));
      }
    }
  });
  e.host.overwrites.push_back(IInstallHost::OverwriteAnswer{Act::Merge, false});
  const auto r = e.install(e.zip("Versioned-1-2-0.zip", {{"x.txt", "x"}}));
  stop         = true;
  watcher.join();
  CHECK(r.result() == R::RESULT_FAILED);
  if (held == INVALID_HANDLE_VALUE) {
    std::printf("the watcher was too slow, the finished merge's meta.ini was not tested\n");
    return;
  }
  CHECK(e.meta("Versioned", "version").toString() == "1.0");
  release(held);
  // the folder where the archive has a file goes, so the merge can be finished
  QDir(e.mod("Versioned/zzz")).removeRecursively();
  const auto leftovers = e.mgr->mergeLeftovers();
  CHECK(leftovers.size() == 1 && leftovers[0].mod == "Versioned");
  CHECK(!leftovers.empty() && e.mgr->finishMerge(leftovers[0]));
  CHECK(e.read(e.mod("Versioned/zzz")) == "a file where the mod has a folder");
  CHECK(e.meta("Versioned", "version").toString() == "2.0");
  CHECK(e.meta("Versioned", "installationFile").toString().endsWith("Versioned-1-2-0.zip"));
  CHECK(e.meta("Versioned", "modid").toInt() == 1);
  CHECK(e.mgr->mergeLeftovers().empty());
}

// ---------------------------------------------------------------------------------------------
void testInstallFailures()
{
  // the mods folder isn't there: the mod's folder can't be made
  Env e("im-failures");
  e.mgr->setModsDirectory(e.root + "/nowhere/mods");
  const auto r = e.install(e.zip("Pack.zip", simpleFiles()), "Pack");
  CHECK(r.result() == R::RESULT_FAILED);
  CHECK(logged("could not be created in the mods folder") || logged("could not be created in"));

  // a name that is no name: asked for, and not given
  Env f("im-failures2");
  write(f.downloads + "/..zip", zipOf(simpleFiles()));
  CHECK(f.install(f.downloads + "/..zip").result() == R::RESULT_FAILED);
  CHECK(!f.host.asked.empty() && f.host.asked[0].title == "Invalid name");
  // and given
  f.host.texts.push_back(QString("Given"));
  CHECK(ok(f.install(f.downloads + "/..zip")));
  CHECK(exists(f.mod("Given/readme.txt")));

  // a file an installer made that is gone when the mod is written
  Env g("im-failures3");
  g.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    auto entry        = tree->addFile("made.txt", true);
    const QString tmp = g.mgr->createFile(entry);
    QFile::remove(tmp);
  };
  CHECK(g.install(g.zip("Pack.zip", simpleFiles()), "Pack").result() == R::RESULT_FAILED);
  CHECK(!exists(g.mod("Pack")));

  // an install that is cancelled by the installed mod's question
  Env h("im-failures4");
  makeInstalled(h, "Pack");
  CHECK(h.install(h.zip("Pack.zip", simpleFiles()), "Pack").result() == R::RESULT_CANCELED);
  CHECK(exists(h.mod("Pack/old.txt")));
}

// ---------------------------------------------------------------------------------------------
void testPasswords()
{
  // an archive whose files are encrypted: the password is asked for by the extraction's thread
  Env e("im-password");
  e.host.texts.push_back(QString("secret"));
  const auto r = e.install(e.zip("Locked.zip", simpleFiles(), "secret"), "Locked");
  CHECK(r && e.read(e.mod("Locked/readme.txt")) == "hello");
  CHECK(!e.host.asked.empty() && e.host.asked[0].title == "Password required");
  CHECK(e.host.asked[0].password && e.host.asked[0].text.contains("protected with a password"));

  // a wrong one
  Env f("im-password2");
  f.host.texts.push_back(QString("wrong"));
  bool thrown = false;
  try {
    f.install(f.zip("Locked.zip", simpleFiles(), "secret"), "Locked");
  } catch (const MOBase::MyException& ex) {
    thrown = true;
    std::printf("wrong password: %s\n", ex.what());
  }
  CHECK(thrown);
  // none
  Env g("im-password3");
  g.host.texts.push_back(std::nullopt);
  const auto r3 = g.install(g.zip("Locked.zip", simpleFiles(), "secret"), "Locked");
  CHECK(r3.result() == R::RESULT_CANCELED && !g.mgr->wasCancelled());
  CHECK(!exists(g.mod("Locked/readme.txt")));

  // an archive that doesn't open before the password is typed, asks again for a wrong one
  Env h("im-password4");
  h.host.script.openPassword = L"abc";
  h.host.texts.push_back(QString("nope"));
  h.host.texts.push_back(QString("abc"));
  const auto r4 = h.install(h.zip("Locked.zip", simpleFiles()), "Locked");
  CHECK(r4 && h.host.script.passwordAsks == 2);
  CHECK(h.host.asked.size() == 2 && h.host.asked[1].text.contains("did not open"));
  // never the right one
  Env i("im-password5");
  i.host.script.openPassword = L"abc";
  for (int n = 0; n < 6; ++n) {
    i.host.texts.push_back(QString("no"));
  }
  const auto r5 = i.install(i.zip("Locked.zip", simpleFiles()), "Locked");
  CHECK(r5.result() == R::RESULT_NOTATTEMPTED);
  CHECK(i.host.script.passwordAsks == 5);
  // cancelled at the first question
  Env j("im-password6");
  j.host.script.openPassword = L"abc";
  j.host.texts.push_back(std::nullopt);
  CHECK(j.install(j.zip("Locked.zip", simpleFiles()), "Locked").result() == R::RESULT_CANCELED);

  // an installer's silent extraction of an encrypted file: the password is asked for while
  // the program's thread waits for the extraction (it hung there, the question queued to the
  // thread that waited for its answer)
  Env k("im-password7");
  k.host.texts.push_back(QString("secret"));
  k.host.texts.push_back(QString("secret"));
  QByteArray silentText;
  k.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    const QString file = k.mgr->extractFile(tree->find("readme.txt"), true);
    silentText         = file.isEmpty() ? QByteArray() : k.read(file);
  };
  std::atomic_bool finished{false};
  std::thread watchdog([&] {
    for (int i = 0; i < 400 && !finished; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!finished) {
      std::printf("FAIL line %d: the silent extraction with a password hung\n", __LINE__);
      std::fflush(stdout);
      ::TerminateProcess(::GetCurrentProcess(), 3);
    }
  });
  // no idle thread in the pool, as after half a minute without one: the extraction gets a
  // new thread and can't be run by the waiting thread itself
  QThreadPool::globalInstance()->waitForDone();
  const auto r7 = k.install(k.zip("Locked.zip", simpleFiles(), "secret"), "Locked");
  finished      = true;
  watchdog.join();
  CHECK(r7 && silentText == "hello");
  CHECK(!k.host.asked.empty() && k.host.asked[0].title == "Password required");
  CHECK(k.read(k.mod("Locked/readme.txt")) == "hello");

  // the question itself fails then: logged, and taken as cancelled instead of hanging
  Env l("im-password8");
  l.host.askFails = true;
  bool gotFile    = true;
  l.simple.m_Do   = [&](GuessedValue<QString>&,
                      std::shared_ptr<MOBase::IFileTree>& tree) {
    gotFile = !l.mgr->extractFile(tree->find("readme.txt"), true).isEmpty();
  };
  try {
    l.install(l.zip("Locked.zip", simpleFiles(), "secret"), "Locked");
  } catch (const std::exception&) {
  }
  CHECK(!gotFile);
  CHECK(logged("the password question failed: no one to ask"));
  CHECK(!exists(l.mod("Locked/readme.txt")));
}

// ---------------------------------------------------------------------------------------------
std::map<QString, QDialogButtonBox::StandardButton>& memory()
{
  static std::map<QString, QDialogButtonBox::StandardButton> m;
  return m;
}

void testWinRAR()
{
  MOBase::QuestionBoxMemory::setCallbacks(
      [](const QString& window, const QString&) {
        const auto it = memory().find(window);
        return it == memory().end() ? QDialogButtonBox::NoButton : it->second;
      },
      [](const QString& window, QDialogButtonBox::StandardButton b) { memory()[window] = b; },
      [](const QString&, const QString&, QDialogButtonBox::StandardButton) {});
  // what the fake WinRAR extracts: the files of a mod
  const auto extracts = [](const QString&, const QString& dest, QString&, bool&) {
    write(dest + "/readme.txt", "from winrar");
    write(dest + "/sub/file.txt", "sub");
    return true;
  };

  Env e("im-winrar");
  e.host.script.failOpen = true;
  write(e.downloads + "/rar.zip", "not a zip at all");
  const QString a = e.downloads + "/rar.zip";
  // none installed
  CHECK(e.install(a, "Rar").result() == R::RESULT_NOTATTEMPTED);
  CHECK(logged("WinRAR is not installed"));
  // A legacy remembered Yes must not answer the prompt. With no explicit
  // choice, BoxCloser selects the default button, which must decline.
  e.host.winrar    = "C:/WinRAR/WinRAR.exe";
  e.host.winrarRun = extracts;
  // Declining the fallback leaves the archive unhandled, so install() also
  // displays its normal error after the one and only WinRAR question.
  const auto checkDeclined = [] {
    const auto& texts = g_closer->texts;
    CHECK(g_closer->answers.empty());
    CHECK(texts.size() == 2);
    if (texts.size() == 2) {
      CHECK(texts[0].contains("can't open rar.zip") && texts[0].contains("WinRAR"));
      CHECK(texts[1].startsWith("None of the available installer plugins"));
    }
  };
  memory()["winrarFallback"] = QDialogButtonBox::Yes;
  g_closer->texts.clear();
  CHECK(e.install(a, "DefaultNo").result() == R::RESULT_NOTATTEMPTED);
  CHECK(e.host.winrarArchives.empty());
  checkDeclined();
  // An explicit choice applies only to this extraction, even if a legacy
  // answer exists in the opposite direction.
  memory()["winrarFallback"] = QDialogButtonBox::No;
  g_closer->answers.push_back(QMessageBox::Yes);
  const auto r = e.install(a, "Rar");
  CHECK(r && e.read(e.mod("Rar/readme.txt")) == "from winrar" && exists(e.mod("Rar/sub/file.txt")));
  CHECK(e.host.winrarArchives.size() == 1);
  CHECK(memory()["winrarFallback"] == QDialogButtonBox::No);
  g_closer->texts.clear();
  g_closer->answers.push_back(QMessageBox::No);
  CHECK(e.install(a, "Rar2").result() == R::RESULT_NOTATTEMPTED);
  checkDeclined();
  CHECK(e.host.winrarArchives.size() == 1);

  // The extractor version is checked before a prompt can be shown.
  e.host.winrarOk = false;
  memory()["winrarFallback"] = QDialogButtonBox::NoButton;
  CHECK(e.install(a, "Rar4").result() == R::RESULT_NOTATTEMPTED);
  CHECK(logged("MO2 requires a verified version"));
  memory()["winrarFallback"] = QDialogButtonBox::Yes;
  CHECK(e.install(a, "Rar5").result() == R::RESULT_NOTATTEMPTED);
  e.host.winrarVer = "";
  CHECK(e.install(a, "Rar6").result() == R::RESULT_NOTATTEMPTED);
  CHECK(e.host.winrarArchives.size() == 1);

  // the folder WinRAR extracted to can't be removed after the install: a file of it is in use
  HANDLE kept = INVALID_HANDLE_VALUE;
  QString heldFolder;
  e.host.winrarRun = [&](const QString&, const QString& dest, QString&, bool&) {
    heldFolder = dest;
    write(dest + "/readme.txt", "from winrar");
    kept = CreateFileW((dest + "/readme.txt").toStdWString().c_str(), GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
    return true;
  };
  e.host.winrarOk = true;
  g_closer->answers.push_back(QMessageBox::Yes);
  CHECK(ok(e.install(a, "Rar7")));
  release(kept);
  CHECK(logged("could not remove the WinRAR folder"));
  if (!heldFolder.isEmpty()) {
    CHECK(QDir(heldFolder).removeRecursively());
  }

  // WinRAR fails, or the user cancels it
  Env f("im-winrar2");
  f.host.script.failOpen = true;
  write(f.downloads + "/rar.zip", "not a zip at all");
  f.host.winrar = "C:/WinRAR/WinRAR.exe";
  f.host.winrarRun = [](const QString&, const QString& dest, QString& error, bool&) {
    // A failing extractor cleans up the temporary directory it created.
    write(dest + "/partial.txt", "x");
    CHECK(QDir(dest).removeRecursively());
    error = "disk on fire";
    return false;
  };
  g_closer->answers.push_back(QMessageBox::Yes);
  CHECK(f.install(f.downloads + "/rar.zip", "Rar").result() == R::RESULT_CANCELED);
  CHECK(logged("disk on fire"));
  // A directory already present when extraction starts was never ours.
  QString occupied;
  f.host.winrarRun = [&](const QString&, const QString& dest, QString& error, bool&) {
    occupied = dest;
    write(dest + "/existing.txt", "original");
    error = "already in use";
    return false;
  };
  g_closer->answers.push_back(QMessageBox::Yes);
  CHECK(f.install(f.downloads + "/rar.zip", "Rar").result() == R::RESULT_CANCELED);
  CHECK(!occupied.isEmpty() && f.read(occupied + "/existing.txt") == "original");
  if (!occupied.isEmpty()) {
    CHECK(QDir(occupied).removeRecursively());
  }
  f.host.winrarRun = [](const QString&, const QString&, QString&, bool&) { return false; };
  g_closer->answers.push_back(QMessageBox::Yes);
  CHECK(f.install(f.downloads + "/rar.zip", "Rar").result() == R::RESULT_CANCELED);
  // with errors: said, and the files that came are installed
  f.host.winrarRun = [](const QString&, const QString& dest, QString&, bool& incomplete) {
    write(dest + "/readme.txt", "partial");
    incomplete = true;
    return true;
  };
  g_closer->texts.clear();
  g_closer->answers.push_back(QMessageBox::Yes);
  CHECK(ok(f.install(f.downloads + "/rar.zip", "Rar")));
  CHECK(g_closer->texts.size() >= 2);  // question followed by the warning
  // no folder to install from
  f.host.winrarRun = [](const QString&, const QString& dest, QString&, bool&) {
    QDir(dest).removeRecursively();
    return true;
  };
  g_closer->answers.push_back(QMessageBox::Yes);
  CHECK(f.install(f.downloads + "/rar.zip", "Rar").result() == R::RESULT_NOTATTEMPTED);
  CHECK(g_closer->answers.empty());

  // not worth trying: the file isn't there, a format it doesn't read, a password was asked
  Env g("im-winrar3");
  g.host.winrar              = "C:/WinRAR/WinRAR.exe";
  memory()["winrarFallback"] = QDialogButtonBox::Yes;
  g.host.winrarRun           = extracts;
  write(g.downloads + "/a.zip", "x");
  g.host.script.failOpen  = true;
  g.host.script.openError = Archive::Error::ERROR_ARCHIVE_NOT_FOUND;
  CHECK(g.install(g.downloads + "/a.zip", "A").result() == R::RESULT_NOTATTEMPTED);
  CHECK(g.host.winrarArchives.empty());
  CustomInstaller other;
  other.m_Extensions = {"xyz"};
  other.m_SupportsName = false;
  g.host.plugins       = {&other, &g.simple};
  write(g.downloads + "/a.xyz", "x");
  g.host.script.openError = Archive::Error::ERROR_FAILED_TO_OPEN_ARCHIVE;
  CHECK(g.install(g.downloads + "/a.xyz", "A").result() == R::RESULT_NOTATTEMPTED);
  CHECK(g.host.winrarArchives.empty());
}

// ---------------------------------------------------------------------------------------------
void testOdds()
{
  Env e("im-odds");
  QWidget parent;
  e.mgr->setParentWidget(&parent);
  e.mgr->setParentWidget(nullptr);

  // the way the bundled installers install an archive: the result alone
  GuessedValue<QString> name;
  name.update("Via Archive", MOBase::GUESS_USER);
  CHECK(e.mgr->installArchive(name, e.zip("a.zip", simpleFiles())) == R::RESULT_SUCCESS);
  CHECK(exists(e.mod("Via Archive/readme.txt")));

  // a file to make when there is no temporary folder to make it in
  QString made = "unset";
  e.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>& tree) {
    const QByteArray tmp = qgetenv("TMP"), temp = qgetenv("TEMP");
    qputenv("TMP", "C:/mo2r-no-such-folder/tmp");
    qputenv("TEMP", "C:/mo2r-no-such-folder/tmp");
    made = e.mgr->createFile(tree->addFile("made.txt", true));
    qputenv("TMP", tmp);
    qputenv("TEMP", temp);
  };
  CHECK(ok(e.install(e.zip("b.zip", simpleFiles()), "Odd")));
  CHECK(made.isEmpty());
  e.simple.m_Do = nullptr;

  // a leftover that can't be put back
  Env f("im-leftover-fail");
  makeInstalled(f, "Cool");
  f.mgr->setApprovedReplacements({"cool"});
  GuessedValue<QString> cool;
  cool.update("Cool", MOBase::GUESS_USER);
  CHECK(f.mgr->testOverwrite(cool).replaced());
  write(f.mod("Cool/new.txt"), "new");
  f.host.recycleFails = true;
  f.mgr->discardReplacedMod();
  const QStringList left = f.mgr->replacedLeftovers();
  CHECK(left.size() == 1);
  if (left.size() != 1) {
    return;
  }
  // the version in its place can't be set aside
  HANDLE h = hold(f.mod("Cool/new.txt"));
  CHECK(!f.mgr->restoreLeftover(left[0]));
  release(h);
  CHECK(exists(f.mod("Cool/new.txt")) && exists(left[0] + "/old.txt"));
  // the leftover can't be moved: the other version goes back in its place
  h = hold(left[0] + "/old.txt");
  CHECK(!f.mgr->restoreLeftover(left[0]));
  release(h);
  CHECK(exists(f.mod("Cool/new.txt")) && exists(left[0] + "/old.txt"));
  // neither can, the other version going back too (a program takes the name in that
  // instant): both stay set aside, whole, and it is logged
  {
    const std::wstring target = QDir::toNativeSeparators(f.mod("Cool")).toStdWString();
    const auto toTarget = [target](LPCWSTR to) {
      const std::wstring t = to != nullptr ? to : L"";
      return t.size() >= target.size() &&
             _wcsicmp(t.c_str() + t.size() - target.size(), target.c_str()) == 0;
    };
    QString aside;
    {
      faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR> moves(
          "MoveFileW", L"Qt6Core.dll", FALSE, ERROR_ACCESS_DENIED,
          [&](LPCWSTR, LPCWSTR to) { return toTarget(to); });
      faultseam::FailImport<BOOL, LPCWSTR, LPCWSTR, DWORD> movesEx(
          "MoveFileExW", L"Qt6Core.dll", FALSE, ERROR_ACCESS_DENIED,
          [&](LPCWSTR, LPCWSTR to, DWORD) { return toTarget(to); });
      CHECK(!f.mgr->restoreLeftover(left[0]));
      CHECK(moves.failed() + movesEx.failed() == 2);
    }
    CHECK(logged("failed to put back"));
    CHECK(!exists(f.mod("Cool")) && exists(left[0] + "/old.txt"));
    for (const QString& l : f.mgr->replacedLeftovers()) {
      if (exists(l + "/new.txt")) {
        aside = l;
      }
    }
    CHECK(!aside.isEmpty());
    // put back by hand, for what follows
    CHECK(QDir().rename(aside, f.mod("Cool")));
    CHECK(exists(f.mod("Cool/new.txt")));
  }
  // the Recycle Bin refuses the version it replaced, and the undo fails too: a file of the
  // restored one is in use
  HANDLE inUse = INVALID_HANDLE_VALUE;
  f.host.onRecycle = [&](const QStringList&) { inUse = hold(f.mod("Cool/old.txt")); };
  CHECK(!f.mgr->restoreLeftover(left[0]));
  release(inUse);
  f.host.onRecycle = nullptr;
  CHECK(logged("failed to undo restoring"));
  // the undo that works
  QDir(f.mods + "/Cool").removeRecursively();
  QDir(left[0]).removeRecursively();
  makeInstalled(f, "Cool");
  CHECK(f.mgr->testOverwrite(cool).replaced());
  write(f.mod("Cool/new.txt"), "new");
  f.mgr->discardReplacedMod();
  const QStringList left2 = f.mgr->replacedLeftovers();
  CHECK(left2.size() == 1);
  if (left2.size() == 1) {
    CHECK(!f.mgr->restoreLeftover(left2[0]));
    CHECK(exists(f.mod("Cool/new.txt")));
  }

  // the archive asks for its password again after it was cancelled
  Env g("im-password7");
  g.host.script.openPassword  = L"abc";
  g.host.script.passwordCalls = 2;
  g.host.texts.push_back(std::nullopt);
  CHECK(g.install(g.zip("Locked.zip", simpleFiles()), "Locked").result() == R::RESULT_CANCELED);
  CHECK(g.host.asked.size() == 1);
}

// ---------------------------------------------------------------------------------------------
// every window of an install names the archive in its title
void testTitles()
{
  Env e("im-titles");
  QString first, second, plain;
  e.simple.m_Do = [&](GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>&) {
    QDialog d;
    d.setWindowTitle("Question");
    d.show();
    QApplication::processEvents();
    first = d.windowTitle();
    d.hide();
    d.show();
    QApplication::processEvents();
    second = d.windowTitle();
    QWidget w;
    w.setWindowTitle("Plain");
    w.show();
    QApplication::processEvents();
    plain = w.windowTitle();
    QDialog parent;
    QDialog child(&parent);
    child.setWindowFlags(Qt::Widget);
    child.setWindowTitle("Child");
    child.show();
    QApplication::processEvents();
    plain += "|" + child.windowTitle();
  };
  CHECK(ok(e.install(e.zip("Pack.zip", simpleFiles()))));
  CHECK(first == QString("Question \u2013 Pack.zip") && second == first);
  CHECK(plain == "Plain|Child");
}

// the Tester mode lines
void testTester()
{
  TesterEvents::setDirectory(kit::scratch("im-tester"));
  TesterEvents::setActive(true);
  Env e("im-tester-env");
  CHECK(ok(e.install(e.zip("Pack.zip", simpleFiles()), "Pack")));
  e.simple.m_Result = R::RESULT_FAILED;
  e.install(e.zip("Pack2.zip", simpleFiles()), "Pack2");
  e.simple.m_Result = R::RESULT_NOTATTEMPTED;
  e.install(e.zip("Pack3.zip", simpleFiles()), "Pack3");
  // an install that throws
  e.simple.m_Result       = R::RESULT_SUCCESS;
  e.host.script.outcome   = ArchiveScript::Outcome::FailWithMessage;
  e.host.script.message   = "boom";
  bool thrown             = false;
  try {
    e.install(e.zip("Pack4.zip", simpleFiles()), "Pack4");
  } catch (const MOBase::MyException&) {
    thrown = true;
  }
  CHECK(thrown);
  const QByteArray lines = kit::read(TesterEvents::eventsFile());
  CHECK(lines.contains("Pack.zip -> Pack"));
  CHECK(lines.contains("Pack2.zip: failed"));
  CHECK(lines.contains("no installer could handle it"));
  CHECK(lines.contains("install.other") && lines.contains("boom"));
  CHECK(lines.contains("install.quick"));
  TesterEvents::setActive(false);
}

// ---------------------------------------------------------------------------------------------
// the script extender: an archive of it goes in the game folder
void testScriptExtender()
{
  const auto layoutOf = [](std::shared_ptr<MOBase::IFileTree> tree) -> std::optional<ScriptExtenderSetup::Layout> {
    ScriptExtenderSetup::Layout layout;
    layout.base = tree;
    for (const char* name : {"skse64_loader.exe", "skse64_1_6_1170.dll"}) {
      if (auto f = tree->find(name)) {
        layout.gameFiles.push_back(f);
      }
    }
    if (layout.gameFiles.empty()) {
      return std::nullopt;
    }
    if (auto data = tree->findDirectory("Data")) {
      layout.data = std::const_pointer_cast<MOBase::IFileTree>(data);
    }
    return layout;
  };
  const std::vector<ZipFile> files = {{"skse64_loader.exe", "loader"},
                                      {"skse64_1_6_1170.dll", "dll"},
                                      {"Data/", {}},
                                      {"Data/Scripts/", {}},
                                      {"Data/Scripts/x.pex", "script"}};
  using Choice = ScriptExtenderSetup::Choice;
  const auto setup = [&](Env& e) {
    e.host.extender    = std::make_shared<FakeExtender>();
    e.host.extenderDir = e.root + "/game";
    e.host.detect      = layoutOf;
    QDir().mkpath(e.host.extenderDir);
  };

  // no game, no extender: the archive goes the usual way
  Env a("im-se-none");
  CHECK(a.install(a.zip("Pack.zip", files), "Pack") && a.simple.m_Installs == 1);
  setup(a);
  a.host.detect = [](std::shared_ptr<MOBase::IFileTree>) { return std::nullopt; };
  CHECK(a.install(a.zip("Pack2.zip", files), "Pack2") && a.simple.m_Installs == 2);
  // a layout with no files for the game folder
  a.host.detect = [](std::shared_ptr<MOBase::IFileTree> t) {
    ScriptExtenderSetup::Layout l;
    l.base = t;
    return std::optional<ScriptExtenderSetup::Layout>(l);
  };
  CHECK(a.install(a.zip("Pack3.zip", files), "Pack3") && a.simple.m_Installs == 3);
  a.host.detect = layoutOf;
  // nothing
  a.host.extenderChoices = {Choice::Cancel};
  CHECK(a.install(a.zip("Pack5.zip", files), "Pack5").result() == R::RESULT_CANCELED);
  CHECK(a.simple.m_Installs == 3);

  // all in one mod: the loader and DLLs in its Root folder, nothing in the game's
  Env m("im-se-mod");
  setup(m);
  m.host.extenderChoices = {Choice::Mod};
  const auto asMod       = m.install(m.zip("skse64_2_02_06.zip", files));
  CHECK(asMod && asMod.name() == "SKSE64");
  CHECK(exists(m.mod("SKSE64/Root/skse64_loader.exe")));
  CHECK(exists(m.mod("SKSE64/Root/skse64_1_6_1170.dll")));
  CHECK(exists(m.mod("SKSE64/Scripts/x.pex")) && !exists(m.mod("SKSE64/Data")));
  CHECK(!exists(m.mod("SKSE64/skse64_loader.exe")));
  CHECK(m.meta("SKSE64", "validated").toBool());
  CHECK(m.host.copied.isEmpty() && m.host.records.empty() && m.host.steps.empty());
  CHECK(QDir(m.host.extenderDir).isEmpty());
  // an archive of only the loader
  Env n("im-se-mod-noscripts");
  setup(n);
  n.host.extenderChoices = {Choice::Mod};
  CHECK(ok(n.install(n.zip("skse.zip", {{"skse64_loader.exe", "loader"}, {"readme.txt", "r"}}))));
  CHECK(exists(n.mod("SKSE64/Root/skse64_loader.exe")) && !exists(n.mod("SKSE64/readme.txt")));
  // refused, and a data folder that isn't the archive's
  Env o("im-se-mod-refused");
  setup(o);
  makeInstalled(o, "SKSE64");
  o.host.extenderChoices = {Choice::Mod};
  CHECK(o.install(o.zip("skse.zip", files)).result() == R::RESULT_CANCELED);
  Env p("im-se-mod-foreign");
  setup(p);
  p.host.extenderChoices = {Choice::Mod};
  p.host.detect          = [&](std::shared_ptr<MOBase::IFileTree> tree) {
    auto l  = layoutOf(tree);
    l->data = std::make_shared<PlainTree>(nullptr, QString());
    return l;
  };
  CHECK(p.install(p.zip("skse.zip", files)).result() == R::RESULT_FAILED);

  // the loader and DLLs into the game folder, the scripts as a mod
  Env b("im-se-game");
  setup(b);
  b.host.extenderChoices = {Choice::GameFolder};
  const auto r           = b.install(b.zip("skse64_2_02_06.zip", files));
  CHECK(r && r.name() == "SKSE64");
  CHECK(exists(b.mod("SKSE64/Scripts/x.pex")) && !exists(b.mod("SKSE64/skse64_loader.exe")));
  CHECK(b.meta("SKSE64", "validated").toBool());
  CHECK(b.host.copied.size() == 2 && b.host.copied[0] == "skse64_loader.exe=1");
  CHECK(b.host.records.size() == 1 && b.host.steps.empty() && b.host.notices.empty());
  CHECK(b.simple.m_Installs == 0);
  // the older files of the game folder that went to the Recycle Bin are said
  Env c("im-se-retired");
  setup(c);
  c.host.extenderChoices = {Choice::GameFolder};
  c.host.copyRetired     = {"skse64_1_5_97.dll"};
  CHECK(ok(c.install(c.zip("skse.zip", files))));
  CHECK(c.host.notices.size() == 1 && c.host.notices[0].second.contains("skse64_1_5_97.dll"));
  // the copy fails
  Env d("im-se-copyfail");
  setup(d);
  d.host.extenderChoices = {Choice::GameFolder};
  d.host.copyError       = "access denied";
  CHECK(ok(d.install(d.zip("skse.zip", files))));
  CHECK(d.host.steps == std::vector<QString>{"access denied"} && d.host.records.empty());
  // the user copies them
  Env f("im-se-myself");
  setup(f);
  f.host.extenderChoices = {Choice::Myself};
  CHECK(ok(f.install(f.zip("skse.zip", files))));
  CHECK(f.host.steps == std::vector<QString>{QString()} && f.host.copied.isEmpty());
  // an archive of only the loader: the mod is its record
  Env g("im-se-noscripts");
  setup(g);
  g.host.extenderChoices = {Choice::GameFolder};
  CHECK(ok(g.install(g.zip("skse.zip", {{"skse64_loader.exe", "loader"}}))));
  CHECK(g.host.copied.size() == 1);
  // the extraction of the loader is cancelled
  Env h("im-se-cancel");
  setup(h);
  h.host.extenderChoices      = {Choice::GameFolder};
  h.host.script.outcome       = ArchiveScript::Outcome::FailSilently;
  h.host.script.extractError  = Archive::Error::ERROR_EXTRACT_CANCELLED;
  CHECK(h.install(h.zip("skse.zip", files)).result() == R::RESULT_CANCELED);
  // a data folder that isn't the archive's
  Env i("im-se-foreign");
  setup(i);
  i.host.extenderChoices = {Choice::Myself};
  i.host.detect          = [&](std::shared_ptr<MOBase::IFileTree> tree) {
    auto l = layoutOf(tree);
    l->data = std::make_shared<PlainTree>(nullptr, QString());
    return l;
  };
  CHECK(i.install(i.zip("skse.zip", files)).result() == R::RESULT_FAILED);
  // the install of the mod itself is refused
  Env j("im-se-refused");
  setup(j);
  makeInstalled(j, "SKSE64");
  j.host.extenderChoices = {Choice::Myself};
  CHECK(j.install(j.zip("skse.zip", files)).result() == R::RESULT_CANCELED);
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  // archive.dll loads dlls/7z.dll from the working folder
  QDir::setCurrent(QCoreApplication::applicationDirPath());
  kit::captureLog("installationmanager_test");
  BoxCloser closer;
  g_closer = &closer;

  std::thread([] {
    const char* seconds = std::getenv("MO2R_IM_TIMEOUT");
    std::this_thread::sleep_for(std::chrono::seconds(seconds != nullptr ? std::atoi(seconds) : 600));
    std::printf("TIMEOUT in %s\n", g_current.load());
    std::fflush(stdout);
    std::_Exit(3);
  }).detach();

  // MO2R_IM_ONLY=testBasic,testMetaFile runs just those
  const QStringList only = QString::fromLocal8Bit(qgetenv("MO2R_IM_ONLY")).split(",", Qt::SkipEmptyParts);
  const auto run         = [&](const char* name, void (*scenario)()) {
    if (!only.isEmpty() && !only.contains(name)) {
      return;
    }
    QElapsedTimer took;
    took.start();
    std::printf("running %s\n", name);
    try {
      scenario();
      std::printf("%s took %lld ms\n", name, took.elapsed());
    } catch (const std::exception& e) {
      kit::check(false, name, __LINE__);
      std::printf("exception in %s: %s\n", name, e.what());
    } catch (...) {
      kit::check(false, name, __LINE__);
      std::printf("unknown exception in %s\n", name);
    }
  };
  run("testBasic", testBasic);
  run("testMetaFile", testMetaFile);
  run("testInstalledCategories", testInstalledCategories);
  run("testRefusals", testRefusals);
  run("testInvalidHandler", testInvalidHandler);
  run("testLogCallback", testLogCallback);
  run("testInstallers", testInstallers);
  run("testCustom", testCustom);
  run("testCollectionScriptConsent", testCollectionScriptConsent);
  run("testCollectionLayout", testCollectionLayout);
  run("testMixedCaseFomodArchive", testMixedCaseFomodArchive);
  run("testWizardInputLimits", testWizardInputLimits);
  run("testInstallerExtracts", testInstallerExtracts);
  run("testExtraction", testExtraction);
  run("testOverwrite", testOverwrite);
  run("testIncompleteZip", testIncompleteZip);
  run("testReplaceCollectionArchive", testReplaceCollectionArchive);
  run("testReplace", testReplace);
  run("testReplaceFailures", testReplaceFailures);
  run("testMergeInstall", testMergeInstall);
  run("testMergeLeftovers", testMergeLeftovers);
  run("testMergeFinishMeta", testMergeFinishMeta);
  run("testMergePlanGoesFirst", testMergePlanGoesFirst);
  run("testMergeMetaUnwritable", testMergeMetaUnwritable);
  run("testInstallFailures", testInstallFailures);
  run("testPasswords", testPasswords);
  run("testWinRAR", testWinRAR);
  run("testOdds", testOdds);
  run("testTitles", testTitles);
  run("testTester", testTester);
  run("testScriptExtender", testScriptExtender);
  return kit::finish("installationmanager_test");
}
