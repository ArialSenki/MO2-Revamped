// MO2 Revamped: tests for the Notifications window (problemsdialog.cpp) (not shipped): which
// diagnosis plugins it asks, the empty state and the example it gives for each game, the list
// and the details of each notification, Overwrite's own title and text, the guided fix, Copy
// text, links, Check again, Close and exec(). problemsdialog.cpp is part of this source (the
// browser is a stand-in) with stand-ins for the plugin container, the settings and the game.
// Offscreen platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests problemsdialog_test
#include "problemsdialog.h"

#include "eldenringsavesettings.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "testkit.h"
#include "testlog.h"

#include <iplugin.h>
#include <iplugindiagnose.h>
#include <iplugingame.h>
#include <utility.h>

#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>

#include <functional>
#include <set>

// ---- the stand-ins for the program

namespace
{
QStringList g_opened;
QStringList g_geometry;
}  // namespace

#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define SETTINGS_H

class Settings
{
public:
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};

class GeometrySaver
{
public:
  GeometrySaver(Settings&, QDialog* dialog)
  {
    g_geometry << "restore " + dialog->objectName();
  }
  ~GeometrySaver() { g_geometry << "save"; }
};

class PluginContainer
{
public:
  std::vector<MOBase::IPluginDiagnose*> diagnoses;
  std::set<const MOBase::IPluginDiagnose*> disabled;
  MOBase::IPluginGame* game = nullptr;

  template <class T>
  const std::vector<T*>& plugins() const
  {
    return diagnoses;
  }
  bool isEnabled(MOBase::IPluginDiagnose* d) const { return !disabled.contains(d); }
  MOBase::IPluginGame* managedGame() const { return game; }
};

namespace MOBase::testshell
{
void Open(const QUrl& url)
{
  g_opened << url.toString();
}
}  // namespace MOBase::testshell

#define shell testshell
#include "problemsdialog.cpp"
#undef shell

namespace
{
struct Problem
{
  unsigned int key;
  QString title;
  QString text;
  bool fix = false;
};

// what a diagnosis answers; the fix notes its key and does what the test set
class Checks : public MOBase::IPluginDiagnose
{
public:
  mutable std::vector<Problem> problems;
  mutable std::vector<unsigned int> fixed;
  std::function<void(unsigned int)> onFix;

  const Problem& find(unsigned int key) const
  {
    for (const auto& p : problems) {
      if (p.key == key) {
        return p;
      }
    }
    throw std::runtime_error("no such problem");
  }
  std::vector<unsigned int> activeProblems() const override
  {
    std::vector<unsigned int> keys;
    for (const auto& p : problems) {
      keys.push_back(p.key);
    }
    return keys;
  }
  QString shortDescription(unsigned int key) const override { return find(key).title; }
  QString fullDescription(unsigned int key) const override { return find(key).text; }
  bool hasGuidedFix(unsigned int key) const override { return find(key).fix; }
  void startGuidedFix(unsigned int key) const override
  {
    fixed.push_back(key);
    if (onFix) {
      onFix(key);
    }
  }
};

class Plugin : public MOBase::IPlugin, public Checks
{
public:
  QString m_name;
  QString m_shown;
  explicit Plugin(const QString& name, const QString& shown = {})
      : m_name(name), m_shown(shown.isEmpty() ? name : shown)
  {}
  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
  QString localizedName() const override { return m_shown; }
  QString author() const override { return {}; }
  QString description() const override { return {}; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
};

class Game : public MOBase::IPluginGame
{
public:
  QString m_short;
  QString m_name;

  QString gameName() const override { return m_name; }
  QString gameShortName() const override { return m_short; }

  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_name; }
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
  bool isInstalled() const override { return true; }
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
  int nexusGameID() const override { return 0; }
  bool looksValid(QDir const&) const override { return true; }
  QString gameVersion() const override { return {}; }
  QString getLauncherName() const override { return {}; }
};

// the window's parts
struct Parts
{
  QListWidget* list;
  QStackedWidget* stack;
  QFrame* card;
  QLabel* title;
  QLabel* caption;
  QLabel* context;
  QTextBrowser* text;
  QPushButton* fix;
  QPushButton* overwrite;
  QPushButton* copy = nullptr;
  QPushButton* close;
  QToolButton* again;
  QLabel* count;
  QLabel* checks;

