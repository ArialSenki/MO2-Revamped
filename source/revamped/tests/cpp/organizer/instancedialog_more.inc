// MO2 Revamped: more of instancedialog_test.cpp (not shipped), which includes this file: when an
// instance was last used, the list after instances go away outside MO2, settings files that
// can't be read or written, locked folders and shortcuts, the single Elden Ring setup, and the
// Qt Quick version of the window (its view and bridge are stand-ins).

void setModified(const QString& file, const QDateTime& when)
{
  QFile f(file);
  CHECK(f.open(QIODevice::ReadWrite) &&
        f.setFileTime(when, QFileDevice::FileModificationTime));
}

// a file nothing else may open while this lives
struct Held
{
  HANDLE handle;
  explicit Held(const QString& file, DWORD share = 0)
      : handle(::CreateFileW(QDir::toNativeSeparators(file).toStdWString().c_str(),
                             GENERIC_READ, share, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, nullptr))
  {
    CHECK(handle != INVALID_HANDLE_VALUE);
  }
  ~Held()
  {
    if (handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(handle);
    }
  }
};

void lastUse()
{
  Rig r;
  const QDateTime now = QDateTime::currentDateTime();
  const std::pair<const char*, int> ages[] = {{"Today", 0}, {"Yesterday", 1},
                                              {"Days", 3}, {"Old", 40}};
  for (const auto& [name, days] : ages) {
    const QString dir = Rig::global(name);
    r.make(dir);
    setModified(dir + "/ModOrganizer.ini", now.addDays(-days));
  }
  // the log is newer than the settings: it counts
  kit::write(Rig::global("Old") + "/logs/mo_interface.log", "log");
  setModified(Rig::global("Old") + "/logs/mo_interface.log", now.addDays(-30));
  r.make(Rig::global("Gone"));
  r.open();
  CHECK(r.caption("Today") ==
        QString::fromUtf8("Global · today at %1")
            .arg(QLocale().toString(now.time(), QLocale::ShortFormat)));
  CHECK(r.caption("Yesterday") == QString::fromUtf8("Global · yesterday"));
  CHECK(r.caption("Days") == QString::fromUtf8("Global · 3 days ago"));
  CHECK(r.caption("Old") ==
        QString::fromUtf8("Global · %1")
            .arg(QLocale().toString(now.addDays(-30).date(), QLocale::ShortFormat)));
  CHECK(r.caption("Gone").startsWith(QString::fromUtf8("Global · ")));
  // its files removed while it is listed: no date, when the list is filled again
  QFile::remove(Rig::global("Gone") + "/ModOrganizer.ini");
  r.view("Name");
  CHECK(r.caption("Gone") == "Global");
}

void goneOutside()
{
  {
    // the last instance's folder removed outside MO2: said, and the one before it is
    // selected
    Rig z;
    z.make(Rig::global("Zulu"));
    z.open();
    z.choose("Zulu");
    QDir(Rig::global("Zulu")).removeRecursively();
    z.dialog->openSelectedInstance();
    CHECK(z.driver.saw("no longer exists"));
    CHECK(!z.rows().contains("Zulu") && z.selected() == "Beta");
    // every one of them: nothing selected, and said what to do
    z.choose("Alpha");
    QDir(g_app + "/GlobalInstances").removeRecursively();
    QDir(g_app + "/PortableInstances").removeRecursively();
    z.dialog->openSelectedInstance();
    CHECK(z.rows().isEmpty() && z.selected().isEmpty());
    CHECK(!z.button("deleteInstance")->isEnabled());
    bool said = false;
    for (QLabel* l : z.dialog->findChildren<QLabel*>()) {
      said |= l->text().startsWith("No instances yet.");
    }
    CHECK(said);
  }
  {
    // nothing selected in the list: no details
    Rig n;
    n.open();
    n.choose("Alpha");
    CHECK(n.button("deleteInstance")->isEnabled());
    n.list()->selectionModel()->clearSelection();
    CHECK(!n.button("deleteInstance")->isEnabled());
  }
  {
    // no current instance: the first one is selected
    Rig first;
    InstanceManager::singleton().clearCurrentInstance();
    first.open();
    CHECK(!first.selected().isEmpty());
  }
  {
    // the program's own folder as the portable instance, chosen by its folder's name
    Rig root;
    root.make(g_app);
    CHECK(QFileInfo(g_app).fileName() == "app");
    root.open();
    root.choose("app");
    CHECK(root.selected() == "Portable");
    // portable.txt keeps portable mode on without that instance
    CHECK(!root.dialog->rootPortableKeepsGlobalInstances());
  }
}

