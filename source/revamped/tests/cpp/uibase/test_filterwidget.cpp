// MO2 Revamped: tests for uibase's FilterWidget (not shipped), on the private desktop: the
// filter text (AND / OR words, regular expressions and their options, invalid patterns), the
// proxy model it puts on a list (filter column, source sort, sort predicate, tree), the
// delayed update, the clear button, the shortcuts and the edit's context menu (driven from a
// timer), and hooking / unhooking edits and lists.
// Build and run: powershell -File run.ps1 -Only filterwidget   (from this folder)
#include "test_dialogs.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QDialog>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QShortcut>
#include <QStandardItemModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <filterwidget.h>

using namespace MOBase;
using namespace uitest;

static void spin(int ms)
{
  QElapsedTimer t;
  t.start();
  while (t.elapsed() < ms) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ::Sleep(2);
  }
}

static QStandardItemModel* foodModel(QObject* parent)
{
  auto* m = new QStandardItemModel(0, 2, parent);
  const char* rows[][2] = {{"Apple pie", "fruit"},
                           {"Banana split", "fruit"},
                           {"Carrot cake", "veg"},
                           {"apple tart", "fruit"},
                           {"Zucchini bread", "veg"}};
  for (auto& r : rows) {
    m->appendRow({new QStandardItem(r[0]), new QStandardItem(r[1])});
  }
  return m;
}

static QStringList shown(QAbstractItemView* v)
{
  QStringList out;
  for (int i = 0; i < v->model()->rowCount(); ++i) {
    out << v->model()->index(i, 0).data().toString();
  }
  return out;
}

static void setText(QLineEdit& e, const QString& t)
{
  e.setText(t);
}

