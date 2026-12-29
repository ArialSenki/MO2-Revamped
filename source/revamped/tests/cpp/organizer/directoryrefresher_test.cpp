// MO2 Revamped: tests for directoryrefresher.cpp (not shipped): the virtual Data folder made
// from the game's folders and the mods, loose files and real archives, stolen files, the
// progress and the errors. Mods are real ModInfo objects on folders in a temporary instance;
// the core, the plugins and the game's features are stand-ins (modinfo_fakes.h,
// force-included by coverage.ps1).
// Build and run: coverage.ps1 -Only organizer -OnlyTests directoryrefresher_test
#include "directoryrefresher.h"

#include "modinfo_testgame.h"
#include "settings.h"
#include "shared/fileentry.h"
#include "shared/fileregister.h"
#include "shared/filesorigin.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "bsawriter.h"

#include <QApplication>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

#include <thread>

using namespace MOBase;
using namespace MOShared;

void setExceptionHandlers() {}

namespace
{
QString g_root;
QString g_mods;
QString g_data;
Settings* g_settings = nullptr;
Game g_game;
OrganizerCore g_core;
std::shared_ptr<Plugins> g_plugins = std::make_shared<Plugins>();

std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

QString modDir(const QString& name)
{
  return g_mods + "/" + name;
}

// an archive with one file, folder\name
void makeBsa(const QString& path, const char* folder, const char* name)
{
  CHECK(bsawriter::write(path, {{folder, {{name, "packed"}}}}));
}

// the name of the origin a file of the structure comes from, empty when it isn't there
QString winner(DirectoryEntry* root, const wchar_t* path)
{
  const auto file = root->searchFile(path);
  if (!file) {
    return {};
  }
  return QString::fromStdWString(root->getOriginByID(file->getOrigin()).getName());
}

// the archive a file comes from, empty for a loose one
QString archiveOf(DirectoryEntry* root, const wchar_t* path)
{
  const auto file = root->searchFile(path);
  return file ? QString::fromStdWString(file->getArchive().name()) : QString();
}

void makeInstance()
{
  // the game
  kit::write(g_data + "/game.esm");
  kit::write(g_data + "/textures/sky.dds");
  kit::write(g_data + "/Dawn.esm");
  makeBsa(g_data + "/Dawn.bsa", "meshes", "dawn.nif");
  kit::write(g_root + "/extra/extra.txt");

  // two mods: one with an archive, and files every refresh leaves out
  kit::write(modDir("Low") + "/textures/sky.dds");
  kit::write(modDir("Low") + "/meta.ini", "[General]\n");
  kit::write(modDir("Low") + "/readme.txt");
  kit::write(modDir("Low") + "/fomod/info.xml");
  makeBsa(modDir("Low") + "/Low.bsa", "sounds", "low.wav");
  makeBsa(modDir("Low") + "/Low - Extra.bsa", "sounds", "extra.wav");
  makeBsa(modDir("Low") + "/Unlisted.bsa", "sounds", "never.wav");
  kit::write(modDir("High") + "/textures/sky.dds");
  kit::write(modDir("High") + "/textures/high.dds");
  // a mod with a name MO2 keeps for itself
  kit::write(modDir("data") + "/from-data-mod.txt");
  g_game.m_data = g_data;
}

void readMods()
{
  ModInfo::updateFromDisc(g_mods, g_core, false, 2);
}

std::vector<std::tuple<QString, QString, int>> modList(const QStringList& names)
{
  std::vector<std::tuple<QString, QString, int>> result;
  int priority = 0;
  for (const QString& name : names) {
    result.push_back({name, modDir(name), priority++});
  }
  return result;
}

const std::set<QString> Enabled{"Low.bsa", "Low - Extra.bsa", "Dawn.bsa"};

// ---------------------------------------------------------------------------------

void reservedNames()
{
  DirectoryRefresher refresher(&g_core, 2);
  readMods();
  kit::DialogCloser closer;
  CHECK(!refresher.isReservedModEntry("Low", modDir("Low")));
  // the real Overwrite is allowed its name
  CHECK(!refresher.isReservedModEntry(
      "Overwrite", QDir::toNativeSeparators(g_settings->paths().overwrite()) + "\\"));
  kit::logLines().clear();
  CHECK(refresher.isReservedModEntry("data", modDir("data")));
  CHECK(kit::logHas("has a name Mod Organizer keeps for its own origins"));
  // told once per name, on the main thread once it is free
  CHECK(refresher.isReservedModEntry("DATA", modDir("data")));
  CHECK(refresher.isReservedModEntry("Overwrite", modDir("Overwrite")));
  CHECK(closer.closed == 0);
  CHECK(QTest::qWaitFor(
      [&] {
        return closer.closed >= 2;
      },
      5000));
  QTest::qWait(100);
  CHECK(closer.closed == 2);
  // the second opens over the first
  const QString shown = QString("%1|%2").arg(
      closer.texts.empty() ? QString() : closer.texts.front(),
      closer.texts.empty() ? QString() : closer.texts.back());
  CHECK(shown.contains("\"data\""));
  CHECK(shown.contains("\"Overwrite\""));
  // before the mods are read there is no Overwrite to compare with
  ModInfo::clear();
}

void cleaning()
{
  DirectoryStats stats;
  DirectoryEntry root(L"data", nullptr, 0);
  root.addFromOrigin(L"Low", W(modDir("Low")), 1, stats);
  CHECK(root.searchFile(L"meta.ini") != nullptr);
  CHECK(root.searchFile(L"fomod\\info.xml") != nullptr);
  DirectoryRefresher::cleanStructure(&root);
  CHECK(root.searchFile(L"meta.ini") == nullptr);
  CHECK(root.searchFile(L"readme.txt") == nullptr);
  CHECK(root.findSubDirectory(L"fomod") == nullptr);
  CHECK(root.searchFile(L"textures\\sky.dds") != nullptr);
}

// a mod read again while the structure is in use (Hide and Unhide in the mod
// information window): the Advanced conflicts list reads the alternatives in order
void reloading()
{
  const QStringList names{"A", "B", "C"};
  DirectoryStats stats;
  DirectoryEntry root(L"data", nullptr, 0);
  int priority = 1;
  for (const QString& name : names) {
    const QString dir = g_root + "/reload/" + name;
    kit::write(dir + "/textures/same.dds");
    kit::write(dir + "/textures/" + name + ".dds");
    root.addFromOrigin(name.toStdWString(), W(dir), priority++, stats);
  }
  root.getFileRegister()->sortOrigins();

  const auto order = [&] {
    const auto file = root.searchFile(L"textures\\same.dds");
    QStringList result;
    for (const auto& alternative : file->getAlternatives()) {
      result << QString::fromStdWString(
          root.getOriginByID(alternative.originID()).getName());
    }
    result << QString::fromStdWString(
        root.getOriginByID(file->getOrigin()).getName());
    return result.join(",");
  };
  CHECK(order() == "A,B,C");

  // the one in the middle, the lowest and the winner
  for (const wchar_t* name : {L"B", L"A", L"C"}) {
    const int id = root.getOriginByName(name).getID();
    DirectoryRefresher::reloadOrigin(&root, id);
    CHECK(order() == "A,B,C");
  }

  // a file renamed on disk is read under its new name, and the others are cleaned
  const QString b = g_root + "/reload/B";
  CHECK(QFile::rename(b + "/textures/same.dds", b + "/textures/same.dds.mohidden"));
  kit::write(b + "/meta.ini", "[General]\n");
  DirectoryRefresher::reloadOrigin(&root, root.getOriginByName(L"B").getID());
  CHECK(order() == "A,C");
  CHECK(winner(&root, L"textures\\same.dds.mohidden") == "B");
  CHECK(winner(&root, L"meta.ini").isEmpty());
}

void archives()
{
  DirectoryRefresher refresher(&g_core, 2);
  const QStringList lows{modDir("Low") + "/Low.bsa", modDir("Low") + "/Low - Extra.bsa",
                         modDir("Low") + "/Unlisted.bsa"};
  g_plugins->m_order = {"Other.esp", "Low.esp"};

  // without the game's load order, and with it
  g_core.container.m_features.features = {};
  auto context = refresher.archiveContext(Enabled);
  CHECK(context.loadOrder.empty());
  CHECK(context.enabledArchives.size() == 3);
  g_core.container.m_features.features = {g_plugins};
  context                              = refresher.archiveContext(Enabled);
  CHECK((context.loadOrder == std::vector<std::wstring>{L"Other.esp", L"Low.esp"}));

  // with the context
  {
    DirectoryEntry root(L"data", nullptr, 0);
    refresher.addModBSAToStructure(&root, "Low", 3, modDir("Low"), lows, context);
    CHECK(winner(&root, L"sounds\\low.wav") == "Low");
    CHECK(archiveOf(&root, L"sounds\\low.wav") == "Low.bsa");
    CHECK(archiveOf(&root, L"sounds\\extra.wav") == "Low - Extra.bsa");
    CHECK(root.searchFile(L"sounds\\low.wav")->getArchive().order() == 1);
    CHECK(winner(&root, L"sounds\\never.wav").isEmpty());  // not enabled
    CHECK(root.getOriginByName(L"Low").getPriority() == 3);
  }
  // with the enabled archives
  {
    DirectoryEntry root(L"data", nullptr, 0);
    refresher.addModBSAToStructure(&root, "Low", 3, modDir("Low"), lows, {"Low.bsa"});
    CHECK(winner(&root, L"sounds\\low.wav") == "Low");
    CHECK(winner(&root, L"sounds\\extra.wav").isEmpty());
  }
  // with the ones of the last setMods()
  {
    refresher.setMods({}, {"Low - Extra.bsa"});
    DirectoryEntry root(L"data", nullptr, 0);
    refresher.addModBSAToStructure(&root, "Low", 3, modDir("Low"), lows);
    CHECK(winner(&root, L"sounds\\low.wav").isEmpty());
    CHECK(winner(&root, L"sounds\\extra.wav") == "Low");
  }
  // one mod: its loose files, and its archives when MO2 parses them
  for (const bool parsing : {false, true}) {
    g_settings->setArchiveParsing(parsing);
    DirectoryEntry root(L"data", nullptr, 0);
    refresher.setMods({}, Enabled);
    refresher.addModToStructure(&root, "Low", 2, modDir("Low"), {}, lows);
    CHECK(winner(&root, L"textures\\sky.dds") == "Low");
    CHECK((winner(&root, L"sounds\\low.wav") == "Low") == parsing);
  }
  g_settings->setArchiveParsing(false);
  g_core.container.m_features.features = {};
}

void stealing()
{
  DirectoryRefresher refresher(&g_core, 2);
  const auto fresh = [] {
    auto root = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
    DirectoryStats stats;
    root->addFromOrigin(L"data", W(g_data), 0, stats);
    root->addFromOrigin(L"Low", W(modDir("High")), 1, stats);
    return root;
  };
  const QStringList files{g_data + "/Dawn.esm", QString(), g_data + "/Dawn.bsa",
                          g_data + "/missing.esm"};

  {
    auto root = fresh();
    kit::logLines().clear();
    refresher.addModToStructure(root.get(), "DLC: Dawn", 4, g_data, files, {});
    // the game's files change hands
    CHECK(winner(root.get(), L"Dawn.esm") == "DLC: Dawn");
    CHECK(winner(root.get(), L"Dawn.bsa") == "DLC: Dawn");
    CHECK(root->searchFile(L"Dawn.esm")->getAlternatives().empty());
    CHECK(winner(root.get(), L"game.esm") == "data");
    CHECK(kit::logHas("Trying to find file with no name", false));
    CHECK(kit::logHas("stealFiles[3]", false));
    CHECK(kit::logHas("file not found: "));
  }

  // one another mod already has stays its alternative
  auto root = fresh();
  refresher.addModToStructure(root.get(), "First", 2, g_data, {g_data + "/Dawn.esm"}, {});
  refresher.addModToStructure(root.get(), "Second", 3, g_data, {g_data + "/Dawn.esm"}, {});
  CHECK(winner(root.get(), L"Dawn.esm") == "Second");
  CHECK(root->searchFile(L"Dawn.esm")->getAlternatives().size() == 1);
  CHECK(root->getOriginByName(L"Second").getFiles().size() == 1);
}

// the files of archives the game plugin lists (gamearchives.h): under their mod's
// origin, the later order winning, loose files over them
void gameArchives()
{
  readMods();
  DirectoryRefresher refresher(&g_core, 2);
  kit::DialogCloser closer;
  refresher.setMods(modList({"Low", "High"}), Enabled);

  DirectoryEntry root(L"data", nullptr, 0);
  refresher.addModToStructure(&root, "High", 2, modDir("High"), {}, {});
  // Low's archive is on disk: its files get the archive's time
  kit::write(modDir("Low") + "/Low.pak", "pak");
  const std::vector<GameArchives::Archive> archives{
      {"Low", "Low.pak", 0, {"Public/Game/x.lsf", "Public/Game/only-low.lsf", "textures/sky.dds"}},
      {"High", "Mods/High.pak", 1, {"Public/Game/x.lsf"}},
      {"Gone", "Gone.pak", 2, {"Public/Game/x.lsf", "gone.txt"}},
  };
  refresher.addGameArchivesToStructure(&root, archives);
  CHECK(winner(&root, L"Public\\Game\\x.lsf") == "High");
  CHECK(root.searchFile(L"Public\\Game\\only-low.lsf")->getFileTime().dwHighDateTime != 0);
  QFile::remove(modDir("Low") + "/Low.pak");
  CHECK(archiveOf(&root, L"Public\\Game\\x.lsf") == "Mods/High.pak");
  CHECK(root.searchFile(L"Public\\Game\\x.lsf")->getAlternatives().size() == 1);
  CHECK(root.searchFile(L"Public\\Game\\x.lsf")->getArchive().order() == 1);
  CHECK(winner(&root, L"Public\\Game\\only-low.lsf") == "Low");
  CHECK(archiveOf(&root, L"Public\\Game\\only-low.lsf") == "Low.pak");
  // a loose file wins over the archive's
  CHECK(winner(&root, L"textures\\sky.dds") == "High");
  CHECK(archiveOf(&root, L"textures\\sky.dds").isEmpty());
  // a mod that isn't in the list
  CHECK(winner(&root, L"gone.txt").isEmpty());
  CHECK(root.getOriginByName(L"Low").getPriority() == 1);
  // nothing to add
  refresher.addGameArchivesToStructure(&root, {});
  ModInfo::clear();
}

// a game whose mods put their folders elsewhere (Baldur's Gate 3: Public/ goes
// to Data/Public, where the paks' files are): a pak's file meets a loose one
// whether the mod has it under Data/ or at its top
void gameFolderMoves()
{
  const QStringList extra{modDir("Low") + "/Public/Game/top.lsf",
                          modDir("Low") + "/Public/Game/Sub/deep.lsf",
                          modDir("High") + "/Data/Public/Game/data.lsf",
                          modDir("High") + "/Public/Game/stay.lsf",
                          // a file both have: Low's is the one the structure keeps
                          // as an alternative, and it moves all the same
                          modDir("Low") + "/Public/Game/stay.lsf"};
  for (const auto& f : extra) {
    kit::write(f);
  }
  readMods();
  DirectoryRefresher refresher(&g_core, 2);
  kit::DialogCloser closer;
  refresher.setMods(modList({"Low", "High"}), Enabled);

  DirectoryEntry root(L"data", nullptr, 0);
  refresher.addModToStructure(&root, "Low", 1, modDir("Low"), {}, {});
  refresher.addModToStructure(&root, "High", 2, modDir("High"), {}, {});
  CHECK(winner(&root, L"Public\\Game\\top.lsf") == "Low");

  // Low's top-level Public/ first: High's file keeps the folder
  refresher.moveGameFolders(&root, {{"Low", "Public", "Data/Public"},
                                    {"Nobody", "Public", "Data/Public"},
                                    {"Low", "NotThere", "Data/NotThere"}});
  CHECK(winner(&root, L"Public\\Game\\top.lsf").isEmpty());
  CHECK(winner(&root, L"Data\\Public\\Game\\top.lsf") == "Low");
  CHECK(winner(&root, L"Data\\Public\\Game\\Sub\\deep.lsf") == "Low");
  CHECK(winner(&root, L"Public\\Game\\stay.lsf") == "High");
  CHECK(root.findSubDirectoryRecursive(L"Public") != nullptr);
  CHECK(root.searchFile(L"Public\\Game\\stay.lsf")->getAlternatives().empty());
  CHECK(root.searchFile(L"Data\\Public\\Game\\stay.lsf") != nullptr);
  // Low has nothing left in Public/, which High still has: nothing moves
  refresher.moveGameFolders(&root, {{"Low", "Public", "Data/Public"}});
  CHECK(winner(&root, L"Public\\Game\\stay.lsf") == "High");
  // the origin knows its files where they are now
  bool listed = false;
  for (const auto& f : root.getOriginByName(L"Low").getFiles()) {
    listed = listed || f->getRelativePath() == L"\\Data\\Public\\Game\\top.lsf";
    CHECK(f->getRelativePath().find(L"\\Public\\Game\\top.lsf") != 0);
  }
  CHECK(listed);
  // and where they really are on disk
  const auto moved = root.searchFile(L"Data\\Public\\Game\\Sub\\deep.lsf");
  CHECK(moved != nullptr &&
        QDir::fromNativeSeparators(QString::fromStdWString(moved->getFullPath())) ==
            modDir("Low") + "/Public/Game/Sub/deep.lsf");
  // moved twice, it still knows
  refresher.moveGameFolders(&root, {{"Low", "Data/Public/Game/Sub", "Data/Other"}});
  const auto twice = root.searchFile(L"Data\\Other\\deep.lsf");
  CHECK(twice != nullptr &&
        QDir::fromNativeSeparators(QString::fromStdWString(twice->getFullPath())) ==
            modDir("Low") + "/Public/Game/Sub/deep.lsf");
  // a file the structure has where it is keeps its own path
  const auto stay = root.searchFile(L"Public\\Game\\stay.lsf");
  CHECK(stay != nullptr &&
        QDir::fromNativeSeparators(QString::fromStdWString(stay->getFullPath())) ==
            modDir("High") + "/Public/Game/stay.lsf");
  // then High's: nothing left in Public/, which goes
  refresher.moveGameFolders(&root, {{"High", "Public", "Data/Public"}});
  CHECK(winner(&root, L"Data\\Public\\Game\\stay.lsf") == "High");
  CHECK(root.findSubDirectoryRecursive(L"Public") == nullptr);
  refresher.moveGameFolders(&root, {});

  // the paks' files under Data/, as the game reads them
  refresher.addGameArchivesToStructure(
      &root, {{"Low", "Low.pak", 0, {"Data/Public/Game/data.lsf"}},
              {"High", "High.pak", 1, {"Data/Public/Game/top.lsf"}}});
  // as refresh() does: loose files above the archives' whatever the priority
  root.getFileRegister()->sortOrigins();
  // a pak against a loose Data/Public/... file: the loose one wins
  CHECK(winner(&root, L"Data\\Public\\Game\\data.lsf") == "High");
  CHECK(archiveOf(&root, L"Data\\Public\\Game\\data.lsf").isEmpty());
  CHECK(root.searchFile(L"Data\\Public\\Game\\data.lsf")->getAlternatives().size() == 1);
  // a pak against a mod's top-level Public/...: they meet, and the loose one wins
  CHECK(winner(&root, L"Data\\Public\\Game\\top.lsf") == "Low");
  const auto top = root.searchFile(L"Data\\Public\\Game\\top.lsf");
  CHECK(top->getAlternatives().size() == 1);
  CHECK(!top->getAlternatives().empty() && top->getAlternatives()[0].isFromArchive());

  // a file three mods have: each one's copy moves, also one that isn't the winner's
  DirectoryEntry three(L"data", nullptr, 0);
  int priority = 0;
  for (const char* name : {"One", "Two", "Three"}) {
    const QString dir = g_root + "/three/" + name;
    kit::write(dir + "/Public/x.lsf", name);
    refresher.addModToStructure(&three, name, ++priority, dir, {}, {});
  }
  CHECK(three.searchFile(L"Public\\x.lsf")->getAlternatives().size() == 2);
  refresher.moveGameFolders(&three, {{"Two", "Public", "Data/Public"}});
  CHECK(winner(&three, L"Public\\x.lsf") == "Three");
  CHECK(winner(&three, L"Data\\Public\\x.lsf") == "Two");
  refresher.addModToStructure(&three, "Two", 2, g_root + "/three/Two", {}, {});
  refresher.moveGameFolders(&three, {{"One", "Public", "Data/Public"}});
  CHECK(winner(&three, L"Public\\x.lsf") == "Three");
  CHECK(three.searchFile(L"Data\\Public\\x.lsf")->getAlternatives().size() == 1);
  QDir(g_root + "/three").removeRecursively();

  ModInfo::clear();
  for (const auto& f : extra) {
    QFile::remove(f);
  }
  QDir(modDir("Low") + "/Public").removeRecursively();
  QDir(modDir("High") + "/Public").removeRecursively();
  QDir(modDir("High") + "/Data").removeRecursively();
}

void refreshing()
{
  // the mods know their archives when MO2 parses them
  g_settings->setArchiveParsing(true);
  readMods();
  DirectoryRefresher refresher(&g_core, 3);
  CHECK(refresher.stealDirectoryStructure() == nullptr);
  g_game.m_secondary = {{"Extra", QDir(g_root + "/extra")}};
  qApp->setProperty("managed_game",
                    QVariant::fromValue(static_cast<MOBase::IPluginGame*>(&g_game)));
  g_core.container.m_features.features = {g_plugins};
  g_plugins->m_order                   = {"Low.esp"};

  QSignalSpy done(&refresher, &DirectoryRefresher::refreshed);
  QSignalSpy failed(&refresher, &DirectoryRefresher::refreshFailed);
  QSignalSpy errors(&refresher, &DirectoryRefresher::error);
  std::mutex mutex;
  std::vector<std::pair<int, bool>> progress;
  QObject::connect(
      &refresher, &DirectoryRefresher::progress, &refresher,
      [&](const DirectoryRefreshProgress* p) {
        std::scoped_lock lock(mutex);
        progress.push_back({p->percentDone(), p->finished()});
      },
      Qt::DirectConnection);

  // a mod that is gone, and one with a reserved name, are skipped
  auto mods = modList({"High", "Low", "Gone", "data"});
  // High above Low whatever the order of the list
  std::get<2>(mods[0]) = 7;
  std::get<2>(mods[1]) = 2;
  kit::DialogCloser closer;
  kit::logLines().clear();
  refresher.setMods(mods, Enabled);
  CHECK(kit::logHas("the mod 'Gone' is no longer there, skipped"));

  for (const bool parsing : {true, false}) {
    g_settings->setArchiveParsing(parsing);
    done.clear();
    progress.clear();
    refresher.setMods(mods, Enabled);
    refresher.refresh();
    CHECK(done.count() == 1 && failed.count() == 0 && errors.count() == 0);
    std::unique_ptr<DirectoryEntry> root(refresher.stealDirectoryStructure());
    CHECK(root != nullptr);
    CHECK(refresher.stealDirectoryStructure() == nullptr);
    CHECK(winner(root.get(), L"game.esm") == "data");
    CHECK(winner(root.get(), L"extra.txt") == "Extra");
    CHECK(winner(root.get(), L"textures\\sky.dds") == "High");
    CHECK(root->searchFile(L"textures\\sky.dds")->getAlternatives().size() == 2);
    CHECK(root->getOriginByName(L"High").getPriority() == 8);
    CHECK(winner(root.get(), L"meta.ini").isEmpty());
    CHECK(winner(root.get(), L"from-data-mod.txt").isEmpty());
    CHECK((winner(root.get(), L"sounds\\low.wav") == "Low") == parsing);
    CHECK(progress.size() == 3);
    CHECK(!progress.empty() && progress.back().first == 100 && progress.back().second);
  }

  // content outside MO2 steals its files from the game
  std::vector<DirectoryRefresher::EntryInfo> entries{
      {"Stolen", g_data, {g_data + "/Dawn.esm"}, {}, 3},
      {"High", modDir("High"), {}, {}, 4}};
  {
    DirectoryEntry root(L"data", nullptr, 0);
    DirectoryStats stats;
    root.addFromOrigin(L"data", W(g_data), 0, stats);
    DirectoryRefreshProgress p(&refresher);
    refresher.addMultipleModsFilesToStructure(&root, entries, &p);
    CHECK(winner(&root, L"Dawn.esm") == "Stolen");
    CHECK(winner(&root, L"textures\\high.dds") == "High");
    CHECK(p.percentDone() == 100 && !p.finished());
    p.start(0);
    CHECK(p.percentDone() == 100);
  }
  // without progress, and from a thread that isn't the refresher's (a mod enabled while
  // a refresh runs uses threads of its own)
  {
    DirectoryEntry root(L"data", nullptr, 0);
    std::thread other([&] {
      refresher.addMultipleModsFilesToStructure(&root, entries);
    });
    other.join();
    CHECK(winner(&root, L"textures\\high.dds") == "High");
  }

  // a refresh that can't finish leaves no half a structure behind
  g_settings->setArchiveParsing(true);
  g_plugins->m_asked = [] {
    throw std::runtime_error("no load order");
  };
  done.clear();
  progress.clear();
  kit::logLines().clear();
  refresher.setMods(mods, Enabled);
  refresher.refresh();
  CHECK(done.count() == 0 && failed.count() == 1 && errors.count() == 1);
  CHECK(errors.count() == 1 && errors[0][0].toString().contains("no load order"));
  CHECK(kit::logHas("the directory refresh failed: no load order"));
  CHECK(refresher.stealDirectoryStructure() == nullptr);
  CHECK(!progress.empty() && progress.back().second);
  g_plugins->m_asked = nullptr;
  g_settings->setArchiveParsing(false);
  // and the next one works
  refresher.refresh();
  CHECK(done.count() == 1);
  delete refresher.stealDirectoryStructure();

  QApplication::processEvents();
  g_game.m_secondary.clear();
  g_core.container.m_features.features = {};
  ModInfo::clear();
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("directoryrefresher_test");
  g_root = kit::scratch("refresher");
  g_mods = g_root + "/instance/mods";
  g_data = g_root + "/game/Data";

  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  settings.paths().setBase(g_root + "/instance");
  settings.setArchiveParsing(false);
  g_settings = &settings;
  QDir().mkpath(g_mods);
  QDir().mkpath(settings.paths().overwrite());
  g_core.game = &g_game;
  makeInstance();

  const std::pair<const char*, void (*)()> tests[] = {{"reservedNames", reservedNames},
                                                      {"cleaning", cleaning},
                                                      {"reloading", reloading},
                                                      {"archives", archives},
                                                      {"stealing", stealing},
                                                      {"gameArchives", gameArchives},
                                                      {"gameFolderMoves", gameFolderMoves},
                                                      {"refreshing", refreshing}};
  for (const auto& [name, test] : tests) {
    std::printf("-- %s\n", name);
    test();
  }
  ModInfo::clear();
  return kit::finish("directoryrefresher_test");
}
