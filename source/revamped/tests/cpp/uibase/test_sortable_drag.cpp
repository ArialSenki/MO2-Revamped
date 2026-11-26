// MO2 Revamped: SortableTreeWidget::dropEvent when the drag was started by the widget itself
// (not shipped). The Windows platform's drag runs OLE's loop, which only ends with a real mouse
// button, so this one program runs on Qt's offscreen platform, whose drag loop Qt::cancel()
// can end. While the drag runs the widget is the source of the drop it gets.
// Build and run: powershell -File run.ps1 -Only sortable_drag   (from this folder)
#include "test_common.h"

#include <QApplication>
#include <QDrag>
#include <QDropEvent>
#include <QMimeData>
#include <QTimer>
#include <QTreeWidget>

#include <sortabletreewidget.h>

using namespace MOBase;

struct Probe : SortableTreeWidget
{
  using SortableTreeWidget::SortableTreeWidget;
  void dropEv(QDropEvent* e) { dropEvent(e); }
};

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);

  Probe t;
  t.setColumnCount(1);
  for (const char* n : {"a", "b", "c"}) {
    t.addTopLevelItem(new QTreeWidgetItem(QStringList{n}));
  }
  t.resize(200, 200);
  t.show();
  t.topLevelItem(0)->setSelected(true);
  int moved = 0;
  QObject::connect(&t, &SortableTreeWidget::itemsMoved, [&] { ++moved; });

  // a drop that doesn't come from this widget is ignored
  {
    QMimeData foreign;
    QDropEvent ev(QPointF(5, 5), Qt::CopyAction, &foreign, Qt::LeftButton, Qt::NoModifier);
    t.dropEv(&ev);
    CHECK(moved == 0);
  }

  // a drop during a drag this widget started is handled: the selected row moves
  auto* drag = new QDrag(&t);
  auto* data = new QMimeData;
  data->setText("a");
  drag->setMimeData(data);
  QTimer::singleShot(100, [&] {
    QMimeData inner;
    // below the last row: appended
    QDropEvent own(QPointF(5, 150), Qt::CopyAction, &inner, Qt::LeftButton, Qt::NoModifier);
    t.dropEv(&own);
    QDrag::cancel();
  });
  drag->exec(Qt::CopyAction);
  CHECK(t.topLevelItemCount() == 3);
  return uitest::finish("test_sortable_drag");
}
