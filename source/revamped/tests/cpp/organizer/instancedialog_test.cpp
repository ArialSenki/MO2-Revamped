// MO2 Revamped: tests for instancemanagerdialog.cpp (not shipped), the Instances window: what it
// lists and shows, deleting (what is offered, what is removed, folders other instances use),
// renaming and duplicating (the folder and the paths in the settings, the group, notes and desktop
// shortcut following), switching, groups, notes and the search. The real instances, settings,
// shortcuts and Nolvus detection on a program folder in the temp folder (the global settings and
// the Desktop are there too); the game plugin, the dialogs' frame, the wizard and the restart are
// stand-ins. instancemanagerdialog.cpp is part of this source: the Recycle Bin, Explorer and the
// folder picker are stand-ins.
// Build and run: coverage.ps1 -Only organizer -OnlyTests instancedialog_test
#include "instancemanagerdialog.h"

#include "envshortcut.h"
#include "filesystemutilities.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "fluentpanels.h"
#include "gameiconutils.h"
#include "instancemanager.h"
#include "menuutils.h"
#include "nolvustransfer.h"
#include "quickui.h"
#include "selfupdater.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"

#include <iplugingame.h>
#include <report.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

// the Qt Quick interface is on where a test turns it on
static bool g_quick = false;

namespace QuickUi
{
bool enabled()
{
  return g_quick;
}
}  // namespace QuickUi

// the bridge to the window's Qt Quick version: its view is a plain widget (or can't be
// made), and what the window tells it is counted. A friend of the window, so a test also
// reaches the window's own parts through it
#define MO2R_INSTANCESQUICKBRIDGE_H
class InstancesQuickBridge : public QObject
{
public:
  static inline bool works = true;
  static inline int searches = 0, syncs = 0, filled = 0;
  static inline QPointer<QWidget> shown;

  static void reset(bool viewWorks)
  {
    works    = viewWorks;
    searches = syncs = filled = 0;
  }
  static QWidget* view() { return shown; }

  explicit InstancesQuickBridge(QObject*) {}
  QWidget* createView(QWidget* parent)
  {
    if (!works) {
      return nullptr;
    }
    shown = new QWidget(parent);
    return shown;
  }
  void openSearch() { ++searches; }
  void scheduleSync() { ++syncs; }
  void listRefilled() { ++filled; }

  static void createNew(InstanceManagerDialog* d);
  static void stopScan(InstanceManagerDialog* d);
  static void rowMenu(InstanceManagerDialog* d, const QModelIndex& index);
};

// ---- the wizard: what the next one answers

namespace
{
struct Wizard
{
  bool accept   = false;
  bool switches = false;
  QString dataPath;
  bool portable = false;
  int opened    = 0;
};
Wizard g_wizard;
}  // namespace

#define MODORGANIZER_CREATEINSTANCEDIALOG_INCLUDED
class CreateInstanceDialog
{
public:
  enum Types
  {
    NoType = 0,
    Global,
    Portable,
    Isolated
  };
  struct CreationInfo
  {
    Types type;
    QString dataPath;
  };
  CreateInstanceDialog(PluginContainer&, Settings*, QWidget*) { ++g_wizard.opened; }
  int exec()
  {
    if (g_wizard.accept && !g_wizard.dataPath.isEmpty()) {
      kit::write(g_wizard.dataPath + "/ModOrganizer.ini",
                 "[General]\ngameName=Fake Game\n");
    }
    return g_wizard.accept ? QDialog::Accepted : QDialog::Rejected;
  }
  bool switching() const { return g_wizard.switches; }
  CreationInfo creationInfo() const
  {
    return {g_wizard.portable ? Portable : Global, g_wizard.dataPath};
  }
};

// ---- the dialogs' frame

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString& text)
    : QDialog(parent), m_body(new QVBoxLayout(this)), m_text(new QLabel(text, this)),
      m_buttons(nullptr)
{
  setObjectName(objectName);
  setWindowTitle(title);
  m_body->addWidget(m_text);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool)
{
  auto* b = new QPushButton(text, this);
  layout()->addWidget(b);
  return b;
}

void FluentContentDialog::askFirst(QPushButton* cancel)
{
  cancel->setDefault(true);
  cancel->setFocus();
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

// ---- the stand-ins for the shell and the restart

namespace
{
std::vector<std::pair<QStringList, bool>> g_removals;
// paths (cleaned) the stand-in leaves
QStringList g_keep;
QStringList g_explored;
QStringList g_opened;
QString g_picked;
bool g_exitAllowed = true;
int g_exits        = 0;

QString clean(const QString& p)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(p)).toLower();
}
}  // namespace

bool ExitModOrganizer(ExitFlags)
{
  ++g_exits;
  return g_exitAllowed;
}

namespace MOShared
{
ShellRemoveResult testShellRemove(const QStringList& paths, bool recycle, QWidget*)
{
  g_removals.push_back({paths, recycle});
  ShellRemoveResult result;
  for (const QString& path : paths) {
    const QString p = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (g_keep.contains(p.toLower())) {
      result.remaining << p;
    } else if (QFileInfo(p).isDir()) {
      QDir(p).removeRecursively();
    } else {
      QFile::remove(p);
    }
  }
  return result;
}
}  // namespace MOShared

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
bool Open(const QString& path)
{
  g_opened << path;
  return true;
}
MOBase::shell::Result Rename(const QFileInfo& src, const QFileInfo& dest, bool overwrite)
{
  return MOBase::shell::Rename(src, dest, overwrite);
}
}  // namespace testshell

namespace
{
// the copies of the next calls: 0 for the real one, else the Windows error it fails with
std::deque<DWORD> g_copyErrors;
// told where each real copy went, once it is done
std::function<void(const QString&)> g_afterCopy;
}  // namespace

namespace MOBase
{
// a failing copy leaves a part of the settings behind, as a full disk does
bool testShellCopy(const QStringList& from, const QStringList& to, QWidget* parent)
{
  DWORD error = 0;
  if (!g_copyErrors.empty()) {
    error = g_copyErrors.front();
    g_copyErrors.pop_front();
  }
  if (error == 0) {
    const bool copied = shellCopy(from, to, parent);
    if (copied && g_afterCopy) {
      g_afterCopy(to.value(0));
    }
    return copied;
  }
  const QString ini = from.value(0) + "/ModOrganizer.ini";
  if (QFileInfo::exists(ini)) {
    QDir().mkpath(to.value(0));
    QFile::copy(ini, to.value(0) + "/ModOrganizer.ini");
  }
  ::SetLastError(error);
  return false;
}
}  // namespace MOBase

struct TestFileDialog
{
  static QString getExistingDirectory(QWidget*, const QString&, const QString&)
  {
    return g_picked;
  }
};

#define shellRemove testShellRemove
#define shell testshell
#define QFileDialog TestFileDialog
#define shellCopy testShellCopy
#include "instancemanagerdialog.cpp"
#undef shellCopy
#undef QFileDialog
#undef shell
#undef shellRemove

void InstancesQuickBridge::createNew(InstanceManagerDialog* d)
{
  d->createNew();
}

void InstancesQuickBridge::stopScan(InstanceManagerDialog* d)
{
  d->stopSizeScan();
}

void InstancesQuickBridge::rowMenu(InstanceManagerDialog* d, const QModelIndex& index)
{
  d->showRowMenu(index, QPoint(10, 10));
}

namespace
{
QString g_root;
QString g_app;
QString g_desktop;

class Game : public uitest::FakeGame
{
public:
  QString m_path;
  Game() : FakeGame("Fake Game") {}
  QString gameName() const override { return "Fake Game"; }
  QString gameShortName() const override { return "fake"; }
  bool isInstalled() const override { return true; }
  QDir gameDirectory() const override { return QDir(m_path); }
  void setGamePath(const QString& path) override { m_path = path; }
  bool looksValid(const QDir& dir) const override { return dir.exists("fake.exe"); }
};

// answers the windows: message boxes by queued button, the other dialogs by queued actions
// (none left: rejected), menus by an entry's path
class Driver : public QObject
{
public:
  std::deque<QMessageBox::StandardButton> answers;
  std::deque<std::function<void(QDialog*)>> dialogs;
  std::deque<QString> menu;
  std::function<void()> whileOpen;
  QStringList texts;
  QStringList titles;
  QStringList names;
  QStringList menuEntries;
  QStringList disabled;

