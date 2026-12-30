// MO2 Revamped: the main window's tests of the profile's backups (made, restored and
// deleted), the first start's questions, what an earlier run left half done, the script
// extender's offer, and dragging and dropping onto the window (not shipped). Part of
// mainwindow_test.cpp, after mainwindow_profiles.inc; uses mainwindow_window.inc's helpers.
//
// Everything is written in the test's own folders. The shell's file operations of uibase
// (shellCopy, shellMove, shellDelete) are the real ones unless a test puts FileOps in
// front of them; the Recycle Bin of the backups' deletes is testRecycle()
// (mainwindow_test.cpp), which deletes for good and never reaches the real bin.

// ---- helpers

// answers the modal dialogs as they come, one step each, and keeps their titles and texts;
// a dialog past the steps is closed (and counted in `extra`)
class Dialogs : public QObject
{
public:
  using Step = std::function<void(QDialog*)>;
  explicit Dialogs(std::vector<Step> steps = {}) : m_steps(std::move(steps))
  {
    QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (d == nullptr || !d->isVisible() || m_busy) {
        m_seen = nullptr;
        return;
      }
      // answered from the next tick on: what was queued when it opened runs first
      if (d != m_seen) {
        m_seen = d;
        return;
      }
      m_seen = nullptr;
      m_busy = true;
      titles << d->windowTitle();
      QStringList t;
      for (auto* l : d->findChildren<QLabel*>()) {
        if (!l->text().isEmpty()) {
          t << l->text();
        }
      }
      if (auto* box = qobject_cast<QMessageBox*>(d)) {
        t << box->text();
      }
      for (auto* b : d->findChildren<QAbstractButton*>()) {
        t << b->text();
        if (auto* link = qobject_cast<QCommandLinkButton*>(b)) {
          t << link->description();
        }
      }
      texts << t.join('\n');
      if (m_next < m_steps.size()) {
        const Step step = m_steps[m_next++];
        step(d);
      } else {
        ++extra;
      }
      if (d->isVisible() && QApplication::activeModalWidget() == d) {
        d->reject();
      }
      m_busy = false;
    });
    m_timer.start(15);
  }
  QStringList titles, texts;
  int extra = 0;
  bool done() const { return m_next == m_steps.size(); }
  bool saw(const QString& text) const
  {
    return texts.join('\n').contains(text) || titles.contains(text);
  }

private:
  std::vector<Step> m_steps;
  size_t m_next = 0;
  bool m_busy   = false;
  QDialog* m_seen = nullptr;
  QTimer m_timer;
};

// the button with this text (access keys left out), else the first that contains it
QAbstractButton* buttonNamed(QWidget* w, const QString& text)
{
  const auto buttons = w->findChildren<QAbstractButton*>();
  for (auto* b : buttons) {
    if (b->isVisible() && QString(b->text()).remove('&') == text) {
      return b;
    }
  }
  for (auto* b : buttons) {
    if (b->isVisible() && QString(b->text()).remove('&').contains(text, Qt::CaseInsensitive)) {
      return b;
    }
  }
  return nullptr;
}

Dialogs::Step press(const QString& text)
{
  return [text](QDialog* d) {
    if (auto* b = buttonNamed(d, text)) {
      b->click();
    } else {
      std::printf("FAIL no button \"%s\" in \"%s\"\n", qUtf8Printable(text),
                  qUtf8Printable(d->windowTitle()));
      ++kit::failed;
    }
  };
}

// the data of a selection dialog's choices, in their order
QStringList choiceData(QDialog* d)
{
  QStringList list;
  for (auto* b : d->findChildren<QCommandLinkButton*>()) {
    list << b->property("data").toString();
  }
  return list;
}

// picks the selection dialog's choice whose data ends with `suffix`
Dialogs::Step pick(const QString& suffix)
{
  return [suffix](QDialog* d) {
    for (auto* b : d->findChildren<QCommandLinkButton*>()) {
      if (b->property("data").toString().endsWith(suffix)) {
        b->click();
        return;
      }
    }
    std::printf("FAIL no choice %s among %s\n", qUtf8Printable(suffix),
                qUtf8Printable(choiceData(d).join(", ")));
    ++kit::failed;
  };
}

// backups are named by the second: two in the same second would be the same file
void nextSecond()
{
  const qint64 now = QDateTime::currentSecsSinceEpoch();
  while (QDateTime::currentSecsSinceEpoch() == now) {
    QThread::msleep(20);
  }
}

// uibase's shell file operations (copy, move, delete) go through `op` while it lives;
// ::SHFileOperationW is the real one
class FileOps
{
public:
  using Op = std::function<int(SHFILEOPSTRUCTW*)>;
  explicit FileOps(Op op)
  {
    current() = std::move(op);
    shellseam::setFileOperation(&FileOps::thunk);
  }
  ~FileOps()
  {
    shellseam::setFileOperation(nullptr);
    current() = nullptr;
  }
  // the first path an operation is from, or to
  static QString from(const SHFILEOPSTRUCTW* op) { return QString::fromWCharArray(op->pFrom); }
  static QString to(const SHFILEOPSTRUCTW* op)
  {
    return op->pTo != nullptr ? QString::fromWCharArray(op->pTo) : QString();
  }
  // what a failed copy answers (DE_ACCESSDENIEDSRC)
  static constexpr int Denied = 0x78;

private:
  static Op& current()
  {
    static Op op;
    return op;
  }
  static int WINAPI thunk(SHFILEOPSTRUCTW* op)
  {
    return current() ? current()(op) : ::SHFileOperationW(op);
  }
};

// a file opened without sharing: it can't be read, copied or deleted while held
class Held
{
public:
  explicit Held(const QString& path)
      : m_handle(::CreateFileW(reinterpret_cast<const wchar_t*>(
                                   QDir::toNativeSeparators(path).utf16()),
                               GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr))
  {
    if (m_handle == INVALID_HANDLE_VALUE) {
      std::printf("FAIL can't hold %s\n", qUtf8Printable(path));
      ++kit::failed;
    }
  }
  ~Held()
  {
    if (m_handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_handle);
    }
  }

private:
  HANDLE m_handle;
};

// a profile with its lists, and the window with the mod list's "..." menu of backups
struct Backups
{
  World w;
  MainWindow* win = nullptr;
  QString dir;

  enum Action
  {
    CreateModList,
    RestoreModList,
    DeleteModList,
    CreatePluginOrder,
    RestorePluginOrder,
    DeletePluginOrder
  };

  Backups(const QString& name, bool plugins) : w(name)
  {
    w.plugins.gameFeatures().features.push_back(std::make_shared<FakeGamePlugins>());
    if (plugins) {
      w.core->plugins.names = {"Skyrim.esm"};
    }
    dir = w.instance + "/profiles/Default";
    kit::write(file("modlist.txt"), "+Current\n");
    kit::write(file("plugins.txt"), "*Skyrim.esm\n");
    kit::write(file("loadorder.txt"), "Skyrim.esm\n");
    kit::write(file("lockedorder.txt"), "# locked\n");
    win = &w.open();
  }

  QString file(const QString& name) const { return dir + "/" + name; }
  QByteArray read(const QString& name) const { return kit::read(file(name)); }
  // the backups of a list, oldest first
  QStringList of(const QString& name) const
  {
    return QDir(dir).entryList({name + ".*"}, QDir::Files, QDir::Name);
  }
  // a plugin order saved at `suffix`
  void writeSet(const QString& suffix, const QByteArray& tag)
  {
    kit::write(file("plugins.txt." + suffix), "*" + tag + ".esp\n");
    kit::write(file("loadorder.txt." + suffix), tag + ".esp\n");
    kit::write(file("lockedorder.txt." + suffix), "# locked " + tag + "\n");
  }
  // the current plugin order is the one saved at `suffix`
  bool currentIs(const QByteArray& tag) const
  {
    return read("plugins.txt") == "*" + tag + ".esp\n" && read("loadorder.txt") == tag + ".esp\n" &&
           read("lockedorder.txt") == "# locked " + tag + "\n";
  }
  bool currentIsOriginal() const
  {
    return read("plugins.txt") == "*Skyrim.esm\n" && read("loadorder.txt") == "Skyrim.esm\n" &&
           read("lockedorder.txt") == "# locked\n";
  }
  // the folders a plugin order restore prepares its files in
  QStringList staging() const
  {
    return QDir(dir).entryList({".mo2-load-order-restore-*"}, QDir::Dirs | QDir::Hidden);
  }

  void run(Action a)
  {
    auto* menu = child<ModListGlobalContextMenu>(*win, "modListOptionsMenu");
    if (menu == nullptr || static_cast<size_t>(a) >= menu->m_actions.size()) {
      std::printf("FAIL no backup action %d\n", static_cast<int>(a));
      ++kit::failed;
      return;
    }
    menu->m_actions[a]();
  }
};

