// MO2 Revamped: tests for forcedloaddialog.cpp and forcedloaddialogwidget.cpp (not shipped),
// the libraries forced into a program: what the window gives back to be saved (added, edited,
// duplicated, removed, half-filled rules), the game plugin's own rules, the file pickers, the
// list's keys and menu and the file's row. The real window layouts; both sources are part of
// this source (the file pickers, Explorer and the dialogs' frame are stand-ins). Offscreen
// platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests forcedload_test
#include "forcedloaddialog.h"
#include "forcedloaddialogwidget.h"

#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "menuutils.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"

#include <utility.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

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

void FluentContentDialog::askFirst(QPushButton*) {}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

// ---- the file pickers and Explorer

namespace
{
QString g_picked;  // empty: cancelled
QStringList g_pickers;
QStringList g_explored;
}  // namespace

class TestFileDialog
{
public:
  enum FileMode
  {
    ExistingFile
  };
  enum Option
  {
    ReadOnly
  };
  TestFileDialog(QWidget*, const QString&, const QString& directory,
                 const QString& filter)
      : m_line(directory + "|" + filter)
  {}
  void setObjectName(const QString& name) { m_line = name + "|" + m_line; }
  void setFileMode(FileMode) {}
  void setOption(Option) {}
  int exec()
  {
    g_pickers << m_line;
    return g_picked.isEmpty() ? QDialog::Rejected : QDialog::Accepted;
  }
  QStringList selectedFiles() const { return {g_picked}; }

private:
  QString m_line;
};

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << QDir::fromNativeSeparators(path);
}
}  // namespace testshell

#define shell testshell
#define QFileDialog TestFileDialog
#include "forcedloaddialog.cpp"
#include "forcedloaddialogwidget.cpp"
#undef QFileDialog
#undef shell

namespace
{
QString g_root;

class Game : public uitest::FakeGame
{
public:
  Game() : FakeGame("Fake Game") {}
  QDir gameDirectory() const override { return QDir(g_root + "/game"); }
};

Game* g_game = nullptr;

using Rules = QList<ExecutableForcedLoadSetting>;

QString text(const Rules& rules)
{
  QStringList lines;
  for (const auto& r : rules) {
    lines << QString("%1|%2|%3%4")
                 .arg(r.process(), r.library(), r.enabled() ? "on" : "off",
                      r.forced() ? "|forced" : "");
  }
  return lines.join(';');
}

Rules sample()
{
  Rules rules;
  rules << ExecutableForcedLoadSetting("skse.exe", "plugin.dll").withEnabled(true);
  rules << ExecutableForcedLoadSetting("game.exe", "tools/other.dll").withEnabled(false);
  rules << ExecutableForcedLoadSetting("game.exe", "needed.dll")
               .withEnabled(true)
               .withForced(true);
  return rules;
}

struct Rig
{
  std::unique_ptr<ForcedLoadDialog> dialog;

  explicit Rig(Rules rules = sample())
  {
    g_picked.clear();
    g_pickers.clear();
    g_explored.clear();
    dialog = std::make_unique<ForcedLoadDialog>(g_game);
    dialog->setValues(rules);
    dialog->show();
    dialog->activateWindow();
    QCoreApplication::processEvents();
  }

  QString values()
  {
    auto v = dialog->values();
    return text(v);
  }
  QListWidget* list() { return dialog->findChild<QListWidget*>("forcedLoadList"); }
  QStringList rows()
  {
    QStringList result;
    for (int i = 0; i < list()->count(); ++i) {
      result << list()->item(i)->text();
    }
    return result;
  }
  QPushButton* button(const QString& label)
  {
    for (QPushButton* b : dialog->findChildren<QPushButton*>()) {
      if (b->text() == label) {
        return b;
      }
    }
    return nullptr;
  }
  QPushButton* tip(const QString& toolTip)
  {
    auto* card = dialog->findChild<QWidget*>("forcedLoadDetailsCard");
    for (QPushButton* b : card->findChildren<QPushButton*>()) {
      if (b->toolTip() == toolTip) {
        return b;
      }
    }
    return nullptr;
  }
  // the library and program fields of the details card
  QLineEdit* field(bool library)
  {
    auto* card = dialog->findChild<QWidget*>("forcedLoadDetailsCard");
    for (QLineEdit* e : card->findChildren<QLineEdit*>()) {
      if (e->placeholderText().startsWith(library ? "A DLL" : "For example")) {
        return e;
      }
    }
    return nullptr;
  }
  QCheckBox* load()
  {
    return dialog->findChild<QWidget*>("forcedLoadDetailsCard")->findChild<QCheckBox*>();
  }
  QStringList labels()
  {
    QStringList result;
    for (QLabel* l : dialog->findChildren<QLabel*>()) {
      if (auto* e = dynamic_cast<FluentPanels::ElidedLabel*>(l)) {
        result << e->fullText();
      } else {
        result << l->text();
      }
    }
    return result;
  }
  bool says(const QString& part) { return labels().join('\n').contains(part); }
};

// picks an entry of the next menu that opens, and keeps what it had
class MenuPicker : public QObject
{
public:
  std::deque<QString> choose;
  QStringList entries, disabled;

