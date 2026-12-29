// MO2 Revamped: the main window's tests of the profile box, the programs and Run, the mod
// pages' menu and the archives list with its extraction (not shipped). Part of
// mainwindow_test.cpp, after mainwindow_close.inc; uses mainwindow_window.inc's helpers.

QStringList boxItems(QComboBox* box)
{
  QStringList list;
  for (int i = 0; i < box->count(); ++i) {
    list << box->itemText(i);
  }
  return list;
}

// the profiles the core was asked to switch to ("profile <name> <reload>")
QStringList switches()
{
  return mw::calls.filter(QRegularExpression("^profile .+ [01]$"));
}

class FakeInvalidation : public MOBase::BSAInvalidation
{
public:
  bool changed = false;
  int prepared = 0;
  bool isInvalidationBSA(const QString& name) override
  {
    return name.compare("Skyrim - Invalidation.bsa", Qt::CaseInsensitive) == 0;
  }
  void deactivate(MOBase::IProfile*) override {}
  void activate(MOBase::IProfile*) override {}
  bool prepareProfile(MOBase::IProfile*) override
  {
    ++prepared;
    return changed;
  }
};

// the archives the game's INI files load
class IniArchives : public FakeArchives
{
public:
  QStringList loaded;
  QStringList archives(const MOBase::IProfile*) const override { return loaded; }
};

// =============================================================================
// the profile box

void profileBox()
{
  World w("profilebox");
  kit::write(w.instance + "/profiles/Second/modlist.txt");
  // a plugin's own folder among the profiles is not one
  QDir().mkpath(w.instance + "/profiles/plugin data");
  auto saves        = std::make_shared<FakeLocalSaves>();
  auto invalidation = std::make_shared<FakeInvalidation>();
  w.plugins.gameFeatures().features = {saves, invalidation};
  MainWindow& win = w.open();
  auto* box       = child<QComboBox>(win, "profileBox");
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Default", "Second"}));
  // the profile in use, shown at the start: nothing is loaded again for it
  CHECK(box->currentText() == "Default");
  CHECK(switches().isEmpty());
  CHECK(!mw::called("save lists"));
  CHECK(saves->prepared == 0);

  // another one: the lists saved, the profile activated, the counts updated
  mw::calls.clear();
  saves->changed        = true;
  invalidation->changed = true;
  box->setCurrentIndex(2);
  CHECK(mw::called("save lists"));
  CHECK(switches() == QStringList({"profile Second 0"}));
  CHECK(mw::called("modlist count") && mw::called("pluginlist count"));
  CHECK(mw::called("statusbar message"));
  // its saves were prepared: read again
  CHECK(saves->prepared == 1);
  CHECK(mw::count("saves refresh") == 2);
  // its archive invalidation changed: the files are read again, shortly after
  CHECK(invalidation->prepared == 1);
  CHECK(!mw::called("refresh 1"));
  waitFor([] { return mw::called("refresh 1"); });
  CHECK(mw::called("refresh 1"));
  saves->changed        = false;
  invalidation->changed = false;
  mw::calls.clear();
  box->setCurrentIndex(1);
  QTest::qWait(30);
  CHECK(switches() == QStringList({"profile Default 0"}));
  CHECK(mw::count("saves refresh") == 1);
  CHECK(!mw::called("refresh 1"));

  // a collection installing is asked first; while it goes on, the profile stays
  w.core->collectionHandler(
      "https://www.nexusmods.com/games/skyrimspecialedition/collections/abc123");
  QTest::qWait(30);
  auto* collection = win.findChild<CollectionDialog*>();
  CHECK(collection != nullptr);
  if (collection != nullptr) {
    collection->pauseAnswer = false;
    mw::calls.clear();
    box->setCurrentIndex(2);
    CHECK(mw::called("collection pause Switching profiles"));
    CHECK(box->currentIndex() == 1);
    CHECK(switches().isEmpty() && !mw::called("save lists"));
    collection->pauseAnswer = true;
  }
  // a mod installing: the profile changes once it has finished
  w.core->installer.running = true;
  MessageDialog::shown.clear();
  mw::calls.clear();
  box->setCurrentIndex(2);
  CHECK(box->currentIndex() == 1);
  CHECK(MessageDialog::shown ==
        QStringList({"A mod is being installed. Switch profiles once it has finished."}));
  CHECK(switches().isEmpty() && !mw::called("save lists"));
  w.core->installer.running = false;
  box->setCurrentIndex(2);
  CHECK(switches() == QStringList({"profile Second 0"}));
  delete collection;

  // the box off (a program running): nothing
  box->setEnabled(false);
  mw::calls.clear();
  box->setCurrentIndex(1);
  CHECK(switches().isEmpty() && !mw::called("save lists"));
  box->setEnabled(true);
  box->setCurrentIndex(2);

  // no row chosen: the last profile
  mw::calls.clear();
  box->setCurrentIndex(-1);
  CHECK(box->currentText() == "Second");
  CHECK(switches().contains("profile Second 0"));

  // "Manage profiles…": the dialog, without the saves folder watched; the same profile
  // shown again isn't loaded again
  box->setCurrentIndex(1);
  mw::calls.clear();
  ProfilesDialog::selection.reset();
  ProfilesDialog::activeChanged = false;
  box->setCurrentIndex(0);
  CHECK(mw::called("saves unwatched"));
  CHECK(mw::called("profiles Default"));
  CHECK(mw::count("profiles exec") == 1);
  CHECK(box->currentText() == "Default");
  CHECK(switches().isEmpty());
  CHECK(mw::called("saves refresh"));
  // the dialog changed the profile in use: read again, then shown
  ProfilesDialog::activeChanged = true;
  mw::calls.clear();
  box->setCurrentIndex(0);
  CHECK(switches() == QStringList({"profile Default 1", "profile Default 0"}));
  CHECK(box->currentText() == "Default");
  ProfilesDialog::activeChanged = false;
  // another one chosen in it
  ProfilesDialog::selection = "Second";
  mw::calls.clear();
  box->setCurrentIndex(0);
  CHECK(switches() == QStringList({"profile Second 0"}));
  CHECK(box->currentText() == "Second");
  // one that is gone: the first profile
  ProfilesDialog::selection = "Gone";
  mw::calls.clear();
  box->setCurrentIndex(0);
  CHECK(box->currentText() == "Default");
  CHECK(switches() == QStringList({"profile Default 0"}));
  ProfilesDialog::selection.reset();

  // no profile left after the dialog: it opens again until there is one
  int execs = 0;
  ProfilesDialog::onExec = [&] {
    if (++execs == 1) {
      QFile::remove(w.instance + "/profiles/Default/modlist.txt");
      QFile::remove(w.instance + "/profiles/Second/modlist.txt");
    } else {
      kit::write(w.instance + "/profiles/Second/modlist.txt");
    }
  };
  mw::calls.clear();
  box->setCurrentIndex(0);
  CHECK(execs == 2);
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Second"}));
  // the profile it was on isn't listed any more: the first one
  CHECK(box->currentText() == "Second");
  ProfilesDialog::onExec = nullptr;

  // the Profiles button: the profile in use stays in the box with its list gone
  kit::write(w.instance + "/profiles/Default/modlist.txt");
  ProfilesDialog::onExec = [&] { kit::write(w.instance + "/profiles/Third/modlist.txt"); };
  act(win, "actionAdd_Profile")->trigger();
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Default", "Second", "Third"}));
  box->setCurrentIndex(1);
  ProfilesDialog::onExec = [&] { QFile::remove(w.instance + "/profiles/Default/modlist.txt"); };
  mw::calls.clear();
  act(win, "actionAdd_Profile")->trigger();
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Default", "Second", "Third"}));
  CHECK(box->currentText() == "Default");
  CHECK(switches().isEmpty());
  ProfilesDialog::onExec = nullptr;
}

