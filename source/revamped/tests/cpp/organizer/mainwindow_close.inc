// MO2 Revamped: the main window's tests of showing and closing it, what plugins ask of it
// and the saved layout (not shipped). Part of mainwindow_test.cpp, after
// mainwindow_window.inc, whose helpers it uses.

// =============================================================================
// showing the window

void firstShow()
{
  World w("show");
  addProgram(w, "Game");
  MainWindow& win = w.open();
  auto* group     = child<QComboBox>(win, "groupCombo");
  group->setCurrentIndex(1);
  w.settings->widgets().saveIndex(group);
  group->setCurrentIndex(0);
  mw::calls.clear();
  CHECK(!mw::called("plugins started"));
  win.show();
  CHECK(mw::called("modlist filters"));
  CHECK(mw::called("modlist restore"));
  CHECK(mw::called("plugins started"));
  CHECK(group->currentIndex() == 1);
  CHECK(win.focusWidget() == &win || win.focusWidget() == nullptr);
  // a window of its own size the first time
  CHECK(win.size() == QSize(1300, 800));
  // the helper for nxm:// links starts once the window is up
  CHECK(mw::count("shell ") == 0);
  CHECK(mw::count("wabbajack notice") == 0);
  waitFor([] { return mw::count("shell ") > 0; }, 1500);
  CHECK(mw::count("shell ") == 1);
  CHECK(mw::count("wabbajack notice") == 1);
  // the log folded to its line, as nothing says it was left open
  auto* logBar = static_cast<LogDockTitleBar*>(
      child<QDockWidget>(win, "logDock")->titleBarWidget());
  CHECK(!logBar->isExpanded());
  const auto saved = [&](const char* key) {
    return QSettings(w.settings->filename(), QSettings::IniFormat)
        .value(QString("Settings/") + key);
  };
  logBar->setExpanded(true);
  CHECK(saved("fluent_v4_log_expanded").toBool());
  QTest::qWait(400);
  logBar->setExpanded(false);
  CHECK(!saved("fluent_v4_log_expanded").toBool());
  CHECK(saved("fluent_v4_log_height").toInt() >= 175);
  logBar->setExpanded(true);
  QTest::qWait(400);

  // shown again: nothing of that is repeated
  win.hide();
  mw::calls.clear();
  win.show();
  QTest::qWait(400);
  CHECK(mw::count("plugins started") == 0);
  CHECK(mw::count("modlist restore") == 0);
  CHECK(mw::count("shell ") == 0);

  // left open, it opens so; a Nolvus instance keeps the nxm:// handler it has
  win.close();
  w.window.reset();
  Nolvus::keepsNxmHandler = true;
  mw::calls.clear();
  kit::logLines().clear();
  MainWindow& again = w.open();
  again.show();
  QTest::qWait(450);
  CHECK(static_cast<LogDockTitleBar*>(
            child<QDockWidget>(again, "logDock")->titleBarWidget())
            ->isExpanded());
  CHECK(mw::count("shell ") == 0);
  CHECK(kit::logHas("not registering for nxm:// links"));
  Nolvus::keepsNxmHandler = false;
}

// =============================================================================
// closing

void closing()
{
  World w("closing");
  MainWindow& win = w.open();
  // a window not on screen saves nothing
  mw::calls.clear();
  QCloseEvent hidden;
  QApplication::sendEvent(&win, &hidden);
  CHECK(!hidden.isAccepted());
  CHECK(mw::count("data tab save") == 0);
  win.show();
  QTest::qWait(40);
  // the X: saved, and MO2 asked to exit; the window stays until that is certain
  mw::calls.clear();
  CHECK(!win.close());
  CHECK(win.isVisible());
  CHECK(mw::count("data tab save") == 1);
  CHECK(mw::count("modlist save") == 1);
  CHECK(mw::called(QString("exit %1").arg(ExitFlags(Exit::Normal).toInt())));
  // again while it exits: nothing more
  mw::exiting = true;
  mw::calls.clear();
  CHECK(!win.close());
  CHECK(mw::count("exit ") == 0);
  mw::exiting = false;
  // while the interface is locked behind a running program: without asking
  UILocker::instance().isLocked = true;
  mw::calls.clear();
  CHECK(!win.close());
  CHECK(mw::called(QString("exit %1").arg(ExitFlags(Exit::Force).toInt())));
  CHECK(win.isVisible());
  UILocker::instance().isLocked = false;
  // once everything is saved and confirmed
  mw::canCloseNow = true;
  mw::calls.clear();
  CHECK(win.close());
  CHECK(!win.isVisible());
  CHECK(mw::count("exit ") == 0);
  mw::canCloseNow = false;
}

