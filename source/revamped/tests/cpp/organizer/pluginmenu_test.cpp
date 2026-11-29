// MO2 Revamped: tests for pluginlistcontextmenu.cpp (not shipped), the plugin list's menu:
// which commands it offers for what was clicked and selected, and what each one does, on a
// stand-in list, view and mods (pluginmenu_fakes.h, force-included). The source is part of
// this one: nothing is opened in Explorer.
// Build and run: coverage.ps1 -Only organizer -OnlyTests pluginmenu_test
#include "pluginlistcontextmenu.h"

#include "testdialogs.h"
#include "testkit.h"

#include <QClipboard>
#include <QGuiApplication>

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

#include "menuutils.h"

#define shell testshell
#include "pluginlistcontextmenu.cpp"
#undef shell

#include <QApplication>

void setExceptionHandlers() {}

namespace
{
using N = QStringList;
using fake::calls;

struct Rig
{
  OrganizerCore core;
  std::unique_ptr<PluginListView> view;

  Rig()
  {
    calls.clear();
    g_explored.clear();
    ModInfo::all.clear();
    mod("ModA", "C:/mods/ModA");
    mod("ModB", "C:/mods/ModB");
    mod("Game", "C:/game/data")->foreign = true;
    // the first is the game's own, with no mod behind it
    core.list.add({"Skyrim.esm", "data", true, false, true});
    core.list.add({"a.esp", "ModA"});
    core.list.add({"a2.esp", "ModA", false});
    core.list.add({"b.esp", "ModB", true, true});
    core.list.add({"c.esp", "ModB", false, true});
    core.list.add({"dlc.esm", "Game"});
    view = std::make_unique<PluginListView>(&core.list);
  }

  ModInfo::Ptr mod(const QString& name, const QString& path)
  {
    auto m    = ModInfo::Ptr::create();
    m->m_name = name;
    m->m_path = path;
    ModInfo::all.push_back(m);
    return m;
  }

  int row(const QString& plugin)
  {
    return core.list.indicesForNames({plugin}).value(0).row();
  }

  // the row as the view shows it
  QModelIndex shown(const QString& plugin, int column = 0)
  {
    return view->proxy.mapFromSource(core.list.index(row(plugin), column));
  }

