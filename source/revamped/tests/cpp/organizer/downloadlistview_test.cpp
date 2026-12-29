// MO2 Revamped: tests for downloadlistview.cpp (not shipped), the downloads panel: what its menus
// offer for each kind of download and what they ask the download manager to do, the keys, the
// double-click, deleting and hiding many at once, the categories and moving downloads into them by
// dragging. The real model, groups and settings on folders in the temp folder, behind a search
// proxy as in the program; the download manager and the core are stand-ins (downloadlist_fakes.h,
// force-included by coverage.ps1), so nothing is deleted. downloadlistview.cpp is part of this
// source: Explorer is a stand-in.
// Build and run: coverage.ps1 -Only organizer -OnlyTests downloadlistview_test
#include "downloadlistview.h"

#include "downloaddrop.h"
#include "downloadgroups.h"
#include "downloadlist.h"
#include "fluenticons.h"
#include "menuutils.h"
#include "modinfo_testgame.h"
#include "revampedtheme.h"
#include "settings.h"
#include "startupdiagnostics.h"
#include "reachprivate.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "usertheme.h"

#include <report.h>
#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QDrag>
#include <QFontDatabase>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QTest>
#include <QWidgetAction>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

namespace
{
QStringList g_explored;
}

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

// a drag Windows runs: what is dragged is kept, and it ends at once (a real one would
// wait for the mouse)
namespace
{
QStringList g_dragged;
int g_drags = 0;
}  // namespace

class TestDrag : public QDrag
{
public:
  using QDrag::QDrag;
  Qt::DropAction exec(Qt::DropActions, Qt::DropAction wanted)
  {
    ++g_drags;
    g_dragged = QString::fromUtf8(mimeData()->data(DownloadList::namesMimeType()))
                    .split('\n', Qt::SkipEmptyParts);
    return wanted;
  }
};

#define shell testshell
#define QDrag TestDrag
#include "downloadlistview.cpp"
#undef QDrag
#undef shell

struct StartDrag
{
  using type = void (DownloadListView::*)(Qt::DropActions);
  friend type reach(StartDrag);
};
template struct Reach<StartDrag, &DownloadListView::startDrag>;
struct SelectedArchives
{
  using type = QStringList (DownloadListView::*)() const;
  friend type reach(SelectedArchives);
};
template struct Reach<SelectedArchives, &DownloadListView::selectedArchives>;

namespace
{
QString g_root;
Settings* g_settings = nullptr;
int g_instances      = 0;

using State = DownloadManager::DownloadState;

std::shared_ptr<ModRepositoryFileInfo> info(int modId)
{
  auto result        = std::make_shared<ModRepositoryFileInfo>();
  result->modID      = modId;
  result->fileID     = modId * 10;
  result->modName    = QString("Mod %1").arg(modId);
  result->repository = "Nexus";
  result->gameName   = "Skyrim SE";
  return result;
}

// answers the windows: dialogs by the text of a button, the name prompt by a queued name, and
// menus by the path of an entry ("Delete downloads/All…")
class Driver : public QObject
{
public:
  std::deque<QString> buttons;
  // for a name prompt: a null string cancels
  std::deque<QString> names;
  std::deque<QString> menu;
  // run when the next menu or dialog is open, before it is answered
  std::function<void()> whileOpen;
  QStringList menuEntries;
  QStringList checked;
  QStringList texts;
  QStringList offered;
  int dialogs = 0;
  int menus   = 0;
  // the header menu: the boxes to flip
  QStringList flip;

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
    buttons.clear();
    names.clear();
    menu.clear();
    menuEntries.clear();
    checked.clear();
    texts.clear();
    offered.clear();
    flip.clear();
    whileOpen = nullptr;
    dialogs = menus = 0;
  }

  bool saw(const QString& part) const { return texts.join("\n").contains(part); }

private:
  void run()
  {
    if (whileOpen) {
      auto f    = std::move(whileOpen);
      whileOpen = nullptr;
      f();
    }
  }

  void walk(QMenu* m, const QString& prefix, const QString& wanted, QAction*& target)
  {
    for (QAction* a : m->actions()) {
      if (a->isSeparator()) {
        continue;
      }
      const QString path = prefix + a->text();
      menuEntries << path;
      if (a->isChecked()) {
        checked << path;
      }
      if (path == wanted) {
        target = a;
      }
      if (a->menu() != nullptr) {
        walk(a->menu(), path + "/", wanted, target);
      }
    }
  }

  void tick()
  {
    QWidget* w = QApplication::activeModalWidget();
    if (w == nullptr) {
      auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (popup == nullptr) {
        return;
      }
      ++menus;
      run();
      menuEntries.clear();
      checked.clear();
      for (QAction* a : popup->actions()) {
        if (auto* wa = qobject_cast<QWidgetAction*>(a)) {
          if (auto* box = qobject_cast<QCheckBox*>(wa->defaultWidget())) {
            menuEntries << box->text();
            if (box->isChecked()) {
              checked << box->text();
            }
            if (flip.contains(box->text())) {
              box->toggle();
            }
          }
        }
      }
      const QString wanted = menu.empty() ? QString() : menu.front();
      if (!menu.empty()) {
        menu.pop_front();
      }
      QAction* target = nullptr;
      if (flip.isEmpty()) {
        walk(popup, {}, wanted, target);
      }
      popup->close();
      if (target != nullptr) {
        target->trigger();
      } else if (!wanted.isEmpty()) {
        std::printf("  no menu entry %s\n", qPrintable(wanted));
      }
      return;
    }
    ++dialogs;
    run();
    if (auto* input = qobject_cast<QInputDialog*>(w)) {
      texts << input->labelText();
      const QString name = names.empty() ? QString() : names.front();
      if (!names.empty()) {
        names.pop_front();
      }
      if (name.isNull()) {
        input->reject();
      } else {
        input->setTextValue(name);
        input->accept();
      }
      return;
    }
    for (QLabel* l : w->findChildren<QLabel*>()) {
      texts << l->text();
    }
    const QString wanted = buttons.empty() ? QString() : buttons.front();
    if (!buttons.empty()) {
      buttons.pop_front();
    }
    QAbstractButton* target = nullptr;
    for (QAbstractButton* b : w->findChildren<QAbstractButton*>()) {
      QString text = b->text();
      text.remove('&');
      offered << text;
      if (!wanted.isEmpty() && text.startsWith(wanted)) {
        target = b;
      }
    }
    if (auto* box = qobject_cast<QMessageBox*>(w)) {
      texts << box->text();
      if (target == nullptr) {
        target = box->defaultButton();
      }
    }
    if (target != nullptr) {
      target->click();
    } else {
      w->close();
    }
  }

  QTimer m_timer;
};

Driver* g_driver = nullptr;