void exitQuestions()
{
  World w("exit");
  MainWindow& win = w.open();
  win.show();
  QTest::qWait(40);
  // nothing in the way: the programs MO2 started are waited for
  mw::calls.clear();
  CHECK(win.canExit());
  CHECK(mw::called("wait processes"));
  CHECK(win.cursor().shape() == Qt::WaitCursor);
  win.unsetCursor();
  w.core->waitAnswer = ProcessRunner::Cancelled;
  CHECK(!win.canExit());
  CHECK(win.cursor().shape() != Qt::WaitCursor);
  w.core->waitAnswer = ProcessRunner::Completed;

  const auto answering = [&](QMessageBox::StandardButton button, const QString& text) {
    return std::make_unique<OnDialog>([button, text](QDialog* d) {
      auto* box = qobject_cast<QMessageBox*>(d);
      CHECK(box != nullptr && box->text().contains(text));
      if (box != nullptr) {
        box->button(button)->click();
      }
    });
  };
  // downloads in progress
  w.core->downloads.inProgress = true;
  mw::calls.clear();
  {
    auto on = answering(QMessageBox::Cancel, "downloads in progress");
    CHECK(!win.canExit());
    CHECK(on->seen == 1);
    CHECK(mw::count("downloads paused") == 0);
    CHECK(mw::count("wait processes") == 0);
  }
  {
    auto on = answering(QMessageBox::Yes, "downloads in progress");
    CHECK(win.canExit());
    CHECK(on->seen == 1);
    CHECK(mw::count("downloads paused") == 1);
  }
  w.core->downloads.inProgress = false;
  // a mod being installed
  w.core->installer.running = true;
  mw::calls.clear();
  {
    auto on = answering(QMessageBox::Ok, "A mod is being installed");
    CHECK(!win.canExit());
    CHECK(on->seen == 1);
    CHECK(mw::count("wait processes") == 0);
  }
  w.core->installer.running = false;
  // a collection at work
  w.core->collectionHandler(
      "https://www.nexusmods.com/games/skyrimspecialedition/collections/abc123");
  QTest::qWait(30);
  auto* collection = win.findChild<CollectionDialog*>();
  CHECK(collection != nullptr);
  if (collection != nullptr) {
    CHECK(win.canExit());
    collection->waiting = true;
    auto on             = answering(QMessageBox::Ok, "A mod is being installed");
    CHECK(!win.canExit());
    CHECK(on->seen == 1);
    collection->waiting = false;
  }
  // a Wabbajack list being installed stops when the user says
  w.core->wabbajackHandler(w.root + "/list.wabbajack");
  QTest::qWait(30);
  auto* list = win.findChild<WabbajackDialog*>();
  CHECK(list != nullptr);
  if (list != nullptr) {
    CHECK(win.canExit());
    list->installing = true;
    mw::calls.clear();
    {
      auto on = answering(QMessageBox::Cancel, "A Wabbajack list is being installed");
      CHECK(!win.canExit());
      CHECK(on->seen == 1);
      CHECK(mw::count("wabbajack stopped") == 0);
    }
    {
      auto on = answering(QMessageBox::Yes, "A Wabbajack list is being installed");
      CHECK(win.canExit());
      CHECK(on->seen == 1);
      CHECK(mw::count("wabbajack stopped") == 1);
    }
    // the install goes on while quitting can still be refused: by the question about
    // the downloads, by a mod being installed or by the wait for the running programs
    // canExit() while two questions come: the list's (Yes), then `second`
    int seen        = 0;
    const auto both = [&](const QString& second, QMessageBox::StandardButton button) {
      seen = 0;
      QTimer answers;
      QPointer<QDialog> last;
      QObject::connect(&answers, &QTimer::timeout, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (box == nullptr || box == last) {
          return;
        }
        last = box;
        ++seen;
        if (box->text().contains("A Wabbajack list is being installed")) {
          box->button(QMessageBox::Yes)->click();
        } else {
          CHECK(box->text().contains(second));
          box->button(button)->click();
        }
      });
      answers.start(15);
      return win.canExit();
    };
    w.core->downloads.inProgress = true;
    mw::calls.clear();
    CHECK(!both("downloads in progress", QMessageBox::Cancel));
    CHECK(seen == 2);
    CHECK(mw::count("wabbajack stopped") == 0);
    w.core->downloads.inProgress = false;
    w.core->installer.running    = true;
    mw::calls.clear();
    CHECK(!both("A mod is being installed", QMessageBox::Ok));
    CHECK(seen == 2);
    CHECK(mw::count("wabbajack stopped") == 0);
    w.core->installer.running = false;
    w.core->waitAnswer        = ProcessRunner::Cancelled;
    mw::calls.clear();
    {
      auto on = answering(QMessageBox::Yes, "A Wabbajack list is being installed");
      CHECK(!win.canExit());
      CHECK(on->seen == 1);
      CHECK(mw::count("wabbajack stopped") == 0);
    }
    w.core->waitAnswer = ProcessRunner::Completed;
    // quitting for good: stopped once, after everything else was answered
    w.core->downloads.inProgress = true;
    mw::calls.clear();
    CHECK(both("downloads in progress", QMessageBox::Yes));
    CHECK(seen == 2);
    CHECK(mw::count("wabbajack stopped") == 1);
    // The final refresh drains pending profile changes after the install stops.
    // The process wait can still refuse the exit, so it must run before either.
    const auto stopped = mw::calls.indexOf("wabbajack stopped");
    CHECK(mw::called("wait processes") && mw::calls.indexOf("wait processes") < stopped);
    CHECK(mw::calls.indexOf("wait refresh") > stopped);
    w.core->downloads.inProgress = false;
  }
}