// the profiles folder changed in Settings: the box lists the new one's
void profilesFolderMoved()
{
  World w("profilesmoved");
  MainWindow& win = w.open();
  auto* box       = child<QComboBox>(win, "profileBox");
  const QString other = w.root + "/other profiles";
  kit::write(other + "/Alpha/modlist.txt");
  SettingsDialog::answer  = QDialog::Accepted;
  SettingsDialog::restart = true;
  SettingsDialog::onExec  = [&](Settings& s) { s.paths().setProfiles(other); };
  mw::calls.clear();
  act(win, "actionSettings")->trigger();
  // the profile in use isn't there: the first one there is
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Alpha"}));
  CHECK(box->currentText() == "Alpha");
  CHECK(switches() == QStringList({"profile Alpha 0"}));
  // and where it is, it stays (shown again from the rebuilt box, so activated again)
  const QString third = w.root + "/third profiles";
  kit::write(third + "/Alpha/modlist.txt");
  kit::write(third + "/Beta/modlist.txt");
  SettingsDialog::onExec = [&](Settings& s) { s.paths().setProfiles(third); };
  mw::calls.clear();
  act(win, "actionSettings")->trigger();
  CHECK(boxItems(box) == QStringList({"Manage profiles…", "Alpha", "Beta"}));
  CHECK(box->currentText() == "Alpha");
  CHECK(switches() == QStringList({"profile Alpha 0"}));
  SettingsDialog::onExec  = nullptr;
  SettingsDialog::answer  = QDialog::Rejected;
  SettingsDialog::restart = false;
}

