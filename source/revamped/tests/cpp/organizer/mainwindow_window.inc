// MO2 Revamped: the main window's tests of its construction and connections (not shipped),
// and the helpers they share with mainwindow_bar.inc (the command bar, menus,
// notifications, About and Help) and mainwindow_close.inc (showing, closing, the saved
// layout). Part of mainwindow_test.cpp (included in its unnamed namespace, after World and
// the dialog helpers).

// ---- helpers

template <class T>
T* child(QWidget& w, const char* name)
{
  T* found = w.findChild<T*>(QString::fromLatin1(name));
  if (found == nullptr) {
    std::printf("FAIL no child named %s\n", name);
    ++kit::failed;
  }
  return found;
}

QAction* act(MainWindow& w, const char* name)
{
  return child<QAction>(w, name);
}

// runs `f` on the next popup menu, then closes every popup left open
class OnPopup : public QObject
{
public:
  explicit OnPopup(std::function<void(QMenu*)> f = {}) : m_f(std::move(f))
  {
    QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (menu == nullptr || seen > 0) {
        return;
      }
      ++seen;
      if (m_f) {
        m_f(menu);
      }
      while (QWidget* popup = QApplication::activePopupWidget()) {
        popup->close();
      }
    });
    m_timer.start(15);
  }
  int seen = 0;

private:
  std::function<void(QMenu*)> m_f;
  QTimer m_timer;
};

QAction* entry(QMenu* menu, const QString& text)
{
  for (QAction* a : menu->actions()) {
    if (a->text() == text) {
      return a;
    }
  }
  return nullptr;
}

QStringList entries(QMenu* menu)
{
  QStringList texts;
  for (QAction* a : menu->actions()) {
    texts << (a->isSeparator() ? QStringLiteral("-") : a->text());
  }
  return texts;
}

QStringList names(QMenu* menu)
{
  QStringList list;
  for (QAction* a : menu->actions()) {
    if (!a->objectName().isEmpty() && !a->isSeparator()) {
      list << a->objectName();
    }
  }
  return list;
}

void aboutToShow(QMenu* menu)
{
  QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection);
}

bool invoke(MainWindow& w, const char* slot)
{
  return QMetaObject::invokeMethod(&w, slot, Qt::DirectConnection);
}

void addProgram(World& w, const QString& title, Executable::Flags flags = {})
{
  const QString binary = w.root + "/game/" + QString(title).replace('&', 'n') + ".exe";
  kit::write(binary);
  Executable e(title);
  e.binaryInfo(QFileInfo(binary)).flags(flags);
  w.core->executables.setExecutable(e);
}

class FakeGamePlugins : public MOBase::GamePlugins
{
public:
  void writePluginLists(const MOBase::IPluginList*) override {}
  void readPluginLists(MOBase::IPluginList*) override {}
  QStringList getLoadOrder() override { return {}; }
  bool lightPluginsAreSupported() override { return false; }
  bool mediumPluginsAreSupported() override { return false; }
};

class FakeArchives : public MOBase::DataArchives
{
public:
  QStringList vanillaArchives() const override { return {}; }
  QStringList archives(const MOBase::IProfile*) const override { return {}; }
  void addArchive(MOBase::IProfile*, int, const QString&) override {}
  void removeArchive(MOBase::IProfile*, const QString&) override {}
};

class FakeLocalSaves : public MOBase::LocalSavegames
{
public:
  bool changed = false;
  int prepared = 0;
  MappingType mappings(const QDir&) const override { return {}; }
  bool prepareProfile(MOBase::IProfile*) override
  {
    ++prepared;
    return changed;
  }
};

// =============================================================================
// the web engine, set up before the first page