// what plugins ask of the window
void pluginRequests()
{
  World w("requests");
  MainWindow& win = w.open();
  CHECK(win.mainWindow() == &win);
  // a restart that can't start now is said
  mw::exitAnswer = true;
  mw::calls.clear();
  CHECK(invoke(win, "requestRestartFromPlugin"));
  CHECK(mw::called(QString("exit %1").arg(ExitFlags(Exit::Restart).toInt())));
  mw::exitAnswer = false;
  {
    OnDialog on([](QDialog* d) {
      CHECK(d->windowTitle() == "Restart not started");
    });
    CHECK(invoke(win, "requestRestartFromPlugin"));
    CHECK(on.seen == 1);
  }
  // the profile loaded again
  const auto reload = [&] {
    bool done = false;
    CHECK(QMetaObject::invokeMethod(&win, "reloadProfileFromPlugin",
                                    Qt::DirectConnection, Q_RETURN_ARG(bool, done)));
    return done;
  };
  auto saves = std::make_shared<FakeLocalSaves>();
  w.plugins.gameFeatures().features.push_back(saves);
  mw::calls.clear();
  CHECK(reload());
  CHECK(mw::count("save lists") == 1);
  CHECK(mw::called("profile Default 1"));
  CHECK(mw::called("refresh 1"));
  CHECK(mw::called("modlist count"));
  CHECK(mw::called("pluginlist count"));
  CHECK(mw::called("statusbar message"));
  CHECK(saves->prepared == 1);
  CHECK(mw::count("saves refresh") == 1);
  saves->changed = true;
  mw::calls.clear();
  CHECK(reload());
  CHECK(mw::count("saves refresh") == 2);
  w.core->profile = nullptr;
  mw::calls.clear();
  CHECK(!reload());
  CHECK(mw::calls.isEmpty());
  w.core->profile = w.profile.get();
}

// takes the drags, as a list that accepts them does: Qt sends a drag's moves, leaving and
// drop only to the widget that accepted its entering
class TakesDrags : public QObject
{
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject*, QEvent* e) override
  {
    if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove) {
      static_cast<QDragMoveEvent*>(e)->acceptProposedAction();
      return true;
    }
    return e->type() == QEvent::DragLeave || e->type() == QEvent::Drop;
  }
};