  void select(const QStringList& plugins)
  {
    view->selection.clear();
    for (const auto& p : plugins) {
      view->selection.select(shown(p), QItemSelectionModel::Select |
                                           QItemSelectionModel::Rows);
    }
  }
};

QStringList texts(const QMenu* menu)
{
  QStringList result;
  for (auto* a : menu->actions()) {
    if (!a->isSeparator()) {
      result << a->text();
    }
  }
  return result;
}

// the action at "text" or "submenu/text"
QAction* action(const QMenu& menu, const QString& path)
{
  const QMenu* m  = &menu;
  QAction* result = nullptr;
  for (const QString& part : path.split('/')) {
    result = nullptr;
    for (auto* a : m ? m->actions() : QList<QAction*>()) {
      if (a->text() == part) {
        result = a;
      }
    }
    m = result ? result->menu() : nullptr;
  }
  return result;
}

void trigger(const QMenu& menu, const QString& path)
{
  QAction* a = action(menu, path);
  CHECK(a != nullptr);
  if (a) {
    a->trigger();
  }
}

QString copied()
{
  return QGuiApplication::clipboard()->text();
}

void testEmptySpace()
{
  Rig r;
  r.select({"a.esp"});
  PluginListContextMenu menu({}, r.core, r.view.get());
  CHECK(texts(&menu) == N{"Enable all", "Disable all"});

  kit::DialogCloser boxes;
  boxes.answers = {QMessageBox::No, QMessageBox::No};
  trigger(menu, "Enable all");
  trigger(menu, "Disable all");
  CHECK(calls.isEmpty());
  boxes.answers = {QMessageBox::Yes, QMessageBox::Yes};
  trigger(menu, "Enable all");
  trigger(menu, "Disable all");
  CHECK(calls == N{"all 1", "all 0"});
  CHECK(boxes.texts.size() == 4);
}

void testOnePlugin()
{
  Rig r;
  // clicked on another column of the sorted view, nothing selected: that plugin
  PluginListContextMenu menu(r.shown("a.esp", 1), r.core, r.view.get());
  CHECK(menu.m_plugin == "a.esp");
  CHECK(menu.m_selected == N{"a.esp"});
  CHECK(texts(&menu) == N{"Origin information…", "Enable selected", "Disable selected",
                          "Send to", "Lock load order", "Open origin folder", "Copy",
                          "Enable all", "Disable all"});
  CHECK(menu.defaultAction() == action(menu, "Origin information…"));

  trigger(menu, "Enable selected");
  trigger(menu, "Disable selected");
  trigger(menu, "Send to/Top");
  trigger(menu, "Send to/Bottom");
  trigger(menu, "Lock load order");
  CHECK(calls == N{"enabled a.esp 1", "enabled a.esp 0", "priority a.esp 0 0",
                   QString("priority a.esp %1 0").arg(INT_MAX), "lock a.esp 1"});

  QList<unsigned int> opened;
  QObject::connect(&menu, &PluginListContextMenu::openModInformation,
                   [&](unsigned int i) { opened << i; });
  trigger(menu, "Origin information…");
  CHECK(opened == QList<unsigned int>{0});

  trigger(menu, "Open origin folder");
  CHECK(g_explored == N{"C:/mods/ModA"});
  trigger(menu, "Copy/Plugin name");
  CHECK(copied() == "a.esp");
  trigger(menu, "Copy/Origin name");
  CHECK(copied() == "ModA");
  trigger(menu, "Copy/Plugin path");
  CHECK(copied() == "C:\\mods\\ModA\\a.esp");
}

void testWhatIsOffered()
{
  Rig r;
  // an index of the list itself is taken as it is
  {
    PluginListContextMenu menu(r.core.list.index(r.row("b.esp"), 0), r.core,
                               r.view.get());
    CHECK(menu.m_plugin == "b.esp");
    CHECK(action(menu, "Unlock load order") != nullptr);
    CHECK(action(menu, "Lock load order") == nullptr);
  }
  // locked and turned off since: can still be unlocked
  {
    PluginListContextMenu menu(r.shown("c.esp"), r.core, r.view.get());
    CHECK(action(menu, "Unlock load order") != nullptr);
    CHECK(action(menu, "Lock load order") == nullptr);
  }
  // off and not locked: nothing to lock
  {
    PluginListContextMenu menu(r.shown("a2.esp"), r.core, r.view.get());
    CHECK(action(menu, "Unlock load order") == nullptr);
    CHECK(action(menu, "Lock load order") == nullptr);
  }
  // the game's own plugin: no mod behind it, nothing to lock
  {
    PluginListContextMenu menu(r.shown("Skyrim.esm"), r.core, r.view.get());
    CHECK(action(menu, "Origin information…") == nullptr);
    CHECK(action(menu, "Open origin folder") == nullptr);
    CHECK(action(menu, "Lock load order") == nullptr);
    trigger(menu, "Copy plugin name");
    CHECK(copied() == "Skyrim.esm");
  }
  // content the game manages: its folder, no information window
  {
    PluginListContextMenu menu(r.shown("dlc.esm"), r.core, r.view.get());
    CHECK(action(menu, "Origin information…") == nullptr);
    CHECK(action(menu, "Open origin folder") != nullptr);
  }
}

void testSelection()
{
  Rig r;
  r.select({"a.esp", "a2.esp", "b.esp", "c.esp", "Skyrim.esm"});
  PluginListContextMenu menu(r.shown("a.esp"), r.core, r.view.get());
  CHECK(menu.m_selected.size() == 5);
  CHECK(action(menu, "Origin information…") == nullptr);
  CHECK(action(menu, "Unlock load order") != nullptr);
  CHECK(action(menu, "Lock load order") != nullptr);

  // only the ones that are on get locked; all can be unlocked
  trigger(menu, "Lock load order");
  calls.sort();
  CHECK(calls == N{"lock Skyrim.esm 1", "lock a.esp 1", "lock b.esp 1"});
  calls.clear();
  trigger(menu, "Unlock load order");
  CHECK(calls.size() == 5);

  // plugins of one mod open its folder once; those without a mod none
  trigger(menu, "Open origin folder");
  g_explored.sort();
  CHECK(g_explored == N{"C:/mods/ModA", "C:/mods/ModB"});

  // the list was rebuilt while the menu was open: the same plugins, not the same rows
  calls.clear();
  r.select({"b.esp"});
  PluginListContextMenu second(r.shown("b.esp"), r.core, r.view.get());
  std::swap(r.core.list.plugins[1], r.core.list.plugins[3]);
  trigger(second, "Disable selected");
  CHECK(calls == N{"enabled b.esp 0"});
}

void testPriorityDialog()
{
  Rig r;
  r.select({"b.esp"});
  PluginListContextMenu menu(r.shown("b.esp"), r.core, r.view.get());
  // runs the command, answering its window, which should start at `expected`
  const auto answer = [](const std::function<void()>& command, bool ok, int value,
                         int expected) {
    int seen = 0;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&] {
      if (auto* d =
              qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
        ++seen;
        CHECK(d->intValue() == expected);
        d->setIntValue(value);
        ok ? d->accept() : d->reject();
      }
    });
    timer.start(10);
    command();
    CHECK(seen == 1);
  };
  const auto fromMenu = [&] {
    trigger(menu, "Send to/Priority...");
  };
  answer(fromMenu, false, 1, 3);
  CHECK(calls.isEmpty());
  answer(fromMenu, true, 2, 3);
  CHECK(calls == N{"priority b.esp 2 1"});
  // a plugin that is gone starts at 0
  calls.clear();
  answer([&] { menu.sendPluginsToPriority({"gone.esp"}); }, false, 4, 0);
  CHECK(calls.isEmpty());
}

void testOriginInformation()
{
  Rig r;
  PluginListContextMenu menu(r.shown("a.esp"), r.core, r.view.get());
  QList<unsigned int> opened;
  QObject::connect(&menu, &PluginListContextMenu::openModInformation,
                   [&](unsigned int i) { opened << i; });
  menu.openOriginInformation("Skyrim.esm");
  menu.openOriginInformation("dlc.esm");
  CHECK(opened == QList<unsigned int>{2});
  // neither a mod nor Overwrite: no window
  opened.clear();
  ModInfo::all[0]->regular = false;
  menu.openOriginInformation("a.esp");
  CHECK(opened.isEmpty());
  ModInfo::all[0]->overwrite = true;
  menu.openOriginInformation("a.esp");
  CHECK(opened == QList<unsigned int>{0});

  r.core.list.originThrows = true;
  kit::DialogCloser boxes;
  menu.openOriginInformation("a.esp");
  CHECK(boxes.texts.size() == 1 && boxes.texts[0] == "no origin");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  // the offscreen platform has a clipboard of its own: the user's stays as it is
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  CHECK(QGuiApplication::platformName() == "offscreen");

  testEmptySpace();
  testOnePlugin();
  testWhatIsOffered();
  testSelection();
  testPriorityDialog();
  testOriginInformation();

  return kit::finish("pluginmenu_test");
}
