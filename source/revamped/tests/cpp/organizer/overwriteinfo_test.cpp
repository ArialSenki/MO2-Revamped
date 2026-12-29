// MO2 Revamped: tests for overwriteinfodialog.cpp (not shipped), the Overwrite window: its
// summary, emptying Overwrite, deleting, renaming and making folders in it, the search and the
// menu. Real files in the temp folder under the real file system model; the mod and the settings
// are stand-ins (overwrite_fakes.h) and so are the Recycle Bin and Explorer:
// overwriteinfodialog.cpp is part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests overwriteinfo_test
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "fsmodelrelease.h"
#include "menuutils.h"
#include "mo2foldericonprovider.h"

#include "overwriteinfodialog.h"
#include "reachprivate.h"
#include "shared/util.h"

#include <report.h>
#include <utility.h>

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <sddl.h>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

const QString& directoryFileType()
{
  static const QString type = "File folder";
  return type;
}

// ---- the Fluent prompt (the question before Overwrite is emptied)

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
  m_body->addWidget(b);
  return b;
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

// ---- the stand-ins for the shell

namespace
{
std::vector<QStringList> g_removals;
std::vector<bool> g_recycled;
// paths the stand-in leaves, and what it says then
QStringList g_keep;
bool g_aborted = false;
std::function<void()> g_duringRemoval;
QStringList g_explored;
QStringList g_opened;
}  // namespace

namespace MOShared
{
ShellRemoveResult testShellRemove(const QStringList& paths, bool recycle, QWidget*)
{
  g_removals.push_back(paths);
  g_recycled.push_back(recycle);
  if (g_duringRemoval) {
    g_duringRemoval();
  }
  MOShared::ShellRemoveResult result;
  for (const QString& path : paths) {
    const QString clean = QDir::fromNativeSeparators(path);
    if (g_keep.contains(clean)) {
      result.remaining << path;
    } else if (QFileInfo(clean).isDir()) {
      QDir(clean).removeRecursively();
    } else {
      QFile::remove(clean);
    }
  }
  result.aborted = g_aborted;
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
}  // namespace testshell

#define shellRemove testShellRemove
#define shell testshell
#include "overwriteinfodialog.cpp"
#undef shell
#undef shellRemove

namespace
{
QString g_root;

QString at(const QString& relative = {})
{
  return relative.isEmpty() ? g_root + "/overwrite" : g_root + "/overwrite/" + relative;
}

// answers the menus: remembers their entries and chooses one by its text
class MenuPicker : public QObject
{
public:
  std::deque<QString> choose;
  QStringList entries;
  int menus = 0;
  // run while the next menu is open
  std::function<void()> whileOpen;

