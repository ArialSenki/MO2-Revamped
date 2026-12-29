// MO2 Revamped: tests for scriptextendersetup.cpp (not shipped): the extender's file names and versions
// (what a DLL name says about the game, the pinned builds, when it matches), finding the extender in an
// archive (at the root, in its only folder, with Data, with other DLLs next to it), the questions (copy
// into the game folder, by hand, as a regular mod; a build for another game version, in the game folder
// or a mod's Root folder), copying into the game folder all or nothing (files in use, files that can't be
// copied, an older version going away), the record a mod keeps of what it copied and what is offered for
// removal, and which exe is the loader. Archives are folders read through FolderArchive; the dialogs are
// answered by pressing buttons by their text, and the Recycle Bin is a function the test sets.
// Build and run: coverage.ps1 -Only organizer -OnlyTests scriptextendersetup_test
#include "scriptextendersetup.h"

#include "../fault_seam.h"
#include "../shell_seam.h"
#include "archivefiletree.h"
#include "fluentchoices.h"
#include "fluentdialogs.h"
#include "test_fakes.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "winrarfallback.h"

#include <scriptextender.h>

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <windows.h>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- FluentContentDialog and the option cards, without the Fluent pass (fluentdialogs.cpp and
// fluentchoices.cpp aren't built here)

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent)
{
  setObjectName(objectName);
  setWindowTitle(title);
  auto* layout = new QVBoxLayout(this);
  m_text       = new QLabel(text, this);
  m_text->setWordWrap(true);
  layout->addWidget(m_text);
  m_body = new QVBoxLayout;
  layout->addLayout(m_body);
  m_buttons = new QHBoxLayout;
  layout->addLayout(m_buttons);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool primary)
{
  auto* button = new QPushButton(text, this);
  m_buttons->addWidget(button);
  if (primary && !m_hasDefault) {
    button->setDefault(true);
    m_hasDefault = true;
  }
  return button;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

FluentCardButton::FluentCardButton(QWidget* parent) : QAbstractButton(parent) {}

QRectF FluentCardButton::cardRect() const
{
  return QRectF(rect());
}

void FluentCardButton::paintCard(QPainter&, bool) const {}

void FluentCardButton::focusInEvent(QFocusEvent* event)
{
  QAbstractButton::focusInEvent(event);
}

void FluentCardButton::focusOutEvent(QFocusEvent* event)
{
  QAbstractButton::focusOutEvent(event);
}

void FluentCardButton::keyPressEvent(QKeyEvent* event)
{
  QAbstractButton::keyPressEvent(event);
}

bool FluentCardButton::event(QEvent* event)
{
  return QAbstractButton::event(event);
}

FluentOptionCard::FluentOptionCard(char16_t glyph, const QString& title,
                                   const QString& description, QWidget* parent)
    : FluentCardButton(parent), m_glyph(glyph), m_description(description)
{
  setText(title);
}

void FluentOptionCard::setRecommended(bool recommended)
{
  m_recommended = recommended;
}

QSize FluentOptionCard::sizeHint() const
{
  return {400, 60};
}

QSize FluentOptionCard::minimumSizeHint() const
{
  return {200, 40};
}

int FluentOptionCard::heightForWidth(int) const
{
  return 60;
}

void FluentOptionCard::paintEvent(QPaintEvent*) {}

FluentOptionCard* FluentChoices::addOption(FluentContentDialog& dialog, char16_t glyph,
                                           const QString& title, const QString& description,
                                           int result)
{
  auto* card = new FluentOptionCard(glyph, title, description, &dialog);
  dialog.body()->addWidget(card);
  QObject::connect(card, &QAbstractButton::clicked, &dialog,
                   [&dialog, result] { dialog.done(result); });
  return card;
}

namespace
{
QString g_root;

// ---- the extender and the game

class Extender : public ScriptExtender
{
public:
  QString m_loader     = "skse64_loader.exe";
  QString m_loaderPath = {};
  QString BinaryName() const override { return m_loader; }
  QString PluginPath() const override { return "skse/plugins"; }
  QString loaderName() const override { return m_loader; }
  QString loaderPath() const override { return m_loaderPath; }
  QString savegameExtension() const override { return "skse"; }
  bool isInstalled() const override { return true; }
  QString getExtenderVersion() const override { return "2.0"; }
  WORD getArch() const override { return 0x8664; }
};

class Game : public uitest::FakeGame
{
public:
  QString m_version = "1.6.1170.0";
  Game() : FakeGame("Skyrim Special Edition") {}
  QString gameVersion() const override { return m_version; }
};

QString gameDirOf(const QString& name)
{
  return g_root + "/" + name;
}

std::unique_ptr<Extender> extenderIn(const QString& dir, const QString& loader = "skse64_loader.exe")
{
  auto e          = std::make_unique<Extender>();
  e->m_loader     = loader;
  e->m_loaderPath = QDir::toNativeSeparators(dir + "/" + loader);
  return e;
}

// an archive: a folder read through FolderArchive, as a file tree
struct Archived
{
  std::unique_ptr<FolderArchive> archive = std::make_unique<FolderArchive>();
  std::shared_ptr<ArchiveFileTree> tree;
};

std::vector<std::unique_ptr<Archived>> g_archives;

std::shared_ptr<IFileTree> treeOf(const QString& folder)
{
  auto a = std::make_unique<Archived>();
  a->archive->open(QDir::toNativeSeparators(folder).toStdWString(), {});
  a->tree = ArchiveFileTree::makeTree(*a->archive);
  auto tree = a->tree;
  g_archives.push_back(std::move(a));
  return tree;
}

QStringList nameList(const std::vector<std::shared_ptr<const FileTreeEntry>>& entries)
{
  QStringList names;
  for (const auto& e : entries) {
    names << e->name();
  }
  names.sort();
  return names;
}

// ---- names and versions

void names()
{
  auto e = std::make_unique<Extender>();
  CHECK(ScriptExtenderSetup::filePrefix(*e) == "skse64_");
  CHECK(ScriptExtenderSetup::displayName(*e) == "SKSE64");
  e->m_loader = "F4SE_Loader.exe";
  CHECK(ScriptExtenderSetup::filePrefix(*e) == "f4se_");
  CHECK(ScriptExtenderSetup::displayName(*e) == "F4SE");
  e->m_loader = "obse_loader.exe";
  CHECK(ScriptExtenderSetup::displayName(*e) == "OBSE");
  // no prefix to find: a loader that is only "loader.exe", or not named like one
  e->m_loader = "loader.exe";
  CHECK(ScriptExtenderSetup::filePrefix(*e).isEmpty());
  CHECK(ScriptExtenderSetup::displayName(*e) == "Script Extender");
  e->m_loader = "launcher.exe";
  CHECK(ScriptExtenderSetup::filePrefix(*e).isEmpty());
  e->m_loader = "";
  CHECK(ScriptExtenderSetup::filePrefix(*e).isEmpty());

  // the game versions in the names of the runtime DLLs
  using S = ScriptExtenderSetup;
  CHECK(S::runtimeVersions({"skse64_1_6_1170.dll"}, "").isEmpty());
  CHECK(S::runtimeVersions({"skse64_1_6_1170.dll", "SKSE64_1_5_97.DLL"}, "skse64_") ==
        QStringList({"1.6.1170", "1.5.97"}));
  CHECK(S::runtimeVersions({"skse64_steam_loader.dll", "skse64_loader.exe", "skse64_readme.txt", "nvse_editor_1_4.dll"},
                           "skse64_")
            .isEmpty());
  CHECK(S::runtimeVersions({"fose_1_7.dll"}, "fose_") == QStringList({"1.7.0.3"}));   // pinned: not Steam's 1.7.0.4
  CHECK(S::runtimeVersions({"nvse_1_4.dll"}, "nvse_") == QStringList({"1.4.0.525"}));
  CHECK(S::runtimeVersions({"fose_1_7_0_4.dll"}, "fose_") == QStringList({"1.7.0.4"}));

  // matches: the game's version starts with the extender's, zeros left out
  CHECK(S::matchesGame({"1.6.1170"}, "1.6.1170.0"));
  CHECK(S::matchesGame({"1.4.0.525"}, "1.4.0.525"));
  CHECK(S::matchesGame({"1.4"}, "1.4.0.525"));
  CHECK(S::matchesGame({"1.2.416"}, "1.2.0.416"));
  CHECK(!S::matchesGame({"1.6.1170"}, "1.5.97.0"));
  CHECK(!S::matchesGame({"1.6.1170.1"}, "1.6.1170.0"));
  CHECK(S::matchesGame({"1.5.97", "1.6.1170"}, "1.6.1170.0"));   // one of several
  CHECK(S::matchesGame({}, "1.6.1170.0"));                       // nothing to compare
  CHECK(S::matchesGame({"1.6.1170"}, ""));                       // the game's version isn't known
  CHECK(S::matchesGame({"1.6.1170"}, "not a version"));
  CHECK(!S::matchesGame({"x.y"}, "1.6.1170.0"));                 // an extender version that isn't numbers
  CHECK(S::matchesGame({"1.6.1170", "x.y"}, "1.6.1170.0"));
  CHECK(!S::matchesGame({"1.6.1170.0.5"}, "1.6.1170.0"));         // longer than the game's
}

// ---- the files of the extender in a folder

void installed()
{
  const QString dir = gameDirOf("installed");
  kit::write(dir + "/skse64_loader.exe");
  kit::write(dir + "/skse64_1_6_1170.dll");
  kit::write(dir + "/skse64_readme.txt");
  kit::write(dir + "/other.dll");
  kit::write(dir + "/SKSE64_steam_loader.DLL");
  auto files = ScriptExtenderSetup::installedFiles(QDir(dir), "skse64_");
  files.sort();
  CHECK(files == QStringList({"SKSE64_steam_loader.DLL", "skse64_1_6_1170.dll", "skse64_loader.exe"}));
  CHECK(ScriptExtenderSetup::installedFiles(QDir(dir), "").isEmpty());
  CHECK(ScriptExtenderSetup::installedFiles(QDir(gameDirOf("nothing")), "skse64_").isEmpty());

  auto e = extenderIn(dir);
  CHECK(ScriptExtenderSetup::loaderDir(*e).absolutePath() == QDir(dir).absolutePath());
  CHECK(ScriptExtenderSetup::isLoader(dir + "/skse64_loader.exe", *e));
  CHECK(ScriptExtenderSetup::isLoader(dir + "/SKSE64_LOADER.exe", *e));
  CHECK(ScriptExtenderSetup::isLoader(dir + "/sub/../skse64_loader.exe", *e));
  CHECK(!ScriptExtenderSetup::isLoader(dir + "/other.exe", *e));
  CHECK(!ScriptExtenderSetup::isLoader("", *e));
}

// ---- the extender in an archive

void detecting()
{
  auto e = extenderIn(gameDirOf("any"));
  using S = ScriptExtenderSetup;

  CHECK(!S::detect(nullptr, *e));
  // at the root, with its DLLs and a Data folder, and a file that would replace the game's
  const QString root = gameDirOf("arch-root");
  kit::write(root + "/skse64_loader.exe");
  kit::write(root + "/skse64_1_6_1170.dll");
  kit::write(root + "/steam_api64.dll");
  kit::write(root + "/readme.txt");
  kit::write(root + "/Data/Scripts/x.pex");
  auto layout = S::detect(treeOf(root), *e);
  CHECK(layout.has_value());
  if (layout) {
    CHECK(nameList(layout->gameFiles) == QStringList({"skse64_1_6_1170.dll", "skse64_loader.exe"}));
    CHECK(layout->data != nullptr);
    CHECK(layout->base != nullptr);
  }
  // in the archive's only folder, with no Data
  const QString only = gameDirOf("arch-only");
  kit::write(only + "/skse64_2_02_06/skse64_loader.exe");
  kit::write(only + "/skse64_2_02_06/skse64_1_6_1170.dll");
  kit::write(only + "/readme.txt");
  layout = S::detect(treeOf(only), *e);
  CHECK(layout.has_value() && layout->data == nullptr && layout->gameFiles.size() == 2);
  // two folders: not sure which; one folder without the loader
  const QString two = gameDirOf("arch-two");
  kit::write(two + "/a/skse64_loader.exe");
  kit::write(two + "/b/x.txt");
  CHECK(!S::detect(treeOf(two), *e));
  const QString nothing = gameDirOf("arch-nothing");
  kit::write(nothing + "/a/x.txt");
  CHECK(!S::detect(treeOf(nothing), *e));
  // no folder at all, no loader
  const QString flat = gameDirOf("arch-flat");
  kit::write(flat + "/x.txt");
  CHECK(!S::detect(treeOf(flat), *e));
  // an extender with no loader name
  auto none = extenderIn(gameDirOf("any"), "");
  CHECK(!S::detect(treeOf(root), *none));
  // an extender whose loader name has no prefix: only the loader counts
  auto plain = extenderIn(gameDirOf("any"), "loader.exe");
  const QString plainDir = gameDirOf("arch-plain");
  kit::write(plainDir + "/loader.exe");
  kit::write(plainDir + "/something.dll");
  layout = S::detect(treeOf(plainDir), *plain);
  CHECK(layout.has_value() && nameList(layout->gameFiles) == QStringList({"loader.exe"}));
}

// ---- the questions

// what the shell was asked to open
QStringList g_opened;

BOOL WINAPI recordShell(SHELLEXECUTEINFOW* info)
{
  g_opened << QString::fromWCharArray(info->lpFile);
  info->hInstApp = reinterpret_cast<HINSTANCE>(33);
  return TRUE;
}

void asking()
{
  kit::ButtonClicker clicker;
  Game game;
  auto e = extenderIn(gameDirOf("ask"));
  ScriptExtenderSetup::Layout layout;
  const QString root = gameDirOf("arch-ask");
  kit::write(root + "/skse64_loader.exe");
  kit::write(root + "/skse64_1_6_1170.dll");
  layout = *ScriptExtenderSetup::detect(treeOf(root), *e);

  using C = ScriptExtenderSetup::Choice;
  clicker.answers = {"Install it in the game folder"};
  CHECK(ScriptExtenderSetup::ask(nullptr, *e, game, layout) == C::GameFolder);
  CHECK(!clicker.titles.empty() && clicker.titles.back().contains("SKSE64"));
  CHECK(!clicker.labelTexts.back().contains("is for version"));   // the DLL is for this game
  clicker.answers = {"copy the files myself"};
  CHECK(ScriptExtenderSetup::ask(nullptr, *e, game, layout) == C::Myself);
  clicker.answers = {"Install it as a &mod"};
  CHECK(ScriptExtenderSetup::ask(nullptr, *e, game, layout) == C::Mod);
  clicker.answers = {"Cancel"};
  CHECK(ScriptExtenderSetup::ask(nullptr, *e, game, layout) == C::Cancel);
  clicker.answers = {};
  CHECK(ScriptExtenderSetup::ask(nullptr, *e, game, layout) == C::Cancel);
  // a build for another game version: said in the dialog
  game.m_version  = "1.5.97.0";
  clicker.answers = {"Cancel"};
  CHECK(ScriptExtenderSetup::ask(nullptr, *e, game, layout) == C::Cancel);
  CHECK(clicker.labelTexts.back().contains("is for version 1.6.1170 of the game"));
  game.m_version = "1.6.1170.0";

  // the manual steps, with and without a problem
  clicker.answers = {"Close"};
  ScriptExtenderSetup::showManualSteps(nullptr, *e, QDir(gameDirOf("ask")), {"skse64_loader.exe", "skse64_1_6_1170.dll"});
  CHECK(clicker.labelTexts.back().contains("skse64_loader.exe\nskse64_1_6_1170.dll"));
  CHECK(!clicker.labelTexts.back().contains("went wrong"));
  clicker.answers = {"Close"};
  ScriptExtenderSetup::showManualSteps(nullptr, *e, QDir(gameDirOf("ask")), {"skse64_loader.exe"}, "went wrong");
  CHECK(clicker.labelTexts.back().startsWith("Copy SKSE64") == false);
  CHECK(clicker.labelTexts.back().contains("went wrong"));
  clicker.answers = {};
  ScriptExtenderSetup::showManualSteps(nullptr, *e, QDir(gameDirOf("ask")), {});
  // the game folder is opened in Explorer (the shell call is the test's own)
  CHECK(QDir().mkpath(gameDirOf("ask")));
  const auto realShell = shellseam::setShellExecute(&recordShell);
  g_opened.clear();
  clicker.answers = {"Open the game folder"};
  ScriptExtenderSetup::showManualSteps(nullptr, *e, QDir(gameDirOf("ask")), {});
  shellseam::setShellExecute(realShell);
  CHECK(g_opened.size() == 1 &&
        QDir::fromNativeSeparators(g_opened.value(0)) == QDir(gameDirOf("ask")).absolutePath());

  // fitting a dialog to the height its texts take
  QDialog plain;
  ScriptExtenderSetup::fitHeight(plain, 300);
  CHECK(plain.width() == 300);
  QDialog withLayout;
  auto* layoutBox = new QVBoxLayout(&withLayout);
  auto* label     = new QLabel(QString(400, 'x'), &withLayout);
  label->setWordWrap(true);
  layoutBox->addWidget(label);
  ScriptExtenderSetup::fitHeight(withLayout, 200);
  CHECK(withLayout.width() == 200 && withLayout.height() > 20);
}

// ---- before the game starts

void launching()
{
  kit::ButtonClicker clicker;
  Game game;
  const QString dir = gameDirOf("launch");
  auto e            = extenderIn(dir);

  // nothing of the extender in the game folder, or the build for this game: no question
  QDir().mkpath(dir);
  CHECK(ScriptExtenderSetup::confirmLaunch(nullptr, *e, game));
  kit::write(dir + "/skse64_1_6_1170.dll");
  CHECK(ScriptExtenderSetup::confirmLaunch(nullptr, *e, game));
  CHECK(clicker.titles.empty());

  // a build for another version: start anyway, or not
  game.m_version  = "1.5.97.0";
  clicker.answers = {"Start anyway"};
  kit::logHas("", true);
  CHECK(ScriptExtenderSetup::confirmLaunch(nullptr, *e, game));
  CHECK(kit::logHas("in the game folder is for"));
  CHECK(clicker.labelTexts.back().contains("in its folder is for 1.6.1170"));
  CHECK(clicker.labelTexts.back().contains("after a game update"));
  clicker.answers = {"Cancel"};
  CHECK(!ScriptExtenderSetup::confirmLaunch(nullptr, *e, game));
  clicker.answers = {};
  CHECK(!ScriptExtenderSetup::confirmLaunch(nullptr, *e, game));

  // a mod's Root folder
  clicker.answers = {"Cancel"};
  kit::logHas("", true);
  CHECK(!ScriptExtenderSetup::confirmRootLaunch(nullptr, *e, game, {"skse64_1_6_1170.dll"}));
  CHECK(kit::logHas("in a mod's Root folder is for"));
  CHECK(clicker.labelTexts.back().contains("in your mods is for 1.6.1170"));
  clicker.answers = {"Start anyway"};
  CHECK(ScriptExtenderSetup::confirmRootLaunch(nullptr, *e, game, {"skse64_1_6_1170.dll"}));
  game.m_version = "1.6.1170.0";
  CHECK(ScriptExtenderSetup::confirmRootLaunch(nullptr, *e, game, {"skse64_1_6_1170.dll"}));
  CHECK(ScriptExtenderSetup::confirmRootLaunch(nullptr, *e, game, {"readme.txt"}));

  // FOSE on Steam's Fallout 3: the usual fix is named
  auto fose = extenderIn(gameDirOf("fose"), "fose_loader.exe");
  game.m_version  = "1.7.0.4";
  clicker.answers = {"Cancel"};
  CHECK(!ScriptExtenderSetup::confirmRootLaunch(nullptr, *fose, game, {"fose_1_7.dll"}));
  CHECK(clicker.labelTexts.back().contains("Anniversary Patcher"));
  game.m_version = "1.6.1170.0";
}

// ---- copying into the game folder

void copying()
{
  Game game;
  std::vector<QString> trashed;
  bool trashWorks = true;
  ScriptExtenderSetup::setTrashForTest([&](const QString& path) {
    trashed.push_back(QFileInfo(path).fileName());
    if (trashWorks) {
      return QFile::remove(path);
    }
    return false;
  });

  const QString src = gameDirOf("copy-src");
  kit::write(src + "/skse64_loader.exe", "loader-new");
  kit::write(src + "/skse64_1_6_1170.dll", "dll-new");
  const QList<QPair<QString, QString>> files = {{"skse64_loader.exe", src + "/skse64_loader.exe"},
                                                {"skse64_1_6_1170.dll", src + "/skse64_1_6_1170.dll"}};
  QStringList removed;

  // a clean folder
  const QString dir = gameDirOf("copy-game");
  QDir().mkpath(dir);
  CHECK(ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", &removed).isEmpty());
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_loader.exe")) == "loader-new");
  CHECK(!QFileInfo::exists(dir + "/skse64_loader.exe.mo2new") && !QFileInfo::exists(dir + "/skse64_loader.exe.mo2old"));
  CHECK(removed.isEmpty());

  // an older version there: its files are replaced, and those the new version doesn't have go to the bin
  kit::write(dir + "/skse64_loader.exe", "loader-old");
  kit::write(dir + "/skse64_1_6_1130.dll", "dll-old");
  kit::write(dir + "/skse64_steam_loader.dll", "steam");   // an extender file too
  kit::write(dir + "/unrelated.dll", "unrelated");
  trashed.clear();
  CHECK(ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", &removed).isEmpty());
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_loader.exe")) == "loader-new");
  CHECK(!QFileInfo::exists(dir + "/skse64_1_6_1130.dll") && QFileInfo::exists(dir + "/unrelated.dll"));
  removed.sort();
  CHECK(removed == QStringList({"skse64_1_6_1130.dll", "skse64_steam_loader.dll"}));
  CHECK(std::find(trashed.begin(), trashed.end(), "skse64_loader.exe.mo2old") != trashed.end());
  // with no list to fill
  kit::write(dir + "/skse64_9_9_9.dll", "x");
  CHECK(ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", nullptr).isEmpty());
  // the bin can't take the old ones: they stay, and the copy still worked
  kit::write(dir + "/skse64_8_8_8.dll", "x");
  trashWorks = false;
  kit::logHas("", true);
  removed.clear();
  CHECK(ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", &removed).isEmpty());
  CHECK(removed.isEmpty() && QFileInfo::exists(dir + "/skse64_8_8_8.dll"));
  CHECK(kit::logHas("of an older version couldn't be removed"));
  CHECK(!QFileInfo::exists(dir + "/skse64_loader.exe.mo2old"));   // set aside, then deleted instead
  QFile::remove(dir + "/skse64_8_8_8.dll");
  trashWorks = true;

  // the set-aside copy can be neither sent to the bin nor deleted: said in the log
  {
    HANDLE hold = INVALID_HANDLE_VALUE;
    ScriptExtenderSetup::setTrashForTest([&](const QString& path) {
      if (path.endsWith(".mo2old") && hold == INVALID_HANDLE_VALUE) {
        hold = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      }
      return false;
    });
    kit::logHas("", true);
    CHECK(ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", &removed).isEmpty());
    CHECK(kit::logHas("couldn't be removed; delete it by hand"));
    if (hold != INVALID_HANDLE_VALUE) {
      ::CloseHandle(hold);
    }
    QFile::remove(dir + "/skse64_loader.exe.mo2old");
    QFile::remove(dir + "/skse64_1_6_1170.dll.mo2old");
    ScriptExtenderSetup::setTrashForTest([&](const QString& path) { return QFile::remove(path); });
  }

  // the game folder can't be written to (it isn't there)
  kit::logHas("", true);
  const QString problem = ScriptExtenderSetup::copyToGame(files, QDir(gameDirOf("no/such/game")), "skse64_", &removed);
  CHECK(problem.contains("Start MO2 as administrator"));
  CHECK(kit::logHas("can't write in the game folder"));

  // a file the game has open can't be replaced: nothing is changed
  kit::write(dir + "/skse64_loader.exe", "in-use");
  HANDLE hold = ::CreateFileW(QDir::toNativeSeparators(dir + "/skse64_loader.exe").toStdWString().c_str(),
                              GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  const QString inUse = ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", &removed);
  CHECK(inUse.contains("is in use and can't be replaced"));
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_1_6_1170.dll")) == "dll-new");
  if (hold != INVALID_HANDLE_VALUE) {
    ::CloseHandle(hold);
  }

  // a file the game has open for reading and writing but that can't be renamed: the ones already set
  // aside come back
  kit::write(dir + "/skse64_loader.exe", "loader-before");
  kit::write(dir + "/skse64_1_6_1170.dll", "dll-before");
  hold = ::CreateFileW(QDir::toNativeSeparators(dir + "/skse64_1_6_1170.dll").toStdWString().c_str(), GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  kit::logHas("", true);
  const QString stuck = ScriptExtenderSetup::copyToGame(files, QDir(dir), "skse64_", &removed);
  CHECK(stuck.contains("is in use and can't be replaced"));
  CHECK(kit::logHas("can't replace"));
  if (hold != INVALID_HANDLE_VALUE) {
    ::CloseHandle(hold);
  }
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_loader.exe")) == "loader-before");
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_1_6_1170.dll")) == "dll-before");
  CHECK(!QFileInfo::exists(dir + "/skse64_loader.exe.mo2old") && !QFileInfo::exists(dir + "/skse64_loader.exe.mo2new"));

  // a file that can't be copied (the source is gone) after one that was: put back as it was
  kit::write(dir + "/skse64_loader.exe", "as-it-was");
  const QList<QPair<QString, QString>> broken = {{"skse64_loader.exe", src + "/skse64_loader.exe"},
                                                 {"skse64_missing.dll", src + "/missing.dll"}};
  kit::logHas("", true);
  const QString failed = ScriptExtenderSetup::copyToGame(broken, QDir(dir), "skse64_", &removed);
  CHECK(failed.contains("skse64_missing.dll couldn't be copied"));
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_loader.exe")) == "as-it-was");
  CHECK(!QFileInfo::exists(dir + "/skse64_loader.exe.mo2new"));
  CHECK(kit::logHas("can't copy"));

  // the same name twice: the second copy can't take it any more, and what was done
  // is undone, the new file that had taken it too
  kit::write(dir + "/skse64_loader.exe", "before-twice");
  const QList<QPair<QString, QString>> twice = {
      {"skse64_loader.exe", src + "/skse64_loader.exe"},
      {"skse64_loader.exe", src + "/skse64_loader.exe"}};
  kit::logHas("", true);
  const QString again = ScriptExtenderSetup::copyToGame(twice, QDir(dir), "skse64_", &removed);
  CHECK(again.contains("skse64_loader.exe couldn't be copied"));
  CHECK(kit::logHas("can't rename"));
  CHECK(QString::fromUtf8(kit::read(dir + "/skse64_loader.exe")) == "before-twice");
  CHECK(!QFileInfo::exists(dir + "/skse64_loader.exe.mo2old") && !QFileInfo::exists(dir + "/skse64_loader.exe.mo2new"));

  ScriptExtenderSetup::setTrashForTest({});
}

// ---- the record a mod keeps

void records()
{
  const QString mods = gameDirOf("mods");
  const QString game = gameDirOf("record-game");
  auto e             = extenderIn(game);
  kit::write(game + "/skse64_loader.exe", "loader");
  kit::write(game + "/skse64_1_6_1170.dll", "dll");
  kit::write(game + "/steam_api64.dll", "steam");
  const QString mod = mods + "/SKSE64";
  QDir().mkpath(mod);

  // nothing recorded yet
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).isEmpty());
  ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe", "skse64_1_6_1170.dll"});
  auto recorded = ScriptExtenderSetup::recordedFiles(mod, *e);
  recorded.sort();
  CHECK(recorded.size() == 2 && recorded[0].endsWith("skse64_1_6_1170.dll") && recorded[1].endsWith("skse64_loader.exe"));

  // a file changed since: it isn't this mod's; one gone isn't offered
  kit::write(game + "/skse64_1_6_1170.dll", "changed");
  kit::logHas("", true);
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).size() == 1);
  CHECK(kit::logHas("isn't the copy this mod made"));
  QFile::remove(game + "/skse64_loader.exe");
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).isEmpty());
  kit::write(game + "/skse64_loader.exe", "loader");
  kit::write(game + "/skse64_1_6_1170.dll", "dll");

  // a file of the game folder that opens and can't be read (another program holds part
  // of it): never taken for this mod's copy, so never offered for removal, whether it
  // can't be read when it is recorded or when it is looked for
  {
    ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe", "skse64_1_6_1170.dll"});
    {
      faultseam::FailReads reads(L"Qt6Core.dll", L"skse64_1_6_1170.dll");
      const auto offered = ScriptExtenderSetup::recordedFiles(mod, *e);
      CHECK(reads.failed() > 0);
      CHECK(offered.size() == 1 && offered[0].endsWith("skse64_loader.exe"));
      ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe", "skse64_1_6_1170.dll"});
    }
    const auto offered = ScriptExtenderSetup::recordedFiles(mod, *e);
    CHECK(offered.size() == 1 && offered[0].endsWith("skse64_loader.exe"));
    CHECK(kit::read(game + "/skse64_1_6_1170.dll") == "dll");
    ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe", "skse64_1_6_1170.dll"});
  }

  // a mod copied from another instance: its record is for another game folder
  auto elsewhere = extenderIn(gameDirOf("other-game"));
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *elsewhere).isEmpty());

  // a damaged record: names of other files, a path, a record with no digests
  {
    QSettings meta(mod + "/meta.ini", QSettings::IniFormat);
    meta.beginGroup("scriptExtender");
    meta.setValue("gameFiles", QStringList({"steam_api64.dll", "..\\x.dll", "skse64_loader.exe", "skse64_gone.dll"}));
    meta.setValue("gameFileDigests", QStringList({"x", "y"}));
    meta.endGroup();
    meta.sync();
  }
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).isEmpty());   // loader's digest isn't there
  {
    QSettings meta(mod + "/meta.ini", QSettings::IniFormat);
    meta.beginGroup("scriptExtender");
    meta.setValue("gameDirectory", "");
    meta.endGroup();
    meta.sync();
  }
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).isEmpty());   // no folder recorded
  {
    QSettings meta(mod + "/meta.ini", QSettings::IniFormat);
    meta.beginGroup("scriptExtender");
    meta.setValue("gameDirectory", ".");
    meta.endGroup();
    meta.sync();
  }
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).isEmpty());

  // another mod with a record for the same game folder loses it; one for another folder, one with
  // none, and a folder with no meta.ini keep theirs
  const QString older = mods + "/SKSE64 old";
  const QString apart = mods + "/SKSE64 apart";
  const QString plain = mods + "/Plain";
  const QString bare  = mods + "/Bare";
  QDir().mkpath(bare);
  ScriptExtenderSetup::writeRecord(older, QDir(game), {"skse64_loader.exe"});
  ScriptExtenderSetup::writeRecord(apart, QDir(gameDirOf("another-game")), {"skse64_loader.exe"});
  kit::write(plain + "/meta.ini", "[General]\nmodid=1\n");
  QDir().mkpath(older);
  kit::logHas("", true);
  ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe"});
  CHECK(kit::logHas("no longer owns the files in the game folder"));
  CHECK(!QSettings(older + "/meta.ini", QSettings::IniFormat).childGroups().contains("scriptExtender"));
  CHECK(QSettings(apart + "/meta.ini", QSettings::IniFormat).childGroups().contains("scriptExtender"));
  CHECK(QSettings(mod + "/meta.ini", QSettings::IniFormat).childGroups().contains("scriptExtender"));
  CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).size() == 1);
  // a file that can't be read has no digest: not offered
  {
    const QString held = game + "/skse64_held.dll";
    kit::write(held, "x");
    ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe", "skse64_held.dll"});
    HANDLE hold = ::CreateFileW(QDir::toNativeSeparators(held).toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(ScriptExtenderSetup::recordedFiles(mod, *e).size() == 1);
    ScriptExtenderSetup::writeRecord(mod, QDir(game), {"skse64_loader.exe", "skse64_held.dll"});   // digest of a file held open
    if (hold != INVALID_HANDLE_VALUE) {
      ::CloseHandle(hold);
    }
  }

  // sending files to the bin: the ones that can't go are returned
  ScriptExtenderSetup::setTrashForTest([](const QString& path) { return !path.contains("keep"); });
  kit::logHas("", true);
  const QStringList failed = ScriptExtenderSetup::removeFiles({game + "/skse64_loader.exe", game + "/keep.dll"});
  CHECK(failed.size() == 1 && failed[0].endsWith("keep.dll"));
  CHECK(kit::logHas("went to the Recycle Bin", false) && kit::logHas("couldn't be removed"));
  CHECK(ScriptExtenderSetup::removeFiles({}).isEmpty());
  ScriptExtenderSetup::setTrashForTest({});
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("scriptextendersetup_test");
  g_root = kit::scratch("scriptextender");

  std::printf("-- names\n");
  names();
  std::printf("-- installed\n");
  installed();
  std::printf("-- detecting\n");
  detecting();
  std::printf("-- asking\n");
  asking();
  std::printf("-- launching\n");
  launching();
  std::printf("-- copying\n");
  copying();
  std::printf("-- records\n");
  records();
  g_archives.clear();
  return kit::finish("scriptextendersetup_test");
}
