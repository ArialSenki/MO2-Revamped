// MO2 Revamped: tests for the guide (revampedguide.cpp) (not shipped): which topic it opens
// at, which game page it shows, the search, that every button asks for something the main
// window does (and every "Open this page" names a page Settings has), that web links open in
// the browser with the guide still open, and the main window's What's This texts.
// revampedguide.cpp is part of this source (the browser is a stand-in; fixtures\guide stands
// in for the main window's generated header). Offscreen. The argument is the source folder.
// Build and run: coverage.ps1 -Only organizer -OnlyTests revampedguide_test
#include "revampedguide.h"

#include "fluenticons.h"
#include "fluentnavigation.h"
#include "fluentpanels.h"
#include "revampedversion.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"

#include <utility.h>

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QTabWidget>
#include <QTest>
#include <QTimer>

namespace
{
QStringList g_browsed;
}

namespace MOBase::testshell
{
void Open(const QUrl& url)
{
  g_browsed << url.toString();
}
}  // namespace MOBase::testshell

#define shell testshell
#include "revampedguide.cpp"
#undef shell

namespace
{
// opens the guide and runs `body` inside it; the guide is closed afterwards if the body
// didn't close it
void guide(const QString& topic, const RevampedGuide::Action& action,
           const QString& game, std::function<void(QDialog*, QTabWidget*)> body)
{
  bool ran = false;
  QTimer::singleShot(0, qApp, [&] {
    auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (d == nullptr || d->objectName() != "RevampedGuideDialog") {
      kit::check(false, "the guide didn't open", __LINE__);
      if (d != nullptr) {
        d->reject();
      }
      return;
    }
    ran        = true;
    auto* tabs = d->findChild<QTabWidget*>("revampedGuideTabs");
    body(d, tabs);
    if (d->isVisible()) {
      d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Close)->click();
    }
  });
  RevampedGuide::show(nullptr, topic, action, game);
  CHECK(ran);
}

QString current(QTabWidget* tabs)
{
  return tabs->tabText(tabs->currentIndex());
}

QStringList names(QTabWidget* tabs)
{
  QStringList out;
  for (int i = 0; i < tabs->count(); ++i) {
    out << tabs->tabText(i);
  }
  return out;
}

QList<QPushButton*> rowButtons(QWidget* page)
{
  return page->findChildren<QPushButton*>("revampedGuideRowButton");
}

const QStringList GameTopics{"game-cyberpunk", "game-bg3",     "game-bethesda",
                             "game-witcher3",  "game-stardew", "game-valheim",
                             "game-eldenring"};

void topics()
{
  QString first, appearance, plugins, developer, settings;
  guide({}, {}, {}, [&](QDialog* d, QTabWidget* tabs) {
    CHECK(tabs->currentIndex() == 0 && current(tabs) == "First steps");
    first = current(tabs);
    CHECK(d->findChild<QListWidget*>("fluentNav")->count() == tabs->count());
    // no game page without a game
    for (const QString name : {"Cyberpunk 2077", "Valheim", "Bethesda games"}) {
      CHECK(!names(tabs).contains(name));
    }
    // without a window to act on, only the web links have buttons
    for (auto* b : rowButtons(d)) {
      CHECK(b->text() == "Open the issue tracker");
    }
    CHECK(!rowButtons(d).isEmpty());
  });
  // opened from a Settings page: that page's topic
  const std::pair<const char*, const char*> pages[] = {
      {"settings:themeTab", "Appearance"},     {"settings:pluginsTab", "Plugins"},
      {"settings:developerTab", "Developer mode"},
      {"settings:generalTab", "Settings"},     {"settings:nexusTab", "Settings"},
      {"settings:", "Settings"},               {"no-such-topic", "First steps"},
      {"profiles", "Profiles"}};
  for (const auto& [topic, shown] : pages) {
    guide(topic, {}, {}, [&](QDialog*, QTabWidget* tabs) {
      CHECK(current(tabs).startsWith(shown));
      if (!current(tabs).startsWith(shown)) {
        std::printf("%s showed %s\n", topic, qPrintable(current(tabs)));
      }
    });
  }
}