// status tips of any widget go to the window's status bar; the downloads' drop hint
void eventsWatched()
{
  World w("events");
  MainWindow& win = w.open();
  win.show();
  QTest::qWait(40);
  auto* status = child<QStatusBar>(win, "statusBar");
  QDialog elsewhere;
  QStatusTipEvent tip("a tip from elsewhere");
  CHECK(QApplication::sendEvent(&elsewhere, &tip));
  CHECK(status->currentMessage() == "a tip from elsewhere");
  QStatusTipEvent own("");
  QApplication::sendEvent(&win, &own);
  CHECK(status->currentMessage().isEmpty());

  auto* downloads = child<QTreeView>(win, "downloadView");
  child<QTabWidget>(win, "tabWidget")
      ->setCurrentWidget(win.findChild<QWidget*>("downloadTab"));
  QTest::qWait(40);
  kit::write(w.root + "/a.zip");
  QMimeData archive, text;
  archive.setUrls({QUrl::fromLocalFile(w.root + "/a.zip")});
  text.setText("words");
  const auto hint = [&] {
    auto* h = win.findChild<DropHintOverlay*>();
    return h != nullptr && h->isVisible();
  };
  const auto drag = [&](QWidget* to, QMimeData& data) {
    QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, &data, Qt::LeftButton,
                          Qt::NoModifier);
    QApplication::sendEvent(to, &enter);
    QDragMoveEvent move(QPoint(20, 20), Qt::CopyAction, &data, Qt::LeftButton,
                        Qt::NoModifier);
    QApplication::sendEvent(to, &move);
  };
  CHECK(!hint());
  for (QWidget* to : {static_cast<QWidget*>(downloads), downloads->viewport()}) {
    to->setAcceptDrops(true);
    to->installEventFilter(new TakesDrags(to));
    drag(to, archive);
    CHECK(hint());
    QDragLeaveEvent leave;
    QApplication::sendEvent(to, &leave);
    waitFor([&] { return !hint(); });
    CHECK(!hint());
    drag(to, archive);
    CHECK(hint());
    QDropEvent drop(QPointF(20, 20), Qt::CopyAction, &text, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(to, &drop);
    waitFor([&] { return !hint(); });
    CHECK(!hint());
  }
  // text dragged over the list: no hint
  drag(downloads->viewport(), text);
  QTest::qWait(200);
  CHECK(!hint());
}

// =============================================================================
// the saved layout, through the settings file

void savedLayout()
{
  World w("layout");
  for (const char* name : {"Game", "Second", "Third"}) {
    addProgram(w, name);
  }
  w.plugins.gameFeatures().features.push_back(std::make_shared<FakeGamePlugins>());
  QSize filterSize;
  {
    MainWindow& win = w.open();
    win.show();
    QTest::qWait(60);
    auto* programs = child<QComboBox>(win, "executablesListBox");
    CHECK(programs->currentText() == "Game");
    win.resize(1700, 900);
    programs->setCurrentIndex(programs->findText("Third"));
    child<QTabWidget>(win, "tabWidget")
        ->setCurrentWidget(win.findChild<QWidget*>("savesTab"));
    act(win, "actionToolBarLargeIcons")->trigger();
    act(win, "actionToolBarIconsOnly")->trigger();
    act(win, "actionStatusBarToggle")->trigger();
    child<QSplitter>(win, "splitter")->setSizes({700, 300});
    auto* filters = child<QDialog>(win, "filterOptionsDialog");
    filters->resize(800, 640);
    filterSize = filters->size();
    auto* dock   = child<QDockWidget>(win, "logDock");
    dock->setFloating(true);
    QTest::qWait(60);
    mw::calls.clear();
    NativePlacement native;
    native.rect = {10, 20, 700, 420};
    win.onBeforeClose();
    // where Windows has the floating log is kept
    CHECK(QSettings(w.settings->filename(), QSettings::IniFormat)
              .value("Settings/fluent_v4_log_float_placement")
              .toString() == "10 20 700 420");
    CHECK(mw::called("data tab save"));
    CHECK(mw::called("modlist save"));
    CHECK(w.settings->geometry().pluginColumnsRemeasured());
    const QSettings ini(w.settings->filename(), QSettings::IniFormat);
    CHECK(ini.value("Settings/fluent_v4_log_floating_open").toBool());
    CHECK(!ini.value("Settings/fluent_v4_log_float_maximized").toBool());
  }
  w.restart();
  {
    mw::calls.clear();
    NativePlacement native;
    MainWindow& win = w.open();
    win.show();
    QTest::qWait(60);
    // and given back to Windows as it was, without taking the focus
    CHECK(native.set.size() == 1);
    CHECK(!native.set.empty() && native.set[0].rcNormalPosition.left == 10 &&
          native.set[0].rcNormalPosition.top == 20 &&
          native.set[0].rcNormalPosition.right == 700 &&
          native.set[0].rcNormalPosition.bottom == 420 &&
          native.set[0].showCmd == SW_SHOWNOACTIVATE);
    CHECK(win.size() == QSize(1700, 900));
    auto* programs = child<QComboBox>(win, "executablesListBox");
    CHECK(programs->currentText() == "Third");
    CHECK(child<QTabWidget>(win, "tabWidget")->currentWidget() ==
          win.findChild<QWidget*>("savesTab"));
    auto* bar = child<QToolBar>(win, "toolBar");
    CHECK(bar->isVisible());
    CHECK(bar->iconSize() == QSize(28, 28));
    CHECK(bar->toolButtonStyle() == Qt::ToolButtonIconOnly);
    CHECK(!child<QStatusBar>(win, "statusBar")->isVisible());
    const QList<int> sizes = child<QSplitter>(win, "splitter")->sizes();
    CHECK(sizes.size() == 2 && sizes[0] > sizes[1]);
    CHECK(child<QDialog>(win, "filterOptionsDialog")->size() == filterSize);
    CHECK(child<QDockWidget>(win, "logDock")->isFloating());
    CHECK(child<QDockWidget>(win, "logDock")->isVisible());
    // the filter options closed, and the old menu bar still gone
    CHECK(!child<QAbstractButton>(win, "displayCategoriesBtn")->isChecked());
    CHECK(child<QMenuBar>(win, "menuBar")->isHidden());
    CHECK(mw::called("modlist restore"));
    // docked and hidden, the next start has it so
    child<QDockWidget>(win, "logDock")->setFloating(false);
    QTest::qWait(60);
    win.onBeforeClose();
    CHECK(!QSettings(w.settings->filename(), QSettings::IniFormat)
               .value("Settings/fluent_v4_log_floating_open")
               .toBool());
  }
  w.restart();
  {
    MainWindow& win = w.open();
    win.show();
    QTest::qWait(60);
    CHECK(!child<QDockWidget>(win, "logDock")->isFloating());
    // a command bar of an older version: sizes mapped to the new ones
    child<QToolBar>(win, "toolBar")->setIconSize(QSize(42, 36));
    child<QToolBar>(win, "toolBar")->hide();
    w.settings->geometry().saveToolbars(&win);
    win.close();
  }
  w.restart();
  {
    MainWindow& win = w.open();
    win.show();
    QTest::qWait(60);
    auto* bar = child<QToolBar>(win, "toolBar");
    CHECK(bar->isVisible());
    CHECK(bar->iconSize() == QSize(28, 28));
  }
}

