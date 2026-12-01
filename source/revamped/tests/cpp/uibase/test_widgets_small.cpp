// MO2 Revamped: tests for the small uibase widget helpers (not shipped), on the private
// desktop: EventFilter, LinkLabel, LineEditClear, ExpanderWidget, setCustomizableColumns
// (its header menu is driven from a timer) and SortableTreeWidget.
// Build and run: powershell -File run.ps1 -Only widgets_small   (from this folder)
#include "../drag_seam.h"
#include "test_common.h"

#include <QApplication>
#include <QCheckBox>
#include <QDataStream>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QWidget>

#include <eventfilter.h>
#include <expanderwidget.h>
#include <lineeditclear.h>
#include <linklabel.h>
#include <sortabletreewidget.h>
#include <widgetutility.h>

#include <QDrag>
#include <QDropEvent>
#include <QMimeData>
#include <QTreeWidget>

using namespace MOBase;

static void eventFilter()
{
  std::printf("== eventFilter\n");
  QObject target;
  int seen     = 0;
  bool answer  = false;
  QObject* who = nullptr;
  EventFilter f(&target, [&](QObject* o, QEvent* e) {
    if (e->type() == QEvent::User) {
      ++seen;
      who = o;
      return answer;
    }
    return false;
  });
  CHECK(f.parent() == &target);
  target.installEventFilter(&f);
  QEvent ev(QEvent::User);
  QCoreApplication::sendEvent(&target, &ev);
  CHECK(seen == 1);
  CHECK(who == &target);
  answer = false;
  CHECK(f.eventFilter(&target, &ev) == false);
  answer = true;
  CHECK(f.eventFilter(&target, &ev) == true);
  CHECK(seen == 3);
}

static void linkLabel()
{
  std::printf("== linkLabel\n");
  LinkLabel a;
  CHECK(!a.linkColor().isValid());
  a.setLinkColor(QColor(10, 20, 30));
  CHECK(a.linkColor() == QColor(10, 20, 30));
  CHECK(qApp->palette().color(QPalette::Link) == QColor(10, 20, 30));
  CHECK(qApp->palette().color(QPalette::LinkVisited) == QColor(10, 20, 30));
  // the colour is shared by every label
  LinkLabel b;
  CHECK(b.linkColor() == QColor(10, 20, 30));
  // the same colour again changes nothing
  qApp->setPalette(QPalette());
  a.setLinkColor(QColor(10, 20, 30));
  CHECK(qApp->palette().color(QPalette::Link) != QColor(10, 20, 30));
  b.setLinkColor(QColor(200, 100, 50));
  CHECK(a.linkColor() == QColor(200, 100, 50));
  CHECK(qApp->palette().color(QPalette::Link) == QColor(200, 100, 50));
  // as a Q_PROPERTY, the way a .qss sets it
  CHECK(a.setProperty("linkColor", QColor(1, 2, 3)));
  CHECK(b.property("linkColor").value<QColor>() == QColor(1, 2, 3));
}

static void lineEditClear()
{
  std::printf("== lineEditClear\n");
  LineEditClear e;
  e.resize(200, 30);
  e.show();
  QToolButton* button = e.findChild<QToolButton*>();
  CHECK(button != nullptr);
  if (button == nullptr) {
    return;
  }
  CHECK(!button->isVisible());
  e.setText("abc");
  CHECK(button->isVisible());
  // the button sits at the right edge, centred vertically (resizeEvent)
  e.resize(300, 40);
  QCoreApplication::processEvents();
  CHECK(button->geometry().right() < e.rect().right());
  CHECK(button->geometry().left() > e.width() / 2);
  CHECK(std::abs(button->geometry().center().y() - e.rect().center().y()) <= 2);
  // clicking clears the text and hides the button again
  button->click();
  CHECK(e.text().isEmpty());
  CHECK(!button->isVisible());
  e.setText("x");
  CHECK(button->isVisible());
  e.setText("");
  CHECK(!button->isVisible());
  // the style sheet leaves room for the button
  CHECK(e.styleSheet().contains("padding-right"));
  CHECK(!e.grab().isNull());
}