void webEngine()
{
  World w("webengine");
  auto* web = QWebEngineProfile::defaultProfile();
  // no page was opened: closing MO2 doesn't start the engine to clear it
  const int cleared = web->visitedCleared;
  w.open();
  w.window.reset();
  CHECK(web->visitedCleared == cleared);

  MainWindow::prepareWebEngine();
  CHECK(web->cookies == QWebEngineProfile::NoPersistentCookies);
  CHECK(web->cacheSize == 52428800);
  CHECK(web->cachePath == w.settings->paths().cache());
  CHECK(web->storagePath == w.settings->paths().cache());
  // once
  web->cachePath = "kept";
  MainWindow::prepareWebEngine();
  CHECK(web->cachePath == "kept");
  // and then the visited links go with the window
  w.open();
  w.window.reset();
  CHECK(web->visitedCleared == cleared + 1);
}

// =============================================================================
// what the constructor builds

void chrome()
{
  World w("chrome");
  addProgram(w, "Game");
  MainWindow& win = w.open();
  // the menu bar is gone: the command bar holds its commands
  CHECK(child<QMenuBar>(win, "menuBar")->isHidden());
  CHECK(win.windowTitle() ==
        QString::fromUtf8("Skyrim Special Edition \xe2\x80\x93 Mod Organizer 2: "
                          "Revamped v1.1.0-test"));

  // the filter options, taken out of the splitter into a window of their own
  auto* dialog = child<QDialog>(win, "filterOptionsDialog");
  CHECK(dialog->windowTitle() == "Filter options");
  CHECK(dialog->isHidden());
  CHECK(dialog->minimumSize() == QSize(700, 560));
  auto* group = child<QGroupBox>(*dialog, "categoriesGroup");
  CHECK(group->title().isEmpty());
  auto* splitter = child<QSplitter>(win, "categoriesSplitter");
  CHECK(splitter->indexOf(group) < 0);
  CHECK(child<QWidget>(win, "filterOptionsPlaceholder")->isHidden());
  auto* criteria = child<QFrame>(*dialog, "filterCriteriaCard");
  CHECK(child<QWidget>(win, "filters")->parentWidget() == criteria);
  CHECK(child<QLabel>(*dialog, "filterCriteriaHeading")->text() == "Available criteria");
  CHECK(child<QLabel>(*dialog, "filterActionsHeading")->text() == "Filter actions");
  CHECK(child<QLabel>(*dialog, "filterBehaviorHeading")->text() == "Filter behavior");
  auto* actions = child<QFrame>(*dialog, "filterActionsCard");
  CHECK(actions->isAncestorOf(child<QWidget>(win, "filtersClear")));
  CHECK(actions->isAncestorOf(child<QWidget>(win, "filtersEdit")));
  auto* match = child<QWidget>(*dialog, "filterMatchRow");
  CHECK(match->isAncestorOf(child<QWidget>(win, "filtersAnd")));
  CHECK(match->isAncestorOf(child<QWidget>(win, "filtersOr")));
  CHECK(child<QWidget>(*dialog, "filterSeparatorsRow")
            ->isAncestorOf(child<QWidget>(win, "filtersSeparators")));

  // its button opens it, with no row of the list marked
  auto* button = child<QAbstractButton>(win, "displayCategoriesBtn");
  CHECK(button->text().isEmpty());
  CHECK(button->toolTip() == "Filter options");
  auto* filters = child<QTreeWidget>(win, "filters");
  filters->addTopLevelItem(new QTreeWidgetItem(QStringList{"", "A category"}));
  filters->setCurrentItem(filters->topLevelItem(0));
  win.show();
  button->click();
  CHECK(dialog->isVisible());
  CHECK(button->isChecked());
  CHECK(!filters->currentIndex().isValid());
  // the button again closes it
  button->click();
  CHECK(!dialog->isVisible());
  // closed by its Close button or Esc: the toolbar's button comes up again
  button->click();
  child<QDialogButtonBox>(*dialog, "filterDialogButtons")
      ->button(QDialogButtonBox::Close)
      ->click();
  CHECK(!dialog->isVisible());
  CHECK(!button->isChecked());
  button->click();
  QTest::keyClick(dialog, Qt::Key_Escape);
  CHECK(!dialog->isVisible());
  CHECK(!button->isChecked());

  // the Run button: the program in the list, with the run menu behind its arrow
  auto* run = child<QToolButton>(win, "startButton");
  CHECK(run->menu() != nullptr && run->menu()->objectName() == "menuRun");
  CHECK(run->popupMode() == QToolButton::MenuButtonPopup);
  CHECK(run->toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
  CHECK(run->isEnabled());
  mw::calls.clear();
  run->click();
  CHECK(mw::called("run Game"));
  CHECK(run->isEnabled());
  CHECK(run->text() == "Run");

  // the log, and the lists' headers
  CHECK(child<QWidget>(win, "logDock")->minimumHeight() == 175);
  CHECK(child<QWidget>(win, "logList")->minimumHeight() == 140);
  CHECK(child<QTreeWidget>(win, "bsaList")->headerItem()->text(0) == "Name");
  // the current profile in its box
  CHECK(child<QComboBox>(win, "profileBox")->currentText() == "Default");
  CHECK(mw::count("shell ") == 0);
}

// a game without plugins or archives has neither tab
void gameTabs()
{
  {
    World w("tabs-none");
    mw::calls.clear();
    MainWindow& win = w.open();
    auto* tabs      = child<QTabWidget>(win, "tabWidget");
    CHECK(tabs->indexOf(win.findChild<QWidget*>("espTab")) < 0);
    CHECK(tabs->indexOf(win.findChild<QWidget*>("bsaTab")) < 0);
    CHECK(tabs->indexOf(win.findChild<QWidget*>("dataTab")) >= 0);
    CHECK(child<QWidget>(win, "dataTabShowFromArchives")->isHidden());
    CHECK(mw::called("data tab restore"));
    CHECK(mw::called("pluginlist setup"));
    // the download columns are made compact once
    CHECK(mw::count("download columns compacted") == 1);
    CHECK(mw::count("download columns readable") == 1);
    CHECK(w.settings->geometry().downloadColumnsCompacted());
    w.window.reset();
    mw::calls.clear();
    w.open();
    CHECK(mw::count("download columns compacted") == 0);
    CHECK(mw::count("download columns readable") == 1);
  }
  {
    World w("tabs-both");
    auto& features = w.plugins.gameFeatures().features;
    features.push_back(std::make_shared<FakeGamePlugins>());
    features.push_back(std::make_shared<FakeArchives>());
    w.settings->setArchiveParsing(true);
    MainWindow& win = w.open();
    auto* tabs      = child<QTabWidget>(win, "tabWidget");
    CHECK(tabs->indexOf(win.findChild<QWidget*>("espTab")) >= 0);
    CHECK(tabs->indexOf(win.findChild<QWidget*>("bsaTab")) >= 0);
    CHECK(tabs->minimumWidth() == 440);
    CHECK(!child<QWidget>(win, "dataTabShowFromArchives")->isHidden());
    CHECK(child<QWidget>(win, "dataTabShowFromArchives")->isEnabled());
    // each tab refreshes its list when it is chosen
    mw::calls.clear();
    tabs->setCurrentWidget(win.findChild<QWidget*>("dataTab"));
    CHECK(mw::called("data tab activated"));
    tabs->setCurrentWidget(win.findChild<QWidget*>("savesTab"));
    CHECK(mw::called("saves refresh"));
    tabs->setCurrentWidget(win.findChild<QWidget*>("bsaTab"));
    CHECK(mw::called("refresh bsa"));
    tabs->setCurrentWidget(win.findChild<QWidget*>("espTab"));
    CHECK(mw::called("refresh esp 0"));
  }
  {
    // archive parsing off: nothing from archives to show
    World w("tabs-parsing");
    MainWindow& win = w.open();
    auto* box       = child<QCheckBox>(win, "dataTabShowFromArchives");
    CHECK(!box->isEnabled());
    CHECK(box->checkState() == Qt::Unchecked);
  }
}

// the columns of the plugin list and the mod list, at the first paint
void listColumns()
{
  for (const bool saved : {false, true}) {
    World w(saved ? "columns-saved" : "columns-new");
    w.plugins.gameFeatures().features.push_back(std::make_shared<FakeGamePlugins>());
    MainWindow& win = w.open();
    auto* plugins   = child<QTreeView>(win, "espList");
    auto* mods      = child<QTreeView>(win, "modList");
    QStandardItemModel pluginModel, modModel;
    pluginModel.setHorizontalHeaderLabels({"Name", "Flags", "Priority", "Hidden"});
    pluginModel.appendRow({new QStandardItem("Skyrim.esm"), new QStandardItem("flag"),
                           new QStandardItem("0"), new QStandardItem("h")});
    modModel.setHorizontalHeaderLabels({"Name", "Flags"});
    plugins->setModel(&pluginModel);
    mods->setModel(&modModel);
    auto* header = plugins->header();
    header->hideSection(3);
    mods->header()->setMinimumSectionSize(0);
    mods->header()->resizeSection(1, 2);
    CHECK(QMetaObject::invokeMethod(&win, "resizeLists", Qt::DirectConnection,
                                    Q_ARG(bool, saved)));
    // never so small a column can't be seen
    CHECK(mods->header()->sectionSize(1) == 10);
    if (saved) {
      header->setSectionResizeMode(0, QHeaderView::Interactive);
      header->resizeSection(1, 200);
    } else {
      CHECK(header->sectionResizeMode(0) == QHeaderView::Stretch);
      CHECK(header->sectionResizeMode(1) == QHeaderView::ResizeToContents);
    }
    win.resize(1300, 800);
    win.show();
    QTest::qWait(60);
    win.grab();
    // after the first paint the columns can be dragged, the name taking what's left
    CHECK(header->sectionResizeMode(0) == QHeaderView::Stretch);
    CHECK(header->sectionResizeMode(1) == QHeaderView::Interactive);
    CHECK(header->sectionResizeMode(2) == QHeaderView::Interactive);
    CHECK(!header->stretchLastSection());
    if (saved) {
      // a layout saved before: the numbers keep just the room they need
      CHECK(header->sectionSize(1) < 200);
      CHECK(header->sectionSize(1) > 14);
    }
    const int width = header->sectionSize(1);
    win.grab();
    win.repaint();
    // only once: the width doesn't grow with every paint
    CHECK(header->sectionSize(1) == width);
  }
}

// =============================================================================
// the constructor's connections

void wiring()
{
  World w("wiring");
  w.plugins.fileNames = {"plugins/one.py", "plugins/two.dll"};
  MainWindow& win     = w.open();
  auto& nexus         = NexusInterface::instance();

  // the Nexus account in the title, premium marked
  forgetListing();
  auto user = account("7", "Someone").type(APIUserAccountTypes::Premium);
  emit nexus.access.credentialsReceived(user);
  CHECK(win.windowTitle().endsWith(" v1.1.0-test (Someone*)"));
  CHECK(mw::count("nexus api /v1/games/") == 1);
  emit nexus.nxmApiV2Available(QVariant(), listingAnswer("1", "Author"), s_ownerCheckRequest);
  emit nexus.access.credentialsReceived(account("7", "Someone"));
  CHECK(win.windowTitle().endsWith(" v1.1.0-test (Someone)"));
  forgetListing();
  // the request counts go to the status bar
  mw::calls.clear();
  emit nexus.requestsChanged(APIStats(), account("8", "Other"));
  CHECK(mw::called("statusbar api Other"));
  // Nexus' limit: one notice, with the seconds when it is soon
  MessageDialog::shown.clear();
  const QDateTime soon = QDateTime::currentDateTimeUtc().addSecs(60);
  emit nexus.requestsPaused(soon);
  const QDateTime later = QDateTime::currentDateTimeUtc().addSecs(3600);
  emit nexus.requestsPaused(later);
  CHECK(MessageDialog::shown.size() == 2);
  CHECK(MessageDialog::shown.value(0).contains("Nexus request limit reached"));
  CHECK(MessageDialog::shown.value(0).contains(
      QLocale().toString(soon.toLocalTime().time(), QStringLiteral("HH:mm:ss"))));
  CHECK(MessageDialog::shown.value(1).contains(
      QLocale().toString(later.toLocalTime().time(), QLocale::ShortFormat)));
  // downloads asked from Nexus, and the sign in it needs
  emit nexus.requestNXMDownload("nxm://skyrimse/mods/1/files/2");
  CHECK(mw::called("nxm nxm://skyrimse/mods/1/files/2"));
  emit nexus.needLogin();
  CHECK(mw::called("nexus api asked"));

  // messages of the lists
  MessageDialog::shown.clear();
  emit w.core->mods.showMessage("from the mod list");
  emit w.core->downloads.showMessage("from the downloads");
  CHECK(MessageDialog::shown ==
        QStringList({"from the mod list", "from the downloads"}));
  emit w.core->mods.modUninstalled("one.7z");
  emit w.core->installer.modReplaced("two.7z");
  CHECK(mw::called("download uninstalled one.7z"));
  CHECK(mw::called("download uninstalled two.7z"));
  {
    OnDialog on([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text().contains("the refresh broke"));
    });
    emit w.core->refresher.error("the refresh broke");
    CHECK(on.seen == 1);
  }

  // the Data tab's requests
  addProgram(w, "Added later");
  auto* programs = child<QComboBox>(win, "executablesListBox");
  CHECK(programs->findText("Added later") < 0);
  emit DataTab::last->executablesChanged();
  CHECK(programs->findText("Added later") > 0);
  mw::calls.clear();
  emit DataTab::last->originModified(4);
  CHECK(mw::called("reload origin 4"));
  emit DataTab::last->displayModInformation(ModInfo::Ptr(), 3, ModInfoTabIDs::Nexus);
  CHECK(mw::count("mod information  3 ") == 1);
  // the mod list's information requests come from its actions
  auto* modList = win.findChild<QTreeView*>("modList");
  auto& listActions = static_cast<ModListView*>(modList)->m_actions;
  mw::calls.clear();
  emit listActions.originModified(9);
  CHECK(mw::called("reload origin 9"));
  // a cleared Overwrite is checked again
  auto* check = new mw::DiagnosePlugin("counted");
  w.plugins.objects = {check};
  QTest::qWait(700);
  const int asked = check->asked;
  emit listActions.overwriteCleared();
  waitFor([&] { return check->asked > asked; });
  CHECK(check->asked == asked + 1);
  w.plugins.objects.clear();

  // a renamed mod is renamed in every profile's list
  MOShared::DirectoryEntry files(L"data", nullptr, 0);
  w.core->directory   = &files;
  const QString order = w.instance + "/profiles/Default/modlist.txt";
  kit::write(order, "+Old name\r\n");
  emit w.core->mods.modRenamed("Old name", "New name");
  CHECK(kit::read(order).contains("+New name"));
  // a file moved that the game's folder doesn't have (a folder): nothing to do
  emit w.core->mods.fileMoved("meshes", "Old name", "New name");
  w.core->directory = nullptr;
  // new priorities: the archive list is written again, shortly after
  auto* archives = child<QTreeWidget>(win, "bsaList");
  auto* origin   = new QTreeWidgetItem(archives, QStringList{"A mod"});
  auto* archive  = new QTreeWidgetItem(origin, QStringList{"A mod.bsa"});
  archive->setCheckState(0, Qt::Checked);
  const QString written = w.instance + "/profiles/Default/archives.txt";
  emit w.core->mods.modPrioritiesChanged({});
  waitFor([&] { return kit::read(written).contains("A mod.bsa"); });
  CHECK(kit::read(written) == "A mod.bsa\r\n");
  // and at once through the window's writer, as plugins ask for it
  archive->setCheckState(0, Qt::Unchecked);
  win.archivesWriter().writeImmediately(false);
  CHECK(kit::read(written).isEmpty());
  archive->setCheckState(0, Qt::Checked);
  win.archivesWriter().writeImmediately(false);
  CHECK(kit::read(written) == "A mod.bsa\r\n");
  // the sort button follows the game after a refresh: nothing sorts this one's
  auto* sort = child<QWidget>(win, "sortButton");
  sort->setEnabled(true);
  emit w.core->refreshTriggered();
  CHECK(!sort->isEnabled());

  // switching mods on and off: the Data tab follows once for the burst
  mw::calls.clear();
  emit w.core->mods.modStatesChanged({});
  emit w.core->mods.modStatesChanged({});
  emit w.core->mods.modStatesChanged({});
  QTest::qWait(30);
  CHECK(mw::count("data tab tree") == 1);

  // the wheel doesn't change the profile or the grouping by accident
  auto* group    = child<QComboBox>(win, "groupCombo");
  auto* profiles = child<QComboBox>(win, "profileBox");
  for (QComboBox* box : {group, profiles}) {
    const int before = box->currentIndex();
    for (int delta : {-120, 120}) {
      QWheelEvent wheel(QPointF(5, 5), box->mapToGlobal(QPointF(5, 5)), QPoint(),
                        QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                        false);
      QApplication::sendEvent(box, &wheel);
    }
    CHECK(box->currentIndex() == before);
  }
  CHECK(group->count() > 1);

  // the settings' language and style changes
  QSignalSpy styles(&win, &MainWindow::styleChanged);
  emit w.settings->styleChanged("Fusion");
  CHECK(styles.size() == 1 && styles.front().front().toString() == "Fusion");
  child<QDialog>(win, "filterOptionsDialog")->setWindowTitle("?");
  emit w.settings->languageChanged("en_US");
  CHECK(child<QDialog>(win, "filterOptionsDialog")->windowTitle() == "Filter options");

  // collection and Wabbajack links handed to the window open their own windows, after
  // what handed them over has returned
  mw::calls.clear();
  CHECK(w.core->collectionClaims && !w.core->collectionClaims("nxm://x"));
  CHECK(w.core->wabbajackClaims && !w.core->wabbajackClaims("nxm://x"));
  w.core->collectionHandler(
      "https://www.nexusmods.com/games/skyrimspecialedition/collections/abc123");
  CHECK(mw::count("collection abc123") == 0);
  QTest::qWait(30);
  CHECK(mw::count("collection abc123") == 1);
  // asked of the open collection's window
  CHECK(!w.core->collectionClaims("nxm://x"));
  w.core->wabbajackHandler(w.root + "/list.wabbajack");
  QTest::qWait(30);
  CHECK(mw::called("wabbajack " + w.root + "/list.wabbajack"));
  CHECK(!w.core->wabbajackClaims("nxm://x"));

  // closing the window leaves the core with nothing to call
  QPointer<CollectionDialog> collection = win.findChild<CollectionDialog*>();
  QPointer<WabbajackDialog> list        = win.findChild<WabbajackDialog*>();
  CHECK(collection && list);
  mw::calls.clear();
  w.window.reset();
  CHECK(collection.isNull() && list.isNull());
  CHECK(!w.core->collectionHandler && !w.core->collectionClaims);
  CHECK(!w.core->wabbajackHandler && !w.core->wabbajackClaims);
  CHECK(mw::called("ui cleared"));
  delete check;
}