// =============================================================================
// the programs and Run

void programsBox()
{
  {
    World w("programs");
    QPixmap blue(16, 16);
    blue.fill(Qt::blue);
    w.game.m_icon        = QIcon(blue);
    w.game.m_executables = {MOBase::ExecutableInfo("Skyrim Special Edition",
                                                   QFileInfo(w.root + "/game/SkyrimSE.exe"))};
    addProgram(w, "Skyrim Special Edition");
    addProgram(w, "Hidden one", Executable::Hide);
    addProgram(w, "Explore Virtual Folder");
    addProgram(w, "Tool");
    // a program whose file isn't named: no icon of its own
    w.core->executables.setExecutable(Executable("Unnamed"));
    MainWindow& win = w.open();
    auto* box       = child<QComboBox>(win, "executablesListBox");
    auto* run       = child<QToolButton>(win, "startButton");
    CHECK(boxItems(box) == QStringList({"Edit programs…", "Skyrim Special Edition",
                                        "Explore Virtual Folder", "Tool", "Unnamed"}));
    // the game's own program gets the game's icon, the virtual folder its own
    CHECK(!box->itemIcon(1).isNull());
    CHECK(!box->itemIcon(2).isNull());
    CHECK(box->itemIcon(4).isNull());
    CHECK(box->itemData(1, Qt::SizeHintRole).toSize().height() == box->iconSize().height() + 4);
    // the first program chosen; a long list scrolls
    CHECK(box->currentIndex() == 1);
    CHECK(run->isEnabled());
    CHECK(box->maxVisibleItems() == 8);
    CHECK(box->view()->maximumHeight() == 320);

    // a rebuilt list keeps the program chosen
    box->setCurrentIndex(3);
    emit DataTab::last->executablesChanged();
    CHECK(box->currentText() == "Tool");

    // Run starts it, and is back once it is done
    mw::calls.clear();
    run->click();
    CHECK(mw::called("run Tool"));
    CHECK(mw::called("wait flags 1"));
    CHECK(run->isEnabled());

    // "Edit programs…": the dialog on the chosen program (hidden ones count in it), then
    // the program chosen again
    EditExecutablesDialog::answer = QDialog::Accepted;
    mw::calls.clear();
    box->setCurrentIndex(0);
    CHECK(mw::called("executables 3"));
    CHECK(mw::called("executables exec"));
    CHECK(box->currentText() == "Tool");
    CHECK(run->isEnabled());
    // the program removed in it: the first one
    EditExecutablesDialog::onExec = [&] { w.core->executables.remove("Tool"); };
    box->setCurrentIndex(0);
    CHECK(box->findText("Tool") < 0);
    CHECK(box->currentText() == "Skyrim Special Edition");
    // a program the dialog doesn't find: its first row
    box->setItemText(1, "Renamed elsewhere");
    EditExecutablesDialog::onExec = nullptr;
    mw::calls.clear();
    box->setCurrentIndex(0);
    CHECK(mw::called("executables 0"));
    // what the dialog throws is said
    EditExecutablesDialog::fails = true;
    {
      OnDialog said([](QDialog* d) {
        CHECK(qobject_cast<QMessageBox*>(d)->text() == "broken programs");
      });
      box->setCurrentIndex(0);
      CHECK(said.seen == 1);
    }
    EditExecutablesDialog::fails  = false;
    EditExecutablesDialog::answer = QDialog::Rejected;
    // the box off while it is rebuilt: nothing
    box->setEnabled(false);
    mw::calls.clear();
    box->setCurrentIndex(0);
    CHECK(!mw::called("executables exec"));
    box->setEnabled(true);
  }
  {
    // every program hidden: a row that says so, and nothing to run
    World w("programs-hidden");
    addProgram(w, "Only", Executable::Hide);
    MainWindow& win = w.open();
    auto* box       = child<QComboBox>(win, "executablesListBox");
    CHECK(boxItems(box) == QStringList({"Edit programs…", "No programs"}));
    CHECK(box->currentIndex() == 1);
    CHECK(!child<QToolButton>(win, "startButton")->isEnabled());
    mw::calls.clear();
    CHECK(invoke(win, "launchSelectedExecutable"));
    CHECK(mw::count("run ") == 0);
  }
}

// =============================================================================
// the mod pages' menu: the plugins' pages, the game's and the games it takes mods from

