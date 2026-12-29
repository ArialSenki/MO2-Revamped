// MO2 Revamped: tests for the instance creation wizard (createinstancedialog.cpp,
// createinstancedialogpages.cpp and createinstancedialogui.cpp) (not shipped): every step's
// choices and what blocks Next, the questions about the game's folder, the review, and what
// creating writes (folders, ini, groups, the desktop shortcut, the isolated copy and the
// rollback when it fails). The real instances, settings and shortcuts on folders in the temp
// folder (the program's folder is made there, with portable.txt, so no instance, setting or
// shortcut of the user's is read or written); the plugins and the Nexus sign-in are
// stand-ins (createinstance_fakes.h), the games are made here, and closing Mod Organizer is
// only recorded.
// Build and run: coverage.ps1 -Only organizer -OnlyTests createinstance_test
#include "createinstancedialog.h"
#include "createinstancedialogpages.h"
#include "createinstancedialogui.h"
#include "envshortcut.h"
#include "instancemanager.h"
#include "selfupdater.h"
#include "settings.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include "shared/util.h"

#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"

#include <bsainvalidation.h>
#include <report.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLinkButton>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QProgressDialog>
#include <QProxyStyle>
#include <QStackedWidget>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QTest>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <windows.h>

#include <aclapi.h>
#include <sddl.h>

#include "../shell_seam.h"

#include <deque>
#include <stdexcept>

using namespace MOBase;
using Dialog = CreateInstanceDialog;

void setExceptionHandlers() {}

namespace cid
{
// the review's name of a kind of instance (createinstancedialogpages.cpp)
QString toLocalizedString(CreateInstanceDialog::Types t);
}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

// closing Mod Organizer: recorded, and refused when a test says so
static bool g_canExit = true;
static int g_exits    = 0;
static QString g_restart;

bool ExitModOrganizer(ExitFlags)
{
  ++g_exits;
  return g_canExit;
}

void SetRestartExecutable(const QString& path)
{
  g_restart = path;
}

namespace
{
QString g_root;   // everything the test makes
QString g_app;    // the program's folder (portable.txt keeps instances and settings in it)
QString g_games;  // the games' folders

class Game : public uitest::FakeGame
{
public:
  QString m_display, m_short;
  QStringList m_variants, m_inis{"game.ini", "prefs.ini"};
  bool m_installed = true;
  QString m_dir;
  QString m_documents;

  Game(const QString& name, bool installed = true)
      : FakeGame(name), m_display(name), m_short(name.toLower().remove(' ')),
        m_installed(installed)
  {
    m_dir       = g_games + "/" + name;
    m_documents = g_root + "/documents/" + name;
    kit::write(m_dir + "/" + m_short + ".exe");
  }
  QString displayGameName() const override { return m_display; }
  QString gameShortName() const override { return m_short; }
  QStringList gameVariants() const override { return m_variants; }
  QStringList iniFiles() const override { return m_inis; }
  bool isInstalled() const override { return m_installed; }
  QDir gameDirectory() const override { return QDir(m_dir); }
  QDir documentsDirectory() const override { return QDir(m_documents); }
  QDir savesDirectory() const override { return QDir(m_documents + "/Saves"); }
  // only the games made here: never one installed on this computer
  bool looksValid(const QDir& dir) const override
  {
    return dir.absolutePath().startsWith(g_games, Qt::CaseInsensitive) &&
           dir.exists(m_short + ".exe");
  }
};

// answers the wizard's windows, in order. A folder picker takes the next of `folders`
// (empty: cancelled); a task dialog or message box gets the button whose text holds the
// next of `buttons` (none: closed); a list question takes `item` (-1: cancelled)
class Answers : public QObject
{
public:
  std::deque<QString> folders, buttons;
  std::deque<int> items;
  QStringList titles, texts, asked, offered;