// 0 ready, 1 installed, 2 uninstalled, 3 paused, 4 error, 5 downloading, 6 pausing, 7 of a
// read-only source, 8 ready and hidden; then one link still asking Nexus
void fill(DownloadManager& manager)
{
  const QDateTime base(QDate(2026, 1, 20), QTime(12, 0));
  const auto add = [&](const QString& name, State state, bool known = true) {
    DownloadManager::Download d;
    d.fileName = name;
    d.size     = 100;
    d.state    = state;
    d.time     = base.addDays(-static_cast<int>(manager.downloads.size()));
    if (known) {
      d.info = info(static_cast<int>(manager.downloads.size()) + 1);
    }
    manager.downloads.push_back(d);
  };
  add("ready.7z", State::STATE_READY);
  add("installed.7z", State::STATE_INSTALLED);
  add("uninstalled.7z", State::STATE_UNINSTALLED, false);
  add("paused.7z", State::STATE_PAUSED);
  add("error.7z", State::STATE_ERROR);
  add("running.7z", State::STATE_DOWNLOADING);
  add("pausing.7z", State::STATE_PAUSING);
  add("nolvus.7z", State::STATE_READY);
  manager.downloads.back().readOnly = true;
  add("hidden.7z", State::STATE_READY);
  manager.downloads.back().hidden = true;
  manager.pending                 = {{"skyrimse", 5, 6}};
}

struct Rig
{
  DownloadManager manager;
  OrganizerCore core;
  std::unique_ptr<DownloadList> list;
  std::unique_ptr<QSortFilterProxyModel> proxy;
  std::unique_ptr<DownloadListView> view;
  Driver& driver;
  QStringList asked;

  explicit Rig(bool grouped = false, bool filled = true) : driver(*g_driver)
  {
    driver.clear();
    g_explored.clear();
    kit::logLines().clear();
    // a fresh instance: no categories yet
    const QString instance = g_root + "/instance" + QString::number(++g_instances);
    QDir().mkpath(instance);
    g_settings->paths().setBase(instance);
    if (filled) {
      fill(manager);
    }
    core.manager    = &manager;
    core.m_settings = g_settings;
    list            = std::make_unique<DownloadList>(core);
    list->groups().setGrouped(grouped);
    proxy = std::make_unique<QSortFilterProxyModel>();
    proxy->setRecursiveFilteringEnabled(true);
    proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy->setSourceModel(list.get());
    view = std::make_unique<DownloadListView>();
    view->setModel(proxy.get());
    view->setManager(&manager);
    view->setItemDelegate(new DownloadProgressDelegate(&manager, view.get()));
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    view->setDragEnabled(true);
    view->setAcceptDrops(true);
    view->setGroupsModel(list.get());
    view->resize(700, 600);
    view->show();
    view->activateWindow();
    QApplication::processEvents();

    const auto note = [this](const QString& what) {
      return [this, what](int i) {
        asked << what + " " +
                     (i >= 0 && i < manager.numTotalDownloads() ? manager.getFileName(i)
                                                                : QString::number(i));
      };
    };
    using V = DownloadListView;
    QObject::connect(view.get(), &V::installDownload, note("install"));
    QObject::connect(view.get(), &V::installDownloads, [this](const QStringList& names) {
      asked << "installAll " + names.join(' ');
    });
    QObject::connect(view.get(), &V::queryInfoMd5, note("query"));
    QObject::connect(view.get(), &V::removeDownload, [this, note](int i, bool del) {
      note(del ? "delete" : "hide")(i);
    });
    QObject::connect(view.get(), &V::restoreDownload, note("restore"));
    QObject::connect(view.get(), &V::cancelDownload, note("cancel"));
    QObject::connect(view.get(), &V::pauseDownload, note("pause"));
    QObject::connect(view.get(), &V::resumeDownload, note("resume"));
    QObject::connect(view.get(), &V::visitOnNexus, note("visit"));
    QObject::connect(view.get(), &V::openFile, note("open"));
    QObject::connect(view.get(), &V::openMetaFile, note("meta"));
    QObject::connect(view.get(), &V::openInDownloadsFolder, note("folder"));
  }

  QModelIndex find(const QString& text, const QModelIndex& parent = {})
  {
    for (int row = 0; row < proxy->rowCount(parent); ++row) {
      const QModelIndex i = proxy->index(row, 0, parent);
      const int download  = view->downloadRow(i);
      if (download >= 0 && download < manager.numTotalDownloads() &&
          manager.getFileName(download) == text) {
        return i;
      }
      if (i.data(DownloadList::GroupNameRole).toString() == text) {
        return i;
      }
      const QModelIndex child = find(text, i);
      if (child.isValid()) {
        return child;
      }
    }
    return {};
  }

  QModelIndex pendingRow()
  {
    for (int row = 0; row < proxy->rowCount(); ++row) {
      const QModelIndex i = proxy->index(row, 0);
      if (view->downloadRow(i) >= manager.numTotalDownloads()) {
        return i;
      }
    }
    return {};
  }

  QPoint at(const QModelIndex& index)
  {
    view->scrollTo(index);
    QApplication::processEvents();
    return view->visualRect(index).center();
  }