  Driver()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      m_timer.start();
      tick();
    });
    m_timer.start();
  }

  void clear()
  {
    answers.clear();
    dialogs.clear();
    menu.clear();
    texts.clear();
    titles.clear();
    names.clear();
    menuEntries.clear();
    disabled.clear();
    whileOpen = nullptr;
  }

  bool saw(const QString& part) const { return texts.join("\n").contains(part); }

private:
  void tick()
  {
    if (auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      menuEntries.clear();
      disabled.clear();
      const QString wanted = menu.empty() ? QString() : menu.front();
      if (!menu.empty()) {
        menu.pop_front();
      }
      QAction* target = nullptr;
      const std::function<void(QMenu*, const QString&)> walk = [&](QMenu* m,
                                                                   const QString& prefix) {
        for (QAction* a : m->actions()) {
          if (a->isSeparator() || !a->isVisible()) {
            continue;
          }
          const QString path = prefix + a->text().section('\t', 0, 0);
          menuEntries << path;
          if (!a->isEnabled()) {
            disabled << path;
          }
          if (path == wanted) {
            target = a;
          }
          if (a->menu()) {
            walk(a->menu(), path + "/");
          }
        }
      };
      walk(popup, {});
      popup->close();
      if (target) {
        target->trigger();
      }
      return;
    }
    QWidget* w = QApplication::activeModalWidget();
    // the Nolvus transfer's progress window closes by itself
    if (!w || qobject_cast<QProgressDialog*>(w)) {
      return;
    }
    if (whileOpen) {
      auto f    = std::move(whileOpen);
      whileOpen = nullptr;
      f();
    }
    if (auto* box = qobject_cast<QMessageBox*>(w)) {
      texts << box->text();
      titles << box->windowTitle();
      QAbstractButton* target = nullptr;
      if (!answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (!target) {
        target = box->defaultButton();
      }
      if (!target) {
        target = box->buttons().value(0);
      }
      target->click();
      return;
    }
    auto* dialog = qobject_cast<QDialog*>(w);
    titles << dialog->windowTitle();
    names << dialog->objectName();
    for (QLabel* l : dialog->findChildren<QLabel*>()) {
      texts << l->text();
    }
    if (dialogs.empty()) {
      dialog->reject();
      return;
    }
    auto action = std::move(dialogs.front());
    dialogs.pop_front();
    action(dialog);
  }

  QTimer m_timer;
};

Driver* g_driver = nullptr;

void click(QWidget* w, const QString& text)
{
  for (QPushButton* b : w->findChildren<QPushButton*>()) {
    if (b->text() == text) {
      b->click();
      return;
    }
  }
  std::printf("  no button %s\n", qPrintable(text));
  qobject_cast<QDialog*>(w)->reject();
}

struct Rig
{
  Game game;
  PluginContainer plugins;
  std::unique_ptr<InstanceManagerDialog> dialog;
  Driver& driver;

  // global instances Alpha and Beta (the current one), a portable Gamma
  Rig() : driver(*g_driver)
  {
    driver.clear();
    QThreadPool::globalInstance()->waitForDone();
    QDir(g_app).removeRecursively();
    QDir(g_desktop).removeRecursively();
    QDir(g_root + "/shared").removeRecursively();
    QDir().mkpath(g_desktop);
    kit::write(g_app + "/portable.txt", "x");
    kit::write(g_root + "/game/fake.exe");
    g_removals.clear();
    g_keep.clear();
    g_explored.clear();
    g_opened.clear();
    g_picked.clear();
    g_copyErrors.clear();
    g_exitAllowed = true;
    g_exits       = 0;
    g_wizard      = Wizard();
    kit::logLines().clear();
    game.m_path   = g_root + "/game";
    plugins.games = {&game};
    GlobalSettings::setValue("Nolvus/defaultRoot", g_root + "/no-nolvus");

    make(global("Alpha"));
    make(global("Beta"));
    make(portable("Gamma"));
    setCurrent("Beta");
  }

  ~Rig()
  {
    dialog.reset();
    QThreadPool::globalInstance()->waitForDone();
  }

  static QString global(const QString& name) { return g_app + "/GlobalInstances/" + name; }
  static QString portable(const QString& name)
  {
    return g_app + "/PortableInstances/" + name;
  }

  // an instance with a profile, a mod and a download; extra lines go in [Settings]
  void make(const QString& dir, const QString& extra = {})
  {
    const QByteArray gamePath = (g_root + "/game").toUtf8();
    kit::write(dir + "/ModOrganizer.ini",
               "[General]\ngameName=Fake Game\ngamePath=@ByteArray(" + gamePath +
                   ")\nselected_profile=@ByteArray(Default)\n[Settings]\n" +
                   extra.toUtf8() + "\n");
    kit::write(dir + "/profiles/Default/modlist.txt", "+A\r\n");
    kit::write(dir + "/mods/A/plugin.esp", "12345");
  }

  void setCurrent(const QString& name)
  {
    InstanceManager::singleton().setCurrentInstance(name);
  }

  void open()
  {
    dialog = std::make_unique<InstanceManagerDialog>(plugins);
    dialog->setRestartOnSelect(true);
    dialog->show();
    dialog->activateWindow();
    // the keys and the focus need an active window; offscreen makes it active a
    // moment later
    CHECK(QTest::qWaitForWindowActive(dialog.get()));
    QApplication::processEvents();
  }

  QListView* list() { return dialog->findChild<QListView*>("instanceList"); }
  QStandardItemModel* model()
  {
    return qobject_cast<QStandardItemModel*>(list()->model());
  }

  QStringList rows()
  {
    QStringList result;
    for (int i = 0; i < model()->rowCount(); ++i) {
      if (!list()->isRowHidden(i)) {
        result << model()->item(i)->text();
      }
    }
    return result;
  }

  int row(const QString& text)
  {
    for (int i = 0; i < model()->rowCount(); ++i) {
      if (model()->item(i)->text() == text) {
        return i;
      }
    }
    return -1;
  }

  QString caption(const QString& name)
  {
    return model()->item(row(name))->data(FluentPanels::CaptionRole).toString();
  }

  void choose(const QString& name) { dialog->select(name); }

  QString selected()
  {
    const auto s = list()->selectionModel()->selectedIndexes();
    return s.size() == 1 ? s[0].data().toString() : QString();
  }

  QAbstractButton* button(const char* name)
  {
    return dialog->findChild<QAbstractButton*>(name);
  }

  QStringList values()
  {
    QStringList result;
    for (QLabel* l : dialog->findChildren<QLabel*>()) {
      if (auto* e = dynamic_cast<FluentPanels::ElidedLabel*>(l)) {
        result << e->fullText();
      }
    }
    return result;
  }

  bool value(const QString& part) { return values().join("\n").contains(part); }

  void menuOn(const QString& name, const QString& choose = {})
  {
    driver.menu = {choose};
    const QModelIndex index = model()->index(row(name), 0);
    list()->scrollTo(index);
    emit list()->customContextMenuRequested(list()->visualRect(index).center());
    QTest::qWait(30);
  }

  // the entry of the grouping button's menu
  void view(const QString& entry)
  {
    auto* b    = dialog->findChild<QToolButton*>("instanceViewButton");
    QMenu* m   = b->menu();
    emit m->aboutToShow();
    for (QAction* a : m->actions()) {
      if (a->text() == entry) {
        a->trigger();
        return;
      }
    }
    std::printf("  no view entry %s\n", qPrintable(entry));
  }

  static QString ini(const QString& dir, const QString& key)
  {
    QSettings s(dir + "/ModOrganizer.ini", QSettings::IniFormat);
    const QVariant v = s.value(key);
    return v.typeId() == QMetaType::QByteArray ? QString::fromUtf8(v.toByteArray())
                                               : v.toString();
  }

  static QString group(const QString& id)
  {
    return GlobalSettings::instanceValue("InstanceGroups", id);
  }
  static QString notes(const QString& id)
  {
    return GlobalSettings::instanceValue("InstanceNotes", id);
  }

  static QStringList shortcuts()
  {
    return QDir(g_desktop).entryList({"*.lnk"}, QDir::Files);
  }

  // answers the name window with a name, then Rename or Duplicate (or Cancel)
  void answerName(const QString& name, const QString& button)
  {
    driver.dialogs.push_back([name, button](QDialog* d) {
      d->findChild<QLineEdit*>("instanceNameEdit")->setText(name);
      click(d, button);
    });
  }

  void answer(const QString& button)
  {
    driver.dialogs.push_back([button](QDialog* d) {
      click(d, button);
    });
  }
};

// ---- the list and the details