const QRegularExpression stamped("^(modlist|plugins|loadorder|lockedorder)\\.txt\\.\\d{4}(_\\d\\d){5}$");

// =============================================================================
// backups made

void backupsMade()
{
  // a game without plugins: the "..." menu has the mod list's three
  {
    World w("backups-no-plugins-menu");
    MainWindow& win = w.open();
    CHECK(child<ModListGlobalContextMenu>(win, "modListOptionsMenu")->m_actions.size() == 3);
  }
  Backups b("backups-made", false);
  CHECK(child<ModListGlobalContextMenu>(*b.win, "modListOptionsMenu")->m_actions.size() == 6);

  // the mod list alone; the plugin order can't be chosen
  {
    Dialogs d({[](QDialog* dlg) {
                 auto* plugins = dlg->findChild<QCheckBox*>("backupPluginOrder");
                 CHECK(plugins != nullptr && !plugins->isEnabled());
                 press("Create backup")(dlg);
               },
               press("OK")});
    b.run(Backups::CreateModList);
    CHECK(d.done() && d.extra == 0);
    CHECK(d.saw("Backup of mod list created"));
    CHECK(d.saw("The mod list backup is ready to restore."));
  }
  QStringList mods = b.of("modlist.txt");
  CHECK(mods.size() == 1 && stamped.match(mods.value(0)).hasMatch());
  CHECK(b.read(mods.value(0)) == "+Current\n");
  CHECK(b.of("plugins.txt").isEmpty());

  // the plugin order alone, with no plugins: said, nothing made
  {
    Dialogs d({press("OK")});
    b.run(Backups::CreatePluginOrder);
    CHECK(d.titles == QStringList({"Plugin order unavailable"}));
    CHECK(d.saw("There is no plugin order to back up."));
  }
  // cancelled: nothing
  {
    Dialogs d({press("Cancel")});
    b.run(Backups::CreateModList);
    CHECK(d.done() && d.extra == 0);
    CHECK(b.of("modlist.txt").size() == 1);
  }

  // with plugins: both parts, all of the plugin order's files with the same time
  b.w.core->plugins.names = {"Skyrim.esm"};
  nextSecond();
  mw::calls.clear();
  {
    Dialogs d({[](QDialog* dlg) {
                 auto* plugins = dlg->findChild<QCheckBox*>("backupPluginOrder");
                 CHECK(plugins != nullptr && plugins->isEnabled());
                 plugins->setChecked(true);
                 press("Create backup")(dlg);
               },
               press("OK")});
    b.run(Backups::CreateModList);
    CHECK(d.saw("Profile backup created"));
    CHECK(d.saw("The selected parts of this profile were saved"));
  }
  CHECK(mw::called("save plugins"));
  mods = b.of("modlist.txt");
  CHECK(mods.size() == 2);
  const QString suffix = mods.value(1).mid(QString("modlist.txt").size());
  for (const char* name : {"plugins.txt", "loadorder.txt", "lockedorder.txt"}) {
    CHECK(b.of(name) == QStringList({name + suffix}));
    CHECK(b.read(name + suffix) == b.read(name));
  }

  // the plugin order alone, from the plugin list's own button
  nextSecond();
  {
    Dialogs d({press("Create backup"), press("OK")});
    child<PluginListView>(*b.win, "espList")->backupCreate();
    CHECK(d.saw("Backup of load order created"));
    CHECK(d.saw("The plugin-order backup is ready to restore."));
  }
  CHECK(b.of("plugins.txt").size() == 2 && b.of("lockedorder.txt").size() == 2);
  CHECK(b.of("modlist.txt").size() == 2);
  // cancelled
  {
    Dialogs d({press("Cancel")});
    b.run(Backups::CreatePluginOrder);
    CHECK(d.done() && d.extra == 0);
  }
  CHECK(b.of("plugins.txt").size() == 2);

  // the plugins gone while the choice was open: the plugin order alone is said to be
  // unavailable; with the mod list, the mod list alone is saved
  nextSecond();
  {
    Dialogs d({[&](QDialog* dlg) {
                 b.w.core->plugins.names.clear();
                 press("Create backup")(dlg);
               },
               press("OK")});
    b.run(Backups::CreatePluginOrder);
    CHECK(d.saw("There is no plugin order to back up."));
  }
  CHECK(b.of("plugins.txt").size() == 2);
  b.w.core->plugins.names = {"Skyrim.esm"};
  {
    Dialogs d({[&](QDialog* dlg) {
                 dlg->findChild<QCheckBox*>("backupPluginOrder")->setChecked(true);
                 b.w.core->plugins.names.clear();
                 press("Create backup")(dlg);
               },
               press("OK")});
    b.run(Backups::CreateModList);
    CHECK(d.saw("Backup of mod list created"));
  }
  CHECK(b.of("modlist.txt").size() == 3 && b.of("plugins.txt").size() == 2);
  b.w.core->plugins.names = {"Skyrim.esm"};

  // a part that can't be copied is said; the plugin order's is then not complete
  nextSecond();
  {
    FileOps ops([](SHFILEOPSTRUCTW* op) {
      return FileOps::from(op).endsWith("loadorder.txt") ? FileOps::Denied
                                                         : ::SHFileOperationW(op);
    });
    Dialogs d({[](QDialog* dlg) {
                 dlg->findChild<QCheckBox*>("backupPluginOrder")->setChecked(true);
                 press("Create backup")(dlg);
               },
               press("OK")});
    b.run(Backups::CreateModList);
    CHECK(d.saw("Backup incomplete"));
    CHECK(d.saw("MO2 could not create these backup parts: plugin order."));
    CHECK(d.saw("An incomplete plugin-order backup cannot be restored."));
  }
  // the files of that plugin order made before the failure go with it
  CHECK(b.of("modlist.txt").size() == 4);
  CHECK(b.of("plugins.txt").size() == 2 && b.of("loadorder.txt").size() == 2);
  nextSecond();
  {
    FileOps ops([](SHFILEOPSTRUCTW* op) {
      return FileOps::from(op).endsWith("modlist.txt") ? FileOps::Denied
                                                       : ::SHFileOperationW(op);
    });
    Dialogs d({[](QDialog* dlg) {
                 dlg->findChild<QCheckBox*>("backupPluginOrder")->setChecked(true);
                 press("Create backup")(dlg);
               },
               press("OK")});
    b.run(Backups::CreateModList);
    CHECK(d.saw("MO2 could not create these backup parts: mod list."));
    CHECK(d.saw("Any parts that succeeded are still available to restore."));
    CHECK(!d.saw("An incomplete plugin-order backup cannot be restored."));
  }
  CHECK(b.of("modlist.txt").size() == 4 && b.of("loadorder.txt").size() == 3);

  // ten are kept: the oldest go, a backup without a time stays
  for (int i = 0; i < 9; ++i) {
    kit::write(b.file(QString("modlist.txt.2001_01_01_00_00_%1").arg(i, 2, 10, QChar('0'))),
               "old");
  }
  kit::write(b.file("modlist.txt.handmade"), "mine");
  nextSecond();
  {
    Dialogs d({press("Create backup"), press("OK")});
    b.run(Backups::CreateModList);
  }
  // 4 made above, 9 old ones and the new one: the 4 oldest go
  mods = b.of("modlist.txt");
  CHECK(mods.size() == 11);
  CHECK(!mods.contains("modlist.txt.2001_01_01_00_00_00"));
  CHECK(!mods.contains("modlist.txt.2001_01_01_00_00_03"));
  CHECK(mods.contains("modlist.txt.2001_01_01_00_00_04"));
  CHECK(mods.contains("modlist.txt.handmade"));
  CHECK(b.read("modlist.txt") == "+Current\n");
}

