// MO2 Revamped: the main window's tests of its command bar, pinned programs, Tools menu,
// notifications, About and Help (not shipped). Part of mainwindow_test.cpp, after
// mainwindow_window.inc, whose helpers it uses.

// =============================================================================
// the command bar

QList<QToolButton*> barButtons(QToolBar& bar)
{
  QList<QToolButton*> buttons;
  for (QAction* a : bar.actions()) {
    if (auto* b = qobject_cast<QToolButton*>(bar.widgetForAction(a))) {
      buttons << b;
    }
  }
  return buttons;
}

// every button keeps one size, however the theme restyles it
bool fixedSizes(QToolBar& bar)
{
  for (QToolButton* b : barButtons(bar)) {
    if (b->minimumSize() != b->maximumSize()) {
      std::printf("not fixed: %s\n", qUtf8Printable(b->text()));
      return false;
    }
  }
  return !barButtons(bar).isEmpty();
}

void commandBar()
{
  World w("commandbar");
  addProgram(w, "Game");
  MainWindow& win = w.open();
  auto* bar       = child<QToolBar>(win, "toolBar");
  auto* status    = child<QStatusBar>(win, "statusBar");
  auto* dock      = child<QDockWidget>(win, "logDock");
  // the right buttons after the spacer; the menus open with one click
  for (const char* name : {"actionTool", "actionModPage"}) {
    CHECK(act(win, name)->menu() != nullptr);
  }
  auto* tool = qobject_cast<QToolButton*>(bar->widgetForAction(act(win, "actionTool")));
  CHECK(tool->popupMode() == QToolButton::InstantPopup);
  for (const char* name : {"actionAllModsMenu", "actionAddToListMenu"}) {
    auto* action = act(win, name);
    CHECK(!action->isVisible());
    CHECK(action->property("modToolbarSetting").toString().startsWith("Settings/toolbar_"));
    CHECK(action->menu() != nullptr);
    auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
    CHECK(button && button->popupMode() == QToolButton::InstantPopup);
    action->menu()->aboutToShow();
  }
  CHECK(mw::called("all mods menu") && mw::called("add to list menu"));
  bool spacer = false;
  for (QAction* a : bar->actions()) {
    QWidget* widget = bar->widgetForAction(a);
    spacer = spacer || (widget != nullptr && widget->sizePolicy().horizontalPolicy() ==
                                                 QSizePolicy::MinimumExpanding);
  }
  CHECK(spacer);
  // Ctrl+N works though its button may be in no menu
  CHECK(win.actions().contains(act(win, "actionNexus")));

  win.resize(1300, 800);
  win.show();
  QTest::qWait(60);
  // the first start on this version: small icons with their names
  CHECK(bar->iconSize() == QSize(16, 16));
  CHECK(bar->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
  CHECK(w.settings->geometry().fluentToolbarApplied());
  CHECK(fixedSizes(*bar));
  CHECK(bar->minimumWidth() > 0);
  CHECK(child<QComboBox>(win, "groupCombo")->minimumWidth() > 0);

  // the icon sizes
  const int narrow = tool->width();
  act(win, "actionToolBarLargeIcons")->trigger();
  CHECK(bar->iconSize() == QSize(28, 28));
  CHECK(tool->width() > narrow);
  CHECK(fixedSizes(*bar));
  act(win, "actionToolBarMediumIcons")->trigger();
  CHECK(bar->iconSize() == QSize(20, 20));
  act(win, "actionToolBarSmallIcons")->trigger();
  CHECK(bar->iconSize() == QSize(16, 16));
  CHECK(tool->width() == narrow);
  // the labels
  act(win, "actionToolBarIconsOnly")->trigger();
  CHECK(bar->toolButtonStyle() == Qt::ToolButtonIconOnly);
  CHECK(tool->width() < narrow);
  CHECK(fixedSizes(*bar));
  act(win, "actionToolBarTextOnly")->trigger();
  CHECK(bar->toolButtonStyle() == Qt::ToolButtonTextOnly);
  act(win, "actionToolBarIconsAndText")->trigger();
  CHECK(bar->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
  CHECK(tool->width() == narrow);

  // the status bar and the log, off and on
  CHECK(status->isVisible());
  act(win, "actionStatusBarToggle")->trigger();
  CHECK(!status->isVisible());
  act(win, "actionStatusBarToggle")->trigger();
  CHECK(status->isVisible());
  CHECK(dock->isVisible());
  act(win, "actionViewLog")->trigger();
  CHECK(!dock->isVisible());
  act(win, "actionViewLog")->trigger();
  CHECK(dock->isVisible());

  // icons a theme's style sheet gives the actions are taken up
  QPixmap green(16, 16);
  green.fill(Qt::green);
  const QString png = w.root + "/green.png";
  CHECK(green.save(png));
  qApp->setStyleSheet(QStringLiteral("QToolButton#actionStatusBarToggle, "
                                     "QToolButton#actionChange_Game { "
                                     "qproperty-icon: url(%1); }")
                          .arg(png));
  CHECK(act(win, "actionStatusBarToggle")->icon().isNull());
  UserTheme::notifyApplied();
  CHECK(act(win, "actionStatusBarToggle")->icon().pixmap(16, 16).toImage().pixelColor(8, 8) ==
        QColor(Qt::green));
  // the command bar's own keep their Fluent glyphs
  CHECK(act(win, "actionChange_Game")->icon().pixmap(16, 16).toImage().pixelColor(8, 8) !=
        QColor(Qt::green));
  qApp->setStyleSheet(QString());

  // a theme applied again keeps the sizes and puts the bar's layout back
  bar->layout()->setSpacing(23);
  addProgram(w, "New one");
  child<QMenu>(win, "revampedEndorseMenu")->clear();
  UserTheme::notifyApplied();
  CHECK(bar->layout()->spacing() != 23);
  CHECK(fixedSizes(*bar));
  CHECK(child<QComboBox>(win, "executablesListBox")->findText("New one") > 0);
  CHECK(child<QMenu>(win, "revampedEndorseMenu")->actions().size() == 2);
}

// the view menu of the window's empty areas and of the command bar
void viewMenus()
{
  World w("viewmenus");
  MainWindow& win = w.open();
  win.resize(1300, 800);
  win.show();
  QTest::qWait(60);
  auto* bar     = child<QToolBar>(win, "toolBar");
  auto* central = child<QWidget>(win, "centralWidget");
  const auto checkMenu = [&](QMenu* menu) {
    CHECK(entries(menu) == QStringList({act(win, "actionStatusBarToggle")->text(),
                                        act(win, "actionViewLog")->text(), "-",
                                        "Icon size", "Labels"}));
    CHECK(act(win, "actionStatusBarToggle")->isChecked());
    CHECK(act(win, "actionViewLog")->isChecked());
    CHECK(act(win, "actionToolBarSmallIcons")->isChecked());
    CHECK(!act(win, "actionToolBarMediumIcons")->isChecked());
    CHECK(!act(win, "actionToolBarLargeIcons")->isChecked());
    CHECK(act(win, "actionToolBarIconsAndText")->isChecked());
    CHECK(!act(win, "actionToolBarIconsOnly")->isChecked());
    CHECK(!act(win, "actionToolBarTextOnly")->isChecked());
    QMenu* size = menu->actions().value(3) ? menu->actions().value(3)->menu() : nullptr;
    CHECK(size != nullptr && size->actions().size() == 3);
    QMenu* labels = menu->actions().value(4) ? menu->actions().value(4)->menu() : nullptr;
    CHECK(labels != nullptr && labels->actions().size() == 3);
  };

  // the command bar, away from any pinned program
  {
    OnPopup on(checkMenu);
    CHECK(QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                    Qt::DirectConnection, Q_ARG(QPoint, QPoint(2, 2))));
    CHECK(on.seen == 1);
  }
  {
    // on one of its own buttons too
    OnPopup on(checkMenu);
    const QPoint at =
        bar->widgetForAction(act(win, "actionSettings"))->geometry().center();
    CHECK(QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                    Qt::DirectConnection, Q_ARG(QPoint, at)));
    CHECK(on.seen == 1);
  }

  // a right click on the window's own surface, around its cards
  // (the log folds to its line once the window shows: wait for the layout)
  QTest::qWait(600);
  std::vector<QPoint> empty, taken;
  for (int y = 0; y < central->height(); y += 2) {
    for (int x = 0; x < central->width(); x += 8) {
      (central->childAt(x, y) == nullptr ? empty : taken).push_back({x, y});
    }
  }
  CHECK(!empty.empty());
  CHECK(!taken.empty());
  const auto rightClick = [&](const QPoint& at) {
    OnPopup on(checkMenu);
    CHECK(QMetaObject::invokeMethod(central, "customContextMenuRequested",
                                    Qt::DirectConnection, Q_ARG(QPoint, at)));
    QTest::qWait(40);
    return on.seen;
  };
  if (!empty.empty()) {
    CHECK(rightClick(empty.front()) == 1);
    CHECK(rightClick(empty.back()) == 1);
  }
  // not on what the surface holds
  if (!taken.empty()) {
    CHECK(rightClick(taken[taken.size() / 2]) == 0);
  }
}