static void expander()
{
  std::printf("== expander\n");
  QWidget host;
  host.show();
  QToolButton button(&host);
  QWidget content(&host);

  ExpanderWidget empty;
  CHECK(empty.button() == nullptr);
  CHECK(!empty.opened());

  ExpanderWidget ex(&button, &content);
  CHECK(ex.button() == &button);
  CHECK(!ex.opened());
  CHECK(button.arrowType() == Qt::RightArrow);
  CHECK(button.toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
  CHECK(content.isHidden());

  std::vector<bool> about, done;
  QObject::connect(&ex, &ExpanderWidget::aboutToToggle, [&](bool b) {
    about.push_back(b);
  });
  QObject::connect(&ex, &ExpanderWidget::toggled, [&](bool b) {
    done.push_back(b);
  });

  button.click();
  CHECK(ex.opened());
  CHECK(button.arrowType() == Qt::DownArrow);
  CHECK(content.isVisible());
  CHECK(about == std::vector<bool>({true}));
  CHECK(done == std::vector<bool>({true}));
  // setting the state it already has: no signals
  ex.toggle(true);
  CHECK(about.size() == 1 && done.size() == 1);
  button.click();
  CHECK(!ex.opened());
  CHECK(content.isHidden());
  CHECK(button.arrowType() == Qt::RightArrow);
  CHECK(about.size() == 2 && !about[1] && done.size() == 2);
  ex.toggle(false);
  CHECK(done.size() == 2);
  ex.toggle();
  CHECK(ex.opened());

  // state round trip
  const QByteArray saved = ex.saveState();
  ex.toggle(false);
  ex.restoreState(saved);
  CHECK(ex.opened());
  ex.restoreState(QByteArray());  // unreadable: left as it is
  CHECK(ex.opened());
  QByteArray closed;
  {
    QDataStream s(&closed, QIODevice::WriteOnly);
    s << false;
  }
  ex.restoreState(closed);
  CHECK(!ex.opened());

  // set() on an empty one, opened from the start
  QToolButton b2(&host);
  QWidget c2(&host);
  empty.set(&b2, &c2, true);
  CHECK(empty.opened());
  CHECK(c2.isVisible());
  CHECK(b2.arrowType() == Qt::DownArrow);
}


// exposes the protected drop handling
struct Probe : SortableTreeWidget
{
  using SortableTreeWidget::SortableTreeWidget;
  using SortableTreeWidget::indexFromItem;
  bool drop(QTreeWidgetItem* parent, int index)
  {
    return dropMimeData(parent, index, nullptr, Qt::MoveAction);
  }
  Qt::DropActions actions() const { return supportedDropActions(); }
  void dropEv(QDropEvent* e) { dropEvent(e); }
};

static QString order(QTreeWidgetItem* parent, QTreeWidget& t)
{
  QStringList out;
  const int n = parent ? parent->childCount() : t.topLevelItemCount();
  for (int i = 0; i < n; ++i) {
    out << (parent ? parent->child(i) : t.topLevelItem(i))->text(0);
  }
  return out.join(",");
}

static void fill(Probe& t)
{
  t.clear();
  t.setColumnCount(2);
  for (const char* n : {"a", "b", "c", "d"}) {
    t.addTopLevelItem(new QTreeWidgetItem(QStringList{n, "x"}));
  }
  auto* g = new QTreeWidgetItem(QStringList{"g", "x"});
  t.addTopLevelItem(g);
  g->addChild(new QTreeWidgetItem(QStringList{"g1", "x"}));
  g->addChild(new QTreeWidgetItem(QStringList{"g2", "x"}));
  t.expandAll();
}

static void sortable()
{
  std::printf("== sortable\n");
  Probe t;
  CHECK(t.actions() == Qt::CopyAction);
  int moved = 0;
  QObject::connect(&t, &SortableTreeWidget::itemsMoved, [&] { ++moved; });

  // top level: move "a" before "c"
  fill(t);
  t.topLevelItem(0)->setSelected(true);
  CHECK(t.drop(nullptr, 2));
  CHECK_STR(order(nullptr, t), "b,c,a,d,g");
  CHECK(moved == 1);

  // append (index -1)
  fill(t);
  t.topLevelItem(1)->setSelected(true);
  CHECK(t.drop(nullptr, -1));
  CHECK_STR(order(nullptr, t), "a,c,d,g,b");

  // two selected rows move together (a row's second column is skipped)
  fill(t);
  t.selectionModel()->select(t.model()->index(0, 0),
                             QItemSelectionModel::Select | QItemSelectionModel::Rows);
  t.selectionModel()->select(t.model()->index(1, 0),
                             QItemSelectionModel::Select | QItemSelectionModel::Rows);
  CHECK(t.selectionModel()->selectedIndexes().size() == 4);
  CHECK(t.drop(nullptr, 4));
  CHECK(order(nullptr, t).contains("a") && order(nullptr, t).contains("b"));
  CHECK(t.topLevelItemCount() == 5);

  // dropping onto the selected item itself is refused
  fill(t);
  t.topLevelItem(0)->setSelected(true);
  moved = 0;
  CHECK(!t.drop(t.topLevelItem(0), 0));
  CHECK(moved == 0);

  // into a branch: insert at an index, and append
  fill(t);
  QTreeWidgetItem* g = t.topLevelItem(4);
  t.topLevelItem(0)->setSelected(true);
  CHECK(t.drop(g, 1));
  CHECK_STR(order(g, t), "g1,a,g2");
  fill(t);
  g = t.topLevelItem(4);
  t.topLevelItem(0)->setSelected(true);
  CHECK(t.drop(g, -1));
  CHECK_STR(order(g, t), "g1,g2,a");

  // a child moved out to the top level
  fill(t);
  g = t.topLevelItem(4);
  g->child(1)->setSelected(true);
  CHECK(t.drop(nullptr, 0));
  CHECK_STR(order(nullptr, t), "g2,a,b,c,d,g");
  CHECK_STR(order(t.topLevelItem(5), t), "g1");

  // local moves only: across branches refused, inside one allowed
  t.setLocalMoveOnly(true);
  fill(t);
  g = t.topLevelItem(4);
  t.topLevelItem(0)->setSelected(true);
  CHECK(!t.drop(g, 0));
  CHECK_STR(order(g, t), "g1,g2");
  fill(t);
  g = t.topLevelItem(4);
  g->child(0)->setSelected(true);
  CHECK(t.drop(g, 2));
  CHECK_STR(order(g, t), "g2,g1");
  t.setLocalMoveOnly(false);

  // items that can't expand are never put on a sub level: they go to the parent's row
  fill(t);
  t.setItemsExpandable(false);
  t.topLevelItem(0)->setSelected(true);
  CHECK(t.drop(t.topLevelItem(2), 0));
  CHECK_STR(order(nullptr, t), "b,c,a,d,g");
  t.setItemsExpandable(true);

  // a branch and one of its own children both selected: the child goes with its parent, so
  // by the time its turn comes it is no item any more
  fill(t);
  t.clearSelection();
  g = t.topLevelItem(4);
  t.selectionModel()->select(t.indexFromItem(g->child(0)), QItemSelectionModel::Select);
  t.selectionModel()->select(t.indexFromItem(g), QItemSelectionModel::Select);
  CHECK(t.drop(nullptr, 0));
  CHECK(t.topLevelItemCount() == 5);
  CHECK(t.topLevelItem(0)->text(0) == "g");

  // dropEvent: a drag from somewhere else is ignored
  fill(t);
  QMimeData mime;
  QDropEvent ev(QPointF(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
  t.topLevelItem(0)->setSelected(true);
  moved = 0;
  t.dropEv(&ev);
  CHECK(moved == 0);
  CHECK_STR(order(nullptr, t), "a,b,c,d,g");

  // a drag of the tree's own, dropped under the last row: the selection moves there
  {
    t.resize(300, 600);
    dragseam::DragFrom drag(&t);
    QDropEvent own(QPointF(5, 500), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    own.ignore();
    t.dropEv(&own);
    CHECK(own.isAccepted());
    CHECK(moved == 1);
    CHECK_STR(order(nullptr, t), "b,c,d,g,a");
  }
}

static QStandardItemModel* columnsModel(QObject* parent)
{
  auto* m = new QStandardItemModel(1, 4, parent);
  m->setHorizontalHeaderLabels({"Name", "Alpha", "Beta", "Gamma"});
  // Beta can't be switched on once hidden: EnabledColumnRole false
  m->setHeaderData(2, Qt::Horizontal, false, EnabledColumnRole);
  m->setHeaderData(3, Qt::Horizontal, true, EnabledColumnRole);
  return m;
}

static void customizableColumns()
{
  std::printf("== customizableColumns\n");
  QTreeView view;
  view.setModel(columnsModel(&view));
  view.resize(400, 200);
  view.show();
  setCustomizableColumns(&view);
  CHECK(view.header()->sectionsMovable());
  CHECK(view.header()->contextMenuPolicy() == Qt::CustomContextMenu);

  view.header()->setSectionHidden(1, true);
  view.header()->setSectionHidden(2, true);

  struct Seen
  {
    int boxes = 0;
    std::vector<bool> checked, enabled;
    QStringList names;
  } seen;

  QTimer t;
  t.setInterval(30);
  t.setSingleShot(false);
  QObject::connect(&t, &QTimer::timeout, [&] {
    QWidget* popup = QApplication::activePopupWidget();
    auto* menu     = qobject_cast<QMenu*>(popup);
    if (menu == nullptr) {
      return;
    }
    t.stop();
    const auto boxes = menu->findChildren<QCheckBox*>();
    seen.boxes       = int(boxes.size());
    for (auto* b : boxes) {
      seen.names << b->text();
      seen.checked.push_back(b->isChecked());
      seen.enabled.push_back(b->isEnabled());
    }
    // switch Alpha (hidden, enabled) on and Gamma (visible) off; Beta is disabled
    for (auto* b : boxes) {
      if (b->text() == "Alpha" || b->text() == "Gamma") {
        b->click();
      }
    }
    menu->close();
  });
  t.start();
  emit view.header()->customContextMenuRequested(QPoint(5, 5));
  CHECK(seen.boxes == 3);
  CHECK_STR(seen.names.join(","), "Alpha,Beta,Gamma");
  CHECK(seen.checked == std::vector<bool>({false, false, true}));
  CHECK(seen.enabled == std::vector<bool>({true, false, true}));
  CHECK(!view.header()->isSectionHidden(1));
  CHECK(view.header()->isSectionHidden(2));
  CHECK(view.header()->isSectionHidden(3));
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  eventFilter();
  linkLabel();
  lineEditClear();
  expander();
  customizableColumns();
  sortable();
  return uitest::finish("test_widgets_small");
}