// the plugin order's older backups are trimmed as sets: a set is never left without one of
// its files, so each kept one can still be restored
void pluginOrderTrimmed()
{
  Backups b("backups-trimmed", true);
  const auto stamp = [](int i) {
    return QString("2001_01_01_00_00_%1").arg(i, 2, 10, QChar('0'));
  };
  // ten complete sets, and an older plugin list alone
  for (int i = 0; i < 10; ++i) {
    b.writeSet(stamp(i), "Old" + QByteArray::number(i));
  }
  kit::write(b.file("plugins.txt.2000_01_01_00_00_00"), "*Alone.esp\n");
  const auto complete = [&](int i) {
    for (const char* name : {"plugins.txt", "loadorder.txt", "lockedorder.txt"}) {
      if (!QFileInfo::exists(b.file(QString(name) + "." + stamp(i)))) {
        return false;
      }
    }
    return true;
  };
  // a backup whose load order can't be copied: none of the older ones is touched
  {
    FileOps ops([](SHFILEOPSTRUCTW* op) {
      return FileOps::from(op).endsWith("loadorder.txt") ? FileOps::Denied
                                                         : ::SHFileOperationW(op);
    });
    Dialogs d({press("Create backup"), press("OK")});
    b.run(Backups::CreatePluginOrder);
    CHECK(d.saw("Backup incomplete"));
  }
  for (int i = 0; i < 10; ++i) {
    CHECK(complete(i));
  }
  // the plugin list it saved goes too: it can't be restored alone, and kept it would count
  // as one of the ten and push a complete set out; a complete one trims the oldest sets whole
  CHECK(b.of("plugins.txt").size() == 11);
  nextSecond();
  {
    Dialogs d({press("Create backup"), press("OK")});
    b.run(Backups::CreatePluginOrder);
    CHECK(d.saw("The plugin-order backup is ready to restore."));
  }
  CHECK(b.of("plugins.txt").size() == 10);
  CHECK(b.of("loadorder.txt").size() == b.of("lockedorder.txt").size());
  for (const QString& f : b.of("plugins.txt")) {
    const QString suffix = f.mid(QString("plugins.txt").size());
    CHECK(QFileInfo::exists(b.file("loadorder.txt" + suffix)));
    CHECK(QFileInfo::exists(b.file("lockedorder.txt" + suffix)));
  }
  // every set left whole or gone whole
  for (int i = 0; i < 10; ++i) {
    const bool any = QFileInfo::exists(b.file("plugins.txt." + stamp(i))) ||
                     QFileInfo::exists(b.file("loadorder.txt." + stamp(i))) ||
                     QFileInfo::exists(b.file("lockedorder.txt." + stamp(i)));
    CHECK(!any || complete(i));
  }
  CHECK(!QFileInfo::exists(b.file("plugins.txt.2000_01_01_00_00_00")));
  // the old ones can't be deleted: said in the log, the new one is made
  nextSecond();
  {
    FileOps ops([](SHFILEOPSTRUCTW* op) {
      return op->wFunc == FO_DELETE ? FileOps::Denied : ::SHFileOperationW(op);
    });
    kit::logLines().clear();
    Dialogs d({press("Create backup"), press("OK")});
    b.run(Backups::CreatePluginOrder);
    CHECK(d.saw("The plugin-order backup is ready to restore."));
    CHECK(kit::logHas("failed to remove old backups"));
  }
  CHECK(b.of("plugins.txt").size() == 11);
}

// =============================================================================
// the mod list restored

void modListRestored()
{
  Backups b("backups-modlist", false);
  // none yet
  {
    Dialogs d({press("OK")});
    b.run(Backups::RestoreModList);
    CHECK(d.titles == QStringList({"No backups"}));
    CHECK(d.saw("There are no backups to restore."));
    CHECK(d.saw("This profile has no saved mod list backups."));
  }
  kit::write(b.file("modlist.txt.2020_05_01_10_00_00"), "+Older\n");
  kit::write(b.file("modlist.txt.2021_05_01_10_00_00"), "+Newer\n");
  kit::write(b.file("modlist.txt.handmade"), "+Handmade\n");

  // the newest first, one without a time by its name; closed: nothing
  {
    QStringList offered;
    Dialogs d({[&](QDialog* dlg) {
      CHECK(dlg->windowTitle() == "Restore mod list backup");
      auto* title = dlg->findChild<QLabel*>("titleLabel");
      CHECK(title != nullptr && title->text() == "Restore mod list backup");
      offered = choiceData(dlg);
      press("Cancel")(dlg);
    }});
    mw::calls.clear();
    b.run(Backups::RestoreModList);
    CHECK(offered ==
          QStringList({"handmade", "2021_05_01_10_00_00", "2020_05_01_10_00_00"}));
    CHECK(d.saw("Choose a saved mod list for this profile."));
    CHECK(d.saw("Restore this saved mod list."));
    CHECK(d.saw("handmade"));
    CHECK(d.saw("Backup from "));
  }
  CHECK(b.read("modlist.txt") == "+Current\n");
  CHECK(!mw::called("refresh 0"));

  // chosen, not confirmed: nothing
  {
    Dialogs d({pick("2020_05_01_10_00_00"), press("Cancel")});
    b.run(Backups::RestoreModList);
    CHECK(d.saw("Restore this mod list?"));
    CHECK(d.saw("modlist.txt.2020_05_01_10_00_00"));
  }
  CHECK(b.read("modlist.txt") == "+Current\n");
  CHECK(b.of("modlist.txt").size() == 3);

  // confirmed: the current one is kept first (the older ones too), the backup is put in
  // place and the mods are read again without saving over it
  nextSecond();
  {
    Dialogs d({pick("2020_05_01_10_00_00"), press("Restore backup")});
    b.run(Backups::RestoreModList);
    CHECK(d.done() && d.extra == 0);
  }
  CHECK(b.read("modlist.txt") == "+Older\n");
  QStringList list = b.of("modlist.txt");
  CHECK(list.size() == 4);
  CHECK(list.contains("modlist.txt.2020_05_01_10_00_00"));
  QString kept;
  for (const QString& f : list) {
    if (f.startsWith("modlist.txt.20") && !f.contains("2020_05") && !f.contains("2021_05")) {
      kept = f;
    }
  }
  CHECK(!kept.isEmpty() && b.read(kept) == "+Current\n");
  CHECK(mw::called("refresh 0"));

  // the backup gone while the list was open
  {
    Dialogs d({[&](QDialog* dlg) {
                 QFile::remove(b.file("modlist.txt.handmade"));
                 pick("handmade")(dlg);
               },
               press("OK")});
    b.run(Backups::RestoreModList);
    CHECK(d.saw("The selected backup is no longer available."));
  }
  CHECK(b.read("modlist.txt") == "+Older\n");

  // the current one can't be kept: nothing is restored
  nextSecond();
  mw::calls.clear();
  {
    FileOps ops([](SHFILEOPSTRUCTW*) { return FileOps::Denied; });
    Dialogs d({pick("2021_05_01_10_00_00"), press("Restore backup"), press("OK")});
    b.run(Backups::RestoreModList);
    CHECK(d.saw("The current mod list could not be backed up."));
    CHECK(d.saw("No files were restored."));
  }
  CHECK(b.read("modlist.txt") == "+Older\n");
  CHECK(!mw::called("refresh 0"));

  // the copy back fails: said, the current one stays, the mods are read again
  nextSecond();
  {
    int n = 0;
    FileOps ops([&](SHFILEOPSTRUCTW* op) { return ++n == 2 ? FileOps::Denied : ::SHFileOperationW(op); });
    Dialogs d({pick("2021_05_01_10_00_00"), press("Restore backup"), press("OK")});
    b.run(Backups::RestoreModList);
    CHECK(d.saw("The backup could not be restored."));
    CHECK(d.saw("Error code: "));
  }
  CHECK(b.read("modlist.txt") == "+Older\n");
  CHECK(mw::called("refresh 0"));

  // no current mod list: nothing to keep, the backup is put in place
  QFile::remove(b.file("modlist.txt"));
  const int before = b.of("modlist.txt").size();
  {
    Dialogs d({pick("2021_05_01_10_00_00"), press("Restore backup")});
    b.run(Backups::RestoreModList);
  }
  CHECK(b.read("modlist.txt") == "+Newer\n");
  CHECK(b.of("modlist.txt").size() == before);
}

// =============================================================================
// the plugin order restored