  Answers()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (!w || qobject_cast<Dialog*>(w) || qobject_cast<QProgressDialog*>(w)) {
        return;
      }
      if (auto* files = qobject_cast<QFileDialog*>(w)) {
        asked << files->windowTitle();
        const QString folder = folders.empty() ? QString() : folders.front();
        if (!folders.empty()) {
          folders.pop_front();
        }
        if (folder.isEmpty()) {
          files->reject();
        } else {
          files->setDirectory(folder);
          files->selectFile(folder);
          static_cast<QDialog*>(files)->done(QDialog::Accepted);
        }
        return;
      }
      if (auto* input = qobject_cast<QInputDialog*>(w)) {
        offered = input->comboBoxItems();
        const int item = items.empty() ? -1 : items.front();
        if (!items.empty()) {
          items.pop_front();
        }
        if (item < 0) {
          input->reject();
        } else {
          input->setTextValue(offered.value(item));
          input->accept();
        }
        return;
      }
      titles << w->windowTitle();
      QString text;
      for (auto* label : w->findChildren<QLabel*>()) {
        text += label->text() + "\n";
      }
      if (auto* box = qobject_cast<QMessageBox*>(w)) {
        text += box->detailedText();
      }
      texts << text;
      const QString wanted = buttons.empty() ? QString() : buttons.front();
      if (!buttons.empty()) {
        buttons.pop_front();
      }
      if (!wanted.isEmpty()) {
        for (auto* b : w->findChildren<QAbstractButton*>()) {
          if (b->text().contains(wanted, Qt::CaseInsensitive)) {
            b->click();
            return;
          }
        }
      }
      if (auto* dialog = qobject_cast<QDialog*>(w)) {
        dialog->reject();
      } else {
        w->close();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

QString native(const QString& path)
{
  return QDir::toNativeSeparators(path);
}

void resetDisk()
{
  QDir(g_app).removeRecursively();
  QDir().mkpath(g_app);
  kit::write(g_app + "/portable.txt", "x");
  QDir(g_root + "/shortcuts").removeRecursively();
  QDir().mkpath(g_root + "/shortcuts/desktop");
  QDir().mkpath(g_root + "/shortcuts/start");
  g_canExit = true;
  g_exits   = 0;
  g_restart.clear();
  GlobalSettings::setHideCreateInstanceIntro(false);
}

QString globalRoot()
{
  return InstanceManager::singleton().globalInstancesRootPath();
}

// an instance that exists already
void instance(const QString& name, const QString& game, bool portable = false,
              const QString& downloads = {}, const QString& group = {})
{
  const auto& m = InstanceManager::singleton();
  const QString dir =
      portable ? m.portableInstancePath(name) : m.instancePath(name);
  QDir().mkpath(dir);
  {
    QSettings ini(dir + "/ModOrganizer.ini", QSettings::IniFormat);
    ini.setValue("gameName", game);  // [General]
    if (!downloads.isEmpty()) {
      ini.setValue("Settings/download_directory", downloads);
    }
  }
  if (!group.isEmpty()) {
    GlobalSettings::setInstanceValue("InstanceGroups",
                                     Instance(dir, portable).instanceIdentifier(),
                                     group);
  }
}

struct Wizard
{
  PluginContainer plugins;
  std::unique_ptr<Dialog> dlg;
  Ui::CreateInstanceDialog* ui = nullptr;

  Wizard(std::initializer_list<Game*> games, bool hideIntro = true)
  {
    for (Game* g : games) {
      plugins.games.push_back(g);
    }
    GlobalSettings::setHideCreateInstanceIntro(hideIntro);
    open();
  }
  void open()
  {
    dlg = std::make_unique<Dialog>(plugins, nullptr);
    ui  = dlg->getUI();
    dlg->show();
    QCoreApplication::processEvents();
  }
  int page() const { return ui->pages->currentIndex(); }
  template <class T>
  bool on() const
  {
    // the wizard's pages in their order
    return page() == indexOf<T>();
  }
  template <class T>
  static int indexOf()
  {
    if constexpr (std::is_same_v<T, cid::IntroPage>) return 0;
    else if constexpr (std::is_same_v<T, cid::TypePage>) return 1;
    else if constexpr (std::is_same_v<T, cid::GamePage>) return 2;
    else if constexpr (std::is_same_v<T, cid::VariantsPage>) return 3;
    else if constexpr (std::is_same_v<T, cid::NamePage>) return 4;
    else if constexpr (std::is_same_v<T, cid::ProfilePage>) return 5;
    else if constexpr (std::is_same_v<T, cid::PathsPage>) return 6;
    else if constexpr (std::is_same_v<T, cid::NexusPage>) return 7;
    else return 8;
  }
  bool nextEnabled() const { return ui->next->isEnabled(); }
  // the games shown, by the text of their buttons
  QStringList shownGames() const
  {
    QStringList result;
    auto* layout = ui->games->layout();
    for (int i = 0; i < layout->count(); ++i) {
      if (auto* b = qobject_cast<QCommandLinkButton*>(layout->itemAt(i)->widget())) {
        result << b->text();
      }
    }
    return result;
  }
  QCommandLinkButton* gameButton(const QString& name) const
  {
    auto* layout = ui->games->layout();
    for (int i = 0; i < layout->count(); ++i) {
      if (auto* b = qobject_cast<QCommandLinkButton*>(layout->itemAt(i)->widget())) {
        if (b->text() == name) {
          return b;
        }
      }
    }
    return nullptr;
  }
  QString checkedGame() const
  {
    QStringList result;
    for (const QString& name : shownGames()) {
      if (gameButton(name)->isChecked()) {
        result << name;
      }
    }
    return result.join('+');
  }
  void type(QLineEdit* edit, const QString& text)
  {
    edit->setText(text);
    emit edit->textEdited(text);
  }
  QStringList review() const
  {
    QStringList rows;
    auto* layout = ui->review->layout();
    for (int i = 0; i < layout->count(); ++i) {
      QWidget* row = layout->itemAt(i)->widget();
      rows << row->findChild<QLabel*>("wizardReviewKey")->text() + "=" +
                  row->findChild<QLabel*>("wizardReviewValue")->text();
    }
    return rows;
  }
  QString reviewValue(const QString& caption) const
  {
    for (const QString& row : review()) {
      if (row.startsWith(caption + "=")) {
        return row.mid(caption.size() + 1);
      }
    }
    return "<none>";
  }
  QToolButton* change(const QString& caption) const
  {
    auto* layout = ui->review->layout();
    for (int i = 0; i < layout->count(); ++i) {
      QWidget* row = layout->itemAt(i)->widget();
      if (row->findChild<QLabel*>("wizardReviewKey")->text() == caption) {
        return row->findChild<QToolButton*>("wizardChangeButton");
      }
    }
    return nullptr;
  }
  // from the type page to the review, by the choices that go on by themselves
  void toGame(Dialog::Types type = Dialog::Global)
  {
    auto* page = dlg->getPage<cid::TypePage>();
    if (type == Dialog::Global) {
      ui->createGlobal->click();
    } else if (type == Dialog::Portable) {
      ui->createPortable->click();
    } else {
      ui->createIsolated->click();
    }
    Q_UNUSED(page);
  }
  void toReview(const QString& game, Dialog::Types type = Dialog::Global,
                const QString& name = {})
  {
    toGame(type);
    gameButton(game)->click();
    if (!name.isEmpty()) {
      this->type(ui->instanceName, name);
    }
    for (int i = 0; i < 10 && !on<cid::ConfirmationPage>(); ++i) {
      dlg->next(false);
    }
  }
};

// ---- the first steps

void intro()
{
  resetDisk();
  Game game("Alpha Game");
  {
    Wizard w({&game}, false);
    CHECK(w.on<cid::IntroPage>());
    CHECK(w.ui->introInstances->text() == "None yet: this will be the first one.");
    CHECK(!w.dlg->canBack() && w.nextEnabled());
    // the first instance is always opened
    CHECK(w.ui->launch->isChecked() && !w.ui->launch->isEnabled());
    const int steps = w.ui->progress->maximum();
    CHECK(w.ui->title->text() == QString("Step 1 of %1").arg(steps));
    CHECK(w.ui->progress->value() == 1);
    w.ui->hideIntro->setChecked(true);
    CHECK(GlobalSettings::hideCreateInstanceIntro());
    w.ui->next->click();
    CHECK(w.on<cid::TypePage>());
    CHECK(w.ui->title->text() == QString("Step 2 of %1").arg(steps));
    w.ui->back->click();
    CHECK(w.on<cid::IntroPage>());
    w.ui->hideIntro->setChecked(false);
    CHECK(!GlobalSettings::hideCreateInstanceIntro());
  }
  instance("One", "Alpha Game");
  instance("Two", "Beta Game");
  instance("Three", "Beta Game", true);
  {
    Wizard w({&game}, false);
    CHECK(w.ui->introInstances->text() ==
          QString::fromUtf8("2 global, 1 portable \u00B7 Beta Game (2), Alpha Game (1)"));
    CHECK(w.ui->launch->isEnabled());
  }
  {
    // hidden: the wizard starts at the type, which then has no step before it
    Wizard w({&game}, true);
    CHECK(w.on<cid::TypePage>() && !w.dlg->canBack());
    CHECK(w.ui->title->text().startsWith("Step 1 of "));
  }
}

void types()
{
  resetDisk();
  instance("One", "Alpha Game");
  instance("Two", "Alpha Game", true);
  instance("Three", "Alpha Game", true);
  Game game("Alpha Game");
  Wizard w({&game});
  // a kind has to be chosen
  CHECK(!w.nextEnabled() && !w.dlg->canNext());
  w.dlg->next();
  CHECK(w.on<cid::TypePage>());
  CHECK(w.ui->createGlobal->description().contains(
      native(globalRoot()) + QString::fromUtf8(" \u00B7 1 instance")));
  CHECK(w.ui->createPortable->description().contains(
      QString::fromUtf8(" \u00B7 2 instances")));
  CHECK(w.ui->createIsolated->description().contains(
      native(InstanceManager::singleton().isolatedInstancesRootPath())));

  w.ui->createPortable->click();
  CHECK(w.on<cid::GamePage>());
  CHECK(w.dlg->rawCreationInfo().type == Dialog::Portable);
  CHECK(w.ui->createPortable->isChecked() && !w.ui->createGlobal->isChecked());
  w.dlg->back();
  w.ui->createIsolated->click();
  CHECK(w.dlg->rawCreationInfo().type == Dialog::Isolated);
  CHECK(w.ui->createIsolated->isChecked() && !w.ui->createPortable->isChecked());
  w.dlg->back();
  w.ui->createGlobal->click();
  CHECK(w.dlg->rawCreationInfo().type == Dialog::Global);
  CHECK(w.ui->createGlobal->isChecked() && !w.ui->createIsolated->isChecked());
  // out of range pages are ignored
  const int page = w.page();
  w.dlg->selectPage(99);
  CHECK(w.page() == page);
  w.ui->cancel->click();
  CHECK(w.dlg->result() == QDialog::Rejected && !w.dlg->isVisible());
}

// ---- the game

void games()
{
  resetDisk();
  instance("One", "Alpha Game");
  instance("Two", "Gamma & Co");
  instance("Three", "Gamma & Co");
  Game alpha("Alpha Game"), beta("Beta Game", false), gamma("Gamma & Co");
  Game nameless("Nameless");
  nameless.m_display.clear();
  Wizard w({&gamma, &beta, &alpha});
  w.toGame();
  CHECK(w.shownGames() == (QStringList{"Alpha Game", "Gamma && Co"}));
  CHECK(!w.nextEnabled());
  CHECK(w.gameButton("Alpha Game")->description() ==
        native(alpha.m_dir) + QString::fromUtf8(" \u00B7 1 instance already"));
  CHECK(w.gameButton("Gamma && Co")->description().endsWith("2 instances already"));
  CHECK(w.gameButton("Gamma && Co")->toolTip() == QDir::toNativeSeparators(gamma.m_dir));
  // Inspect what reaches the style. A correct description() alone does not
  // catch mnemonic processing or an elide mode passed as a drawing flag.
  {
    struct GameRowStyle : QProxyStyle
    {
      mutable QString detail;
      mutable int detailFlags = 0;
      void drawItemText(QPainter* painter, const QRect& rect, int flags,
                        const QPalette& palette, bool enabled, const QString& text,
                        QPalette::ColorRole role) const override
      {
        if (role == QPalette::NoRole && !text.isEmpty()) {
          detail = text;
          detailFlags = flags;
        }
        QProxyStyle::drawItemText(painter, rect, flags, palette, enabled, text, role);
      }
    } style;
    const QString folder = QStringLiteral("D:\\R&D\\Tools&&Games\\Example");
    WizardChoiceButton row("Gamma && Co", folder, nullptr);
    row.setObjectName("gameChoice");
    row.setStyle(&style);
    row.setFixedSize(480, 100);
    row.grab();
    CHECK(style.detail == folder);
    CHECK((style.detailFlags & (Qt::TextShowMnemonic | Qt::TextHideMnemonic)) == 0);
    const QString longFolder = QStringLiteral("D:\\R&D\\") + QString(240, 'W') +
                               QStringLiteral("\\Example");
    row.setDescription(longFolder);
    style.detail.clear();
    row.grab();
    CHECK(row.description() == longFolder && row.text() == "Gamma && Co");
    CHECK(style.detail.size() < longFolder.size() && style.detail.startsWith("D:\\R&D\\") &&
          style.detail.endsWith("\\Example"));
  }

  w.ui->showAllGames->setChecked(true);
  CHECK(w.shownGames() == (QStringList{"Alpha Game", "Beta Game", "Gamma && Co"}));
  CHECK(w.gameButton("Beta Game")->description() == "Not installed");
  // the search, by name
  w.ui->gamesFilter->setText("  gAm ");
  CHECK(w.shownGames() == (QStringList{"Alpha Game", "Beta Game", "Gamma && Co"}));
  w.ui->gamesFilter->setText("alp");
  CHECK(w.shownGames() == QStringList{"Alpha Game"});
  w.ui->gamesFilter->clear();

  // Ctrl+F goes to the search
  w.ui->next->setFocus();
  for (auto* shortcut : w.dlg->findChildren<QShortcut*>()) {
    if (shortcut->key() == QKeySequence(QKeySequence::Find)) {
      emit shortcut->activated();
    }
  }
  CHECK(w.dlg->focusWidget() == w.ui->gamesFilter);

  // choosing goes on
  w.gameButton("Alpha Game")->click();
  CHECK(w.on<cid::NamePage>());
  auto ci = w.dlg->rawCreationInfo();
  CHECK(ci.game == &alpha && ci.gameLocation == native(alpha.m_dir));
  // and stays chosen when coming back, whatever the search says
  w.dlg->back();
  CHECK(w.on<cid::GamePage>() && w.checkedGame() == "Alpha Game");
  CHECK(w.nextEnabled());
  w.ui->gamesFilter->setText("gamma");
  CHECK(w.shownGames() == (QStringList{"Alpha Game", "Gamma && Co"}));
  CHECK(w.checkedGame() == "Alpha Game");
}

void gameFolders()
{
  resetDisk();
  Game alpha("Alpha Game"), beta("Beta Game", false);
  Wizard w({&alpha, &beta});
  Answers answers;
  w.toGame();
  w.ui->showAllGames->setChecked(true);

  // a game that isn't installed: its folder is asked for
  w.gameButton("Beta Game")->click();
  CHECK(answers.asked.size() == 1 && answers.asked[0].contains("Beta Game"));
  CHECK(w.on<cid::GamePage>() && !w.nextEnabled() && w.checkedGame().isEmpty());
  // the right folder
  answers.folders = {beta.m_dir};
  w.gameButton("Beta Game")->click();
  CHECK(w.on<cid::NamePage>());
  CHECK(w.dlg->rawCreationInfo().gameLocation == native(beta.m_dir));
  w.dlg->back();
  CHECK(w.checkedGame() == "Beta Game");

  // browsing: cancelled keeps the choice
  w.ui->browseGameFolderButton->click();
  CHECK(w.checkedGame() == "Beta Game" && w.on<cid::GamePage>());
  // a folder no game knows: said, with the games that are supported
  const QString nothing = g_games + "/nothing here";
  QDir().mkpath(nothing);
  answers.folders = {nothing};
  answers.titles.clear();
  answers.texts.clear();
  w.ui->browseGameFolderButton->click();
  CHECK(answers.titles == QStringList{"Unrecognized game"});
  CHECK(answers.texts.value(0).contains("Alpha Game") &&
        answers.texts.value(0).contains("nothing here"));
  CHECK(w.checkedGame() == "Beta Game" && w.on<cid::GamePage>());
  // a folder a game knows selects it
  const QString copy = g_games + "/alpha copy";
  kit::write(copy + "/alphagame.exe");
  answers.folders = {copy};
  w.ui->browseGameFolderButton->click();
  CHECK(w.on<cid::NamePage>());
  CHECK(w.dlg->rawCreationInfo().game == &alpha);
  CHECK(w.dlg->rawCreationInfo().gameLocation == native(copy));
}

void wrongFolders()
{
  resetDisk();
  Game alpha("Alpha Game"), beta("Beta Game", false), gamma("Gamma Game", false);
  Wizard w({&alpha, &beta, &gamma});
  Answers answers;
  w.toGame();
  w.ui->showAllGames->setChecked(true);

  // nothing knows the folder: told, and no way on
  const QString nothing = g_games + "/nothing here";
  QDir().mkpath(nothing);
  answers.folders = {nothing};
  w.gameButton("Beta Game")->click();
  CHECK(answers.titles == QStringList{"Unrecognized game"});
  CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty());

  // another game is there: manage that one, or not
  answers.titles.clear();
  answers.folders = {alpha.m_dir};
  answers.buttons = {"Cancel"};
  w.gameButton("Beta Game")->click();
  CHECK(answers.titles == QStringList{"Incorrect game"});
  CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty());
  answers.folders = {alpha.m_dir};
  answers.buttons = {"Manage Alpha Game instead"};
  w.gameButton("Beta Game")->click();
  CHECK(w.on<cid::NamePage>() && w.dlg->rawCreationInfo().game == &alpha);

