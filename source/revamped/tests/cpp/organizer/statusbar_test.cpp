// MO2 Revamped: tests for the status bar (statusbar.cpp) (not shipped): the game, instance and
// profile line, the loading text and bar, the Nexus request counter in each state, and the
// Notifications and Update items as buttons (mouse, keyboard, screen readers, a new icon or
// text) and the window's margin when the bar is hidden. statusbar.cpp is part of this source,
// with stand-ins for the core, the instances, the settings and the main window
// (fixtures\statusbar). Offscreen.
// Build and run: coverage.ps1 -Only organizer -OnlyTests statusbar_test
#include "statusbar.h"

#include "apiuseraccount.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_mainwindow.h"

#include <QAccessible>
#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QSignalSpy>
#include <QTest>
#include <QVBoxLayout>

#include <memory>

// ---- the stand-ins for the program

#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define NEXUSINTERFACE_H
#define ORGANIZERCORE_H
#define SETTINGS_H

#ifdef interface
#undef interface
#endif

class InterfaceSettings
{
public:
  bool hide = false;
  bool hideAPICounter() const { return hide; }
};

class Settings
{
public:
  InterfaceSettings m_interface;
  const InterfaceSettings& interface() const { return m_interface; }
};

class FakeGame
{
public:
  QString displayGameName() const { return "Skyrim Special Edition"; }
};

class OrganizerCore
{
public:
  FakeGame* game = nullptr;
  QString profile;
  FakeGame* managedGame() const { return game; }
  QString profileName() const { return profile; }
};

class Instance
{
public:
  QString name;
  QString displayName() const { return name; }
};

class InstanceManager
{
public:
  // empty: no current instance
  QString current;
  static InstanceManager& singleton()
  {
    static InstanceManager manager;
    return manager;
  }
  std::unique_ptr<Instance> currentInstance() const
  {
    if (current.isEmpty()) {
      return nullptr;
    }
    return std::make_unique<Instance>(Instance{current});
  }
};

#include "statusbar.cpp"

namespace
{
// a main window as far as the status bar knows it
struct Window
{
  QWidget top;
  QWidget central{&top};
  QAction notifications{"&Notifications...", &top};
  QAction update{"Up&&date", &top};
  Ui::MainWindow ui;
  Settings settings;
  StatusBar* bar = nullptr;

  Window()
  {
    auto* layout = new QVBoxLayout(&central);
    layout->setContentsMargins(6, 7, 8, 9);
    QPixmap red(16, 16);
    red.fill(Qt::red);
    notifications.setIcon(QIcon(red));
    notifications.setToolTip("Things to look at");
    update.setIcon(QIcon(red));
    update.setToolTip("An update is there");
    ui.centralWidget       = &central;
    ui.actionNotifications = &notifications;
    ui.actionUpdate        = &update;

    auto* outer = new QVBoxLayout(&top);
    outer->addWidget(&central);
    bar = new StatusBar(&top);
    outer->addWidget(bar);
    top.resize(900, 200);
  }
  // hidden and the bar gone while the form it reads is still there
  ~Window()
  {
    top.hide();
    delete bar;
  }
  void setup() { bar->setup(&ui, settings); }