// a Wabbajack list whose downloads ran when MO2 closed opens again
void resumedList()
{
  World w("resume");
  WabbajackDialog::resume = w.root + "/half.wabbajack";
  MainWindow& win         = w.open();
  CHECK(mw::count("wabbajack ") == 0);
  QTest::qWait(60);
  CHECK(mw::called("wabbajack " + WabbajackDialog::resume));
  CHECK(win.findChildren<WabbajackDialog*>().size() == 1);
  WabbajackDialog::resume.clear();
}

// categories that no longer exist leave the mods that had them, and what the mods
// changed is written while MO2 runs
void modCategories()
{
  World w("categories");
  auto& factory      = CategoryFactory::instance();
  const QString file = qApp->property("dataPath").toString() + "/categories.dat";
  kit::write(file, "5|Gone later||0\n77|Kept||0\n");
  factory.loadCategories();
  const QString mod = w.instance + "/mods/A mod";
  kit::write(mod + "/meta.ini", "[General]\ncategory=\"5,77,\"\n");
  ModInfo::updateFromDisc(w.instance + "/mods", *w.core, false, 1);
  const unsigned int index = ModInfo::getIndex("A mod");
  CHECK(index != UINT_MAX);
  auto info = ModInfo::getByIndex(index);
  CHECK(info->getCategories() == std::set<int>({5, 77}));
  // the categories file without one of them
  kit::write(file, "77|Kept||0\n");
  MainWindow& win = w.open();
  CHECK(info->getCategories() == std::set<int>({77}));

  info->setNotes("noted");
  CHECK(invoke(win, "saveModMetas"));
  // one save at a time: asked again before it ends
  CHECK(invoke(win, "saveModMetas"));
  w.window.reset();
  const QByteArray meta = kit::read(mod + "/meta.ini");
  CHECK(meta.contains("notes=noted"));
  CHECK(meta.contains("category=\"77,\""));
  QFile::remove(file);
  factory.loadCategories();
}