void modPageMenu()
{
  World w("modpagemenu");
  Game skyrim, enderal, unpaged;
  skyrim.m_shortName  = "Skyrim";
  enderal.m_shortName = "Enderal";
  unpaged.m_shortName = "Unpaged";
  skyrim.m_display    = "Skyrim";
  enderal.m_display   = "Enderal";
  w.plugins.games     = {&w.game, &skyrim, &enderal, &unpaged};
  w.game.m_primary    = {"SkyrimSE", "Skyrim"};
  w.game.m_valid      = {"Unpaged", "Unknown", "Enderal", "Skyrim"};
  NexusInterface::instance().withoutPage = {"Unpaged"};
  mw::ModPagePlugin zeta("Zeta pages"), alpha("Alpha pages");
  w.plugins.modPages = {&zeta, &alpha};
  MainWindow& win    = w.open();
  QMenu* menu        = act(win, "actionModPage")->menu();
  CHECK(entries(menu) ==
        QStringList({"Alpha pages", "Zeta pages", "Visit Skyrim Special Edition on Nexus",
                     "Visit Skyrim on Nexus", "-", "Visit Enderal on Nexus", "-",
                     "Download a Nexus collection…", "Browse collections…"}));
  CHECK(act(win, "actionModPage")->isVisible());
  // Change language twice without restarting. The catalog belongs to the test,
  // not the machine, and only answers for the three dynamic Nexus labels.
  struct MenuTranslator final : QTranslator
  {
    bool isEmpty() const override { return false; }
    QString translate(const char* context, const char* text, const char*, int) const override
    {
      if (qstrcmp(context, "QObject") == 0 && qstrcmp(text, "Visit %1 on Nexus") == 0) {
        return QStringLiteral("Visitar %1 en Nexus");
      }
      if (qstrcmp(context, "MainWindow") == 0) {
        if (qstrcmp(text, "Download a Nexus collection…") == 0) {
          return QStringLiteral("Descargar una colección de Nexus…");
        }
        if (qstrcmp(text, "Browse collections…") == 0) {
          return QStringLiteral("Explorar colecciones…");
        }
      }
      return {};
    }
  } translator;
  const auto english = entries(menu);
  const auto actions = menu->actions();
  QPointer<QAction> browse = actions.value(8);
  auto* profile = child<QComboBox>(win, "profileBox");
  profile->setFocus(Qt::OtherFocusReason);
  auto* focus = win.focusWidget();
  CHECK(QCoreApplication::installTranslator(&translator));
  emit w.settings->languageChanged("zz_ZZ");
  CHECK(entries(menu) ==
        QStringList({"Alpha pages", "Zeta pages", "Visitar Skyrim Special Edition en Nexus",
                     "Visitar Skyrim en Nexus", "-", "Visitar Enderal en Nexus", "-",
                     "Descargar una colección de Nexus…", "Explorar colecciones…"}));
  CHECK(act(win, "actionModPage")->menu() == menu && menu->actions() == actions);
  CHECK(browse && win.focusWidget() == focus);
  CHECK(QCoreApplication::removeTranslator(&translator));
  emit w.settings->languageChanged("en_US");
  CHECK(entries(menu) == english);
  CHECK(act(win, "actionModPage")->menu() == menu && menu->actions() == actions);
  CHECK(browse && win.focusWidget() == focus);
  // each opens its page, once the menu has closed
  mw::calls.clear();
  menu->actions().value(0)->trigger();
  menu->actions().value(3)->trigger();
  CHECK(mw::count("shell ") == 0);
  QTest::qWait(30);
  CHECK(mw::called("shell https://example.invalid/Alpha pages"));
  CHECK(mw::called("shell https://www.nexusmods.com/skyrim"));
  CHECK(mw::count("shell ") == 2);
  mw::calls.clear();
  menu->actions().value(7)->trigger();
  menu->actions().value(8)->trigger();
  QTest::qWait(30);
  CHECK(mw::count("collection asked") == 1);
  CHECK(mw::count("collection browser ") == 1);
  NexusInterface::instance().withoutPage.clear();
}

// =============================================================================
// the archives list

// an archive of `files` (name, contents) in its data folder
void writeArchive(const QString& path, const std::vector<std::pair<std::string, QByteArray>>& files)
{
  bsawriter::Folder data{"data", {}};
  for (const auto& [name, content] : files) {
    data.files.push_back({name, content});
  }
  CHECK(bsawriter::write(path, {data}));
}

struct Archives
{
  World w;
  QString mod;
  MOShared::DirectoryStats stats;
  std::unique_ptr<MOShared::DirectoryEntry> files;