// =============================================================================
// the programs pinned to the command bar

void pinnedPrograms()
{
  World w("pinned");
  addProgram(w, "Game & tools", Executable::ShowInToolbar);
  addProgram(w, "Plain");
  addProgram(w, "Hidden", Executable::ShowInToolbar | Executable::Hide);
  addProgram(w, "Second", Executable::ShowInToolbar);
  MainWindow& win = w.open();
  win.resize(1500, 800);
  win.show();
  QTest::qWait(60);
  auto* bar  = child<QToolBar>(win, "toolBar");
  auto* menu = child<QMenu>(win, "menuRun");
  const auto pinned = [&] {
    QStringList list;
    for (QAction* a : bar->actions()) {
      if (a->objectName().startsWith("custom__")) {
        list << a->objectName().mid(8);
      }
    }
    return list;
  };
  CHECK(pinned() == QStringList({"Game & tools", "Second"}));
  // an "&" shows
  QAction* tools = nullptr;
  for (QAction* a : bar->actions()) {
    if (a->objectName() == "custom__Game & tools") {
      tools = a;
    }
  }
  CHECK(tools != nullptr);
  if (tools == nullptr) {
    return;
  }
  CHECK(tools->text() == "Game && tools");
  CHECK(tools->statusTip().endsWith("/game/Game n tools.exe"));
  // the run menu: the pinned programs, then the shortcuts of the chosen one
  CHECK(entries(menu) == QStringList({"Game && tools", "Second", "-", "Toolbar and Menu",
                                      "Desktop", "Start Menu"}));
  CHECK(fixedSizes(*bar));

  mw::calls.clear();
  tools->trigger();
  CHECK(mw::called("run Game & tools"));
  CHECK(mw::called("wait flags 1"));
  CHECK(tools->isEnabled());

  // a collection still installing is asked first
  w.core->collectionHandler(
      "https://www.nexusmods.com/games/skyrimspecialedition/collections/abc123");
  QTest::qWait(30);
  auto* collection = win.findChild<CollectionDialog*>();
  CHECK(collection != nullptr);
  if (collection != nullptr) {
    collection->pauseAnswer = false;
    mw::calls.clear();
    tools->trigger();
    CHECK(mw::called("collection pause Running a program"));
    CHECK(mw::count("run ") == 0);
    child<QToolButton>(win, "startButton")->click();
    CHECK(mw::count("run ") == 0);

    // the collection ends behind the question: the program list is another one,
    // and the program chosen is the one started
    const auto before         = w.core->executables;
    collection->pauseAnswer   = true;
    collection->whilePausing  = [&] {
      w.core->executables = {};
    };
    mw::calls.clear();
    tools->trigger();
    CHECK(mw::called("run Game & tools"));
    CHECK(tools->isEnabled());
    w.core->executables = before;
    mw::calls.clear();
    child<QToolButton>(win, "startButton")->click();
    CHECK(mw::count("run ") == 1);
    w.core->executables      = before;
    collection->whilePausing = {};
  }

  // removed from the bar by its own menu (with icons only, every button fits)
  act(win, "actionToolBarIconsOnly")->trigger();
  QTest::qWait(60);
  {
    CHECK(bar->widgetForAction(tools)->isVisible());
    const QPoint at = bar->widgetForAction(tools)->geometry().center();
    OnPopup on([](QMenu* m) {
      CHECK(entries(m) ==
            QStringList({"Remove 'Game && tools' from the toolbar"}));
      m->actions().front()->trigger();
    });
    CHECK(QMetaObject::invokeMethod(bar, "customContextMenuRequested",
                                    Qt::DirectConnection, Q_ARG(QPoint, at)));
    CHECK(on.seen == 1);
  }
  QTest::qWait(30);
  CHECK(pinned() == QStringList({"Second"}));
  CHECK(!w.core->executables.get("Game & tools").isShownOnToolbar());
  CHECK(entries(menu) ==
        QStringList({"Second", "-", "Toolbar and Menu", "Desktop", "Start Menu"}));

  // a game that can start in a borderless window offers it
  BorderlessWindow::available = true;
  BorderlessWindow::on        = true;
  entry(menu, "Toolbar and Menu")->trigger();
  QAction* borderless = entry(menu, "&Borderless window");
  CHECK(borderless != nullptr);
  if (borderless != nullptr) {
    CHECK(borderless->isChecked());
    borderless->trigger();
    CHECK(!BorderlessWindow::on);
    borderless->trigger();
    CHECK(BorderlessWindow::on);
  }
  BorderlessWindow::available = false;
  BorderlessWindow::on        = false;
}