void badSettings()
{
  // a settings file with a broken line: renaming says it couldn't be updated. Another
  // instance's settings that can't be opened right now are passed over
  Rig r;
  r.make(Rig::global("Alpha"), "[broken");
  r.open();
  const QString gamma = Rig::portable("Gamma") + "/ModOrganizer.ini";
  // changed, so it is read again, and held so it can't be
  const auto hold = [](const QString& ini) {
    setModified(ini, QDateTime::currentDateTime().addSecs(60));
    return std::make_unique<Held>(ini);
  };
  r.choose("Alpha");
  auto held = hold(gamma);
  r.answerName("Renamed", "Rename");
  r.dialog->rename();
  CHECK(r.driver.saw("its settings file could not be updated"));
  CHECK(QFileInfo::exists(Rig::global("Renamed") + "/ModOrganizer.ini"));
  // its size can't be told
  held.reset();
  held = hold(Rig::global("Beta") + "/ModOrganizer.ini");
  r.choose("Beta");
  CHECK(r.value("Unknown"));
  held.reset();
  // and deleting one looks past the held one too
  held = hold(gamma);
  r.driver.clear();
  r.choose("Renamed");
  r.answer("Move to Recycle Bin");
  r.dialog->deleteInstance();
  held.reset();
  CHECK(r.driver.names.contains("DeleteInstanceDialog"));
  CHECK(!QFileInfo::exists(Rig::global("Renamed") + "/ModOrganizer.ini"));

  // a copy whose settings can't even be read
  Rig c;
  c.open();
  c.choose("Alpha");
  g_afterCopy = [&](const QString& to) {
    held = std::make_unique<Held>(to + "/ModOrganizer.ini");
  };
  c.answerName("Locked", "Duplicate");
  c.dialog->duplicateInstance();
  g_afterCopy = nullptr;
  held.reset();
  CHECK(c.driver.saw("the copy's settings file could not be updated"));

  // an empty path in another instance's settings keeps nothing from being deleted
  Rig e;
  e.make(Rig::global("Beta"), "download_directory=");
  e.open();
  e.choose("Alpha");
  e.answer("Move to Recycle Bin");
  e.dialog->deleteInstance();
  CHECK(!e.driver.saw("Other instances use these folders"));

  // an instance with nothing left to delete
  Rig n;
  n.open();
  n.choose("Alpha");
  QDir(Rig::global("Alpha")).removeRecursively();
  n.answer("Move to Recycle Bin");
  n.dialog->deleteInstance();
  CHECK(n.driver.saw("No files or folders were found."));
  CHECK(n.driver.saw("Nothing to delete."));
}

