// MO2 Revamped: tests for the main window's game bar and summary row (fluentdashboard.cpp)
// (not shipped): what the tiles count and what their buttons and the filter chips ask the
// mod list for, what Overwrite holds, when the game last saved, the texts after a language
// change, a narrow window, and the Qt Quick row's place. fluentdashboard.cpp over the real
// tiles, with stand-ins for the mods, the profile, the mod list, the core
// (dashboard_fakes.h), the main window's controls (fixtures\dashboard) and the Qt Quick
// bridge; real files in the temp folder. Offscreen.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluentdashboard_test
#include "fluentdashboard.h"
#include "fluentpanels.h"
#include "quickui.h"
#include "summaryquickbridge.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"

#include <isavegame.h>

#include <QApplication>
#include <QDateTime>
#include <QFile>
#include <QLabel>
#include <QLocale>
#include <QTest>
#include <QThread>

std::vector<int> ModInfo::getConflictFlags() const
{
  if (slow > 0) {
    QThread::msleep(slow);
  }
  return std::vector<int>(conflicts, 1);
}

// ---- the Qt Quick row

namespace
{
bool g_quick     = false;
bool g_quickView = true;
int g_syncs      = 0;
int g_bridges    = 0;
QPointer<QQuickWidget> g_view;
}  // namespace

namespace QuickUi
{
bool enabled()
{
  return g_quick;
}
}  // namespace QuickUi

SummaryQuickBridge::SummaryQuickBridge(QList<FluentStatTile*> tiles, QObject* parent)
    : QObject(parent)
{
  ++g_bridges;
  for (auto* t : tiles) {
    m_tiles.push_back(t);
  }
}
QQuickWidget* SummaryQuickBridge::createView(QWidget* parent)
{
  if (!g_quickView) {
    --g_bridges;
    return nullptr;
  }
  // any widget stands for the view
  auto* view = new QWidget(parent);
  view->setObjectName("quickSummary");
  return reinterpret_cast<QQuickWidget*>(view);
}
void SummaryQuickBridge::scheduleSync()
{
  ++g_syncs;
}
void SummaryQuickBridge::act(int) {}

namespace
{
QString g_root;

class Save : public MOBase::ISaveGame
{
public:
  QString path;
  explicit Save(QString p) : path(std::move(p)) {}
  QString getFilepath() const override { return path; }
  QDateTime getCreationTime() const override { return {}; }
  QString getName() const override { return path; }
  QString getSaveGroupIdentifier() const override { return {}; }
  QStringList allFiles() const override { return {path}; }
};

class Game : public uitest::FakeGame
{
public:
  QString m_short = "skyrimse";
  QIcon icon;
  QStringList saves;
  bool throws = false;
  mutable int listed = 0;
  Game() : FakeGame("Fake Skyrim") {}
  QString gameShortName() const override { return m_short; }
  QIcon gameIcon() const override { return icon; }
  std::vector<std::shared_ptr<const MOBase::ISaveGame>> listSaves(QDir) const override
  {
    ++listed;
    if (throws) {
      throw std::runtime_error("the saves can't be listed");
    }
    std::vector<std::shared_ptr<const MOBase::ISaveGame>> out;
    for (const QString& s : saves) {
      out.push_back(std::make_shared<Save>(s));
    }
    return out;
  }
};

// the main window's controls, laid out as far as the dashboard needs
struct Window
{
  QWidget window;
  Ui::MainWindow ui{};
  Game game;
  OrganizerCore core;
  Profile profile;
  std::unique_ptr<FluentDashboard> dash;