  MenuPicker()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      m_timer.start();
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (!menu) {
        return;
      }
      ++menus;
      if (whileOpen) {
        auto f    = std::move(whileOpen);
        whileOpen = nullptr;
        m_timer.stop();
        f();
        m_timer.start();
      }
      entries.clear();
      const QString wanted = choose.empty() ? QString() : choose.front();
      if (!choose.empty()) {
        choose.pop_front();
      }
      QAction* target = nullptr;
      for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
          continue;
        }
        entries << a->text();
        if (!wanted.isEmpty() && a->text() == wanted) {
          target = a;
        }
      }
      if (target) {
        menu->setActiveAction(target);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(menu, &enter);
      } else {
        menu->close();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

struct Rig
{
  ModInfo::Ptr mod = ModInfo::Ptr::create();
  std::unique_ptr<OverwriteInfoDialog> dialog;

  explicit Rig(const QStringList& files = {})
  {
    kit::scratch("overwriteinfo");
    QDir().mkpath(at());
    for (const QString& f : files) {
      if (f.endsWith('/')) {
        QDir().mkpath(at(f));
      } else {
        kit::write(at(f), f.toUtf8());
      }
    }
    g_removals.clear();
    g_recycled.clear();
    g_keep.clear();
    g_aborted       = false;
    g_duringRemoval = nullptr;
    g_explored.clear();
    g_opened.clear();
    kit::logLines().clear();
    Settings::instance().m_geometry.calls.clear();
    mod->m_path = at();
  }

  void open()
  {
    dialog = std::make_unique<OverwriteInfoDialog>(mod);
    dialog->resize(700, 500);
    dialog->show();
    dialog->activateWindow();
    QApplication::processEvents();
  }

  QTreeView* tree() { return dialog->findChild<QTreeView*>("filesView"); }

  QFileSystemModel* model() { return qobject_cast<QFileSystemModel*>(tree()->model()); }

  // the model reads folders in the background
  QModelIndex index(const QString& relative)
  {
    const bool there = QTest::qWaitFor(
        [&] {
          const QStringList parts = relative.split('/');
          QModelIndex parent      = tree()->rootIndex();
          for (const QString& part : parts) {
            if (model()->canFetchMore(parent)) {
              model()->fetchMore(parent);
            }
            QModelIndex found;
            for (int row = 0; row < model()->rowCount(parent); ++row) {
              const QModelIndex child = model()->index(row, 0, parent);
              if (model()->fileName(child) == part) {
                found = child;
              }
            }
            if (!found.isValid()) {
              return false;
            }
            parent = found;
          }
          return true;
        },
        5000);
    if (!there) {
      std::printf("  the model never showed %s\n", qPrintable(relative));
      return {};
    }
    return model()->index(at(relative));
  }

  void select(const QStringList& relative)
  {
    for (const QString& r : relative) {
      index(r);
    }
    tree()->selectionModel()->clearSelection();
    for (const QString& r : relative) {
      tree()->selectionModel()->select(
          model()->index(at(r)),
          QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
  }

  // opens the menu on a file, or on empty space with no name
  void menu(const QString& relative = {})
  {
    QPoint pos(20, tree()->viewport()->height() - 3);
    if (!relative.isEmpty()) {
      const QModelIndex i = index(relative);
      tree()->scrollTo(i);
      QApplication::processEvents();
      pos = tree()->visualRect(model()->index(at(relative))).center();
    }
    emit tree()->customContextMenuRequested(pos);
  }

  void pressDelete()
  {
    tree()->setFocus();
    QApplication::processEvents();
    QTest::keyClick(tree(), Qt::Key_Delete);
    QTest::qWait(30);
  }

  QPushButton* button(const QString& text)
  {
    for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    return nullptr;
  }

  QString summary()
  {
    return dialog->findChild<QLabel*>("instanceDetailCaption")->text();
  }

  bool summaryBecomes(const QString& text)
  {
    return QTest::qWaitFor([&] { return summary() == text; }, 5000);
  }
};

QStringList sorted(QStringList list)
{
  for (QString& s : list) {
    s = QDir::fromNativeSeparators(s);
  }
  list.sort();
  return list;
}

// ---- the card: summary and buttons

void summary()
{
  Rig r;
  r.open();
  CHECK(r.summary() == "Empty: nothing here belongs outside the mods");
  CHECK(!r.button("Create mod…")->isEnabled());
  CHECK(!r.button("Move to a mod…")->isEnabled());
  CHECK(!r.button("Empty to Recycle Bin…")->isEnabled());

  QDir().mkpath(at("logs/old"));
  CHECK(r.summaryBecomes("Only empty folders, safe to clear"));
  CHECK(r.button("Empty to Recycle Bin…")->isEnabled());

  kit::write(at("a.log"), "12345");
  CHECK(r.summaryBecomes("1 file, " + MOBase::localizedByteSize(5) +
                         ", not part of any mod"));
  kit::write(at("b.log"), "123");
  CHECK(r.summaryBecomes("2 files, " + MOBase::localizedByteSize(8) +
                         ", not part of any mod"));
  CHECK(r.button("Create mod…")->isEnabled());
  CHECK(r.button("Move to a mod…")->isEnabled());

  // the card's buttons ask the mod list
  QSignalSpy create(r.dialog.get(), &OverwriteInfoDialog::createModRequested);
  QSignalSpy move(r.dialog.get(), &OverwriteInfoDialog::moveToModRequested);
  r.button("Create mod…")->click();
  r.button("Move to a mod…")->click();
  CHECK(create.count() == 1 && move.count() == 1);
  CHECK(r.dialog->modInfo() == r.mod);

  // the folder button
  r.dialog->findChild<QPushButton*>("explorerButton")->click();
  CHECK(g_explored == QStringList({at()}));

  // the window keeps its place and its columns
  auto& calls = Settings::instance().m_geometry.calls;
  CHECK(calls.contains("restoreGeometry") && calls.contains("restoreState"));
  r.dialog->done(0);
  CHECK(calls.contains("saveGeometry") && calls.contains("saveState"));
  // closed: nothing is counted until it shows again
  const QString before = r.summary();
  kit::write(at("c.log"), "1");
  QTest::qWait(400);
  CHECK(r.summary() == before);
  Settings::instance().m_geometry.hasState = true;
  r.dialog->show();
  CHECK(r.summary().startsWith("3 files"));
  Settings::instance().m_geometry.hasState = false;

  // a huge Overwrite is not counted to the end
  r.dialog->hide();
  QDir().mkpath(at("many"));
  for (int i = 0; i < 20001; ++i) {
    QFile f(at("many/" + QString::number(i)));
    f.open(QIODevice::WriteOnly);
  }
  r.dialog->show();
  CHECK(r.summary() ==
        "More than " + QLocale().toString(20000) + " files, not part of any mod");

  // the folder comes back if something removed it; one that can't be made is an error
  Rig s;
  s.open();
  auto other    = ModInfo::Ptr::create();
  other->m_path = at("again");
  s.dialog->setModInfo(other);
  CHECK(QFileInfo(at("again")).isDir());
  kit::write(at("file"), "x");
  auto bad    = ModInfo::Ptr::create();
  bad->m_path = at("file/inside");
  bool threw  = false;
  try {
    s.dialog->setModInfo(bad);
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}

// ---- emptying Overwrite

void emptying()
{
  Rig r({"a.log", "logs/deep/b.log", "empty/", ".hidden"});
  ::SetFileAttributesW(QDir::toNativeSeparators(at(".hidden")).toStdWString().c_str(),
                       FILE_ATTRIBUTE_HIDDEN);
  r.open();
  r.index("logs");
  QTest::qWait(300);
  kit::ButtonClicker clicker;
  clicker.answers = {"Cancel"};
  r.button("Empty to Recycle Bin…")->click();
  CHECK(g_removals.empty());
  CHECK(clicker.sawButton("Move to Recycle Bin"));
  CHECK(!clicker.labelTexts.empty() &&
        clicker.labelTexts.back().contains("not part of any mod"));

  // everything inside, never the folder itself, to the Recycle Bin
  clicker.answers = {"Move to Recycle Bin"};
  r.button("Empty to Recycle Bin…")->click();
  CHECK(g_removals.size() == 1);
  CHECK(!g_removals.empty() &&
        sorted(g_removals.back()) ==
            sorted({at(".hidden"), at("a.log"), at("empty"), at("logs")}));
  CHECK(!g_recycled.empty() && g_recycled.back());
  CHECK(QFileInfo(at()).isDir());
  CHECK(QDir(at()).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
  CHECK(r.summary() == "Empty: nothing here belongs outside the mods");
  CHECK(clicker.closed == 2);

  // nothing left: nothing asked
  r.button("Empty to Recycle Bin…")->setEnabled(true);
  r.button("Empty to Recycle Bin…")->click();
  CHECK(clicker.closed == 2 && g_removals.size() == 1);

  // a file in use stays: said, unless the user stopped it
  kit::write(at("held.log"), "x");
  g_keep          = {at("held.log")};
  clicker.answers = {"Move to Recycle Bin", "OK"};
  r.dialog->hide();
  r.dialog->show();
  r.button("Empty to Recycle Bin…")->click();
  CHECK(clicker.closed == 4);
  CHECK(!clicker.labelTexts.empty() &&
        clicker.labelTexts.back().contains("couldn't be removed"));
  CHECK(kit::logHas("failed to empty Overwrite"));
  g_aborted       = true;
  clicker.answers = {"Move to Recycle Bin"};
  r.button("Empty to Recycle Bin…")->click();
  CHECK(clicker.closed == 5);
  CHECK(QFileInfo::exists(at("held.log")));
}

// ---- deleting what is selected

void deleting()
{
  Rig r({"a.log", "b.log", "c.log", "logs/deep/d.log", "logs/e.log", "flat/f.log"});
  r.open();
  kit::DialogCloser closer;

  // nothing selected: no question
  r.pressDelete();
  CHECK(closer.texts.empty());

  r.select({"a.log"});
  // the key does nothing while the tree hasn't the focus
  auto* search = r.dialog->findChild<QLineEdit*>("instanceFilter");
  search->setFocus();
  QApplication::processEvents();
  QTest::keyClick(search, Qt::Key_Delete);
  QTest::qWait(30);
  CHECK(closer.texts.empty());

  // No (the default)
  r.pressDelete();
  CHECK(closer.texts.size() == 1 && closer.texts.back() == "Move \"a.log\" to the Recycle Bin?");
  CHECK(g_removals.empty() && QFileInfo::exists(at("a.log")));

  // Yes: only what is selected
  closer.answers = {QMessageBox::Yes};
  r.select({"a.log", "b.log"});
  r.pressDelete();
  CHECK(closer.texts.back() == "Move the selected files to the Recycle Bin?");
  CHECK(g_removals.size() == 1);
  CHECK(!g_removals.empty() &&
        sorted(g_removals.back()) == sorted({at("a.log"), at("b.log")}));
  CHECK(!g_recycled.empty() && g_recycled.back());
  CHECK(QFileInfo::exists(at("c.log")));

  // a folder takes what is inside it: only the folder is sent; with folders in it, the tree
  // lets go of them meanwhile and comes back as it was
  r.index("logs/deep/d.log");
  r.index("flat/f.log");
  r.tree()->expand(r.model()->index(at("logs")));
  r.tree()->expand(r.model()->index(at("flat")));
  r.select({"logs", "logs/e.log", "logs/deep"});
  bool disabled = false, noModel = false;
  g_duringRemoval = [&] {
    disabled = !r.dialog->isEnabled();
    noModel  = r.tree()->model() == nullptr;
    // typing in the search or closing the window does nothing harmful meanwhile
    search->setText("log");
    r.dialog->close();
  };
  closer.answers = {QMessageBox::Yes};
  r.pressDelete();
  g_duringRemoval = nullptr;
  CHECK(disabled && noModel);
  CHECK(r.dialog->isVisible() && r.dialog->isEnabled());
  CHECK(!g_removals.empty() && sorted(g_removals.back()) == sorted({at("logs")}));
  CHECK(!QFileInfo::exists(at("logs")) && QFileInfo::exists(at("flat/f.log")));
  CHECK(r.model() != nullptr && r.index("c.log").isValid());
  CHECK(QTest::qWaitFor([&] { return r.tree()->isExpanded(r.model()->index(at("flat"))); },
                        3000));
  CHECK(r.model()->nameFilters() == QStringList({"*log*"}));

  // a file in use stays: said, unless the user stopped it
  search->clear();
  g_keep         = {at("c.log")};
  closer.answers = {QMessageBox::Yes, QMessageBox::Ok};
  r.select({"c.log"});
  int before = static_cast<int>(closer.texts.size());
  r.pressDelete();
  CHECK(static_cast<int>(closer.texts.size()) == before + 2);
  CHECK(closer.texts.back().contains("couldn't be removed"));
  CHECK(kit::logHas("failed to delete"));
  g_aborted      = true;
  closer.answers = {QMessageBox::Yes};
  before         = static_cast<int>(closer.texts.size());
  CHECK(QTest::qWaitFor([&] { return r.index("c.log").isValid(); }, 10000));
  r.select({"c.log"});
  r.pressDelete();
  CHECK(static_cast<int>(closer.texts.size()) == before + 1);
}

// a program writing to Overwrite (the game running) removes a selected file while the
// question is open
void changingUnderneath()
{
  Rig r({"first.tmp", "second.tmp", "third.tmp"});
  r.open();
  r.select({"first.tmp", "second.tmp"});
  QTimer change;
  change.setSingleShot(true);
  QObject::connect(&change, &QTimer::timeout, [&] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!box) {
      change.start(20);
      return;
    }
    QFile::remove(at("first.tmp"));
    kit::write(at("0 new.tmp"), "new");
    // the model has taken the changes in
    QTest::qWaitFor(
        [&] { return r.model()->rowCount(r.tree()->rootIndex()) == 3; }, 3000);
    QTest::qWait(300);
    box->button(QMessageBox::Yes)->click();
  });
  change.start(20);
  r.pressDelete();
  QTest::qWait(100);
  // only what was asked about and is still there
  CHECK(g_removals.size() == 1);
  CHECK(!g_removals.empty() && sorted(g_removals.back()) == sorted({at("second.tmp")}));
  CHECK(!QFileInfo::exists(at("second.tmp")));
  CHECK(QFileInfo::exists(at("third.tmp")));
  CHECK(QFileInfo::exists(at("0 new.tmp")));

  // everything asked about is gone: nothing is sent
  r.select({"third.tmp"});
  QTimer gone;
  gone.setSingleShot(true);
  QObject::connect(&gone, &QTimer::timeout, [&] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!box) {
      gone.start(20);
      return;
    }
    QFile::remove(at("third.tmp"));
    QTest::qWait(500);
    box->button(QMessageBox::Yes)->click();
  });
  gone.start(20);
  r.pressDelete();
  QTest::qWait(100);
  CHECK(g_removals.size() == 1);

  // the same while the menu is open: its entries find nothing to act on
  for (const QString& entry : {QStringLiteral("&Delete…"), QStringLiteral("&Rename"),
                               QStringLiteral("&New folder"), QStringLiteral("&Open file")}) {
    Rig m({"temp.log", "other.log"});
    m.open();
    MenuPicker picker;
    kit::DialogCloser answers;
    answers.answers  = {QMessageBox::Yes};
    picker.choose    = {entry};
    picker.whileOpen = [&] {
      QFile::remove(at("temp.log"));
      QTest::qWaitFor(
          [&] { return m.model()->rowCount(m.tree()->rootIndex()) == 1; }, 3000);
      QTest::qWait(200);
    };
    m.select({"temp.log"});
    m.menu("temp.log");
    QTest::qWait(100);
    CHECK(picker.menus == 1);
    CHECK(g_removals.empty());
    CHECK(QDir(at()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot) ==
          QStringList({"other.log"}));
    CHECK(m.tree()->viewport()->findChild<QLineEdit*>() == nullptr);
    // Open file asks Windows for the path, which says it is gone
    CHECK(g_opened == (entry == "&Open file" ? QStringList({at("temp.log")})
                                              : QStringList()));
  }
}

// ---- the menu

void menu()
{
  Rig r({"a.log", "b.log", "logs/e.log"});
  r.open();
  MenuPicker picker;
  kit::DialogCloser closer;

  // on empty space: only a new folder, whatever stayed selected
  r.select({"a.log"});
  r.menu();
  CHECK(picker.entries == QStringList({"&New folder"}));
  CHECK(!r.tree()->selectionModel()->hasSelection());

  r.select({"a.log"});
  r.menu("a.log");
  CHECK(picker.entries.contains("&Open file") && picker.entries.contains("&Rename") &&
        picker.entries.contains("&Delete…") && picker.entries.contains("Show in folder"));
  r.select({"logs"});
  r.menu("logs");
  CHECK(!picker.entries.contains("&Open file"));

  picker.choose = {"Show in folder"};
  r.select({"a.log"});
  r.menu("a.log");
  CHECK(g_explored == QStringList({at("a.log")}));

  picker.choose = {"&Open file"};
  r.select({"a.log", "b.log"});
  r.menu("a.log");
  CHECK(sorted(g_opened) == sorted({at("a.log"), at("b.log")}));

  picker.choose  = {"&Delete…"};
  closer.answers = {QMessageBox::Yes};
  r.select({"b.log"});
  r.menu("b.log");
  CHECK(!g_removals.empty() && sorted(g_removals.back()) == sorted({at("b.log")}));

  // new folders: in the root, inside the folder clicked, beside the file clicked
  picker.choose = {"&New folder"};
  r.menu();
  CHECK(QFileInfo(at("New Folder")).isDir());
  // the name is being edited
  CHECK(QTest::qWaitFor(
      [&] { return r.tree()->viewport()->findChild<QLineEdit*>() != nullptr; }, 3000));
  r.tree()->setFocus();
  QApplication::processEvents();
  r.index("New Folder");
  picker.choose = {"&New folder"};
  r.menu();
  CHECK(QFileInfo(at("New Folder1")).isDir());
  r.tree()->setFocus();
  picker.choose = {"&New folder"};
  r.select({"logs"});
  r.menu("logs");
  CHECK(QFileInfo(at("logs/New Folder")).isDir());
  r.tree()->setFocus();
  r.tree()->expand(r.model()->index(at("logs")));
  r.index("logs/e.log");
  r.index("logs/New Folder");
  picker.choose = {"&New folder"};
  r.select({"logs/e.log"});
  r.menu("logs/e.log");
  CHECK(QFileInfo(at("logs/New Folder1")).isDir());

  // renaming
  Rig n({"old.txt"});
  n.open();
  picker.choose = {"&Rename"};
  n.select({"old.txt"});
  n.menu("old.txt");
  QLineEdit* editor = nullptr;
  CHECK(QTest::qWaitFor(
      [&] {
        editor = n.tree()->viewport()->findChild<QLineEdit*>();
        return editor != nullptr;
      },
      3000));
  if (editor != nullptr) {
    editor->setText("new.txt");
    QTest::keyClick(editor, Qt::Key_Return);
    QTest::qWait(200);
  }
  CHECK(kit::read(at("new.txt")) == "old.txt");
  CHECK(!QFileInfo::exists(at("old.txt")));
  CHECK(n.dialog->isVisible());
}

// ---- searching

void searching()
{
  Rig r({"alpha.log", "logs/deep/beta.ini", "logs/gamma.txt"});
  r.open();
  auto* search = r.dialog->findChild<QLineEdit*>("instanceFilter");
  r.index("alpha.log");
  search->setText("  beta ");
  CHECK(r.model()->nameFilters() == QStringList({"*beta*"}));
  // the folders open as the model reads them
  CHECK(QTest::qWaitFor(
      [&] { return r.tree()->isExpanded(r.model()->index(at("logs/deep"))); }, 5000));
  search->clear();
  CHECK(r.model()->nameFilters().isEmpty());

  for (QToolButton* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Collapse all") {
      b->click();
    }
  }
  CHECK(!r.tree()->isExpanded(r.model()->index(at("logs"))));
  r.index("logs");
  for (QToolButton* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Expand all") {
      b->click();
    }
  }
  CHECK(QTest::qWaitFor(
      [&] { return r.tree()->isExpanded(r.model()->index(at("logs"))); }, 3000));