  void select(const QStringList& names)
  {
    view->selectionModel()->clearSelection();
    bool first = true;
    for (const QString& name : names) {
      const QModelIndex i = find(name);
      if (first) {
        view->selectionModel()->setCurrentIndex(i, QItemSelectionModel::NoUpdate);
        first = false;
      }
      view->selectionModel()->select(
          i, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
  }

  void menuAt(const QModelIndex& index, const QString& choose = {})
  {
    if (!choose.isEmpty()) {
      driver.menu.push_back(choose);
    }
    const QPoint pos = index.isValid()
                           ? at(index)
                           : QPoint(5, view->viewport()->height() - 3);
    emit view->customContextMenuRequested(pos);
  }

  void menuOn(const QString& name, const QString& choose = {})
  {
    select({name});
    menuAt(find(name), choose);
  }

  void key(int k, const QString& name)
  {
    select({name});
    QTest::keyClick(view.get(), static_cast<Qt::Key>(k));
  }

  void mouse(QEvent::Type type, const QPoint& pos, Qt::MouseButton button,
             Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
  {
    QMouseEvent e(type, pos, view->viewport()->mapToGlobal(pos), button, buttons, modifiers);
    QApplication::sendEvent(view->viewport(), &e);
  }

  void click(const QPoint& pos)
  {
    mouse(QEvent::MouseButtonPress, pos, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, pos, Qt::LeftButton, Qt::NoButton);
  }

  QStringList downloadEntries()
  {
    // what the menu offered before the category and whole-list entries
    QStringList result;
    for (const QString& e : driver.menuEntries) {
      if (e.startsWith("Move ") || e == "New category…" || e == "Group by origin" ||
          e.startsWith("Rename category")) {
        break;
      }
      result << e;
    }
    return result;
  }

  QString category(const QString& file) { return list->groups().categoryOf(file); }
};

// ---- the menu of each kind of download

void menus()
{
  Rig r;
  r.menuOn("ready.7z");
  QStringList entries = r.downloadEntries();
  for (const char* e : {"Install", "Visit on Nexus", "Open", "Show in folder",
                        "Open meta file", "Hide"}) {
    CHECK(entries.contains(e));
  }
  CHECK(r.driver.menuEntries.contains("Delete..."));
  CHECK(r.driver.menuEntries.contains("Hide downloads/All…"));
  CHECK(!r.driver.menuEntries.contains("Un-hide all"));
  // Both IDs are known but the category is missing. Fetch only the
  // mod description, and keep the link to the page available.
  CHECK(entries.contains("Query info"));
  r.menuOn("ready.7z", "Query info");
  CHECK(r.manager.asked.contains("description 0"));
  r.manager.downloads.front().info->categoryID = 42;
  r.menuOn("ready.7z");
  CHECK(!r.downloadEntries().contains("Query info"));
  // what is not known on Nexus can be asked
  r.menuOn("uninstalled.7z");
  CHECK(r.downloadEntries().contains("Query info"));
  CHECK(!r.downloadEntries().contains("Visit on Nexus"));
  // a hidden one can come back
  r.menuOn("hidden.7z");
  CHECK(r.downloadEntries().contains("Un-hide"));
  CHECK(r.driver.menuEntries.contains("Un-hide all"));
  // a read-only source: neither deleted nor hidden
  r.menuOn("nolvus.7z");
  CHECK(r.downloadEntries().contains("Install"));
  CHECK(r.downloadEntries().contains("Visit on Nexus"));
  CHECK(!r.driver.menuEntries.contains("Delete..."));
  CHECK(!r.driver.menuEntries.contains("Hide"));
  CHECK(!r.downloadEntries().contains("Open meta file"));
  CHECK(!r.downloadEntries().contains("Query info"));
  // under way, stopped and stopping
  r.menuOn("running.7z");
  CHECK(r.downloadEntries() == QStringList({"Pause", "Cancel", "Show in folder"}));
  CHECK(!r.driver.menuEntries.contains("Delete..."));
  r.menuOn("paused.7z");
  CHECK(r.downloadEntries().contains("Resume"));
  CHECK(r.driver.menuEntries.contains("Delete..."));
  r.menuOn("error.7z");
  CHECK(r.driver.menuEntries.contains("Delete..."));
  r.menuOn("pausing.7z");
  CHECK(r.downloadEntries().contains("Resume"));
  CHECK(!r.driver.menuEntries.contains("Delete..."));
  // a link still asking Nexus can only be taken off
  r.view->selectionModel()->clearSelection();
  r.menuAt(r.pendingRow(), "Remove");
  CHECK(r.manager.removedPending.size() == 1);
  CHECK(!r.driver.menuEntries.contains("Delete..."));
  // empty space: the whole list only
  r.view->selectionModel()->clearSelection();
  r.menuAt({}, "Open downloads folder");
  CHECK(!r.driver.menuEntries.contains("Install"));
  CHECK(r.driver.menuEntries.contains("Delete downloads/All…"));
  CHECK(g_explored == QStringList({"C:/dl"}));
  CHECK(r.asked.isEmpty());

  // each command reaches the manager with the download clicked
  r.menuOn("ready.7z", "Install");
  r.menuOn("ready.7z", "Visit on Nexus");
  r.menuOn("ready.7z", "Open");
  r.menuOn("ready.7z", "Show in folder");
  r.menuOn("ready.7z", "Open meta file");
  r.menuOn("ready.7z", "Hide");
  r.menuOn("hidden.7z", "Un-hide");
  r.menuAt(r.find("hidden.7z"), "Un-hide all");
  r.menuOn("uninstalled.7z", "Query info");
  r.menuOn("running.7z", "Pause");
  r.menuOn("paused.7z", "Resume");
  r.menuOn("nolvus.7z", "Install");
  r.menuOn("nolvus.7z", "Visit on Nexus");
  r.menuOn("nolvus.7z", "Open");
  r.menuOn("nolvus.7z", "Show in folder");
  CHECK(r.asked ==
        QStringList({"install ready.7z", "visit ready.7z", "open ready.7z",
                     "folder ready.7z", "meta ready.7z", "hide ready.7z",
                     "restore hidden.7z", "restore -1", "query uninstalled.7z",
                     "pause running.7z", "resume paused.7z", "install nolvus.7z",
                     "visit nolvus.7z", "open nolvus.7z", "folder nolvus.7z"}));

  // the list is rebuilt while the menu is open: the command finds its file again, and does
  // nothing when it is gone
  r.asked.clear();
  r.driver.whileOpen = [&] {
    r.list->aboutToUpdate();
    std::swap(r.manager.downloads[0], r.manager.downloads[1]);
    r.list->update(-1);
  };
  r.menuOn("ready.7z", "Open");
  CHECK(r.asked == QStringList({"open ready.7z"}));
  r.asked.clear();
  r.driver.whileOpen = [&] {
    r.list->aboutToUpdate();
    r.manager.downloads.erase(r.manager.downloads.begin() +
                              r.manager.indexByName("ready.7z"));
    r.list->update(-1);
  };
  r.menuOn("ready.7z", "Open");
  CHECK(r.asked.isEmpty());
}

// ---- deleting and cancelling one download

void deletingOne()
{
  Rig r;
  r.driver.buttons = {"Cancel"};
  r.menuOn("ready.7z", "Delete...");
  CHECK(r.driver.saw("Are you sure you want to delete this download?"));
  CHECK(r.driver.saw("C:/dl/ready.7z"));
  CHECK(r.asked.isEmpty());
  r.driver.buttons = {"Move to the Recycle Bin"};
  r.menuOn("ready.7z", "Delete...");
  CHECK(r.asked == QStringList({"delete ready.7z"}));

  // the Delete key asks the same
  r.asked.clear();
  r.driver.clear();
  r.driver.buttons = {"Cancel"};
  r.key(Qt::Key_Delete, "installed.7z");
  CHECK(r.driver.dialogs == 1 && r.asked.isEmpty());
  r.driver.buttons = {"Move to the Recycle Bin"};
  r.key(Qt::Key_Delete, "paused.7z");
  CHECK(r.asked == QStringList({"delete paused.7z"}));
  r.asked.clear();
  r.driver.buttons = {"Move to the Recycle Bin"};
  r.key(Qt::Key_Delete, "error.7z");
  CHECK(r.asked == QStringList({"delete error.7z"}));
  // not while it is still pausing, and never an archive of a read-only source
  r.asked.clear();
  r.driver.clear();
  r.key(Qt::Key_Delete, "pausing.7z");
  CHECK(r.driver.dialogs == 0 && r.asked.isEmpty());
  r.key(Qt::Key_Delete, "nolvus.7z");
  CHECK(r.driver.dialogs == 0 && r.asked.isEmpty());
  // the current row taken out of the selection (Ctrl+click) isn't deleted
  r.driver.buttons = {"Move to the Recycle Bin"};
  r.select({"paused.7z", "error.7z"});
  r.view->selectionModel()->select(r.find("paused.7z"), QItemSelectionModel::Deselect |
                                                            QItemSelectionModel::Rows);
  CHECK(r.view->currentIndex().row() == r.find("paused.7z").row());
  QTest::keyClick(r.view.get(), Qt::Key_Delete);
  CHECK(r.driver.dialogs == 0 && r.asked.isEmpty());
  r.driver.clear();

  // the list changes while the question is open: the file asked about is the one deleted
  r.driver.buttons   = {"Move to the Recycle Bin"};
  r.driver.whileOpen = [&] {
    r.list->aboutToUpdate();
    std::swap(r.manager.downloads[0], r.manager.downloads[2]);
    r.list->update(-1);
  };
  r.key(Qt::Key_Delete, "ready.7z");
  CHECK(r.asked == QStringList({"delete ready.7z"}));
  // or nothing, when it has gone
  r.asked.clear();
  r.driver.buttons   = {"Move to the Recycle Bin"};
  r.driver.whileOpen = [&] {
    r.list->aboutToUpdate();
    r.manager.downloads.erase(r.manager.downloads.begin() +
                              r.manager.indexByName("ready.7z"));
    r.list->update(-1);
  };
  r.key(Qt::Key_Delete, "ready.7z");
  CHECK(r.asked.isEmpty());

  // cancelling a download under way asks too, from the key and the menu
  r.driver.clear();
  r.driver.buttons = {"Keep downloading"};
  r.key(Qt::Key_Delete, "running.7z");
  CHECK(r.driver.saw("Cancel this download?") && r.asked.isEmpty());
  r.driver.buttons = {"Cancel download"};
  r.menuOn("running.7z", "Cancel");
  CHECK(r.asked == QStringList({"cancel running.7z"}));
  r.asked.clear();
  r.driver.buttons   = {"Cancel download"};
  r.driver.whileOpen = [&] {
    r.list->aboutToUpdate();
    r.manager.downloads.erase(r.manager.downloads.begin() +
                              r.manager.indexByName("running.7z"));
    r.list->update(-1);
  };
  r.key(Qt::Key_Delete, "running.7z");
  CHECK(r.asked.isEmpty());

  // Delete on a link still asking Nexus takes it off the list
  r.view->selectionModel()->setCurrentIndex(
      r.pendingRow(),
      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  QTest::keyClick(r.view.get(), Qt::Key_Delete);
  CHECK(r.manager.removedPending.size() == 1);
}

// ---- keys and double-click

void keysAndDoubleClick()
{
  Rig r;
  r.key(Qt::Key_Return, "ready.7z");
  r.key(Qt::Key_Enter, "installed.7z");
  r.key(Qt::Key_Space, "running.7z");
  r.key(Qt::Key_Space, "paused.7z");
  r.key(Qt::Key_Space, "error.7z");
  r.key(Qt::Key_Down, "ready.7z");
  CHECK(r.asked == QStringList({"install ready.7z", "install installed.7z",
                                "pause running.7z", "resume paused.7z",
                                "resume error.7z"}));
  CHECK(r.driver.dialogs == 0);
  // nothing selected, or a pending row: nothing
  r.asked.clear();
  r.view->selectionModel()->clearSelection();
  QTest::keyClick(r.view.get(), Qt::Key_Return);
  r.view->selectionModel()->setCurrentIndex(
      r.pendingRow(),
      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  QTest::keyClick(r.view.get(), Qt::Key_Return);
  CHECK(r.asked.isEmpty());

  // double-click: install a finished one, resume a stopped one
  const auto twice = [&](const QModelIndex& i) { emit r.view->doubleClicked(i); };
  r.view->selectionModel()->clearSelection();
  twice(r.find("ready.7z"));
  twice(r.find("paused.7z"));
  twice(r.find("pausing.7z"));
  twice(r.find("running.7z"));
  twice(r.find("error.7z"));
  twice(r.pendingRow());
  CHECK(r.asked == QStringList({"install ready.7z", "resume paused.7z",
                                "resume pausing.7z"}));

  // several selected: Enter, Install and a double-click on one of them take them all, in the
  // order shown, leaving out what isn't finished
  r.asked.clear();
  r.select({"ready.7z", "uninstalled.7z", "paused.7z"});
  QTest::keyClick(r.view.get(), Qt::Key_Return);
  CHECK(r.asked.size() == 1 && r.asked.value(0).startsWith("installAll "));
  CHECK(r.asked.value(0).contains("C:/dl/ready.7z") &&
        r.asked.value(0).contains("C:/dl/uninstalled.7z") &&
        !r.asked.value(0).contains("paused"));
  r.asked.clear();
  r.select({"ready.7z", "uninstalled.7z"});
  r.menuAt(r.find("ready.7z"), "Install 2 selected");
  CHECK(r.asked.size() == 1 && r.asked.value(0).startsWith("installAll "));
  // the first press of a double-click leaves one row selected: all come back
  r.asked.clear();
  r.select({"ready.7z", "uninstalled.7z"});
  const QPoint p = r.at(r.find("ready.7z"));
  r.click(p);
  CHECK(r.view->selectionModel()->selectedRows().size() == 1);
  // the second press doesn't forget them
  r.view->selectionModel()->clearSelection();
  r.select({"ready.7z", "uninstalled.7z"});
  r.mouse(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
  emit r.view->doubleClicked(r.find("ready.7z"));
  CHECK(r.asked.size() == 1 && r.asked.value(0).startsWith("installAll "));
  CHECK(r.view->selectionModel()->selectedRows().size() == 2);
  // one outside the selection installs only itself
  r.asked.clear();
  r.select({"ready.7z", "uninstalled.7z"});
  r.mouse(QEvent::MouseButtonPress, r.at(r.find("installed.7z")), Qt::LeftButton,
          Qt::LeftButton);
  emit r.view->doubleClicked(r.find("installed.7z"));
  CHECK(r.asked == QStringList({"install installed.7z"}));
}

// ---- hiding and deleting many

void bulk()
{
  Rig r;
  r.view->selectionModel()->clearSelection();
  const struct
  {
    const char* entry;
    const char* signal;
  } hides[] = {{"Hide downloads/Installed…", "hide -2"},
               {"Hide downloads/Uninstalled…", "hide -3"},
               {"Hide downloads/All…", "hide -1"}};
  for (const auto& h : hides) {
    r.asked.clear();
    r.driver.buttons = {"No"};
    r.menuAt({}, h.entry);
    CHECK(r.asked.isEmpty());
    r.driver.buttons = {"Yes"};
    r.menuAt({}, h.entry);
    CHECK(r.asked == QStringList({h.signal}));
  }
  CHECK(r.driver.saw("NOT from disk"));
  CHECK(r.manager.removals.empty());

  // No (the default)
  r.driver.clear();
  r.menuAt({}, "Delete downloads/All…");
  CHECK(r.driver.saw("will be moved to the Recycle Bin"));
  CHECK(r.driver.saw("Hidden downloads are not deleted"));
  CHECK(r.manager.removals.empty());

  // every finished one is named; read-only ones never go, nor those under way
  r.driver.clear();
  r.driver.buttons = {"Yes"};
  r.menuAt({}, "Delete downloads/All…");
  CHECK(r.manager.removals.size() == 1);
  CHECK(r.manager.removals.back().second);
  CHECK(r.manager.removals.back().first ==
        QStringList({"C:/dl/ready.7z", "C:/dl/installed.7z", "C:/dl/uninstalled.7z",
                     "C:/dl/hidden.7z"}));
  CHECK(r.driver.saw("4 downloads"));
  CHECK(r.driver.saw("hidden.7z") && !r.driver.saw("nolvus.7z"));

  r.driver.clear();
  r.driver.buttons = {"Yes"};
  r.menuAt({}, "Delete downloads/Installed…");
  CHECK(r.manager.removals.size() == 2);
  CHECK(r.manager.removals.back().first == QStringList({"C:/dl/installed.7z"}));
  CHECK(r.driver.saw("1 download will be moved"));
  r.driver.buttons = {"Yes"};
  r.menuAt({}, "Delete downloads/Uninstalled…");
  CHECK(r.manager.removals.back().first == QStringList({"C:/dl/uninstalled.7z"}));

  // with the hidden ones shown the question says they are included
  r.manager.showHidden = true;
  r.driver.clear();
  r.driver.buttons = {"No"};
  r.menuAt({}, "Delete downloads/All…");
  CHECK(r.driver.saw("including any the search or Hide keeps out of the list"));
  r.driver.clear();
  r.driver.buttons = {"No"};
  r.menuAt({}, "Delete downloads/Installed…");
  CHECK(r.driver.saw("even if the search or Hide keeps it out"));
  r.manager.showHidden = false;
  r.driver.clear();
  r.driver.buttons = {"No"};
  r.menuAt({}, "Delete downloads/All…");
  CHECK(r.driver.saw("search keeps out of the list"));

  // only what was named goes, though another finishes while the question is open
  r.driver.clear();
  r.driver.buttons   = {"Yes"};
  r.driver.whileOpen = nullptr;
  r.menuAt({});
  r.driver.buttons = {"Yes"};
  r.driver.menu    = {"Delete downloads/Installed…"};
  int opened       = 0;
  std::function<void()> finishAnother = [&] {
    r.manager.downloads[3].state = State::STATE_INSTALLED;
  };
  r.driver.whileOpen = [&] {
    ++opened;
    r.driver.whileOpen = finishAnother;
  };
  r.menuAt({});
  CHECK(r.manager.removals.back().first == QStringList({"C:/dl/installed.7z"}));

  // many: ten named and the rest counted
  Rig many(false, false);
  for (int i = 0; i < 13; ++i) {
    DownloadManager::Download d;
    d.fileName = QString("mod%1.7z").arg(i, 2, 10, QChar('0'));
    d.state    = State::STATE_READY;
    many.manager.downloads.push_back(d);
  }
  many.list->update(-1);
  many.driver.buttons = {"No"};
  many.menuAt({}, "Delete downloads/All…");
  CHECK(many.driver.saw("…and 3 more"));
  CHECK(many.driver.saw("mod09.7z") && !many.driver.saw("mod10.7z"));
  // none: said, nothing deleted
  many.driver.clear();
  many.driver.buttons = {"OK"};
  many.menuAt({}, "Delete downloads/Installed…");
  CHECK(many.driver.saw("There are no downloads to delete."));
  CHECK(many.manager.removals.empty());
}

// ---- categories and groups

void categories()
{
  Rig r;
  r.select({"ready.7z", "installed.7z"});
  r.driver.names = {"Armor"};
  r.menuAt(r.find("ready.7z"), "Move 2 downloads to category/New category…");
  CHECK(r.list->groups().categories() == QStringList({"Armor"}));
  CHECK(r.category("ready.7z") == "Armor" && r.category("installed.7z") == "Armor");
  CHECK(r.list->groups().grouped());

  // a name that is taken is said, and asked again; cancelled or empty makes nothing
  r.driver.clear();
  r.view->selectionModel()->clearSelection();
  r.driver.names   = {"armor", QString()};
  r.driver.buttons = {"", "OK"};
  r.menuAt({}, "New category…");
  CHECK(r.driver.saw("There already is a category named \"armor\""));
  r.driver.names = {"   "};
  r.menuAt({}, "New category…");
  CHECK(r.list->groups().categories() == QStringList({"Armor"}));
  r.driver.names = {"Weapons"};
  r.menuAt({}, "New category…");
  CHECK(r.list->groups().categories() == QStringList({"Armor", "Weapons"}));
  CHECK(r.category("ready.7z") == "Armor");

  // moving between categories: the one all are in is checked
  r.select({"ready.7z", "installed.7z"});
  r.menuAt(r.find("ready.7z"));
  CHECK(r.driver.checked.contains("Move 2 downloads to category/Armor"));
  CHECK(r.driver.menuEntries.contains(
      "Move 2 downloads to category/Back to where it came from"));
  r.select({"ready.7z"});
  r.menuAt(r.find("ready.7z"), "Move to category/Weapons");
  CHECK(r.category("ready.7z") == "Weapons");
  r.select({"ready.7z", "installed.7z"});
  r.menuAt(r.find("ready.7z"));
  CHECK(!r.driver.checked.join(' ').contains("category/"));
  r.select({"ready.7z"});
  r.menuAt(r.find("ready.7z"), "Move to category/Back to where it came from");
  CHECK(r.category("ready.7z").isEmpty() && r.category("installed.7z") == "Armor");
  r.select({"ready.7z"});
  r.menuAt(r.find("ready.7z"));
  CHECK(!r.driver.menuEntries.contains("Move to category/Back to where it came from"));

  // a category's header: rename and remove; nothing is deleted
  r.view->selectionModel()->clearSelection();
  r.driver.clear();
  r.driver.names = {"Weapons"};
  r.driver.buttons = {"", "OK"};
  r.menuAt(r.find("Armor"), "Rename category…");
  CHECK(r.driver.saw("There already is a category named \"Weapons\""));
  r.driver.names = {QString()};
  r.menuAt(r.find("Armor"), "Rename category…");
  r.driver.names = {"Clothing"};
  r.menuAt(r.find("Armor"), "Rename category…");
  CHECK(r.list->groups().categories() == QStringList({"Clothing", "Weapons"}));
  CHECK(r.category("installed.7z") == "Clothing");
  r.view->selectionModel()->clearSelection();
  r.menuAt(r.find("Clothing"), "Remove category");
  CHECK(r.list->groups().categories() == QStringList({"Weapons"}));
  CHECK(r.category("installed.7z").isEmpty());
  CHECK(r.manager.removals.empty() && r.asked.isEmpty());

  // grouping, and opening and closing every group
  r.view->selectionModel()->clearSelection();
  r.menuAt({}, "Collapse all groups");
  bool anyOpen = false;
  for (int i = 0; i < r.proxy->rowCount(); ++i) {
    anyOpen = anyOpen || r.view->isExpanded(r.proxy->index(i, 0));
  }
  CHECK(!anyOpen);
  CHECK(r.list->groups().isCollapsed("nexus"));
  // already closed ones are kept closed too
  r.menuAt({}, "Collapse all groups");
  CHECK(r.list->groups().isCollapsed("nexus"));
  r.menuAt({}, "Expand all groups");
  CHECK(!r.list->groups().isCollapsed("nexus"));
  CHECK(r.view->isExpanded(r.find("Weapons").isValid() ? r.find("Weapons")
                                                       : r.proxy->index(0, 0)));
  const int sortColumn = r.view->header()->sortIndicatorSection();
  const auto sortOrder = r.view->header()->sortIndicatorOrder();
  r.driver.menu = {"Group by origin"};
  emit r.view->header()->customContextMenuRequested(QPoint(5, 5));
  CHECK(r.driver.checked.contains("Group by origin"));
  CHECK(!r.list->groups().grouped());
  CHECK(r.view->header()->sortIndicatorSection() == sortColumn);
  CHECK(r.view->header()->sortIndicatorOrder() == sortOrder);
  r.menuAt({});
  CHECK(!r.driver.menuEntries.contains("Expand all groups"));
  r.menuAt({}, "Group by origin");
  CHECK(r.list->groups().grouped());

  // one click on a header opens or closes it, and that is kept over a refresh
  QModelIndex group = r.proxy->index(0, 0);
  const QString key = group.data(DownloadList::GroupKeyRole).toString();
  CHECK(!key.isEmpty() && r.view->isExpanded(group));
  r.click(r.at(group));
  CHECK(!r.view->isExpanded(r.proxy->index(0, 0)));
  CHECK(r.list->groups().isCollapsed(key));
  r.list->aboutToUpdate();
  r.list->update(-1);
  QApplication::processEvents();
  CHECK(!r.view->isExpanded(r.proxy->index(0, 0)));
  // searching opens all without forgetting; afterwards it closes again
  r.view->setSearching(true);
  r.view->setSearching(true);
  CHECK(r.view->isExpanded(r.proxy->index(0, 0)));
  r.click(r.at(r.proxy->index(0, 0)));
  CHECK(r.list->groups().isCollapsed(key));
  r.view->setSearching(false);
  CHECK(!r.view->isExpanded(r.proxy->index(0, 0)));
  // a group the search hid comes back as it was left
  r.proxy->setFilterFixedString("running");
  r.proxy->setFilterFixedString("");
  QApplication::processEvents();
  CHECK(!r.view->isExpanded(r.proxy->index(0, 0)));
  // the quick second click toggles it back
  r.mouse(QEvent::MouseButtonDblClick, r.at(r.proxy->index(0, 0)), Qt::LeftButton,
          Qt::LeftButton);
  CHECK(r.view->isExpanded(r.proxy->index(0, 0)));
  CHECK(!r.list->groups().isCollapsed(key));
  CHECK(r.asked.isEmpty());
}

// ---- moving downloads between groups by dragging

void dragging()
{
  Rig r(true);
  r.list->groups().addCategory("Armor");
  QApplication::processEvents();
  const auto groupOf = [&](const QString& name) { return r.find(name); };
  CHECK(groupOf("Armor").isValid());

  const auto drag = [&](const QString& file, const QPoint& to, bool release = true) {
    r.select({file});
    const QPoint from = r.view->visualRect(r.find(file)).center();
    r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    // not far enough yet
    r.mouse(QEvent::MouseMove, from + QPoint(1, 0), Qt::NoButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, from + QPoint(0, 40), Qt::NoButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    if (release) {
      r.mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
      QApplication::processEvents();
    }
  };
  // onto a category
  drag("ready.7z", r.view->visualRect(groupOf("Armor")).center());
  CHECK(r.category("ready.7z") == "Armor");
  // back onto where it came from
  const QString origin = r.list->originKey(r.manager.indexByName("ready.7z"));
  QModelIndex home;
  for (int i = 0; i < r.proxy->rowCount(); ++i) {
    if (r.proxy->index(i, 0).data(DownloadList::GroupKeyRole).toString() == origin) {
      home = r.proxy->index(i, 0);
    }
  }
  CHECK(home.isValid());
  drag("ready.7z", r.view->visualRect(home).center());
  CHECK(r.category("ready.7z").isEmpty());
  // onto nothing: refused
  drag("ready.7z", QPoint(10, r.view->viewport()->height() - 2));
  CHECK(r.category("ready.7z").isEmpty());

  // Escape drops nothing, and other keys do nothing while dragging
  const QPoint armor = r.view->visualRect(groupOf("Armor")).center();
  drag("ready.7z", armor, false);
  r.view->grab();   // the target group is drawn
  QKeyEvent del(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
  QApplication::sendEvent(r.view.get(), &del);
  CHECK(r.driver.dialogs == 0 && r.asked.isEmpty());
  QKeyEvent shortcut(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
  shortcut.ignore();
  QApplication::sendEvent(r.view.get(), &shortcut);
  CHECK(shortcut.isAccepted());
  QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(r.view.get(), &escape);
  r.mouse(QEvent::MouseMove, armor, Qt::NoButton, Qt::LeftButton);
  r.mouse(QEvent::MouseButtonRelease, armor, Qt::LeftButton, Qt::NoButton);
  QApplication::processEvents();
  CHECK(r.category("ready.7z").isEmpty());
  // after a cancelled drag a new one works
  drag("ready.7z", r.view->visualRect(groupOf("Armor")).center(), false);
  // losing the keyboard cancels too
  QFocusEvent out(QEvent::FocusOut);
  QApplication::sendEvent(r.view.get(), &out);
  r.mouse(QEvent::MouseMove, armor, Qt::NoButton, Qt::NoButton);
  r.mouse(QEvent::MouseButtonRelease, armor, Qt::LeftButton, Qt::NoButton);
  QApplication::processEvents();
  CHECK(r.category("ready.7z").isEmpty());
  // a press alone, then focus lost: nothing pending
  r.mouse(QEvent::MouseButtonPress, r.at(r.find("ready.7z")), Qt::LeftButton,
          Qt::LeftButton);
  QApplication::sendEvent(r.view.get(), &out);
  // out of the list (towards the mod list) from over no group: the system drag
  // takes over and the list lets the keyboard go (the selection is emptied
  // first, so no system drag starts here: it would wait for the mouse)
  {
    const QPoint nowhereNear(10, r.view->viewport()->height() - 2);
    drag("ready.7z", nowhereNear, false);
    CHECK(QWidget::keyboardGrabber() == r.view.get());
    r.view->clearSelection();
    r.mouse(QEvent::MouseMove, QPoint(10, r.view->viewport()->height() + 30), Qt::NoButton,
            Qt::LeftButton);
    QApplication::processEvents();
    CHECK(QWidget::keyboardGrabber() == nullptr);
    CHECK(r.view->viewport()->cursor().shape() == Qt::ArrowCursor);
    CHECK(r.category("ready.7z").isEmpty());
    // and the next press still leaves it free
    r.mouse(QEvent::MouseButtonPress, r.at(r.find("ready.7z")), Qt::LeftButton,
            Qt::LeftButton);
    r.mouse(QEvent::MouseButtonRelease, r.at(r.find("ready.7z")), Qt::LeftButton,
            Qt::NoButton);
    CHECK(QWidget::keyboardGrabber() == nullptr);
  }

  // near the edge the list scrolls while dragging
  r.view->resize(700, 140);
  QApplication::processEvents();
  r.view->verticalScrollBar()->setValue(0);
  r.select({"ready.7z"});
  const QModelIndex first = r.find("ready.7z");
  const QPoint from       = r.at(first);
  const int before        = r.view->verticalScrollBar()->value();
  r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
  r.mouse(QEvent::MouseMove, QPoint(from.x(), r.view->viewport()->height() - 2),
          Qt::NoButton, Qt::LeftButton);
  QTest::qWait(200);
  CHECK(r.view->verticalScrollBar()->value() > before);
  r.mouse(QEvent::MouseMove, QPoint(from.x(), r.view->viewport()->height() / 2),
          Qt::NoButton, Qt::LeftButton);
  QTest::qWait(100);
  r.mouse(QEvent::MouseMove, QPoint(from.x(), 1), Qt::NoButton, Qt::LeftButton);
  const int low = r.view->verticalScrollBar()->value();
  QTest::qWait(200);
  CHECK(r.view->verticalScrollBar()->value() < low);
  QApplication::sendEvent(r.view.get(), &escape);
  r.mouse(QEvent::MouseButtonRelease, from, Qt::LeftButton, Qt::NoButton);
  r.view->resize(700, 600);
  QApplication::processEvents();

  // a system drag over the list (one that left it and came back)
  QMimeData data;
  data.setData(DownloadList::namesMimeType(), "installed.7z\nready.7z");
  const QPoint over = r.view->visualRect(groupOf("Armor")).center();
  QDragEnterEvent enter(over, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &enter);
  CHECK(enter.isAccepted());
  QDragMoveEvent move(over, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &move);
  CHECK(move.isAccepted());
  r.view->grab();
  QDragLeaveEvent leave;
  QApplication::sendEvent(r.view->viewport(), &leave);
  QDragEnterEvent again(over, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &again);
  QDragMoveEvent nowhere(QPoint(10, r.view->viewport()->height() - 2), Qt::CopyAction,
                         &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &nowhere);
  CHECK(!nowhere.isAccepted());
  QDropEvent miss(QPoint(10, r.view->viewport()->height() - 2), Qt::CopyAction, &data,
                  Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &miss);
  CHECK(!miss.isAccepted());
  QDragEnterEvent last(over, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &last);
  QDragMoveEvent lastMove(over, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &lastMove);
  QDropEvent drop(over, Qt::CopyAction | Qt::MoveAction, &data, Qt::LeftButton,
                  Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &drop);
  CHECK(drop.isAccepted() && drop.dropAction() == Qt::CopyAction);
  QApplication::processEvents();
  CHECK(r.category("installed.7z") == "Armor" && r.category("ready.7z") == "Armor");

  // files from Explorer are left for the main window; other drags are the tree's
  QMimeData files;
  files.setUrls({QUrl::fromLocalFile("C:/x.7z")});
  QDragEnterEvent urls(over, Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &urls);
  CHECK(!urls.isAccepted());
  QMimeData text;
  text.setText("x");
  QDragEnterEvent other(over, Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &other);
  QDragMoveEvent otherMove(over, Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &otherMove);
  QDropEvent otherDrop(over, Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(r.view->viewport(), &otherDrop);
  CHECK(!otherDrop.isAccepted());
  CHECK(r.asked.isEmpty() && r.manager.removals.empty());

  // without groups there is nowhere to drop inside the list
  Rig flat(false);
  const QPoint p = flat.at(flat.find("ready.7z"));
  flat.mouse(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
  flat.mouse(QEvent::MouseMove, p + QPoint(0, 60), Qt::NoButton, Qt::NoButton);
  flat.mouse(QEvent::MouseButtonRelease, p + QPoint(0, 60), Qt::LeftButton, Qt::NoButton);
  QDragMoveEvent flatMove(p, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(flat.view->viewport(), &flatMove);
  CHECK(!flatMove.isAccepted());
}

// ---- the columns and what is drawn

void columns()
{
  Rig r;
  CHECK(r.view->header()->isSectionHidden(DownloadList::COL_MODNAME));
  CHECK(r.view->header()->isSectionHidden(DownloadList::COL_ID));
  QSignalSpy geometries(r.view->header(), &QHeaderView::geometriesChanged);
  r.driver.flip = {"Mod name", "Size"};
  emit r.view->header()->customContextMenuRequested(QPoint(5, 5));
  CHECK(r.driver.menuEntries.contains("Status"));
  CHECK(!r.view->header()->isSectionHidden(DownloadList::COL_MODNAME));
  CHECK(r.view->header()->isSectionHidden(DownloadList::COL_SIZE));
  CHECK(!geometries.isEmpty());

  // narrow status and date columns take room from the name
  auto* header = qobject_cast<DownloadListHeader*>(r.view->header());
  header->resizeSection(DownloadList::COL_NAME, 400);
  header->resizeSection(DownloadList::COL_STATUS, 40);
  header->resizeSection(DownloadList::COL_FILETIME, 60);
  header->ensureReadableSections();
  CHECK(header->sectionSize(DownloadList::COL_STATUS) == 84);
  CHECK(header->sectionSize(DownloadList::COL_FILETIME) == 124);
  CHECK(header->sectionSize(DownloadList::COL_NAME) == 400 - 44 - 64);
  header->ensureReadableSections();
  CHECK(header->sectionSize(DownloadList::COL_NAME) == 400 - 44 - 64);
  // and wide ones give it back, once
  header->showSection(DownloadList::COL_SIZE);
  header->resizeSection(DownloadList::COL_NAME, 200);
  header->resizeSection(DownloadList::COL_STATUS, 124);
  header->resizeSection(DownloadList::COL_SIZE, 92);
  header->resizeSection(DownloadList::COL_FILETIME, 134);
  header->compactSections();
  CHECK(header->sectionSize(DownloadList::COL_NAME) == 200 + 40 + 20 + 10);
  header->hideSection(DownloadList::COL_NAME);
  header->resizeSection(DownloadList::COL_STATUS, 124);
  header->compactSections();
  CHECK(header->sectionSize(DownloadList::COL_STATUS) == 124);
  header->showSection(DownloadList::COL_NAME);
  QMouseEvent release(QEvent::MouseButtonRelease, QPointF(2, 2), QPointF(2, 2),
                      Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(header->viewport(), &release);

  // drawing: a progress bar, group headers open and closed, and the empty list's help
  CHECK(!r.view->grab().isNull());
  Rig g(true);
  g.list->groups().addCategory("Empty one");
  QApplication::processEvents();
  const QImage open = g.view->grab().toImage();
  g.view->collapse(g.proxy->index(0, 0));
  CHECK(g.view->grab().toImage() != open);
  Rig empty(false, false);
  const QImage help = empty.view->grab().toImage();
  DownloadManager::Download one;
  one.fileName = "one.7z";
  empty.manager.downloads.push_back(one);
  CHECK(empty.view->grab().toImage() != help);
}

// the system drag, towards the mod list: the dragged downloads' names, copied only
void systemDrag()
{
  Rig r(true);
  g_drags = 0;
  r.select({"ready.7z", "installed.7z"});
  const QPoint from = r.view->visualRect(r.find("ready.7z")).center();
  const QPoint outside(from.x(), r.view->viewport()->height() + 30);
  r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton,
          Qt::ControlModifier);
  r.select({"ready.7z", "installed.7z"});
  r.mouse(QEvent::MouseMove, outside, Qt::NoButton, Qt::LeftButton);
  CHECK(g_drags == 1);
  g_dragged.sort();
  CHECK(g_dragged == QStringList({"installed.7z", "ready.7z"}));
  CHECK(kit::logHas("downloads: dragging 2 download(s)", false));
  CHECK(QWidget::keyboardGrabber() == nullptr);

  // a model that gives no data to drag: nothing starts
  class NoData : public QSortFilterProxyModel
  {
  public:
    QMimeData* mimeData(const QModelIndexList&) const override { return nullptr; }
  };
  NoData none;
  none.setSourceModel(r.list.get());
  r.view->setModel(&none);
  r.view->expandAll();
  r.view->selectAll();
  const int before = g_drags;
  (r.view.get()->*reach(StartDrag{}))(Qt::CopyAction);
  CHECK(g_drags == before);
  r.view->setModel(r.proxy.get());
}

// a list not yet given its model or its groups, rows that went and odd mouse moves
void oddStates()
{
  // before the window gives it a model, and without groups: nothing to do
  {
    Rig r;
    DownloadListView bare;
    bare.setGroupsModel(r.list.get());
    bare.setSearching(true);
    CHECK((bare.*reach(SelectedArchives{}))().isEmpty());
    DownloadListView plain;
    plain.setModel(r.proxy.get());
    plain.setManager(&r.manager);
    plain.setContextMenuPolicy(Qt::CustomContextMenu);
    plain.setSearching(true);
    plain.resize(500, 300);
    plain.show();
    QApplication::processEvents();
    emit plain.customContextMenuRequested(QPoint(5, plain.viewport()->height() - 3));
    CHECK(!r.driver.menuEntries.contains("Group by origin"));
    // a cell the model has no download for is drawn as any other
    QImage canvas(120, 24, QImage::Format_ARGB32);
    canvas.fill(Qt::white);
    QPainter painter(&canvas);
    QStyleOptionViewItem option;
    option.rect   = canvas.rect();
    option.widget = &plain;
    r.view->itemDelegate()->paint(&painter, option, QModelIndex());
  }
  // a group per mod list the downloads came from
  {
    Rig r(true);
    r.manager.downloads[0].sourceList = "A collection";
    r.list->groups().setGrouped(false);
    r.list->groups().setGrouped(true);
    QApplication::processEvents();
    const QModelIndex group = r.find("A collection");
    CHECK(group.isValid() &&
          group.data(DownloadList::GroupKindRole).toInt() == DownloadList::GROUP_LIST);
    CHECK(!r.view->grab().isNull());
    // a double click on a download is a double click
    const QPoint on = r.at(r.find("installed.7z"));
    r.mouse(QEvent::MouseButtonDblClick, on, Qt::LeftButton, Qt::LeftButton);
    r.mouse(QEvent::MouseButtonRelease, on, Qt::LeftButton, Qt::NoButton);
  }
  // one of the selected can be installed: a double click on it installs that one
  {
    Rig r;
    r.select({"ready.7z", "paused.7z"});
    r.mouse(QEvent::MouseButtonPress, r.at(r.find("ready.7z")), Qt::LeftButton,
            Qt::LeftButton);
    emit r.view->doubleClicked(r.find("ready.7z"));
    CHECK(r.asked == QStringList{"install ready.7z"});
  }
  // a download that goes as its menu opens: the list's own entries only
  {
    Rig r;
    r.select({"ready.7z"});
    const QModelIndex row    = r.find("ready.7z");
    const QPoint pos         = r.at(row);
    r.manager.goneForState = 1;
    emit r.view->customContextMenuRequested(pos);
    CHECK(r.manager.goneForState == 0);
    CHECK(!r.driver.menuEntries.contains("Install") &&
          r.driver.menuEntries.contains("Group by origin"));
  }
  // moves with nothing to move: the selection emptied after the press, a press that
  // can't start a drag, and moves after a cancelled one
  {
    Rig r(true);
    r.list->groups().addCategory("Armor");
    QApplication::processEvents();
    const QPoint from = r.at(r.find("ready.7z"));
    r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    r.view->clearSelection();
    r.mouse(QEvent::MouseMove, from + QPoint(0, 40), Qt::NoButton, Qt::LeftButton);
    CHECK(QWidget::keyboardGrabber() == nullptr);
    r.mouse(QEvent::MouseButtonRelease, from, Qt::LeftButton, Qt::NoButton);
    kit::logLines().clear();
    const QPoint nowhere(10, r.view->viewport()->height() - 2);
    r.mouse(QEvent::MouseButtonPress, nowhere, Qt::LeftButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, nowhere - QPoint(0, 5), Qt::NoButton, Qt::LeftButton);
    r.mouse(QEvent::MouseButtonRelease, nowhere, Qt::LeftButton, Qt::NoButton);
    CHECK(kit::logHas("first move with the button held", false));
    // Escape, then the pointer moves with the button let go: the next drag works
    r.select({"ready.7z"});
    r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, from + QPoint(0, 40), Qt::NoButton, Qt::LeftButton);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(r.view.get(), &escape);
    // (Qt only delivers a move without the button to a widget that tracks the mouse)
    r.view->viewport()->setMouseTracking(true);
    r.mouse(QEvent::MouseMove, from, Qt::NoButton, Qt::NoButton);
    r.view->viewport()->setMouseTracking(false);
    r.select({"ready.7z"});
    r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, from + QPoint(0, 40), Qt::NoButton, Qt::LeftButton);
    CHECK(QWidget::keyboardGrabber() == r.view.get());
    QApplication::sendEvent(r.view.get(), &escape);
    r.mouse(QEvent::MouseButtonRelease, from, Qt::LeftButton, Qt::NoButton);
  }
  // the target group's frame: with its rows, with its last row hidden, and the group
  // itself hidden
  {
    Rig r(true);
    r.list->groups().addCategory("Armor");
    r.list->groups().setCategory(QStringList{"installed.7z", "error.7z"}, "Armor");
    QApplication::processEvents();
    const QModelIndex armor = r.find("Armor");
    r.view->expand(armor);
    r.select({"ready.7z"});
    const QPoint from = r.at(r.find("ready.7z"));
    const QPoint over = r.view->visualRect(armor).center();
    r.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, from + QPoint(0, 40), Qt::NoButton, Qt::LeftButton);
    r.mouse(QEvent::MouseMove, over, Qt::NoButton, Qt::LeftButton);
    const QImage whole = r.view->viewport()->grab().toImage();
    r.view->setRowHidden(1, armor, true);
    CHECK(r.view->viewport()->grab().toImage() != whole);
    r.view->setRowHidden(armor.row(), QModelIndex(), true);
    CHECK(!r.view->viewport()->grab().isNull());
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(r.view.get(), &escape);
    r.mouse(QEvent::MouseButtonRelease, from, Qt::LeftButton, Qt::NoButton);
  }
  // a system drag over a list without groups, with no names, or over a row of no group
  {
    QMimeData named;
    named.setData(DownloadList::namesMimeType(), "ready.7z");
    QMimeData empty;
    empty.setData(DownloadList::namesMimeType(), "");
    Rig flat;
    const QPoint on = flat.at(flat.find("installed.7z"));
    QDragEnterEvent enter(on, Qt::CopyAction, &named, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(flat.view->viewport(), &enter);
    QDragMoveEvent move(on, Qt::CopyAction, &named, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(flat.view->viewport(), &move);
    CHECK(!move.isAccepted());
    Rig grouped(true);
    const QPoint pending = grouped.at(grouped.pendingRow());
    QDragEnterEvent entered(pending, Qt::CopyAction, &named, Qt::LeftButton,
                            Qt::NoModifier);
    QApplication::sendEvent(grouped.view->viewport(), &entered);
    QDragMoveEvent over(pending, Qt::CopyAction, &named, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(grouped.view->viewport(), &over);
    CHECK(!over.isAccepted());
    QDragMoveEvent nothing(pending, Qt::CopyAction, &empty, Qt::LeftButton,
                           Qt::NoModifier);
    QApplication::sendEvent(grouped.view->viewport(), &nothing);
    CHECK(!nothing.isAccepted());
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("downloadlistview_test");
  // offscreen has no fonts of its own: without Windows' icon font the group headers'
  // chevrons draw nothing, and an open group with no downloads looks like a closed one
  const QString fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
  for (const char* file : {"SegoeIcons.ttf", "segmdl2.ttf"}) {
    QFontDatabase::addApplicationFont(fonts + file);
  }
  g_root = kit::scratch("downloadlistview");
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  g_settings = &settings;
  Driver driver;
  g_driver = &driver;

  const std::pair<const char*, void (*)()> parts[] = {
      {"menus", menus},
      {"deletingOne", deletingOne},
      {"keysAndDoubleClick", keysAndDoubleClick},
      {"bulk", bulk},
      {"categories", categories},
      {"dragging", dragging},
      {"columns", columns},
      {"systemDrag", systemDrag},
      {"oddStates", oddStates}};
  const QByteArray only = qgetenv("MO2R_DV_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("downloadlistview_test");
}