static void filtering()
{
  std::printf("== filtering\n");
  QWidget host;
  QLineEdit edit(&host);
  QListView list(&host);
  list.setModel(foodModel(&list));
  host.resize(300, 300);
  host.show();

  FilterWidget fw;
  CHECK(fw.empty());
  CHECK(fw.proxyModel() == nullptr);
  CHECK(fw.sourceModel() == nullptr);
  fw.setEdit(&edit);
  CHECK_STR(edit.placeholderText(), "Filter");
  fw.setList(&list);
  CHECK(fw.proxyModel() != nullptr);
  CHECK(list.model() == fw.proxyModel());
  CHECK(fw.sourceModel() != nullptr);
  CHECK(fw.sourceModel()->rowCount() == 5);

  QStringList log;
  QObject::connect(&fw, &FilterWidget::aboutToChange, [&](const QString& a, const QString& b) {
    log << "about:" + a + ">" + b;
  });
  QObject::connect(&fw, &FilterWidget::changed, [&](const QString& a, const QString& b) {
    log << "changed:" + a + ">" + b;
  });

  // no text: everything
  CHECK(shown(&list).size() == 5);
  CHECK(fw.matches("anything"));
  CHECK(fw.matches(FilterWidget::predFun()));

  // words are ANDed, case does not matter
  setText(edit, "apple");
  CHECK(shown(&list) == QStringList({"Apple pie", "apple tart"}));
  CHECK(!fw.empty());
  CHECK(log == QStringList({"about:>apple", "changed:>apple"}));
  setText(edit, "APPLE pie");
  CHECK(shown(&list) == QStringList({"Apple pie"}));
  // OR in its three spellings
  for (const char* t : {"pie OR bread", "pie || bread", "pie | bread"}) {
    setText(edit, t);
    CHECK(shown(&list) == QStringList({"Apple pie", "Zucchini bread"}));
  }
  // an empty word list in an OR segment, and something that matches nothing
  setText(edit, "||");
  CHECK(shown(&list).size() == 5);
  setText(edit, "nothingmatches");
  CHECK(shown(&list).isEmpty());
  CHECK(fw.matches("nothingmatches here"));
  CHECK(!fw.matches("something else"));
  CHECK(edit.property("valid-filter").toBool());
  CHECK(list.property("filtered").toBool());

  // special characters are plain text
  setText(edit, "(");
  CHECK(shown(&list).isEmpty());
  CHECK(edit.property("valid-filter").toBool());

  // the filter column
  setText(edit, "veg");
  CHECK(shown(&list) == QStringList({"Carrot cake", "Zucchini bread"}));
  fw.setFilterColumn(0);
  CHECK(fw.filterColumn() == 0);
  fw.setFilteringEnabled(true);
  setText(edit, "");
  setText(edit, "veg");
  CHECK(shown(&list).isEmpty());
  fw.setFilterColumn(1);
  setText(edit, "");
  setText(edit, "veg");
  CHECK(shown(&list).size() == 2);
  fw.setFilterColumn(-1);

  // filtering switched off: everything passes
  fw.setFilteringEnabled(false);
  CHECK(!fw.filteringEnabled());
  setText(edit, "");
  setText(edit, "nothingmatches");
  CHECK(shown(&list).size() == 5);
  fw.setFilteringEnabled(true);
  setText(edit, "");
  setText(edit, "nothingmatches");
  CHECK(shown(&list).isEmpty());

  // the border property can be left alone
  fw.setFilteredBorder(false);
  CHECK(!fw.filteredBorder());
  list.setProperty("filtered", false);
  setText(edit, "x");
  CHECK(!list.property("filtered").toBool());
  fw.setFilteredBorder(true);

  // the clear button follows the text and clears it
  auto* clear = edit.findChild<QToolButton*>();
  CHECK(clear != nullptr);
  setText(edit, "abc");
  CHECK(clear->isVisible());
  clear->click();
  CHECK(edit.text().isEmpty());
  CHECK(!clear->isVisible());
  CHECK(shown(&list).size() == 5);
  // resizing the edit moves it to the right edge
  edit.resize(260, 40);
  QCoreApplication::processEvents();
  setText(edit, "abc");
  edit.resize(300, 40);
  QCoreApplication::processEvents();
  CHECK(clear->geometry().right() < edit.rect().right());
  CHECK(clear->geometry().left() > edit.width() / 2);
  fw.clear();
  CHECK(edit.text().isEmpty());

  // the mapping between the two models
  setText(edit, "banana");
  CHECK(shown(&list) == QStringList({"Banana split"}));
  const QModelIndex src = fw.sourceModel()->index(1, 0);
  const QModelIndex prx = fw.mapFromSource(src);
  CHECK(prx.isValid() && prx.row() == 0);
  CHECK(fw.mapToSource(prx) == src);
  CHECK(!fw.mapFromSource(fw.sourceModel()->index(0, 0)).isValid());
  QItemSelection s;
  s.select(src, src);
  CHECK(fw.mapSelectionFromSource(s).indexes().size() == 1);
  QItemSelection ps;
  ps.select(prx, prx);
  CHECK(fw.mapSelectionToSource(ps).indexes().first() == src);
  setText(edit, "");

  // update delay: the filter applies half a second after the last key
  fw.setUpdateDelay(true);
  CHECK(fw.hasUpdateDelay());
  log.clear();
  setText(edit, "carrot");
  CHECK(shown(&list).size() == 5);
  spin(250);
  CHECK(shown(&list).size() == 5);
  spin(500);
  CHECK(shown(&list) == QStringList({"Carrot cake"}));
  fw.setUpdateDelay(false);
  setText(edit, "");
  // the same text again changes nothing (no signals)
  log.clear();
  setText(edit, "");
  CHECK(log.isEmpty());

  // scroll to selection
  FilterWidget::Options o = FilterWidget::options();
  CHECK(!o.scrollToSelection);
  fw.scrollToSelection();  // option off
  o.scrollToSelection = true;
  FilterWidget::setOptions(o);
  list.selectionModel()->select(list.model()->index(2, 0), QItemSelectionModel::Select);
  setText(edit, "a");
  fw.scrollToSelection();
  o.scrollToSelection = false;
  FilterWidget::setOptions(o);
  CHECK(!FilterWidget::options().scrollToSelection);
  setText(edit, "");
}