  explicit Window(const QString& name)
  {
    ui.centralWidget = new QWidget(&window);
    auto* central    = new QVBoxLayout(ui.centralWidget);
    auto* outer      = new QVBoxLayout(&window);
    outer->addWidget(ui.centralWidget);
    ui.startGroup = new QWidget(ui.centralWidget);
    central->addWidget(ui.startGroup);
    ui.profileBox         = new QComboBox(ui.startGroup);
    ui.executablesListBox = new QComboBox(ui.startGroup);
    ui.startButton        = new QToolButton(ui.startGroup);
    ui.startButton->setObjectName("startButton");
    ui.layoutWidget = new QWidget(ui.centralWidget);
    central->addWidget(ui.layoutWidget);
    auto* panel           = new QVBoxLayout(ui.layoutWidget);
    const auto row        = [&] {
      auto* r = new QHBoxLayout;
      panel->addLayout(r);
      return r;
    };
    ui.horizontalLayout_6 = row();
    ui.moreActionsBtn     = new QPushButton(ui.layoutWidget);
    ui.moreActionsBtn->setObjectName("moreActionsBtn");
    ui.horizontalLayout_6->addWidget(ui.moreActionsBtn);
    auto* frame = new QFrame(ui.layoutWidget);
    frame->setObjectName("counterFrame");
    ui.activeModsCounter    = new QLabel(frame);
    ui.modFilterEdit        = new QLineEdit(ui.layoutWidget);
    ui.groupCombo           = new QComboBox(ui.layoutWidget);
    ui.displayCategoriesBtn = new QPushButton(ui.layoutWidget);
    ui.modList              = new ModListView(ui.layoutWidget);
    panel->addWidget(ui.modList);
    ui.horizontalLayout_13 = row();
    ui.horizontalLayout_12 = row();
    ui.horizontalLayout_16 = row();
    ui.horizontalLayout    = row();
    ui.horizontalLayout_10 = row();
    ui.horizontalLayout_7  = row();
    ui.dataTabFilter       = new QLineEdit(ui.layoutWidget);
    ui.horizontalLayout_13->addWidget(ui.dataTabFilter);
    ui.dataTabRefresh = new QPushButton("Refresh", ui.layoutWidget);
    ui.horizontalLayout_12->addWidget(ui.dataTabRefresh);
    const auto spacer = [](QHBoxLayout* in) {
      auto* s = new QSpacerItem(10, 10, QSizePolicy::Expanding);
      in->addSpacerItem(s);
      return s;
    };
    ui.horizontalSpacer_4 = spacer(ui.horizontalLayout_12);
    ui.downloadFilterEdit = new QLineEdit(ui.layoutWidget);
    ui.horizontalLayout_16->addWidget(ui.downloadFilterEdit);
    ui.btnRefreshDownloads = new QPushButton("Refresh", ui.layoutWidget);
    ui.horizontalLayout->addWidget(ui.btnRefreshDownloads);
    ui.horizontalSpacer_7 = spacer(ui.horizontalLayout);
    ui.espFilterEdit      = new QLineEdit(ui.layoutWidget);
    ui.horizontalLayout_10->addWidget(ui.espFilterEdit);
    ui.activePluginsLabel   = new QLabel(ui.layoutWidget);
    ui.activePluginsCounter = new QFrame(ui.layoutWidget);
    ui.horizontalLayout_7->addWidget(ui.activePluginsLabel);
    ui.horizontalLayout_7->addWidget(ui.activePluginsCounter);
    ui.horizontalSpacer_3 = spacer(ui.horizontalLayout_7);
    ui.verticalLayout_9   = new QVBoxLayout;
    ui.horizontalLayout_9 = new QHBoxLayout;
    ui.verticalLayout_9->addLayout(ui.horizontalLayout_9);
    ui.verticalLayout_9->addStretch(1);
    panel->addLayout(ui.verticalLayout_9);
    for (QTreeView** t : {&ui.espList, &ui.dataTree, &ui.savegameList, &ui.downloadView}) {
      *t = new QTreeView(ui.layoutWidget);
    }

    core.overwrite = g_root + "/" + name + "/overwrite";
    QDir().mkpath(core.overwrite);
    core.game    = &game;
    core.profile = &profile;
    ModInfo::all.clear();
    window.resize(1600, 700);
  }

  ~Window()
  {
    dash.reset();
    ModInfo::all.clear();
  }

  ModInfo& mod(const QString& name, bool enabled = false)
  {
    auto m    = std::make_shared<ModInfo>();
    m->m_name = name;
    ModInfo::all.push_back(m);
    profile.enabled.push_back(enabled);
    return *m;
  }

  void make()
  {
    dash = std::make_unique<FluentDashboard>(&ui, core, &window);
    window.show();
  }