void pluginOrderRestored()
{
  Backups b("backups-plugins", true);
  // none
  {
    Dialogs d({press("OK")});
    child<PluginListView>(*b.win, "espList")->backupRestore();
    CHECK(d.saw("There are no backups to restore."));
    CHECK(d.saw("This profile has no saved plugin order backups."));
  }
  // one without its load order: not offered, and said
  kit::write(b.file("plugins.txt.2020_01_01_00_00_00"), "*Half.esp\n");
  {
    Dialogs d({press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("No complete plugin-order backup is available."));
    CHECK(d.saw("The saved plugin list, load order, and locked order must all be present."));
  }

  const QString T = "2021_01_01_00_00_00";
  b.writeSet(T, "A");
  b.writeSet("handmade", "H");
  // only the complete ones are offered
  {
    QStringList offered;
    Dialogs d({[&](QDialog* dlg) {
      CHECK(dlg->windowTitle() == "Restore load order backup");
      offered = choiceData(dlg);
      press("Cancel")(dlg);
    }});
    b.run(Backups::RestorePluginOrder);
    CHECK(offered == QStringList({"handmade", T}));
    CHECK(d.saw("Choose a saved plugin load order for this profile."));
  }
  // not confirmed
  {
    Dialogs d({pick(T), press("Cancel")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("Restore this plugin order?"));
    CHECK(d.saw("plugins.txt." + T));
  }
  CHECK(b.currentIsOriginal());

  // gone while the list was open: nothing restored
  {
    Dialogs d({[&](QDialog* dlg) {
                 QFile::rename(b.file("loadorder.txt." + T), b.file("aside"));
                 pick(T)(dlg);
               },
               press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("The plugin-order backup is incomplete or unavailable."));
    CHECK(d.saw("The selected backup is no longer available. No files were restored."));
    QFile::rename(b.file("aside"), b.file("loadorder.txt." + T));
  }
  CHECK(b.currentIsOriginal());

  // the current one can't be kept
  nextSecond();
  {
    FileOps ops([](SHFILEOPSTRUCTW*) { return FileOps::Denied; });
    Dialogs d({pick(T), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("The current plugin order could not be backed up."));
  }
  CHECK(b.currentIsOriginal());

  // no room for the files it prepares: nothing restored
  nextSecond();
  {
    const QString native = QDir::toNativeSeparators(b.dir);
    QProcess::execute("icacls", {native, "/deny", "*S-1-1-0:(AD)"});
    Dialogs d({pick(T), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    QProcess::execute("icacls", {native, "/remove:d", "*S-1-1-0"});
    CHECK(d.saw("MO2 could not prepare the restore."));
    CHECK(d.saw("Temporary recovery files could not be prepared. No files were restored."));
  }
  CHECK(b.currentIsOriginal());

  // the backup can't be read
  nextSecond();
  {
    Held held(b.file("loadorder.txt." + T));
    Dialogs d({pick(T), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("MO2 could not prepare the selected backup. No files were restored."));
  }
  CHECK(b.currentIsOriginal());
  CHECK(b.staging().isEmpty());

  // the current locked order can't be read once kept
  nextSecond();
  {
    std::unique_ptr<Held> held;
    FileOps ops([&](SHFILEOPSTRUCTW* op) {
      const int r = ::SHFileOperationW(op);
      if (FileOps::from(op).endsWith("lockedorder.txt")) {
        held = std::make_unique<Held>(b.file("lockedorder.txt"));
      }
      return r;
    });
    Dialogs d({pick(T), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("MO2 could not preserve the current plugin order before restoring."));
  }
  CHECK(b.currentIsOriginal());

  // a folder where the locked order should be
  nextSecond();
  QFile::remove(b.file("lockedorder.txt"));
  QDir().mkpath(b.file("lockedorder.txt"));
  {
    Dialogs d({pick(T), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("A destination for the plugin order is not a file."));
  }
  CHECK(QFileInfo(b.file("lockedorder.txt")).isDir());
  QDir(b.file("lockedorder.txt")).removeRecursively();
  for (const QString& f : QDir(b.dir).entryList({"lockedorder.txt.*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
    QDir(b.file(f)).removeRecursively();
  }
  kit::write(b.file("lockedorder.txt"), "# locked\n");
  CHECK(b.currentIsOriginal());

  // restored: the current files kept first, the backup's put in place, the list read again
  nextSecond();
  const int kept = b.of("plugins.txt").size();
  mw::calls.clear();
  {
    Dialogs d({pick(T), press("Restore backup")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.done() && d.extra == 0);
  }
  CHECK(b.currentIs("A"));
  CHECK(mw::called("save plugins"));
  CHECK(mw::called("refresh esp 1"));
  // a refresh under way ends first (MO 2448): the list saved meanwhile waited for it,
  // and was written over the restored files once it ended
  CHECK(mw::called("wait refresh") &&
        mw::calls.indexOf("wait refresh") < mw::calls.indexOf("save plugins"));
  CHECK(b.staging().isEmpty());
  {
    const QStringList now = b.of("plugins.txt");
    CHECK(now.size() == kept + 1);
    QString suffix;
    for (const QString& f : now) {
      if (f.startsWith("plugins.txt.20") && f != "plugins.txt." + T && f != "plugins.txt.2020_01_01_00_00_00") {
        suffix = f.mid(QString("plugins.txt").size());
      }
    }
    CHECK(!suffix.isEmpty());
    CHECK(b.read("plugins.txt" + suffix) == "*Skyrim.esm\n");
    CHECK(b.read("loadorder.txt" + suffix) == "Skyrim.esm\n");
    CHECK(b.read("lockedorder.txt" + suffix) == "# locked\n");
  }

  // the copy of the second file fails: the files restored so far are put back
  b.writeSet("current", "C");
  for (const char* name : {"plugins.txt", "loadorder.txt", "lockedorder.txt"}) {
    QFile::remove(b.file(name));
    QFile::copy(b.file(QString(name) + ".current"), b.file(name));
  }
  nextSecond();
  mw::calls.clear();
  {
    FileOps ops([](SHFILEOPSTRUCTW* op) {
      return FileOps::from(op).endsWith("backup-1") ? FileOps::Denied : ::SHFileOperationW(op);
    });
    Dialogs d({pick("handmade"), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("The plugin-order backup could not be restored."));
    CHECK(d.saw("Failed to restore the plugin order backup. Errorcode: "));
    CHECK(d.saw("MO2 restored the original files that were in place before this operation."));
  }
  CHECK(b.currentIs("C"));
  CHECK(mw::called("refresh esp 1"));
  CHECK(b.staging().isEmpty());

  // and putting one back fails too: said, with the folder of the copies kept
  nextSecond();
  {
    FileOps ops([](SHFILEOPSTRUCTW* op) {
      const QString from = FileOps::from(op);
      return from.endsWith("backup-1") || from.endsWith("original-0") ? FileOps::Denied
                                                                      : ::SHFileOperationW(op);
    });
    Dialogs d({pick("handmade"), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("MO2 could not fully recover these files: "));
    CHECK(d.saw("Recovery snapshots were kept at: "));
  }
  {
    const QStringList kept = b.staging();
    CHECK(kept.size() == 1);
    // the current plugin list is in the copies; the load order was put back
    CHECK(kit::read(b.file(kept.value(0) + "/original-0")) == "*C.esp\n");
    CHECK(b.read("plugins.txt") == "*H.esp\n");
    CHECK(b.read("loadorder.txt") == "C.esp\n");
    QDir(b.file(kept.value(0))).removeRecursively();
  }
  QFile::remove(b.file("plugins.txt"));
  QFile::copy(b.file("plugins.txt.current"), b.file("plugins.txt"));

  // no locked order yet: the one the failed copy left is removed again
  QFile::remove(b.file("lockedorder.txt"));
  nextSecond();
  {
    FileOps ops([&](SHFILEOPSTRUCTW* op) {
      if (FileOps::from(op).endsWith("backup-2")) {
        kit::write(b.file("lockedorder.txt"), "half");
        return FileOps::Denied;
      }
      return ::SHFileOperationW(op);
    });
    Dialogs d({pick("handmade"), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("MO2 restored the original files"));
  }
  CHECK(!QFileInfo::exists(b.file("lockedorder.txt")));
  CHECK(b.read("plugins.txt") == "*C.esp\n" && b.read("loadorder.txt") == "C.esp\n");
  // ... and when it can't be removed, it is said
  nextSecond();
  {
    std::unique_ptr<Held> held;
    FileOps ops([&](SHFILEOPSTRUCTW* op) {
      if (FileOps::from(op).endsWith("backup-2")) {
        kit::write(b.file("lockedorder.txt"), "half");
        held = std::make_unique<Held>(b.file("lockedorder.txt"));
        return FileOps::Denied;
      }
      return ::SHFileOperationW(op);
    });
    Dialogs d({pick("handmade"), press("Restore backup"), press("OK")});
    b.run(Backups::RestorePluginOrder);
    CHECK(d.saw("MO2 could not fully recover these files: "));
    CHECK(d.saw("lockedorder.txt"));
  }
  for (const QString& f : b.staging()) {
    QDir(b.file(f)).removeRecursively();
  }
  QFile::remove(b.file("lockedorder.txt"));
  // without a locked order, restored
  nextSecond();
  {
    Dialogs d({pick("handmade"), press("Restore backup")});
    b.run(Backups::RestorePluginOrder);
  }
  CHECK(b.currentIs("H"));
}

// =============================================================================
// backups deleted (to the stand-in Recycle Bin)

void backupsDeleted()
{
  Backups b("backups-deleted", true);
  // none of either
  {
    Dialogs d({press("OK")});
    b.run(Backups::DeleteModList);
    CHECK(d.saw("There are no mod list backups to delete."));
  }
  {
    Dialogs d({press("OK")});
    b.run(Backups::DeletePluginOrder);
    CHECK(d.saw("There are no plugin-order backups to delete."));
    CHECK(d.saw("This profile has no saved plugin-order backups."));
  }

  kit::write(b.file("modlist.txt.2020_05_01_10_00_00"), "+Older\n");
  kit::write(b.file("modlist.txt.handmade"), "+Handmade\n");
  // the mod list's: offered newest first; closed, or not confirmed: nothing
  {
    QStringList offered;
    Dialogs d({[&](QDialog* dlg) {
      CHECK(dlg->windowTitle() == "Delete mod list backup");
      CHECK(dlg->findChild<QLabel*>("titleLabel")->text() == "Delete mod list backup");
      offered = choiceData(dlg);
      press("Cancel")(dlg);
    }});
    b.run(Backups::DeleteModList);
    CHECK(offered == QStringList({b.file("modlist.txt.handmade"),
                                  b.file("modlist.txt.2020_05_01_10_00_00")}));
    CHECK(d.saw("Send this saved mod list backup to the Recycle Bin."));
  }
  {
    Dialogs d({pick("handmade"), press("Cancel")});
    b.run(Backups::DeleteModList);
    CHECK(d.saw("Delete this backup?"));
    CHECK(d.saw("modlist.txt.handmade"));
  }
  CHECK(b.of("modlist.txt").size() == 2);
  // confirmed: that one goes to the Recycle Bin, nothing else
  mw::calls.clear();
  {
    Dialogs d({pick("2020_05_01_10_00_00"), press("Delete backup"), press("OK")});
    b.run(Backups::DeleteModList);
    CHECK(d.saw("The mod list backup went to the Recycle Bin."));
  }
  CHECK(mw::calls.filter("recycle ") ==
        QStringList({"recycle modlist.txt.2020_05_01_10_00_00 1"}));
  CHECK(b.of("modlist.txt") == QStringList({"modlist.txt.handmade"}));
  CHECK(b.read("modlist.txt") == "+Current\n");
  // the Recycle Bin refuses it
  mw::recycleRefused = {"modlist.txt.handmade"};
  {
    Dialogs d({pick("handmade"), press("Delete backup"), press("OK")});
    b.run(Backups::DeleteModList);
    CHECK(d.saw("Could not delete the selected mod list backup."));
  }
  CHECK(b.of("modlist.txt").size() == 1);
  mw::recycleRefused.clear();

  // the plugin order's: its three files go together
  b.writeSet("2021_01_01_00_00_00", "A");
  b.writeSet("handmade", "H");
  {
    QStringList offered;
    Dialogs d({[&](QDialog* dlg) {
      CHECK(dlg->windowTitle() == "Delete plugin order backup");
      offered = choiceData(dlg);
      press("Cancel")(dlg);
    }});
    b.run(Backups::DeletePluginOrder);
    CHECK(offered == QStringList({b.file("plugins.txt.handmade"),
                                  b.file("plugins.txt.2021_01_01_00_00_00")}));
    CHECK(d.saw("Send this saved plugin load order to the Recycle Bin."));
  }
  {
    Dialogs d({pick("2021_01_01_00_00_00"), press("Cancel")});
    b.run(Backups::DeletePluginOrder);
    CHECK(d.saw("Send this saved plugin-order backup to the Recycle Bin?"));
  }
  CHECK(b.of("loadorder.txt").size() == 2);
  mw::calls.clear();
  {
    Dialogs d({pick("2021_01_01_00_00_00"), press("Delete backup"), press("OK")});
    b.run(Backups::DeletePluginOrder);
    CHECK(d.saw("The plugin-order backup went to the Recycle Bin."));
  }
  CHECK(mw::count("recycle ") == 3);
  for (const char* name : {"plugins.txt", "loadorder.txt", "lockedorder.txt"}) {
    CHECK(b.of(name) == QStringList({QString(name) + ".handmade"}));
  }
  CHECK(b.currentIsOriginal());
  // one of them refused: said, by name
  mw::recycleRefused = {"loadorder.txt.handmade"};
  {
    Dialogs d({pick("handmade"), press("Delete backup"), press("OK")});
    b.run(Backups::DeletePluginOrder);
    CHECK(d.saw("Some files could not be deleted."));
    CHECK(d.saw("The plugin-order backup is incomplete. These files remain:\nloadorder.txt.handmade"));
  }
  mw::recycleRefused.clear();
  CHECK(b.of("plugins.txt").isEmpty() && b.of("loadorder.txt").size() == 1);
  // gone meanwhile: nothing to send, nothing said
  kit::write(b.file("plugins.txt.gone"), "x");
  {
    Dialogs d({pick("gone"),
               [&](QDialog* dlg) {
                 QFile::remove(b.file("plugins.txt.gone"));
                 press("Delete backup")(dlg);
               }});
    mw::calls.clear();
    b.run(Backups::DeletePluginOrder);
    CHECK(d.done() && d.extra == 0);
    CHECK(mw::count("recycle ") == 0);
  }
  CHECK(b.currentIsOriginal());
}

// =============================================================================
// the first start's questions

void firstStartQuestions()
{
  const QString categories = qApp->property("dataPath").toString() + "/categories.dat";
  auto& factory            = CategoryFactory::instance();
  // a new instance: how the categories begin
  for (const QString& choice :
       {"Import Nexus categories", "Use old category defaults", "Do nothing", "Close"}) {
    World w("first-start-" + QString(choice).replace(' ', '-'));
    NexusInterface::instance().access.isValidated = true;
    w.settings->setFirstStart(true);
    MainWindow& win = w.open();
    // a question already open: asked once it is answered
    QSignalSpy saved(&factory, &CategoryFactory::categoriesSaved);
    QDialog other;
    other.setModal(true);
    other.show();
    QStringList offered;
    Dialogs d({[](QDialog* dlg) { dlg->accept(); },
               [&](QDialog* dlg) {
                 for (auto* b : dlg->findChildren<QAbstractButton*>()) {
                   offered << QString(b->text()).remove('&');
                 }
                 press(choice)(dlg);
               }});
    mw::calls.clear();
    win.show();
    waitFor([&] { return !w.settings->firstStart(); }, 4000);
    CHECK(!w.settings->firstStart());
    CHECK(d.titles.value(1) == "Category setup");
    CHECK(offered.contains("Import Nexus categories"));
    CHECK(mw::called("nexus game info SkyrimSE") == (choice == "Import Nexus categories"));
    if (choice == "Do nothing") {
      // only "None"
      CHECK(factory.numCategories() == 1);
    } else if (choice == "Use old category defaults") {
      CHECK(factory.numCategories() > 1);
    }
    if (choice == "Import Nexus categories") {
      // The stub has queued the request but has not supplied a reply.
      CHECK(saved.count() == 0);
    } else {
      CHECK(QFileInfo::exists(categories));
    }
  }
  // not connected to Nexus: no import offered
  {
    World w("first-start-offline");
    NexusInterface::instance().access.isValidated = false;
    w.settings->setFirstStart(true);
    MainWindow& win = w.open();
    QStringList offered;
    Dialogs d({[&](QDialog* dlg) {
      for (auto* b : dlg->findChildren<QAbstractButton*>()) {
        offered << QString(b->text()).remove('&');
      }
      press("Close")(dlg);
    }});
    win.show();
    waitFor([&] { return d.done(); }, 3000);
    CHECK(d.done());
    CHECK(!offered.contains("Import Nexus categories"));
    CHECK(offered.contains("Use old category defaults"));
  }

  // an instance from before 2.5: the category mappings
  for (const QString& choice : {"Import Nexus categories", "Open categories dialog",
                                "Disable Nexus mappings", "Close"}) {
    World w("mappings-" + QString(choice).replace(' ', '-'));
    NexusInterface::instance().access.isValidated = true;
    GlobalSettings::setHideCategoryReminder(false);
    w.settings->nexus().setCategoryMappings(true);
    MainWindow& win = w.open();
    QSignalSpy editor(child<QPushButton>(win, "filtersEdit"), &QPushButton::clicked);
    const bool dontShow = choice != "Close";
    Dialogs d({[&](QDialog* dlg) {
      dlg->findChild<QCheckBox*>()->setChecked(dontShow);
      press(choice)(dlg);
    }});
    mw::calls.clear();
    win.show();
    waitFor([&] { return d.done(); }, 3000);
    QTest::qWait(20);
    CHECK(d.titles.value(0) == "Set up category mappings");
    CHECK(mw::called("nexus game info SkyrimSE") == (choice == "Import Nexus categories"));
    CHECK((editor.count() == 1) == (choice == "Open categories dialog"));
    CHECK(w.settings->nexus().categoryMappings() == (choice != "Disable Nexus mappings"));
    CHECK(GlobalSettings::hideCategoryReminder() == dontShow);
  }
  // not connected: no import; from 2.5 on: not asked
  {
    World w("mappings-offline");
    NexusInterface::instance().access.isValidated = false;
    GlobalSettings::setHideCategoryReminder(false);
    MainWindow& win = w.open();
    QStringList offered;
    Dialogs d({[&](QDialog* dlg) {
      for (auto* b : dlg->findChildren<QAbstractButton*>()) {
        offered << QString(b->text()).remove('&');
      }
      press("Close")(dlg);
    }});
    win.show();
    waitFor([&] { return d.done(); }, 3000);
    CHECK(!offered.contains("Import Nexus categories") && offered.contains("Open categories dialog"));
  }
  {
    World w("mappings-current");
    GlobalSettings::setHideCategoryReminder(false);
    {
      QSettings ini(w.settings->filename(), QSettings::IniFormat);
      ini.setValue("version", "2.5.0");
    }
    // the version is read when the window is made
    MainWindow& win = w.open();
    Dialogs d;
    win.show();
    QTest::qWait(300);
    CHECK(d.titles.isEmpty());
    if (!d.titles.isEmpty()) {
      std::printf("  asked: %s\n", qUtf8Printable(d.texts.join(" | ")));
    }
  }
  GlobalSettings::setHideCategoryReminder(true);
  NexusInterface::instance().access.isValidated = false;
  QFile::remove(categories);
  factory.loadCategories();
}

// =============================================================================
// what an earlier run left half done: Replace's previous versions, merges

void leftoversOffered()
{
  // previous versions: restored, one failing; older copies are named
  {
    World w("replaced-restore");
    const QString aside = w.instance + "/mods/.mo2-replaced/Cool Mod";
    w.core->installer.replaced       = {aside};
    w.core->installer.replacedOlder  = {w.instance + "/mods/.mo2-replaced/Cool Mod.1"};
    w.core->installer.leftoverResult = false;
    MainWindow& win                  = w.open();
    // a question open first: asked after it
    QDialog other;
    other.setModal(true);
    other.show();
    Dialogs d({[](QDialog* dlg) { dlg->accept(); }, press("Restore"), press("OK")});
    mw::calls.clear();
    win.show();
    waitFor([&] { return d.done(); }, 4000);
    CHECK(d.titles.value(1) == "Finish replacing mods");
    CHECK(d.saw("Cool Mod"));
    CHECK(d.saw("Older copies of these mods stay where they are"));
    CHECK(d.saw(QDir::toNativeSeparators(w.instance + "/mods/.mo2-replaced/Cool Mod.1")));
    CHECK(mw::called("restore leftover " + aside));
    CHECK(d.saw("These stay where they are, and Mod Organizer asks again at the next start"));
    CHECK(mw::called("refresh 1"));
  }
  // discarded; later: nothing
  for (const QString& choice : {"Discard", "Later"}) {
    World w("replaced-" + choice);
    const QString aside = w.instance + "/mods/.mo2-replaced/Cool Mod";
    w.core->installer.replaced = {aside};
    MainWindow& win            = w.open();
    Dialogs d({press(choice)});
    mw::calls.clear();
    win.show();
    waitFor([&] { return d.done(); }, 3000);
    QTest::qWait(30);
    CHECK(d.done() && d.extra == 0);
    CHECK(!d.saw("Older copies"));
    CHECK(mw::called("discard leftover " + aside) == (choice == "Discard"));
    CHECK(mw::called("refresh 1") == (choice == "Discard"));
  }

  // merges: finished, one failing; undone; later
  {
    World w("merge-finish");
    w.core->installer.merges         = {{w.instance + "/mods/.mo2-merging/1", "Cool Mod"}};
    w.core->installer.leftoverResult = false;
    MainWindow& win                  = w.open();
    QDialog other;
    other.setModal(true);
    other.show();
    Dialogs d({[](QDialog* dlg) { dlg->accept(); }, press("Finish"), press("OK")});
    mw::calls.clear();
    win.show();
    waitFor([&] { return d.done(); }, 4000);
    CHECK(d.titles.value(1) == "Finish merging mods");
    CHECK(d.saw("Cool Mod"));
    CHECK(mw::called("finish merge Cool Mod"));
    CHECK(d.saw("These could not be completed"));
    CHECK(d.saw("Cool Mod: " + QDir::toNativeSeparators(w.instance + "/mods/.mo2-merging/1")));
    CHECK(mw::called("refresh 1"));
  }
  for (const QString& choice : {"Undo", "Later"}) {
    World w("merge-" + choice);
    w.core->installer.merges = {{w.instance + "/mods/.mo2-merging/1", "Cool Mod"}};
    MainWindow& win          = w.open();
    Dialogs d({press(choice)});
    mw::calls.clear();
    win.show();
    waitFor([&] { return d.done(); }, 3000);
    QTest::qWait(30);
    CHECK(d.done() && d.extra == 0);
    CHECK(mw::called("undo merge Cool Mod") == (choice == "Undo"));
    CHECK(mw::called("refresh 1") == (choice == "Undo"));
  }
  // both: the merges asked after the previous versions
  {
    World w("leftovers-both");
    w.core->installer.replaced = {w.instance + "/mods/.mo2-replaced/A"};
    w.core->installer.merges   = {{w.instance + "/mods/.mo2-merging/1", "B"}};
    MainWindow& win            = w.open();
    Dialogs d({press("Later"), press("Later")});
    win.show();
    waitFor([&] { return d.done(); }, 4000);
    CHECK(d.titles == QStringList({"Finish replacing mods", "Finish merging mods"}));
  }
}

// =============================================================================
// starting the game through its script extender

class Extender : public MOBase::ScriptExtender
{
public:
  QString loader = "SKSE.exe";
  bool installed = false;
  QString BinaryName() const override { return "skse64"; }
  QString PluginPath() const override { return "skse/plugins"; }
  QString loaderName() const override { return loader; }
  QString loaderPath() const override { return loader; }
  QString savegameExtension() const override { return "skse"; }
  bool isInstalled() const override { return installed; }
  QString getExtenderVersion() const override { return "2.2.6"; }
  WORD getArch() const override { return 0; }
};

void scriptExtenderOffer()
{
  const QString key = "Settings/script_extender_launch_offered";
  {
    World w("extender");
    auto extender = std::make_shared<Extender>();
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "Game");
    addProgram(w, "Hidden Loader", Executable::Hide);
    addProgram(w, "SKSE");
    MainWindow& win = w.open();
    auto* programs  = child<QComboBox>(win, "executablesListBox");
    const auto offered = [&] {
      return QSettings(w.settings->filename(), QSettings::IniFormat).value(key, false).toBool();
    };
    {
      // not installed: nothing
      Dialogs d;
      win.show();
      QTest::qWait(60);
      CHECK(d.titles.isEmpty() && !offered());
      // installed, its loader a hidden program: nothing
      extender->installed = true;
      extender->loader    = "Hidden Loader.exe";
      emit w.core->directoryStructureReady();
      QTest::qWait(60);
      CHECK(d.titles.isEmpty() && !offered());
    }
    // its loader listed: asked once a question open is answered; asked again meanwhile,
    // still once
    extender->loader = "SKSE.exe";
    QDialog other;
    other.setModal(true);
    other.show();
    emit w.core->directoryStructureReady();
    QTest::qWait(60);
    emit w.core->directoryStructureReady();
    QTest::qWait(60);
    CHECK(other.isVisible() && !offered());
    other.accept();
    Dialogs ask({press("Not now")});
    waitFor([&] { return ask.done(); }, 3000);
    CHECK(ask.titles == QStringList({"Start the game with skse64?"}));
    CHECK(ask.saw("the Run button can start \"SKSE\" instead of \"Game\""));
    CHECK(programs->currentText() == "Game");
    CHECK(offered());
    // once is enough
    emit w.core->directoryStructureReady();
    QTest::qWait(1200);
    CHECK(ask.titles.size() == 1);
  }
  // offered before: not again
  {
    World w("extender-offered");
    auto extender       = std::make_shared<Extender>();
    extender->installed = true;
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "Game");
    addProgram(w, "SKSE");
    QSettings(w.settings->filename(), QSettings::IniFormat).setValue(key, true);
    MainWindow& win = w.open();
    Dialogs d;
    win.show();
    QTest::qWait(80);
    emit w.core->directoryStructureReady();
    QTest::qWait(80);
    CHECK(d.titles.isEmpty());
  }
  // in no game folder, but in a mod's Root folder
  {
    World w("extender-root");
    auto extender    = std::make_shared<Extender>();
    extender->loader = "skse64_loader.exe";
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "Game");
    const QString loader = w.instance + "/mods/SKSE64/Root/skse64_loader.exe";
    QDir().mkpath(QFileInfo(loader).absolutePath());
    QFile file(loader);
    CHECK(file.open(QIODevice::WriteOnly));
    file.close();
    ModInfo::updateFromDisc(w.instance + "/mods", *w.core, false, 1);
    kit::write(w.instance + "/profiles/Default/modlist.txt", "-SKSE64\r\n");
    w.profile->refreshModStatus();
    w.core->executables.setExecutable(
        Executable().title("SKSE").binaryInfo(QFileInfo(loader)));
    MainWindow& win = w.open();
    {
      // still listed, but its mod is off
      Dialogs none;
      win.show();
      emit w.core->directoryStructureReady();
      QTest::qWait(80);
      CHECK(none.titles.isEmpty());
    }
    w.profile->setModEnabled(ModInfo::getIndex("SKSE64"), true);
    Dialogs d({press("Use skse64")});
    emit w.core->directoryStructureReady();
    waitFor([&] { return d.done(); }, 3000);
    CHECK(child<QComboBox>(win, "executablesListBox")->currentText() == "SKSE");
  }
  // in Overwrite's Root folder, which is always in use
  {
    World w("extender-overwrite");
    auto extender    = std::make_shared<Extender>();
    extender->loader = "skse64_loader.exe";
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "Game");
    const QString loader = w.instance + "/overwrite/Root/skse64_loader.exe";
    kit::write(loader);
    w.core->executables.setExecutable(
        Executable().title("SKSE").binaryInfo(QFileInfo(loader)));
    MainWindow& win = w.open();
    Dialogs d({press("Use skse64")});
    win.show();
    emit w.core->directoryStructureReady();
    waitFor([&] { return d.done(); }, 3000);
    CHECK(child<QComboBox>(win, "executablesListBox")->currentText() == "SKSE");
  }
  // its mod switched on while MO2 runs: listed and offered at once, no refresh needed
  {
    World w("extender-switched-on");
    auto extender    = std::make_shared<Extender>();
    extender->loader = "skse64_loader.exe";
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "Game");
    const QString mods = w.instance + "/mods";
    kit::write(mods + "/SKSE64/Root/skse64_loader.exe");
    kit::write(mods + "/Textures/textures/a.dds");
    ModInfo::updateFromDisc(mods, *w.core, false, 1);
    kit::write(w.instance + "/profiles/Default/modlist.txt", "-SKSE64\r\n-Textures\r\n");
    w.profile->refreshModStatus();
    w.game.m_executables = {
        MOBase::ExecutableInfo("SKSE", QFileInfo(w.root + "/game/skse64_loader.exe"))};
    MainWindow& win = w.open();
    auto* programs  = child<QComboBox>(win, "executablesListBox");
    const int skse     = static_cast<int>(ModInfo::getIndex("SKSE64"));
    const int textures = static_cast<int>(ModInfo::getIndex("Textures"));
    QStandardItemModel rows(static_cast<int>(ModInfo::getNumMods()) + 1, 1);
    {
      Dialogs none;
      win.show();
      emit w.core->directoryStructureReady();
      QTest::qWait(60);
      // a mod without a Root folder, one still off and a row of no mod
      w.profile->setModEnabled(textures, true);
      emit w.core->mods.modStatesChanged({rows.index(textures, 0), rows.index(skse, 0),
                                          rows.index(rows.rowCount() - 1, 0),
                                          QModelIndex()});
      QTest::qWait(60);
      CHECK(none.titles.isEmpty() && programs->findText("SKSE") < 0);
    }
    w.profile->setModEnabled(skse, true);
    Dialogs d({press("Use skse64")});
    // (more rows after it need no second look)
    emit w.core->mods.modStatesChanged({rows.index(skse, 0), rows.index(textures, 0)});
    waitFor([&] { return d.done(); }, 3000);
    CHECK(d.titles == QStringList({"Start the game with skse64?"}));
    CHECK(programs->currentText() == "SKSE");
  }
  // used: Run starts the loader
  {
    World w("extender-used");
    auto extender       = std::make_shared<Extender>();
    extender->installed = true;
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "Game");
    addProgram(w, "SKSE");
    MainWindow& win = w.open();
    Dialogs d({press("Use skse64")});
    win.show();
    waitFor([&] { return d.done(); }, 3000);
    CHECK(child<QComboBox>(win, "executablesListBox")->currentText() == "SKSE");
  }
  // the loader already chosen: nothing asked, not asked later either
  {
    World w("extender-chosen");
    auto extender       = std::make_shared<Extender>();
    extender->installed = true;
    w.plugins.gameFeatures().features.push_back(extender);
    addProgram(w, "SKSE");
    addProgram(w, "Game");
    MainWindow& win = w.open();
    Dialogs d;
    win.show();
    QTest::qWait(80);
    CHECK(d.titles.isEmpty());
    CHECK(QSettings(w.settings->filename(), QSettings::IniFormat).value(key, false).toBool());
  }
}

// =============================================================================
// dragging and dropping onto the window

class DragDrop
{
public:
  explicit DragDrop(MainWindow& win) : m_win(win) {}
  static std::unique_ptr<QMimeData> urls(const QList<QUrl>& list)
  {
    auto data = std::make_unique<QMimeData>();
    data->setUrls(list);
    return data;
  }
  bool enter(QMimeData* data, QPoint at, Qt::DropAction action = Qt::CopyAction)
  {
    QDragEnterEvent e(at, action, data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&m_win, &e);
    return e.isAccepted();
  }
  void move(QMimeData* data, QPoint at)
  {
    QDragMoveEvent e(at, Qt::CopyAction, data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&m_win, &e);
  }
  void leave()
  {
    QDragLeaveEvent e;
    QApplication::sendEvent(&m_win, &e);
  }
  // Qt gives a drop (and a leave) to the widget that took the drag's entering
  bool drop(QMimeData* data, QPoint at)
  {
    enter(data, at);
    QDropEvent e(QPointF(at), Qt::CopyAction, data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&m_win, &e);
    return e.isAccepted();
  }

private:
  MainWindow& m_win;
};

void windowDrops()
{
  World w("drops");
  const QString downloadsDir = w.instance + "/downloads";
  w.core->downloads.outputDirectory = downloadsDir;
  const QString from = w.root + "/dropped";
  kit::write(from + "/a.zip", "zip a");
  kit::write(from + "/notes.txt", "notes");
  const QUrl zip  = QUrl::fromLocalFile(from + "/a.zip");
  const QUrl web  = QUrl("https://example.invalid/b.zip");
  MainWindow& win = w.open();
  DragDrop dd(win);
  win.resize(1400, 900);
  // whether Windows can drag files in is said once, at the first show: run as
  // administrator, never; in a thread that can't take OLE's drops, maybe not
  bool elevated = false;
  {
    HANDLE token = nullptr;
    if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
      TOKEN_ELEVATION e{};
      DWORD size = 0;
      elevated   = ::GetTokenInformation(token, TokenElevation, &e, sizeof(e), &size) &&
                 e.TokenIsElevated != 0;
      ::CloseHandle(token);
    }
  }
  APTTYPE apartment          = APTTYPE_CURRENT;
  APTTYPEQUALIFIER qualifier = APTTYPEQUALIFIER_NONE;
  const bool sta = SUCCEEDED(::CoGetApartmentType(&apartment, &qualifier)) &&
                   (apartment == APTTYPE_STA || apartment == APTTYPE_MAINSTA);
  kit::logLines().clear();
  win.show();
  QTest::qWait(60);
  CHECK(kit::logHas("as administrator", false) == elevated);
  CHECK(kit::logHas("may not work", false) == (!elevated && !sta));
  CHECK(kit::logHas("drag and drop: apartment"));
  auto* tabs      = child<QTabWidget>(win, "tabWidget");
  auto* downloads = child<QTreeView>(win, "downloadView");
  auto* mods      = child<QTreeView>(win, "modList");
  const auto at = [&](QWidget* widget) {
    return widget->mapTo(&win, widget->rect().center());
  };
  const QPoint elsewhere = at(child<QStatusBar>(win, "statusBar"));
  const auto hint = [&] {
    auto* h = win.findChild<DropHintOverlay*>();
    return h != nullptr && h->isVisible();
  };

  // what is taken: copies and moves of archives (and web links over the downloads)
  {
    auto archive = DragDrop::urls({zip});
    CHECK(!dd.enter(archive.get(), elsewhere, Qt::LinkAction));
    CHECK(dd.enter(archive.get(), elsewhere));
    // left before it went over the downloads: no hint to hide
    dd.leave();
    CHECK(win.findChild<DropHintOverlay*>() == nullptr);
    CHECK(dd.enter(archive.get(), elsewhere));
    CHECK(dd.enter(archive.get(), elsewhere, Qt::MoveAction));
    auto text = std::make_unique<QMimeData>();
    text->setText("words");
    CHECK(!dd.enter(text.get(), elsewhere));
    auto notes = DragDrop::urls({QUrl::fromLocalFile(from + "/notes.txt")});
    CHECK(!dd.enter(notes.get(), elsewhere));
    auto missing = DragDrop::urls({QUrl::fromLocalFile(from + "/gone.zip")});
    CHECK(!dd.enter(missing.get(), elsewhere));
    auto both = DragDrop::urls({web, zip});
    CHECK(dd.enter(both.get(), elsewhere));
    auto link = DragDrop::urls({web});
    // the downloads not shown: a link alone means nothing
    CHECK(!downloads->isVisible());
    CHECK(!dd.enter(link.get(), elsewhere));
    CHECK(!hint());
  }

  // over the downloads: the hint while archives are dragged over them
  tabs->setCurrentWidget(win.findChild<QWidget*>("downloadTab"));
  QTest::qWait(40);
  CHECK(downloads->isVisible());
  {
    auto link = DragDrop::urls({web});
    CHECK(dd.enter(link.get(), at(downloads->viewport())));
    CHECK(!hint());
    auto archive = DragDrop::urls({zip});
    CHECK(dd.enter(archive.get(), elsewhere));
    CHECK(!hint());
    dd.move(archive.get(), at(downloads->viewport()));
    CHECK(hint());
    dd.move(archive.get(), elsewhere);
    waitFor([&] { return !hint(); });
    CHECK(!hint());
    dd.move(archive.get(), at(downloads->viewport()));
    CHECK(hint());
    dd.leave();
    waitFor([&] { return !hint(); });
    CHECK(!hint());
    // left: no longer an archive drag
    dd.move(archive.get(), at(downloads->viewport()));
    CHECK(!hint());
  }

  // dropped on the mod list's rows: the list's own
  {
    auto archive = DragDrop::urls({zip});
    mw::calls.clear();
    CHECK(!dd.drop(archive.get(), at(mods->viewport())));
    QTest::qWait(20);
    CHECK(mw::calls.filter("install").isEmpty());
  }
  // elsewhere: links alone are nothing; archives install, the links with them download
  {
    auto link = DragDrop::urls({web});
    mw::calls.clear();
    CHECK(!dd.drop(link.get(), elsewhere));
    CHECK(mw::calls.filter("download").isEmpty());
    auto both = DragDrop::urls({zip, web});
    CHECK(dd.drop(both.get(), elsewhere));
    CHECK(mw::called("download " + web.toString()));
    CHECK(!mw::calls.filter("install archives").size());
    waitFor([&] { return mw::count("install archives") > 0; });
    CHECK(mw::called(QString("install archives %1 -1").arg(from + "/a.zip")));
    CHECK(QFileInfo::exists(from + "/a.zip"));
  }

  // on the downloads: links download
  {
    auto link = DragDrop::urls({web});
    mw::calls.clear();
    CHECK(dd.drop(link.get(), at(downloads->viewport())));
    CHECK(mw::calls.filter("download ") == QStringList({"download " + web.toString()}));
  }
  // files: asked, copy or move; cancelled, nothing
  const auto dropOnDownloads = [&](const QList<QUrl>& list, std::vector<Dialogs::Step> steps) {
    auto data = DragDrop::urls(list);
    Dialogs d(std::move(steps));
    CHECK(dd.drop(data.get(), at(downloads->viewport())));
    waitFor([&] { return d.done(); }, 3000);
    QTest::qWait(30);
    CHECK(d.done() && d.extra == 0);
    return d.titles;
  };
  CHECK(dropOnDownloads({zip}, {press("Cancel")}) == QStringList({"Add to downloads"}));
  CHECK(!QFileInfo::exists(downloadsDir + "/a.zip"));
  mw::calls.clear();
  dropOnDownloads({zip, web}, {press("Copy")});
  CHECK(kit::read(downloadsDir + "/a.zip") == "zip a");
  CHECK(QFileInfo::exists(from + "/a.zip"));
  CHECK(mw::called("download " + web.toString()));
  kit::write(from + "/b.zip", "zip b");
  dropOnDownloads({QUrl::fromLocalFile(from + "/b.zip")}, {press("Move")});
  CHECK(kit::read(downloadsDir + "/b.zip") == "zip b");
  CHECK(!QFileInfo::exists(from + "/b.zip"));

  // one of that name there already: ignored, replaced, or renamed
  kit::write(from + "/a.zip", "zip a2");
  QStringList asked;
  dropOnDownloads({zip}, {press("Copy"), [&](QDialog* dlg) {
                            asked << qobject_cast<QMessageBox*>(dlg)->text();
                            press("Ignore file")(dlg);
                          }});
  CHECK(asked.value(0).contains("A file with the same name has already been downloaded."));
  CHECK(kit::read(downloadsDir + "/a.zip") == "zip a");
  dropOnDownloads({zip}, {press("Copy"), press("Rename new file")});
  CHECK(kit::read(downloadsDir + "/a.zip") == "zip a");
  CHECK(kit::read(downloadsDir + "/renamed a.zip") == "zip a2");
  dropOnDownloads({zip}, {press("Copy"), press("Overwrite")});
  CHECK(kit::read(downloadsDir + "/a.zip") == "zip a2");

  // gone before the answer: said in the log
  kit::write(from + "/c.zip", "zip c");
  kit::logLines().clear();
  dropOnDownloads({QUrl::fromLocalFile(from + "/c.zip")}, {[&](QDialog* dlg) {
                    QFile::remove(from + "/c.zip");
                    press("Copy")(dlg);
                  }});
  CHECK(kit::logHas("invalid source file"));
  CHECK(!QFileInfo::exists(downloadsDir + "/c.zip"));
  // the copy fails: said in the log
  kit::write(from + "/d.zip", "zip d");
  {
    FileOps ops([](SHFILEOPSTRUCTW*) { return FileOps::Denied; });
    kit::logLines().clear();
    dropOnDownloads({QUrl::fromLocalFile(from + "/d.zip")}, {press("Copy")});
    CHECK(kit::logHas("file operation failed"));
  }
  CHECK(!QFileInfo::exists(downloadsDir + "/d.zip"));
  CHECK(QFileInfo::exists(from + "/d.zip"));

  // the archives label's tool tip
  auto* label = child<QLabel>(win, "managedArchiveLabel");
  label->setToolTip("managed archives");
  QMetaObject::invokeMethod(label, "linkHovered", Qt::DirectConnection,
                            Q_ARG(QString, QString("#")));
}

// "Deployed" next to Run, and giving the game folder back from there
void deployedSign()
{
  World w("deployed");
  MainWindow& win = w.open();
  CHECK(mw::called("dashboard not deployed"));
  w.core->deployedNow = true;
  emit w.core->deploymentStateChanged(true);
  CHECK(mw::called("dashboard deployed"));
  auto* dashboard = win.findChild<FluentDashboard*>();
  CHECK(dashboard != nullptr);
  if (dashboard == nullptr) {
    return;
  }
  // refused while a program still runs: why is told
  QStringList told;
  Dialogs d({[&](QDialog* dlg) {
    told << dlg->windowTitle() << qobject_cast<QMessageBox*>(dlg)->text();
    dlg->accept();
  }});
  dashboard->deployedButton()->click();
  CHECK(mw::called("give back now"));
  CHECK(d.done() && told == QStringList({"Not given back yet", "still running"}));
}

// the game folder against Steam's lists, from the tools menu; only for a Steam game
void gameFilesWindow()
{
  const auto entry = [](MainWindow& win) -> QAction* {
    QMenu* tools = act(win, "actionTool")->menu();
    emit tools->aboutToShow();
    for (QAction* a : tools->actions()) {
      if (a->text().startsWith("Check the game's files")) {
        return a;
      }
    }
    return nullptr;
  };
  {
    World w("gamefiles-none");
    CHECK(entry(w.open()) == nullptr);
  }
  for (const QString& data : {QString("/Data"), QString()}) {
    World w(data.isEmpty() ? "gamefiles-root" : "gamefiles-data");
    w.game.m_dir  = w.root + "/steamapps/common/Game";
    w.game.m_data = data;
    QDir().mkpath(w.game.m_dir + "/Data");
    MainWindow& win = w.open();
    QAction* files  = entry(win);
    CHECK(files != nullptr);
    if (files == nullptr) {
      return;
    }
    QStringList titles;
    Dialogs d({[&](QDialog* dlg) {
      auto* title = dlg->findChild<QLabel*>("instanceDetailName");
      QTest::qWaitFor([&] { return !title->text().startsWith("Checking"); }, 10000);
      titles << title->text();
      press("Close")(dlg);
    }});
    files->trigger();
    waitFor([&] { return d.done(); }, 10000);
    QTest::qWait(30);
    CHECK(titles == QStringList({"This game can't be checked"}));
  }
}