  explicit Parts(ProblemsDialog& d)
  {
    list      = d.findChild<QListWidget*>("problemsWidget");
    stack     = d.findChild<QStackedWidget*>("notificationDetailsStack");
    card      = d.findChild<QFrame*>("notificationDetailsCard");
    title     = card->findChild<QLabel*>("instanceDetailName");
    caption   = card->findChild<QLabel*>("instanceDetailCaption");
    context   = card->findChild<QLabel*>("fluentSettingDescription");
    text      = d.findChild<QTextBrowser*>("descriptionText");
    fix       = d.findChild<QPushButton*>("fixButton");
    overwrite = d.findChild<QPushButton*>("manageOverwriteButton");
    close     = d.findChild<QPushButton*>("close");
    again     = d.findChild<QToolButton*>("instanceHelpButton");
    count     = d.findChild<QLabel*>("fluentStatCaption");
    checks    = stack->widget(0)->findChild<QLabel*>("fluentSettingDescription");
    for (auto* b : card->findChildren<QPushButton*>()) {
      if (b->text() == "Copy text") {
        copy = b;
      }
    }
  }

  QStringList titles() const
  {
    QStringList out;
    for (int i = 0; i < list->count(); ++i) {
      out << list->item(i)->text();
    }
    return out;
  }
};

void testNothing()
{
  PluginContainer plugins;
  ProblemsDialog dialog(plugins);
  Parts p(dialog);

  CHECK(dialog.windowTitle() == "Notifications");
  CHECK(p.list->count() == 0);
  CHECK(p.count->text() == "0");
  CHECK(p.stack->currentIndex() == 0);
  CHECK(p.checks->text().contains("No check runs for this instance"));
  CHECK(p.checks->text().contains("For example: An error in the last program run"));
  CHECK(p.checks->text().contains("the bell shows a dot"));

  // with nothing listed, the actions do nothing
  QApplication::clipboard()->setText("before");
  p.copy->click();
  CHECK(QApplication::clipboard()->text() == "before");
  p.fix->click();
  CHECK(p.stack->currentIndex() == 0);
}

void testDisabledAndSources()
{
  Plugin off("Off");
  off.problems = {{1, "hidden", "hidden"}};
  PluginContainer plugins;
  plugins.diagnoses = {&off};
  plugins.disabled  = {&off};
  {
    ProblemsDialog dialog(plugins);
    Parts p(dialog);
    CHECK(p.list->count() == 0);
    CHECK(p.checks->text().contains("No check runs for this instance"));
  }

  // each source once, in the plugins' order; the basic one by its own name
  Plugin basic("Basic diagnosis plugin");
  Plugin first("one", "Same <name>");
  Plugin second("two", "Same <name>");
  Checks bare;
  plugins.diagnoses = {&basic, &first, &second, &bare};
  plugins.disabled.clear();
  {
    ProblemsDialog dialog(plugins);
    Parts p(dialog);
    CHECK(p.checks->text().contains(
        "Checks that run for this instance: Basic diagnosis, Same &lt;name&gt;, "
        "Mod Organizer."));
  }

  Game game;
  game.m_short = "other";
  game.m_name  = "A <b> game";
  plugins.game = &game;
  {
    ProblemsDialog dialog(plugins);
    Parts p(dialog);
    CHECK(p.checks->text().contains("Checks that run for A &lt;b&gt; game:"));
  }
  game.m_name.clear();
  {
    ProblemsDialog dialog(plugins);
    Parts p(dialog);
    CHECK(p.checks->text().contains("Checks that run for this instance:"));
  }
}

void testExamples()
{
  struct Case
  {
    const char* shortName;
    const char* name;
    const char* example;
  };
  const char* skyrim  = "an SKSE plugin that didn't load";
  const char* fallout = "or a script extender plugin";
  const char* elden   = "Steam saves still hidden";
  const char* other   = "An error in the last program run from MO2";
  const Case cases[] = {
      {"SkyrimSE", "Skyrim Special Edition", skyrim},
      {"enderalse", "Enderal Special Edition", skyrim},
      {"x", "Skyrim VR", skyrim},
      {"Fallout4", "Fallout 4", fallout},
      {"FalloutNV", "New Vegas", fallout},
      {"fo3", "x", fallout},
      {"fo4vr", "x", fallout},
      {"fnv", "x", fallout},
      {"TTW", "Tale of Two Wastelands", fallout},
      {"starfield", "Starfield", fallout},
      {"oblivion", "Oblivion", fallout},
      {"morrowind", "Morrowind", fallout},
      {"nehrim", "Nehrim", fallout},
      {"eldenring", "Elden Ring", elden},
      {"nightreign", "Elden Ring Nightreign", elden},
      {"cyberpunk2077", "Cyberpunk 2077", other},
  };
  Plugin check("Check");
  for (const Case& c : cases) {
    Game game;
    game.m_short = c.shortName;
    game.m_name  = c.name;
    PluginContainer plugins;
    plugins.diagnoses = {&check};
    plugins.game      = &game;
    ProblemsDialog dialog(plugins);
    Parts p(dialog);
    const bool shown = p.checks->text().contains(c.example);
    if (!shown) {
      std::printf("game %s\n", c.shortName);
    }
    CHECK(shown);
  }
}

void testList()
{
  Plugin basic("Basic diagnosis plugin");
  basic.problems = {{2, "the plugin's own title", "<p>Wrye Bash and xEdit files</p>"},
                    {5, "Other notice", ""}};
  Plugin tool("tool", "Tool check");
  // key 2 of another plugin is not the Overwrite notice
  tool.problems = {{2, "Something to fix", "Plain <b>bold</b>", true}};
  Checks bare;
  bare.problems = {{2, "Bare notice", "bare text"}};

  PluginContainer plugins;
  plugins.diagnoses = {&basic, &tool, &bare};
  ProblemsDialog dialog(plugins);
  Parts p(dialog);
  QSignalSpy manage(&dialog, &ProblemsDialog::manageOverwriteRequested);

  CHECK(p.titles() == QStringList{"There are files in Overwrite", "Other notice",
                                  "Something to fix", "Bare notice"});
  CHECK(p.count->text() == "4");
  CHECK(p.list->currentRow() == 0);
  CHECK(p.stack->currentIndex() == 1);
  CHECK(p.list->item(0)->data(FluentPanels::CaptionRole).toString() ==
        "Basic diagnosis");
  CHECK(p.list->item(2)->data(FluentPanels::CaptionRole).toString() == "Tool check");
  CHECK(p.list->item(3)->data(FluentPanels::CaptionRole).toString() ==
        "Mod Organizer");
  CHECK(p.list->item(2)->toolTip() == "Something to fix");
  CHECK(!p.list->item(0)->icon().isNull() && !p.list->item(1)->icon().isNull());

  // Overwrite: the context line, the plugin's text and the way to the window
  CHECK(p.title->text() == "There are files in Overwrite");
  CHECK(p.caption->text() == "From Basic diagnosis");
  CHECK(!p.context->isHidden());
  CHECK(p.context->text().contains("Files here are not assigned to a regular mod"));
  CHECK(p.text->toPlainText().contains("Wrye Bash and xEdit files"));
  CHECK(!p.overwrite->isHidden());
  CHECK(p.fix->isHidden());
  p.overwrite->click();
  CHECK(manage.count() == 1);

  // no text of its own
  p.list->setCurrentRow(1);
  CHECK(p.text->toPlainText() ==
        "The plugin that reported this notification did not provide additional details.");
  CHECK(p.context->isHidden());
  CHECK(p.overwrite->isHidden());
  CHECK(p.fix->isHidden());

  p.list->setCurrentRow(2);
  CHECK(p.title->text() == "Something to fix");
  CHECK(p.caption->text() == "From Tool check");
  CHECK(p.text->toPlainText() == "Plain bold");
  CHECK(!p.fix->isHidden());
  CHECK(p.overwrite->isHidden());

  p.copy->click();
  CHECK(QApplication::clipboard()->text() == "Something to fix\n\nPlain bold");

  // a link in the text opens outside; the text stays
  CHECK(!p.text->openLinks());
  g_opened.clear();
  emit p.text->anchorClicked(QUrl("https://example.invalid/help"));
  CHECK(g_opened == QStringList{"https://example.invalid/help"});
  CHECK(p.text->toPlainText() == "Plain bold");

  // nothing selected: the empty page
  p.list->setCurrentItem(nullptr);
  p.list->clearSelection();
  CHECK(p.stack->currentIndex() == 0);
}

void testEldenRing()
{
  for (const char* shortName : {"eldenring", "nightreign"}) {
    Plugin basic("Basic diagnosis plugin");
    basic.problems = {{2, "x", "Wrye Bash and xEdit files"}};
    Game game;
    game.m_short = shortName;
    game.m_name  = "Elden Ring";
    PluginContainer plugins;
    plugins.diagnoses = {&basic};
    plugins.game      = &game;
    ProblemsDialog dialog(plugins);
    Parts p(dialog);
    CHECK(p.text->toPlainText().contains("logs and settings written by DLL mods"));
    CHECK(!p.text->toPlainText().contains("Wrye Bash"));
    CHECK(!p.overwrite->isHidden());
  }
}

void testFix()
{
  Plugin first("first");
  first.problems = {{1, "A", "a"}};
  Plugin second("second");
  second.problems = {{7, "B", "b", true}, {8, "C", "c", true}};
  PluginContainer plugins;
  plugins.diagnoses = {&first, &second};
  ProblemsDialog dialog(plugins);
  Parts p(dialog);
  dialog.show();
  QCoreApplication::processEvents();

  CHECK(!dialog.isModal());
  p.list->setCurrentRow(1);
  plugins.disabled.insert(&second);
  p.fix->click();
  CHECK(second.fixed.empty() && p.list->count() == 1);
  plugins.disabled.clear();
  p.again->click();
  p.list->setCurrentRow(2);
  second.problems.pop_back();
  p.fix->click();
  CHECK(second.fixed.empty() && p.list->count() == 2);
  second.problems.push_back({8, "C", "c", true});
  p.again->click();

  // a notification without a fix: Enter or a double-click does nothing
  emit p.list->itemActivated(p.list->item(0));
  CHECK(first.fixed.empty());

  // the notification stays selected, wherever the new list puts it
  p.list->setCurrentRow(2);
  second.onFix = [&](unsigned int) {
    first.problems.clear();
  };
  p.fix->click();
  CHECK(second.fixed == std::vector<unsigned int>{8});
  CHECK(p.titles() == QStringList{"B", "C"});
  CHECK(p.list->currentRow() == 1);
  CHECK(p.title->text() == "C");

  // fixed and gone: the first notification
  second.onFix = [&](unsigned int) {
    second.problems.pop_back();
  };
  p.fix->click();
  CHECK(p.titles() == QStringList{"B"});
  CHECK(p.list->currentRow() == 0);

  // Enter on the list runs the fix, and the window stays
  second.onFix = [&](unsigned int) {
    second.problems.clear();
  };
  p.list->setFocus();
  QTest::keyClick(p.list, Qt::Key_Return);
  CHECK(second.fixed.size() == 3 && second.fixed.back() == 7);
  CHECK(dialog.isVisible());
  CHECK(p.list->count() == 0);
  CHECK(p.count->text() == "0");
  CHECK(p.stack->currentIndex() == 0);
}

void testAgainAndClose()
{
  Plugin check("Check");
  PluginContainer plugins;
  plugins.diagnoses = {&check};
  ProblemsDialog dialog(plugins);
  Parts p(dialog);
  CHECK(p.list->count() == 0);

  check.problems = {{1, "New", "n"}};
  p.again->click();
  CHECK(p.titles() == QStringList{"New"});
  CHECK(p.stack->currentIndex() == 1);

  dialog.show();
  p.close->click();
  CHECK(!dialog.isVisible());

  // exec() restores the window's size and saves it afterwards
  g_geometry.clear();
  QTimer::singleShot(0, &dialog, [&] {
    CHECK(g_geometry == QStringList{"restore ProblemsDialog"});
    p.close->click();
  });
  dialog.exec();
  CHECK(g_geometry == QStringList{"restore ProblemsDialog", "save"});
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("problemsdialog_test");

  testNothing();
  testDisabledAndSources();
  testExamples();
  testList();
  testEldenRing();
  testFix();
  testAgainAndClose();

  return kit::finish("problemsdialog_test");
}