  QLabel* api() const { return bar->findChild<QLabel*>("apistats"); }
  QLabel* loadingText() const { return bar->findChild<QLabel*>("statusLoadingText"); }
  QProgressBar* loadingBar() const
  {
    return bar->findChild<QProgressBar*>("statusLoadingBar");
  }
  FluentPanels::ElidedLabel* normal() const
  {
    for (auto* l : bar->findChildren<QLabel*>()) {
      if (auto* e = dynamic_cast<FluentPanels::ElidedLabel*>(l)) {
        return e;
      }
    }
    return nullptr;
  }
  // the Notifications item, then the Update item ("Deployed" has a name)
  StatusBarAction* item(int i) const
  {
    QList<StatusBarAction*> items;
    for (auto* a : bar->findChildren<StatusBarAction*>()) {
      if (a->objectName() != "statusDeployed") {
        items.append(a);
      }
    }
    return items.value(i);
  }
};

QString textOf(StatusBarAction* item)
{
  return item->findChildren<QLabel*>().value(1)->text();
}

APIUserAccount account(APIUserAccountTypes type, int daily, int hourly)
{
  APILimits limits;
  limits.maxDailyRequests        = 20000;
  limits.remainingDailyRequests  = daily;
  limits.maxHourlyRequests       = 500;
  limits.remainingHourlyRequests = hourly;
  APIUserAccount a;
  a.type(type).limits(limits);
  return a;
}

void testSetup()
{
  Window w;
  // before the window set it up, there is no item to show
  w.bar->setNotifications(true);

  w.setup();
  CHECK(w.item(0) != nullptr && w.item(1) != nullptr);
  CHECK(w.item(0)->isHidden() && w.item(1)->isHidden());
  CHECK(w.loadingText()->parentWidget()->isHidden());
  CHECK(!w.normal()->isHidden());
  CHECK(w.loadingBar()->size() == QSize(160, 3));
  CHECK(!w.loadingBar()->isTextVisible());
  CHECK(!w.api()->isHidden());
  CHECK(w.api()->text() == "Nexus: not signed in");
  CHECK(w.api()->property("apiState").toString() == "offline");

  // the setting hides the counter, and brings it back
  w.settings.m_interface.hide = true;
  w.bar->checkSettings(w.settings);
  CHECK(w.api()->isHidden());
  w.settings.m_interface.hide = false;
  w.bar->checkSettings(w.settings);
  CHECK(!w.api()->isHidden());
}

void testProgress()
{
  Window w;
  w.setup();
  QWidget* loading = w.loadingText()->parentWidget();
  for (int percent : {0, 42, 99}) {
    w.bar->setProgress(percent);
    const QString text = QString::fromUtf8("Loading files\xE2\x80\xA6 %1%").arg(percent);
    CHECK(!loading->isHidden() && w.normal()->isHidden());
    CHECK(w.loadingText()->text() == text);
    CHECK(w.loadingBar()->value() == percent);
    CHECK(w.loadingBar()->toolTip() == text);
  }
  for (int percent : {100, -1, 150}) {
    w.bar->setProgress(50);
    w.bar->setProgress(percent);
    CHECK(loading->isHidden() && !w.normal()->isHidden());
  }
}

void testMessage()
{
  Window w;
  w.setup();
  OrganizerCore core;
  core.profile = "Default";
  InstanceManager::singleton().current.clear();
  w.bar->updateNormalMessage(core);
  CHECK(w.normal()->fullText() == "Unknown game - ? - Default");

  FakeGame game;
  core.game = &game;
  InstanceManager::singleton().current = "My instance";
  w.bar->updateNormalMessage(core);
  CHECK(w.normal()->fullText() == "Skyrim Special Edition - My instance - Default");
}

void testApi()
{
  Window w;
  w.setup();
  APIStats stats;
  stats.requestsQueued = 3;

  using T = APIUserAccountTypes;
  w.bar->setAPI(stats, account(T::Premium, 19000, 400));
  CHECK(w.api()->text() == "Nexus API: 19000 left today");
  CHECK(w.api()->property("apiState").toString() == "healthy");
  CHECK(w.api()->toolTip().startsWith(
      "Queued requests: 3\nRemaining today: 19000\nRemaining this hour: 400\n\n"));
  CHECK(w.api()->toolTip().contains("a number of requests per day and per hour"));

  w.bar->setAPI(stats, account(T::Regular, 501, 100));
  CHECK(w.api()->property("apiState").toString() == "healthy");
  w.bar->setAPI(stats, account(T::Regular, 500, 100));
  CHECK(w.api()->property("apiState").toString() == "warning");
  w.bar->setAPI(stats, account(T::Regular, 201, 100));
  CHECK(w.api()->property("apiState").toString() == "warning");
  w.bar->setAPI(stats, account(T::Regular, 200, 100));
  CHECK(w.api()->property("apiState").toString() == "low");

  // the day's requests used up: the hour's are what is left
  w.bar->setAPI(stats, account(T::Regular, 0, 350));
  CHECK(w.api()->text() == "Nexus API: 350 left this hour");
  CHECK(w.api()->property("apiState").toString() == "warning");

  w.bar->setAPI(stats, APIUserAccount());
  CHECK(w.api()->text() == "Nexus: not signed in");
  CHECK(w.api()->toolTip() == "Sign in to Nexus Mods in Settings to check for updates.");
  CHECK(w.api()->property("apiState").toString() == "offline");
  CHECK(w.api()->autoFillBackground());
}

void testItems()
{
  Window w;
  w.setup();
  StatusBarAction* notifications = w.item(0);
  StatusBarAction* update        = w.item(1);

  w.bar->setNotifications(true);
  CHECK(!notifications->isHidden() && update->isHidden());
  CHECK(textOf(notifications) == "Notifications");
  CHECK(notifications->toolTip() == "Things to look at");
  CHECK(notifications->accessibleName() == "Notifications");
  CHECK(notifications->accessibleDescription() == "Things to look at");
  CHECK(!notifications->findChildren<QLabel*>().value(0)->pixmap().isNull());
  CHECK(notifications->cursor().shape() == Qt::PointingHandCursor);
  CHECK(notifications->focusPolicy() == Qt::TabFocus);

  w.bar->setUpdateAvailable(true);
  CHECK(!update->isHidden());
  CHECK(textOf(update) == "Up&date");

  // a new text or icon of the action is shown while the item is
  w.notifications.setText("Save && &Quit...");
  CHECK(textOf(notifications) == "Save & Quit");
  w.bar->setNotifications(false);
  CHECK(notifications->isHidden());
  w.notifications.setText("Later");
  CHECK(notifications->isHidden());
  CHECK(textOf(notifications) == "Save & Quit");
  w.bar->setNotifications(true);
  CHECK(textOf(notifications) == "Later");

  // moved to a screen with another scale, it is drawn again
  w.notifications.blockSignals(true);
  w.notifications.setText("Scaled");
  w.notifications.blockSignals(false);
  CHECK(textOf(notifications) == "Later");
  QEvent scale(QEvent::DevicePixelRatioChange);
  QApplication::sendEvent(notifications, &scale);
  CHECK(textOf(notifications) == "Scaled");
  w.bar->setNotifications(false);
  QApplication::sendEvent(notifications, &scale);
  CHECK(notifications->isHidden());
}

// "Deployed" while a real deployment is in place; a click runs its action
void testDeployed()
{
  Window w;
  w.bar->setDeployed(true);  // before setup: nothing to show yet
  w.setup();
  StatusBarAction* deployed = w.bar->findChild<StatusBarAction*>("statusDeployed");
  CHECK(deployed != nullptr && deployed != w.item(0) && deployed != w.item(1));
  CHECK(deployed->isHidden());
  QAction* giveBack = w.bar->giveBackAction();
  CHECK(giveBack != nullptr);
  w.bar->setDeployed(true);
  CHECK(!deployed->isHidden());
  CHECK(textOf(deployed) == "Deployed");
  CHECK(deployed->toolTip().contains("give them back now"));
  CHECK(!deployed->findChildren<QLabel*>().value(0)->pixmap().isNull());
  QSignalSpy triggered(giveBack, &QAction::triggered);
  deployed->trigger();
  CHECK(triggered.count() == 1);
  w.bar->setDeployed(false);
  CHECK(deployed->isHidden());
}

// whether the key was taken
bool key(QWidget* w, int code, Qt::KeyboardModifiers modifiers = {}, bool repeat = false)
{
  QKeyEvent e(QEvent::KeyPress, code, modifiers, {}, repeat);
  e.setAccepted(false);
  QApplication::sendEvent(w, &e);
  return e.isAccepted();
}

void testButtons()
{
  Window w;
  w.setup();
  w.bar->setNotifications(true);
  w.bar->setUpdateAvailable(true);
  w.top.show();
  QCoreApplication::processEvents();
  StatusBarAction* item = w.item(0);
  QSignalSpy triggered(&w.notifications, &QAction::triggered);
  QSignalSpy updated(&w.update, &QAction::triggered);

  // one left click
  QTest::mouseClick(item, Qt::LeftButton);
  CHECK(triggered.count() == 1);
  QTest::mouseClick(w.item(1), Qt::LeftButton);
  CHECK(updated.count() == 1);
  QTest::mouseClick(item, Qt::RightButton);
  QTest::mousePress(item, Qt::LeftButton);
  QTest::mouseRelease(item, Qt::LeftButton, {}, QPoint(item->width() + 30, 3));
  CHECK(triggered.count() == 1);

  // Enter, the keypad's too, and Space
  CHECK(key(item, Qt::Key_Return));
  CHECK(key(item, Qt::Key_Enter, Qt::KeypadModifier));
  CHECK(key(item, Qt::Key_Space));
  CHECK(triggered.count() == 4);
  // held down, once
  CHECK(key(item, Qt::Key_Return, {}, true));
  CHECK(triggered.count() == 4);
  // other keys and shortcuts are left to the window
  CHECK(!key(item, Qt::Key_Return, Qt::ControlModifier));
  CHECK(!key(item, Qt::Key_A));
  CHECK(triggered.count() == 4);

  // a disabled action is not run
  w.notifications.setEnabled(false);
  item->trigger();
  CHECK(triggered.count() == 4);
  w.notifications.setEnabled(true);

  // screen readers see a button and can press it
  QAccessibleInterface* a = QAccessible::queryAccessibleInterface(item);
  CHECK(a != nullptr && a->role() == QAccessible::Button);
  CHECK(a->text(QAccessible::Name) == textOf(item));
  QAccessibleActionInterface* actions = a->actionInterface();
  CHECK(actions != nullptr &&
        actions->actionNames() == QStringList{QAccessibleActionInterface::pressAction()});
  actions->doAction(QAccessibleActionInterface::pressAction());
  CHECK(triggered.count() == 5);
  actions->doAction(QAccessibleActionInterface::toggleAction());
  CHECK(triggered.count() == 5);
  // only these items
  QAccessibleInterface* other = QAccessible::queryAccessibleInterface(w.api());
  CHECK(other != nullptr && other->role() != QAccessible::Button);
  CHECK(statusBarActionAccessible("StatusBarAction", nullptr) == nullptr);
  CHECK(statusBarActionAccessible("StatusBarAction", &w.notifications) == nullptr);

  // the keyboard focus shows
  item->clearFocus();
  const QImage plain = item->grab().toImage();
  w.top.activateWindow();
  item->setFocus(Qt::TabFocusReason);
  QCoreApplication::processEvents();
  CHECK(item->hasFocus());
  CHECK(item->grab().toImage() != plain);
}

void testMargins()
{
  Window w;
  w.setup();
  QLayout* layout = w.central.layout();
  w.top.show();
  QCoreApplication::processEvents();
  // the bar is below: no margin of its own at the bottom
  CHECK(layout->contentsMargins() == QMargins(6, 7, 8, 0));
  w.bar->hide();
  CHECK(layout->contentsMargins() == QMargins(6, 7, 8, 7));
  w.bar->show();
  CHECK(layout->contentsMargins() == QMargins(6, 7, 8, 0));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("statusbar_test");

  testSetup();
  testProgress();
  testMessage();
  testApi();
  testItems();
  testDeployed();
  testButtons();
  testMargins();

  return kit::finish("statusbar_test");
}