void listing()
{
  Rig r;
  r.open();
  CHECK(r.rows() == QStringList({"Alpha", "Beta", "Gamma"}));
  // the current one is selected
  CHECK(r.selected() == "Beta");
  CHECK(r.caption("Beta") == "Global · current");
  CHECK(r.caption("Gamma").startsWith("Portable · today at"));
  CHECK(r.value(QDir::toNativeSeparators(Rig::global("Beta"))));
  CHECK(r.value("Same as the instance folder"));
  CHECK(r.value("Default (last used)"));
  CHECK(r.value(QDir::toNativeSeparators(g_root + "/game")));
  // the size is counted in the background
  CHECK(QTest::qWaitFor([&] { return r.value("Mods " + MOBase::localizedByteSize(5)); },
                        5000));
  // the open instance can't be renamed or deleted
  CHECK(!r.button("instanceIconButton")->isEnabled());
  CHECK(!r.button("deleteInstance")->isEnabled());
  CHECK(r.button("duplicateInstance")->isEnabled());
  CHECK(!r.button("switchToInstance")->isEnabled());
  CHECK(r.button("switchToInstance")->text() == "Current instance");
  r.choose("Alpha");
  CHECK(r.button("instanceIconButton")->isEnabled());
  CHECK(r.button("deleteInstance")->isEnabled());
  CHECK(r.button("switchToInstance")->text() == "Switch to this instance");

  // the folder buttons
  for (QToolButton* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip().startsWith("Open the instance folder") ||
        b->toolTip() == "Open the mod data folder" ||
        b->toolTip() == "Open the game folder" ||
        b->toolTip() == "Open the profiles folder" ||
        b->toolTip() == "Open ModOrganizer.ini in its editor") {
      b->click();
    }
  }
  CHECK(g_explored.size() == 4);
  CHECK(clean(g_explored.value(0)) == clean(Rig::global("Alpha")));
  CHECK(clean(g_explored.value(3)) == clean(Rig::global("Alpha") + "/profiles"));
  CHECK(g_opened.size() == 1 && g_opened.value(0).endsWith("ModOrganizer.ini"));

  // a game that is gone or that no plugin handles is said, and can't be opened
  Rig broken;
  broken.make(Rig::global("NoPlugin"));
  kit::write(Rig::global("NoPlugin") + "/ModOrganizer.ini",
             "[General]\ngameName=Unknown\n");
  broken.make(Rig::global("NoGame"));
  kit::write(Rig::global("NoGame") + "/ModOrganizer.ini",
             "[General]\ngameName=Fake Game\ngamePath=Z:/gone\n");
  broken.open();
  broken.choose("NoPlugin");
  CHECK(broken.value("No game plugin can manage Unknown"));
  CHECK(!broken.button("switchToInstance")->isEnabled());
  CHECK(broken.value("No profiles yet") == false);
  broken.choose("NoGame");
  CHECK(broken.value("Folder not found"));
  broken.dialog->select("nothing of that name");
  CHECK(kit::logHas("can't select instance"));

  // nothing there at all
  Rig empty;
  QDir(g_app + "/GlobalInstances").removeRecursively();
  QDir(g_app + "/PortableInstances").removeRecursively();
  empty.open();
  CHECK(empty.rows().isEmpty());
  CHECK(!empty.button("deleteInstance")->isEnabled());
  bool said = false;
  for (QLabel* l : empty.dialog->findChildren<QLabel*>()) {
    said = said || l->text().contains("No instances yet");
  }
  CHECK(said);
  empty.dialog->rename();
  empty.dialog->deleteInstance();
  empty.dialog->duplicateInstance();
  empty.dialog->toggleShortcut();
  empty.dialog->changeGroup();
  empty.dialog->editNotes();
  empty.dialog->openSelectedInstance();
  empty.dialog->transferSelectedNolvus();
  empty.dialog->undoNolvusTransfer();
  empty.dialog->copyNolvusProfilesAgain();
  empty.dialog->openNolvus(9);
  empty.dialog->transferNolvus(9);
  empty.dialog->exploreLocation();
  empty.dialog->openINI();
  CHECK(empty.driver.titles.isEmpty() && g_removals.empty() && g_explored.isEmpty());
}

// ---- deleting

void deleting()
{
  Rig r;
  const QString alpha  = Rig::global("Alpha");
  const QString mods   = g_root + "/shared/AlphaMods";
  const QString downloads = g_root + "/shared/Downloads";
  r.make(alpha, "mod_directory=" + mods + "\ndownload_directory=" + downloads);
  kit::write(mods + "/M/file", "mod");
  kit::write(downloads + "/archive.7z", "zip");
  GlobalSettings::setInstanceValue("InstanceGroups", "Alpha", "Mine");
  GlobalSettings::setInstanceValue("InstanceNotes", "Alpha", "note");
  r.open();
  r.choose("Alpha");
  r.dialog->toggleShortcut();
  CHECK(Rig::shortcuts().size() == 1);

  // the current one is refused, whatever asks
  r.choose("Beta");
  r.dialog->deleteInstance();
  CHECK(r.driver.saw("The active instance cannot be deleted."));
  CHECK(g_removals.empty());

  // cancelled
  r.driver.clear();
  r.choose("Alpha");
  r.answer("Cancel");
  r.button("deleteInstance")->click();
  CHECK(r.driver.names == QStringList({"DeleteInstanceDialog"}));
  CHECK(g_removals.empty() && QFileInfo::exists(alpha + "/ModOrganizer.ini"));

  // what is offered: the instance folder is a must; folders elsewhere are off until ticked
  r.driver.clear();
  QStringList offered, checked, locked;
  r.driver.dialogs.push_back([&](QDialog* d) {
    for (QCheckBox* c : d->findChildren<QCheckBox*>("deleteInstancePathCheck")) {
      offered << clean(c->toolTip());
      if (c->isChecked()) {
        checked << clean(c->toolTip());
      }
      if (!c->isEnabled()) {
        locked << clean(c->toolTip());
      }
    }
    click(d, "Cancel");
  });
  r.button("deleteInstance")->click();
  CHECK(offered.contains(clean(alpha)) && offered.contains(clean(mods)) &&
        offered.contains(clean(downloads)));
  CHECK(checked == QStringList({clean(alpha)}));
  CHECK(locked == QStringList({clean(alpha)}));

  // to the Recycle Bin: only what is ticked
  r.answer("Move to Recycle Bin");
  r.button("deleteInstance")->click();
  CHECK(g_removals.size() == 1 && g_removals[0].second);
  CHECK(!g_removals.empty() && g_removals[0].first.size() == 1 &&
        clean(g_removals[0].first.value(0)) == clean(alpha));
  CHECK(!QFileInfo::exists(alpha));
  CHECK(QFileInfo::exists(mods + "/M/file") &&
        QFileInfo::exists(downloads + "/archive.7z"));
  CHECK(r.rows() == QStringList({"Beta", "Gamma"}));
  // its group, notes and shortcut go with it
  CHECK(Rig::group("Alpha").isEmpty() && Rig::notes("Alpha").isEmpty());
  CHECK(Rig::shortcuts().isEmpty());
  CHECK(QFileInfo::exists(Rig::global("Beta") + "/ModOrganizer.ini"));

  // permanently, with an extra folder ticked
  Rig p;
  p.make(Rig::global("Alpha"), "mod_directory=" + mods);
  kit::write(mods + "/M/file", "mod");
  p.open();
  p.choose("Alpha");
  p.driver.dialogs.push_back([&](QDialog* d) {
    for (QCheckBox* c : d->findChildren<QCheckBox*>("deleteInstancePathCheck")) {
      if (clean(c->toolTip()) == clean(mods)) {
        c->setChecked(true);
      }
    }
    click(d, "Delete permanently");
  });
  p.button("deleteInstance")->click();
  CHECK(g_removals.size() == 1 && !g_removals[0].second);
  CHECK(!g_removals.empty() && g_removals[0].first.size() == 2);
  CHECK(!QFileInfo::exists(mods) && !QFileInfo::exists(Rig::global("Alpha")));

  // part of it stays: said, and it keeps its group, notes and shortcut
  Rig k;
  GlobalSettings::setInstanceValue("InstanceGroups", "Alpha", "Mine");
  k.open();
  k.choose("Alpha");
  k.dialog->toggleShortcut();
  g_keep = {clean(Rig::global("Alpha"))};
  k.answer("Move to Recycle Bin");
  k.button("deleteInstance")->click();
  CHECK(k.driver.saw("These were not removed"));
  CHECK(k.rows().contains("Alpha"));
  CHECK(Rig::group("Alpha") == "Mine" && Rig::shortcuts().size() == 1);
}