  explicit Archives(const QString& name) : w(name)
  {
    const QString data = w.root + "/game/Data";
    for (const char* f : {"Skyrim - Textures.bsa", "Update.bsa", "Skyrim - Invalidation.bsa",
                          "Unloaded.bsa", "Skyrim.esm", "notes.txt"}) {
      kit::write(data + "/" + f);
    }
    mod = w.instance + "/mods/A mod";
    writeArchive(mod + "/A mod.bsa", {{"one.txt", "first"}, {"two.txt", "second"}});
    writeArchive(mod + "/A mod - Extra.bsa", {{"three.txt", "third"}});
    kit::write(mod + "/A mod.esp");
    ModInfo::updateFromDisc(w.instance + "/mods", *w.core, false, 1);
    files = std::make_unique<MOShared::DirectoryEntry>(L"data", nullptr, 0);
    files->addFromOrigin(L"data", QDir::toNativeSeparators(data).toStdWString(), 0, stats);
    files->addFromOrigin(L"A mod", QDir::toNativeSeparators(mod).toStdWString(), 1, stats);
    w.core->directory = files.get();
    w.core->files     = {"Skyrim.esm", "A mod.esp", "Inactive.esp", "notes.txt"};
    w.core->plugins.names = {"Skyrim.esm", "A mod.esp"};
  }
  ~Archives() { w.window.reset(); }

  int originOf(const QString& name) const
  {
    return files->getOriginByName(name.toStdWString()).getID();
  }
};

QTreeWidgetItem* findArchive(QTreeWidget* tree, const QString& name)
{
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    for (int j = 0; j < tree->topLevelItem(i)->childCount(); ++j) {
      if (tree->topLevelItem(i)->child(j)->text(0) == name) {
        return tree->topLevelItem(i)->child(j);
      }
    }
  }
  return nullptr;
}

QStringList groupNames(QTreeWidget* tree)
{
  QStringList list;
  for (int i = 0; i < tree->topLevelItemCount(); ++i) {
    list << tree->topLevelItem(i)->text(0);
  }
  return list;
}