// =============================================================================
// the Tools menu

void toolsMenu()
{
  World w("tools");
  mw::ToolPlugin zeta("zeta tool", "Zeta"), alpha("alpha tool", "Alpha");
  mw::ToolPlugin backup("save backup", "Saves/Backup"), clean("save clean", "Saves/Clean");
  mw::ToolPlugin lone("lone", "Other/Only");
  mw::ToolPlugin off("off tool", "Off");
  mw::ToolPlugin information("MO2 Revamped Information", "Information");
  mw::ToolPlugin packer("BSA Packer", "BSA Packer");
  mw::ToolPlugin ini("INI Editor", "INI Editor");
  QPixmap red(16, 16);
  red.fill(Qt::red);
  ini.m_icon = QIcon(red);
  alpha.m_icon = QIcon(red);
  w.plugins.tools = {&zeta, &alpha, &backup, &clean, &lone, &off, &information,
                     &packer, &ini};
  w.plugins.disabled.insert(&off);
  MainWindow& win = w.open();
  QMenu* menu     = act(win, "actionTool")->menu();
  aboutToShow(menu);
  // by their names, a "/" grouping those that share it; one alone keeps its whole name
  CHECK(entries(menu) == QStringList({"Alpha", "Other/Only", "Saves", "Zeta", "-",
                                      "Nexus collections", "Wabbajack lists"}));
  QAction* saves = entry(menu, "Saves");
  CHECK(saves != nullptr && saves->menu() != nullptr);
  if (saves != nullptr && saves->menu() != nullptr) {
    CHECK(entries(saves->menu()) == QStringList({"Backup", "Clean"}));
  }
  QAction* alphaEntry = entry(menu, "Alpha");
  CHECK(alphaEntry != nullptr && alphaEntry->toolTip() == "about alpha tool");
  CHECK(alpha.window() == &win);
  if (alphaEntry != nullptr) {
    CHECK(alphaEntry->icon().cacheKey() == alpha.m_icon.cacheKey());
  }
  // a tool without an icon gets one
  CHECK(entry(menu, "Zeta") != nullptr && !entry(menu, "Zeta")->icon().isNull());

  // built once, until a plugin changes
  QAction* first = menu->actions().front();
  aboutToShow(menu);
  CHECK(menu->actions().front() == first);

  // a tool runs once its menu has closed; what it throws is said
  if (alphaEntry != nullptr) {
    alphaEntry->trigger();
    CHECK(alpha.displayed == 0);
    QTest::qWait(20);
    CHECK(alpha.displayed == 1);
    alpha.fails = 1;
    OnDialog said([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text() ==
            "Plugin \"Alpha\" failed: broken tool");
    });
    alphaEntry->trigger();
    waitFor([&] { return said.seen == 1; });
    CHECK(said.seen == 1);
    alpha.fails = 2;
    OnDialog unknown([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text() == "Plugin \"Alpha\" failed");
    });
    alphaEntry->trigger();
    waitFor([&] { return unknown.seen == 1; });
    CHECK(unknown.seen == 1);
  }

  // the collections and the lists
  const auto sub = [&](const char* title) {
    QAction* a = entry(menu, title);
    return a != nullptr ? a->menu() : nullptr;
  };
  QMenu* collections = sub("Nexus collections");
  QMenu* lists       = sub("Wabbajack lists");
  CHECK(collections != nullptr && lists != nullptr);
  if (collections != nullptr && lists != nullptr) {
    CHECK(entries(collections) == QStringList({"Download a Nexus collection…",
                                               "Browse collections…"}));
    CHECK(entries(lists) == QStringList({"Browse Wabbajack lists…",
                                         "Open a Wabbajack list…"}));
    mw::calls.clear();
    collections->actions().value(0)->trigger();
    lists->actions().value(1)->trigger();
    lists->actions().value(0)->trigger();
    CHECK(mw::calls.filter("asked").isEmpty());
    QTest::qWait(30);
    CHECK(mw::called("collection asked"));
    CHECK(mw::called("wabbajack asked"));
    CHECK(mw::called("wabbajack browser"));
    mw::calls.clear();
    collections->actions().value(1)->trigger();
    QTest::qWait(30);
    CHECK(mw::called("collection browser 1"));
  }

  // a game with archives and INI files has the tools for them; the list's manual steps
  w.plugins.gameFeatures().features.push_back(std::make_shared<FakeArchives>());
  w.game.m_inis        = {"Skyrim.ini"};
  Wabbajack::manualSteps = true;
  QPointer<QAction> oldSaves = entry(menu, "Saves");
  QPointer<QMenu> oldSub     = oldSaves != nullptr ? oldSaves->menu() : nullptr;
  emit w.plugins.pluginEnabled(&zeta);
  aboutToShow(menu);
  QTest::qWait(20);
  // the submenus of the last build went
  CHECK(oldSub.isNull());
  CHECK(entry(menu, "BSA Packer") != nullptr);
  CHECK(entry(menu, "INI Editor") != nullptr);
  if (entry(menu, "INI Editor") != nullptr) {
    // its own icon is the old raster one: the Fluent one instead
    CHECK(entry(menu, "INI Editor")->icon().cacheKey() != ini.m_icon.cacheKey());
  }
  lists = sub("Wabbajack lists");
  CHECK(lists != nullptr && lists->actions().size() == 3);
  if (lists != nullptr && lists->actions().size() == 3) {
    QAction* steps = lists->actions().value(2);
    CHECK(steps->text() == "Manual steps of this list…");
    mw::calls.clear();
    steps->trigger();
    QTest::qWait(30);
    CHECK(mw::called("wabbajack steps"));
  }
  Wabbajack::manualSteps = false;

  // a disabled plugin leaves the menu
  w.plugins.disabled.insert(&zeta);
  emit w.plugins.pluginDisabled(&zeta);
  aboutToShow(menu);
  CHECK(entry(menu, "Zeta") == nullptr);

  // a game none of the tools are for
  w.plugins.tools = {&information};
  emit w.plugins.pluginUnregistered(&zeta);
  aboutToShow(menu);
  CHECK(menu->actions().front()->text() == "No tools for this game");
  CHECK(!menu->actions().front()->isEnabled());
  // Ctrl+I opens the menu: under the bar when its button isn't to be seen
  {
    OnPopup on([&](QMenu* m) { CHECK(m == menu); });
    act(win, "actionTool")->trigger();
    waitFor([&] { return on.seen == 1; });
    CHECK(on.seen == 1);
  }
  win.resize(1500, 800);
  win.show();
  QTest::qWait(60);
  {
    OnPopup on([&](QMenu* m) { CHECK(m == menu); });
    act(win, "actionTool")->trigger();
    waitFor([&] { return on.seen == 1; });
    CHECK(on.seen == 1);
  }
}