void deletingShared()
{
  // another instance uses a folder that would go, one way or the other
  const QString shared = g_root + "/shared/Downloads";
  const auto run = [&](const QString& alphaUses, const QString& betaUses,
                       QMessageBox::StandardButton answer, bool expectWarning,
                       bool expectKept) {
    Rig r;
    r.make(Rig::global("Alpha"), "download_directory=" + alphaUses);
    r.make(Rig::global("Beta"), "download_directory=" + betaUses);
    kit::write(alphaUses + "/archive.7z", "zip");
    r.open();
    r.choose("Alpha");
    r.driver.dialogs.push_back([](QDialog* d) {
      for (QCheckBox* c : d->findChildren<QCheckBox*>("deleteInstancePathCheck")) {
        c->setChecked(true);
      }
      click(d, "Move to Recycle Bin");
    });
    r.driver.answers = {answer};
    r.button("deleteInstance")->click();
    CHECK(r.driver.saw("Other instances use these folders") == expectWarning);
    CHECK(g_removals.empty() == (expectWarning && answer == QMessageBox::No));
    CHECK(QFileInfo::exists(alphaUses + "/archive.7z") == expectKept);
  };
  // outside the instance, such a folder isn't even offered: nothing to warn about
  run(shared, shared, QMessageBox::Yes, false, true);
  run(shared, shared + "/Skyrim", QMessageBox::Yes, false, true);
  run(shared + "/Skyrim", shared, QMessageBox::Yes, false, true);
  // a sibling with a longer name is another folder
  run(shared, shared + " SE", QMessageBox::Yes, false, false);

  // inside the instance's own folder it goes with the instance: asked first
  const auto inside = [] {
    return Rig::global("Alpha") + "/downloads";
  };
  run(inside(), inside(), QMessageBox::No, true, true);
  run(inside(), inside(), QMessageBox::Yes, true, false);
  // the other's folder inside the one that goes, and the other way round
  run(inside(), inside() + "/Skyrim", QMessageBox::No, true, true);
  run(inside() + "/Skyrim", inside(), QMessageBox::No, true, true);

  // nothing ticked: nothing to delete
  Rig n;
  n.open();
  n.choose("Alpha");
  n.driver.dialogs.push_back([](QDialog* d) {
    for (QCheckBox* c : d->findChildren<QCheckBox*>("deleteInstancePathCheck")) {
      c->setChecked(false);
    }
    click(d, "Move to Recycle Bin");
  });
  n.button("deleteInstance")->click();
  CHECK(n.driver.saw("Nothing to delete."));
  CHECK(g_removals.empty());

  // the portable instance in MO2's folder keeps the global ones listed: it stays
  Rig root;
  kit::write(g_app + "/ModOrganizer.ini", "[General]\ngameName=Fake Game\n");
  QFile::remove(g_app + "/portable.txt");
  root.open();
  root.choose("Portable");
  CHECK(!root.button("deleteInstance")->isEnabled());
  CHECK(!root.button("instanceIconButton")->isEnabled());
  CHECK(!root.button("duplicateInstance")->isEnabled());
  root.dialog->deleteInstance();
  CHECK(root.driver.saw("keeps the instances in the GlobalInstances folder listed"));
  root.driver.clear();
  root.dialog->rename();
  CHECK(root.driver.saw("can't be renamed") || root.driver.saw("cannot be renamed"));
  CHECK(g_removals.empty());
  kit::write(g_app + "/portable.txt", "x");
}

// ---- Nolvus: an instance that uses Nolvus' folders never offers them for deletion

void deletingNolvus()
{
  Rig r;
  const QString nolvus = g_root + "/nolvus/Instances/Awakening";
  kit::write(nolvus + "/MODS/mods/X/x.esp", "x");
  r.make(Rig::portable("Linked"),
         "mod_directory=" + nolvus + "/MODS/mods\n"
         "profiles_directory=" + nolvus + "/MODS/profiles\n"
         "[Nolvus]\nroot=" + g_root + "/nolvus\ninstallPath=" + nolvus +
             "\nmo2Path=" + nolvus + "/MO2\nmodsPath=" + nolvus +
             "/MODS\nname=Awakening\n");
  const auto link = Nolvus::readLink(Rig::portable("Linked") + "/ModOrganizer.ini");
  CHECK(link.valid);
  r.open();
  CHECK(r.caption("Linked").contains("Portable"));
  r.choose("Linked");
  QStringList offered;
  bool noted = false;
  r.driver.dialogs.push_back([&](QDialog* d) {
    for (QCheckBox* c : d->findChildren<QCheckBox*>("deleteInstancePathCheck")) {
      offered << clean(c->toolTip());
      c->setChecked(true);
    }
    for (QLabel* l : d->findChildren<QLabel*>()) {
      noted = noted || l->text().contains("Nolvus' own folders");
    }
    click(d, "Move to Recycle Bin");
  });
  r.driver.answers = {QMessageBox::Yes};
  r.button("deleteInstance")->click();
  CHECK(noted && !offered.isEmpty());
  for (const QString& path : offered) {
    CHECK(!path.startsWith(clean(g_root + "/nolvus")));
  }
  CHECK(QFileInfo::exists(nolvus + "/MODS/mods/X/x.esp"));
  CHECK(!QFileInfo::exists(Rig::portable("Linked")));

  // its menu offers Nolvus' commands
  Rig m;
  m.make(Rig::portable("Linked"),
         "[Nolvus]\nroot=" + g_root + "/nolvus\ninstallPath=" + nolvus +
             "\nname=Awakening\n");
  m.open();
  m.menuOn("Linked");
  CHECK(m.driver.menuEntries.contains("Copy Nolvus' profiles again…"));
  CHECK(m.driver.menuEntries.contains("Transfer to MO2 Revamped…"));
  CHECK(!m.driver.menuEntries.contains("Undo the Nolvus transfer…"));
  m.choose("Linked");
  m.driver.answers = {QMessageBox::Cancel};
  m.dialog->copyNolvusProfilesAgain();
  CHECK(m.driver.saw("The profiles of Linked are replaced"));
  m.driver.clear();
  m.driver.answers = {QMessageBox::Ok, QMessageBox::Ok};
  m.dialog->copyNolvusProfilesAgain();   // nothing of Nolvus' is there to copy
  CHECK(m.driver.texts.size() == 2);
  CHECK(QFileInfo::exists(Rig::portable("Linked") + "/profiles/Default/modlist.txt"));
  // the current one is refused
  m.setCurrent("Portable - Linked");
  InstanceManager::singleton().setCurrentInstance(
      Instance(Rig::portable("Linked"), true));
  m.driver.clear();
  m.dialog->copyNolvusProfilesAgain();
  m.dialog->transferSelectedNolvus();
  m.dialog->undoNolvusTransfer();
  CHECK(m.driver.titles.size() == 3);
  m.setCurrent("Beta");
  m.driver.clear();
  m.driver.answers = {QMessageBox::Cancel};
  m.dialog->undoNolvusTransfer();
  CHECK(m.driver.saw("go back to Nolvus"));
}

// ---- renaming

