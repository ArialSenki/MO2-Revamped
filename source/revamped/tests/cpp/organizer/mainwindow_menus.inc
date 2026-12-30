// MO2 Revamped: the main window's tests of the menus and windows opened from the command
// bar (the folders, programs, Settings, Nexus, collections and Wabbajack lists), the
// categories, and what waits for the window: a collection left half done, a crash report,
// the first steps (not shipped). Part of mainwindow_test.cpp, after
// mainwindow_backups.inc; uses mainwindow_window.inc's helpers and Dialogs.

// ---- the window's own functions, called as MO2 calls them (an explicit instantiation
// may name private members)

template <class Tag, typename Tag::Type Member>
struct Reach
{
  friend typename Tag::Type member(Tag) { return Member; }
};
#define MAINWINDOW_MEMBER(name, ...)                                                     \
  struct name##Member                                                                    \
  {                                                                                      \
    using Type = __VA_ARGS__;                                                            \
    friend Type member(name##Member);                                                    \
  };                                                                                     \
  template struct Reach<name##Member, &MainWindow::name>;

MAINWINDOW_MEMBER(openCollection, void (MainWindow::*)(const QString&, bool, int))
MAINWINDOW_MEMBER(openPendingCollection, void (MainWindow::*)(int))
MAINWINDOW_MEMBER(noticeLastCrash, void (MainWindow::*)(int))
MAINWINDOW_MEMBER(offerFirstSteps, void (MainWindow::*)(int, int))
MAINWINDOW_MEMBER(browseCollections, void (MainWindow::*)())
MAINWINDOW_MEMBER(askForCollection, void (MainWindow::*)())
MAINWINDOW_MEMBER(browseWabbajackLists, void (MainWindow::*)())
MAINWINDOW_MEMBER(askForWabbajackList, void (MainWindow::*)())
MAINWINDOW_MEMBER(openWabbajackList, void (MainWindow::*)(const QString&))
MAINWINDOW_MEMBER(createProfileBackup, void (MainWindow::*)(bool, bool))

// a backup of neither the mod list nor the plugin order: nothing is made or said
void backupOfNothing()
{
  Backups b("backups-nothing", true);
  Dialogs d;
  (b.win->*member(createProfileBackupMember{}))(false, false);
  CHECK(d.extra == 0 && d.titles.isEmpty());
  CHECK(b.of("modlist.txt").isEmpty() && b.of("plugins.txt").isEmpty());
}

// ---- helpers

QString collectionPage(const QString& slug, int revision = 0)
{
  return "https://www.nexusmods.com/games/skyrimspecialedition/collections/" + slug +
         (revision > 0 ? QString("/revisions/%1").arg(revision) : QString());
}

// a path as the shell is given it
QString shellPath(const QString& path)
{
  return "shell " + QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
}

// the open windows of a class that haven't been taken away yet
template <class T>
void closeAll(MainWindow& win)
{
  for (T* d : win.findChildren<T*>()) {
    delete d;
  }
}

void setOffered(World& w, bool offered)
{
  QSettings(w.settings->filename(), QSettings::IniFormat)
      .setValue("Settings/revamped_first_steps_offered", offered);
}

bool wasOffered(World& w)
{
  return QSettings(w.settings->filename(), QSettings::IniFormat)
      .value("Settings/revamped_first_steps_offered", false)
      .toBool();
}

// =============================================================================
// the game guide's logo, the repository, and what the window is asked to do

void guideLogo()
{
  const QString app       = QCoreApplication::applicationDirPath();
  const QString icon      = app + "/resources/mo_icon.png";
  const QString splash    = app + "/splash.png";
  const bool hadResources = QDir(app + "/resources").exists();
  CHECK(!QFile::exists(icon) && !QFile::exists(splash));
  QDir().mkpath(app + "/resources");
  const auto picture = [](const QString& path, Qt::GlobalColor color) {
    QPixmap p(64, 64);
    p.fill(color);
    CHECK(p.save(path));
  };
  World w("guidelogo");
  w.game.m_shortName = "eldenring";
  MainWindow& win    = w.open();
  auto* guide        = child<QAction>(win, "eldenRingGuideAction");
  const auto logo    = [&] {
    QImage image;
    OnDialog on([&](QDialog* d) {
      image = d->findChild<QLabel*>("eldenRingGuideLogo")->pixmap().toImage();
    });
    guide->trigger();
    CHECK(on.seen == 1);
    return image;
  };
  CHECK(logo().isNull());
  picture(splash, Qt::red);
  QImage shown = logo();
  CHECK(shown.size() == QSize(34, 34) && shown.pixelColor(17, 17) == QColor(Qt::red));
  picture(icon, Qt::green);
  shown = logo();
  CHECK(!shown.isNull() && shown.pixelColor(17, 17) == QColor(Qt::green));
  QFile::remove(icon);
  QFile::remove(splash);
  if (!hadResources) {
    QDir(app).rmdir("resources");
  }
}

void windowRequests()
{
  World w("requests");
  auto saves        = std::make_shared<FakeLocalSaves>();
  auto invalidation = std::make_shared<FakeInvalidation>();
  w.plugins.gameFeatures().features = {saves, invalidation};
  MainWindow& win                   = w.open();

  mw::calls.clear();
  CHECK(invoke(win, "revampedRepositoryTriggered"));
  CHECK(mw::called("shell https://github.com/ArialSenki/MO2-Revamped"));

  // the files being read: the window waits, with the progress in the status bar
  auto* status = static_cast<StatusBar*>(child<QStatusBar>(win, "statusBar"));
  DirectoryRefreshProgress progress;
  progress.done    = false;
  progress.percent = 40;
  emit w.core->refresher.progress(&progress);
  CHECK(!win.isEnabled());
  CHECK(status->progress == 40);
  progress.done = true;
  emit w.core->refresher.progress(&progress);
  CHECK(win.isEnabled());
  CHECK(status->progress == 100);

  // asked by plugins and dialogs through the interface
  IUserInterface& ui = win;
  ui.setWindowEnabled(false);
  CHECK(!win.isEnabled());
  ui.setWindowEnabled(true);
  CHECK(win.isEnabled());
  // a window not on screen doesn't close
  CHECK(!ui.closeWindow());

  // after the Profiles window the profile's saves and archive invalidation are prepared
  saves->prepared = invalidation->prepared = 0;
  saves->changed = invalidation->changed = false;
  mw::calls.clear();
  act(win, "actionAdd_Profile")->trigger();
  CHECK(saves->prepared == 1 && invalidation->prepared == 1);
  CHECK(mw::count("saves refresh") == 1);
  QTest::qWait(30);
  CHECK(!mw::called("refresh 1"));
  saves->changed = invalidation->changed = true;
  mw::calls.clear();
  act(win, "actionAdd_Profile")->trigger();
  CHECK(mw::count("saves refresh") == 2);
  waitFor([] { return mw::called("refresh 1"); });
  CHECK(mw::called("refresh 1"));
  // no profile left when it closes: it opens again until there is one
  const QString folder = w.instance + "/profiles/Default";
  int execs            = 0;
  ProfilesDialog::onExec = [&] {
    if (++execs == 1) {
      CHECK(QDir().rename(folder, w.root + "/away"));
    } else {
      CHECK(QDir().rename(w.root + "/away", folder));
    }
  };
  act(win, "actionAdd_Profile")->trigger();
  CHECK(execs == 2);
  CHECK(child<QComboBox>(win, "profileBox")->currentText() == "Default");
  ProfilesDialog::onExec = nullptr;
}

// =============================================================================
// programs a mod brings: listed once the files have been read

void programsFromMods()
{
  World w("launchers");
  addProgram(w, "Game");
  addProgram(w, "Chosen");
  const QString mods = w.instance + "/mods";
  kit::write(mods + "/Online/Root/online.exe");
  kit::write(mods + "/Online/Root/second.exe");
  kit::write(mods + "/Off/Root/offline.exe");
  ModInfo::updateFromDisc(mods, *w.core, false, 1);
  kit::write(w.instance + "/profiles/Default/modlist.txt", "-Off\r\n+Online\r\n");
  w.profile->refreshModStatus();
  // a folder that appeared since the mods were read
  kit::write(mods + "/Newer/Root/newer.exe");
  const QString game = w.root + "/game/";
  kit::write(game + "tool.exe");
  w.game.m_executables = {
      MOBase::ExecutableInfo("Tool", QFileInfo(game + "tool.exe")),
      MOBase::ExecutableInfo("Online play", QFileInfo(game + "online.exe")),
      MOBase::ExecutableInfo("Offline", QFileInfo(game + "offline.exe")),
      MOBase::ExecutableInfo("Newer", QFileInfo(game + "newer.exe"))};
  MainWindow& win = w.open();
  auto* programs  = child<QComboBox>(win, "executablesListBox");
  programs->setCurrentIndex(programs->findText("Chosen"));
  emit w.core->directoryStructureReady();
  CHECK(programs->findText("Tool") > 0);
  CHECK(programs->findText("Online play") > 0);
  // not from a disabled mod, nor from a folder the profile knows nothing of
  CHECK(programs->findText("Offline") < 0);
  CHECK(programs->findText("Newer") < 0);
  // the program chosen stays
  CHECK(programs->currentText() == "Chosen");
  CHECK(kit::read(w.settings->filename()).contains("Online play"));
  CHECK(mw::called("data tab tree"));
  // nothing new: the list is left as it is
  const int count = programs->count();
  emit w.core->directoryStructureReady();
  CHECK(programs->count() == count);
  // no profile: nothing from any mod
  w.game.m_executables.append(
      MOBase::ExecutableInfo("Second", QFileInfo(game + "second.exe")));
  w.core->profile = nullptr;
  emit w.core->directoryStructureReady();
  CHECK(programs->findText("Second") < 0);
  w.core->profile = w.profile.get();
  emit w.core->directoryStructureReady();
  CHECK(programs->findText("Second") > 0);
  CHECK(programs->currentText() == "Chosen");
}

// =============================================================================
// mods installed, renamed and their files moved

void modUpdatesAfterInstall()
{
  World w("installed");
  const QString mods = w.instance + "/mods";
  kit::write(mods + "/From Nexus/meta.ini", "[General]\nmodid=5\nrepository=Nexus\n");
  kit::write(mods + "/Own/meta.ini", "[General]\nmodid=0\n");
  kit::write(mods + "/Elsewhere/meta.ini", "[General]\nmodid=7\nrepository=Other\n");
  ModInfo::updateFromDisc(mods, *w.core, false, 1);
  w.open();
  const auto installed = [&](const QString& name) {
    mw::calls.clear();
    emit w.core->modInstalled(name);
    return mw::count("check mods for updates");
  };
  w.settings->interface().setCheckUpdateAfterInstallation(false);
  CHECK(installed("From Nexus") == 0);
  w.settings->interface().setCheckUpdateAfterInstallation(true);
  CHECK(installed("From Nexus") == 1);
  CHECK(mw::called("check mods for updates 1"));
  // a collection's mods name their files: no check for each of them
  for (const char* property : {"mo2r.collectionInstall", "mo2r.collectionQuiet"}) {
    qApp->setProperty(property, true);
    CHECK(installed("From Nexus") == 0);
    qApp->setProperty(property, QVariant());
  }
  CHECK(installed("Not there") == 0);
  kit::logLines().clear();
  CHECK(installed("Own") == 0);
  CHECK(installed("Elsewhere") == 0);
  CHECK(kit::logHas("Skipping automatic Nexus update check for 'Own'", false));
  CHECK(kit::logHas("Skipping automatic Nexus update check for 'Elsewhere'"));
}

void modMoves()
{
  World w("moves");
  const QString mods      = w.instance + "/mods";
  const QString overwrite = w.instance + "/overwrite";
  kit::write(overwrite + "/moved.txt", "moved");
  kit::write(overwrite + "/stays.txt", "stays");
  kit::write(mods + "/Old name/own.txt");
  kit::write(mods + "/Target/other.txt");
  ModInfo::updateFromDisc(mods, *w.core, false, 1);
  MOShared::DirectoryStats stats;
  MOShared::DirectoryEntry files(L"data", nullptr, 0);
  files.addFromOrigin(L"Overwrite", QDir::toNativeSeparators(overwrite).toStdWString(), 3,
                      stats);
  files.addFromOrigin(L"Old name",
                      QDir::toNativeSeparators(mods + "/Old name").toStdWString(), 1, stats);
  files.addFromOrigin(L"Target", QDir::toNativeSeparators(mods + "/Target").toStdWString(),
                      2, stats);
  w.core->directory = &files;
  kit::write(w.instance + "/profiles/Default/modlist.txt", "+Old name\r\n+Target\r\n");
  w.open();

  // the origin takes the mod's new name, with its folder
  CHECK(QDir().rename(mods + "/Old name", mods + "/New name"));
  emit w.core->mods.modRenamed("Old name", "New name");
  CHECK(files.originExists(L"New name") && !files.originExists(L"Old name"));
  if (files.originExists(L"New name")) {
    CHECK(QString::fromStdWString(files.getOriginByName(L"New name").getPath())
              .endsWith("New name"));
  }
  // a mod the files' list doesn't have: only the profiles' lists
  emit w.core->mods.modRenamed("Nowhere", "Somewhere");
  CHECK(!files.originExists(L"Somewhere"));

  // a file moved from Overwrite to a mod: the file list says the mod has it
  CHECK(QFile::rename(overwrite + "/moved.txt", mods + "/Target/moved.txt"));
  emit w.core->mods.fileMoved("moved.txt", "Overwrite", "Target");
  const auto moved = files.findFile(L"moved.txt");
  CHECK(moved.get() != nullptr);
  if (moved.get() != nullptr) {
    CHECK(moved->getOrigin() == files.getOriginByName(L"Target").getID());
    CHECK(moved->getAlternatives().empty());
  }
  // from or to a mod the list doesn't have: what is known stays
  emit w.core->mods.fileMoved("stays.txt", "Nowhere", "Nowhere either");
  const auto stays = files.findFile(L"stays.txt");
  CHECK(stays.get() != nullptr &&
        stays->getOrigin() == files.getOriginByName(L"Overwrite").getID());
  // a path that is no file (a folder)
  emit w.core->mods.fileMoved("meshes", "Overwrite", "Target");
  w.core->directory = nullptr;
}

// =============================================================================
// the folders menu

void foldersMenu()
{
  const QString app       = QCoreApplication::applicationDirPath();
  const bool hadPlugins   = QDir(app + "/plugins").exists();
  const bool hadSheets    = QDir(app + "/stylesheets").exists();
  const QString data      = qApp->property("dataPath").toString();
  QDir().mkpath(app + "/plugins");
  QDir().mkpath(app + "/stylesheets");
  QDir().mkpath(data + "/logs");
  const auto native = [](const QString& path) {
    return QDir::toNativeSeparators(QDir::cleanPath(path));
  };
  {
    World w("folders");
    w.game.m_documents = w.root + "/documents/My Games/Skyrim";
    w.game.m_inis      = {"Skyrim.ini"};
    QDir().mkpath(w.game.m_documents);
    QDir().mkpath(w.instance + "/downloads");
    kit::write(w.instance + "/profiles/Default/Skyrim.ini");
    w.profile->storeSetting("", "LocalSettings", false);
    MainWindow& win = w.open();
    auto* menu      = child<QMenu>(win, "openFolderMenuPopup");
    CHECK(entries(menu) == QStringList({"Game", "My Games", "INI files", "-", "Instance",
                                        "Mods", "Profile", "Downloads", "-",
                                        "Program folder", "Plugins", "Stylesheets", "Logs"}));
    const auto opens = [&](const char* title, const QString& folder, const QString& says) {
      aboutToShow(menu);
      QAction* a = entry(menu, title);
      CHECK(a != nullptr);
      if (a == nullptr) {
        std::printf("no entry %s among %s\n", title,
                    qUtf8Printable(entries(menu).join(", ")));
        return;
      }
      CHECK(a->toolTip() == says + "\n" + native(folder));
      if (a->toolTip() != says + "\n" + native(folder)) {
        std::printf("%s: %s\n", title, qUtf8Printable(a->toolTip()));
      }
      mw::calls.clear();
      a->trigger();
      CHECK(mw::called(shellPath(folder)));
      if (!mw::called(shellPath(folder))) {
        std::printf("%s: %s\n", title, qUtf8Printable(mw::calls.join(" | ")));
      }
    };
    const QString profile = w.instance + "/profiles/Default";
    opens("Game", w.root + "/game", "Open the active game's installation folder.");
    opens("My Games", w.game.m_documents, "Open the game's documents folder.");
    opens("INI files", w.game.m_documents, "Open the INI folder used by the active profile.");
    // the profile's own INI files
    w.profile->storeSetting("", "LocalSettings", true);
    opens("INI files", profile, "Open the INI folder used by the active profile.");
    opens("Instance", data, "Open this MO2 instance's data folder.");
    opens("Mods", w.settings->paths().mods(), "Open this instance's managed mods folder.");
    opens("Profile", profile, "Open the selected profile's folder.");
    opens("Downloads", w.settings->paths().downloads(),
          "Open this instance's downloaded archives folder.");
    opens("Program folder", app, "Open the MO2 program folder.");
    opens("Plugins", app + "/plugins", "Open the MO2 plugins folder.");
    opens("Stylesheets", app + "/stylesheets", "Open the installed stylesheets folder.");
    opens("Logs", data + "/logs", "Open this MO2 instance's logs folder.");
  }
  {
    // the documents are the saves (Elden Ring): the profile's saves, and no INI files
    World w("folders-saves");
    w.game.m_saves  = w.game.m_documents;
    MainWindow& win = w.open();
    const QString saves = w.root + "/profile saves";
    QDir().mkpath(saves);
    SavesTab::last->savesDir = QDir(saves);
    auto* menu               = child<QMenu>(win, "openFolderMenuPopup");
    CHECK(entry(menu, "INI files") == nullptr);
    CHECK(entry(menu, "My Games") == nullptr);
    QAction* a = entry(menu, "Saves");
    CHECK(a != nullptr);
    if (a != nullptr) {
      aboutToShow(menu);
      CHECK(a->toolTip() == "Open the saves folder this profile uses.\n" + native(saves));
      mw::calls.clear();
      a->trigger();
      CHECK(mw::called(shellPath(saves)));
    }
  }
  {
    // documents of its own, not in "My Games"
    World w("folders-documents");
    MainWindow& win = w.open();
    CHECK(entry(child<QMenu>(win, "openFolderMenuPopup"), "Documents") != nullptr);
  }
  if (!hadPlugins) {
    QDir(app).rmdir("plugins");
  }
  if (!hadSheets) {
    QDir(app).rmdir("stylesheets");
  }
}

// =============================================================================
// the chosen program's shortcuts

void programShortcuts()
{
  env::Shortcut::made.clear();
  {
    World w("shortcuts");
    addProgram(w, "Game");
    MainWindow& win = w.open();
    auto* menu      = child<QMenu>(win, "menuRun");
    const auto pick = [&](const char* title) {
      aboutToShow(menu);
      QAction* a = entry(menu, title);
      CHECK(a != nullptr);
      if (a != nullptr) {
        a->trigger();
      }
    };
    pick("Toolbar and Menu");
    CHECK(w.core->executables.get("Game").isShownOnToolbar());
    CHECK(entry(menu, "Game") != nullptr);
    pick("Toolbar and Menu");
    CHECK(!w.core->executables.get("Game").isShownOnToolbar());
    CHECK(entry(menu, "Game") == nullptr);
    mw::calls.clear();
    pick("Desktop");
    pick("Start Menu");
    CHECK(mw::called("shortcut Game 1") && mw::called("shortcut Game 2"));
  }
  {
    // no program to make one of
    World w("shortcuts-none");
    MainWindow& win = w.open();
    mw::calls.clear();
    CHECK(invoke(win, "linkToolbar"));
    CHECK(invoke(win, "linkDesktop"));
    CHECK(invoke(win, "linkMenu"));
    CHECK(mw::count("shortcut ") == 0);
  }
  env::Shortcut::made.clear();
}

// =============================================================================
// what the Settings window changed

void settingsChanged()
{
  World w("settings-changed");
  w.settings->setCheckForUpdates(true);
  w.settings->setUpdateChannel(UpdateChannel::Stable);
  w.core->downloads.outputDirectory = w.settings->paths().downloads();
  MainWindow& win                   = w.open();
  auto* status    = static_cast<StatusBar*>(child<QStatusBar>(win, "statusBar"));
  const auto restart = QString("exit %1").arg(ExitFlags(Exit::Restart).toInt());
  const auto change  = [&](std::function<void(Settings&)> f) {
    mw::calls.clear();
    MessageDialog::shown.clear();
    SettingsDialog::onExec = std::move(f);
    act(win, "actionSettings")->trigger();
    SettingsDialog::onExec = nullptr;
    CHECK(mw::called("settings exec"));
  };
  // nothing changed: no folder moves, nothing is read again or looked for
  change([](Settings&) {});
  CHECK(mw::count("refresh 1") == 0 && mw::count("downloads in ") == 0);
  CHECK(!mw::called("check updates") && !mw::called("cycle diagnostics"));
  CHECK(mw::called("refresh lists"));
  // another language: MO2 offers to restart
  {
    Dialogs d({press("Later")});
    change([](Settings& s) { s.interface().setLanguage("de"); });
    CHECK(d.done() && d.saw("Language changed"));
    CHECK(mw::count("exit ") == 0);
  }
  {
    Dialogs d({press("Restart now")});
    change([](Settings& s) { s.interface().setLanguage("fr"); });
    CHECK(d.done());
    CHECK(mw::called(restart));
  }
  w.settings->interface().setLanguage("en_US");

  // the downloads folder doesn't move while a download runs
  const QString before = w.settings->paths().downloads();
  const QString moved  = w.root + "/new downloads";
  QDir().mkpath(moved);
  w.core->downloads.inProgress = true;
  change([&](Settings& s) { s.paths().setDownloads(moved); });
  CHECK(MessageDialog::shown ==
        QStringList({"Can't change download directory while downloads are in progress!"}));
  CHECK(w.settings->paths().downloads() == before);
  CHECK(mw::count("downloads in ") == 0);
  CHECK(mw::called("installer downloads " + before));
  w.core->downloads.inProgress = false;
  change([&](Settings& s) { s.paths().setDownloads(moved); });
  CHECK(MessageDialog::shown.isEmpty());
  CHECK(mw::called("downloads in " + w.settings->paths().downloads()));
  CHECK(mw::called("installer downloads " + w.settings->paths().downloads()));

  // another mods folder, or the game's own files shown or not: read again
  const QString mods = w.root + "/new mods";
  QDir().mkpath(mods);
  change([&](Settings& s) { s.paths().setMods(mods); });
  CHECK(mw::called("refresh 1"));
  CHECK(mw::called("installer mods " + w.settings->paths().mods()));
  const bool foreign = w.settings->interface().displayForeign();
  change([&](Settings& s) { s.interface().setDisplayForeign(!foreign); });
  CHECK(mw::called("refresh 1"));

  // the archives' files in the Data tab
  auto* archives = child<QCheckBox>(win, "dataTabShowFromArchives");
  change([](Settings& s) { s.setArchiveParsing(true); });
  CHECK(archives->isEnabled() && archives->isChecked());
  CHECK(mw::called("refresh 1"));
  change([](Settings& s) { s.setArchiveParsing(false); });
  CHECK(!archives->isEnabled() && !archives->isChecked());
  CHECK(mw::called("refresh 1"));

  // the cache, the proxy, the dumps kept
  const QString cache = w.root + "/new cache";
  change([&](Settings& s) { s.paths().setCache(cache); });
  CHECK(NexusInterface::instance().cacheDirectory == w.settings->paths().cache());
  const bool system = QNetworkProxyFactory::usesSystemConfiguration();
  change([](Settings& s) { s.network().setUseProxy(true); });
  CHECK(QNetworkProxyFactory::usesSystemConfiguration());
  change([](Settings& s) { s.network().setUseProxy(false); });
  CHECK(!QNetworkProxyFactory::usesSystemConfiguration());
  QNetworkProxyFactory::setUseSystemConfiguration(system);
  change([](Settings& s) {
    s.diagnostics().setMaxCoreDumps(s.diagnostics().maxCoreDumps() + 1);
  });
  CHECK(mw::called("cycle diagnostics"));

  // the update check: switched off nothing says there is one; switched on, or another
  // channel, looks again
  w.core->selfUpdater.releases = {{"v9.0.0", "Nine", "New"}};
  emit w.core->selfUpdater.updateAvailable();
  CHECK(status->updateAvailable);
  closeAll<UpdateNoticeDialog>(win);
  change([](Settings& s) { s.setCheckForUpdates(false); });
  CHECK(!status->updateAvailable);
  CHECK(!mw::called("check updates"));
  change([](Settings& s) { s.setCheckForUpdates(true); });
  CHECK(mw::called("check updates"));
  change([](Settings& s) { s.setUpdateChannel(UpdateChannel::Beta); });
  CHECK(mw::called("check updates"));

  // An old beta notice cannot describe the stable channel while offline.
  w.core->selfUpdater.releases = {{"v9.0.0-rc.1", "Nine", "Changes"}};
  emit w.core->selfUpdater.updateAvailable();
  CHECK(status->updateAvailable);
  change([](Settings& s) {
    s.network().setOfflineMode(true);
    s.setUpdateChannel(UpdateChannel::Stable);
  });
  CHECK(!status->updateAvailable);
  CHECK(!mw::called("check updates"));
  change([](Settings& s) { s.network().setOfflineMode(false); });
  CHECK(mw::count("check updates") == 1);
}

// =============================================================================
// categories

void categoriesFromNexus()
{
  World w("nexuscategories");
  MainWindow& win = w.open();
  auto& factory   = CategoryFactory::instance();
  CategoriesDialog dialog;
  // Loading in the editor and importing on first start use the same domain.
  mw::calls.clear();
  factory.refreshNexusCategories(&dialog);
  CHECK(mw::called("nexus game info SkyrimSE"));
  CHECK(mw::count("categories request ") == 1);
  w.game.m_primary = {"Skyrim"};
  mw::calls.clear();
  factory.refreshNexusCategories(&dialog);
  CHECK(mw::called("nexus game info SkyrimSE"));
  CHECK(!mw::called("nexus game info Skyrim"));
  w.game.m_nexus = "";
  mw::calls.clear();
  factory.refreshNexusCategories(&dialog);
  CHECK(mw::called("nexus game info Skyrim"));
  for (const bool offline : {false, true}) {
    w.settings->network().setOfflineMode(offline);
    w.settings->nexus().setCategoryMappings(offline);
    mw::calls.clear();
    factory.refreshNexusCategories(&dialog);
    CHECK(mw::count("nexus game info ") == 0);
    CHECK(mw::called("categories request -1"));
  }
}

// the command bar's Nexus button
void nexusButton()
{
  World w("nexusbutton");
  w.game.m_shortName = "Enderal";
  w.game.m_nexus     = "enderal";
  w.game.m_primary   = {"Skyrim"};
  MainWindow& win    = w.open();
  mw::calls.clear();
  act(win, "actionNexus")->trigger();
  CHECK(mw::called("shell https://www.nexusmods.com/enderal"));
  // not while a program runs with MO2 locked (Ctrl+N is the window's own)
  UILocker::instance().isLocked = true;
  mw::calls.clear();
  CHECK(invoke(win, "on_actionNexus_triggered"));
  CHECK(mw::count("shell ") == 0);
  UILocker::instance().isLocked = false;
}

// Skyrim VR, Fallout 4 VR and TTW have no Nexus page of their own
struct Pageless
{
  const char* game;
  QStringList sources, takes;
  const char* page;
};

const std::vector<Pageless>& pageless()
{
  static const std::vector<Pageless> games = {
      {"SkyrimVR", {"SkyrimSE"}, {"Skyrim", "SkyrimSE"}, "SkyrimSE"},
      {"Fallout4VR", {}, {"Fallout4"}, "Fallout4"},
      {"TTW", {"FalloutNV"}, {"FalloutNV", "Fallout3"}, "FalloutNV"}};
  return games;
}

void setPageless(World& w, const Pageless& p)
{
  w.game.m_shortName = p.game;
  w.game.m_nexus     = "";
  w.game.m_primary   = p.sources;
  w.game.m_valid     = p.takes;
  NexusInterface::instance().withoutPage = {p.game};
}

// the first start's "import the categories" of the window
void importFromNexus(MainWindow& win)
{
  CHECK(QMetaObject::invokeMethod(&win, "importCategories", Qt::DirectConnection,
                                  Q_ARG(bool, false)));
}

void pagelessCategories()
{
  auto& factory = CategoryFactory::instance();
  for (const Pageless& p : pageless()) {
    World w(QString("categories-") + p.game);
    setPageless(w, p);
    MainWindow& win     = w.open();
    const QString asked = QString("nexus game info ") + p.page;
    // the first start's import, and the categories window's
    mw::calls.clear();
    importFromNexus(win);
    CHECK(mw::called(asked));
    if (!mw::called(asked)) {
      std::printf("%s: %s\n", p.game, qUtf8Printable(mw::calls.join(" | ")));
    }
    CategoriesDialog dialog;
    mw::calls.clear();
    factory.refreshNexusCategories(&dialog);
    CHECK(mw::called(asked));
  }
  NexusInterface::instance().withoutPage.clear();
  // a game with a page of its own imports its own, as does one with no other to ask
  for (const auto& [game, nexus] : std::vector<std::pair<QString, QString>>{
           {"Enderal", "enderal"}, {"Elsewhere", ""}}) {
    World w("categories-" + game);
    w.game.m_shortName = game;
    w.game.m_nexus     = nexus;
    if (!nexus.isEmpty()) {
      w.game.m_primary = {"Skyrim"};
    }
    MainWindow& win = w.open();
    mw::calls.clear();
    importFromNexus(win);
    CHECK(mw::called("nexus game info " + game));
  }
}

void pagelessNexusButton()
{
  for (const Pageless& p : pageless()) {
    World w(QString("button-") + p.game);
    setPageless(w, p);
    MainWindow& win   = w.open();
    const QString url = "shell https://www.nexusmods.com/" + QString(p.page).toLower();
    mw::calls.clear();
    act(win, "actionNexus")->trigger();
    CHECK(mw::called(url));
    if (!mw::called(url)) {
      std::printf("%s: %s\n", p.game, qUtf8Printable(mw::calls.join(" | ")));
    }
  }
  NexusInterface::instance().withoutPage.clear();
}

void categoriesRemoved()
{
  World w("removedcategories");
  auto& factory      = CategoryFactory::instance();
  const QString data = qApp->property("dataPath").toString();
  const QString file = data + "/categories.dat";
  kit::write(file, "5|Gone later||0\n77|Kept||0\n");
  factory.loadCategories();
  const QString mod = w.instance + "/mods/A mod";
  kit::write(mod + "/meta.ini", "[General]\ncategory=\"5,77,\"\n");
  ModInfo::updateFromDisc(w.instance + "/mods", *w.core, false, 1);
  auto info = ModInfo::getByName("A mod");
  CHECK(info != nullptr);
  w.open();
  CHECK(info->getCategories() == std::set<int>({5, 77}));
  // the categories window saved without one of them; a mod just removed is still listed
  kit::write(file, "77|Kept||0\n");
  factory.loadCategories();
  w.core->mods.gone = {"Removed mod"};
  mw::calls.clear();
  factory.saveCategories();
  CHECK(info->getCategories() == std::set<int>({77}));
  CHECK(info->primaryCategory() == 77);
  CHECK(mw::count("modlist change") == 1);
  // A rename also changes the Category column, even though no IDs disappeared.
  kit::write(file, "77|Renamed||0\n");
  factory.loadCategories();
  mw::calls.clear();
  factory.saveCategories();
  CHECK(info->primaryCategory() == 77);
  CHECK(mw::count("modlist change") == 1);
  QFile::remove(file);
  QFile::remove(data + "/nexuscatmap.dat");
  factory.loadCategories();
}

// =============================================================================
// the collection a new instance was made for, and one left half done

void pendingCollection()
{
  CollectionSession::pending.clear();
  CollectionSession::unfinished.reset();
  World w("pendingcollection");
  setOffered(w, true);
  w.settings->interface().setThemeChoicePromptCompleted(true);
  CollectionSession::pending = collectionPage("fromnew1");
  mw::calls.clear();
  MainWindow& win = w.open();
  win.show();
  // not at once: the first start's own questions come first
  QTest::qWait(600);
  CHECK(mw::count("collection fromnew1") == 0);
  waitFor([] { return mw::count("collection fromnew1") > 0; }, 6000);
  CHECK(mw::count("collection fromnew1") == 1);
  CHECK(mw::called("collection autostart 1"));
  CHECK(CollectionSession::pending.isEmpty());
  const auto look = [&] { (win.*member(openPendingCollectionMember{}))(2); };

  CollectionSession::Unfinished left;
  left.link      = collectionPage("halfdone1");
  left.name      = "Half done";
  left.statePath = w.root + "/state.json";
  left.done      = 2;
  left.total     = 5;
  CollectionSession::unfinished = left;
  // a collection's window is open: nothing is asked
  {
    Dialogs d;
    look();
    CHECK(d.titles.isEmpty());
  }
  closeAll<CollectionDialog>(win);
  mw::calls.clear();
  {
    Dialogs d({press("Not now")});
    look();
    CHECK(d.done() && d.saw("Unfinished collection"));
    CHECK(d.saw("The collection \"Half done\" wasn't finished the last time (2 of 5 mods "
                "done). Continue installing it?"));
    CHECK(mw::count("collection ") == 0 && mw::count("stop resume") == 0);
  }
  {
    Dialogs d({press("Don't ask again")});
    look();
    CHECK(d.done());
    CHECK(mw::called("stop resume " + left.statePath));
    CHECK(mw::count("collection halfdone1") == 0);
  }
  left.total = 0;
  CollectionSession::unfinished = left;
  {
    Dialogs d({press("Continue")});
    look();
    CHECK(d.done());
    CHECK(d.saw("The collection \"Half done\" wasn't finished the last time. Continue "
                "installing it?"));
    CHECK(mw::called("collection halfdone1"));
    CHECK(mw::called("collection autostart 1"));
  }
  closeAll<CollectionDialog>(win);
  // nothing waiting and nothing left half done: nothing is asked
  CollectionSession::unfinished.reset();
  {
    Dialogs d;
    mw::calls.clear();
    look();
    CHECK(d.titles.isEmpty() && mw::count("collection ") == 0);
  }
  // not over a window that isn't there to be seen: looked for again later
  win.hide();
  CollectionSession::pending = collectionPage("waiting1");
  mw::calls.clear();
  look();
  CHECK(!CollectionSession::pending.isEmpty());
  win.show();
  waitFor([] { return mw::count("collection waiting1") > 0; }, 6000);
  CHECK(mw::count("collection waiting1") == 1);
  CollectionSession::pending.clear();
}

// =============================================================================
// the crash report the last run left

void lastCrash()
{
  World w("crash");
  setOffered(w, true);
  MainWindow& win   = w.open();
  const auto notice = [&](int tries) { (win.*member(noticeLastCrashMember{}))(tries); };
  auto none = std::make_unique<Dialogs>();
  OrganizerCore::dumpPath.clear();
  notice(0);
  // a folder that can't be made
  kit::write(w.root + "/a file");
  OrganizerCore::dumpPath = (w.root + "/a file/dumps").toStdWString();
  kit::logLines().clear();
  notice(0);
  CHECK(kit::logHas("the crash dumps folder couldn't be created", false));
  // made when it isn't there; nothing in it
  const QString dumps     = w.root + "/crashDumps";
  OrganizerCore::dumpPath = dumps.toStdWString();
  notice(0);
  CHECK(QDir(dumps).exists());
  const auto dump = [&](int n, qint64 ago) {
    const QString path = dumps + QString("/ModOrganizer-%1.dmp").arg(n);
    kit::write(path, "dump");
    QFile f(path);
    CHECK(f.open(QIODevice::ReadWrite) &&
          f.setFileTime(QDateTime::currentDateTime().addSecs(-ago),
                        QFileDevice::FileModificationTime));
    return path;
  };
  const auto marker = [&] { return kit::read(dumps + "/last-noticed.txt"); };
  // older than a week
  dump(1, 10 * 24 * 3600);
  notice(0);
  CHECK(marker().isEmpty());
  CHECK(none->titles.isEmpty());

  dump(2, 600);
  // not over a window that isn't there to be seen: asked again, for two minutes
  notice(59);
  QTest::qWait(2300);
  CHECK(marker().isEmpty() && none->titles.isEmpty());
  none.reset();
  win.show();
  kit::logLines().clear();
  {
    Dialogs d({press("Close")});
    mw::calls.clear();
    notice(0);
    CHECK(d.done() && d.saw("Mod Organizer crashed"));
    CHECK(d.texts.value(0).contains("ModOrganizer-2.dmp"));
    CHECK(!d.texts.value(0).contains("Create bug report\n"));
    CHECK(mw::count("shell ") == 0);
    CHECK(marker() == "ModOrganizer-2.dmp");
    CHECK(kit::logHas("the last run left a crash dump: ", false));
  }
  // told once
  {
    Dialogs d;
    notice(0);
    CHECK(d.titles.isEmpty());
  }
  dump(3, 500);
  {
    Dialogs d({press("Open the folder")});
    mw::calls.clear();
    notice(0);
    CHECK(d.done());
    CHECK(mw::called("shell explorer"));
    CHECK(mw::calls.join('\n').contains("ModOrganizer-3.dmp\""));
  }
  // with the Information plugin's report
  auto* report = new QAction(&win);
  report->setObjectName("mo2RevampedDiagnosticsAction");
  int reports = 0;
  QObject::connect(report, &QAction::triggered, [&] { ++reports; });
  dump(4, 400);
  {
    Dialogs d({press("Create bug report")});
    mw::calls.clear();
    notice(0);
    CHECK(d.done());
    CHECK(reports == 1);
    CHECK(mw::count("shell ") == 0);
  }
  // the mark can't be written: said, and the notice still shows
  QFile::remove(dumps + "/last-noticed.txt");
  QDir().mkpath(dumps + "/last-noticed.txt");
  dump(5, 300);
  kit::logLines().clear();
  {
    Dialogs d({press("Close")});
    notice(0);
    CHECK(d.done());
    CHECK(kit::logHas("couldn't write ", false));
    CHECK(reports == 1);
  }
  OrganizerCore::dumpPath.clear();
}

// =============================================================================
// the first steps offered to a new instance

void firstSteps()
{
  World w("firststeps");
  setOffered(w, true);
  w.settings->interface().setThemeChoicePromptCompleted(true);
  MainWindow& win  = w.open();
  const auto offer = [&](int ticks, int idle) {
    (win.*member(offerFirstStepsMember{}))(ticks, idle);
  };
  win.show();
  QTest::qWait(40);
  {
    // offered before
    Dialogs d;
    offer(1, 1);
    CHECK(d.titles.isEmpty());
  }
  setOffered(w, false);
  win.hide();
  // after four minutes of questions it gives up until the next start
  offer(120, 0);
  CHECK(!wasOffered(w));
  win.show();
  {
    // A popup must keep the offer pending even on the last idle check.
    QMenu menu(&win);
    menu.addAction("Open");
    menu.popup(win.mapToGlobal(QPoint(12, 12)));
    CHECK(QApplication::activePopupWidget() == &menu);
    Dialogs d({press("Not now")});
    offer(120, 1);
    CHECK(!wasOffered(w));
    CHECK(d.titles.isEmpty() && menu.isVisible());
    menu.close();
  }
  {
    Dialogs d({press("Not now")});
    mw::calls.clear();
    offer(1, 1);
    CHECK(d.done() && d.saw("New to MO2 Revamped?"));
    CHECK(mw::count("guide ") == 0);
    CHECK(wasOffered(w));
  }
  setOffered(w, false);
  {
    Dialogs d({press("Show the first steps")});
    mw::calls.clear();
    offer(1, 1);
    CHECK(d.done());
    CHECK(mw::count("guide ") == 1);
  }
}

// =============================================================================
// Nexus collections

void collectionBrowsing()
{
  World w("collections");
  MainWindow& win = w.open();
  {
    w.plugins.games = {};
    Dialogs d({press("OK")});
    mw::calls.clear();
    (win.*member(browseCollectionsMember{}))();
    CHECK(d.done());
    CHECK(d.saw("This game has no collections on Nexus Mods."));
    CHECK(mw::count("collection browser") == 0);
  }
  Game older, again, none;
  older.m_shortName = "Skyrim";
  older.m_nexus     = "Skyrim";
  again.m_shortName = "SkyrimGOG";
  again.m_nexus     = "SKYRIM";
  none.m_shortName  = "NoPage";
  none.m_nexus      = "";
  w.plugins.games   = {&w.game, nullptr, &older, &again, &none};
  w.game.m_valid    = {"Skyrim", "SkyrimGOG", "NoPage", "Unknown"};
  mw::calls.clear();
  (win.*member(browseCollectionsMember{}))();
  CHECK(mw::called("collection browser 2"));
  CHECK(CollectionBrowser::games == QStringList({"skyrimspecialedition", "skyrim"}));
  CHECK(CollectionBrowser::domains == QStringList({"skyrimspecialedition", "skyrim"}));
  // a collection chosen there
  CollectionBrowser::open(collectionPage("chosen01"));
  CHECK(mw::called("collection chosen01"));
  closeAll<CollectionDialog>(win);
  closeAll<CollectionBrowser>(win);
  // a game without a page of its own: only those it takes mods from
  w.game.m_nexus = "";
  (win.*member(browseCollectionsMember{}))();
  CHECK(CollectionBrowser::domains == QStringList({"skyrim"}));
  closeAll<CollectionBrowser>(win);
  w.plugins.games = {&w.game};
  w.game.m_nexus  = "skyrimspecialedition";

  // an address asked for
  const auto ask = [&] { (win.*member(askForCollectionMember{}))(); };
  CollectionDialog::asked.reset();
  mw::calls.clear();
  ask();
  CHECK(mw::called("collection asked"));
  CHECK(win.findChildren<CollectionDialog*>().isEmpty());
  CollectionDialog::asked =
      Collections::CollectionLink{"skyrimspecialedition", "asked001", 3};
  ask();
  auto* dialog = win.findChild<CollectionDialog*>();
  CHECK(dialog != nullptr);
  if (dialog != nullptr) {
    CHECK(dialog->link().slug == "asked001" && dialog->link().revision == 3);
    CHECK(dialog->link().game == "skyrimspecialedition");
  }
  closeAll<CollectionDialog>(win);
  CollectionDialog::asked = Collections::CollectionLink{"skyrim", "latest01", -1};
  ask();
  dialog = win.findChild<CollectionDialog*>();
  CHECK(dialog != nullptr && dialog->link().revision == -1);
  closeAll<CollectionDialog>(win);
  // a bare code, for the managed game
  CollectionDialog::asked = Collections::CollectionLink{QString(), "bare0001", -1};
  ask();
  dialog = win.findChild<CollectionDialog*>();
  CHECK(dialog != nullptr && dialog->link().game.isEmpty() &&
        dialog->link().slug == "bare0001");
  CollectionDialog::asked.reset();
}

void collectionWindow()
{
  World w("collectionwindow");
  MainWindow& win = w.open();
  const auto open = [&](const QString& link, bool start = false, int from = -1) {
    (win.*member(openCollectionMember{}))(link, start, from);
  };
  // the open window: the last one made
  const auto current = [&] {
    const auto all = win.findChildren<CollectionDialog*>();
    return all.isEmpty() ? nullptr : all.last();
  };
  const auto made = [](const char* slug) { return mw::count(QString("collection ") + slug); };
  {
    Dialogs d({press("OK")});
    open("not a collection");
    CHECK(d.done() && d.saw("This isn't the address of a Nexus collection."));
    CHECK(current() == nullptr);
  }
  // Correcting the game must replace the wrong-game dialog, even if the
  // collection slug and revision are unchanged.
  mw::calls.clear();
  open("nxm://fallout4/collections/shared01/revisions/2");
  CHECK(current() && current()->link().game == "fallout4");
  open("nxm://skyrimspecialedition/collections/shared01/revisions/2");
  CHECK(made("shared01") == 2);
  CHECK(current() && current()->link().game == "skyrimspecialedition");
  closeAll<CollectionDialog>(win);

  // Case alone keeps the same window. A different game still needs its
  // own validation when the current window already matches the instance.
  mw::calls.clear();
  open("nxm://skyrimspecialedition/collections/shared01/revisions/2");
  auto* skyrim = current();
  open("nxm://SKYRIMSPECIALEDITION/collections/shared01/revisions/2");
  CHECK(skyrim && current() == skyrim && made("shared01") == 1);
  open("nxm://skyrimse/collections/shared01/revisions/2");
  CHECK(skyrim && current() == skyrim && made("shared01") == 1);
  // An unpinned link requests the latest revision. It cannot safely reuse
  // a pinned dialog (or vice versa), even for the same game and slug.
  open("shared01");
  CHECK(made("shared01") == 2 && current() && current()->link().revision == -1);
  open(collectionPage("shared01"));
  CHECK(made("shared01") == 2);
  open("nxm://skyrimspecialedition/collections/shared01/revisions/2");
  CHECK(made("shared01") == 3 && current() && current()->link().revision == 2);
  open("nxm://fallout4/collections/shared01/revisions/2");
  CHECK(made("shared01") == 4);
  CHECK(current() && current()->link().game == "fallout4");
  open("shared01");
  CHECK(made("shared01") == 5);
  CHECK(current() && current()->link().game.isEmpty());
  closeAll<CollectionDialog>(win);

  mw::calls.clear();
  open(collectionPage("first001", 2), true, 1);
  CollectionDialog* first = current();
  CHECK(first != nullptr);
  if (first == nullptr) {
    return;
  }
  CHECK(first->isVisible());
  CHECK(mw::called("collection autostart 1"));
  CHECK(mw::called("collection update from 1"));
  // the same pinned revision again, in any case: shown
  mw::calls.clear();
  first->hide();
  open(collectionPage("FIRST001", 2));
  CHECK(first->isVisible());
  open(collectionPage("first001", 2));
  CHECK(mw::count("collection ") == 0);
  // another one while this installs: not now
  first->running = true;
  {
    Dialogs d({press("OK")});
    open(collectionPage("first001", 3));
    CHECK(d.done() && d.saw("Another collection is being installed."));
    CHECK(current() == first && mw::count("collection ") == 0);
  }
  first->running = false;
  // another one while a question is up: after it is answered
  {
    QDialog question;
    bool waited = false;
    QTimer::singleShot(30, &question, [&] {
      open(collectionPage("second01"));
      QTimer::singleShot(450, &question, [&] {
        waited = made("second01") == 0;
        question.accept();
      });
    });
    question.exec();
    CHECK(waited);
    waitFor([&] { return made("second01") == 1; }, 3000);
    CHECK(made("second01") == 1);
  }
  // nor from inside a loop of the open window's own
  {
    QEventLoop outer, inner;
    bool waited = false;
    QTimer::singleShot(0, &outer, [&] {
      QTimer::singleShot(0, &inner, [&] {
        open(collectionPage("third001"));
        waited = made("third001") == 0;
        inner.quit();
      });
      inner.exec();
      outer.quit();
    });
    outer.exec();
    CHECK(waited);
    waitFor([&] { return made("third001") == 1; }, 3000);
    CHECK(made("third001") == 1);
  }
  closeAll<CollectionDialog>(win);
  // opened while another window asks something: it doesn't come over it
  {
    QDialog question;
    QTimer::singleShot(30, &question, [&] {
      open(collectionPage("under001"));
      question.accept();
    });
    question.exec();
    CHECK(made("under001") == 1);
    CHECK(current() != nullptr && current()->isVisible());
  }

  // what the window can ask of the main window
  CollectionDialog* dialog = current();
  if (dialog == nullptr) {
    return;
  }
  CHECK(dialog->openUpdate && dialog->switchProfile && dialog->runLoot);
  mw::calls.clear();
  dialog->runLoot();
  CHECK(mw::called("pluginlist sort"));
  const auto update = dialog->openUpdate;
  delete dialog;
  update(collectionPage("under001", 5), 4);
  CHECK(made("under001") == 0);
  QTest::qWait(30);
  CHECK(made("under001") == 1);
  CHECK(mw::called("collection update from 4"));
  CHECK(mw::called("collection autostart 0"));
}

// a collection switches to its profile through the profile box
void collectionProfile()
{
  World w("collectionprofile");
  const QString profiles = w.instance + "/profiles";
  kit::write(profiles + "/Zeta/modlist.txt");
  Profile zeta(QDir(profiles + "/Zeta"), &w.game, w.plugins.gameFeatures());
  MainWindow& win = w.open();
  auto* box       = child<QComboBox>(win, "profileBox");
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Default", "Zeta"}));
  w.core->onSetProfile = [&](const QString& name) {
    w.core->profile = name == "Zeta" ? &zeta : w.profile.get();
  };
  (win.*member(openCollectionMember{}))(collectionPage("profile1"), false, -1);
  auto* dialog = win.findChild<CollectionDialog*>();
  CHECK(dialog != nullptr);
  if (dialog == nullptr) {
    return;
  }
  const auto choose = dialog->switchProfile;
  // the one in use, in any case of its letters
  mw::calls.clear();
  CHECK(choose("default"));
  CHECK(switches().isEmpty());
  // one that isn't there: the box stays on the one in use
  CHECK(!choose("Missing"));
  CHECK(box->currentText() == "Default");
  CHECK(switches().isEmpty());
  CHECK(choose("zeta"));
  CHECK(box->currentText() == "Zeta");
  CHECK(switches() == QStringList({"profile Zeta 0"}));
  CHECK(choose("Default"));
  // with no profile in use, one that isn't there changes nothing
  w.core->profile = nullptr;
  CHECK(!choose("Missing"));
  w.core->profile = w.profile.get();
}

// profiles made while the window runs move the rows of the profile box: the questions
// before a switch, and the way back, still go by the profile in use
void profileRowsMoved()
{
  World w("profilerows");
  const QString profiles = w.instance + "/profiles";
  kit::write(profiles + "/Zeta/modlist.txt");
  MainWindow& win = w.open();
  auto* box       = child<QComboBox>(win, "profileBox");
  (win.*member(openCollectionMember{}))(collectionPage("rows0001"), false, -1);
  auto* dialog = win.findChild<CollectionDialog*>();
  CHECK(dialog != nullptr);
  if (dialog == nullptr) {
    return;
  }
  // the Profiles window while a collection installs: a profile made that sorts before
  // the one in use, and chosen; the question comes, and "keep installing" keeps both
  dialog->pauseAnswer    = false;
  ProfilesDialog::onExec = [&] { kit::write(profiles + "/Aaa/modlist.txt"); };
  ProfilesDialog::selection = "Aaa";
  mw::calls.clear();
  act(win, "actionAdd_Profile")->trigger();
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Aaa", "Default", "Zeta"}));
  CHECK(mw::called("collection pause Switching profiles"));
  CHECK(switches().isEmpty());
  CHECK(box->currentText() == "Default");
  // another one, further down: back to the one in use, not to the row it had
  ProfilesDialog::onExec    = [&] { kit::write(profiles + "/Abb/modlist.txt"); };
  ProfilesDialog::selection = "Zeta";
  mw::calls.clear();
  act(win, "actionAdd_Profile")->trigger();
  CHECK(mw::called("collection pause Switching profiles"));
  CHECK(switches().isEmpty());
  CHECK(box->currentText() == "Default");
  ProfilesDialog::onExec = nullptr;
  ProfilesDialog::selection.reset();
  // the collection's own switch while a mod installs, to a profile just made
  dialog->pauseAnswer       = true;
  w.core->installer.running = true;
  kit::write(profiles + "/Abc/modlist.txt");
  MessageDialog::shown.clear();
  mw::calls.clear();
  CHECK(!dialog->switchProfile("Abc"));
  CHECK(switches().isEmpty());
  CHECK(box->currentText() == "Default");
  CHECK(MessageDialog::shown ==
        QStringList({"A mod is being installed. Switch profiles once it has finished."}));
  // a failed look for a profile, then a choice in the box: still asked
  w.core->installer.running = false;
  kit::write(profiles + "/Abd/modlist.txt");
  CHECK(!dialog->switchProfile("Missing"));
  dialog->pauseAnswer = false;
  mw::calls.clear();
  box->setCurrentIndex(box->findText("Abc"));
  CHECK(mw::called("collection pause Switching profiles"));
  CHECK(switches().isEmpty());
  CHECK(box->currentText() == "Default");
  // the profile in use renamed in the Profiles window: the new name is activated
  dialog->pauseAnswer    = true;
  ProfilesDialog::onExec = [&] {
    CHECK(QDir().rename(profiles + "/Default", profiles + "/Renamed"));
  };
  ProfilesDialog::selection = "Renamed";
  mw::calls.clear();
  act(win, "actionAdd_Profile")->trigger();
  CHECK(box->currentText() == "Renamed");
  CHECK(switches() == QStringList({"profile Renamed 0"}));
  CHECK(QDir().rename(profiles + "/Renamed", profiles + "/Default"));
  ProfilesDialog::onExec = nullptr;
  ProfilesDialog::selection.reset();
}

// =============================================================================
// Wabbajack lists

void wabbajackWindows()
{
  World w("wabbajack");
  WabbajackDialog::resume.clear();
  WabbajackDialog::asked.clear();
  const QString one = w.root + "/one.wabbajack", two = w.root + "/two.wabbajack",
                three = w.root + "/three.wabbajack", paused = w.root + "/paused.wabbajack";
  for (const QString& path : {one, two, three, paused}) {
    kit::write(path);
  }
  w.core->downloads.outputDirectory = w.root + "/downloads";
  MainWindow& win                   = w.open();
  QTest::qWait(30);
  const auto browse = [&] { (win.*member(browseWabbajackListsMember{}))(); };
  const auto open   = [&](const QString& path) {
    (win.*member(openWabbajackListMember{}))(path);
  };
  const auto made    = [](const QString& path) { return mw::count("wabbajack " + path); };
  const auto current = [&] {
    const auto all = win.findChildren<WabbajackDialog*>();
    return all.isEmpty() ? nullptr : all.last();
  };
  // the gallery downloads beside the downloads, or where the instance's lists go
  mw::calls.clear();
  browse();
  CHECK(mw::count("wabbajack browser") == 1);
  CHECK(Wabbajack::ListBrowser::downloads == w.root + "/downloads");
  auto* gallery = win.findChild<Wabbajack::ListBrowser*>();
  CHECK(gallery != nullptr);
  if (gallery == nullptr) {
    return;
  }
  // one gallery
  gallery->hide();
  browse();
  CHECK(mw::count("wabbajack browser") == 1);
  CHECK(gallery->isVisible());
  delete gallery;
  w.settings->setInstanceValue("Settings/wabbajack_downloads_folder", w.root + "/lists");
  browse();
  CHECK(Wabbajack::ListBrowser::downloads == w.root + "/lists");
  const auto inUse = Wabbajack::ListBrowser::inUse;
  const auto chose = Wabbajack::ListBrowser::open;
  CHECK(!inUse(one));
  chose(one);
  CHECK(made(one) == 1);
  CHECK(inUse(one) && !inUse(two));
  WabbajackDialog::resume = paused;
  CHECK(inUse(paused) && !inUse(two));
  WabbajackDialog::resume.clear();

  // a file asked for
  const auto ask = [&] { (win.*member(askForWabbajackListMember{}))(); };
  mw::calls.clear();
  ask();
  CHECK(mw::called("wabbajack asked"));
  CHECK(mw::count("wabbajack " + w.root) == 0);
  closeAll<WabbajackDialog>(win);
  WabbajackDialog::asked = two;
  ask();
  CHECK(made(two) == 1);
  WabbajackDialog::asked.clear();

  // the same list: its window
  WabbajackDialog* dialog = current();
  CHECK(dialog != nullptr);
  if (dialog == nullptr) {
    return;
  }
  mw::calls.clear();
  dialog->hide();
  open(two);
  CHECK(dialog->isVisible() && mw::count("wabbajack ") == 0);
  // another while this one downloads: said
  dialog->runningNow = true;
  {
    Dialogs d({press("OK")});
    open(one);
    CHECK(d.done() && d.saw("Another list is downloading or checking its files."));
    CHECK(mw::count("wabbajack ") == 0);
  }
  dialog->runningNow = false;
  // another while its window asks something: once that is answered, the last asked for
  dialog->modals = 1;
  open(one);
  open(three);
  QTest::qWait(700);
  CHECK(mw::count("wabbajack ") == 0);
  dialog->modals = 0;
  waitFor([&] { return made(three) == 1; }, 3000);
  CHECK(made(three) == 1 && made(one) == 0);
  // nothing to open: nothing waits
  dialog         = current();
  dialog->modals = 1;
  mw::calls.clear();
  open(QString());
  QTest::qWait(450);
  CHECK(mw::count("wabbajack ") == 0);
  // the window with the question closed meanwhile: the list opens
  open(one);
  delete dialog;
  waitFor([&] { return made(one) == 1; }, 3000);
  CHECK(made(one) == 1);
}