// the instance can't be changed from the window when MO2 was started for one
void fixedInstance()
{
  InstanceManager::singleton().allowed = false;
  {
    World w("fixed");
    MainWindow& win = w.open();
    CHECK(!act(win, "actionChange_Game")->isVisible());
  }
  InstanceManager::singleton().allowed = true;
  World w("free");
  MainWindow& win = w.open();
  CHECK(act(win, "actionChange_Game")->isVisible());
}

// what an older version used is brought up to date
void updatedFromOlder()
{
  const auto hidden = [](MainWindow& win, const char* view, int column) {
    return win.findChild<QTreeView*>(view)->header()->isSectionHidden(column);
  };
  struct Lists
  {
    QStandardItemModel mods{0, ModList::COL_LASTCOLUMN + 1};
    QStandardItemModel downloads{0, DownloadList::COL_COUNT};
    QStandardItemModel data{0, 3};
  };
  for (const QString last : {"2.1.0", "2.5.0", "9.0.0"}) {
    World w("older-" + last);
    // the version of MO2 this one is built on
    OrganizerCore::version = MOBase::VersionInfo(2, 5, 2);
    MainWindow& win = w.open();
    Lists lists;
    win.findChild<QTreeView*>("modList")->setModel(&lists.mods);
    win.findChild<QTreeView*>("downloadView")->setModel(&lists.downloads);
    win.findChild<QTreeView*>("dataTree")->setModel(&lists.data);
    // asked again, now that the lists have their columns
    {
      QSettings ini(w.settings->filename(), QSettings::IniFormat);
      ini.setValue("version", last);
    }
    kit::logLines().clear();
    win.processUpdates();
    const bool old = last == "2.1.0";
    CHECK(hidden(win, "modList", ModList::COL_NOTES) == old);
    CHECK(hidden(win, "downloadView", DownloadList::COL_MODNAME) == old);
    CHECK(hidden(win, "downloadView", DownloadList::COL_COUNT - 1) == old);
    CHECK(!hidden(win, "downloadView", DownloadList::COL_NAME));
    CHECK((win.findChild<QTreeView*>("dataTree")->columnWidth(1) == 150) == old);
    // a version newer than this one is said in the log
    CHECK(kit::logHas("is lower than the previously used one") == (last == "9.0.0"));
    CHECK(w.settings->version() == QVersionNumber(2, 5, 2));
    OrganizerCore::version = MOBase::VersionInfo(1, 1, 0);
  }
}