void archiveList()
{
  {
    Archives a("archives");
    auto invalidation = std::make_shared<FakeInvalidation>();
    auto ini          = std::make_shared<IniArchives>();
    ini->loaded       = {"Unloaded.bsa"};
    a.w.plugins.gameFeatures().features = {invalidation, ini};
    a.w.settings->game().setForceEnableCoreFiles(false);
    MainWindow& win = a.w.open();
    auto* tree      = child<QTreeWidget>(win, "bsaList");
    auto* tabs      = child<QTabWidget>(win, "tabWidget");
    const int tab   = tabs->indexOf(win.findChild<QWidget*>("bsaTab"));
    CHECK(tab >= 0);
    win.updateBSAList({"Skyrim - Textures.bsa"}, {"A mod.bsa", "Skyrim - Textures.bsa"});
    // one group per mod, the game's first, by their priority; only archives
    CHECK(groupNames(tree) == QStringList({"Base game", "A mod"}));
    CHECK(tree->topLevelItem(0)->childCount() == 4);
    CHECK(tree->topLevelItem(1)->childCount() == 2);
    CHECK(tree->topLevelItem(0)->isExpanded());
    // the invalidation archive first, then the loaded ones in their order
    CHECK(tree->topLevelItem(0)->child(0)->text(0) == "Skyrim - Invalidation.bsa");
    CHECK(tree->topLevelItem(0)->child(1)->text(0) == "Skyrim - Textures.bsa");
    CHECK(tree->topLevelItem(1)->child(0)->text(0) == "A mod.bsa");
    // loaded: with an active plugin of their name, or Update.bsa; never changed by hand
    for (const QString& name : {"Skyrim - Textures.bsa", "Update.bsa", "Skyrim - Invalidation.bsa",
                                "A mod.bsa", "A mod - Extra.bsa"}) {
      QTreeWidgetItem* item = findArchive(tree, name);
      CHECK(item != nullptr && item->checkState(0) == Qt::Checked && item->isDisabled());
    }
    QTreeWidgetItem* unloaded = findArchive(tree, "Unloaded.bsa");
    CHECK(unloaded != nullptr);
    if (unloaded == nullptr) {
      return;
    }
    CHECK(unloaded->checkState(0) == Qt::Unchecked);
    CHECK(unloaded->data(1, Qt::UserRole).toInt() == a.originOf("data"));
    // the game's INI loads it: said, on the row and on the tab
    CHECK(unloaded->toolTip(0) == "This bsa is enabled in the ini file so it may be required!");
    CHECK(!unloaded->icon(0).isNull());
    CHECK(!tabs->tabIcon(tab).isNull());
    CHECK(findArchive(tree, "Update.bsa")->toolTip(0).isEmpty());

    // Plugin, profile and INI spellings need not match the archive's case.
    // Keep the first occurrence in the profile, preserving the on-disk label.
    ini->loaded = {"UNLOADED.BSA"};
    win.updateBSAList({}, {"A MOD - EXTRA.BSA", "A mod.bsa", "A mod - Extra.bsa"});
    CHECK(tree->topLevelItem(1)->child(0)->text(0) == "A mod - Extra.bsa");
    CHECK(!findArchive(tree, "Unloaded.bsa")->toolTip(0).isEmpty());
    CHECK(!tabs->tabIcon(tab).isNull());

    // the core archives always loaded, when the setting says so
    a.w.settings->game().setForceEnableCoreFiles(true);
    win.updateBSAList({"UNLOADED.BSA"}, {});
    unloaded = findArchive(tree, "Unloaded.bsa");
    CHECK(unloaded->checkState(0) == Qt::Checked && unloaded->isDisabled());
    CHECK(unloaded->data(0, Qt::UserRole).toBool());
    CHECK(unloaded->toolTip(0).isEmpty());
    CHECK(tabs->tabIcon(tab).isNull());

    // a plugin with no name before its extension goes with every archive
    a.w.settings->game().setForceEnableCoreFiles(false);
    a.w.core->files << ".esp";
    a.w.core->plugins.names << ".esp";
    win.updateBSAList({}, {});
    CHECK(findArchive(tree, "Unloaded.bsa")->checkState(0) == Qt::Checked);

    // the list written to the profile: the loaded archives
    const QString written = a.w.instance + "/profiles/Default/archives.txt";
    QFile::remove(written);
    win.saveArchiveList();
    CHECK(QString::fromUtf8(kit::read(written)).split("\r\n", Qt::SkipEmptyParts).size() == 6);
    // not yet read by the core: not written
    QFile::remove(written);
    a.w.core->archivesInit = false;
    win.saveArchiveList();
    CHECK(!QFile::exists(written));
    a.w.core->archivesInit = true;
    // can't be written (the profile's folder is gone): said
    const QString profileDir = a.w.instance + "/profiles/Default";
    CHECK(QDir().rename(profileDir, profileDir + "-away"));
    {
      OnDialog said([](QDialog* d) {
        CHECK(qobject_cast<QMessageBox*>(d)->text().startsWith(
            "Failed to save the archive list: "));
      });
      win.saveArchiveList();
      CHECK(said.seen == 1);
    }
    // (the profile's own settings may have made the folder again meanwhile)
    QDir(profileDir).removeRecursively();
    CHECK(QDir().rename(profileDir + "-away", profileDir));

    // a row changed: the list written, and checked again a little later
    a.w.core->files.removeLast();
    a.w.core->plugins.names.removeLast();
    win.updateBSAList({}, {});
    QFile::remove(written);
    findArchive(tree, "Update.bsa")->setCheckState(0, Qt::Unchecked);
    waitFor([&] { return QFile::exists(written); });
    CHECK(!kit::read(written).contains("Update.bsa"));
    CHECK(kit::read(written).contains("A mod.bsa"));
    ini->loaded = {"Update.bsa"};
    waitFor([&] { return !findArchive(tree, "Update.bsa")->toolTip(0).isEmpty(); }, 1500);
    CHECK(!findArchive(tree, "Update.bsa")->toolTip(0).isEmpty());
  }
  {
    // a game without archives: no tab, and nothing to check
    Archives a("archives-none");
    MainWindow& win = a.w.open();
    auto* tabs      = child<QTabWidget>(win, "tabWidget");
    CHECK(tabs->indexOf(win.findChild<QWidget*>("bsaTab")) < 0);
    win.updateBSAList({}, {});
    CHECK(findArchive(child<QTreeWidget>(win, "bsaList"), "Unloaded.bsa")->toolTip(0).isEmpty());
    // a feature that came later finds no tab to mark
    auto ini    = std::make_shared<IniArchives>();
    ini->loaded = {"Unloaded.bsa"};
    a.w.plugins.gameFeatures().features = {ini};
    win.updateBSAList({}, {});
    CHECK(!findArchive(child<QTreeWidget>(win, "bsaList"), "Unloaded.bsa")->toolTip(0).isEmpty());
  }
}

// ---- extracting archives from the list's menu

// an item of the list whose memory is spoilt once it is deleted: whatever reads it after
// that crashes instead of reading what was there
class SpoiltWhenDeleted : public QTreeWidgetItem
{
public:
  using QTreeWidgetItem::QTreeWidgetItem;
  static inline std::vector<void*> kept;
  static void operator delete(void* p, std::size_t size)
  {
    std::memset(p, 0xFF, size);
    kept.push_back(p);
  }
  static void release()
  {
    for (void* p : kept) {
      ::operator delete(p);
    }
    kept.clear();
  }
};