  // Enter in the search or the tree presses no button of the window
  QSignalSpy finished(r.dialog.get(), &QDialog::finished);
  QTest::keyClick(search, Qt::Key_Return);
  QTest::keyClick(r.tree(), Qt::Key_Enter);
  CHECK(finished.count() == 0 && r.dialog->isVisible());

  // the columns: sizes, kinds and headings
  const QModelIndex file = r.index("alpha.log");
  CHECK(r.model()->data(file.sibling(file.row(), 1)).toString() ==
        MOBase::localizedByteSize(9));
  CHECK(r.model()->data(file.sibling(file.row(), 2)).toString() == "LOG file");
  const QModelIndex folder = r.index("logs");
  CHECK(r.model()->data(folder.sibling(folder.row(), 1)).toString().isEmpty());
  CHECK(r.model()->data(folder.sibling(folder.row(), 2)).toString() == "Folder");
  kit::write(at("noext"), "x");
  const QModelIndex bare = r.index("noext");
  CHECK(r.model()->data(bare.sibling(bare.row(), 2)).toString() == "File");
  CHECK(r.model()->headerData(3, Qt::Horizontal).toString() == "Date modified");
  CHECK(r.model()->headerData(0, Qt::Horizontal, Qt::TextAlignmentRole).toInt() ==
        int(Qt::AlignLeft | Qt::AlignVCenter));
  const QModelIndex again = r.index("alpha.log");
  CHECK(r.model()->data(again.sibling(again.row(), 1), Qt::TextAlignmentRole).toInt() ==
        int(Qt::AlignLeft | Qt::AlignVCenter));
  CHECK(!r.model()->data(again, Qt::DecorationRole).isNull());
}

}  // namespace