void renaming()
{
  Rig r;
  const QString alpha = Rig::global("Alpha");
  r.make(alpha, "download_directory=" + alpha + "/dl\nmod_directory=" + alpha + "/mods");
  GlobalSettings::setInstanceValue("InstanceGroups", "Alpha", "Mine");
  GlobalSettings::setInstanceValue("InstanceNotes", "Alpha", "note");
  r.open();
  r.choose("Beta");
  r.dialog->rename();
  CHECK(r.driver.saw("The active instance cannot be renamed."));
  r.choose("Alpha");
  r.dialog->toggleShortcut();

  // the names it refuses
  QStringList errors;
  QList<bool> enabled;
  r.driver.dialogs.push_back([&](QDialog* d) {
    auto* edit  = d->findChild<QLineEdit*>("instanceNameEdit");
    auto* error = d->findChild<QLabel*>("instanceNameValidation");
    QPushButton* ok = nullptr;
    for (QPushButton* b : d->findChildren<QPushButton*>()) {
      if (b->text() == "Rename") {
        ok = b;
      }
    }
    for (const char* name : {"Alpha", "", "   ", "a<b", "con", "nul.txt", "BETA",
                             "alpha", "  Delta  "}) {
      edit->setText(name);
      errors << error->text();
      enabled << ok->isEnabled();
    }
    click(d, "Cancel");
  });
  r.dialog->rename();
  CHECK(enabled == QList<bool>({false, false, false, false, false, false, false, true,
                                true}));
  CHECK(errors.value(3).contains("valid folder name"));
  CHECK(errors.value(4).contains("valid folder name"));
  CHECK(errors.value(6).contains("already exists"));
  CHECK(QFileInfo::exists(alpha));

  // renamed: the folder moves, the paths and everything about it follow
  r.answerName("  Delta ", "Rename");
  r.dialog->rename();
  const QString delta = Rig::global("Delta");
  CHECK(!QFileInfo::exists(alpha));
  CHECK(QFileInfo::exists(delta + "/mods/A/plugin.esp"));
  CHECK(clean(Rig::ini(delta, "Settings/download_directory")) == clean(delta + "/dl"));
  CHECK(clean(Rig::ini(delta, "Settings/mod_directory")) == clean(delta + "/mods"));
  CHECK(clean(Rig::ini(delta, "gamePath")) == clean(g_root + "/game"));
  CHECK(Rig::group("Delta") == "Mine" && Rig::notes("Delta") == "note");
  CHECK(Rig::group("Alpha").isEmpty() && Rig::notes("Alpha").isEmpty());
  CHECK(Rig::shortcuts().size() == 1 && Rig::shortcuts().value(0).contains("Delta"));
  CHECK(r.selected() == "Delta");
  CHECK(r.rows().contains("Delta") && !r.rows().contains("Alpha"));

  // only the case
  r.answerName("delta", "Rename");
  r.dialog->rename();
  CHECK(QDir(g_app + "/GlobalInstances").entryList(QDir::Dirs).contains("delta"));

  // a file held open inside: nothing moves
  {
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(Rig::global("delta") + "/mods/A/plugin.esp")
            .toStdWString()
            .c_str(),
        GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    r.driver.clear();
    r.answerName("Epsilon", "Rename");
    r.dialog->rename();
    ::CloseHandle(held);
    CHECK(r.driver.saw("Failed to rename"));
    CHECK(QFileInfo::exists(Rig::global("delta") + "/ModOrganizer.ini"));
    CHECK(!QFileInfo::exists(Rig::global("Epsilon")));
    CHECK(Rig::group("delta") == "Mine");
  }

  // another instance uses a folder inside it: asked first
  Rig u;
  u.make(Rig::global("Beta"),
         "download_directory=" + Rig::global("Alpha") + "/downloads");
  u.open();
  u.choose("Alpha");
  u.answerName("Omega", "Rename");
  u.driver.answers = {QMessageBox::No};
  u.dialog->rename();
  CHECK(u.driver.saw("These instances use folders of this one: Beta"));
  CHECK(QFileInfo::exists(Rig::global("Alpha")));
  u.answerName("Omega", "Rename");
  u.driver.answers = {QMessageBox::Yes};
  u.dialog->rename();
  CHECK(QFileInfo::exists(Rig::global("Omega") + "/ModOrganizer.ini"));

  // a settings file that can't be updated is said
  Rig w;
  w.open();
  w.choose("Alpha");
  const QString ini = Rig::global("Alpha") + "/ModOrganizer.ini";
  QFile::setPermissions(ini, QFile::ReadOwner | QFile::ReadUser);
  w.answerName("Locked", "Rename");
  w.dialog->rename();
  CHECK(w.driver.saw("its settings file could not be updated"));
  QFile::setPermissions(Rig::global("Locked") + "/ModOrganizer.ini",
                        QFile::ReadOwner | QFile::WriteOwner);
}

// ---- duplicating

void duplicating()
{
  Rig r;
  const QString alpha  = Rig::global("Alpha");
  const QString shared = g_root + "/shared/Downloads";
  r.make(alpha, "download_directory=" + shared + "\nmod_directory=" + alpha +
                    "/mods\noverwrite_directory=" + alpha + "/overwrite");
  kit::write(alpha + "/nolvus-transfer.jsonl", "{}");
  kit::write(shared + "/archive.7z", "zip");
  GlobalSettings::setInstanceValue("InstanceNotes", "Alpha", "note");
  r.open();
  r.choose("Alpha");

  r.answer("Cancel");
  r.button("duplicateInstance")->click();
  // what is copied and what stays shared is said
  CHECK(r.driver.saw("copies of: Settings, Profiles, Mods, Overwrite."));
  CHECK(r.driver.saw("Downloads: " + QDir::toNativeSeparators(shared)));
  CHECK(!QFileInfo::exists(Rig::global("Alpha copy")));

  r.driver.clear();
  // A different storage type may already have the proposed name. The
  // portable one sorts ahead of the global one but is not the copy.
  r.make(Rig::portable("Copied"));
  auto* search = r.dialog->findChild<QLineEdit*>("instanceFilter");
  search->setText("Alpha");
  r.answerName("Copied", "Duplicate");
  r.button("duplicateInstance")->click();
  const QString copy = Rig::global("Copied");
  CHECK(QFileInfo::exists(copy + "/mods/A/plugin.esp"));
  CHECK(QFileInfo::exists(alpha + "/mods/A/plugin.esp"));
  CHECK(clean(Rig::ini(copy, "Settings/mod_directory")) == clean(copy + "/mods"));
  CHECK(clean(Rig::ini(copy, "Settings/download_directory")) == clean(shared));
  CHECK(clean(Rig::ini(alpha, "Settings/mod_directory")) == clean(alpha + "/mods"));
  // the transfer record would undo the original's transfer
  CHECK(!QFileInfo::exists(copy + "/nolvus-transfer.jsonl"));
  CHECK(QFileInfo::exists(alpha + "/nolvus-transfer.jsonl"));
  CHECK(Rig::notes("Copied") == "note" && Rig::notes("Alpha") == "note");
  CHECK(r.selected() == "Copied");
  CHECK(search->text().isEmpty());
  CHECK(clean(r.list()->currentIndex().data(Qt::ToolTipRole).toString()) == clean(copy));
  CHECK(!r.list()->isRowHidden(r.list()->currentIndex().row()));

  // profiles kept outside the instance folder: the copy gets its own, also when an old
  // profiles folder was left in the instance (which came along with the copy)
  for (const bool leftover : {false, true}) {
    Rig p;
    const QString profiles = g_root + "/shared/Profiles";
    p.make(Rig::global("Alpha"), "profiles_directory=" + profiles);
    if (!leftover) {
      QDir(Rig::global("Alpha") + "/profiles").removeRecursively();
    }
    kit::write(profiles + "/Main/modlist.txt", "+A\r\n");
    p.open();
    p.choose("Alpha");
    p.answerName("Own", "Duplicate");
    p.button("duplicateInstance")->click();
    const QString own = Rig::global("Own");
    CHECK(QFileInfo::exists(own + "/profiles/Main/modlist.txt"));
    CHECK(clean(Rig::ini(own, "Settings/profiles_directory")) ==
          clean(own + "/profiles"));
    CHECK(clean(Rig::ini(Rig::global("Alpha"), "Settings/profiles_directory")) ==
          clean(profiles));
    CHECK(QFileInfo::exists(profiles + "/Main/modlist.txt"));
    CHECK(QFileInfo::exists(own + "/profiles-old/Default/modlist.txt") == leftover);
    CHECK(p.driver.texts.filter("shares its mod lists").isEmpty());
  }
}

// ---- what a failed or cancelled duplicate leaves