  // the tile with this caption
  FluentStatTile* tile(const QString& caption)
  {
    for (auto* f : window.findChildren<QFrame*>("fluentStatTile")) {
      auto* t = static_cast<FluentStatTile*>(f);
      if (t->caption() == caption) {
        return t;
      }
    }
    kit::check(false, "no tile with that caption", __LINE__);
    std::exit(3);
  }
  QString value(const QString& caption) { return tile(caption)->value(); }
  bool waitFor(const QString& caption, const QString& expected)
  {
    return QTest::qWaitFor(
        [&] {
          return value(caption) == expected;
        },
        8000);
  }
  QString lastSaved()
  {
    for (auto* l : window.findChildren<QLabel*>("fluentHeroLabel")) {
      if (auto* e = dynamic_cast<FluentPanels::ElidedLabel*>(l)) {
        return e->isHidden() ? QString() : e->fullText();
      }
    }
    return "no label";
  }
  QPushButton* chip(const QString& text)
  {
    for (auto* b : window.findChildren<QPushButton*>("fluentFilterChip")) {
      if (b->text() == text) {
        return b;
      }
    }
    kit::check(false, "no chip", __LINE__);
    std::exit(3);
  }
};

void layout()
{
  Window w("layout");
  QPixmap p(32, 32);
  p.fill(Qt::red);
  w.game.icon = QIcon(p);
  w.make();
  auto* banner = w.window.findChild<QFrame*>("fluentHero");
  CHECK(banner != nullptr && w.ui.profileBox->parentWidget() == banner &&
        w.ui.executablesListBox->parentWidget() == banner &&
        w.ui.startButton->parentWidget() == banner);
  CHECK(w.ui.startGroup->isHidden() && w.ui.activeModsCounter->isHidden());
  CHECK(w.window.findChild<QLabel*>("fluentHeroTitle")->text() == "Fake Skyrim");
  CHECK(w.window.findChild<QLabel*>("fluentHeroLogo")->isVisible());
  // the search moved up beside the "more" button
  const int search = w.ui.horizontalLayout_6->indexOf(w.ui.modFilterEdit);
  CHECK(search >= 0 &&
        search == w.ui.horizontalLayout_6->indexOf(w.ui.moreActionsBtn) - 1);
  CHECK(w.ui.horizontalLayout_12->indexOf(w.ui.dataTabFilter) >= 0 &&
        w.ui.horizontalLayout->indexOf(w.ui.downloadFilterEdit) >= 0 &&
        w.ui.horizontalLayout_7->indexOf(w.ui.espFilterEdit) == 0 &&
        w.ui.horizontalLayout_10->indexOf(w.ui.activePluginsLabel) == 0);
  // fields and lists without a visible label are named for screen readers
  for (QWidget* named :
       {static_cast<QWidget*>(w.ui.modFilterEdit), static_cast<QWidget*>(w.ui.modList),
        static_cast<QWidget*>(w.ui.dataTabRefresh), static_cast<QWidget*>(w.ui.espList),
        static_cast<QWidget*>(w.ui.downloadView),
        static_cast<QWidget*>(w.ui.savegameList)}) {
    CHECK(!named->accessibleName().isEmpty());
  }
  CHECK(w.ui.dataTabRefresh->text().isEmpty());
  w.window.findChild<QFrame*>("counterFrame")->setProperty("lcdFrame", true);
  w.dash->retranslate();
  CHECK(w.window.findChild<QFrame*>("counterFrame")->isHidden());
  // the "Deployed" pill: shown while the profile's files are in the game's folders
  QPushButton* pill = w.dash->deployedButton();
  CHECK(pill != nullptr && pill->isHidden() && pill->text() == "Deployed" &&
        !pill->toolTip().isEmpty());
  w.dash->setDeployed(true);
  CHECK(!pill->isHidden());
  w.dash->setDeployed(false);
  CHECK(pill->isHidden());
  // no game: the bar stays as it was
  w.core.game = nullptr;
  w.dash->refreshGame();
  CHECK(w.window.findChild<QLabel*>("fluentHeroTitle")->text() == "Fake Skyrim");
}

void counts()
{
  Window w("counts");
  w.mod("one", true);
  w.mod("two", true).conflicts = 2;
  w.mod("off").conflicts       = 1;  // off: its conflicts don't count
  w.mod("old", true).update    = true;
  w.mod("newer").downgrade     = true;
  w.mod("-- separator", true).separator = true;
  w.mod("DLC", true).foreign            = true;
  w.mod("backup", false).backup         = true;
  w.mod("Overwrite", true).overwrite    = true;
  w.make();
  CHECK(w.waitFor("Active mods", "3 of 5"));
  CHECK(w.value("With conflicts") == "1 mod");
  CHECK(w.tile("With conflicts")->tone() == "caution");
  CHECK(w.value("Updates") == "2 available" || w.value("Updates") == "%n available");
  auto* conflicts = w.tile("With conflicts")->action();
  auto* updates   = w.tile("Updates")->action();
  CHECK(!conflicts->isHidden() && !updates->isHidden());
  CHECK(conflicts->accessibleName() == "Show mods with conflicts" &&
        updates->accessibleName() == "Show mods with updates");
  conflicts->click();
  updates->click();
  CHECK((w.ui.modList->filters ==
         std::vector<int>{CategoryFactory::Conflict, CategoryFactory::UpdateAvailable}));
  w.tile("Overwrite")->action()->click();
  CHECK((w.ui.modList->m_actions.shown == std::vector<unsigned int>{8}));

  // the chips follow the filter, whatever set it
  auto* all    = w.chip("All");
  auto* active = w.chip("Active");
  active->click();
  CHECK(active->isChecked() && !all->isChecked() &&
        w.ui.modList->filters.back() == CategoryFactory::Checked);
  active->click();  // a choice, not a toggle
  CHECK(active->isChecked());
  all->click();
  CHECK(all->isChecked() && !active->isChecked() && w.ui.modList->filters.back() == -1);
  emit w.ui.modList->quickFilterChanged(CategoryFactory::Conflict);
  CHECK(w.chip("Conflicts")->isChecked() && !all->isChecked());

  // a change counts again, soon
  ModInfo::all[1]->conflicts = 0;
  ModInfo::all[3]->update    = false;
  ModInfo::all[4]->downgrade = false;
  w.profile.enabled[2]       = true;
  ModInfo::all[2]->conflicts = 0;
  emit w.ui.modList->modCountChanged();
  CHECK(w.waitFor("Active mods", "4 of 5"));
  CHECK(w.value("With conflicts") == "None" && w.value("Updates") == "None found");
  CHECK(conflicts->isHidden() && updates->isHidden());
  // no Overwrite mod: Manage does nothing
  ModInfo::all.pop_back();
  w.profile.enabled.pop_back();
  w.tile("Overwrite")->action()->click();
  CHECK(w.ui.modList->m_actions.shown.size() == 1);
  // a profile with fewer mods than are loaded (while switching)
  w.profile.enabled.resize(2);
  w.core.model.appendRow(new QStandardItem("changed"));
  emit w.core.model.dataChanged(w.core.model.index(0, 0), w.core.model.index(0, 0));
  CHECK(w.waitFor("Active mods", "2 of 2"));
  // none: left as it is
  w.core.profile = nullptr;
  emit w.core.directoryStructureReady();
  QTest::qWait(400);
  CHECK(w.value("Active mods") == "2 of 2");
}

// many mods with slow conflicts: counted a piece at a time, all of them in the end
void countsInPieces()
{
  Window w("pieces");
  for (int i = 0; i < 12; ++i) {
    auto& m     = w.mod(QString::number(i), true);
    m.conflicts = 1;
    m.slow      = 5;
  }
  w.make();
  CHECK(w.waitFor("Active mods", "12 of 12"));
  CHECK(w.value("With conflicts") == "12 mods");
}

void overwrite()
{
  Window w("overwrite");
  w.make();
  auto* manage = w.tile("Overwrite")->action();
  const auto refresh = [&] {
    emit w.core.directoryStructureReady();
  };
  CHECK(w.waitFor("Overwrite", "Empty") && manage->isHidden());
  QDir().mkpath(w.core.overwrite + "/SKSE/Plugins");
  refresh();
  CHECK(w.waitFor("Overwrite", "Empty folders") && !manage->isHidden());
  kit::write(w.core.overwrite + "/SKSE/Plugins/a.log");
  refresh();
  CHECK(w.waitFor("Overwrite", "1 file") &&
        w.tile("Overwrite")->tone() == "caution");
  kit::write(w.core.overwrite + "/b.ini");
  emit w.core.profileChanged(nullptr, &w.profile);
  CHECK(w.waitFor("Overwrite", "2 files"));
  for (int i = 0; i < 1000; ++i) {
    kit::write(w.core.overwrite + "/many/" + QString::number(i));
  }
  refresh();
  CHECK(w.waitFor("Overwrite", "1000+ files"));
  // an older count never replaces a newer one
  QDir(w.core.overwrite).removeRecursively();
  refresh();
  w.core.overwrite += "-other";
  kit::write(w.core.overwrite + "/only");
  refresh();
  CHECK(w.waitFor("Overwrite", "1 file"));
  QTest::qWait(200);
  CHECK(w.value("Overwrite") == "1 file");
}

void touch(const QString& path, const QDateTime& when)
{
  kit::write(path);
  QFile f(path);
  if (f.open(QIODevice::ReadWrite)) {
    f.setFileTime(when, QFileDevice::FileModificationTime);
  }
}

void lastSaved()
{
  Window w("saves");
  w.make();
  CHECK(w.lastSaved().isEmpty());
  const QString saves = g_root + "/saves/saves";
  QDir().mkpath(saves);
  const auto use = [&](const QString& folder) {
    w.dash->setSavesDirectory([folder] {
      return folder.isEmpty() ? QDir(QString()) : QDir(folder);
    });
  };
  const auto says = [&](const QString& text) {
    return QTest::qWaitFor(
        [&] {
          return w.lastSaved() == text;
        },
        5000);
  };
  const QDate today = QDate::currentDate();
  const auto day    = [&](int ago) {
    return QDateTime(today.addDays(-ago), QTime(12, 0));
  };
  // a game without a saves folder: never the working folder's files
  use("");
  CHECK(w.lastSaved().isEmpty());
  use(saves);
  QTest::qWait(300);
  CHECK(w.lastSaved().isEmpty());
  // logs and settings beside the saves say nothing
  touch(saves + "/slot/old.ess", day(30));
  touch(saves + "/steam_autocloud.vdf", day(0));
  touch(saves + "/f4se.LOG", day(0));
  use(saves);
  CHECK(says("Last saved " + QLocale().toString(day(30).date(), QLocale::ShortFormat)));
  touch(saves + "/slot/a.ess", day(3));
  use(saves);
  CHECK(says("Last saved 3 days ago"));
  touch(saves + "/slot/b.ess", day(1));
  use(saves);
  CHECK(says("Last saved yesterday"));
  touch(saves + "/slot/c.ess", day(0));
  use(saves);
  CHECK(says("Last saved today at " +
             QLocale().toString(QTime(12, 0), QLocale::ShortFormat)));
  w.dash->retranslate();
  CHECK(says("Last saved today at " +
             QLocale().toString(QTime(12, 0), QLocale::ShortFormat)));

  // Elden Ring: only the saves its plugin lists
  w.game.m_short = "eldenring";
  w.game.saves   = {saves + "/slot/a.ess", saves + "/slot/old.ess"};
  use(saves);
  CHECK(w.game.listed == 1 && w.lastSaved() == "Last saved 3 days ago");
  w.game.throws = true;
  kit::logLines().clear();
  use(saves);
  CHECK(w.lastSaved().isEmpty() && kit::logHas("the saves can't be listed"));
}

void narrowWindow()
{
  Window w("narrow");
  touch(g_root + "/narrow/saves/a.ess", QDateTime::currentDateTime().addDays(-3));
  w.mod("one", true);
  w.make();
  w.dash->setSavesDirectory([] {
    return QDir(g_root + "/narrow/saves");
  });
  CHECK(w.waitFor("Active mods", "1 of 1"));
  QLabel* profile = nullptr;
  for (auto* l : w.window.findChildren<QLabel*>("fluentHeroLabel")) {
    if (l->text() == "Profile") {
      profile = l;
    }
  }
  CHECK(profile != nullptr);
  if (profile == nullptr) {
    return;
  }
  QTest::qWait(100);
  CHECK(!profile->isHidden() && !w.tile("Active mods")->isCompact());
  w.window.resize(500, 700);
  CHECK(QTest::qWaitFor(
      [&] {
        return profile->isHidden() && w.tile("Active mods")->isCompact();
      },
      3000));
  w.window.resize(1600, 700);
  CHECK(QTest::qWaitFor(
      [&] {
        return !profile->isHidden() && !w.tile("Active mods")->isCompact();
      },
      3000));
}

void quickRow()
{
  g_quick = true;
  {
    Window w("quick");
    w.mod("one", true);
    w.make();
    CHECK(g_bridges == 1 && w.window.findChild<QWidget*>("quickSummary") != nullptr);
    CHECK(w.window.findChild<QWidget*>("fluentStats")->isHidden());
    CHECK(w.waitFor("Active mods", "1 of 1"));
    CHECK(g_syncs > 0);
  }
  g_bridges   = 0;
  g_quickView = false;
  {
    Window w("noquick");
    w.make();
    CHECK(g_bridges == 0 &&
          !w.window.findChild<QWidget*>("fluentStats")->isHidden());
  }
  g_quick     = false;
  g_quickView = true;
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QLocale::setDefault(QLocale::c());
  kit::captureLog("fluentdashboard_test");
  g_root = kit::scratch("fluentdashboard");

  layout();
  counts();
  countsInPieces();
  overwrite();
  lastSaved();
  narrowWindow();
  quickRow();

  QThreadPool::globalInstance()->waitForDone();
  QDir(g_root).removeRecursively();
  return kit::finish("fluentdashboard_test");
}