void games()
{
  const std::pair<const char*, const char*> known[] = {
      {"cyberpunk2077", "game-cyberpunk"}, {"baldursgate3", "game-bg3"},
      {"witcher3", "game-witcher3"},       {"stardewvalley", "game-stardew"},
      {"valheim", "game-valheim"},         {"eldenring", "game-eldenring"},
      {"Nightreign", "game-eldenring"},    {"SkyrimSE", "game-bethesda"},
      {"skyrim", "game-bethesda"},         {"skyrimvr", "game-bethesda"},
      {"fallout4", "game-bethesda"},       {"fallout4vr", "game-bethesda"},
      {"fallout3", "game-bethesda"},       {"falloutnv", "game-bethesda"},
      {"ttw", "game-bethesda"},            {"oblivion", "game-bethesda"},
      {"morrowind", "game-bethesda"},      {"starfield", "game-bethesda"},
      {"enderal", "game-bethesda"},        {"enderalse", "game-bethesda"},
      {"nehrim", "game-bethesda"},         {"darkestdungeon", ""}};
  struct Game : uitest::FakeGame
  {
    QString m_short;
    QString gameShortName() const override { return m_short; }
  } game;
  for (const auto& [shortName, topic] : known) {
    game.m_short = shortName;
    CHECK(RevampedGuide::gameTopic(&game) == topic);
  }
  CHECK(RevampedGuide::gameTopic(nullptr).isEmpty());

  int count = -1;
  guide({}, {}, {}, [&](QDialog*, QTabWidget* tabs) {
    count = tabs->count();
  });
  // each game's own page, and only that one
  for (const QString& topic : GameTopics) {
    guide(topic, {}, topic, [&](QDialog*, QTabWidget* tabs) {
      CHECK(tabs->count() == count + 1);
      CHECK(tabs->currentIndex() == tabs->count() - 1);
    });
  }
}

// every button asks for something MO2 does: the actions the main window handles, a page of
// Settings that exists, or a web page
void buttons(const QString& source)
{
  QFile file(source + "/modorganizer/src/settingsdialog.ui");
  CHECK(file.open(QIODevice::ReadOnly));
  const QString ui = QString::fromUtf8(file.readAll());
  const QSet<QString> handled{"instances", "install",   "profiles",  "executables",
                              "collections", "wabbajack", "bugreport", "game-guide"};
  QSet<QString> asked;
  QStringList links;
  for (const QString& game : GameTopics) {
    int topics = 0;
    guide({}, [](const QString&) {}, game, [&](QDialog*, QTabWidget* tabs) {
      topics = tabs->count();
    });
    for (int t = 0; t < topics; ++t) {
      // each button of the topic, one opening of the guide each
      for (int n = 0;; ++n) {
        QString got;
        bool there   = false;
        bool stayed  = false;
        int calls    = 0;
        const int web = g_browsed.size();
        guide(
            {},
            [&](const QString& id) {
              got = id;
              ++calls;
              // asked once the guide has closed
              CHECK(QApplication::activeModalWidget() == nullptr);
            },
            game, [&](QDialog* d, QTabWidget* tabs) {
              tabs->setCurrentIndex(t);
              const auto found = rowButtons(tabs->widget(t));
              if (n >= found.size()) {
                return;
              }
              there = true;
              CHECK(found[n]->accessibleName().startsWith(found[n]->text() + ": "));
              CHECK(!found[n]->icon().isNull());
              found[n]->click();
              stayed = d->isVisible();
            });
        if (!there) {
          break;
        }
        if (g_browsed.size() > web) {
          // a link: opened at once, the guide stays
          CHECK(stayed && calls == 0);
          links << g_browsed.last();
        } else {
          CHECK(!stayed && calls == 1);
          asked << got;
        }
      }
    }
  }
  for (const QString& id : asked) {
    if (id.startsWith("settings:")) {
      CHECK(ui.contains("name=\"" + id.mid(9) + "\""));
    } else {
      CHECK(handled.contains(id));
    }
  }
  CHECK(asked.contains("settings:nexusTab") && asked.contains("instances") &&
        asked.contains("game-guide") && asked.size() > 8);
  CHECK(!links.isEmpty());
  for (const QString& link : links) {
    CHECK(link.startsWith("https://"));
  }
}

// the guide names the buttons the Nexus page has in this build
void nexusButtonsNamed()
{
  guide({}, {}, {}, [&](QDialog*, QTabWidget* tabs) {
    QString text;
    for (auto* l : tabs->widget(0)->findChildren<QLabel*>("fluentSettingDescription")) {
      if (l->text().contains("Mod manager download")) {
        text = l->text();
      }
    }
    CHECK(text.contains("Enter API key manually"));
    // without a registered application there is no "Connect to Nexus" button
    CHECK(text.contains("Connect to Nexus") ==
          !QStringLiteral(MO2R_NEXUS_SSO_SLUG).isEmpty());
  });
}