// the mod pages' button comes and goes with the plugins that add pages
void modPagePlugins()
{
  World w("modpages");
  MainWindow& win = w.open();
  auto* bar       = child<QToolBar>(win, "toolBar");
  CHECK(!act(win, "actionModPage")->isVisible());
  CHECK(bar->actions().contains(act(win, "actionNexus")));
  mw::ModPagePlugin page("Elsewhere");
  w.plugins.modPages = {&page};
  emit w.plugins.pluginRegistered(&page);
  CHECK(act(win, "actionModPage")->isVisible());
  CHECK(!bar->actions().contains(act(win, "actionNexus")));
  w.plugins.disabled.insert(&page);
  emit w.plugins.pluginDisabled(&page);
  CHECK(!act(win, "actionModPage")->isVisible());
  w.plugins.disabled.clear();
  emit w.plugins.pluginEnabled(&page);
  CHECK(act(win, "actionModPage")->isVisible());
  w.plugins.modPages.clear();
  emit w.plugins.pluginUnregistered(&page);
  CHECK(!act(win, "actionModPage")->isVisible());
  CHECK(bar->actions().contains(act(win, "actionNexus")));
}

// =============================================================================
// the notifications

void problems()
{
  World w("problems");
  mw::DiagnosePlugin own("own"), python("python"), off("off"), offPython("off python");
  mw::ToolPlugin other("other", "Other");
  QObject notAPlugin;
  w.plugins.objects = {&own, &python, &off, &offPython,
                       static_cast<mw::ToolPlugin*>(&other), &notAPlugin};
  w.plugins.proxied  = {static_cast<MOBase::IPlugin*>(&python),
                        static_cast<MOBase::IPlugin*>(&offPython)};
  w.plugins.disabled = {static_cast<MOBase::IPlugin*>(&off),
                        static_cast<MOBase::IPlugin*>(&offPython)};
  off.problems       = 4;
  offPython.problems = 4;
  MainWindow& win = w.open();
  auto* status    = static_cast<StatusBar*>(child<QStatusBar>(win, "statusBar"));
  auto* bell      = act(win, "actionNotifications");
  const QString none  = "There are no notifications. Open it to see what is checked.";
  const QString some  = "There are notifications to read";
  // asked for at the start, once things have settled
  CHECK(own.asked == 0);
  waitFor([&] { return own.asked == 1; });
  QTest::qWait(50);
  CHECK(own.asked == 1);
  CHECK(python.asked == 1);
  // the Python ones on the interface's thread, the others beside it
  CHECK(python.thread == QThread::currentThread());
  CHECK(own.thread != QThread::currentThread());
  CHECK(off.asked == 0 && offPython.asked == 0);
  CHECK(bell->toolTip() == none);
  CHECK(bell->isEnabled());
  CHECK(!status->notifications);

  // a change among the plugins: checked again, once for a burst
  const auto check = [&](const QString& tip) {
    const int before = own.asked;
    emit w.plugins.diagnosisUpdate();
    emit w.plugins.diagnosisUpdate();
    emit w.plugins.diagnosisUpdate();
    waitFor([&] { return own.asked > before && bell->toolTip() == tip; }, 3000);
    QTest::qWait(50);
    CHECK(own.asked == before + 1);
    CHECK(bell->toolTip() == tip);
    CHECK(status->notifications == (tip != none));
  };
  own.problems = 1;
  check(some + " (1)");
  own.problems    = 0;
  python.problems = 2;
  check(some + " (2)");
  python.problems = 0;
  check(none);
  // the files a Wabbajack list still waits for count too
  Wabbajack::manualReminder = 1;
  check(some + " (1)");
  Wabbajack::manualReminder = 0;
  // a Python check that fails is logged, a slow one named
  python.fails = true;
  python.takes = 30;
  kit::logLines().clear();
  check(none);
  CHECK(kit::logHas("problem check of python failed: broken check", false));
  CHECK(kit::logHas("problem check of python: "));
  python.fails = false;
  python.takes = 0;

  // a check asked while one runs waits for it, and checks once more at most
  own.takes = 150;
  const int before = own.asked;
  for (int i = 0; i < 3; ++i) {
    CHECK(invoke(win, "checkForProblemsAsync"));
  }
  QTest::qWait(600);
  CHECK(own.asked > before);
  CHECK(own.asked <= before + 3);
  own.takes = 0;

  // the notifications' window, with what it can ask for
  mw::calls.clear();
  bell->trigger();
  auto* notices = win.findChild<ProblemsDialog*>();
  CHECK(notices && notices->isVisible() && !notices->isModal());
  CHECK(mw::count("mod information") == 0);
  bell->trigger();
  CHECK(win.findChildren<ProblemsDialog*>().size() == 1);
  emit notices->manageOverwriteRequested();
  CHECK(!notices->isVisible());
  CHECK(mw::called("mod information Overwrite"));
  // and checked again afterwards
  const int after = own.asked;
  waitFor([&] { return own.asked > after; });
  CHECK(own.asked > after);

  // closing waits for a check that runs, and says when it failed
  own.takes = 200;
  own.fails = true;
  const int running = own.asked;
  CHECK(invoke(win, "checkForProblemsAsync"));
  QTest::qWait(30);
  kit::logLines().clear();
  w.window.reset();
  CHECK(own.asked == running + 1);
  CHECK(kit::logHas("the problems check failed: "));
}

