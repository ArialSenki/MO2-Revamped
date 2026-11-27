// MO2 Revamped: tests for instancesetup.cpp (not shipped): which instance MO2 starts
// with, and the questions that fill in what an instance's settings lack (its game, its
// edition, the first profile). The instances are real (instancemanager.cpp, settings.cpp)
// in a portable program folder in the temp folder; the windows, the plugin container,
// Nexus and the Nolvus search are stand-ins (instancesetup_fakes.h, force-included).
// Build and run: coverage.ps1 -Only organizer -OnlyTests instancesetup_test
#include "instancemanager.h"
#include "nolvus.h"
#include "selfupdater.h"
#include "settings.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTimer>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
bool g_nolvus = false;
}

std::vector<Nolvus::InstanceInfo> Nolvus::findInstances()
{
  is_fakes::calls << "nolvus search";
  return g_nolvus ? std::vector<Nolvus::InstanceInfo>(1)
                  : std::vector<Nolvus::InstanceInfo>();
}

namespace
{
QString g_root, g_app;

class Game : public uitest::FakeGame
{
public:
  QString m_name;
  QString m_dir;
  QStringList m_variants;
  bool m_installed = false;
  // how many more times a folder is taken for the game's (negative: always)
  mutable int m_valid = -1;
  mutable QString m_path, m_variant;

  Game(const QString& name, const QString& dir)
      : FakeGame(name), m_name(name), m_dir(dir)
  {}
  QString gameName() const override { return m_name; }
  QString displayGameName() const override { return m_name + " <full>"; }
  QDir gameDirectory() const override { return QDir(m_dir); }
  bool isInstalled() const override { return m_installed; }
  bool looksValid(const QDir& dir) const override
  {
    if (m_valid == 0 || QDir::cleanPath(dir.path()).compare(
                            QDir::cleanPath(m_dir), Qt::CaseInsensitive) != 0) {
      return false;
    }
    if (m_valid > 0) {
      --m_valid;
    }
    return true;
  }
  QStringList gameVariants() const override { return m_variants; }
  void setGameVariant(const QString& v) override { m_variant = v; }
  void setGamePath(const QString& p) override { m_path = p; }
};

// answers the questions: the texts of the input windows (none cancels), the boxes
// by their default button
class Answerer : public QObject
{
public:
  std::deque<std::optional<QString>> names;
  QStringList texts;
  QStringList offered;

  Answerer()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (auto* input = qobject_cast<QInputDialog*>(w)) {
        texts << input->labelText();
        offered = input->comboBoxItems();
        offered << "default: " + input->textValue();
        const auto name = names.empty() ? std::optional<QString>() : names.front();
        if (!names.empty()) {
          names.pop_front();
        }
        if (name) {
          input->setTextValue(*name);
          input->accept();
        } else {
          input->reject();
        }
      } else if (auto* box = qobject_cast<QMessageBox*>(w)) {
        texts << box->text();
        box->defaultButton() ? box->defaultButton()->click()
                             : box->buttons().first()->click();
      }
    });
    m_timer.start();
  }

  bool saw(const QString& part) const { return texts.join("\n").contains(part); }

private:
  QTimer m_timer;
};

bool called(const QString& start)
{
  for (const QString& c : is_fakes::calls) {
    if (c.startsWith(start)) {
      return true;
    }
  }
  return false;
}

QString callOf(const QString& start)
{
  for (const QString& c : is_fakes::calls) {
    if (c.startsWith(start)) {
      return c;
    }
  }
  return {};
}

void reset()
{
  is_fakes::calls.clear();
  is_fakes::acceptCreate  = false;
  is_fakes::acceptManager = false;
  is_fakes::createdGame   = nullptr;
  is_fakes::createdFolder.clear();
  is_fakes::createdVariant.clear();
  is_fakes::onSelect = nullptr;
  g_nolvus           = false;
}

// a program folder in portable mode, so every instance is looked for inside it
void programFolder(const QString& name)
{
  g_app = g_root + "/" + name;
  kit::write(g_app + "/portable.txt", "");
  InstanceManager::setApplicationDirectory(g_app);
  GlobalSettings::setApplicationDirectory(g_app);
  InstanceManager::singleton().clearOverrides();
  reset();
}

// a global instance with these settings
QString instanceFolder(const QString& name, const QString& ini)
{
  const QString dir = g_app + "/GlobalInstances/" + name;
  kit::write(dir + "/ModOrganizer.ini", ini.toUtf8());
  return dir;
}

QString gameIni(const QString& name, const QString& dir, const QString& more = {})
{
  QString ini = "[General]\n";
  if (!name.isEmpty()) {
    ini += "gameName=" + name + "\n";
  }
  if (!dir.isEmpty()) {
    ini += "gamePath=@ByteArray(" + dir + ")\n";
  }
  return ini + more;
}