// opens the list's menu on `item` (or at `at`), runs `f` with it open
void archiveMenu(QTreeWidget* tree, QPoint at, std::function<void(QMenu*)> f, int* seen = nullptr)
{
  OnPopup on(std::move(f));
  QMetaObject::invokeMethod(tree, "customContextMenuRequested", Qt::DirectConnection,
                            Q_ARG(QPoint, at));
  if (seen != nullptr) {
    *seen = on.seen;
  }
}

QPoint rowOf(QTreeWidget* tree, QTreeWidgetItem* item)
{
  tree->scrollToItem(item);
  return tree->visualItemRect(item).center();
}

void extract(QTreeWidget* tree, QTreeWidgetItem* item)
{
  archiveMenu(tree, rowOf(tree, item), [](QMenu* m) {
    CHECK(entries(m) == QStringList({"Extract..."}));
    m->actions().front()->trigger();
  });
}

// cancels the extraction's progress once it shows (kept cancelled when it reaches the end)
class CancelProgress : public QObject
{
public:
  CancelProgress() { qApp->installEventFilter(this); }
  ~CancelProgress() override { qApp->removeEventFilter(this); }
  int shown = 0;

  bool eventFilter(QObject* o, QEvent* e) override
  {
    if (e->type() == QEvent::Show) {
      if (auto* p = qobject_cast<QProgressDialog*>(o)) {
        ++shown;
        p->setAutoReset(false);
        QTimer::singleShot(0, p, &QProgressDialog::cancel);
      }
    }
    return false;
  }
};

void archiveExtraction()
{
  Archives a("extract");
  a.w.plugins.gameFeatures().features = {std::make_shared<FakeArchives>()};
  MainWindow& win = a.w.open();
  win.resize(1400, 900);
  win.show();
  auto* tabs = child<QTabWidget>(win, "tabWidget");
  tabs->setCurrentWidget(win.findChild<QWidget*>("bsaTab"));
  auto* tree = child<QTreeWidget>(win, "bsaList");
  win.updateBSAList({}, {});
  QTest::qWait(30);
  QTreeWidgetItem* archive = findArchive(tree, "A mod.bsa");
  CHECK(archive != nullptr);
  if (archive == nullptr) {
    return;
  }

  // an archive: its files where the user says
  const QString target = a.w.root + "/extracted";
  QDir().mkpath(target);
  mw::chosenDirectory = target;
  mw::calls.clear();
  extract(tree, archive);
  CHECK(mw::called("ask directory extractBSA"));
  CHECK(kit::read(target + "/data/one.txt") == "first");
  CHECK(kit::read(target + "/data/two.txt") == "second");
  CHECK(!QFile::exists(target + "/data/three.txt"));
  // no folder chosen: nothing
  QDir(target).removeRecursively();
  QDir().mkpath(target);
  mw::chosenDirectory.clear();
  extract(tree, archive);
  CHECK(!QFile::exists(target + "/data/one.txt"));
  mw::chosenDirectory = target;
  // a mod's row: all of its archives
  extract(tree, archive->parent());
  CHECK(kit::read(target + "/data/one.txt") == "first");
  CHECK(kit::read(target + "/data/three.txt") == "third");
  // cancelled: the next archive isn't read (each has its own progress)
  {
    CancelProgress cancel;
    extract(tree, archive->parent());
    CHECK(cancel.shown == 1);
  }
  // a click beside the rows: no menu
  {
    int seen = -1;
    archiveMenu(tree, QPoint(5, tree->viewport()->height() - 3), {}, &seen);
    CHECK(seen == 0);
  }

  // rows that are not archives of an origin: nothing asked
  auto* loose = new QTreeWidgetItem(tree, QStringList{"No origin"});
  new QTreeWidgetItem(loose, QStringList{"stray.bsa"});
  mw::calls.clear();
  extract(tree, loose);
  CHECK(!mw::called("ask directory extractBSA"));

  // archives that can't be read: said, and nothing more is extracted
  const int modOrigin = a.originOf("A mod");
  kit::write(a.mod + "/Broken.bsa", "not an archive at all, just some text");
  const auto addRow = [&](const QString& name) {
    auto* group = new QTreeWidgetItem(tree, QStringList{"Unreadable"});
    auto* row   = new QTreeWidgetItem(group, QStringList{name});
    row->setData(1, Qt::UserRole, modOrigin);
    return row;
  };
  const QString modPath = QDir::fromNativeSeparators(a.mod);
  for (const QString& name : {"Gone.bsa", "Broken.bsa"}) {
    QTreeWidgetItem* row = addRow(name);
    OnDialog said([&](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text().startsWith(
          "failed to read " + modPath + "/" + name + ": "));
    });
    extract(tree, row);
    CHECK(said.seen == 1);
  }

  // an archive whose names don't match their hashes: extracted, and said
  {
    const QString odd = a.mod + "/Odd.bsa";
    writeArchive(odd, {{"odd.txt", "odd"}});
    QByteArray bytes        = kit::read(odd);
    const BSAHash hash      = calculateBSAHash("odd.txt");
    const QByteArray needle = QByteArray(reinterpret_cast<const char*>(&hash), sizeof(hash));
    const auto at           = bytes.indexOf(needle);
    CHECK(at > 0);
    bytes[at] = static_cast<char>(bytes[at] ^ 0x5A);
    kit::write(odd, bytes);
    OnDialog said([](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text() ==
            "This archive contains invalid hashes. Some files may be broken.");
    });
    extract(tree, addRow("Odd.bsa"));
    CHECK(said.seen == 1);
    CHECK(kit::read(target + "/data/odd.txt") == "odd");
  }

  // the files can't be written (no such folder, a full disk): said
  mw::chosenDirectory = a.w.root + "/missing/deeper";
  {
    OnDialog said([&](QDialog* d) {
      CHECK(qobject_cast<QMessageBox*>(d)->text().startsWith(
          "Some files of " + QDir::toNativeSeparators(a.mod + "/A mod.bsa") +
          " couldn't be extracted to " + QDir::toNativeSeparators(mw::chosenDirectory)));
    });
    extract(tree, findArchive(tree, "A mod.bsa"));
    waitFor([&] { return said.seen == 1; }, 1000);
    CHECK(said.seen == 1);
  }
  mw::chosenDirectory.clear();
}