// =============================================================================
// About and Help

void about()
{
  World w("about");
  mw::ToolPlugin information("MO2 Revamped Information", "Information");
  mw::ToolPlugin other("other", "Other");
  MainWindow& win = w.open();
  QMenu* help     = act(win, "actionHelp")->menu();
  QAction* entry  = child<QAction>(*help, "mo2RevampedAboutAction");
  // without the plugin: the program's own window, with both versions
  w.plugins.tools = {&other};
  mw::calls.clear();
  entry->trigger();
  CHECK(mw::called("about 1.1.0-test (MO2 1.1.0)"));
  CHECK(mw::called("about exec"));
  CHECK(other.displayed == 0);
  // with it, the plugin's
  w.plugins.tools = {nullptr, &other, &information};
  mw::calls.clear();
  entry->trigger();
  CHECK(information.displayed == 1);
  CHECK(information.window() == &win);
  CHECK(mw::count("about ") == 0);
  information.fails = 1;
  {
    OnDialog on([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text() ==
            "Plugin \"Information\" failed: broken tool");
    });
    entry->trigger();
    CHECK(on.seen == 1);
  }
  information.fails = 2;
  {
    OnDialog on([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text() ==
            "Plugin \"Information\" failed");
    });
    entry->trigger();
    CHECK(on.seen == 1);
  }
  CHECK(mw::count("about ") == 0);
  // turned off: the program's own again
  w.plugins.disabled.insert(&information);
  entry->trigger();
  CHECK(mw::called("about exec"));
  // About Qt
  child<QAction>(*help, "aboutQtAction")->trigger();
  CHECK(mw::called("about Qt"));
}