// ---------------------------------------------------------------------------------

void selecting()
{
  programFolder("select");
  // nothing yet: the New instance window
  CHECK(selectInstance() == nullptr);
  CHECK(called("nexus"));
  CHECK(called("plugins"));
  CHECK(called("nolvus search"));
  CHECK(called("new instance"));
  CHECK(!called("manager"));

  // made there: it is the one chosen
  reset();
  is_fakes::acceptCreate = true;
  is_fakes::onSelect     = [] {
    instanceFolder("Made", gameIni("Skyrim", "C:/game"));
    InstanceManager::singleton().overrideInstance("Made");
  };
  const auto made = selectInstance();
  CHECK(called("new instance"));
  CHECK(made != nullptr && made->displayName() == "Made");
  QDir(g_app + "/GlobalInstances").removeRecursively();

  // only Nolvus instances: the instance manager offers them
  reset();
  InstanceManager::singleton().clearOverrides();
  g_nolvus = true;
  CHECK(selectInstance() == nullptr);
  CHECK(called("manager"));
  CHECK(called("restart on select 0"));
  CHECK(!called("new instance"));

  // instances there: the manager, and the one picked in it
  reset();
  instanceFolder("Mine", gameIni("Skyrim", "C:/game"));
  is_fakes::acceptManager = true;
  is_fakes::onSelect      = [] {
    InstanceManager::singleton().overrideInstance("Mine");
  };
  const auto picked = selectInstance();
  CHECK(!called("nolvus search"));
  CHECK(picked != nullptr);
  CHECK(picked != nullptr && picked->displayName() == "Mine");

  // Elden Ring's own portable MO2 starts its instance, with nothing to ask
  programFolder("elden");
  kit::write(g_app + "/eldenring-only.portable", "");
  CHECK(selectInstance() == nullptr);
  CHECK(!called("nolvus search"));
  CHECK(called("new instance"));
  reset();
  kit::write(g_app + "/ModOrganizer.ini", "[General]\n");
  const auto own = selectInstance();
  CHECK(own != nullptr && own->isPortable());
  CHECK(!called("manager"));
  CHECK(!called("new instance"));
}

void theGame()
{
  programFolder("game");
  const QString folder = g_root + "/skyrim";
  QDir().mkpath(folder);
  Game skyrim("Skyrim", folder);
  Game choice("Fallout", g_root + "/fallout");
  is_fakes::games = {&skyrim, &choice};
  PluginContainer pc(nullptr);
  const auto run = [&](const QString& name, const QString& ini) {
    reset();
    Instance instance(instanceFolder(name, ini), false);
    return setupInstance(instance, pc);
  };

  // nothing to go on: chosen in the window, or another instance
  CHECK(run("Empty", "[General]\n") == SetupInstanceResults::SelectAnother);
  CHECK(called("single game Empty"));
  CHECK(!called("lock"));
  // the game it names stays: where is it?
  CHECK(run("NoFolder", gameIni("Skyrim", "")) == SetupInstanceResults::SelectAnother);
  CHECK(callOf("lock").startsWith("lock Skyrim|<h3>Where is Skyrim &lt;full&gt;?</h3>"));
  CHECK(callOf("lock").endsWith("|"));
  CHECK(run("Moved", gameIni("Skyrim", "C:/gone")) ==
        SetupInstanceResults::SelectAnother);
  CHECK(callOf("lock").contains("Where is Skyrim &lt;full&gt; now?"));
  CHECK(callOf("lock").contains("C:\\gone"));
  CHECK(callOf("lock").endsWith("|C:/gone"));
  // only a folder no plugin knows
  CHECK(run("Unknown", gameIni("", "C:/gone")) == SetupInstanceResults::SelectAnother);
  CHECK(callOf("lock").startsWith("lock -|<h3>Which game is this?</h3>"));

  // chosen: the instance takes it, and it is tried again
  reset();
  Instance instance(instanceFolder("Chosen", "[General]\n"), false);
  is_fakes::acceptCreate  = true;
  is_fakes::createdGame   = &choice;
  is_fakes::createdFolder = g_root + "/fallout";
  CHECK(setupInstance(instance, pc) == SetupInstanceResults::TryAgain);
  CHECK(instance.gameName() == "Fallout");
  CHECK(instance.gameDirectory() == g_root + "/fallout");

  // a folder a plugin knows is enough
  CHECK(run("ByFolder", gameIni("", folder)) == SetupInstanceResults::Okay);
  CHECK(!called("new instance"));
  CHECK(skyrim.m_path == folder);
  CHECK(run("Fine", gameIni("Skyrim", folder)) == SetupInstanceResults::Okay);

  // settings that can't be read
  {
    Answerer answers;
    reset();
    const QString dir = g_app + "/GlobalInstances/Broken";
    QDir().mkpath(dir + "/ModOrganizer.ini");
    Instance broken(dir, false);
    CHECK(setupInstance(broken, pc) == SetupInstanceResults::SelectAnother);
    CHECK(answers.saw("Can't open Broken: its settings file can't be read"));
  }
  // support for the game is missing
  for (const QString& ini : {gameIni("Oblivion", folder), gameIni("Oblivion", "")}) {
    Answerer answers;
    CHECK(run("NoPlugin", ini) == SetupInstanceResults::SelectAnother);
    CHECK(answers.saw("support for Oblivion is missing"));
  }
  // the game went away between the look and the setup: the window again
  skyrim.m_valid = 1;
  kit::logHas("", true);
  CHECK(run("Vanishing", gameIni("Skyrim", folder)) ==
        SetupInstanceResults::SelectAnother);
  CHECK(kit::logHas("isn't in"));
  CHECK(called("single game Vanishing"));
  skyrim.m_valid = -1;
}