  MenuPicker()
  {
    m_timer.setInterval(15);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (!menu) {
        return;
      }
      entries.clear();
      disabled.clear();
      const QString wanted = choose.empty() ? QString() : choose.front();
      if (!choose.empty()) {
        choose.pop_front();
      }
      QAction* target = nullptr;
      for (QAction* a : menu->actions()) {
        if (a->isSeparator()) {
          continue;
        }
        const QString name = a->text().section('\t', 0, 0);
        entries << name;
        if (!a->isEnabled()) {
          disabled << name;
        }
        if (name == wanted) {
          target = a;
        }
      }
      menu->close();
      if (target) {
        target->trigger();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

const char* const Original =
    "skse.exe|plugin.dll|on;game.exe|tools/other.dll|off;game.exe|needed.dll|on|forced";

void shownAndKept()
{
  Rig r;
  CHECK(r.values() == Original);
  CHECK(r.rows() == QStringList({"plugin.dll", "other.dll", "needed.dll"}));
  CHECK(r.list()->currentRow() == 0);
  CHECK(r.field(true)->text() == "plugin.dll");
  CHECK(r.field(false)->text() == "skse.exe");
  CHECK(r.load()->isChecked());
  CHECK(r.says("Loaded into skse.exe"));
  r.list()->setCurrentRow(1);
  CHECK(r.field(true)->text() == "tools/other.dll" && !r.load()->isChecked());
  CHECK(r.list()->item(1)->data(FluentPanels::CaptionRole).toString().contains("Off"));
  // looking changes nothing
  CHECK(r.values() == Original);

  // OK and Cancel
  auto* box = r.dialog->findChild<QDialogButtonBox*>();
  box->button(QDialogButtonBox::Cancel)->click();
  CHECK(r.dialog->result() == QDialog::Rejected);
  r.dialog->show();
  box->button(QDialogButtonBox::Ok)->click();
  CHECK(r.dialog->result() == QDialog::Accepted);

  Rig empty{Rules()};
  CHECK(empty.rows().isEmpty() && empty.values().isEmpty());
  CHECK(empty.says("No library is forced into a program yet"));
  CHECK(!empty.button("Remove")->isEnabled());
  CHECK(!empty.button("Duplicate")->isEnabled());
  empty.button("Remove")->click();
  CHECK(empty.values().isEmpty());
}

void editing()
{
  Rig r;
  r.list()->setCurrentRow(1);
  r.load()->click();
  QLineEdit* library = r.field(true);
  library->selectAll();
  QTest::keyClicks(library, "new/lib.dll");
  QLineEdit* program = r.field(false);
  program->selectAll();
  QTest::keyClicks(program, "tool.exe");
  CHECK(r.rows().value(1) == "lib.dll");
  CHECK(r.values() ==
        "skse.exe|plugin.dll|on;tool.exe|new/lib.dll|on;game.exe|needed.dll|on|forced");
  // the other rules were left alone
  r.list()->setCurrentRow(0);
  CHECK(r.field(true)->text() == "plugin.dll");

  // a new rule is on; without both fields it isn't given back
  r.button("Add library")->click();
  CHECK(r.rows().value(3) == "New library" && r.list()->currentRow() == 3);
  CHECK(r.load()->isChecked() && r.says("Choose the program it goes into"));
  CHECK(r.says("Choose the library first"));
  CHECK(r.values().count(';') == 2);
  QTest::keyClicks(r.field(true), "added.dll");
  CHECK(r.values().count(';') == 2);
  QTest::keyClicks(r.field(false), "   ");
  CHECK(r.values().count(';') == 2);
  r.field(false)->selectAll();
  QTest::keyClicks(r.field(false), "added.exe");
  CHECK(r.values().endsWith(";added.exe|added.dll|on"));

  // Ctrl+N adds too
  for (QShortcut* s : r.dialog->findChildren<QShortcut*>()) {
    if (s->key() == QKeySequence(QKeySequence::New)) {
      emit s->activated();
    }
  }
  CHECK(r.rows().size() == 5);

  // a copy of a rule, its own from then on
  r.list()->setCurrentRow(1);
  r.button("Duplicate")->click();
  CHECK(r.values().endsWith(";tool.exe|new/lib.dll|on"));
  CHECK(r.list()->currentRow() == 5);
  r.field(false)->selectAll();
  QTest::keyClicks(r.field(false), "copy.exe");
  CHECK(r.values().contains("tool.exe|new/lib.dll|on;"));
  CHECK(r.values().endsWith(";copy.exe|new/lib.dll|on"));
}

void removing()
{
  Rig r;
  r.list()->setCurrentRow(1);
  r.button("Remove")->click();
  CHECK(r.values() == "skse.exe|plugin.dll|on;game.exe|needed.dll|on|forced");
  CHECK(r.list()->currentRow() == 1);

  // the game plugin's rule can be turned off, nothing else
  CHECK(!r.button("Remove")->isEnabled());
  CHECK(!r.field(true)->isEnabled() && !r.field(false)->isEnabled());
  CHECK(!r.tip("Browse for the library")->isEnabled());
  CHECK(r.says("The game plugin needs this library"));
  r.list()->setFocus();
  QTest::keyClick(r.list(), Qt::Key_Delete);
  CHECK(r.rows().size() == 2);
  r.load()->click();
  CHECK(r.values().endsWith("game.exe|needed.dll|off|forced"));

  // the Delete key removes the selected rule, the last one leaves the empty state
  r.list()->setCurrentRow(0);
  r.list()->setFocus();
  QCoreApplication::processEvents();
  QTest::keyClick(r.list(), Qt::Key_Delete);
  QCoreApplication::processEvents();
  CHECK(r.values() == "game.exe|needed.dll|off|forced");
  Rig one{Rules{ExecutableForcedLoadSetting("a.exe", "a.dll").withEnabled(true)}};
  one.button("Remove")->click();
  CHECK(one.values().isEmpty() && one.says("No library is forced"));
}

void browsing()
{
  kit::write(g_root + "/game/inside/inside.dll");
  kit::write(g_root + "/game/run.exe");
  kit::write(g_root + "/outside/outside.dll");
  Rig r;
  auto* library = r.tip("Browse for the library");
  auto* program = r.tip("Browse for the program");
  CHECK(library && program);
  if (!(library && program)) {
    return;
  }

  library->click();
  program->click();
  CHECK(r.values() == Original);
  CHECK(g_pickers.size() == 2);
  CHECK(g_pickers.value(0).startsWith("forcedLibraryFilePicker|"));
  CHECK(g_pickers.value(0).endsWith("(*.dll)"));
  CHECK(g_pickers.value(1).startsWith("forcedProcessFilePicker|"));
  CHECK(g_pickers.value(1).contains("/game|"));

  // inside the game folder the path is relative to it, outside it is kept whole
  g_picked = g_root + "/game/inside/inside.dll";
  library->click();
  CHECK(r.values().startsWith("skse.exe|inside/inside.dll|on;"));
  CHECK(r.field(true)->text() == "inside/inside.dll");
  g_picked = g_root + "/outside/outside.dll";
  library->click();
  CHECK(r.values().startsWith("skse.exe|" + g_picked + "|on;"));
  // a program by its file name only
  g_picked = g_root + "/game/run.exe";
  program->click();
  CHECK(r.values().startsWith("run.exe|"));

  // a file that went away meanwhile is not taken
  const QString before = r.values();
  g_picked             = g_root + "/game/gone.dll";
  kit::logLines().clear();
  library->click();
  CHECK(kit::logHas("does not exist"));
  g_picked = g_root + "/game/gone.exe";
  program->click();
  CHECK(kit::logHas("does not exist"));
  CHECK(r.values() == before);
}

void filesAndMenu()
{
  kit::write(g_root + "/game/plugin.dll");
  QFile::remove(g_root + "/game/tools/other.dll");
  Rig r;
  MenuPicker menu;
  auto* show = [&]() -> QToolButton* {
    auto* card = r.dialog->findChild<QWidget*>("forcedLoadDetailsCard");
    return card->findChild<QToolButton*>();
  }();
  CHECK(r.says(QDir::toNativeSeparators(g_root + "/game/plugin.dll")));
  CHECK(show != nullptr);
  if (show) {
    show->click();
    CHECK(g_explored == QStringList{g_root + "/game/plugin.dll"});
    r.list()->setCurrentRow(1);
    CHECK(r.says("Not found: "));
    show->click();
    CHECK(g_explored.size() == 1);
  }
  g_explored.clear();

  const auto open = [&](int row, const QString& entry) {
    menu.choose = {entry};
    const QPoint at = row < 0 ? QPoint(5, r.list()->viewport()->height() - 3)
                              : r.list()->visualItemRect(r.list()->item(row)).center();
    emit r.list()->customContextMenuRequested(at);
    QCoreApplication::processEvents();
  };

  open(-1, {});
  CHECK(menu.entries == QStringList{"Add library"});
  open(-1, "Add library");
  CHECK(r.rows().size() == 4);

  open(0, {});
  CHECK(menu.entries.contains("Turn off") && menu.entries.contains("Remove"));
  CHECK(menu.disabled.isEmpty());
  CHECK(r.list()->currentRow() == 0);
  open(0, "Show in folder");
  CHECK(g_explored == QStringList{g_root + "/game/plugin.dll"});
  open(0, "Turn off");
  CHECK(r.values().startsWith("skse.exe|plugin.dll|off;"));
  open(0, "Turn on");
  CHECK(r.values().startsWith("skse.exe|plugin.dll|on;"));
  open(1, {});
  CHECK(menu.disabled.contains("Show in folder"));
  open(2, {});
  CHECK(menu.disabled.contains("Remove"));
  open(0, "Duplicate");
  CHECK(r.values().endsWith(";skse.exe|plugin.dll|on"));
  open(1, "Remove");
  CHECK(!r.values().contains("other.dll"));

  // the help window
  QStringList seen;
  QTimer closer;
  QObject::connect(&closer, &QTimer::timeout, [&] {
    if (auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
      seen << d->objectName();
      d->findChild<QPushButton*>()->click();
    }
  });
  closer.start(20);
  r.dialog->findChild<QToolButton*>("instanceHelpButton")->click();
  CHECK(seen == QStringList{"ForcedLoadHelpDialog"});
}

// the table behind the cards: its selection when the list has none, and a row without a
// rule
void tableRows()
{
  Rig r;
  auto* table = r.dialog->findChild<QTableWidget*>("tableWidget");
  CHECK(table != nullptr);
  if (table == nullptr) {
    return;
  }
  r.list()->setCurrentRow(-1);
  table->selectRow(0);
  CHECK(QMetaObject::invokeMethod(r.dialog.get(), "removeSelectedRules"));
  CHECK(r.values() == "game.exe|tools/other.dll|off;game.exe|needed.dll|on|forced");

  // a row with no rule in it keeps its place in the list, empty, and its menu offers
  // only adding
  table->insertRow(table->rowCount());
  r.list()->setCurrentRow(0);
  r.load()->click();
  CHECK(r.rows().size() == 3 && r.rows().last().isEmpty());
  QStringList offered;
  QTimer closer;
  QObject::connect(&closer, &QTimer::timeout, [&] {
    if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      for (QAction* a : menu->actions()) {
        offered << a->text().section('\t', 0, 0);
      }
      menu->close();
    }
  });
  closer.start(20);
  emit r.list()->customContextMenuRequested(
      r.list()->visualItemRect(r.list()->item(2)).center());
  QTest::qWait(60);
  CHECK(offered.isEmpty() || offered == QStringList{"Add library"});

  // a heading for a group that isn't there, or without a column to put it in
  addRulesGroupHeading(nullptr);
  QGroupBox bare("Bare");
  addRulesGroupHeading(&bare);
  CHECK(bare.title() == "Bare");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("forcedload_test");
  g_root = kit::scratch("forcedload");
  QDir().mkpath(g_root + "/game");
  Game game;
  g_game = &game;

  shownAndKept();
  editing();
  removing();
  browsing();
  filesAndMenu();
  tableRows();

  QDir(g_root).removeRecursively();
  return kit::finish("forcedload_test");
}