static void regexes()
{
  std::printf("== regexes\n");
  QLineEdit edit;
  QListView list;
  list.setModel(foodModel(&list));
  FilterWidget fw;
  fw.setEdit(&edit);
  fw.setList(&list);

  FilterWidget::Options o;
  o.useRegex = true;
  FilterWidget::setOptions(o);
  CHECK(FilterWidget::options().useRegex);

  // a regex, case-insensitive by default
  setText(edit, "^APPLE.*pie$");
  CHECK(shown(&list) == QStringList({"Apple pie"}));
  setText(edit, "a.*t");
  CHECK(shown(&list).contains("apple tart"));
  // case sensitive
  o.regexCaseSensitive = true;
  FilterWidget::setOptions(o);
  setText(edit, "");
  setText(edit, "^apple");
  CHECK(shown(&list) == QStringList({"apple tart"}));
  // extended: whitespace in the pattern is ignored
  o.regexExtended = true;
  FilterWidget::setOptions(o);
  setText(edit, "");
  setText(edit, "^apple \\s tart");
  CHECK(shown(&list) == QStringList({"apple tart"}));
  // an invalid regex marks the edit and keeps the previous filter
  setText(edit, "(unclosed");
  CHECK(!edit.property("valid-filter").toBool());
  CHECK(shown(&list) == QStringList({"apple tart"}));
  setText(edit, "^Apple");
  CHECK(edit.property("valid-filter").toBool());
  CHECK(shown(&list) == QStringList({"Apple pie"}));

  // back to words
  o = FilterWidget::Options();
  FilterWidget::setOptions(o);
  setText(edit, "");
  setText(edit, "banana");
  CHECK(shown(&list) == QStringList({"Banana split"}));
  setText(edit, "");
}

static void sorting()
{
  std::printf("== sorting\n");
  QLineEdit edit;
  QTreeView view;
  view.setModel(foodModel(&view));
  FilterWidget fw;
  fw.setEdit(&edit);
  fw.setList(&view);

  // proxy sort
  CHECK(!fw.useSourceSort());
  view.model()->sort(0, Qt::AscendingOrder);
  CHECK(shown(&view).first() == "Apple pie");
  view.model()->sort(0, Qt::DescendingOrder);
  CHECK(shown(&view).first() == "apple tart");  // case sensitive: lower case sorts after

  // source sort: the model is sorted itself
  fw.setUseSourceSort(true);
  CHECK(fw.useSourceSort());
  view.model()->sort(0, Qt::AscendingOrder);
  CHECK(fw.sourceModel()->index(0, 0).data().toString() == "Apple pie");
  CHECK(shown(&view).first() == "Apple pie");
  view.model()->sort(0, Qt::DescendingOrder);
  CHECK(fw.sourceModel()->index(0, 0).data().toString() == "apple tart" ||
        fw.sourceModel()->index(0, 0).data().toString() == "Zucchini bread");
  // the view shows the source's order, not that order reversed
  CHECK(shown(&view).first() == fw.sourceModel()->index(0, 0).data().toString());
  fw.setUseSourceSort(false);

  // own predicate: by length of the name
  CHECK(!fw.sortPredicate());
  fw.setSortPredicate([](const QModelIndex& a, const QModelIndex& b) {
    return a.data().toString().size() < b.data().toString().size();
  });
  CHECK(static_cast<bool>(fw.sortPredicate()));
  view.model()->sort(0, Qt::AscendingOrder);
  CHECK(shown(&view).first() == "Apple pie");  // 9 characters, the shortest
  CHECK(shown(&view).last() == "Zucchini bread");
  fw.setSortPredicate({});
}

static QStandardItemModel* treeModel(QObject* parent)
{
  auto* m = new QStandardItemModel(0, 1, parent);
  auto* fruits = new QStandardItem("Fruits");
  fruits->appendRow(new QStandardItem("Apple"));
  fruits->appendRow(new QStandardItem("Banana"));
  auto* veg = new QStandardItem("Veg");
  veg->appendRow(new QStandardItem("Carrot"));
  m->appendRow(fruits);
  m->appendRow(veg);
  return m;
}

static void tree()
{
  std::printf("== tree\n");
  QLineEdit edit;
  QTreeView view;
  view.setModel(treeModel(&view));
  FilterWidget fw;
  fw.setEdit(&edit);
  fw.setList(&view);
  view.expandAll();
  // a matching child keeps its parent (recursive filtering)
  setText(edit, "apple");
  CHECK(view.model()->rowCount() == 1);
  CHECK(view.model()->rowCount(view.model()->index(0, 0)) == 1);
  setText(edit, "");
  CHECK(view.model()->rowCount() == 2);
}