void helpMenu()
{
  World w("help");
  w.plugins.games = {&w.game};
  MainWindow& win = w.open();
  QMenu* help     = act(win, "actionHelp")->menu();
  CHECK(help->objectName() == "revampedHelpMenu");
  // the button at the command bar's end opens it
  CHECK(act(win, "actionFluentMore")->menu() == help);
  CHECK(names(help) ==
        QStringList({"revampedGuideAction", "mo2DocumentationAction", "mo2GitHubAction",
                     "whatsThisAction", "actionViewLog", "revampedIssueAction",
                     "revampedBugReportAction", "revampedTesterModeAction",
                     "actionUpdate", "actionEndorseMO", "mo2RevampedAboutAction",
                     "aboutQtAction"}));
  CHECK(act(win, "actionViewLog")->text() == "Log panel");
  const auto item = [&](const char* name) { return child<QAction>(*help, name); };
  const auto opens = [&](const char* name, const QString& url) {
    mw::calls.clear();
    item(name)->trigger();
    waitFor([&] { return mw::called("shell " + url); });
    CHECK(mw::called("shell " + url));
  };
  opens("mo2DocumentationAction", "https://modorganizer2.github.io/");
  opens("mo2GitHubAction", "https://github.com/ModOrganizer2/modorganizer");
  opens("revampedIssueAction", "https://github.com/ArialSenki/MO2-Revamped/issues");

  // the log panel's mark follows the log
  win.show();
  QTest::qWait(40);
  aboutToShow(help);
  CHECK(act(win, "actionViewLog")->isChecked());
  child<QDockWidget>(win, "logDock")->hide();
  aboutToShow(help);
  CHECK(!act(win, "actionViewLog")->isChecked());

  // help on the interface
  item("whatsThisAction")->trigger();
  CHECK(QWhatsThis::inWhatsThisMode());
  QWhatsThis::leaveWhatsThisMode();

  // the reports come from plugins: offered while those are on
  aboutToShow(help);
  CHECK(!item("revampedBugReportAction")->isVisible());
  CHECK(!item("revampedTesterModeAction")->isVisible());
  // asked of a plugin that has gone since: nothing happens
  item("revampedBugReportAction")->trigger();
  item("revampedTesterModeAction")->trigger();
  auto* report = new QAction(&win);
  report->setObjectName("mo2RevampedDiagnosticsAction");
  auto* tester = new QAction(&win);
  tester->setObjectName("mo2RevampedTesterAction");
  int reports = 0, tests = 0;
  QObject::connect(report, &QAction::triggered, [&] { ++reports; });
  QObject::connect(tester, &QAction::triggered, [&] { ++tests; });
  aboutToShow(help);
  CHECK(item("revampedBugReportAction")->isVisible());
  const QString reportTip = item("revampedBugReportAction")->toolTip();
  CHECK(help->toolTipsVisible());
  CHECK(reportTip.contains("ZIP") && reportTip.contains("copy the summary"));
  CHECK(reportTip.contains("Check each file for private information before sharing."));
  CHECK(!reportTip.contains("without your private data"));
  CHECK(item("revampedTesterModeAction")->isVisible());
  item("revampedBugReportAction")->trigger();
  item("revampedTesterModeAction")->trigger();
  CHECK(reports == 1 && tests == 1);

  // the guide, and where its buttons lead
  mw::calls.clear();
  item("revampedGuideAction")->trigger();
  CHECK(mw::called("guide "));
  const auto follow = RevampedGuide::lastAction;
  CHECK(static_cast<bool>(follow));
  if (!follow) {
    return;
  }
  const auto leads = [&](const QString& id, const QString& to) {
    mw::calls.clear();
    follow(id);
    if (!to.isEmpty()) {
      CHECK(mw::called(to));
    }
  };
  leads("settings:nexus", "settings exec");
  CHECK(qApp->property("revampedSettingsStartPage").toString() == "nexus");
  leads("instances", "instances exec");
  leads("install", "install mod ");
  leads("profiles", "profiles exec");
  leads("executables", "executables exec");
  mw::ToolPlugin unused("unused", "Unused");
  leads("collections", "collection browser 1");
  leads("wabbajack", "wabbajack browser");
  {
    OnDialog on([](QDialog* d) {
      CHECK(d->objectName() == "EldenRingGuideDialog");
    });
    leads("game-guide", {});
    CHECK(on.seen == 1);
  }
  leads("bugreport", {});
  CHECK(reports == 2);
  delete report;
  {
    OnDialog on([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text().contains(
          "MO2 Revamped Information plugin"));
    });
    leads("bugreport", {});
    CHECK(on.seen == 1);
  }
  mw::calls.clear();
  follow("something else");
  CHECK(mw::calls.isEmpty());
}