void duplicatingFailures()
{
  // cancelled in Windows' copy window: nothing said, what was copied is listed
  Rig r;
  const QString alpha = Rig::global("Alpha");
  GlobalSettings::setInstanceValue("InstanceNotes", "Alpha", "note");
  r.open();
  r.choose("Alpha");
  g_copyErrors = {ERROR_CANCELLED};
  r.answerName("Half", "Duplicate");
  r.dialog->duplicateInstance();
  CHECK(!r.driver.saw("could not be copied"));
  CHECK(r.rows().contains("Half"));
  CHECK(Rig::notes("Half").isEmpty() && Rig::notes("Alpha") == "note");

  // a copy that fails is said, and the original is as it was
  r.driver.clear();
  const QByteArray before = kit::read(alpha + "/ModOrganizer.ini");
  r.choose("Alpha");
  g_copyErrors = {ERROR_DISK_FULL};
  r.answerName("Full", "Duplicate");
  r.dialog->duplicateInstance();
  CHECK(r.driver.saw("The instance could not be copied"));
  CHECK(kit::read(alpha + "/ModOrganizer.ini") == before);
  CHECK(QFileInfo::exists(alpha + "/mods/A/plugin.esp"));
  CHECK(Rig::notes("Full").isEmpty());

  // a settings file the copy can't update: said, the original untouched
  Rig w;
  w.make(Rig::global("Alpha"), "mod_directory=" + Rig::global("Alpha") + "/mods");
  w.open();
  w.choose("Alpha");
  const QString ini = Rig::global("Alpha") + "/ModOrganizer.ini";
  QFile::setPermissions(ini, QFile::ReadOwner | QFile::ReadUser);
  w.answerName("Stuck", "Duplicate");
  w.dialog->duplicateInstance();
  CHECK(w.driver.saw("the copy's settings file could not be updated"));
  CHECK(clean(Rig::ini(Rig::global("Alpha"), "Settings/mod_directory")) ==
        clean(Rig::global("Alpha") + "/mods"));
  QFile::setPermissions(ini, QFile::ReadOwner | QFile::WriteOwner);
  QFile::setPermissions(Rig::global("Stuck") + "/ModOrganizer.ini",
                        QFile::ReadOwner | QFile::WriteOwner);

  // profiles elsewhere that can't be copied: said; the copy keeps using the original's,
  // and an older leftover folder is not overwritten
  Rig p;
  const QString profiles = g_root + "/shared/Profiles";
  p.make(Rig::global("Alpha"), "profiles_directory=" + profiles);
  kit::write(Rig::global("Alpha") + "/profiles-old/Kept/modlist.txt", "+K\r\n");
  kit::write(profiles + "/Main/modlist.txt", "+A\r\n");
  p.open();
  p.choose("Alpha");
  g_copyErrors = {0, ERROR_ACCESS_DENIED};
  p.answerName("Shared", "Duplicate");
  p.dialog->duplicateInstance();
  const QString copy = Rig::global("Shared");
  CHECK(p.driver.saw("shares its mod lists with the original"));
  CHECK(clean(Rig::ini(copy, "Settings/profiles_directory")) == clean(profiles));
  CHECK(kit::read(profiles + "/Main/modlist.txt") == "+A\r\n");
  CHECK(kit::read(copy + "/profiles-old/Kept/modlist.txt") == "+K\r\n");
  CHECK(QFileInfo::exists(copy + "/profiles-old2/Default/modlist.txt"));
}

// ---- Nolvus from the window: opening a list, transferring it and giving it back

// a Nolvus folder with one list, which the window finds
QString makeNolvus()
{
  const QString root = g_root + "/nolvuslist";
  QDir(root).removeRecursively();
  const QString inst = root + "/Instances/Awakening";
  kit::write(inst + "/MODS/mods/ModA/a.txt", "aaaa");
  kit::write(inst + "/MODS/overwrite/ow.txt", "ow");
  kit::write(inst + "/MODS/profiles/Default/modlist.txt", "+ModA\r\n");
  kit::write(inst + "/MODS/profiles/Default/saves/a.ess", "save");
  kit::write(inst + "/STOCK GAME/fake.exe", "exe");
  kit::write(inst + "/MO2/ModOrganizer.ini",
             QString("[General]\ngameName=Fake Game\ngamePath=@ByteArray(%1/STOCK GAME)\n"
                     "selected_profile=@ByteArray(Default)\n")
                 .arg(inst)
                 .toUtf8());
  GlobalSettings::setValue("Nolvus/defaultRoot", root);
  GlobalSettings::setValue("Nolvus/roots", QVariant());
  return root;
}

// the transfer wizard: picks a way, waits for the sizes and presses Transfer
void answerWizard(Rig& r, int mode)
{
  auto action = std::make_shared<std::function<void(QDialog*)>>();
  auto tries  = std::make_shared<int>(0);
  Driver* driver = &r.driver;
  std::weak_ptr<std::function<void(QDialog*)>> again = action;
  *action = [driver, mode, tries, again](QDialog* d) {
    auto* radio = d->findChild<QRadioButton*>(QString("nolvusTransferMode%1").arg(mode));
    if (radio && !radio->isChecked()) {
      radio->click();
    }
    for (QPushButton* b : d->findChildren<QPushButton*>()) {
      if (b->text() == "Transfer") {
        if (b->isEnabled()) {
          b->click();
        } else if (auto self = again.lock(); self && ++*tries < 1000) {
          driver->dialogs.push_front([self](QDialog* next) {
            (*self)(next);
          });
        } else {
          d->reject();
        }
        return;
      }
    }
    d->reject();
  };
  r.driver.dialogs.push_back([action](QDialog* d) {
    (*action)(d);
  });
}

// the buttons of the Nolvus card with that text (the rows it replaced are deleted later)
QPushButton* named(QWidget* w, const QString& text)
{
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  for (QPushButton* b : w->findChildren<QPushButton*>()) {
    if (b->text() == text) {
      return b;
    }
  }
  return nullptr;
}

// a file held open so that nothing can move or read it
HANDLE hold(const QString& path)
{
  return ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                       GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                       nullptr);
}

void nolvusOpening()
{
  Rig r;
  // the settings of the instance in use: opening another one asks first
  Settings current(Rig::global("Beta") + "/ModOrganizer.ini", true);
  const QString root = makeNolvus();
  const QString inst = root + "/Instances/Awakening";
  r.open();
  QPushButton* open = named(r.dialog.get(), "Open in MO2 Revamped…");
  CHECK(open != nullptr);
  if (!open) {
    return;
  }

  // cancelled: nothing is made
  r.answer("Cancel");
  open->click();
  CHECK(r.driver.names.contains("NolvusLinkDialog"));
  CHECK(!QFileInfo::exists(Rig::portable("Awakening")));

  // a profile that can't be read: said, nothing left half made
  {
    HANDLE held = hold(inst + "/MODS/profiles/Default/modlist.txt");
    r.driver.clear();
    r.answer("Make the instance");
    r.dialog->openNolvus(0);
    ::CloseHandle(held);
    CHECK(r.driver.saw("The instance couldn't be made"));
    CHECK(!QFileInfo::exists(Rig::portable("Awakening")));
  }

  // made, selected, and the switch offered; Nolvus' own files stay
  r.driver.clear();
  r.answer("Make the instance");
  r.answer("Cancel");  // the restart
  r.dialog->openNolvus(0);
  CHECK(r.driver.names.size() == 2);
  CHECK(QFileInfo::exists(Rig::portable("Awakening") + "/profiles/Default/modlist.txt"));
  CHECK(r.selected() == "Awakening");
  CHECK(g_exits == 0);
  CHECK(kit::read(inst + "/MODS/profiles/Default/modlist.txt") == "+ModA\r\n");
  // it has an instance now: no longer offered, and the folder search says so
  g_picked = inst;  // an instance's own folder leads to the same place
  r.driver.clear();
  r.view("Find Nolvus instances in a folder…");
  CHECK(r.driver.saw("already have an instance"));

  // its profiles copied again: the saves stay, the old copy is kept
  const QString profiles = Rig::portable("Awakening") + "/profiles";
  kit::write(profiles + "/Default/saves/mine.ess", "mine");
  kit::write(inst + "/MODS/profiles/Default/modlist.txt", "+ModB\r\n");
  r.choose("Awakening");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Ok};
  r.dialog->copyNolvusProfilesAgain();
  CHECK(r.driver.texts.size() == 1);
  CHECK(kit::read(profiles + "/Default/modlist.txt") == "+ModB\r\n");
  CHECK(kit::read(profiles + "/Default/saves/mine.ess") == "mine");
  CHECK(QDir(Rig::portable("Awakening"))
            .entryList({"profiles-backup-*"}, QDir::Dirs)
            .size() == 1);

  // the linked instance transferred in place: cancelled first, then done
  const QByteArray linked = kit::read(Rig::portable("Awakening") + "/ModOrganizer.ini");
  r.driver.clear();
  r.answer("Cancel");
  r.dialog->transferSelectedNolvus();
  CHECK(r.driver.names == QStringList({"NolvusTransferDialog"}));
  CHECK(kit::read(Rig::portable("Awakening") + "/ModOrganizer.ini") == linked);
  r.driver.clear();
  answerWizard(r, 2);
  r.dialog->transferSelectedNolvus();
  CHECK(r.driver.saw("is now a normal instance"));
  CHECK(Nolvus::readLink(Rig::portable("Awakening") + "/ModOrganizer.ini").transferred);
  CHECK(QFileInfo::exists(inst + "/MODS/mods/ModA/a.txt"));
}