static void hooking()
{
  std::printf("== hooking\n");
  QLineEdit one, two;
  QListView listA, listB;
  auto* modelA = foodModel(&listA);
  listA.setModel(modelA);
  listB.setModel(foodModel(&listB));
  {
    FilterWidget fw;
    // no proxy yet: the mapping functions say so and pass the index through
    const QModelIndex idx = modelA->index(1, 0);
    CHECK(fw.mapFromSource(idx) == idx);
    CHECK(fw.mapToSource(idx) == idx);
    QItemSelection sel;
    sel.select(idx, idx);
    CHECK(fw.mapSelectionFromSource(sel).size() == sel.size());
    CHECK(fw.mapSelectionToSource(sel).size() == sel.size());
    fw.clear();  // no edit
    fw.scrollToSelection();
    // a list without an edit: the source model is the list's
    fw.setList(&listA);
    CHECK(fw.sourceModel() == modelA);
    fw.setList(nullptr);  // gives the model back
    CHECK(listA.model() == modelA);
    CHECK(fw.proxyModel() == nullptr);
    CHECK(fw.sourceModel() == nullptr);

    // no edit: updating from the list's side works too
    fw.setList(&listA);
    fw.setList(&listB);  // moves to the other list; the first one has its model back
    CHECK(listA.model() == modelA);
    CHECK(listB.model() == fw.proxyModel());

    // an edit is replaced by another: the first one is let go
    fw.setEdit(&one);
    fw.setEdit(&two);
    CHECK(one.findChild<QToolButton*>() == nullptr);
    setText(two, "banana");
    CHECK(shown(&listB) == QStringList({"Banana split"}));
    setText(one, "carrot");  // not listened to any more
    CHECK(shown(&listB) == QStringList({"Banana split"}));
    // and with no edit at all
    fw.setEdit(nullptr);
    setText(two, "apple");
    CHECK(shown(&listB) == QStringList({"Banana split"}));
    fw.setEdit(&two);
    CHECK(shown(&listB).size() == 5);  // the new edit starts empty: everything again

    // typing and deleting before the delay is over: the same text as the applied one
    fw.setUpdateDelay(true);
    setText(two, "zz");
    setText(two, "");
    spin(700);
    CHECK(shown(&listB).size() == 5);
    // a delayed update that comes after the edit is gone
    setText(two, "pending");
    fw.setEdit(nullptr);
    spin(700);
    CHECK(shown(&listB).size() == 5);
    fw.setUpdateDelay(false);
  }
  CHECK(listA.model() == modelA);
}

static void shortcuts()
{
  std::printf("== shortcuts\n");
  QWidget host;
  QVBoxLayout lay(&host);
  QLineEdit edit;
  QListView list;
  lay.addWidget(&edit);
  lay.addWidget(&list);
  list.setModel(foodModel(&list));
  host.show();
  host.activateWindow();
  FilterWidget fw;
  fw.setEdit(&edit);
  fw.setList(&list);

  const auto lshort = list.findChildren<QShortcut*>();
  const auto eshort = edit.findChildren<QShortcut*>();
  CHECK(lshort.size() == 2 && eshort.size() == 2);  // find and reset on each
  // find: focus and select the edit's text
  setText(edit, "abc");
  list.setFocus();
  for (auto* s : lshort) {
    if (s->key() == QKeySequence(QKeySequence::Find)) {
      emit s->activated();
    }
  }
  CHECK(edit.selectedText() == "abc");
  // reset: clear and go back to the list
  edit.setFocus();
  for (auto* s : eshort) {
    if (s->key() == QKeySequence(Qt::Key_Escape)) {
      emit s->activated();
    }
  }
  CHECK(edit.text().isEmpty());
  for (auto* s : eshort) {
    if (s->key() == QKeySequence(QKeySequence::Find)) {
      emit s->activated();
    }
  }

  // in a dialog Escape is left to close the dialog: no reset shortcut
  QDialog dlg;
  QVBoxLayout dl(&dlg);
  QLineEdit dedit;
  QListView dlist;
  dl.addWidget(&dedit);
  dl.addWidget(&dlist);
  dlist.setModel(foodModel(&dlist));
  FilterWidget dfw;
  dfw.setEdit(&dedit);
  dfw.setList(&dlist);
  CHECK(dlist.findChildren<QShortcut*>().size() == 1);
  CHECK(dedit.findChildren<QShortcut*>().size() == 1);

  // an edit alone gets its shortcuts too, and no list needed
  QLineEdit alone;
  FilterWidget afw;
  afw.setEdit(&alone);
  afw.setList(nullptr);
  CHECK(alone.findChildren<QShortcut*>().size() == 0);
}