void lockedThings()
{
  // a renamed instance's desktop shortcut that can't be made again, and the settings a
  // Nolvus link kept, pointed at the new folder
  Rig r;
  const QString alpha = Rig::global("Alpha");
  kit::write(alpha + "/ModOrganizer.ini.linked-backup",
             "[Settings]\nmod_directory=" + alpha.toUtf8() + "/mods\n");
  r.open();
  r.choose("Alpha");
  r.dialog->toggleShortcut();
  CHECK(Rig::shortcuts().size() == 1);
  const QString link = Rig::shortcuts().value(0);
  const QString next = g_desktop + "/" + QString(link).replace("Alpha", "Beside");
  CHECK(next.endsWith(".lnk") && !next.endsWith("/" + link));
  QDir().mkpath(next);
  kit::logLines().clear();
  r.answerName("Beside", "Rename");
  r.dialog->rename();
  CHECK(kit::logHas("could not be renamed"));
  CHECK(kit::read(Rig::global("Beside") + "/ModOrganizer.ini.linked-backup")
            .contains("Beside/mods"));
  // and one that can't be made at all is said
  QDir(next).removeRecursively();
  kit::write(g_root + "/blocked", "x");
  env::setShortcutFolders(
      [] {
        return g_root + "/blocked/desktop";
      },
      [] {
        return g_root + "/startmenu";
      });
  r.driver.clear();
  r.dialog->toggleShortcut();
  CHECK(r.driver.saw("The desktop shortcut could not be changed."));
  env::setShortcutFolders(
      [] {
        return g_desktop;
      },
      [] {
        return g_root + "/startmenu";
      });

  // profiles elsewhere and an old profiles folder in the instance that something holds:
  // it can't be set aside, and the copy is said to share the mod lists
  Rig h;
  const QString profiles = g_root + "/shared/Profiles";
  h.make(Rig::global("Alpha"), "profiles_directory=" + profiles);
  kit::write(profiles + "/Main/modlist.txt", "+A\r\n");
  h.open();
  h.choose("Alpha");
  std::unique_ptr<Held> held;
  g_afterCopy = [&](const QString& to) {
    if (!held) {
      held = std::make_unique<Held>(to + "/profiles/Default/modlist.txt");
    }
  };
  kit::logLines().clear();
  h.answerName("Held", "Duplicate");
  h.dialog->duplicateInstance();
  g_afterCopy = nullptr;
  held.reset();
  CHECK(kit::logHas("can't set the old profiles folder"));
  CHECK(h.driver.saw("shares its mod lists with the original"));

  // the copy's own profiles made, but its settings can't say so
  Rig s;
  s.make(Rig::global("Alpha"), "profiles_directory=" + profiles);
  QDir(Rig::global("Alpha") + "/profiles").removeRecursively();
  kit::write(profiles + "/Main/modlist.txt", "+A\r\n");
  s.open();
  s.choose("Alpha");
  const QString ini = Rig::global("Stuck") + "/ModOrganizer.ini";
  int copies = 0;
  g_afterCopy = [&](const QString&) {
    if (++copies == 2) {
      QFile::setPermissions(ini, QFile::ReadOwner | QFile::ReadUser);
    }
  };
  kit::logLines().clear();
  s.answerName("Stuck", "Duplicate");
  s.dialog->duplicateInstance();
  g_afterCopy = nullptr;
  QFile::setPermissions(ini, QFile::ReadOwner | QFile::WriteOwner);
  CHECK(copies == 2 && kit::logHas("can't set the profiles folder of"));
}

void smallThings()
{
  Rig r;
  // a name that starts with a dot is a folder name like any other
  r.make(Rig::global("Lost"), "");
  kit::write(Rig::global("Lost") + "/ModOrganizer.ini",
             "[General]\ngameName=Another Game\n");
  GlobalSettings::setInstanceValue("InstanceGroups", "Beta", "Tests");
  r.open();
  r.choose("Alpha");
  bool offered = false;
  r.driver.dialogs.push_back([&](QDialog* d) {
    d->findChild<QLineEdit*>("instanceNameEdit")->setText(".dotted");
    for (QPushButton* b : d->findChildren<QPushButton*>()) {
      offered |= b->text() == "Rename" && b->isEnabled();
    }
    d->reject();
  });
  r.dialog->rename();
  CHECK(offered);
  // the groups there are, to choose from
  QStringList groups;
  r.driver.dialogs.push_back([&](QDialog* d) {
    auto* combo = d->findChild<QComboBox*>("instanceGroupCombo");
    for (int i = 0; i < combo->count(); ++i) {
      groups << combo->itemText(i);
    }
    d->reject();
  });
  r.dialog->changeGroup();
  CHECK(groups == QStringList{"Tests"});
  // a game no plugin manages can't be opened
  r.choose("Lost");
  CHECK(!r.button("switchToInstance")->isEnabled());
  r.driver.clear();
  r.dialog->openSelectedInstance();
  CHECK(r.driver.titles.isEmpty() && g_exits == 0);
  // an instance that isn't linked to Nolvus has nothing to transfer
  r.choose("Alpha");
  r.dialog->transferSelectedNolvus();
  CHECK(r.driver.titles.isEmpty());
  // before any instance's settings are open, switching asks nothing
  CHECK(Settings::maybeInstance() == nullptr);
  CHECK(InstanceManagerDialog::confirmSwitch(nullptr,
                                             Instance(Rig::global("Alpha"), false)));
  CHECK(r.driver.titles.isEmpty());
  // a menu asked for a row of an instance that is gone shows none
  r.list()->clearSelection();
  QStandardItemModel other;
  other.appendRow(new QStandardItem("gone"));
  other.item(0)->setData(99, Qt::UserRole + 2);
  r.driver.clear();
  InstancesQuickBridge::rowMenu(r.dialog.get(), other.index(0, 0));
  QTest::qWait(30);
  CHECK(r.driver.menuEntries.isEmpty());
  // a window smaller than its details grows when shown
  Rig shrunk;
  shrunk.dialog = std::make_unique<InstanceManagerDialog>(shrunk.plugins);
  shrunk.dialog->setMinimumSize(0, 0);
  shrunk.dialog->resize(900, 200);
  shrunk.dialog->show();
  QApplication::processEvents();
  CHECK(shrunk.dialog->height() >= 560 && shrunk.dialog->minimumHeight() >= 560);
}