void nolvusMoving()
{
  Rig r;
  // the settings of the instance in use: opening another one asks first
  Settings current(Rig::global("Beta") + "/ModOrganizer.ini", true);
  const QString root = makeNolvus();
  const QString inst = root + "/Instances/Awakening";
  r.open();
  QPushButton* transfer = named(r.dialog.get(), "Transfer to MO2 Revamped…");
  CHECK(transfer != nullptr);
  if (!transfer) {
    return;
  }
  r.answer("Cancel");
  transfer->click();
  CHECK(r.driver.names.contains("NolvusTransferDialog"));
  CHECK(QFileInfo::exists(inst + "/MODS/mods/ModA/a.txt"));
  CHECK(!QFileInfo::exists(Rig::portable("Awakening")));

  r.driver.clear();
  answerWizard(r, 0);
  r.answer("Cancel");  // the restart
  r.dialog->transferNolvus(0);
  const QString dir = Rig::portable("Awakening");
  CHECK(r.driver.saw("is now a normal instance"));
  CHECK(QFileInfo::exists(dir + "/mods/ModA/a.txt"));
  CHECK(!QFileInfo::exists(inst + "/MODS/mods/ModA/a.txt"));
  CHECK(r.selected() == "Awakening");

  // deleting it says what that takes with it
  bool warned = false;
  r.driver.dialogs.push_back([&](QDialog* d) {
    for (QLabel* l : d->findChildren<QLabel*>()) {
      warned = warned || l->text().contains("moved out of Nolvus");
    }
    click(d, "Cancel");
  });
  r.dialog->deleteInstance();
  CHECK(warned && g_removals.empty());

  // renamed: the transfer's record follows, so it can still be undone
  r.driver.clear();
  r.answerName("Mine", "Rename");
  r.dialog->rename();
  const QString mine = Rig::portable("Mine");
  CHECK(QFileInfo::exists(mine + "/mods/ModA/a.txt"));
  CHECK(!kit::read(mine + "/nolvus-transfer.jsonl").contains("PortableInstances/Awakening"));

  r.menuOn("Mine");
  CHECK(r.driver.menuEntries.contains("Undo the Nolvus transfer…"));
  r.choose("Mine");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Cancel};
  r.dialog->undoNolvusTransfer();
  CHECK(QFileInfo::exists(mine + "/mods/ModA/a.txt"));

  // a file in use: said, and it can be tried again
  {
    HANDLE held = hold(mine + "/mods/ModA/a.txt");
    r.driver.clear();
    r.driver.answers = {QMessageBox::Ok, QMessageBox::Ok};
    r.dialog->undoNolvusTransfer();
    ::CloseHandle(held);
    CHECK(r.driver.saw("Some things couldn't be put back"));
    CHECK(QFileInfo::exists(mine + "/mods/ModA/a.txt"));
  }
  r.choose("Mine");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Ok};
  r.dialog->undoNolvusTransfer();
  CHECK(kit::read(inst + "/MODS/mods/ModA/a.txt") == "aaaa");
  CHECK(kit::read(inst + "/MODS/profiles/Default/saves/a.ess") == "save");
  CHECK(!r.rows().contains("Mine"));
}

// a copy that took the archives along, undone: what it copied stays, and is named
void nolvusCopyUndone()
{
  Rig r;
  Settings current(Rig::global("Beta") + "/ModOrganizer.ini", true);
  const QString root = makeNolvus();
  kit::write(root + "/Instances/ARCHIVE/One.7z", "one");
  const auto found = Nolvus::findInstances(root);
  CHECK(found.size() == 1);
  Nolvus::TransferSource source;
  source.info = found.at(0);
  Nolvus::TransferOptions options;
  options.archives = Nolvus::TransferOptions::Archives::Move;
  Nolvus::TransferProgress progress;
  Nolvus::runTransfer(source, options, progress);
  CHECK(!progress.failed);
  const QString dir = Rig::portable("Awakening");
  r.open();
  r.choose("Awakening");
  r.driver.clear();
  r.driver.answers = {QMessageBox::Ok, QMessageBox::Ok};
  r.dialog->undoNolvusTransfer();
  CHECK(r.driver.saw("no instance uses them"));
  CHECK(r.driver.saw(QDir::toNativeSeparators(dir + "/mods")));
  CHECK(kit::read(root + "/Instances/ARCHIVE/One.7z") == "one");
  CHECK(QFileInfo::exists(dir + "/mods/ModA/a.txt"));
  CHECK(!r.rows().contains("Awakening"));
}

void nolvusCutOff()
{
  Rig r;
  // the settings of the instance in use: opening another one asks first
  Settings current(Rig::global("Beta") + "/ModOrganizer.ini", true);
  const QString root = makeNolvus();
  const QString inst = root + "/Instances/Awakening";
  r.open();
  answerWizard(r, 0);
  r.answer("Cancel");
  r.dialog->transferNolvus(0);
  const QString dir = Rig::portable("Awakening");
  CHECK(QFileInfo::exists(dir + "/mods/ModA/a.txt"));

  // as if MO2 had closed before it ended: no settings yet, the record unfinished
  const QByteArray record = kit::read(dir + "/nolvus-transfer.jsonl");
  QByteArray cut;
  for (const QByteArray& line : record.split('\n')) {
    if (!line.isEmpty() && !line.contains("\"finished\"")) {
      cut += line + "\n";
    }
  }
  kit::write(dir + "/nolvus-transfer.jsonl", cut);
  QFile::remove(dir + "/ModOrganizer.ini");

  r.dialog.reset();
  r.open();
  QPushButton* back = named(r.dialog.get(), "Put everything back…");
  CHECK(back != nullptr);
  if (!back) {
    return;
  }
  r.driver.clear();
  r.driver.answers = {QMessageBox::Cancel};
  back->click();
  CHECK(QFileInfo::exists(dir + "/mods/ModA/a.txt"));

  // a file in use: said; the button stays for another try
  {
    HANDLE held = hold(dir + "/mods/ModA/a.txt");
    r.driver.clear();
    r.driver.answers = {QMessageBox::Ok, QMessageBox::Ok};
    back->click();
    ::CloseHandle(held);
    CHECK(r.driver.texts.size() == 2);
    CHECK(QFileInfo::exists(dir + "/mods/ModA/a.txt"));
  }
  back = named(r.dialog.get(), "Put everything back…");
  CHECK(back != nullptr);
  if (back) {
    r.driver.clear();
    r.driver.answers = {QMessageBox::Ok};
    back->click();
  }
  CHECK(kit::read(inst + "/MODS/mods/ModA/a.txt") == "aaaa");
  CHECK(!QFileInfo::exists(dir + "/mods/ModA/a.txt"));
}

// ---- opening another instance

void switching()
{
  Rig r;
  Settings current(Rig::global("Beta") + "/ModOrganizer.ini", true);
  current.interface().setShowChangeGameConfirmation(true);
  r.open();
  r.choose("Alpha");
  r.answer("Cancel");
  r.button("switchToInstance")->click();
  CHECK(r.driver.titles.contains("Restart to open Alpha?"));
  CHECK(g_exits == 0 && r.dialog->isVisible());
  // MO2 refuses to close: the current instance doesn't change
  g_exitAllowed = false;
  r.answer("Restart");
  r.button("switchToInstance")->click();
  CHECK(g_exits == 1 && r.dialog->isVisible());
  CHECK(InstanceManager::singleton().currentInstance()->displayName() == "Beta");
  g_exitAllowed = true;
  r.driver.dialogs.push_back([](QDialog* d) {
    d->findChild<QCheckBox*>("switchInstanceDontAsk")->setChecked(true);
    click(d, "Restart");
  });
  r.button("switchToInstance")->click();
  CHECK(g_exits == 2 && !r.dialog->isVisible());
  CHECK(InstanceManager::singleton().currentInstance()->displayName() == "Alpha");
  CHECK(!current.interface().showChangeGameConfirmation());

  // not asked again
  r.driver.clear();
  r.open();
  r.choose("Gamma");
  r.button("switchToInstance")->click();
  CHECK(r.driver.titles.isEmpty() && g_exits == 3);
  // the current one just closes the window
  r.open();
  r.dialog->openSelectedInstance();
  CHECK(g_exits == 3 && r.dialog->result() == QDialog::Accepted);
  // its settings gone since the list was filled: said, and listed anew
  r.open();
  r.choose("Alpha");
  QFile::remove(Rig::global("Alpha") + "/ModOrganizer.ini");
  r.dialog->openSelectedInstance();
  CHECK(r.driver.saw("no longer exists"));
  CHECK(g_exits == 3 && r.dialog->isVisible());

  // at startup nothing restarts
  Rig s;
  s.open();
  s.dialog->setRestartOnSelect(false);
  s.choose("Beta");
  CHECK(s.button("switchToInstance")->text() == "Open");
  s.choose("Alpha");
  current.interface().setShowChangeGameConfirmation(false);
  s.button("switchToInstance")->click();
  CHECK(g_exits == 0 &&
        InstanceManager::singleton().currentInstance()->displayName() == "Alpha");
}