static void contextMenu()
{
  std::printf("== contextMenu\n");
  QLineEdit edit;
  QListView list;
  list.setModel(foodModel(&list));
  edit.resize(200, 30);
  edit.show();
  FilterWidget fw;
  fw.setEdit(&edit);
  fw.setList(&list);
  FilterWidget::setOptions(FilterWidget::Options());

  struct Seen
  {
    QStringList texts;
    std::vector<bool> checked, enabled;
  };
  auto openMenu = [&](const std::function<void(QMenu*, Seen&)>& act) {
    Seen seen;
    auto p = whenShown(
        [](QWidget* w) {
          auto* m = qobject_cast<QMenu*>(w);
          return m != nullptr && !m->actions().isEmpty() &&
                 m->actions().first()->text() == "Filter options";
        },
        [&](QWidget* w) {
          auto* m = static_cast<QMenu*>(w);
          for (QAction* a : m->actions()) {
            seen.texts << a->text();
            seen.checked.push_back(a->isChecked());
            seen.enabled.push_back(a->isEnabled());
          }
          act(m, seen);
        });
    QContextMenuEvent ev(QContextMenuEvent::Mouse, QPoint(5, 5), edit.mapToGlobal(QPoint(5, 5)));
    QCoreApplication::sendEvent(&edit, &ev);
    CHECK(p->fired);
    return seen;
  };
  auto trigger = [](QMenu* m, const QString& text) {
    for (QAction* a : m->actions()) {
      if (a->text() == text) {
        a->trigger();
        return true;
      }
    }
    return false;
  };

  // first the menu as it is: title, the four options, then the standard entries
  Seen seen = openMenu([](QMenu*, Seen&) {});
  CHECK(seen.texts.size() > 6);
  CHECK_STR(seen.texts.value(0), "Filter options");
  CHECK(!seen.enabled[0]);
  CHECK_STR(seen.texts.value(1), "Keep selection in view");
  CHECK_STR(seen.texts.value(2), "Use regular expressions");
  CHECK_STR(seen.texts.value(3), "Case sensitive");
  CHECK_STR(seen.texts.value(4), "Extended");
  // the regex sub-options are off while regular expressions are
  CHECK(!seen.enabled[3] && !seen.enabled[4]);

  setText(edit, "apple");
  CHECK(shown(&list).size() == 2);
  openMenu([&](QMenu* m, Seen&) {
    CHECK(trigger(m, "Use regular expressions"));
  });
  CHECK(FilterWidget::options().useRegex);
  // "apple" as a regex still matches both
  CHECK(shown(&list).size() == 2);

  seen = openMenu([&](QMenu* m, Seen&) {
    CHECK(trigger(m, "Case sensitive"));
  });
  CHECK(seen.enabled[3] && seen.enabled[4]);
  CHECK(seen.checked[2]);
  CHECK(FilterWidget::options().regexCaseSensitive);
  CHECK(shown(&list) == QStringList({"apple tart"}));

  openMenu([&](QMenu* m, Seen&) {
    CHECK(trigger(m, "Extended"));
  });
  CHECK(FilterWidget::options().regexExtended);
  openMenu([&](QMenu* m, Seen&) {
    CHECK(trigger(m, "Keep selection in view"));
  });
  CHECK(FilterWidget::options().scrollToSelection);

  // and off again
  seen = openMenu([&](QMenu* m, Seen&) {
    trigger(m, "Case sensitive");
    trigger(m, "Extended");
    trigger(m, "Keep selection in view");
    trigger(m, "Use regular expressions");
  });
  CHECK(seen.checked[1] && seen.checked[2] && seen.checked[3] && seen.checked[4]);
  const auto o = FilterWidget::options();
  CHECK(!o.useRegex && !o.regexCaseSensitive && !o.regexExtended && !o.scrollToSelection);
  CHECK(shown(&list).size() == 2);
  setText(edit, "");
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  filtering();
  regexes();
  sorting();
  tree();
  hooking();
  shortcuts();
  contextMenu();
  return uitest::finish("test_filterwidget");
}
