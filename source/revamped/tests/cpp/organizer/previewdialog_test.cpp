// MO2 Revamped: tests for the file preview window (previewdialog.cpp) (not shipped): the file's
// name, the versions of it that several mods have, going through them and the window's saved
// size. previewdialog.cpp is part of this source, with stand-ins for the settings and for the
// dialogs' frame. Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests previewdialog_test
#include "previewdialog.h"

#include "fluenticons.h"
#include "testkit.h"
#include "ui_previewdialog.h"

#include <QApplication>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

// ---- the stand-ins for the settings and the dialogs' frame

#define SETTINGS_H
#define FLUENTDIALOGS_H

namespace
{
QStringList g_calls;
}

namespace FluentDialogs
{
void keepRhiContentInside(QWidget* window)
{
  g_calls << QString("keep %1").arg(window->testAttribute(Qt::WA_WState_Created));
}
}  // namespace FluentDialogs

class Settings
{
public:
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};

class GeometrySaver
{
public:
  GeometrySaver(Settings&, QDialog*) { g_calls << "restore window"; }
  ~GeometrySaver() { g_calls << "save window"; }
};

#include "previewdialog.cpp"

namespace
{
struct Rig
{
  PreviewDialog dialog{"C:/mods/A mod/textures/sky.dds"};
  QPushButton* previous = dialog.findChild<QPushButton*>("previousButton");
  QPushButton* next     = dialog.findChild<QPushButton*>("nextButton");
  QPushButton* close    = dialog.findChild<QPushButton*>("closeButton");
  QStackedWidget* stack = dialog.findChild<QStackedWidget*>("variantsStack");
  QString mod() const { return dialog.findChild<QLabel*>("modLabel")->text(); }
};

void testWindow()
{
  g_calls.clear();
  Rig r;
  // kept inside before the window exists
  CHECK(g_calls == QStringList{"keep 0"});
  CHECK(r.dialog.size() == QSize(880, 700));
  CHECK(r.dialog.findChild<QLabel*>("nameLabel")->text() == "sky.dds");
  CHECK(!r.previous->icon().isNull() && !r.next->icon().isNull());
  CHECK(r.dialog.numVariants() == 0 && r.mod().isEmpty());
  CHECK(!r.previous->isEnabled() && !r.next->isEnabled());
}

void testVariants()
{
  Rig r;
  QPointer<QWidget> first = new QLabel("1");
  auto* second            = new QLabel("2");
  auto* third             = new QLabel("3");

  r.dialog.addVariant("First mod", first);
  CHECK(r.dialog.numVariants() == 1 && r.mod() == "First mod");
  // one version: nothing to go through
  CHECK(!r.previous->isEnabled() && !r.next->isEnabled());

  r.dialog.addVariant("Second mod", second);
  CHECK(r.previous->isEnabled() && r.next->isEnabled());
  r.dialog.addVariant("Third mod", third);
  CHECK(r.dialog.numVariants() == 3);
  CHECK(r.stack->currentWidget() == first && r.mod() == "First mod");

  r.next->click();
  CHECK(r.stack->currentWidget() == second && r.mod() == "Second mod");
  r.next->click();
  CHECK(r.stack->currentWidget() == third && r.mod() == "Third mod");
  // around
  r.next->click();
  CHECK(r.stack->currentWidget() == first && r.mod() == "First mod");
  r.previous->click();
  CHECK(r.stack->currentWidget() == third && r.mod() == "Third mod");
  r.previous->click();
  CHECK(r.stack->currentWidget() == second && r.mod() == "Second mod");
}

void testExec()
{
  QPointer<QWidget> variant;
  {
    Rig r;
    variant = new QLabel("1");
    r.dialog.addVariant("A mod", variant);
    g_calls.clear();
    QTimer::singleShot(0, &r.dialog, [&] {
      CHECK(g_calls == QStringList{"restore window"});
      r.close->click();
    });
    QTimer::singleShot(5000, &r.dialog, [&] {
      r.dialog.reject();
    });
    CHECK(r.dialog.exec() == QDialog::Accepted);
    CHECK(g_calls == QStringList({"restore window", "save window"}));
  }
  // the previews go with the window
  CHECK(variant.isNull());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);

  testWindow();
  testVariants();
  testExec();

  return kit::finish("previewdialog_test");
}