// the list is rebuilt while its menu is open (a refresh): the archive extracted is still
// the one the menu was opened on
void archiveListRebuilt()
{
  Archives a("extract-rebuilt");
  a.w.plugins.gameFeatures().features = {std::make_shared<FakeArchives>()};
  MainWindow& win = a.w.open();
  win.resize(1400, 900);
  win.show();
  child<QTabWidget>(win, "tabWidget")->setCurrentWidget(win.findChild<QWidget*>("bsaTab"));
  auto* tree = child<QTreeWidget>(win, "bsaList");
  tree->clear();
  QTest::qWait(30);
  const QString target = a.w.root + "/extracted";
  QDir().mkpath(target);
  mw::chosenDirectory = target;
  auto* group = new SpoiltWhenDeleted(tree, QStringList{"A mod"});
  auto* row   = new SpoiltWhenDeleted(group, QStringList{"A mod - Extra.bsa"});
  row->setData(1, Qt::UserRole, a.originOf("A mod"));
  int seen = 0;
  archiveMenu(
      tree, rowOf(tree, row),
      [&](QMenu* m) {
        tree->clear();
        m->actions().front()->trigger();
      },
      &seen);
  CHECK(seen == 1);
  CHECK(kit::read(target + "/data/three.txt") == "third");
  SpoiltWhenDeleted::release();
  mw::chosenDirectory.clear();
}

// a pinned program gone from the list: its button does nothing, and its menu can't remove it
void pinnedGone()
{
  World w("pinned-gone");
  addProgram(w, "Pinned", Executable::ShowInToolbar);
  MainWindow& win = w.open();
  win.resize(1500, 800);
  win.show();
  QTest::qWait(60);
  auto* bar      = child<QToolBar>(win, "toolBar");
  QAction* pinned = nullptr;
  for (QAction* a : bar->actions()) {
    if (a->objectName() == "custom__Pinned") {
      pinned = a;
    }
  }
  CHECK(pinned != nullptr);
  if (pinned == nullptr) {
    return;
  }
  w.core->executables.remove("Pinned");
  mw::calls.clear();
  pinned->trigger();
  CHECK(mw::count("run ") == 0);
  // asked by something else than its button: nothing
  CHECK(invoke(win, "startExeAction"));
  CHECK(mw::count("run ") == 0);
  act(win, "actionToolBarIconsOnly")->trigger();
  QTest::qWait(60);
  {
    OnPopup on([](QMenu* m) { m->actions().front()->trigger(); });
    CHECK(QMetaObject::invokeMethod(bar, "customContextMenuRequested", Qt::DirectConnection,
                                    Q_ARG(QPoint, bar->widgetForAction(pinned)->geometry().center())));
    CHECK(on.seen == 1);
  }
  CHECK(bar->actions().contains(pinned));

  // the downloads' "show hidden" box, and Refresh
  mw::calls.clear();
  child<QCheckBox>(win, "showHiddenBox")->setChecked(true);
  CHECK(mw::called("downloads hidden shown 1"));
  act(win, "action_Refresh")->trigger();
  CHECK(mw::called("refresh 1"));
}