void theEdition()
{
  programFolder("edition");
  const QString folder = g_root + "/skyrim";
  QDir().mkpath(folder);
  Game skyrim("Skyrim", folder);
  skyrim.m_variants = {"Steam", "GOG"};
  is_fakes::games   = {&skyrim};
  PluginContainer pc(nullptr);

  Instance instance(instanceFolder("Edition", gameIni("Skyrim", folder)), false);
  CHECK(setupInstance(instance, pc) == SetupInstanceResults::SelectAnother);
  CHECK(callOf("select").startsWith("select "));
  CHECK(called("single variant Edition"));
  is_fakes::acceptCreate   = true;
  is_fakes::createdVariant = "GOG";
  CHECK(setupInstance(instance, pc) == SetupInstanceResults::TryAgain);
  reset();
  CHECK(setupInstance(instance, pc) == SetupInstanceResults::Okay);
  CHECK(!called("new instance"));
  CHECK(skyrim.m_variant == "GOG");
}

void firstProfile()
{
  programFolder("profile");
  kit::write(g_app + "/eldenring-only.portable", "");
  const QString folder = g_root + "/eldenring";
  QDir().mkpath(folder);
  Game game("Elden Ring", folder);
  is_fakes::games = {&game};
  PluginContainer pc(nullptr);
  const auto start = [&] {
    kit::write(g_app + "/ModOrganizer.ini", gameIni("Elden Ring", folder).toUtf8());
    QDir(g_app + "/profiles").removeRecursively();
    QDir().mkpath(g_app + "/profiles/Zed");
    QDir().mkpath(g_app + "/profiles/Alpha");
    return std::make_unique<Instance>(g_app, true);
  };

  // cancelled: MO2 closes
  {
    auto instance = start();
    Answerer answers;
    CHECK(setupInstance(*instance, pc) == SetupInstanceResults::Exit);
    CHECK(answers.saw("Select an existing profile"));
    CHECK(answers.offered ==
          QStringList({"Default", "Alpha", "Zed", "default: Default"}));
  }
  // a name Windows won't take is asked again; an existing one keeps its case
  {
    auto instance = start();
    Answerer answers;
    answers.names = {QString("a:b"), QString("  zed ")};
    CHECK(setupInstance(*instance, pc) == SetupInstanceResults::Okay);
    CHECK(answers.saw("Enter a valid profile name"));
    CHECK(instance->profileName() == "Zed");
  }
  // a new one; the default is offered once when it is there already
  {
    auto instance = start();
    QDir().mkpath(g_app + "/profiles/default");
    Answerer answers;
    answers.names = {QString("Fresh")};
    CHECK(setupInstance(*instance, pc) == SetupInstanceResults::Okay);
    CHECK(answers.offered ==
          QStringList({"Alpha", "Zed", "default", "default: default"}));
    CHECK(instance->profileName() == "Fresh");
  }
  // any other MO2 takes the default one without asking
  programFolder("profile-plain");
  game.m_name = "Elden Ring";
  {
    Instance instance(instanceFolder("Plain", gameIni("Elden Ring", folder)), false);
    kit::logHas("", true);
    CHECK(setupInstance(instance, pc) == SetupInstanceResults::Okay);
    CHECK(kit::logHas("no saved profile selection"));
    CHECK(instance.profileName() == "Default");
  }
}

}  // namespace

int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  kit::redirect(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("instancesetup_test");
  g_root = kit::scratch("instancesetup");

  selecting();
  theGame();
  theEdition();
  firstProfile();
  return kit::finish("instancesetup_test");
}