// Both routes to the report need a warning, even when the user skipped
// the Diagnostics page. Match the label next to the button, not another topic.
void reportWarnings()
{
  guide("help", [](const QString&) {}, {}, [&](QDialog*, QTabWidget* tabs) {
    CHECK(current(tabs) == "Getting help");
    for (QWidget* page : {tabs->widget(0), tabs->currentWidget()}) {
      int reports = 0;
      for (auto* button : rowButtons(page)) {
        if (button->text() != "Create bug report") {
          continue;
        }
        ++reports;
        auto* description = button->parentWidget()->findChild<QLabel*>("fluentSettingDescription");
        CHECK(description != nullptr);
        if (description) {
          const QString text = description->text();
          CHECK(text.contains("Check each file for private information before sharing."));
          CHECK(!text.contains("without your private data") && !text.contains("without your user name"));
          if (page == tabs->currentWidget()) {
            CHECK(text.contains("ZIP") && text.contains("copy the summary"));
          }
        }
      }
      CHECK(reports == 1);
    }
  });
}

void search()
{
  guide("profiles", {}, "game-cyberpunk", [&](QDialog* d, QTabWidget* tabs) {
    auto* edit = d->findChild<QLineEdit*>("revampedGuideSearch");
    CHECK(d->focusWidget() == edit);
    auto* nav = d->findChild<QListWidget*>("fluentNav");
    // a word of one row only: its topic is shown, the others dimmed
    edit->setText("  redscript ");
    CHECK(current(tabs) == "Cyberpunk 2077");
    int enabled = 0;
    for (int i = 0; i < tabs->count(); ++i) {
      enabled += tabs->isTabEnabled(i) ? 1 : 0;
      CHECK(bool(nav->item(i)->flags() & Qt::ItemIsEnabled) == tabs->isTabEnabled(i));
    }
    CHECK(enabled == 1);
    // a page that mentions it stays where it is
    edit->setText("profile");
    CHECK(current(tabs) == "Cyberpunk 2077" || tabs->isTabEnabled(tabs->currentIndex()));
    // nothing: all dimmed, the page stays
    const int at = tabs->currentIndex();
    edit->setText("qqqqq");
    CHECK(tabs->currentIndex() == at);
    edit->clear();
    for (int i = 0; i < tabs->count(); ++i) {
      CHECK(tabs->isTabEnabled(i));
    }
    // from a page that doesn't mention it, the first one that does is shown
    tabs->setCurrentIndex(0);
    CHECK(current(tabs) != "Cyberpunk 2077");
    edit->setText("redscript");
    CHECK(current(tabs) == "Cyberpunk 2077");
    edit->setText("qqqqq");
    edit->setText("redscript");
    CHECK(current(tabs) == "Cyberpunk 2077");
    edit->clear();
  });
}

// a page's buttons have one width
void sameWidth()
{
  guide({}, [](const QString&) {}, {}, [&](QDialog*, QTabWidget* tabs) {
    QTest::qWait(30);
    const auto found = rowButtons(tabs->widget(0));
    CHECK(found.size() > 1);
    for (auto* b : found) {
      CHECK(b->width() == found.first()->width());
    }
  });
}

void whatsThis()
{
  QObject owner;
  QWidget tabs, log;
  Ui::MainWindow ui{};
  QAction** actions[] = {&ui.actionChange_Game, &ui.actionInstallMod,
                         &ui.actionNexus,       &ui.actionAdd_Profile,
                         &ui.action_Refresh,    &ui.actionModify_Executables,
                         &ui.actionTool,        &ui.actionSettings,
                         &ui.actionEndorseMO};
  for (QAction** a : actions) {
    *a = new QAction(&owner);
  }
  ui.tabWidget = &tabs;
  ui.logDock   = &log;
  RevampedGuide::applyWhatsThis(&ui);
  QSet<QString> texts;
  for (QAction** a : actions) {
    CHECK(!(*a)->whatsThis().isEmpty());
    texts << (*a)->whatsThis();
  }
  CHECK(texts.size() == 9);
  CHECK(!tabs.whatsThis().isEmpty() && !log.whatsThis().isEmpty());
  CHECK(log.whatsThis().contains("Create bug report"));
  CHECK(log.whatsThis().contains("Check each file for private information before sharing."));
  CHECK(!log.whatsThis().contains("without your private data"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("revampedguide_test");
  QString source;
  for (int i = 1; i + 1 < argc; ++i) {
    if (QString(argv[i]) == "--source") {
      source = QString::fromLocal8Bit(argv[i + 1]);
    }
  }

  topics();
  games();
  buttons(source);
  nexusButtonsNamed();
  reportWarnings();
  search();
  sameWidth();
  whatsThis();

  return kit::finish("revampedguide_test");
}