void sizeScans()
{
  Rig r;
  for (const char* name : {"Alpha", "Beta"}) {
    QDir(Rig::global(name)).removeRecursively();
  }
  QDir(Rig::portable("Gamma")).removeRecursively();
  r.open();
  // nothing was scanned: nothing to wait for
  InstancesQuickBridge::stopScan(r.dialog.get());
  CHECK(r.rows().isEmpty());
  // a scan still waiting for a thread is waited for before a folder is touched
  QThreadPool::globalInstance()->waitForDone();
  const int threads = QThreadPool::globalInstance()->maxThreadCount();
  QThreadPool::globalInstance()->setMaxThreadCount(1);
  Rig busy;
  std::atomic_bool release{false};
  QThreadPool::globalInstance()->start([&] {
    QElapsedTimer t;
    t.start();
    while (!release && t.elapsed() < 800) {
      QThread::msleep(10);
    }
  });
  busy.open();
  busy.choose("Alpha");
  QElapsedTimer waited;
  waited.start();
  InstancesQuickBridge::stopScan(busy.dialog.get());
  CHECK(waited.elapsed() >= 50 && waited.elapsed() < 2000);
  release = true;
  QThreadPool::globalInstance()->waitForDone();
  QThreadPool::globalInstance()->setMaxThreadCount(threads);
}

void eldenRingSetup()
{
  Rig r;
  kit::write(g_app + "/eldenring-only.portable", "x");
  r.open();
  CHECK(r.button("createNew") == nullptr || r.button("createNew")->isHidden());
  InstancesQuickBridge::createNew(r.dialog.get());
  CHECK(g_wizard.opened == 0);
  QFile::remove(g_app + "/eldenring-only.portable");
}

void quickVersion()
{
  g_quick = true;
  {
    InstancesQuickBridge::reset(true);
    Rig r;
    r.open();
    r.choose("Alpha");
    auto* controls = r.dialog->findChild<QWidget*>("instanceControls");
    // the view in front, the controls behind it never shown but still working
    CHECK(controls && controls->isHidden() && !r.button("switchToInstance")->isVisible());
    CHECK(InstancesQuickBridge::view() && InstancesQuickBridge::view()->isVisible() &&
          InstancesQuickBridge::view()->minimumHeight() > 0 &&
          InstancesQuickBridge::view()->minimumHeight() <= 800);
    CHECK(InstancesQuickBridge::filled >= 1 && InstancesQuickBridge::syncs >= 1);
    for (QShortcut* s : r.dialog->findChildren<QShortcut*>()) {
      if (s->key() == QKeySequence(QKeySequence::Find)) {
        emit s->activated();
      }
    }
    CHECK(InstancesQuickBridge::searches == 1);
    r.answer("Cancel");
    for (QShortcut* s : r.dialog->findChildren<QShortcut*>()) {
      if (s->key() == QKeySequence(Qt::Key_F2)) {
        emit s->activated();
      }
    }
    QTest::qWait(30);
    CHECK(r.driver.names.contains("InstanceNameDialog"));
  }
  {
    // a view that can't be made: the widgets after all
    InstancesQuickBridge::reset(false);
    Rig r;
    r.open();
    CHECK(r.button("switchToInstance")->isVisible());
    CHECK(InstancesQuickBridge::syncs == 0 && InstancesQuickBridge::filled == 0);
  }
  g_quick = false;
}
