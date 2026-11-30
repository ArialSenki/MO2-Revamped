// MO2 Revamped: tests for the color table of Settings (colortable.cpp) (not shipped): its rows,
// the samples painted in each color with the mod list's icons, its height, choosing a color,
// saving and the default colors. It runs over the real icon delegates, with stand-ins for the
// settings and the mod list (colortable_fakes.h). Offscreen platform (the color window is Qt's
// own).
// Build and run: coverage.ps1 -Only organizer -OnlyTests colortable_test
#include "colortable.h"

#include "testkit.h"

#include <QApplication>
#include <QColorDialog>
#include <QDialog>
#include <QHeaderView>
#include <QTimer>
#include <QVBoxLayout>

namespace
{
// in the table's order, opaque so a painted pixel is the color itself
const std::pair<const char*, QColor> Colors[] = {
    {"overwritten", QColor(10, 200, 30)},
    {"overwriting", QColor(200, 20, 40)},
    {"archiveOverwritten", QColor(30, 180, 190)},
    {"archiveOverwriting", QColor(190, 30, 180)},
    {"containsPlugin", QColor(40, 60, 210)},
    {"contained", QColor(200, 150, 20)},
};

// the table as the Settings page sets it up (settingsdialog.ui)
struct Rig
{
  Settings settings;
  QDialog window;
  ColorTable* table = new ColorTable(&window);

  Rig()
  {
    for (const auto& [name, color] : Colors) {
      settings.m_colors.colors[name] = color;
    }
    auto* layout = new QVBoxLayout(&window);
    layout->addWidget(table);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->horizontalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->hide();
    table->load(settings);
    window.resize(900, 500);
    window.show();
    QCoreApplication::processEvents();
  }

  // the color at the left edge of a cell, clear of its text and icons
  QColor painted(int row, int column) const
  {
    const QRect cell = table->visualRect(table->model()->index(row, column));
    return table->viewport()->grab().toImage().pixelColor(cell.left() + 1,
                                                          cell.top() + 1);
  }

  // chooses a color for a row in the window that opens; invalid cancels it
  void activate(int row, const QColor& chosen, QString* title = nullptr,
                QColor* offered = nullptr)
  {
    QTimer::singleShot(0, &window, [&, chosen] {
      auto* dialog = qobject_cast<QColorDialog*>(QApplication::activeModalWidget());
      CHECK(dialog != nullptr);
      if (dialog == nullptr) {
        return;
      }
      CHECK(dialog->testOption(QColorDialog::ShowAlphaChannel));
      CHECK(dialog->parentWidget() == &window);
      if (title != nullptr) {
        *title = dialog->windowTitle();
      }
      if (offered != nullptr) {
        *offered = dialog->currentColor();
      }
      if (chosen.isValid()) {
        dialog->setCurrentColor(chosen);
        dialog->accept();
      } else {
        dialog->reject();
      }
    });
    emit table->cellActivated(row, 0);
  }
};

void testRows()
{
  Rig r;
  const QStringList captions{"Is overwritten (loose files)",
                             "Is overwriting (loose files)",
                             "Is overwritten (archives)",
                             "Is overwriting (archives)",
                             "Mod contains selected plugin",
                             "Plugin is contained in selected mod"};
  CHECK(r.table->rowCount() == 6 && r.table->columnCount() == 4);
  for (int row = 0; row < r.table->rowCount(); ++row) {
    CHECK(r.table->item(row, 0)->text() == captions.value(row));
    CHECK(r.table->item(row, 1)->text() == "Text");
    for (int column : {1, 2, 3}) {
      CHECK(r.painted(row, column) == Colors[row].second);
    }
  }
  CHECK(r.settings.m_colors.saved.isEmpty());

  // room for the four sample icons of each kind
  CHECK(r.table->columnWidth(2) >= 4 * 20);
  CHECK(r.table->columnWidth(3) >= 4 * 20);
}

void testHeight()
{
  Rig r;
  const int row   = r.table->rowHeight(0);
  const int frame = 2 * r.table->frameWidth();
  CHECK(r.table->sizeHint().height() == 6 * row + frame);
  CHECK(r.table->minimumSizeHint().height() == 6 * row + frame);
  CHECK(r.table->sizePolicy().verticalPolicy() == QSizePolicy::Fixed);
  // games without archives or plugins show fewer rows
  r.table->setRowHidden(2, true);
  r.table->setRowHidden(3, true);
  CHECK(r.table->sizeHint().height() == 4 * row + frame);

  ColorTable headed;
  CHECK(headed.sizeHint().height() ==
        headed.horizontalHeader()->height() + 2 * headed.frameWidth());
}

void testChoose()
{
  Rig r;
  QString title;
  QColor offered;
  const QColor chosen(90, 91, 92);

  // nothing selected: nothing to choose
  emit r.table->cellActivated(0, 0);

  r.table->selectRow(1);
  r.activate(1, chosen, &title, &offered);
  CHECK(title == "Is overwriting (loose files)");
  CHECK(offered == Colors[1].second);
  QCoreApplication::processEvents();
  CHECK(r.painted(1, 1) == chosen && r.painted(1, 2) == chosen);
  CHECK(r.painted(0, 1) == Colors[0].second);
  // saved when Settings is accepted
  CHECK(r.settings.m_colors.saved.isEmpty());

  // cancelled: the color stays
  r.table->selectRow(0);
  r.activate(0, QColor());
  CHECK(r.painted(0, 1) == Colors[0].second);

  r.table->commitColors();
  CHECK(r.settings.m_colors.saved.size() == 6);
  CHECK(r.settings.m_colors.colors["overwriting"] == chosen);
  CHECK(r.settings.m_colors.colors["overwritten"] == Colors[0].second);

  // a row that isn't a color's
  r.table->setRowCount(7);
  r.table->selectRow(6);
  emit r.table->cellActivated(6, 0);
  CHECK(QApplication::activeModalWidget() == nullptr);
  r.table->grab();
  r.table->commitColors();
  CHECK(r.settings.m_colors.saved.size() == 12);
}

void testReset()
{
  Rig r;
  // the same defaults as the settings'
  const QColor defaults[] = {QColor(0, 255, 0, 64),   QColor(255, 0, 0, 64),
                             QColor(0, 255, 255, 64), QColor(255, 0, 255, 64),
                             QColor(0, 0, 255, 64),   QColor(0, 0, 255, 64)};
  r.table->resetColors();
  CHECK(r.settings.m_colors.saved.isEmpty());
  r.table->commitColors();
  for (int i = 0; i < 6; ++i) {
    CHECK(r.settings.m_colors.colors[Colors[i].first] == defaults[i]);
  }
  CHECK(r.painted(0, 1) != Colors[0].second);

  // already the defaults: nothing changes
  r.table->resetColors();
  r.settings.m_colors.saved.clear();
  r.table->commitColors();
  CHECK(r.settings.m_colors.saved.size() == 6);
  CHECK(r.settings.m_colors.colors["overwritten"] == defaults[0]);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  QApplication::setStyle("Fusion");

  testRows();
  testHeight();
  testChoose();
  testReset();

  return kit::finish("colortable_test");
}