// what the menu has for a game with a page of its own, a wiki, or Elden Ring's guide
void helpForGames()
{
  {
    World w("help-game");
    w.game.m_support          = "https://example.invalid/wiki";
    RevampedGuide::topicOfGame = "skyrim";
    MainWindow& win           = w.open();
    QMenu* help               = act(win, "actionHelp")->menu();
    QAction* game             = child<QAction>(*help, "revampedGameHelpAction");
    CHECK(game->text() == "Help for Skyrim Special Edition");
    mw::calls.clear();
    game->trigger();
    CHECK(mw::called("guide skyrim"));
    QAction* wiki = child<QAction>(*help, "gameSupportWikiAction");
    wiki->trigger();
    waitFor([] { return mw::called("shell https://example.invalid/wiki"); });
    CHECK(mw::called("shell https://example.invalid/wiki"));
    CHECK(help->findChild<QAction*>("eldenRingGuideAction") == nullptr);
    RevampedGuide::topicOfGame.clear();
  }
  for (const QString shortName : {"eldenring", "nightreign"}) {
    World w("help-" + shortName);
    w.game.m_shortName = shortName;
    MainWindow& win    = w.open();
    QMenu* help        = act(win, "actionHelp")->menu();
    QAction* guide     = child<QAction>(*help, "eldenRingGuideAction");
    const QString title =
        shortName == "nightreign" ? "Nightreign guide" : "Elden Ring guide";
    CHECK(guide->text() == title);
    {
      OnDialog on([&](QDialog* d) { CHECK(d->windowTitle() == title); });
      guide->trigger();
      CHECK(on.seen == 1);
    }
    // the help on the interface, in the game's own words
    const auto whats = [&](const char* name) {
      return child<QWidget>(win, name)->whatsThis();
    };
    CHECK(whats("profileBox").startsWith("Choose a profile to switch"));
    CHECK(whats("savegameList").contains("Save isolation"));
    CHECK(whats("modList").startsWith("Installed Elden Ring mods") ==
          (shortName == "eldenring"));
    CHECK(act(win, "actionTool")->whatsThis().contains("Save Isolation") ==
          (shortName == "eldenring"));
    // and again after the language changes
    child<QWidget>(win, "profileBox")->setWhatsThis("?");
    emit w.settings->languageChanged("en_US");
    CHECK(whats("profileBox").startsWith("Choose a profile to switch"));
    // the Data tab first
    win.show();
    QTest::qWait(40);
    auto* tabs = child<QTabWidget>(win, "tabWidget");
    CHECK(tabs->currentWidget() == win.findChild<QWidget*>("dataTab"));
  }
}