// parts of the window, reached directly in states its buttons never leave it in
struct FilesModel
{
  using type = QFileSystemModel* OverwriteInfoDialog::*;
  friend type reach(FilesModel);
};
struct FilesSelection
{
  using type = QStringList OverwriteInfoDialog::*;
  friend type reach(FilesSelection);
};
struct OverwriteMod
{
  using type = ModInfo::Ptr OverwriteInfoDialog::*;
  friend type reach(OverwriteMod);
};
struct Emptying
{
  using type = void (OverwriteInfoDialog::*)();
  friend type reach(Emptying);
};
struct CardLayout
{
  using type = void (OverwriteInfoDialog::*)();
  friend type reach(CardLayout);
};
template struct Reach<FilesModel, &OverwriteInfoDialog::m_FileSystemModel>;
template struct Reach<FilesSelection, &OverwriteInfoDialog::m_FileSelection>;
template struct Reach<OverwriteMod, &OverwriteInfoDialog::m_ModInfo>;
template struct Reach<Emptying, &OverwriteInfoDialog::emptyOverwrite>;
template struct Reach<CardLayout, &OverwriteInfoDialog::buildFluentLayout>;
namespace
{

// a folder that can't take a new one, a window without what a step works on, and the
// icons of the files
void odd()
{
  Rig r({"a.log"});
  r.open();
  kit::DialogCloser closer;
  r.index("a.log");

  // no right to make folders in Overwrite: told
  const std::wstring native = QDir::toNativeSeparators(at()).toStdWString();
  const auto rights         = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                                &sd, nullptr));
    CHECK(::SetFileSecurityW(native.c_str(), DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  rights(L"D:P(D;;0x4;;;WD)(A;OICI;FA;;;WD)");
  r.tree()->selectionModel()->clearSelection();
  // as a right click on empty space leaves it: the folder shown
  (*r.dialog).*reach(FilesSelection{}) = {at()};
  CHECK(QMetaObject::invokeMethod(r.dialog.get(), "createDirectoryTriggered",
                                  Qt::DirectConnection));
  rights(L"D:P(A;OICI;FA;;;WD)");
  CHECK(!QFileInfo::exists(at("New Folder")));
  CHECK(closer.texts.size() == 1 &&
        closer.texts[0] == "Failed to create \"New Folder\"");

  // the search while there is no model (a removal has put it away): nothing to filter
  auto* search = r.dialog->findChild<QLineEdit*>("instanceFilter");
  QFileSystemModel*& used = (*r.dialog).*reach(FilesModel{});
  QFileSystemModel* model = used;
  used                    = nullptr;
  search->setText("log");
  CHECK(model->nameFilters().isEmpty());
  used = model;

  // nothing to empty without the Overwrite mod
  ModInfo::Ptr& shown    = (*r.dialog).*reach(OverwriteMod{});
  const ModInfo::Ptr mod = shown;
  shown.reset();
  g_removals.clear();
  ((*r.dialog).*reach(Emptying{}))();
  CHECK(g_removals.empty() && QFileInfo::exists(at("a.log")));
  shown = mod;

  // without a layout the window isn't rearranged
  delete r.dialog->layout();
  const int children = r.dialog->findChildren<QWidget*>().size();
  ((*r.dialog).*reach(CardLayout{}))();
  CHECK(r.dialog->findChildren<QWidget*>().size() == children);

  // folders get the themes' icon, files the same as in the Data tab
  QFileIconProvider* icons = mo2FolderIconProvider();
  const auto picture       = [](const QIcon& icon) {
    return icon.pixmap(32, 32).toImage();
  };
  CHECK(picture(icons->icon(QFileIconProvider::Folder)) ==
        picture(FluentIcons::icon(":/MO/gui/folder")));
  CHECK(picture(icons->icon(QFileIconProvider::File)) ==
        picture(QFileIconProvider().icon(QFileIconProvider::File)));
  CHECK(picture(icons->icon(QFileInfo(at("a.log")))) ==
        picture(FluentIcons::file("a.log", false)));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("overwriteinfo_test");
  g_root = kit::scratch("overwriteinfo");

  const std::pair<const char*, void (*)()> parts[] = {
      {"summary", summary},
      {"emptying", emptying},
      {"deleting", deleting},
      {"changingUnderneath", changingUnderneath},
      {"menu", menu},
      {"searching", searching},
      {"odd", odd}};
  const QByteArray only = qgetenv("MO2R_OW_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("overwriteinfo_test");
}