// the program chosen at the start
void savedProgram()
{
  struct Case
  {
    const char* name;
    std::optional<int> index;
    std::optional<QString> program;
    bool removedBetas;
    const char* expected;
  };
  const std::vector<Case> cases = {
      {"nothing", {}, {}, false, "Game"},
      {"zero", 0, {}, false, "Game"},
      {"position", 2, {}, false, "Second"},
      {"beyond", 40, {}, false, "Game"},
      {"by-name", 2, QString("Third"), false, "Third"},
      {"gone", 2, QString("Deleted"), false, "Game"},
      {"betas", 3, QString("Third"), true, "Game"},
  };
  for (const Case& c : cases) {
    World w(QString("program-") + c.name);
    for (const char* name : {"Game", "Second", "Third"}) {
      addProgram(w, name);
    }
    MainWindow& win = w.open();
    auto* programs  = child<QComboBox>(win, "executablesListBox");
    if (c.index) {
      // as a list that was longer then saved it
      const int count = programs->count();
      while (programs->count() <= *c.index) {
        programs->addItem("then");
      }
      programs->setCurrentIndex(*c.index);
      w.settings->widgets().saveIndex(programs);
      while (programs->count() > count) {
        programs->removeItem(count);
      }
      programs->setCurrentIndex(1);
    }
    if (c.program) {
      w.settings->widgets().setSelectedProgram(*c.program);
    }
    w.core->betaLaunchersRemoved = c.removedBetas;
    win.show();
    if (programs->currentText() != c.expected) {
      std::printf("FAIL program case %s: %s\n", c.name,
                  qUtf8Printable(programs->currentText()));
    }
    CHECK(programs->currentText() == c.expected);
  }
}

// layouts saved by older versions, and the network proxy
void oldLayouts()
{
  World w("oldlayout");
  {
    MainWindow& win = w.open();
    win.show();
    QTest::qWait(40);
    auto* dock = child<QDockWidget>(win, "logDock");
    dock->setAllowedAreas(Qt::AllDockWidgetAreas);
    win.addDockWidget(Qt::LeftDockWidgetArea, dock);
    CHECK(win.dockWidgetArea(dock) == Qt::LeftDockWidgetArea);
    w.settings->geometry().saveState(&win);
    w.settings->geometry().saveDocks(&win);
  }
  w.restart();
  // the proxy of the system's settings, asked before the first request
  const bool system = QNetworkProxyFactory::usesSystemConfiguration();
  QNetworkProxyFactory::setUseSystemConfiguration(false);
  w.settings->network().setUseProxy(true);
  MainWindow& win = w.open();
  win.show();
  QTest::qWait(60);
  CHECK(win.dockWidgetArea(child<QDockWidget>(win, "logDock")) ==
        Qt::BottomDockWidgetArea);
  CHECK(QNetworkProxyFactory::usesSystemConfiguration());
  QNetworkProxyFactory::setUseSystemConfiguration(system);
}