// ---- groups, notes, search, order, the menus and new instances

void organizing()
{
  Rig r;
  r.open();
  r.choose("Alpha");
  r.answer("Cancel");
  r.dialog->changeGroup();
  CHECK(Rig::group("Alpha").isEmpty());
  r.driver.dialogs.push_back([](QDialog* d) {
    d->findChild<QComboBox*>("instanceGroupCombo")->setCurrentText("Mods");
    click(d, "Move");
  });
  r.dialog->changeGroup();
  CHECK(Rig::group("Alpha") == "Mods");
  CHECK(r.rows() ==
        QStringList({"Mods (1)", "Alpha", "No group (2)", "Beta", "Gamma"}));
  CHECK(r.selected() == "Alpha");

  r.answer("Cancel");
  r.dialog->editNotes();
  r.driver.dialogs.push_back([](QDialog* d) {
    d->findChild<QPlainTextEdit*>("instanceNotesEdit")->setPlainText("first run\nhard");
    click(d, "Save");
  });
  r.dialog->editNotes();
  CHECK(Rig::notes("Alpha") == "first run\nhard");
  CHECK(r.value("first run hard"));

  // the search looks at names, captions and notes, and hides empty headings
  auto* filter = r.dialog->findChild<QLineEdit*>("instanceFilter");
  filter->setText("hard");
  CHECK(r.rows() == QStringList({"Mods (1)", "Alpha"}));
  filter->setText("portable");
  CHECK(r.rows() == QStringList({"No group (2)", "Gamma"}));
  CHECK(r.selected().isEmpty());
  CHECK(!r.button("deleteInstance")->isEnabled());
  CHECK(!r.button("switchToInstance")->isEnabled());
  filter->clear();

  // a group's own menu
  r.menuOn("No group (2)");
  CHECK(r.driver.menuEntries.isEmpty());
  r.answer("Cancel");
  r.menuOn("Mods (1)", "Rename group…");
  r.driver.dialogs.push_back([](QDialog* d) {
    d->findChild<QLineEdit*>()->setText("Playing");
    click(d, "Rename");
  });
  r.menuOn("Mods (1)", "Rename group…");
  CHECK(Rig::group("Alpha") == "Playing");
  r.menuOn("Playing (1)", "Remove group");
  CHECK(Rig::group("Alpha").isEmpty() && QFileInfo::exists(Rig::global("Alpha")));

  r.view("Storage");
  CHECK(r.rows() == QStringList({"Global (2)", "Alpha", "Beta", "Portable (1)",
                                 "Gamma"}));
  r.driver.clear();
  r.menuOn("Global (2)");
  CHECK(r.driver.menuEntries.isEmpty());
  r.view("No groups");
  CHECK(r.rows() == QStringList({"Alpha", "Beta", "Gamma"}));
  CHECK(r.caption("Alpha") == "Global · Fake Game");
  QFile log(Rig::portable("Gamma") + "/ModOrganizer.ini");
  r.view("Last used");
  CHECK(r.rows().size() == 3);
  r.view("Name");
  r.view("Game");

  // an instance's menu acts on it
  r.menuOn("Alpha");
  for (const char* entry : {"Switch to this instance", "Rename…", "Duplicate…",
                            "Desktop shortcut", "Move to group…", "Edit notes…",
                            "Open folder/Mods", "Copy/Name", "Delete instance…"}) {
    CHECK(r.driver.menuEntries.contains(entry));
  }
  g_explored.clear();
  r.menuOn("Alpha", "Open folder/Mods");
  CHECK(g_explored.size() == 1 &&
        clean(g_explored.value(0)) == clean(Rig::global("Alpha") + "/mods"));
  r.menuOn("Alpha", "Copy/Folder path");
  CHECK(clean(QGuiApplication::clipboard()->text()) == clean(Rig::global("Alpha")));
  r.menuOn("Alpha", "Desktop shortcut");
  CHECK(Rig::shortcuts().size() == 1);
  r.menuOn("Alpha", "Remove desktop shortcut");
  CHECK(Rig::shortcuts().isEmpty());
  r.menuOn("Beta");
  CHECK(r.driver.disabled.contains("Rename…") &&
        r.driver.disabled.contains("Delete instance…"));
  emit r.list()->customContextMenuRequested(
      QPoint(5, r.list()->viewport()->height() - 3));

  // keys act on the selection, only when its button could
  r.choose("Beta");
  r.driver.clear();
  // a closed menu or window leaves offscreen with no active window, which the keys need
  const auto press = [&](Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
    r.dialog->activateWindow();
    CHECK(QTest::qWaitForWindowActive(r.dialog.get()));
    r.list()->setFocus();
    QTest::keyClick(r.list(), key, modifiers);
    QTest::qWait(50);
  };
  press(Qt::Key_Delete);
  press(Qt::Key_F2);
  CHECK(r.driver.titles.isEmpty());
  r.choose("Alpha");
  press(Qt::Key_Delete);
  CHECK(r.driver.names.contains("DeleteInstanceDialog") && g_removals.empty());
  press(Qt::Key_F2);
  press(Qt::Key_D, Qt::ControlModifier);
  CHECK(r.driver.names.count("InstanceNameDialog") == 2);
  press(Qt::Key_F, Qt::ControlModifier);
  CHECK(filter->hasFocus());

  // help
  r.driver.clear();
  for (QToolButton* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->text() == "What is an instance?") {
      b->click();
    }
  }
  CHECK(r.driver.titles == QStringList({"What is an instance?"}));

  // the wizard: cancelled, then one made and selected, then one that restarts
  r.button("createNew")->click();
  CHECK(g_wizard.opened == 1 && r.rows().size() >= 3);
  g_wizard.accept   = true;
  g_wizard.dataPath = Rig::global("Wizard");
  r.button("createNew")->click();
  CHECK(r.selected() == "Wizard");
  g_wizard.switches = true;
  r.button("createNew")->click();
  CHECK(!r.dialog->isVisible());

  // another folder of Nolvus
  Rig n;
  n.open();
  n.view("Find Nolvus instances in a folder…");
  g_picked = g_root + "/shared";
  n.view("Find Nolvus instances in a folder…");
  CHECK(n.driver.saw("No Nolvus instance was found"));
}

#include "instancedialog_more.inc"
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  // the desktop shortcuts need COM, which only Windows' own platform starts by itself
  const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Q_UNUSED(com);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("instancedialog_test");
  g_root    = kit::scratch("instancedialog");
  g_app     = g_root + "/app";
  g_desktop = g_root + "/desktop";
  QDir().mkpath(g_app);
  kit::write(g_app + "/portable.txt", "x");
  InstanceManager::setApplicationDirectory(g_app);
  GlobalSettings::setApplicationDirectory(g_app);
  env::setShortcutFolders(
      [] {
        return g_desktop;
      },
      [] {
        return g_root + "/startmenu";
      });
  Driver driver;
  g_driver = &driver;

  const std::pair<const char*, void (*)()> parts[] = {
      {"listing", listing},
      {"deleting", deleting},
      {"deletingShared", deletingShared},
      {"deletingNolvus", deletingNolvus},
      {"renaming", renaming},
      {"duplicating", duplicating},
      {"duplicatingFailures", duplicatingFailures},
      {"nolvusOpening", nolvusOpening},
      {"nolvusMoving", nolvusMoving},
      {"nolvusCopyUndone", nolvusCopyUndone},
      {"nolvusCutOff", nolvusCutOff},
      {"switching", switching},
      {"organizing", organizing},
      {"lastUse", lastUse},
      {"goneOutside", goneOutside},
      {"badSettings", badSettings},
      {"lockedThings", lockedThings},
      {"smallThings", smallThings},
      {"sizeScans", sizeScans},
      {"eldenRingSetup", eldenRingSetup},
      {"quickVersion", quickVersion}};
  const QByteArray only = qgetenv("MO2R_ID_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  env::setShortcutFolders({}, {});
  return kit::finish("instancedialog_test");
}
