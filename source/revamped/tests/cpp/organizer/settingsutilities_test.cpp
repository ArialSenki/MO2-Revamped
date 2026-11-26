// MO2 Revamped: tests for the settings helpers (settingsutilities.cpp, not shipped): what
// is logged and what isn't, setting names, set/get/remove on a QSettings ini file with
// every kind of value (enums, lists), groups and arrays, the names widgets get in the
// ini, and the Windows credentials under a key of this test's own, which is removed at
// the end. Build and run: run.ps1 in this folder.
#include "testkit.h"
#include "testlog.h"

#include "expanderwidget.h"
#include "settingsutilities.h"

#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QHeaderView>
#include <QMainWindow>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QTableWidget>
#include <QWidget>

namespace
{
enum class Mode
{
  First  = 1,
  Second = 2
};

void names()
{
  CHECK(!shouldLogSetting("Geometry/MainWindow"));
  CHECK(!shouldLogSetting("widgets/something"));   // whatever the case
  CHECK(shouldLogSetting("Settings/theme"));

  CHECK(settingName("", "key") == "key");
  CHECK(settingName("Section", "") == "Section");
  CHECK(settingName("General", "key") == "key");   // the general section has no prefix
  CHECK(settingName("general", "key") == "key");
  CHECK(settingName("Nexus", "key") == "Nexus/key");
}

void values(const QString& dir)
{
  QSettings s(dir + "/test.ini", QSettings::IniFormat);

  // a setting that is new is logged "set to", one that changes "changed from", one that
  // doesn't change isn't logged; Geometry/ never is
  set<QString>(s, "Nexus", "name", "first");
  CHECK(kit::logHas("setting 'Nexus/name' set to 'first'"));
  set<QString>(s, "Nexus", "name", "second");
  CHECK(kit::logHas("changed from 'first' to 'second'"));
  set<QString>(s, "Nexus", "name", "second");
  CHECK(!kit::logHas("setting 'Nexus/name'"));
  set<QString>(s, "Geometry", "window", "state");
  CHECK(!kit::logHas("Geometry"));
  CHECK(get<QString>(s, "Nexus", "name", "none") == "second");
  CHECK(get<QString>(s, "Nexus", "missing", "none") == "none");
  CHECK(!getOptional<QString>(s, "Nexus", "missing"));
  CHECK(getOptional<QString>(s, "Nexus", "missing", std::optional<QString>("default")) == QString("default"));
  CHECK(get<int>(s, "General", "number", 7) == 7);
  set<int>(s, "General", "number", 42);
  CHECK(s.value("number").toInt() == 42);   // no section prefix
  CHECK(get<int>(s, "General", "number", 0) == 42);

  // enums are stored as their number and logged as it
  set<Mode>(s, "Nexus", "mode", Mode::Second);
  CHECK(s.value("Nexus/mode").toInt() == 2);
  CHECK(kit::logHas("set to '2'"));
  CHECK(get<Mode>(s, "Nexus", "mode", Mode::First) == Mode::Second);
  set<Mode>(s, "Nexus", "mode", Mode::First);
  CHECK(kit::logHas("changed from '2' to '1'"));

  // lists
  set<QStringList>(s, "Lists", "names", {"a", "b"});
  CHECK(kit::logHas("set to 'a, b'"));
  set<QVariantList>(s, "Lists", "variants", {"x", "y"});
  CHECK(kit::logHas("set to 'x,y'"));

  // removal
  remove(s, "Nexus", "name");
  CHECK(kit::logHas("setting 'Nexus/name' removed"));
  CHECK(!s.contains("Nexus/name"));
  remove(s, "Nexus", "name");   // not there: nothing
  CHECK(!kit::logHas("removed"));
  removeSection(s, "Lists");
  CHECK(kit::logHas("setting 'Lists' removed"));
  CHECK(!s.childGroups().contains("Lists"));
  removeSection(s, "Lists");
  CHECK(!kit::logHas("removed"));
  remove(s, "Geometry", "window");
  CHECK(!kit::logHas("removed"));   // not logged

  // groups
  {
    ScopedGroup g(s, "Group");
    g.set<QString>("one", "1");
    g.set<int>("two", 2);
    CHECK(g.get<QString>("one") == "1");
    CHECK(g.get<int>("three", 3) == 3);
    CHECK(g.getOptional<int>("two") == 2);
    CHECK(!g.getOptional<int>("none"));
    CHECK(g.keys().size() == 2);
    int n = 0;
    g.for_each([&](const QString&) {
      ++n;
    });
    CHECK(n == 2);
    g.remove("one");
    g.remove("one");
    CHECK(g.keys().size() == 1);
  }

  // arrays
  {
    ScopedWriteArray w(s, "Array", 3);
    for (int i = 0; i < 3; ++i) {
      w.next();
      w.set<QString>("name", QString("n%1").arg(i));
      w.set<int>("value", i);
    }
  }
  {
    ScopedWriteArray open(s, "Open");   // no size given
    open.next();
    open.set<int>("x", 1);
  }
  {
    ScopedReadArray r(s, "Array");
    CHECK(r.count() == 3);
    QStringList read;
    r.for_each([&] {
      read << r.get<QString>("name");
      CHECK(r.getOptional<int>("value").has_value());
      CHECK(r.keys().size() == 2);
    });
    CHECK(read == QStringList({"n0", "n1", "n2"}));
    CHECK(r.get<int>("nothing", 5) == 5);
    CHECK(!r.getOptional<int>("nothing"));
  }
}

void widgets()
{
  // top-level widgets are named by themselves; a child by its window and itself
  QWidget top;
  top.setObjectName("TopDialog");
  QPushButton button(&top);
  button.setObjectName("okButton");
  QWidget plain(&top);
  QWidget unnamedWindow;
  QWidget unnamedChild(&unnamedWindow);
  CHECK(widgetName(&top) == "TopDialog");
  CHECK(widgetName(&button) == "TopDialog_okButton");
  CHECK(widgetName(&plain) == "TopDialog");
  CHECK(widgetName(&unnamedChild) == "unknown_widget");
  CHECK(widgetNameWithTopLevel(&top) == "TopDialog");
  QWidget namedChildOfUnnamed(&unnamedWindow);
  namedChildOfUnnamed.setObjectName("child");
  CHECK(widgetName(&namedChildOfUnnamed) == "child");

  QMainWindow window;
  window.setObjectName("MainWindow");
  CHECK(widgetName(&window) == "MainWindow");
  CHECK(geoSettingName(&window) == "MainWindow_geometry");
  CHECK(stateSettingName(&window) == "MainWindow_state");
  CHECK(visibilitySettingName(&window) == "MainWindow_visibility");

  QTableWidget table(&top);
  table.setObjectName("modTable");
  CHECK(widgetName(table.horizontalHeader()) == "TopDialog_modTable");

  QCheckBox check(&top);
  check.setObjectName("agree");
  CHECK(checkedSettingName(&check) == "TopDialog_agree_checked");
  CHECK(indexSettingName(&button) == "TopDialog_okButton_index");
  QDockWidget dock;
  dock.setObjectName("logDock");
  CHECK(dockSettingName(&dock) == "MainWindow_docks_logDock_size");

  MOBase::ExpanderWidget expander;
  QToolButton toggle(&top);
  toggle.setObjectName("expandButton");
  QWidget content(&top);
  expander.set(&toggle, &content);
  CHECK(widgetName(&expander) == "TopDialog_expandButton");

  // a button used as a check box that can't be checked says so
  warnIfNotCheckable(&check);
  CHECK(!kit::logHas("not checkable"));
  warnIfNotCheckable(&button);
  CHECK(kit::logHas("not checkable"));
}

void credentials()
{
  const QString key = "mo2r-orgtest-credential-" + QString::number(::GetCurrentProcessId());
  CHECK(getWindowsCredential(key).isEmpty());
  CHECK(!kit::logHas("failed to retrieve"));
  CHECK(setWindowsCredential(key, "secret value"));
  CHECK(kit::logHas("set windows credential"));
  CHECK(getWindowsCredential(key) == "secret value");
  CHECK(setWindowsCredential(key, ""));   // an empty value deletes
  CHECK(kit::logHas("deleted windows credential"));
  CHECK(getWindowsCredential(key).isEmpty());
  CHECK(setWindowsCredential(key, ""));   // already gone: still fine
  CHECK(!kit::logHas("failed to delete"));
  // a value larger than a credential can hold: refused, and nothing is left behind
  CHECK(!setWindowsCredential(key, QString(3000, QChar('x'))));
  CHECK(kit::logHas("failed to add windows credential"));
  CHECK(getWindowsCredential(key).isEmpty());

  // a name longer than Windows takes: neither read, written nor deleted
  const QString huge(40000, QChar('k'));
  CHECK(getWindowsCredential(huge).isEmpty());
  CHECK(kit::logHas("failed to retrieve windows credential"));
  CHECK(!setWindowsCredential(huge, "x"));
  kit::logHas("", true);
  CHECK(!setWindowsCredential(huge, ""));
  CHECK(kit::logHas("failed to delete windows credential"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("settingsutilities_test");
  const QString dir = kit::scratch("settingsutilities");

  names();
  values(dir);
  widgets();
  credentials();
  return kit::finish("settingsutilities_test");
}