  // a Microsoft Store folder is asked about first
  w.dlg->back();
  const QString store = g_games + "/WindowsApps/Gamma";
  kit::write(store + "/gammagame.exe");
  answers.titles.clear();
  answers.folders = {store};
  answers.buttons = {"Cancel"};
  w.gameButton("Gamma Game")->click();
  CHECK(answers.titles == QStringList{"Microsoft Store game"});
  CHECK(w.on<cid::GamePage>() && w.checkedGame() == "Alpha Game");
  // browsing to it too
  answers.folders = {store};
  answers.buttons = {"Cancel"};
  w.ui->browseGameFolderButton->click();
  CHECK(answers.titles.size() == 2 && w.checkedGame() == "Alpha Game");
  answers.folders = {store};
  answers.buttons = {"Use this folder", "Use this folder"};
  w.gameButton("Gamma Game")->click();
  CHECK(w.on<cid::NamePage>() && w.dlg->rawCreationInfo().game == &gamma);
  CHECK(w.dlg->rawCreationInfo().gameLocation == native(store));

  // a folder given by the caller, refused: the earlier choice stays
  w.dlg->back();
  answers.buttons = {"Cancel"};
  auto* page      = w.dlg->getPage<cid::GamePage>();
  page->select(&alpha, store);
  CHECK(w.checkedGame() == "Gamma Game" && w.on<cid::GamePage>());
}

void lockedGame()
{
  resetDisk();
  Game alpha("Alpha Game"), beta("Beta Game", false);
  Wizard w({&alpha, &beta});
  Answers answers;
  // an instance that keeps its game, whose folder is gone
  auto* page = w.dlg->getPage<cid::GamePage>();
  page->lockToGame(&beta, "This instance manages Beta Game.", beta.m_dir);
  w.toGame();
  CHECK(w.shownGames() == QStringList{"Beta Game"});
  CHECK(!w.ui->gamesFilter->isVisible() && !w.ui->showAllGames->isVisible());
  CHECK(w.ui->gameSelectionHint->text() == "This instance manages Beta Game.");
  CHECK(w.checkedGame().isEmpty() && !w.nextEnabled());
  // another game's folder is refused: the instance can't change its game
  answers.folders = {alpha.m_dir};
  answers.buttons = {"OK"};
  w.gameButton("Beta Game")->click();
  CHECK(answers.titles == QStringList{"Another game"});
  CHECK(answers.texts.value(0).contains("this instance manages Beta Game"));
  CHECK(w.on<cid::GamePage>() && w.checkedGame().isEmpty() && !w.nextEnabled());

  // the game still found where it was said to be gone isn't taken
  Game moved("Beta Game");
  Wizard gone({&alpha, &moved});
  gone.dlg->getPage<cid::GamePage>()->lockToGame(&moved, "note", moved.m_dir);
  gone.toGame();
  CHECK(gone.checkedGame().isEmpty() && !gone.nextEnabled());
  // found somewhere else: chosen already
  Wizard found({&alpha, &moved});
  found.dlg->getPage<cid::GamePage>()->lockToGame(&moved, "note",
                                                  g_games + "/old place");
  found.toGame();
  CHECK(found.checkedGame() == "Beta Game" && found.nextEnabled());
}

void editions()
{
  resetDisk();
  Game alpha("Alpha Game"), beta("Beta Game");
  beta.m_variants  = {"Steam", "GOG"};
  alpha.m_variants = {"Only one"};
  Wizard w({&alpha, &beta});
  w.toGame();
  const int stepsBefore = w.ui->progress->maximum();
  w.gameButton("Alpha Game")->click();
  // a single edition is no step
  CHECK(w.on<cid::NamePage>() && w.dlg->rawCreationInfo().gameVariant.isEmpty());
  w.dlg->back();
  w.gameButton("Beta Game")->click();
  CHECK(w.on<cid::VariantsPage>() && !w.nextEnabled());
  CHECK(w.ui->progress->maximum() == stepsBefore + 1);
  QStringList editions;
  QAbstractButton* gog = nullptr;
  for (auto* b : w.ui->editions->buttons()) {
    editions << b->text();
    if (b->text() == "GOG") {
      gog = b;
    }
  }
  editions.sort();
  CHECK(editions == (QStringList{"GOG", "Steam"}));
  CHECK(gog != nullptr);
  gog->click();
  CHECK(w.on<cid::NamePage>() && w.dlg->rawCreationInfo().gameVariant == "GOG");
  w.dlg->back();
  CHECK(w.on<cid::VariantsPage>() && gog->isChecked() && w.nextEnabled());
  w.dlg->getPage<cid::VariantsPage>()->select({});
  CHECK(w.on<cid::VariantsPage>() && !gog->isChecked() && !w.nextEnabled());
}

// ---- the name

void names()
{
  resetDisk();
  instance("Alpha Game", "Alpha Game", false, {}, "Playthroughs");
  instance("Other", "Beta Game", false, {}, "Tests");
  instance("Second", "Alpha Game", true);
  Game alpha("Alpha Game"), beta("Beta Game");
  Wizard w({&alpha, &beta});
  w.toGame();
  w.gameButton("Alpha Game")->click();
  CHECK(w.on<cid::NamePage>());
  // a name of its own
  const QString suggested = w.ui->instanceName->text();
  CHECK(suggested != "Alpha Game" && suggested.startsWith("Alpha Game"));
  CHECK(w.nextEnabled());
  CHECK(w.ui->instanceNameLabel->text().contains("global") &&
        w.ui->instanceNameLabel->text().contains("Alpha Game"));
  CHECK(w.ui->instanceNamePath->text() ==
        "Storage folder: " + native(globalRoot() + "/" + suggested));
  QStringList groups;
  for (int i = 0; i < w.ui->instanceGroup->count(); ++i) {
    groups << w.ui->instanceGroup->itemText(i);
  }
  CHECK(groups == (QStringList{"Playthroughs", "Tests"}));
  CHECK(w.ui->instanceGroup->currentText().isEmpty());
  CHECK(w.ui->instanceSiblings->text().contains("Alpha Game (Playthroughs)") &&
        w.ui->instanceSiblings->text().contains("Second") &&
        !w.ui->instanceSiblings->text().contains("Other"));

  // one that exists, one Windows can't have, a device, nothing
  w.type(w.ui->instanceName, "Alpha Game");
  CHECK(!w.nextEnabled() && !w.ui->instanceNameExists->isHidden() &&
        w.ui->instanceNameInvalid->isHidden());
  CHECK(w.ui->instanceNameExists->text() ==
        "There is already an instance with this name.");
  CHECK(w.dlg->rawCreationInfo().instanceName.isEmpty());
  for (const char* bad : {"a/b", "what?", "con", "Com1.backup", "NUL"}) {
    w.type(w.ui->instanceName, bad);
    CHECK(!w.nextEnabled());
    CHECK(!w.ui->instanceNameInvalid->isHidden() &&
          w.ui->instanceNameExists->isHidden());
  }
  w.type(w.ui->instanceName, "   ");
  CHECK(!w.nextEnabled() && w.ui->instanceNameInvalid->isHidden() &&
        w.ui->instanceNameExists->isHidden());
  CHECK(w.ui->instanceNamePath->text().endsWith("instance name"));
  w.type(w.ui->instanceName, "  Mine  ");
  CHECK(w.nextEnabled() && w.dlg->rawCreationInfo().instanceName == "Mine");

  // a typed name survives another game
  w.dlg->back();
  w.gameButton("Beta Game")->click();
  CHECK(w.ui->instanceName->text() == "  Mine  ");
  // emptied, a new one is suggested
  w.type(w.ui->instanceName, "");
  w.dlg->back();
  w.dlg->next();
  CHECK(w.ui->instanceName->text().startsWith("Beta Game"));
  // portable ones are looked for among the portable ones
  w.dlg->back();
  w.dlg->back();
  w.ui->createPortable->click();
  w.dlg->next();
  w.type(w.ui->instanceName, "Second");
  CHECK(!w.nextEnabled());
  w.type(w.ui->instanceName, "Alpha Game");
  CHECK(w.nextEnabled());
  CHECK(w.dlg->rawCreationInfo().dataPath ==
        native(InstanceManager::singleton().portableInstancePath("Alpha Game")));
  // an isolated copy has no group, notes or shortcut
  w.dlg->back();
  w.dlg->back();
  w.ui->createIsolated->click();
  CHECK(!w.ui->showAllGames->isVisible());
}

// ---- the profile's settings

void profiles()
{
  resetDisk();
  Game alpha("Alpha Game"), beta("Beta Game");
  beta.m_inis.clear();
  const QByteArray oneDrive = qgetenv("OneDrive");
  qputenv("OneDrive", native(g_root + "/documents/Alpha Game").toLocal8Bit());
  {
    Wizard w({&alpha, &beta});
    w.toGame();
    w.gameButton("Alpha Game")->click();
    w.dlg->next();
    CHECK(w.on<cid::ProfilePage>());
    CHECK(w.ui->profileInisCheckbox->isVisible() &&
          w.ui->profileSavesCheckbox->isVisible());
    // plugins not initialized: the invalidation is offered
    CHECK(w.ui->archiveInvalidationCheckbox->isVisible());
    CHECK(w.ui->gameInisPath->text().contains("game.ini, prefs.ini") &&
          w.ui->gameInisPath->text().contains(native(alpha.m_documents)));
    CHECK(w.ui->gameSavesPath->text() == native(alpha.m_documents + "/Saves"));
    CHECK(w.ui->oneDriveWarning->isVisible());
    // the warning's link turns on the switches that keep the files away
    w.ui->profileInisCheckbox->setChecked(false);
    w.ui->profileSavesCheckbox->setChecked(false);
    emit w.ui->oneDriveWarning->linkActivated("on");
    auto s = w.dlg->rawCreationInfo().profileSettings;
    CHECK(s.localInis && s.localSaves);
    w.ui->profileSavesCheckbox->setChecked(false);
    w.ui->archiveInvalidationCheckbox->setChecked(true);
    s = w.dlg->rawCreationInfo().profileSettings;
    CHECK(s.localInis && !s.localSaves && s.archiveInvalidation);

    // a game without ini files or invalidation: those are off whatever the switches say
    w.dlg->back();
    w.dlg->back();
    w.plugins.features.known = true;
    w.plugins.features.invalidation = {&alpha};
    w.gameButton("Beta Game")->click();
    w.dlg->next();
    CHECK(!w.ui->profileInisCheckbox->isVisible() &&
          !w.ui->archiveInvalidationCheckbox->isVisible());
    CHECK(!w.ui->oneDriveWarning->isVisible());
    s = w.dlg->rawCreationInfo().profileSettings;
    CHECK(!s.localInis && !s.archiveInvalidation);
  }
  qputenv("OneDrive", oneDrive);

  // a game in Program Files is warned about
  const QByteArray programFiles = qgetenv("ProgramFiles");
  qputenv("ProgramFiles", native(g_games).toLocal8Bit());
  {
    Wizard w({&alpha});
    w.toGame();
    CHECK(w.gameButton("Alpha Game")->description().contains("In Program Files"));
    CHECK(!w.ui->gameProtectedWarning->isVisible());
    w.gameButton("Alpha Game")->click();
    w.dlg->back();
    CHECK(w.ui->gameProtectedWarning->isVisible() &&
          w.ui->gameProtectedWarning->text().startsWith("Alpha Game is in Program Files"));
    for (int i = 0; i < 8 && !w.on<cid::ConfirmationPage>(); ++i) {
      w.dlg->next(false);
    }
    CHECK(w.reviewValue("Game folder").endsWith("In Program Files"));
  }
  qputenv("ProgramFiles", programFiles);
}

// ---- the folders

void paths()
{
  resetDisk();
  const QString shared = g_root + "/shared downloads";
  instance("Old", "Alpha Game", false, shared);
  instance("Elsewhere", "Beta Game", false, g_root + "/beta downloads");
  Game alpha("Alpha Game"), beta("Beta Game");
  Wizard w({&alpha, &beta});
  Answers answers;
  w.toGame();
  w.gameButton("Alpha Game")->click();
  w.type(w.ui->instanceName, "New one");
  w.dlg->next();
  w.dlg->next();
  CHECK(w.on<cid::PathsPage>());
  const QString base = native(globalRoot() + "/New one");
  CHECK(w.ui->location->text() == base && w.nextEnabled());
  CHECK(w.ui->folderPreview->text() ==
        "downloads, mods, profiles, overwrite in " + base);
  CHECK(w.ui->diskSpace->text().contains(" free on ") && w.ui->diskBar->isVisible());
  CHECK(w.ui->pathsLabel->text().contains("Alpha Game"));
  // the downloads of an instance of the same game can be shared
  CHECK(w.ui->sharedDownloads->count() == 2 &&
        w.ui->sharedDownloads->itemText(1) == "Shared with Old");
  w.ui->sharedDownloads->setCurrentIndex(1);
  CHECK(w.ui->folderPreview->text() == "mods, profiles, overwrite in " + base +
                                           "\nDownloads from " + native(shared));
  CHECK(w.dlg->rawCreationInfo().paths.downloads == native(shared));

  // Choosing each folder separately starts with the shared download
  // location. A custom edit survives a round trip through simple mode.
  w.ui->advancedPathOptions->click();
  CHECK(w.dlg->rawCreationInfo().paths.downloads == native(shared));
  w.type(w.ui->downloads, native(g_root + "/custom"));
  w.ui->advancedPathOptions->click();
  CHECK(w.ui->sharedDownloads->currentIndex() == 0);
  w.ui->advancedPathOptions->click();
  CHECK(w.ui->downloads->text() == native(g_root + "/custom"));
  w.type(w.ui->downloads, native(shared));
  w.ui->advancedPathOptions->click();
  CHECK(w.ui->sharedDownloads->currentIndex() == 1);
  w.ui->sharedDownloads->setCurrentIndex(0);
  w.ui->advancedPathOptions->click();
  CHECK(w.ui->downloads->text().contains("%BASE_DIR%"));
  w.ui->advancedPathOptions->click();

  // relative, a device, empty: no way on
  for (const char* bad : {"relative\\folder", "C:\\somewhere\\con", "C:\\a\\b?"}) {
    w.type(w.ui->location, bad);
    CHECK(!w.nextEnabled() && !w.ui->locationInvalid->isHidden());
  }
  for (const char* bad : {"1:/somewhere", "C:/bad?/mods", "Z:/aux.ini/mods"}) {
    w.type(w.ui->location, bad);
    CHECK(!w.nextEnabled() && !w.ui->locationInvalid->isHidden());
  }
  kit::write(g_root + "/not a folder");
  w.type(w.ui->location, native(g_root + "/not a folder"));
  CHECK(!w.nextEnabled() && !w.ui->locationInvalid->isHidden());
  w.type(w.ui->location, "  ");
  CHECK(!w.nextEnabled() && w.ui->locationInvalid->isHidden() &&
        w.ui->locationExists->isHidden());
  CHECK(w.ui->diskSpace->text().isEmpty() && !w.ui->diskBar->isVisible());
  // an existing folder is only a warning
  QDir().mkpath(g_root + "/already");
  w.type(w.ui->location, g_root + "/already");
  CHECK(w.nextEnabled() && !w.ui->locationExists->isHidden() &&
        w.ui->locationExists->text() == "Warning: This folder already exists.");
  w.type(w.ui->location, g_root + "/not yet");
  CHECK(w.nextEnabled() && w.ui->locationExists->isHidden());

  // browsing
  answers.folders = {};
  w.ui->browseLocation->click();
  CHECK(w.ui->location->text() == g_root + "/not yet");
  answers.folders = {g_root + "/already"};
  w.ui->browseLocation->click();
  CHECK(w.ui->location->text() == native(g_root + "/already") &&
        !w.ui->locationExists->isHidden());

  // advanced: the location is the base, and each folder is checked
  w.ui->advancedPathOptions->click();
  CHECK(w.ui->pathPages->currentIndex() == 1);
  CHECK(w.ui->base->text() == native(g_root + "/already"));
  CHECK(w.nextEnabled());
  // the existing base keeps its warning though the other folders are new
  CHECK(!w.ui->advancedDirExists->isHidden() &&
        w.ui->advancedDirExists->text().contains(native(g_root + "/already")));
  CHECK(w.ui->mods->text().contains("%BASE_DIR%"));
  w.type(w.ui->base, "  " + native(g_root + "/already") + "  ");
  CHECK(w.nextEnabled());
  w.type(w.ui->mods, "relative");
  CHECK(!w.nextEnabled() && !w.ui->advancedDirInvalid->isHidden());
  w.type(w.ui->mods, "  " + native(g_root + "/elsewhere/mods") + " ");
  CHECK(w.nextEnabled() && w.ui->advancedDirInvalid->isHidden());
  auto p = w.dlg->rawCreationInfo().paths;
  CHECK(p.mods == native(g_root + "/elsewhere/mods") &&
        p.base == native(g_root + "/already"));
  // the variable in small letters is the variable too, not a folder of that name
  w.type(w.ui->mods, "%base_dir%\\mine");
  CHECK(w.nextEnabled() && w.ui->advancedDirInvalid->isHidden());
  CHECK(w.dlg->creationInfo().paths.mods == "%base_dir%\\mine");
  w.type(w.ui->base, g_root + "/other base");
  w.ui->advancedPathOptions->click();
  CHECK(w.ui->pathPages->currentIndex() == 0 &&
        w.ui->location->text() == g_root + "/other base");

  // a new name gives new paths, the same one keeps the edits
  w.dlg->back();
  w.dlg->next();
  CHECK(w.ui->location->text() == g_root + "/other base");
  w.dlg->back();
  w.dlg->back();
  w.type(w.ui->instanceName, "Renamed");
  w.dlg->next();
  w.dlg->next();
  CHECK(w.ui->location->text() == native(globalRoot() + "/Renamed"));
}

void nexusStep()
{
  resetDisk();
  Game alpha("Alpha Game");
  NexusConnectionUI::made = 0;
  {
    Wizard w({&alpha});
    CHECK(NexusConnectionUI::made == 1);
    w.toGame();
    w.gameButton("Alpha Game")->click();
    for (int i = 0; i < 3; ++i) {
      w.dlg->next();
    }
    CHECK(w.on<cid::NexusPage>() && w.nextEnabled());
    CHECK(!w.ui->nexusLog->parentWidget()->isVisible());
    w.ui->nexusLog->addItem("connecting");
    CHECK(w.ui->nexusLog->parentWidget()->isVisible());
  }
  // already signed in: no such step
  CHECK(GlobalSettings::setNexusApiKey("not a real key"));
  {
    Wizard w({&alpha});
    w.toReview("Alpha Game");
    CHECK(w.on<cid::ConfirmationPage>());
    w.dlg->back();
    CHECK(w.on<cid::PathsPage>());
  }
  GlobalSettings::clearNexusApiKey();
}

// ---- the review and the creation

void review()
{
  resetDisk();
  instance("Old", "Alpha Game", false, g_root + "/shared downloads", "Group A");
  Game alpha("Alpha Game");
  alpha.m_variants = {"Steam", "GOG"};
  Wizard w({&alpha});
  w.toGame();
  w.gameButton("Alpha Game")->click();
  w.ui->editions->buttons().first()->click();
  const QString edition = w.dlg->rawCreationInfo().gameVariant;
  w.type(w.ui->instanceName, "Reviewed");
  w.ui->instanceGroup->setEditText("Group B");
  w.ui->instanceNotes->setText("  some notes ");
  w.ui->desktopShortcut->setChecked(true);
  w.dlg->next();
  w.ui->profileInisCheckbox->setChecked(true);
  w.ui->profileSavesCheckbox->setChecked(false);
  w.ui->archiveInvalidationCheckbox->setChecked(false);
  w.dlg->next();
  w.ui->sharedDownloads->setCurrentIndex(1);
  w.dlg->next();
  w.dlg->next();
  CHECK(w.on<cid::ConfirmationPage>());
  CHECK(w.reviewValue("Game") == "Alpha Game (" + edition + ")");
  CHECK(w.reviewValue("Game folder") == native(alpha.m_dir));
  CHECK(w.reviewValue("Storage") == "Global");
  CHECK(w.reviewValue("Name") == "Reviewed");
  CHECK(w.reviewValue("Group") == "Group B");
  CHECK(w.reviewValue("Notes") == "some notes");
  CHECK(w.reviewValue("Instance folder") == native(globalRoot() + "/Reviewed"));
  CHECK(w.reviewValue("Base directory") == "<none>");
  CHECK(w.reviewValue("Downloads").startsWith("Shared with Old"));
  CHECK(w.reviewValue("Shortcut") == "On the desktop");
  CHECK(w.reviewValue("Disk").contains("free on"));
  CHECK(w.reviewValue("Profiles") ==
        QString::fromUtf8("Local INIs: yes \u00B7 Local Saves: no \u00B7 "
                          "Automatic Archive Invalidation: no"));
  CHECK(w.ui->next->text() == "Create instance");
  CHECK(w.ui->launch->text() == "Launch the new instance");
  // nothing is written before that
  CHECK(!QDir(globalRoot() + "/Reviewed").exists());
  // Alt+Right and Ctrl+Return: only the second creates
  for (auto* shortcut : w.dlg->findChildren<QShortcut*>()) {
    if (shortcut->key() == QKeySequence(Qt::ALT | Qt::Key_Right)) {
      emit shortcut->activated();
    }
  }
  CHECK(!QDir(globalRoot() + "/Reviewed").exists() && w.dlg->isVisible());

  // each row goes back to its step
  QToolButton* name = w.change("Name");
  CHECK(name != nullptr);
  name->click();
  CHECK(w.on<cid::NamePage>());
  for (auto* shortcut : w.dlg->findChildren<QShortcut*>()) {
    if (shortcut->key() == QKeySequence(Qt::ALT | Qt::Key_Left)) {
      emit shortcut->activated();
    }
  }
  CHECK(w.on<cid::VariantsPage>());
  for (int i = 0; i < 4; ++i) {
    w.dlg->next(false);
  }
  w.ui->advancedPathOptions->click();
  w.dlg->next(false);
  w.dlg->next(false);
  CHECK(w.on<cid::ConfirmationPage>());
  CHECK(w.reviewValue("Base directory") == native(globalRoot() + "/Reviewed"));
  CHECK(w.reviewValue("Mods").contains("%BASE_DIR%"));
  CHECK(w.reviewValue("Overwrite").contains("%BASE_DIR%"));
}

QString iniValue(const QString& dir, const QString& key)
{
  QSettings ini(dir + "/ModOrganizer.ini", QSettings::IniFormat);
  const QVariant v = ini.value(key);
  return v.userType() == QMetaType::QByteArray ? QString::fromUtf8(v.toByteArray())
                                               : v.toString();
}

void creating()
{
  resetDisk();
  Game alpha("Alpha Game");
  alpha.m_variants = {"Steam", "GOG"};
  const auto& manager = InstanceManager::singleton();
  {
    // the first instance: made, chosen, and no restart
    Wizard w({&alpha});
    w.toGame();
    w.gameButton("Alpha Game")->click();
    for (auto* b : w.ui->editions->buttons()) {
      if (b->text() == "GOG") {
        b->click();
      }
    }
    w.type(w.ui->instanceName, "First");
    w.ui->instanceGroup->setEditText("Mine");
    w.ui->instanceNotes->setText("notes here");
    w.ui->desktopShortcut->setChecked(true);
    w.dlg->next();
    w.ui->profileInisCheckbox->setChecked(false);
    w.ui->profileSavesCheckbox->setChecked(true);
    w.dlg->next();
    w.dlg->next();
    w.dlg->next();
    CHECK(w.on<cid::ConfirmationPage>());
    w.ui->next->click();
    const QString dir = globalRoot() + "/First";
    CHECK(w.dlg->result() == QDialog::Accepted);
    for (const char* sub : {"downloads", "mods", "profiles", "overwrite"}) {
      CHECK(QDir(dir + "/" + sub).exists());
    }
    CHECK(iniValue(dir, "gameName") == "Alpha Game");
    CHECK(iniValue(dir, "gamePath") == native(alpha.m_dir));
    CHECK(iniValue(dir, "game_edition") == "GOG");
    CHECK(iniValue(dir, "Settings/profile_local_inis") == "false");
    CHECK(iniValue(dir, "Settings/profile_local_saves") == "true");
    // everything at its default place: no folder written
    CHECK(iniValue(dir, "Settings/mod_directory").isEmpty() &&
          iniValue(dir, "Settings/base_directory").isEmpty());
    const Instance made(dir, false);
    CHECK(GlobalSettings::instanceValue("InstanceGroups", made.instanceIdentifier()) ==
          "Mine");
    CHECK(GlobalSettings::instanceValue("InstanceNotes", made.instanceIdentifier()) ==
          "notes here");
    CHECK(QDir(g_root + "/shortcuts/desktop").entryList({"*.lnk"}).size() == 1);
    CHECK(manager.currentInstance() &&
          QDir(manager.currentInstance()->directory()) == QDir(dir));
    CHECK(g_exits == 0 && !w.dlg->switching());
    CHECK(w.ui->creationLog->toPlainText().contains("Done."));
  }
  {
    // a second one, with its own folders: MO2 restarts into it
    Wizard w({&alpha});
    w.toGame();
    w.gameButton("Alpha Game")->click();
    w.ui->editions->buttons().first()->click();
    w.type(w.ui->instanceName, "Second");
    w.dlg->next();
    w.dlg->next();
    w.ui->advancedPathOptions->click();
    w.type(w.ui->base, native(g_root + "/second base"));
    w.type(w.ui->downloads, native(g_root + "/second dl"));
    w.type(w.ui->mods, native(g_root + "/second mods"));
    w.type(w.ui->profiles, native(g_root + "/second profiles"));
    w.type(w.ui->overwrite, native(g_root + "/second overwrite"));
    w.dlg->next();
    w.dlg->next();
    CHECK(w.on<cid::ConfirmationPage>());
    g_canExit = false;
    w.ui->next->click();
    // MO2 can't close now: the instance is made, the current one stays
    CHECK(w.dlg->result() == QDialog::Accepted && g_exits == 1 && !w.dlg->switching());
    CHECK(manager.currentInstance()->directory().endsWith("First"));
    const QString dir = globalRoot() + "/Second";
    CHECK(QDir(g_root + "/second mods").exists() &&
          QDir(g_root + "/second overwrite").exists());
    CHECK(QDir::fromNativeSeparators(iniValue(dir, "Settings/base_directory")) ==
          g_root + "/second base");
    CHECK(QDir::fromNativeSeparators(iniValue(dir, "Settings/mod_directory")) ==
          g_root + "/second mods");
    CHECK(QDir::fromNativeSeparators(iniValue(dir, "Settings/download_directory")) ==
          g_root + "/second dl");
    CHECK(QDir::fromNativeSeparators(iniValue(dir, "Settings/profiles_directory")) ==
          g_root + "/second profiles");
    CHECK(QDir::fromNativeSeparators(iniValue(dir, "Settings/overwrite_directory")) ==
          g_root + "/second overwrite");
  }
  {
    // and one it can restart into, a portable one
    g_canExit = true;
    Wizard w({&alpha});
    w.toGame(Dialog::Portable);
    w.gameButton("Alpha Game")->click();
    w.ui->editions->buttons().first()->click();
    w.type(w.ui->instanceName, "Travels");
    for (int i = 0; i < 6 && !w.on<cid::ConfirmationPage>(); ++i) {
      w.dlg->next(false);
    }
    g_exits = 0;
    w.ui->next->click();
    CHECK(g_exits == 1 && w.dlg->switching());
    CHECK(manager.currentInstance()->directory().endsWith("Travels"));
    CHECK(QDir(manager.portableInstancePath("Travels") + "/mods").exists());
  }
  {
    // not to be opened: the current one stays and nothing closes
    Wizard w({&alpha});
    w.toGame();
    w.gameButton("Alpha Game")->click();
    w.ui->editions->buttons().first()->click();
    w.type(w.ui->instanceName, "Quiet");
    for (int i = 0; i < 6 && !w.on<cid::ConfirmationPage>(); ++i) {
      w.dlg->next(false);
    }
    w.ui->launch->setChecked(false);
    g_exits = 0;
    w.ui->next->click();
    CHECK(w.dlg->result() == QDialog::Accepted && g_exits == 0);
    CHECK(manager.currentInstance()->directory().endsWith("Travels"));
  }
}

void failing()
{
  resetDisk();
  instance("Old", "Alpha Game");
  Game alpha("Alpha Game");
  Wizard w({&alpha});
  w.toGame();
  w.gameButton("Alpha Game")->click();
  w.type(w.ui->instanceName, "Broken");
  w.dlg->next();
  w.dlg->next();
  // a file stands where the mods' folder would go
  kit::write(g_root + "/in the way");
  w.ui->advancedPathOptions->click();
  w.type(w.ui->mods, native(g_root + "/in the way/mods"));
  w.dlg->next();
  w.dlg->next();
  CHECK(w.on<cid::ConfirmationPage>());
  w.ui->next->click();
  // nothing is left of it, the window stays and says why
  CHECK(w.dlg->isVisible() && g_exits == 0);
  CHECK(!QDir(globalRoot() + "/Broken").exists());
  CHECK(w.ui->creationLog->isVisible());
  CHECK(w.ui->creationLog->toPlainText().contains("Creating instance...") &&
        !w.ui->creationLog->toPlainText().contains("Done."));
  CHECK(QDir(globalRoot() + "/Old").exists());
  // the log goes when the page is shown again
  w.dlg->back();
  w.dlg->next();
  CHECK(!w.ui->creationLog->isVisible() &&
        w.ui->creationLog->toPlainText().isEmpty());
}

void withoutTheWizard()
{
  resetDisk();
  Game alpha("Alpha Game");
  const auto ci = Dialog::globalCreationInfo("Direct", &alpha, native(alpha.m_dir), "",
                                             {true, false, true});
  CHECK(ci.type == Dialog::Global);
  CHECK(ci.dataPath == native(InstanceManager::singleton().instancePath("Direct")));
  CHECK(ci.paths.base == ci.dataPath && ci.paths.mods.contains("%BASE_DIR%"));
  QStringList log;
  CHECK(Dialog::createInstance(ci, [&](QString s) { log << s; }));
  CHECK(QDir(ci.dataPath + "/mods").exists());
  CHECK(iniValue(ci.dataPath, "gameName") == "Alpha Game");
  CHECK(iniValue(ci.dataPath, "game_edition").isEmpty());
  CHECK(iniValue(ci.dataPath, "Settings/profile_archive_invalidation") == "true");
  CHECK(!log.isEmpty() && log.last().startsWith("Writing "));

  // A second creation may find an instance saved since name validation.
  // Never merge the new settings into its existing INI.
  const auto original = kit::read(ci.iniPath);
  auto collision = ci;
  collision.gameVariant = "Other edition";
  log.clear();
  CHECK(!Dialog::createInstance(collision, [&](QString s) { log << s; }));
  CHECK(log.join('\n').contains("already exists"));
  CHECK(kit::read(ci.iniPath) == original);

  // an isolated copy takes the wizard
  auto isolated = ci;
  isolated.type = Dialog::Isolated;
  CHECK(!Dialog::createInstance(isolated, [](QString) {}));
  // a failure removes what was made, and says what happened
  kit::write(g_root + "/blocker");
  auto bad          = Dialog::globalCreationInfo("Blocked", &alpha,
                                                 native(alpha.m_dir), "", {});
  bad.paths.profiles = native(g_root + "/blocker/profiles");
  log.clear();
  CHECK(!Dialog::createInstance(bad, [&](QString s) { log << s; }));
  CHECK(!QDir(bad.dataPath).exists() && !log.isEmpty());
}

void singlePage()
{
  resetDisk();
  Game alpha("Alpha Game"), beta("Beta Game");
  Wizard w({&alpha, &beta});
  w.dlg->setSinglePage<cid::GamePage>("My instance");
  CHECK(w.dlg->isSinglePage() && w.on<cid::GamePage>());
  CHECK(w.ui->title->text() == "Set up My instance" &&
        w.dlg->windowTitle() == "Set up My instance");
  CHECK(!w.ui->back->isVisible() && !w.ui->progress->parentWidget()->isVisible());
  CHECK(w.ui->next->text() == "Finish" && !w.nextEnabled());
  // Next without finishing leaves it open
  w.gameButton("Alpha Game")->setChecked(false);
  w.gameButton("Beta Game")->click();
  CHECK(w.dlg->result() == QDialog::Accepted && !w.dlg->isVisible());
  CHECK(w.dlg->rawCreationInfo().game == &beta);
  CHECK(!QDir(globalRoot()).exists() || QDir(globalRoot()).isEmpty());
}

// ---- Elden Ring: the save choices, the isolated copy and the setup kept to it

struct EldenRing : Game
{
  EldenRing() : Game("Elden Ring") {}
};

// from the type to the review, as an isolated copy of Elden Ring
void isolatedReview(Wizard& w, const QString& name)
{
  w.toGame(Dialog::Isolated);
  w.gameButton("Elden Ring")->click();
  w.type(w.ui->instanceName, name);
  for (int i = 0; i < 8 && !w.on<cid::ConfirmationPage>(); ++i) {
    w.dlg->next(false);
  }
}

void saves()
{
  resetDisk();
  EldenRing ring;
  Game alpha("Alpha Game");
  Wizard w({&alpha, &ring});
  w.toGame(Dialog::Isolated);
  // a copy offers Elden Ring's games only, with no search
  CHECK(w.shownGames() == QStringList{"Elden Ring"});
  CHECK(!w.ui->gamesFilter->isVisible() && !w.ui->showAllGames->isVisible());
  CHECK(w.ui->gameSelectionHint->text().startsWith("Isolated MO2 copies"));
  w.dlg->back();
  w.toGame(Dialog::Global);
  // and the others offer all, with the page's own text again
  CHECK(w.shownGames() == (QStringList{"Alpha Game", "Elden Ring"}));
  CHECK(!w.ui->gameSelectionHint->text().startsWith("Isolated MO2 copies"));
  w.gameButton("Elden Ring")->click();
  w.dlg->next();
  CHECK(w.on<cid::ProfilePage>());
  auto* group = w.dlg->findChild<QWidget*>("eldenRingSaveIsolationGroup");
  auto* mode  = w.dlg->findChild<QComboBox*>("eldenRingSaveMode");
  CHECK(group && group->isVisible() && mode && mode->count() == 3);
  CHECK(!w.ui->profileSavesCheckbox->isVisible() &&
        !w.ui->oneDriveWarning->isVisible() &&
        !w.ui->archiveInvalidationCheckbox->isVisible());
  CHECK(w.ui->profileSettingsLabel->text().contains("Elden Ring"));
  auto s = w.dlg->rawCreationInfo().profileSettings;
  CHECK(s.eldenRingSaveMode == "profile" && s.localSaves && !s.localInis &&
        !s.archiveInvalidation);
  // saves shared by everything: no saves of the profile's own
  mode->setCurrentIndex(2);
  s = w.dlg->rawCreationInfo().profileSettings;
  CHECK(!s.localSaves && s.eldenRingSaveMode != "profile");
  mode->setCurrentIndex(1);
  s = w.dlg->rawCreationInfo().profileSettings;
  CHECK(s.localSaves && s.eldenRingSaveMode != "profile");
  const QString chosen = mode->currentText();
  for (int i = 0; i < 6 && !w.on<cid::ConfirmationPage>(); ++i) {
    w.dlg->next(false);
  }
  CHECK(w.reviewValue("Saves") == chosen);
  const QString name = w.dlg->rawCreationInfo().instanceName;
  w.ui->next->click();
  const QString dir = globalRoot() + "/" + name;
  CHECK(iniValue(dir, "gameName") == "Elden Ring");
  QSettings ini(dir + "/ModOrganizer.ini", QSettings::IniFormat);
  bool written = false;
  for (const QString& key : ini.allKeys()) {
    written |= ini.value(key).toString() == s.eldenRingSaveMode;
  }
  CHECK(written);
}

void isolatedCopy()
{
  resetDisk();
  instance("Old", "Alpha Game");
  EldenRing ring;
  // what the program's folder holds: program files, and the user's data
  const QString app = QCoreApplication::applicationDirPath();
  const QStringList kept = {"copytest/keep.dll", "copytest/inner/file.txt",
                            "copytest/inner/cache/kept.bin"};
  const QStringList left = {"copytest/mods/mod.txt",     "copytest/logs/a.txt",
                            "copytest/inner/profiles/p", "copytest/ModOrganizer.ini",
                            "copytest/trace.log",        "copytest/crash.dmp",
                            "copytest/downloads/d.zip",  "cache/top.bin",
                            ".git/config",               "unins000.exe"};
  for (const QString& f : kept + left) {
    kit::write(app + "/" + f);
  }
  const QString root = InstanceManager::singleton().isolatedInstancesRootPath();
  Answers answers;
  {
    Wizard w({&ring});
    isolatedReview(w, "Copy one");
    CHECK(w.on<cid::ConfirmationPage>());
    CHECK(w.ui->launch->text() == "Start the isolated copy after setup");
    CHECK(w.ui->label_17->text().startsWith("MO2 will copy"));
    CHECK(w.reviewValue("Storage") == "Isolated");
    CHECK(w.reviewValue("Group") == "<none>" && w.reviewValue("Shortcut") == "<none>");
    CHECK(w.reviewValue("Instance folder") == native(root + "/Copy one"));
    // MO2 can't close now: told how to start the copy
    g_canExit       = false;
    answers.buttons = {"OK"};
    w.ui->next->click();
    const QString copy = root + "/Copy one";
    CHECK(w.dlg->result() == QDialog::Accepted);
    CHECK(answers.titles == QStringList{"Isolated copy created"});
    CHECK(answers.texts.value(0).contains(native(copy + "/ModOrganizer.exe")));
    CHECK(g_exits == 1 && g_restart.isEmpty() && !w.dlg->switching());
    for (const QString& f : kept) {
      CHECK(QFile::exists(copy + "/" + f));
    }
    for (const char* f :
         {"copytest/mods", "copytest/logs", "copytest/inner/profiles",
          "copytest/ModOrganizer.ini", "copytest/trace.log", "copytest/crash.dmp",
          "copytest/downloads", "cache", ".git", "unins000.exe"}) {
      CHECK(!QFileInfo::exists(copy + "/" + f));
    }
    CHECK(QFile::exists(copy + "/portable.txt") &&
          QFile::exists(copy + "/eldenring-only.portable"));
    CHECK(iniValue(copy, "gameName") == "Elden Ring");
    // the copy has settings of its own: nothing in this MO2's
    CHECK(GlobalSettings::instanceValue("InstanceNotes",
                                        Instance(copy, true).instanceIdentifier())
              .isEmpty());
    CHECK(w.ui->creationLog->toPlainText().contains("MO2 application files copied."));
  }
  {
    // started at once: this MO2 closes into it
    Wizard w({&ring});
    isolatedReview(w, "Copy two");
    g_canExit = true;
    g_exits   = 0;
    w.ui->next->click();
    CHECK(g_exits == 1 && w.dlg->switching());
    CHECK(QDir::fromNativeSeparators(g_restart) ==
          root + "/Copy two/ModOrganizer.exe");
  }
  {
    // not started: told where it is
    Wizard w({&ring});
    isolatedReview(w, "Copy three");
    w.ui->launch->setChecked(false);
    g_exits = 0;
    answers.titles.clear();
    answers.texts.clear();
    answers.buttons = {"OK"};
    w.ui->next->click();
    CHECK(g_exits == 0 && answers.titles == QStringList{"Isolated copy created"});
    CHECK(answers.texts.value(0).contains(native(root + "/Copy three")));
  }
  {
    // a folder that is there is left alone
    Wizard w({&ring});
    isolatedReview(w, "Copy four");
    kit::write(root + "/Copy four/mine.txt", "mine");
    w.ui->next->click();
    CHECK(w.dlg->isVisible() &&
          w.ui->creationLog->toPlainText().contains("already exists"));
    CHECK(kit::read(root + "/Copy four/mine.txt") == "mine");
    CHECK(!QFile::exists(root + "/Copy four/portable.txt"));
  }
  {
    // a file that can't be read: no half copy stays
    Wizard w({&ring});
    isolatedReview(w, "Copy five");
    const QString held = native(app + "/copytest/keep.dll");
    HANDLE h = ::CreateFileW(held.toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                             OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    g_exits = 0;
    w.ui->next->click();
    ::CloseHandle(h);
    CHECK(w.dlg->isVisible() && g_exits == 0);
    CHECK(!QDir(root + "/Copy five").exists());
    const QString log = w.ui->creationLog->toPlainText();
    CHECK(log.contains("Could not copy") &&
          log.contains("The isolated copy could not be completed."));
  }
  for (const char* f : {"copytest", "cache", ".git", "unins000.exe"}) {
    const QString path = app + "/" + f;
    if (QFileInfo(path).isDir()) {
      QDir(path).removeRecursively();
    } else {
      QFile::remove(path);
    }
  }
}

void eldenRingOnly()
{
  resetDisk();
  kit::write(g_app + "/eldenring-only.portable", "x");
  EldenRing ring;
  Game alpha("Alpha Game");
  {
    Wizard w({&alpha, &ring});
    // one kind of instance, chosen already
    CHECK(w.ui->createPortable->isVisible() && !w.ui->createGlobal->isVisible() &&
          !w.ui->createIsolated->isVisible());
    CHECK(w.ui->createPortable->text() == "Use this isolated portable setup");
    CHECK(w.nextEnabled() && w.dlg->rawCreationInfo().type == Dialog::Portable);
    w.dlg->next();
    w.gameButton("Elden Ring")->click();
    CHECK(w.on<cid::NamePage>() && !w.ui->instanceName->isVisible());
    CHECK(w.nextEnabled() && w.dlg->rawCreationInfo().instanceName.isEmpty());
    CHECK(w.ui->instanceNamePath->text() == "Storage folder: " + native(g_app));
    w.dlg->next();
    w.dlg->next();
    CHECK(w.on<cid::PathsPage>());
    // its own folder is no cause for a warning
    CHECK(w.ui->location->text() == native(g_app) && w.nextEnabled() &&
          w.ui->locationExists->isHidden());
    CHECK(w.dlg->rawCreationInfo().dataPath == native(g_app));
  }
  QFile::remove(g_app + "/eldenring-only.portable");
}

#include "createinstance_more.inc"
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  // Qt's own file pickers: the system's can't be answered
  QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("createinstance_test");
  setCredentialPrefix(
      QString("mo2r-wizard-test-%1_").arg(::GetCurrentProcessId()));
  g_root  = kit::scratch("createinstance");
  g_app   = g_root + "/app";
  g_games = g_root + "/games";
  app.setProperty("dataPath", g_root);
  QDir().mkpath(g_app);
  kit::write(g_app + "/portable.txt", "x");
  InstanceManager::setApplicationDirectory(g_app);
  GlobalSettings::setApplicationDirectory(g_app);
  env::setShortcutFolders(
      [] {
        return g_root + "/shortcuts/desktop";
      },
      [] {
        return g_root + "/shortcuts/start";
      });
  // the guard of the whole test: instances only inside the temp folder
  if (!InstanceManager::singleton().globalInstancesRootPath().startsWith(g_root)) {
    std::printf("the instances' folder is not the test's\n");
    CHECK(false);
    return kit::finish("createinstance_test");
  }

  const std::pair<const char*, void (*)()> parts[] = {
      {"intro", intro},           {"types", types},
      {"games", games},           {"gameFolders", gameFolders},
      {"wrongFolders", wrongFolders}, {"lockedGame", lockedGame},
      {"editions", editions},     {"names", names},
      {"profiles", profiles},     {"paths", paths},
      {"nexus", nexusStep},       {"review", review},
      {"creating", creating},     {"failing", failing},
      {"direct", withoutTheWizard}, {"singlePage", singlePage},
      {"saves", saves},           {"isolated", isolatedCopy},
      {"eldenRingOnly", eldenRingOnly},
      {"steam", steamInstallations},    {"storeFolders", storeFolders},
      {"oddFolders", oddFolders},       {"iconsAndNames", iconsAndNames},
      {"pagesAsked", pagesAsked},       {"keys", keys},
      {"nexusPageGoes", nexusPageGoes}, {"copyTroubles", copyTroubles},
      {"writingTroubles", writingTroubles}};
  const QByteArray only = qgetenv("MO2R_CI_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  GlobalSettings::clearNexusApiKey();
  return kit::finish("createinstance_test");
}
