// MO2 Revamped: tests for the plugin list model itself (pluginlist.cpp, with pluginorder.h, the
// real directory structure of shared/ and esptk's plugin reader under it): real plugin files
// made here in temporary mod folders, a fake game with a plugins.txt / loadorder.txt writer
// and a fake host (pluginlisthost.h) standing in for OrganizerCore, the profile, ModInfo and
// the theme. The model runs under QAbstractItemModelTester the whole time.
// Build and run: coverage.ps1 -Only organizer -OnlyTests pluginlist_test
#include "pluginlist.h"

#include "../fault_seam.h"
#include "pluginlisthost.h"
#include "pluginorder.h"
#include "reachprivate.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "shared/util.h"
#include "shared/windows_error.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"

#include <gameplugins.h>

#include <QApplication>
#include <QDataStream>
#include <QMimeData>
#include <QSignalSpy>
#include <QtTest/QAbstractItemModelTester>

#include <algorithm>
#include <thread>
#include <cstring>

using namespace MOBase;
using namespace MOShared;
using kit::read;
using kit::write;

// the private lookup of the plugin at a priority (reachprivate.h)
struct ByPriority
{
  using type = int (PluginList::*)(int);
  friend type reach(ByPriority);
};
template struct Reach<ByPriority, &PluginList::findPluginByPriority>;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

void setExceptionHandlers() {}

namespace
{
std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

// ---- plugin files

struct PluginSpec
{
  bool master      = false;
  bool light       = false;  // the SSE / FO4 flag
  bool lightAlt    = false;  // the Starfield flag
  bool medium      = false;
  QStringList masters;
  QString author;
  QString description;
  int records = 1;  // 0: a dummy plugin
  // the author's and the description's bytes as they are in the file (instead of the
  // Latin-1 of the texts above)
  QByteArray authorBytes;
  QByteArray descriptionBytes;
};

QByteArray sub(const char* type, const QByteArray& data)
{
  QByteArray b(type, 4);
  const quint16 size = static_cast<quint16>(data.size());
  b.append(reinterpret_cast<const char*>(&size), 2);
  b.append(data);
  return b;
}

QByteArray pluginBytes(const PluginSpec& s)
{
  QByteArray hedr;
  const float version = 1.7f;
  const qint32 records = s.records;
  const quint32 next   = 0x800;
  hedr.append(reinterpret_cast<const char*>(&version), 4);
  hedr.append(reinterpret_cast<const char*>(&records), 4);
  hedr.append(reinterpret_cast<const char*>(&next), 4);
  QByteArray data = sub("HEDR", hedr);
  if (!s.author.isEmpty() || !s.authorBytes.isEmpty()) {
    data += sub("CNAM", (s.authorBytes.isEmpty() ? s.author.toLatin1() : s.authorBytes) + '\0');
  }
  if (!s.description.isEmpty() || !s.descriptionBytes.isEmpty()) {
    data += sub("SNAM",
                (s.descriptionBytes.isEmpty() ? s.description.toLatin1() : s.descriptionBytes) +
                    '\0');
  }
  for (const QString& m : s.masters) {
    data += sub("MAST", m.toLatin1() + '\0');
    data += sub("DATA", QByteArray(8, '\0'));
  }
  quint32 flags = 0;
  if (s.master) {
    flags |= 0x1;
  }
  if (s.lightAlt) {
    flags |= 0x100;
  }
  if (s.light) {
    flags |= 0x200;
  }
  if (s.medium) {
    flags |= 0x400;
  }
  QByteArray b("TES4", 4);
  const quint32 size = static_cast<quint32>(data.size());
  const quint32 zero = 0;
  b.append(reinterpret_cast<const char*>(&size), 4);
  b.append(reinterpret_cast<const char*>(&flags), 4);
  b.append(reinterpret_cast<const char*>(&zero), 4);  // id
  b.append(reinterpret_cast<const char*>(&zero), 4);  // revision
  b.append(reinterpret_cast<const char*>(&zero), 4);  // the version data Skyrim has here
  b += data;
  return b;
}

// ---- the game and what it writes

class Game : public uitest::FakeGame
{
public:
  QStringList primary;
  QStringList enabled;
  LoadOrderMechanism mechanism = LoadOrderMechanism::PluginsTxt;

  QStringList primaryPlugins() const override { return primary; }
  QStringList enabledPlugins() const override { return enabled; }
  LoadOrderMechanism loadOrderMechanism() const override { return mechanism; }
};

// the way the game plugins keep plugins.txt ("*Name" is active) and loadorder.txt
class Plugins : public GamePlugins
{
public:
  QString folder;
  bool light  = true;
  bool medium = false;
  int written = 0;
  int read    = 0;
  bool throwOnRead = false;
  bool throwOnWrite = false;

  QString pluginsTxt() const { return folder + "/plugins.txt"; }
  QString loadOrderTxt() const { return folder + "/loadorder.txt"; }

  void writePluginLists(const IPluginList* list) override
  {
    ++written;
    if (throwOnWrite) {
      throw std::runtime_error("plugins.txt is held");
    }
    QStringList names = list->pluginNames();
    std::sort(names.begin(), names.end(), [&](const QString& a, const QString& b) {
      return list->priority(a) < list->priority(b);
    });
    QByteArray plugins = "# generated\r\n";
    QByteArray order;
    for (const QString& n : names) {
      plugins += (list->state(n) == IPluginList::STATE_ACTIVE ? "*" : "") + n.toUtf8() + "\r\n";
      order += n.toUtf8() + "\r\n";
    }
    write(pluginsTxt(), plugins);
    write(loadOrderTxt(), order);
  }

  void readPluginLists(IPluginList* list) override
  {
    ++read;
    if (throwOnRead) {
      throw std::runtime_error("the game's lists are unreadable");
    }
    QStringList order;
    for (const QByteArray& line : kit::read(loadOrderTxt()).split('\n')) {
      const QString n = QString::fromUtf8(line).trimmed();
      if (!n.isEmpty() && !n.startsWith('#')) {
        order.append(n);
      }
    }
    if (!order.isEmpty()) {
      list->setLoadOrder(order);
    }
    if (QFileInfo::exists(pluginsTxt())) {
      QStringList active, listed;
      for (const QByteArray& line : kit::read(pluginsTxt()).split('\n')) {
        QString n = QString::fromUtf8(line).trimmed();
        if (n.isEmpty() || n.startsWith('#')) {
          continue;
        }
        const bool on = n.startsWith('*');
        if (on) {
          n = n.mid(1);
        }
        listed.append(n);
        if (on) {
          active.append(n);
        }
      }
      for (const QString& n : list->pluginNames()) {
        list->setState(n, listed.contains(n, Qt::CaseInsensitive) && active.contains(n, Qt::CaseInsensitive)
                              ? IPluginList::STATE_ACTIVE
                              : IPluginList::STATE_INACTIVE);
      }
      for (const QString& n : listed) {
        if (!list->pluginNames().contains(n, Qt::CaseInsensitive)) {
          list->setState(n, IPluginList::STATE_ACTIVE);  // missing: the list notes it
        }
      }
    }
  }

  QStringList getLoadOrder() override { return {}; }
  bool lightPluginsAreSupported() override { return light; }
  bool mediumPluginsAreSupported() override { return medium; }
};

// the list as the game plugins and the other plugins see it
class Facade : public IPluginList
{
public:
  PluginList* l = nullptr;
  QStringList pluginNames() const override { return l->pluginNames(); }
  PluginStates state(const QString& n) const override { return l->state(n); }
  void setState(const QString& n, PluginStates s) override { l->setState(n, s); }
  int priority(const QString& n) const override { return l->priority(n); }
  bool setPriority(const QString& n, int p) override { return l->setPriority(n, p); }
  int loadOrder(const QString& n) const override { return l->loadOrder(n); }
  void setLoadOrder(const QStringList& o) override { l->setLoadOrder(o); }
  bool isMaster(const QString&) const override { return false; }
  QStringList masters(const QString& n) const override { return l->masters(n); }
  QString origin(const QString& n) const override { return l->origin(n); }
  bool onRefreshed(const std::function<void()>& cb) override { l->onRefreshed(cb); return true; }
  bool onPluginMoved(const std::function<void(const QString&, int, int)>& cb) override
  {
    l->onPluginMoved(cb);
    return true;
  }
  bool onPluginStateChanged(
      const std::function<void(const std::map<QString, PluginStates>&)>& cb) override
  {
    l->onPluginStateChanged(cb);
    return true;
  }
  bool hasMasterExtension(const QString& n) const override { return l->hasMasterExtension(n); }
  bool hasLightExtension(const QString& n) const override { return l->hasLightExtension(n); }
  bool isMasterFlagged(const QString& n) const override { return l->isMasterFlagged(n); }
  bool isMediumFlagged(const QString& n) const override { return l->isMediumFlagged(n); }
  bool isLightFlagged(const QString& n) const override { return l->isLightFlagged(n); }
  bool hasNoRecords(const QString& n) const override { return l->hasNoRecords(n); }
};

struct HostMod
{
  QString internalName;
  QString name;
  QString path;
  bool enabled = true;
  bool missing = false;  // modAt() has nobody for it
};

class Host : public IPluginListHost
{
public:
  Game* game = nullptr;
  std::shared_ptr<Plugins> plugins;
  IPluginList* facade = nullptr;
  bool force          = true;
  std::vector<HostMod> mods;
  QStringList errors;

  const IPluginGame* managedGame() const override { return game; }
  std::shared_ptr<GamePlugins> gamePlugins() const override { return plugins; }
  IPluginList* gamePluginList() const override { return facade; }
  bool forceEnableCoreFiles() const override { return force; }
  bool modEnabled(unsigned int i) const override { return mods.at(i).enabled; }
  std::optional<ModSummary> modAt(unsigned int i) const override
  {
    if (i >= mods.size() || mods[i].missing) {
      return std::nullopt;
    }
    return ModSummary{mods[i].name, mods[i].internalName, mods[i].path};
  }
  unsigned int modIndexOf(const QString& name) const override
  {
    for (std::size_t i = 0; i < mods.size(); ++i) {
      if (mods[i].internalName == name) {
        return static_cast<unsigned int>(i);
      }
    }
    return UINT_MAX;
  }
  QColor mutedTextColor() const override { return QColor(1, 2, 3); }
  QColor criticalTextColor() const override { return QColor(4, 5, 6); }
  QColor containedHighlightColor() const override { return QColor(7, 8, 9); }
  void reportError(const QString& message) override { errors.append(message); }
};

// ---- the model tester's complaints

int g_modelFailures = 0;
QtMessageHandler g_oldHandler = nullptr;

void countFailures(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
  if (msg.contains("FAIL!") || msg.contains("QAbstractItemModelTester")) {
    ++g_modelFailures;
  }
  if (g_oldHandler) {
    g_oldHandler(type, ctx, msg);
  }
}

// ---- a rig: mods in folders, a directory structure over them, a list

struct Rig
{
  QString root;
  Game game;
  std::shared_ptr<Plugins> plugins = std::make_shared<Plugins>();
  Host host;
  QObject parent;
  Facade facade;
  std::unique_ptr<PluginList> list;
  std::unique_ptr<QAbstractItemModelTester> tester;
  std::unique_ptr<DirectoryEntry> tree;
  DirectoryStats stats;
  QString locked;

  explicit Rig(const QString& name)
  {
    root           = kit::scratch(name);
    plugins->folder = root + "/profile";
    QDir().mkpath(plugins->folder);
    locked      = root + "/profile/lockedorder.txt";
    host.game    = &game;
    host.plugins = plugins;
    host.facade  = &facade;
    list         = std::make_unique<PluginList>(host, &parent);
    facade.l     = list.get();
    tester       = std::make_unique<QAbstractItemModelTester>(
        list.get(), QAbstractItemModelTester::FailureReportingMode::Warning);
  }

  QString modDir(const QString& mod) const { return root + "/mods/" + mod; }

  // a mod folder (the name is the internal one; the shown one has a space before its last letter)
  void addMod(const QString& internal, const QString& shown = {})
  {
    HostMod m;
    m.internalName = internal;
    m.name         = shown.isEmpty() ? internal : shown;
    m.path         = modDir(internal);
    QDir().mkpath(m.path);
    host.mods.push_back(m);
  }

  void plugin(const QString& mod, const QString& file, const PluginSpec& spec = {})
  {
    if (host.modIndexOf(mod) == UINT_MAX) {
      addMod(mod);
    }
    write(modDir(mod) + "/" + file, pluginBytes(spec));
  }

  void rebuild()
  {
    tree = std::make_unique<DirectoryEntry>(L"data", nullptr, 0);
    int priority = 0;
    for (const HostMod& m : host.mods) {
      ++priority;
      if (m.enabled) {
        tree->addFromOrigin(W(m.internalName), W(m.path), priority, stats);
      }
    }
  }

  void refresh(bool force = true, const std::function<void(DirectoryEntry&)>& hook = {})
  {
    rebuild();
    if (hook) {
      hook(*tree);
    }
    list->refresh("Default", *tree, locked, force);
  }

  QStringList names() const
  {
    QStringList n = list->pluginNames();
    std::sort(n.begin(), n.end(), [&](const QString& a, const QString& b) {
      return list->priority(a) < list->priority(b);
    });
    return n;
  }

  QModelIndex idx(const QString& name, int column = 0) const
  {
    return list->index(list->priority(name) < 0 ? -1 : list->pluginNames().indexOf(name), column);
  }
};

// ----------------------------------------------------------------------------

void testStatics()
{
  CHECK(PluginList::getColumnName(PluginList::COL_NAME) == "Name");
  CHECK(PluginList::getColumnName(PluginList::COL_PRIORITY) == "Priority");
  CHECK(PluginList::getColumnName(PluginList::COL_MODINDEX) == "Mod Index");
  CHECK(PluginList::getColumnName(PluginList::COL_FLAGS) == "Flags");
  CHECK(PluginList::getColumnName(99) == "unknown");
  CHECK(PluginList::getColumnToolTip(PluginList::COL_NAME) == "Name of the plugin");
  CHECK(PluginList::getColumnToolTip(PluginList::COL_FLAGS).startsWith("Emblems"));
  CHECK(PluginList::getColumnToolTip(PluginList::COL_PRIORITY).startsWith("Load priority"));
  CHECK(PluginList::getColumnToolTip(PluginList::COL_MODINDEX).startsWith("Determines"));
  CHECK(PluginList::getColumnToolTip(99) == "unknown");
}

// the plugin's row and its data
int rowOf(const Rig& r, const QString& name)
{
  return r.list->pluginNames().indexOf(name);
}

QModelIndex ix(const Rig& r, const QString& name, int column = 0)
{
  return r.list->index(rowOf(r, name), column);
}

QVariant cell(const Rig& r, const QString& name, int column, int role = Qt::DisplayRole)
{
  return r.list->data(ix(r, name, column), role);
}

QString tip(const Rig& r, const QString& name)
{
  return cell(r, name, PluginList::COL_NAME, Qt::ToolTipRole).toString();
}

QVariantList icons(const Rig& r, const QString& name)
{
  return cell(r, name, PluginList::COL_FLAGS, Qt::UserRole + 1).toList();
}

bool has(const QString& text, const QString& part)
{
  return text.contains(part);
}

bool logged(const char* text)
{
  return kit::logHas(text, false);
}

void testRefreshFlags()
{
  Rig r("pluginlist-flags");
  r.plugins->medium = true;
  r.game.primary    = {"Skyrim.esm"};
  r.game.enabled    = {"Update.esm"};
  r.plugin("Base", "Skyrim.esm", {.master = true});
  r.plugin("Base", "Update.esm", {.master = true, .masters = {"Skyrim.esm"}});
  r.plugin("Base", "Light.esl", {.light = true});
  r.plugin("ModA", "A.esp", {.masters = {"Skyrim.esm"}, .author = "Alice <b>", .description = "desc"});
  r.plugin("ModA", "B.esp", {.masters = {"A.esp", "Missing.esp"}});
  r.plugin("ModA", "Flagged.esp", {.lightAlt = true});
  r.plugin("ModA", "Med.esm", {.master = true, .medium = true});
  r.plugin("ModA", "Dummy.esp", {.records = 0});
  r.plugin("ModA", "Both.esp", {.lightAlt = true, .medium = true});
  r.plugin("ModA", "Flagged.esm", {.master = true, .lightAlt = true});
  write(r.modDir("ModA") + "/A.ini", "x");
  write(r.modDir("ModA") + "/A - Textures.bsa", "x");
  write(r.modDir("ModA") + "/A.ba2", "x");
  r.host.mods[1].name = "Mod A";
  r.refresh();
  CHECK(r.list->rowCount() == 10);
  CHECK(r.host.errors.isEmpty());
  CHECK(r.list->origin("A.esp") == "Mod A");
  CHECK(r.list->origin("Skyrim.esm") == "Base");
  CHECK(r.list->origin("nobody.esp").isEmpty());
  CHECK(r.list->masters("B.esp") == QStringList({"A.esp", "Missing.esp"}));
  CHECK(r.list->masters("nobody.esp").isEmpty());
  CHECK(r.list->hasMasterExtension("Skyrim.esm"));
  CHECK(!r.list->hasMasterExtension("A.esp"));
  CHECK(!r.list->hasMasterExtension("nobody.esp"));
  CHECK(r.list->hasLightExtension("Light.esl"));
  CHECK(!r.list->hasLightExtension("A.esp"));
  CHECK(!r.list->hasLightExtension("nobody.esp"));
  CHECK(r.list->isMasterFlagged("Skyrim.esm"));
  CHECK(r.list->isMasterFlagged("Med.esm"));
  CHECK(!r.list->isMasterFlagged("A.esp"));
  CHECK(!r.list->isMasterFlagged("nobody.esp"));
  CHECK(r.list->isMediumFlagged("Med.esm"));
  CHECK(!r.list->isMediumFlagged("A.esp"));
  CHECK(!r.list->isMediumFlagged("nobody.esp"));
  CHECK(r.list->isLightFlagged("Flagged.esp"));
  CHECK(!r.list->isLightFlagged("A.esp"));
  CHECK(!r.list->isLightFlagged("nobody.esp"));
  CHECK(r.list->hasNoRecords("Dummy.esp"));
  CHECK(!r.list->hasNoRecords("A.esp"));
  CHECK(!r.list->hasNoRecords("nobody.esp"));
  CHECK(r.list->priority("nobody.esp") == -1);
  CHECK(r.list->loadOrder("nobody.esp") == -1);
  CHECK(r.list->state("nobody.esp") == IPluginList::STATE_MISSING);
  // a name in another case is the same plugin
  CHECK(r.list->priority("a.ESP") == r.list->priority("A.esp"));
  CHECK(r.list->masters("b.ESP").size() == 2);

  // the masters first, the others after them, even when a plugin has a child that is below it too
  int lastMaster = -1, firstOther = 1000;
  for (const QString& n : r.list->pluginNames()) {
    if (r.list->hasMasterExtension(n) || r.list->hasLightExtension(n) || r.list->isMasterFlagged(n)) {
      lastMaster = std::max(lastMaster, r.list->priority(n));
    } else {
      firstOther = std::min(firstOther, r.list->priority(n));
    }
  }
  CHECK(lastMaster < firstOther);

  // the game's own plugin is first and always on; Update.esm is on but can move
  CHECK(r.list->priority("Skyrim.esm") == 0);
  CHECK(r.list->isEnabled("Skyrim.esm"));
  CHECK(r.list->isForceLoaded(rowOf(r, "Skyrim.esm")));
  CHECK(!r.list->isForceLoaded(rowOf(r, "A.esp")));

  // what the tool tips say
  CHECK(has(tip(r, "A.esp"), "<b>Origin</b>: Mod A"));
  CHECK(has(tip(r, "A.esp"), "Alice &lt;b&gt;"));
  CHECK(has(tip(r, "A.esp"), "<b>Description</b>: desc"));
  CHECK(has(tip(r, "A.esp"), "Loads Archives</b>: A - Textures.bsa, A.ba2<br>"));
  CHECK(has(tip(r, "A.esp"), "Loads INI settings"));
  CHECK(has(tip(r, "Skyrim.esm"), "can't be disabled or moved"));
  CHECK(has(tip(r, "Update.esm"), "can't be disabled (enforced"));
  CHECK(has(tip(r, "Flagged.esp"), "flagged as a light plugin (ESL)"));
  CHECK(has(tip(r, "Flagged.esp"), "This ESP is flagged"));
  CHECK(has(tip(r, "Flagged.esm"), "This ESM is flagged"));
  CHECK(has(tip(r, "Med.esm"), "flagged as a medium plugin (ESH)"));
  CHECK(has(tip(r, "Both.esp"), "both light and medium flagged"));
  CHECK(has(tip(r, "Dummy.esp"), "dummy plugin"));

  // the icons of the Flags column
  CHECK(icons(r, "A.esp").contains(":/MO/gui/mainwindow/status/attachment.svg"));
  CHECK(icons(r, "A.esp").contains(":/MO/gui/mainwindow/status/archive-neutral.svg"));
  CHECK(icons(r, "Flagged.esp").contains(":/MO/gui/mainwindow/status/awaiting.svg"));
  CHECK(!icons(r, "Flagged.esm").contains(":/MO/gui/mainwindow/status/plugin-flag.svg"));
  CHECK(icons(r, "Med.esm").contains(":/MO/gui/mainwindow/status/plugin-flag.svg"));
  CHECK(icons(r, "Both.esp").contains(":/MO/gui/mainwindow/status/warning.svg"));
  CHECK(icons(r, "Dummy.esp").contains(":/MO/gui/mainwindow/status/no-records.svg"));
  CHECK(icons(r, "Skyrim.esm").isEmpty());

  // the model
  CHECK(g_modelFailures == 0);
}
// six plugins: the game's master, a master, and four plugins (B needs A)
void standard(Rig& r)
{
  r.game.primary = {"Skyrim.esm"};
  r.plugin("Base", "Skyrim.esm", {.master = true});
  r.plugin("Base", "Update.esm", {.master = true, .masters = {"Skyrim.esm"}});
  r.plugin("ModA", "A.esp", {.masters = {"Skyrim.esm"}});
  r.plugin("ModA", "B.esp", {.masters = {"A.esp"}});
  r.plugin("ModB", "C.esp");
  r.plugin("ModB", "D.esp");
}

using PS = IPluginList::PluginStates;

QStringList order(const Rig& r)
{
  return r.names();
}

QModelIndexList ixs(const Rig& r, const QStringList& names, int column = 0)
{
  QModelIndexList result;
  for (const QString& n : names) {
    result.append(ix(r, n, column));
  }
  return result;
}

// what the state-change callbacks were told
struct Notes
{
  std::vector<std::map<QString, PS>> told;
  boost::signals2::connection connection;
  explicit Notes(Rig& r)
  {
    connection = r.list->onPluginStateChanged(
        [this](const std::map<QString, PS>& m) { told.push_back(m); });
  }
  ~Notes() { connection.disconnect(); }
};

void testEnable()
{
  Rig r("pluginlist-enable");
  standard(r);
  r.refresh();
  Notes notes(r);
  QSignalSpy written(r.list.get(), &PluginList::writePluginsList);
  QSignalSpy changed(r.list.get(), &PluginList::esplist_changed);

  CHECK(r.list->isEnabled("Skyrim.esm"));
  CHECK(!r.list->isEnabled("A.esp"));
  CHECK(!r.list->isEnabled("nobody.esp"));
  CHECK(r.list->isEnabled(rowOf(r, "Skyrim.esm")));
  bool threw = false;
  try {
    r.list->isEnabled(99);
  } catch (const std::out_of_range&) {
    threw = true;
  }
  CHECK(threw);
  CHECK(r.list->state("A.esp") == IPluginList::STATE_INACTIVE);
  CHECK(r.list->state("Skyrim.esm") == IPluginList::STATE_ACTIVE);

  r.list->enableESP("A.esp");
  CHECK(r.list->isEnabled("A.esp"));
  CHECK(written.count() == 1);
  CHECK(changed.count() >= 1);  // the writePluginsList slot regenerates the indexes
  CHECK(notes.told.size() == 1 && notes.told[0].at("A.esp") == IPluginList::STATE_ACTIVE);
  CHECK(r.plugins->written == 0);  // nothing is written until someone saves
  r.list->enableESP("A.esp");  // already
  CHECK(written.count() == 2);
  CHECK(notes.told.size() == 1);
  r.list->enableESP("A.esp", false);
  CHECK(!r.list->isEnabled("A.esp"));
  CHECK(notes.told.size() == 2 && notes.told[1].at("A.esp") == IPluginList::STATE_INACTIVE);
  // the game's own plugin stays on
  r.list->enableESP("Skyrim.esm", false);
  CHECK(r.list->isEnabled("Skyrim.esm"));
  CHECK(notes.told.size() == 2);
  r.list->enableESP("nobody.esp");
  CHECK(r.host.errors.size() == 1 && r.host.errors[0] == "Plugin not found: nobody.esp");

  // setEnabled: invalid rows and the game's own plugin are skipped
  notes.told.clear();
  r.list->setEnabled({ix(r, "C.esp"), QModelIndex(), ix(r, "Skyrim.esm")}, true);
  CHECK(r.list->isEnabled("C.esp"));
  CHECK(notes.told.size() == 1 && notes.told[0].size() == 1 && notes.told[0].count("C.esp") == 1);
  r.list->setEnabled({ix(r, "C.esp")}, true);  // nothing to change: nobody is told
  CHECK(notes.told.size() == 1);
  r.list->setEnabled({}, false);
  CHECK(notes.told.size() == 1);

  // all of them
  r.list->setEnabledAll(true);
  CHECK(r.list->isEnabled("A.esp") && r.list->isEnabled("B.esp") && r.list->isEnabled("D.esp") &&
        r.list->isEnabled("Update.esm"));
  CHECK(notes.told.size() == 2 && notes.told[1].size() == 4);
  r.list->setEnabledAll(true);
  CHECK(notes.told.size() == 2);
  CHECK(cell(r, "Skyrim.esm", PluginList::COL_MODINDEX).toString() == "00");
  CHECK(cell(r, "Update.esm", PluginList::COL_MODINDEX).toString() == "01");
  CHECK(cell(r, "D.esp", PluginList::COL_MODINDEX).toString() == "05");
  CHECK(r.list->loadOrder("D.esp") == 5);
  r.list->setEnabledAll(false);
  CHECK(!r.list->isEnabled("A.esp") && r.list->isEnabled("Skyrim.esm"));
  CHECK(r.list->loadOrder("A.esp") == -1);
  CHECK(cell(r, "A.esp", PluginList::COL_MODINDEX).toString().isEmpty());
  CHECK(r.list->state("A.esp") == IPluginList::STATE_INACTIVE);

  // toggling flips each one
  r.list->setEnabled(ixs(r, {"A.esp", "B.esp"}), true);
  notes.told.clear();
  r.list->toggleState(ixs(r, {"A.esp", "C.esp"}) << QModelIndex() << ix(r, "Skyrim.esm"));
  CHECK(!r.list->isEnabled("A.esp") && r.list->isEnabled("C.esp") && r.list->isEnabled("B.esp"));
  CHECK(r.list->isEnabled("Skyrim.esm"));

  // a plugin whose master is off is told so
  r.list->setEnabledAll(false);
  r.list->setEnabled(ixs(r, {"B.esp"}), true);
  CHECK(has(tip(r, "B.esp"), "Missing Masters</b>: <b>A.esp</b>"));
  CHECK(icons(r, "B.esp").contains(":/MO/gui/mainwindow/status/warning.svg"));
  r.list->setEnabled(ixs(r, {"A.esp"}), true);
  CHECK(!has(tip(r, "B.esp"), "Missing Masters"));
  CHECK(has(tip(r, "B.esp"), "Enabled Masters</b>: A.esp"));

  // what the user ticks is announced; what MO2 or a plugin changes isn't
  QSignalSpy byHand(r.list.get(), &PluginList::userToggledPlugins);
  r.list->enableESP("D.esp");
  r.list->enableESP("D.esp", false);
  r.list->setState("D.esp", IPluginList::STATE_INACTIVE);
  CHECK(byHand.isEmpty());
  r.list->setEnabled(ixs(r, {"D.esp"}), true);
  r.list->toggleState(ixs(r, {"D.esp"}));
  CHECK(byHand.count() == 2);
  CHECK(byHand[0][0].toStringList() == QStringList{"D.esp"} && byHand[0][1].toBool());
  CHECK(!byHand[1][1].toBool());
  byHand.clear();

  // the model's own checkbox
  CHECK(r.list->setData(ix(r, "D.esp"), Qt::Checked, Qt::CheckStateRole));
  CHECK(byHand.count() == 1 && byHand[0][1].toBool());
  CHECK(r.list->isEnabled("D.esp"));
  CHECK(r.list->timeElapsedSinceLastChecked() < 2000);
  CHECK(r.list->setData(ix(r, "D.esp"), Qt::Unchecked, Qt::CheckStateRole));
  CHECK(!r.list->isEnabled("D.esp"));
  // the game's own plugin can't be switched off
  CHECK(r.list->setData(ix(r, "Skyrim.esm"), Qt::Unchecked, Qt::CheckStateRole));
  CHECK(r.list->isEnabled("Skyrim.esm"));
  // other roles and columns
  CHECK(!r.list->setData(ix(r, "D.esp"), "x", Qt::DisplayRole));
  CHECK(!r.list->setData(ix(r, "D.esp", PluginList::COL_NAME), "x", Qt::EditRole));
  CHECK(!r.list->setData(ix(r, "D.esp", PluginList::COL_PRIORITY), "x", Qt::EditRole));
  CHECK(r.list->setData(ix(r, "D.esp", PluginList::COL_PRIORITY), "2", Qt::EditRole));
  CHECK(r.list->priority("D.esp") == 2);

  CHECK(g_modelFailures == 0);
}

// a callback that throws must not stop the list
void testNotifyThrows()
{
  Rig r("pluginlist-throws");
  standard(r);
  r.refresh();
  boost::signals2::connection c = r.list->onPluginStateChanged(
      [](const std::map<QString, PS>&) { throw std::runtime_error("boom"); });
  kit::logLines().clear();
  r.list->setEnabled(ixs(r, {"A.esp"}), true);
  CHECK(logged("failed to invoke state changed notification: boom"));
  CHECK(r.list->isEnabled("A.esp"));
  kit::logLines().clear();
  CHECK(r.list->setData(ix(r, "B.esp"), Qt::Checked, Qt::CheckStateRole));
  CHECK(logged("failed to invoke state changed notification: boom"));
  CHECK(r.list->isEnabled("B.esp"));
  c.disconnect();
  c = r.list->onPluginStateChanged([](const std::map<QString, PS>&) { throw 5; });
  kit::logLines().clear();
  r.list->setEnabled(ixs(r, {"C.esp"}), true);
  CHECK(logged("failed to invoke state changed notification: unknown exception"));
  kit::logLines().clear();
  CHECK(r.list->setData(ix(r, "D.esp"), Qt::Checked, Qt::CheckStateRole));
  CHECK(logged("failed to invoke state changed notification: unknown exception"));
  c.disconnect();
  CHECK(g_modelFailures == 0);
}
// the drop of a drag of these plugins
bool drop(Rig& r, const QStringList& names, int row, const QModelIndex& parent = QModelIndex(),
          Qt::DropAction action = Qt::MoveAction)
{
  std::unique_ptr<QMimeData> mime(r.list->mimeData(ixs(r, names)));
  return r.list->dropMimeData(mime.get(), action, row, 0, parent);
}

void testPriorities()
{
  Rig r("pluginlist-priorities");
  standard(r);
  r.refresh();
  r.list->setEnabledAll(true);
  std::vector<std::tuple<QString, int, int>> moves;
  r.list->onPluginMoved([&](const QString& n, int from, int to) { moves.emplace_back(n, from, to); });
  const QStringList start = {"Skyrim.esm", "Update.esm", "A.esp", "B.esp", "C.esp", "D.esp"};
  CHECK(order(r) == start);

  // Moving past the end or against a dependency must not reverse the selected pair.
  {
    QSignalSpy writes(r.list.get(), &PluginList::writePluginsList);
    r.list->shiftPluginsPriority(ixs(r, {"C.esp", "D.esp"}), 1);
    CHECK(order(r) == start);
    r.list->shiftPluginsPriority(ixs(r, {"C.esp", "B.esp"}), -1);
    CHECK(order(r) == start);  // B cannot pass its master A
    CHECK(writes.isEmpty());
    r.list->shiftPluginsPriority(ixs(r, {"C.esp", "C.esp"}), -1);
    CHECK(r.list->priority("C.esp") == 3);
    r.list->shiftPluginsPriority(ixs(r, {"C.esp"}), 1);
    CHECK(order(r) == start);
  }
  // D can't go above the masters, and the game's own plugin stays put
  r.list->sendToPriority({ix(r, "D.esp")}, 0);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "D.esp", "A.esp", "B.esp", "C.esp"}));
  CHECK(!moves.empty() && std::get<0>(moves.back()) == "D.esp");
  r.list->sendToPriority({ix(r, "Skyrim.esm"), QModelIndex()}, 5);  // forced and invalid ones don't move
  CHECK(order(r).first() == "Skyrim.esm" && order(r)[1] == "Update.esm");
  // a batch goes in the order it had; A can't pass its child B, which then goes to the end
  r.list->sendToPriority(ixs(r, {"A.esp", "B.esp"}), 6);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "D.esp", "A.esp", "C.esp", "B.esp"}));
  // the final priority is where the first of them ends up
  r.list->sendToPriority(ixs(r, {"C.esp"}), 5, true);
  CHECK(r.list->priority("C.esp") == 5);
  r.list->sendToPriority(ixs(r, {"C.esp"}), 2, true);
  CHECK(r.list->priority("C.esp") == 2);

  // shifting
  r.list->shiftPluginsPriority(ixs(r, {"B.esp"}), -1);
  CHECK(r.list->priority("B.esp") == 5);  // A is B's master: it stays below A
  r.list->shiftPluginsPriority(ixs(r, {"D.esp", "C.esp"}), 1);
  CHECK(order(r).indexOf("D.esp") > order(r).indexOf("C.esp") - 1);
  const QStringList before = order(r);
  r.list->shiftPluginsPriority(ixs(r, {"Skyrim.esm"}), 3);  // the game's own plugin
  CHECK(order(r) == before);
  r.list->shiftPluginsPriority({}, 1);
  CHECK(order(r) == before);
  r.list->shiftPluginsPriority(ixs(r, {order(r).last()}), 1);  // past the end
  CHECK(order(r) == before);
  r.list->shiftPluginsPriority(ixs(r, {order(r)[2]}), -9);  // before the start
  CHECK(order(r) == before);
  r.list->shiftPluginsPriority(ixs(r, {order(r)[3], order(r)[4]}), -1);
  CHECK(order(r) != before);

  // setPriority by name
  r.list->setLoadOrder(start);
  CHECK(order(r) == start);
  CHECK(!r.list->setPriority("C.esp", -1));
  CHECK(!r.list->setPriority("C.esp", 6));
  CHECK(!r.list->setPriority("nobody.esp", 3));
  CHECK(r.list->setPriority("C.esp", 3));  // B is at 3: C goes behind it? no: C lands at 3
  CHECK(r.list->priority("C.esp") == 3);
  CHECK(r.list->setPriority("D.esp", 2));
  CHECK(r.list->priority("D.esp") == 2);
  CHECK(r.list->setPriority("D.esp", 4));  // down: it ends at that priority
  CHECK(r.list->priority("D.esp") == 4);
  CHECK(r.list->setPriority("D.esp", 2));  // where it is

  // the load order from outside
  r.list->setLoadOrder({"D.esp", "nobody.esp", "C.esp", "D.esp"});
  CHECK(r.list->priority("D.esp") == 0 && r.list->priority("C.esp") == 1);

  // the plugin at a priority, and a priority nothing has: said in the log
  const auto at = reach(ByPriority{});
  CHECK(((*r.list).*at)(0) == rowOf(r, "D.esp"));
  kit::logLines().clear();
  CHECK(((*r.list).*at)(99) == -1);
  CHECK(logged("No plugin with priority 99"));

  CHECK(g_modelFailures == 0);
}

void testDrop()
{
  Rig r("pluginlist-drop");
  standard(r);
  r.refresh();
  r.list->setEnabledAll(true);
  CHECK(r.list->supportedDropActions() == Qt::MoveAction);
  CHECK(drop(r, {"D.esp"}, 0, QModelIndex(), Qt::IgnoreAction));
  CHECK(order(r).last() == "D.esp");
  // dropped on a row: takes its place
  CHECK(!drop(r, {"D.esp"}, rowOf(r, "C.esp")));
  CHECK(order(r).indexOf("D.esp") == order(r).indexOf("C.esp") - 1);
  // dropped on an item: the parent says where
  CHECK(!drop(r, {"D.esp"}, -1, ix(r, "A.esp")));
  CHECK(r.list->priority("D.esp") == 2);
  // dropped on nothing: the end
  CHECK(!drop(r, {"D.esp"}, -1));
  CHECK(order(r).last() == "D.esp");
  CHECK(!drop(r, {"A.esp", "B.esp"}, 99));
  CHECK(order(r).mid(4) == QStringList({"A.esp", "B.esp"}) || order(r).last() == "B.esp");
  CHECK(!drop(r, {"D.esp"}, rowOf(r, "Skyrim.esm")));  // never above the game's plugin
  CHECK(r.list->priority("Skyrim.esm") == 0);

  // what each row can do
  const auto flagsOf = [&](const QString& n, int column) { return r.list->flags(ix(r, n, column)); };
  CHECK(!(flagsOf("Skyrim.esm", 0) & Qt::ItemIsDragEnabled));
  CHECK(!(flagsOf("Skyrim.esm", 0) & Qt::ItemIsUserCheckable));
  CHECK(!(flagsOf("Skyrim.esm", PluginList::COL_PRIORITY) & Qt::ItemIsEditable));
  CHECK(!r.list->setData(ix(r, "Skyrim.esm", PluginList::COL_PRIORITY), 4, Qt::EditRole));
  CHECK(!r.list->setPriority("Skyrim.esm", 4));
  CHECK(!drop(r, {"Skyrim.esm"}, -1));
  CHECK(r.list->priority("Skyrim.esm") == 0);

  // The row of a plugin dragged before a refresh may now belong to another plugin.
  {
    const auto was = order(r);
    QMimeData stale;
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    QMap<int, QVariant> roles{{Qt::DisplayRole, QString("formerly.esp")}};
    out << rowOf(r, "D.esp") << int(PluginList::COL_NAME) << roles;
    stale.setData("application/x-qabstractitemmodeldatalist", bytes);
    CHECK(!r.list->dropMimeData(&stale, Qt::MoveAction, -1, 0, {}));
    CHECK(order(r) == was);
  }
  CHECK(flagsOf("A.esp", 0) & Qt::ItemIsDragEnabled);
  CHECK(flagsOf("A.esp", 0) & Qt::ItemIsUserCheckable);
  CHECK(!(flagsOf("A.esp", 0) & Qt::ItemIsDropEnabled));
  CHECK(!(flagsOf("A.esp", 0) & Qt::ItemIsEditable));
  CHECK(flagsOf("A.esp", PluginList::COL_PRIORITY) & Qt::ItemIsEditable);
  CHECK(r.list->flags(QModelIndex()) & Qt::ItemIsDropEnabled);
  CHECK(g_modelFailures == 0);
}
// several plugins moved at once keep their order among themselves, whatever
// order the selection gives them in
void testBatchOrder()
{
  Rig r("pluginlist-batchorder");
  standard(r);
  r.plugin("ModB", "E.esp");
  r.plugin("ModB", "F.esp");
  r.refresh();
  r.list->setEnabledAll(true);
  const QStringList start = {"Skyrim.esm", "Update.esm", "A.esp", "B.esp",
                             "C.esp",      "D.esp",      "E.esp", "F.esp"};
  r.list->setLoadOrder(start);
  CHECK(order(r) == start);

  // dragged down to the end, the lower one selected first
  CHECK(!drop(r, {"E.esp", "C.esp"}, -1));
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "A.esp", "B.esp", "D.esp",
                                 "F.esp", "C.esp", "E.esp"}));
  // dragged up, three apart, in a mixed order
  r.list->setLoadOrder(start);
  CHECK(!drop(r, {"E.esp", "C.esp", "F.esp"}, rowOf(r, "A.esp")));
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "C.esp", "E.esp", "F.esp",
                                 "A.esp", "B.esp", "D.esp"}));
  // Send to > priority, up, the lower one first
  r.list->setLoadOrder(start);
  r.list->sendToPriority(ixs(r, {"F.esp", "D.esp"}), 3);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "A.esp", "D.esp", "F.esp",
                                 "B.esp", "C.esp", "E.esp"}));
  // Send to > bottom and top
  r.list->setLoadOrder(start);
  r.list->sendToPriority(ixs(r, {"D.esp", "C.esp"}), INT_MAX);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "A.esp", "B.esp", "E.esp",
                                 "F.esp", "C.esp", "D.esp"}));
  // A can't pass its child B: it stays, and D still goes to the end
  r.list->setLoadOrder(start);
  r.list->sendToPriority(ixs(r, {"D.esp", "A.esp"}), INT_MAX);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "A.esp", "B.esp", "C.esp",
                                 "E.esp", "F.esp", "D.esp"}));
  // one from above the drop and one from below land together, in their order
  r.list->setLoadOrder(start);
  CHECK(!drop(r, {"F.esp", "C.esp"}, rowOf(r, "E.esp")));
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "A.esp", "B.esp", "D.esp",
                                 "C.esp", "F.esp", "E.esp"}));
  // the top, past the masters, with the game's plugin in the selection
  r.list->setLoadOrder(start);
  r.list->sendToPriority(ixs(r, {"F.esp", "Skyrim.esm", "D.esp"}), 0);  // the forced one stays
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "D.esp", "F.esp", "A.esp",
                                 "B.esp", "C.esp", "E.esp"}));
  // Send to > priority with the final priority, down
  r.list->setLoadOrder(start);
  r.list->sendToPriority(ixs(r, {"E.esp", "C.esp"}), 6, true);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "A.esp", "B.esp", "D.esp",
                                 "C.esp", "E.esp", "F.esp"}));
  // and up
  r.list->setLoadOrder(start);
  r.list->sendToPriority(ixs(r, {"F.esp", "D.esp"}), 2, true);
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "D.esp", "F.esp", "A.esp",
                                 "B.esp", "C.esp", "E.esp"}));
  // a locked one in the batch goes back to its place; the others keep their order
  r.list->setLoadOrder(start);
  r.list->refreshLoadOrder();  // the load order numbers the lock takes
  r.list->lockESPIndex(rowOf(r, "D.esp"), true);
  r.list->sendToPriority(ixs(r, {"F.esp", "D.esp", "C.esp"}), 2);
  CHECK(r.list->priority("D.esp") == 5);
  CHECK(order(r).indexOf("C.esp") < order(r).indexOf("F.esp"));
  CHECK(order(r).indexOf("F.esp") < order(r).indexOf("A.esp"));
  CHECK(order(r).first() == "Skyrim.esm");
  CHECK(g_modelFailures == 0);
}

void testStatesFile()
{
  Rig r("pluginlist-statesfile");
  standard(r);
  write(r.plugins->pluginsTxt(), "# test\r\n*A.esp\r\nB.esp\r\n*Ghost1.esp\r\n*Ghost2.esp\r\n*Ghost3.esp\r\n*Ghost4.esp\r\n*Ghost5.esp\r\n*Ghost6.esp\r\n");
  write(r.plugins->loadOrderTxt(), "D.esp\r\nC.esp\r\nA.esp\r\nB.esp\r\n");
  kit::logLines().clear();
  r.refresh();
  CHECK(r.list->isEnabled("A.esp"));
  CHECK(!r.list->isEnabled("B.esp"));
  CHECK(!r.list->isEnabled("C.esp"));
  CHECK(r.list->isEnabled("Skyrim.esm"));
  // the masters first, the rest in the file's order
  CHECK(order(r) == QStringList({"Skyrim.esm", "Update.esm", "D.esp", "C.esp", "A.esp", "B.esp"}));
  CHECK(r.plugins->read == 1);
  // the missing ones are logged once, all in one line
  CHECK(!logged("weren't found"));
  QCoreApplication::processEvents();
  CHECK(logged("6 plugins in the profile's plugin list weren't found"));
  CHECK(logged("Ghost1.esp, Ghost2.esp, Ghost3.esp, Ghost4.esp, Ghost5.esp, ..."));
  CHECK(logged("plugins not found: Ghost1.esp"));
  kit::logLines().clear();
  QCoreApplication::processEvents();
  CHECK(!logged("weren't found"));

  // a few missing ones are all named
  write(r.plugins->pluginsTxt(), "*A.esp\r\n*Ghost1.esp\r\n*Ghost2.esp\r\n");
  r.refresh();
  QCoreApplication::processEvents();
  CHECK(logged("2 plugins in the profile's plugin list weren't found (their mods are missing or inactive): Ghost1.esp, Ghost2.esp"));

  // saved and read again, it comes back as it was
  r.list->setEnabled(ixs(r, {"C.esp", "D.esp"}), true);
  CHECK(r.list->saveTo(r.locked));
  CHECK(r.plugins->written == 1);
  // a list that can't be saved is reported, and the other is still written
  // (before, the exception reached the event loop and closed MO2)
  r.plugins->throwOnWrite = true;
  QFile::remove(r.locked);
  CHECK(!r.list->saveTo(r.locked));
  r.plugins->throwOnWrite = false;
  CHECK(r.host.errors.size() == 1 &&
        r.host.errors[0] == "Failed to save the plugin list: plugins.txt is held");
  CHECK(QFileInfo::exists(r.locked));
  r.host.errors.clear();
  CHECK(!r.list->saveTo(r.root + "/no/such/folder/lockedorder.txt"));
  CHECK(r.host.errors.size() == 1 &&
        r.host.errors[0].startsWith("Failed to save the locked plugin order: Failed to save '"));
  r.host.errors.clear();
  r.plugins->written = 1;
  const QStringList saved = order(r);
  CHECK(has(QString::fromUtf8(read(r.plugins->pluginsTxt())), "*C.esp"));
  Rig r2("pluginlist-statesfile2");
  standard(r2);
  r2.plugins->folder = r.plugins->folder;
  r2.refresh();
  CHECK(order(r2) == saved);
  CHECK(r2.list->isEnabled("C.esp") && r2.list->isEnabled("D.esp") && r2.list->isEnabled("A.esp"));
  CHECK(g_modelFailures == 0);
}

void testLocked()
{
  Rig r("pluginlist-locked");
  standard(r);
  r.plugin("ModB", "E.esp");
  write(r.locked, "# comment\r\nA.esp|3\r\nB.esp|0\r\nE.esp|0\r\nSkyrim.esm|0\r\nGhost.esp|1\r\nD.esp|99\r\nUpdate.esm|6\r\nC.esp|6\r\n"
                  "bad line\r\nE.esp|x\r\nF.esp|-1\r\na|b|1\r\n");
  kit::logLines().clear();
  r.refresh();
  r.list->setEnabledAll(true);
  CHECK(logged("locked order file: invalid line #10: bad line"));
  CHECK(logged("locked order file: invalid line #11: E.esp|x"));
  CHECK(logged("locked order file: invalid line #12: F.esp|-1"));
  CHECK(logged("locked order file: invalid line #13: a|b|1"));
  for (const QString& n : {"A.esp", "B.esp", "C.esp", "D.esp", "E.esp", "Update.esm"}) {
    CHECK(r.list->isESPLocked(rowOf(r, n)));
  }
  CHECK(!r.list->isESPLocked(rowOf(r, "Skyrim.esm")));
  CHECK(icons(r, "A.esp").contains(":/MO/gui/mainwindow/status/locked.svg"));
  r.list->saveTo(r.locked);
  const QStringList lines = QString::fromUtf8(read(r.locked)).split("\r\n");
  CHECK(lines[0] == "# This file was automatically generated by Mod Organizer.");
  CHECK(lines.contains("A.esp|3"));
  CHECK(lines.contains("B.esp|1"));  // the first place is the game's own plugin: next one
  CHECK(lines.contains("E.esp|2"));  // then the one after the first's
  CHECK(lines.contains("Ghost.esp|1"));
  CHECK(lines.contains("D.esp|99"));
  CHECK(lines.contains("Update.esm|6"));
  CHECK(lines.contains("C.esp|7"));  // behind the end of the list
  CHECK(!lines.contains("Skyrim.esm|0"));

  // a locked order that opens and can't be read (another program holds part of it): no
  // hang, said, and a save leaves the file as it is until it is read again
  {
    const QByteArray was = read(r.locked);
    r.host.errors.clear();
    {
      faultseam::HangGuard guard("reading a locked order that can't be read");
      faultseam::LockedBytes held(QDir::toNativeSeparators(r.locked).toStdWString());
      CHECK(held.locked());
      r.refresh();
    }
    CHECK(r.host.errors.size() == 1 && r.host.errors[0].contains("can't be read"));
    CHECK(r.list->saveTo(r.locked));
    CHECK(read(r.locked) == was);
    r.host.errors.clear();
    r.refresh();
    CHECK(r.host.errors.isEmpty());
    CHECK(r.list->isESPLocked(rowOf(r, "A.esp")));
  }

  // A mod toggle can enable the plugin outside the list's own checkbox.
  {
    Rig p("pluginlist-lock-after-enable");
    standard(p);
    p.refresh();
    const int row = rowOf(p, "C.esp");
    p.list->lockESPIndex(row, true);
    CHECK(!p.list->isESPLocked(row));
    p.list->enableESP("C.esp");
    CHECK(p.list->loadOrder("C.esp") == 1);
    p.list->lockESPIndex(row, true);
    CHECK(p.list->saveTo(p.locked));
    CHECK(read(p.locked).contains("C.esp|1\r\n"));
    p.refresh();
    CHECK(p.list->isESPLocked(rowOf(p, "C.esp")));
  }
  // lock and unlock one
  Rig q("pluginlist-lock2");
  standard(q);
  q.refresh();
  q.list->setEnabledAll(true);
  QSignalSpy written(q.list.get(), &PluginList::writePluginsList);
  QSignalSpy changed(q.list.get(), &PluginList::dataChanged);
  q.list->lockESPIndex(rowOf(q, "Skyrim.esm"), true);  // the game's own plugin can't be locked
  CHECK(!q.list->isESPLocked(rowOf(q, "Skyrim.esm")) && written.count() == 0);
  q.list->lockESPIndex(rowOf(q, "C.esp"), true);
  CHECK(q.list->isESPLocked(rowOf(q, "C.esp")));
  CHECK(written.count() == 1 && changed.count() == 1);
  q.list->lockESPIndex(rowOf(q, "C.esp"), false);
  CHECK(!q.list->isESPLocked(rowOf(q, "C.esp")));
  q.list->lockESPIndex(rowOf(q, "C.esp"), false);  // not locked: still tells the view
  CHECK(written.count() == 3);
  bool threw = false;
  try {
    q.list->lockESPIndex(77, true);
  } catch (const std::out_of_range&) {
    threw = true;
  }
  CHECK(threw);

  // a locked plugin is put back where it was locked when the order changes
  q.list->lockESPIndex(rowOf(q, "D.esp"), true);  // load order 5, the last
  q.list->sendToPriority({ix(q, "D.esp")}, 2);
  CHECK(q.list->priority("D.esp") == 5);
  q.list->lockESPIndex(rowOf(q, "C.esp"), true);
  q.list->setEnabled({ix(q, "C.esp")}, false);
  CHECK(q.list->getIndexPriority(rowOf(q, "D.esp")) == "04" || !q.list->getIndexPriority(rowOf(q, "D.esp")).isEmpty());
  // a locked plugin that is disabled stays where it is (MO 2449): before, each order
  // refresh moved it one row, past the plugin now at its place, and wrote the lists again
  {
    const QStringList was = order(q);
    QSignalSpy rewritten(q.list.get(), &PluginList::writePluginsList);
    for (int i = 0; i < 3; ++i) {
      q.list->refreshLoadOrder();
      CHECK(order(q) == was);
    }
    CHECK(rewritten.count() == 0);
    // its lock is kept, and holds again once it is enabled
    CHECK(q.list->isESPLocked(rowOf(q, "C.esp")));
  }
  CHECK(g_modelFailures == 0);
}
// a file's write time (the file has to be open to be given one)
void stamp(const QString& path, const QDateTime& time)
{
  QFile f(path);
  if (f.open(QIODevice::ReadWrite)) {
    f.setFileTime(time, QFileDevice::FileModificationTime);
  }
}

HANDLE holdFile(const QString& path)
{
  return CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                     FILE_ATTRIBUTE_NORMAL, nullptr);
}

void testSaveLoadOrder()
{
  Rig r("pluginlist-saveorder");
  standard(r);
  r.game.mechanism = IPluginGame::LoadOrderMechanism::FileTime;
  r.refresh();
  r.list->setEnabledAll(true);
  const auto when = [&](const QString& mod, const QString& file) {
    return QFileInfo(r.modDir(mod) + "/" + file).lastModified(QTimeZone::UTC);
  };
  QStringList lockedNames{"stale"};
  CHECK(r.list->saveLoadOrder(*r.tree, &lockedNames));
  CHECK(lockedNames == QStringList({"stale"}));
  // one day apart, in the order of the list
  CHECK(when("ModA", "A.esp").daysTo(when("ModA", "B.esp")) == 1);
  CHECK(when("ModA", "B.esp").daysTo(when("ModB", "C.esp")) == 1);
  CHECK(when("Base", "Skyrim.esm").daysTo(when("Base", "Update.esm")) == 1);
  // a second time every file is dated already
  const auto before = when("ModA", "A.esp");
  CHECK(r.list->saveLoadOrder(*r.tree));
  CHECK(when("ModA", "A.esp") == before);

  // a plugin open in another program, or read-only as its archive had it, is dated like
  // the others
  r.list->setLoadOrder({"Skyrim.esm", "Update.esm", "D.esp", "C.esp", "A.esp", "B.esp"});
  HANDLE h = holdFile(r.modDir("ModB") + "/C.esp");
  CHECK(h != INVALID_HANDLE_VALUE);
  lockedNames.clear();
  QFile::setPermissions(r.modDir("ModA") + "/A.esp", QFileDevice::ReadOwner);
  CHECK(r.list->saveLoadOrder(*r.tree, &lockedNames));
  CHECK(lockedNames.isEmpty());
  CloseHandle(h);
  QFile::setPermissions(r.modDir("ModA") + "/A.esp",
                        QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  CHECK(when("ModB", "D.esp").daysTo(when("ModB", "C.esp")) == 1);
  CHECK(when("ModB", "C.esp").daysTo(when("ModA", "A.esp")) == 1);
  CHECK(when("ModA", "A.esp").daysTo(when("ModA", "B.esp")) == 1);

  // one that can't be dated is named and the others are dated; none is ever written
  {
    r.list->setLoadOrder({"Skyrim.esm", "Update.esm", "D.esp", "C.esp", "B.esp", "A.esp"});
    const QByteArray content = read(r.modDir("ModB") + "/D.esp");
    faultseam::FailImport<BOOL, HANDLE, const FILETIME*, const FILETIME*, const FILETIME*>
        times("SetFileTime", nullptr, FALSE, ERROR_INVALID_PARAMETER);
    const auto before = when("ModB", "D.esp");
    lockedNames.clear();
    kit::logLines().clear();
    CHECK(!r.list->saveLoadOrder(*r.tree, &lockedNames));
    CHECK(lockedNames.size() == times.failed() && lockedNames.size() > 1);
    CHECK(logged("can't set the file time of"));
    CHECK(when("ModB", "D.esp") == before);
    CHECK(!r.list->saveLoadOrder(*r.tree));  // nobody to tell: the same result
    CHECK(read(r.modDir("ModB") + "/D.esp") == content);
  }
  // a plugin that is gone from the disk
  QFile::rename(r.modDir("ModB") + "/D.esp", r.modDir("ModB") + "/D.away");
  lockedNames.clear();
  CHECK(!r.list->saveLoadOrder(*r.tree, &lockedNames));
  CHECK(lockedNames == QStringList({"D.esp"}));
  QFile::rename(r.modDir("ModB") + "/D.away", r.modDir("ModB") + "/D.esp");
  CHECK(r.list->saveLoadOrder(*r.tree));

  // plugins the structure doesn't have are skipped
  DirectoryEntry empty(L"data", nullptr, 0);
  CHECK(r.list->saveLoadOrder(empty));

  // the other games keep the order in plugins.txt
  r.game.mechanism = IPluginGame::LoadOrderMechanism::PluginsTxt;
  CHECK(r.list->saveLoadOrder(*r.tree));
  r.game.mechanism = IPluginGame::LoadOrderMechanism::FileTime;
  r.host.game      = nullptr;
  kit::logLines().clear();
  CHECK(r.list->saveLoadOrder(*r.tree));
  CHECK(logged("no game plugin is managed"));
  CHECK(g_modelFailures == 0);
}

void testRefreshGuards()
{
  Rig r("pluginlist-guards");
  standard(r);
  int refreshed = 0;
  r.list->onRefreshed([&] { ++refreshed; });
  r.refresh();
  CHECK(refreshed == 1);
  // no game: nothing changes
  r.host.game = nullptr;
  kit::logLines().clear();
  r.refresh();
  CHECK(logged("Cannot refresh plugin list for profile 'Default' (force=true)"));
  CHECK(refreshed == 1 && r.list->rowCount() == 6);
  r.host.game = &r.game;

  // a game that can't read its lists: the model is whole again afterwards
  QSignalSpy resets(r.list.get(), &QAbstractItemModel::modelReset);
  r.plugins->throwOnRead = true;
  bool threw = false;
  try {
    r.refresh();
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);
  CHECK(resets.count() == 1);
  r.plugins->throwOnRead = false;
  r.refresh();
  CHECK(r.list->rowCount() == 6);
  CHECK(resets.count() == 2);

  // a forced refresh inside a change that was begun keeps that change open
  r.list->setProperty("__aboutToChange", true);
  r.refresh();
  CHECK(r.list->property("__aboutToChange").toBool());
  r.list->setProperty("__aboutToChange", false);

  // the setting that lets the game's own plugins move: the first ones are not forced
  r.host.force = false;
  r.refresh();
  CHECK(!r.list->isForceLoaded(rowOf(r, "Skyrim.esm")));
  r.list->setEnabled(ixs(r, {"Skyrim.esm"}), true);
  r.list->setEnabled(ixs(r, {"Skyrim.esm"}), false);
  CHECK(!r.list->isEnabled("Skyrim.esm"));
  r.host.force = true;
  r.refresh();

  // a plugin that comes in later and belongs first is moved there without resetting the model
  {
    Rig q("pluginlist-latecomer");
    q.plugin("ModA", "Z.esp");
    q.refresh(false);
    q.plugin("ModA", "Y.esm", {.master = true});
    QSignalSpy changed(q.list.get(), &QAbstractItemModel::dataChanged);
    q.refresh(false);
    CHECK(q.list->priority("Y.esm") == 0 && q.list->priority("Z.esp") == 1);
    CHECK(changed.count() >= 1);
  }

  // without the game's plugin feature: no lists are read or written
  r.host.plugins.reset();
  const int reads = r.plugins->read;
  r.refresh();
  CHECK(r.plugins->read == reads);
  r.list->saveTo(r.locked);
  CHECK(r.plugins->written == 0);
  CHECK(QFileInfo::exists(r.locked));
  CHECK(has(tip(r, "A.esp"), "Origin"));
  r.list->notifyStatesChanged();
  CHECK(refreshed == 7);
  CHECK(g_modelFailures == 0);
}

void testRefreshRows()
{
  Rig r("pluginlist-rows");
  standard(r);
  r.refresh();
  r.list->setEnabledAll(true);
  QSignalSpy resets(r.list.get(), &QAbstractItemModel::modelReset);
  QSignalSpy layouts(r.list.get(), &QAbstractItemModel::layoutChanged);
  QSignalSpy changed(r.list.get(), &QAbstractItemModel::dataChanged);
  // the view's rows follow their plugin when a mod's plugins leave
  QList<QPersistentModelIndex> held;
  QStringList heldNames;
  for (int row = 0; row < r.list->rowCount(); ++row) {
    held.append(QPersistentModelIndex(r.list->index(row, 0)));
    heldNames.append(r.list->pluginNames()[row]);
  }
  r.host.mods[1].enabled = false;  // ModA: A.esp and B.esp
  r.refresh(false);
  CHECK(r.list->rowCount() == 4);
  CHECK(layouts.count() >= 1 && resets.count() == 0);
  for (int i = 0; i < held.size(); ++i) {
    if (heldNames[i] == "A.esp" || heldNames[i] == "B.esp") {
      CHECK(!held[i].isValid());
    } else {
      CHECK(held[i].isValid() && held[i].data().toString() == heldNames[i]);
    }
  }
  CHECK(changed.count() >= 1);
  // enabled states stay, the new ones come in at their place
  r.host.mods[1].enabled = true;
  r.refresh(false);
  CHECK(r.list->rowCount() == 6);
  CHECK(r.list->isEnabled("Skyrim.esm"));
  CHECK(!r.list->isEnabled("A.esp"));
  CHECK(r.list->priority("A.esp") >= 2 && r.list->priority("B.esp") > r.list->priority("A.esp"));
  // a forced one resets the model
  r.refresh(true);
  CHECK(resets.count() == 1);
  // nothing changed: the rows stay
  r.refresh(false);
  CHECK(r.list->rowCount() == 6);
  // everything gone: nothing to tell the view
  for (HostMod& m : r.host.mods) {
    m.enabled = false;
  }
  r.refresh(false);
  CHECK(r.list->rowCount() == 0);
  r.list->notifyStatesChanged();
  CHECK(g_modelFailures == 0);
}
void testHighlight()
{
  Rig r("pluginlist-highlight");
  standard(r);
  r.plugin("ModC", "Empty.txt");  // a mod without plugins
  r.plugin("ModD", "A.esp");      // a second A.esp, the winner
  r.refresh();
  const auto rowsOf = [&](std::initializer_list<unsigned int> mods) {
    r.list->highlightPlugins(std::vector<unsigned int>(mods), r.tree.get());
    QStringList selected;
    for (const QString& n : r.list->pluginNames()) {
      if (cell(r, n, 0, Qt::BackgroundRole).isValid()) {
        selected.append(n);
      }
    }
    selected.sort();
    return selected;
  };
  // mods: 0 Base, 1 ModA, 2 ModB, 3 ModC, 4 ModD
  QSignalSpy changed(r.list.get(), &QAbstractItemModel::dataChanged);
  CHECK(rowsOf({}).isEmpty());
  CHECK(rowsOf({2}) == QStringList({"C.esp", "D.esp"}));
  CHECK(changed.count() >= 1);
  CHECK(cell(r, "C.esp", 0, Qt::BackgroundRole).value<QColor>() == QColor(7, 8, 9));
  const int calls = changed.count();
  CHECK(rowsOf({2}) == QStringList({"C.esp", "D.esp"}));  // the same: nobody is told
  CHECK(changed.count() == calls);
  // A.esp is in two mods: the one that doesn't win still lights it
  CHECK(rowsOf({1}) == QStringList({"A.esp", "B.esp"}));
  CHECK(rowsOf({4}) == QStringList({"A.esp"}));
  CHECK(rowsOf({0, 2}) == QStringList({"C.esp", "D.esp", "Skyrim.esm", "Update.esm"}));
  CHECK(rowsOf({3}).isEmpty());  // no plugins
  CHECK(rowsOf({3}).isEmpty());  // the mod's file list was kept
  // the ranges of rows that changed are one signal each
  CHECK(rowsOf({0, 1, 2, 4}).size() == 6);

  // a mod that is off, one with nobody behind it, one the scan hasn't got
  r.host.mods[2].enabled = false;
  CHECK(rowsOf({2}).isEmpty());
  r.host.mods[2].enabled = true;
  r.host.mods[2].missing = true;
  CHECK(rowsOf({2}).isEmpty());
  r.host.mods[2].missing = false;
  r.host.mods.push_back({"Later", "Later", r.modDir("Later"), true, false});
  QDir().mkpath(r.modDir("Later"));
  CHECK(rowsOf({5}).isEmpty());
  // a plugin the mod has that the structure gives to another mod without it as an alternative
  r.addMod("ModE");
  r.tree->addFromOrigin(L"ModE", W(r.modDir("ModE")), 9, r.stats);
  write(r.modDir("ModE") + "/B.esp", pluginBytes({}));
  CHECK(rowsOf({6}).isEmpty());
  // without the structure
  kit::logLines().clear();
  r.list->highlightPlugins({1}, nullptr);
  CHECK(logged("skipping plugin highlighting because the directory structure is unavailable (1 selected rows)"));
  CHECK(r.list->pluginNames().size() == 6);
  r.list->highlightPlugins({}, nullptr);
  CHECK(g_modelFailures == 0);
}

void testHeaderCache()
{
  Rig r("pluginlist-cache");
  r.plugin("ModA", "A.esp", {.author = "one"});
  r.plugin("ModA", "B.esp", {.author = "one"});
  r.plugin("ModA", "C.esp", {.author = "one"});
  const QString a = r.modDir("ModA") + "/A.esp";
  const auto author = [&](const QString& n) { return has(tip(r, n), "Author</b>: " + QString("one")) ? QString("one") : (has(tip(r, n), "Author</b>: two") ? QString("two") : QString("six")); };
  const QDateTime keep = QDateTime(QDate(2020, 1, 2), QTime(3, 4, 5), QTimeZone::UTC);
  stamp(a, keep);
  r.refresh();
  CHECK(author("A.esp") == "one");

  // the file's write time and size are what tells a changed file: the same ones are kept
  write(a, pluginBytes({.author = "two"}));
  stamp(a, keep);
  r.refresh();
  CHECK(author("A.esp") == "one");
  // another time
  stamp(a, keep.addSecs(10));
  r.refresh();
  CHECK(author("A.esp") == "two");

  // in the games whose order is the dates, the NTFS change time counts too
  r.game.mechanism = IPluginGame::LoadOrderMechanism::FileTime;
  r.refresh();
  CHECK(author("A.esp") == "two");
  const QDateTime keep2 = keep.addSecs(10);
  Sleep(30);
  write(a, pluginBytes({.author = "six"}));
  stamp(a, keep2);
  r.refresh();
  CHECK(author("A.esp") == "six");
  r.refresh();  // unchanged
  CHECK(author("A.esp") == "six");
  // a file that is gone when its header is wanted
  r.rebuild();
  QFile::remove(r.modDir("ModA") + "/B.esp");
  kit::logLines().clear();
  r.list->refresh("Default", *r.tree, r.locked, true);
  CHECK(logged("failed to parse plugin file"));
  CHECK(r.list->rowCount() == 3);
  CHECK(!r.list->hasMasterExtension("B.esp") && r.list->masters("B.esp").isEmpty());
  write(r.modDir("ModA") + "/B.esp", pluginBytes({.author = "one"}));

  // sizes the scan knows (files in archives) are compared without opening the file
  r.game.mechanism = IPluginGame::LoadOrderMechanism::PluginsTxt;
  const auto sized = [&](uint64_t size) {
    return [size](DirectoryEntry& t) {
      for (const wchar_t* n : {L"a.esp", L"b.esp", L"c.esp"}) {
        if (auto f = t.findFile(n)) {
          f->setFileSize(size, 0);
        }
      }
    };
  };
  r.refresh(true, sized(500));
  r.refresh(true, sized(500));
  r.refresh(true, sized(501));
  CHECK(r.list->rowCount() == 3);

  // the medium plugins of the game change what its flags mean
  r.plugin("ModA", "M.esp", {.medium = true});
  r.plugins->medium = true;
  r.refresh();
  CHECK(r.list->isMediumFlagged("M.esp"));
  r.plugins->medium = false;
  r.refresh();
  CHECK(!r.list->isMediumFlagged("M.esp"));
  CHECK(g_modelFailures == 0);
}

void testSpellings()
{
  Rig r("pluginlist-spelling");
  r.plugin("ModA", "Name.esl", {.light = true});
  r.plugin("ModB", "name.esl", {.light = true});
  r.refresh();
  CHECK(r.list->pluginNames() == QStringList({"name.esl"}));  // the winning mod's own file decides
  // the winner's file went between the scan and the refresh: the name stays
  r.rebuild();
  QFile::remove(r.modDir("ModB") + "/name.esl");
  r.list->refresh("Default", *r.tree, r.locked, true);
  CHECK(r.list->pluginNames().size() == 1);
  CHECK(r.list->pluginNames()[0].compare("name.esl", Qt::CaseInsensitive) == 0);
  CHECK(g_modelFailures == 0);
}

void testBadFiles()
{
  Rig r("pluginlist-bad");
  write(r.modDir("ModA") + "/Junk.esp", "this is not a plugin");
  write(r.modDir("ModA") + "/Short.esp", QByteArray("TES4\x10\0\0\0", 8));
  write(r.modDir("ModA") + "/Empty.esp", "");
  r.plugin("ModA", "Good.esp", {.author = "me"});
  r.addMod("ModA");
  r.refresh();
  CHECK(r.list->rowCount() == 4);
  CHECK(logged("failed to parse plugin file"));
  CHECK(!r.list->hasMasterExtension("Junk.esp") && !r.list->isMasterFlagged("Junk.esp"));
  CHECK(r.list->isEnabled("Good.esp") == false);
  CHECK(has(tip(r, "Good.esp"), "me"));
  CHECK(r.list->masters("Short.esp").isEmpty());
  CHECK(g_modelFailures == 0);
}

void testLongPath()
{
  Rig r("pluginlist-long");
  r.game.mechanism = IPluginGame::LoadOrderMechanism::FileTime;
  const QString name = "mod-" + QString(240, 'x');
  r.plugin(name, "L.esp", {.author = "long"});
  r.refresh();
  CHECK(r.list->pluginNames() == QStringList({"L.esp"}));
  r.refresh();
  CHECK(r.list->rowCount() == 1);
  // a file that can't be opened for its stat
  r.rebuild();
  QFile::remove(r.modDir(name) + "/L.esp");
  r.list->refresh("Default", *r.tree, r.locked, true);
  CHECK(g_modelFailures == 0);
}
void testData()
{
  Rig r("pluginlist-data");
  r.plugins->medium = true;
  r.game.primary    = {"Skyrim.esm"};
  r.game.enabled    = {"Update.esm"};
  r.plugin("Base", "Skyrim.esm", {.master = true});
  r.plugin("Base", "Update.esm", {.master = true});
  r.plugin("ModA", "A.esp", {.author = QString(2000, 'x'), .description = QString(1500, 'y')});
  r.plugin("ModA", "L.esl", {.light = true});
  r.plugin("ModA", "Lf.esp", {.lightAlt = true});
  r.plugin("ModA", "M.esp", {.medium = true});
  r.plugin("ModA", "S.esm", {.master = true});
  for (int i = 0; i < 6; ++i) {
    write(r.modDir("ModA") + QString("/A - Archive %1.bsa").arg(i), "x");
  }
  r.refresh();
  using L = PluginList;

  // display and edit: the name, the priority, the index; the flags are drawn from the icons
  CHECK(cell(r, "A.esp", L::COL_NAME).toString() == "A.esp");
  CHECK(cell(r, "A.esp", L::COL_NAME, Qt::EditRole).toString() == "A.esp");
  CHECK(cell(r, "A.esp", L::COL_PRIORITY).toString() == QString::number(r.list->priority("A.esp")));
  CHECK(cell(r, "A.esp", L::COL_MODINDEX).toString().isEmpty());
  CHECK(!cell(r, "A.esp", L::COL_FLAGS).isValid() || cell(r, "A.esp", L::COL_FLAGS).toString().isEmpty());
  CHECK(cell(r, "Skyrim.esm", L::COL_MODINDEX).toString() == "00");

  // check boxes: the game's own plugins are on, a plugin the game can't load is off
  CHECK(cell(r, "Skyrim.esm", L::COL_NAME, Qt::CheckStateRole).toInt() == Qt::Checked);
  CHECK(cell(r, "Update.esm", L::COL_NAME, Qt::CheckStateRole).toInt() == Qt::Checked);
  CHECK(cell(r, "A.esp", L::COL_NAME, Qt::CheckStateRole).toInt() == Qt::Unchecked);
  r.list->setEnabled(ixs(r, {"A.esp"}), true);
  CHECK(cell(r, "A.esp", L::COL_NAME, Qt::CheckStateRole).toInt() == Qt::Checked);
  CHECK(!cell(r, "A.esp", L::COL_PRIORITY, Qt::CheckStateRole).isValid());

  // colors
  CHECK(cell(r, "Skyrim.esm", L::COL_NAME, Qt::ForegroundRole).value<QBrush>().color() == QColor(1, 2, 3));
  CHECK(!cell(r, "Skyrim.esm", L::COL_PRIORITY, Qt::ForegroundRole).isValid());
  CHECK(!cell(r, "A.esp", L::COL_NAME, Qt::ForegroundRole).isValid());
  CHECK(!cell(r, "A.esp", L::COL_NAME, Qt::BackgroundRole).isValid());

  // fonts: masters bold, light ones italic, medium ones underlined
  const auto font = [&](const QString& n, int column = L::COL_NAME) {
    return cell(r, n, column, Qt::FontRole).value<QFont>();
  };
  CHECK(font("S.esm").weight() == QFont::Bold);
  CHECK(font("S.esm", L::COL_PRIORITY).weight() != QFont::Bold);
  CHECK(font("L.esl").italic() && font("L.esl").weight() == QFont::Bold);
  CHECK(font("Lf.esp").italic() && font("Lf.esp").weight() != QFont::Bold);
  CHECK(font("M.esp").underline() && !font("M.esp").italic());
  CHECK(!font("A.esp").italic() && !font("A.esp").underline());

  // alignment
  CHECK(cell(r, "A.esp", L::COL_NAME, Qt::TextAlignmentRole).toInt() == int(Qt::AlignLeft | Qt::AlignVCenter));
  CHECK(cell(r, "A.esp", L::COL_FLAGS, Qt::TextAlignmentRole).toInt() == int(Qt::AlignHCenter | Qt::AlignVCenter));

  // the tool tip cuts the long texts and writes 5 archives, not 6
  const QString t = tip(r, "A.esp");
  CHECK(has(t, QString(1024, 'x') + "..."));
  CHECK(!has(t, QString(1025, 'x')));
  CHECK(has(t, QString(1024, 'y') + "..."));
  CHECK(has(t, "Loads Archives</b>: There are Archives"));
  write(r.modDir("ModA") + "/A - Archive 5.bsa", "x");

  // other roles
  CHECK(!cell(r, "A.esp", 0, Qt::DecorationRole).isValid());
  CHECK(!cell(r, "A.esp", L::COL_FLAGS, Qt::CheckStateRole).isValid());

  // the header
  CHECK(r.list->headerData(L::COL_NAME, Qt::Horizontal, Qt::DisplayRole).toString() == "Name");
  CHECK(r.list->headerData(L::COL_FLAGS, Qt::Horizontal, Qt::ToolTipRole).toString().startsWith("Emblems"));
  CHECK(!r.list->headerData(L::COL_NAME, Qt::Horizontal, Qt::FontRole).isValid());
  CHECK(r.list->headerData(0, Qt::Vertical, Qt::DisplayRole).toInt() == 1);
  // the tree
  CHECK(!r.list->parent(ix(r, "A.esp")).isValid());
  CHECK(r.list->rowCount(ix(r, "A.esp")) == 0);
  CHECK(!r.list->index(-1, 0).isValid() && !r.list->index(0, 4).isValid() && !r.list->index(99, 0).isValid());
  CHECK(r.list->indicesForNames({"A.esp", "nobody.esp", "L.esl"}).size() == 2);
  CHECK(r.list->indicesForNames({"a.ESP"}).size() == 1);
  CHECK(g_modelFailures == 0);
}

// a game that doesn't let MO2 pick the plugins, and one without light plugins
void testForcedOff()
{
  Rig r("pluginlist-forcedoff");
  r.game.mechanism = IPluginGame::LoadOrderMechanism::None;
  r.game.primary   = {"Core.esm"};
  r.game.enabled   = {"Fixed.esp"};
  r.plugin("Base", "Core.esm", {.master = true});
  r.plugin("Base", "Fixed.esp");
  r.plugin("Base", "Other.esp");
  r.plugin("Base", "Light.esl", {.light = true});
  r.refresh();
  using L = PluginList;
  CHECK(r.list->isEnabled("Core.esm"));
  CHECK(!r.list->isEnabled("Other.esp"));
  CHECK(cell(r, "Other.esp", 0, Qt::CheckStateRole).toInt() == Qt::Unchecked);
  CHECK(has(tip(r, "Other.esp"), "doesn't let MO2 choose which plugins load"));
  CHECK(cell(r, "Other.esp", L::COL_NAME, Qt::ForegroundRole).value<QBrush>().color() == QColor(4, 5, 6));
  CHECK(!(r.list->flags(ix(r, "Other.esp")) & Qt::ItemIsUserCheckable));
  CHECK(!(r.list->flags(ix(r, "Other.esp")) & Qt::ItemIsDragEnabled));
  // the plugin the game forces on can't be turned off, nor the others on
  r.list->enableESP("Other.esp");
  CHECK(!r.list->isEnabled("Other.esp"));
  r.list->enableESP("Fixed.esp");
  CHECK(r.list->isEnabled("Fixed.esp"));
  r.list->setState("Other.esp", IPluginList::STATE_ACTIVE);
  CHECK(!r.list->isEnabled("Other.esp"));
  r.list->setState("Fixed.esp", IPluginList::STATE_INACTIVE);
  CHECK(r.list->isEnabled("Fixed.esp"));
  r.list->setState("Light.esl", IPluginList::STATE_ACTIVE);
  CHECK(!r.list->isEnabled("Light.esl"));
  CHECK(cell(r, "Fixed.esp", 0, Qt::CheckStateRole).toInt() == Qt::Checked);
  r.list->setData(ix(r, "Fixed.esp"), Qt::Unchecked, Qt::CheckStateRole);
  CHECK(r.list->isEnabled("Fixed.esp"));
  CHECK(r.list->setData(ix(r, "Other.esp"), Qt::Checked, Qt::CheckStateRole));
  CHECK(!r.list->isEnabled("Other.esp"));
  r.list->setData(ix(r, "Light.esl"), Qt::Checked, Qt::CheckStateRole);
  CHECK(!r.list->isEnabled("Light.esl"));

  // a game with ESLs and plugin lists, but a list of them at all
  Rig q("pluginlist-nolight");
  q.plugins->light = false;
  q.plugin("Base", "Light.esl", {.light = true});
  q.plugin("Base", "Flagged.esp", {.light = true});
  q.refresh();
  CHECK(has(tip(q, "Light.esl"), "Light plugins (ESL) are not supported by this game."));
  CHECK(!q.list->isEnabled("Light.esl"));
  CHECK(!q.list->isLightFlagged("Flagged.esp"));
  q.list->enableESP("Light.esl");
  CHECK(!q.list->isEnabled("Light.esl"));
  // and the same without the game's feature
  q.host.plugins.reset();
  q.refresh();
  CHECK(has(tip(q, "Light.esl"), "Light plugins (ESL) are not supported"));
  CHECK(g_modelFailures == 0);
}

void testLoot()
{
  Rig r("pluginlist-loot");
  standard(r);
  r.refresh();
  kit::logLines().clear();
  r.list->addLootReport("nobody.esp", {});
  CHECK(logged("failed to associate loot report for \"nobody.esp\""));
  Loot::Plugin p;
  p.incompatibilities = {{"X.esp", ""}, {"Y.esp", "Why <not>"}};
  p.missingMasters    = {"M.esm"};
  p.messages          = {{log::Warning, "warn"}, {log::Error, "err"}, {log::Info, "info"}, {log::Debug, "dbg"}};
  Loot::Dirty dirty;
  dirty.cleaningUtility = "TES5Edit";
  dirty.itm             = 3;
  dirty.info            = "more";
  Loot::Dirty clean;
  clean.cleaningUtility = "TES5Edit";
  Loot::Dirty cleanNameless;
  p.dirty = {dirty};
  p.clean = {clean, cleanNameless};
  r.list->addLootReport("A.esp", p);
  const QString t = tip(r, "A.esp");
  CHECK(has(t, "<li>Incompatible with X.esp</li>"));
  CHECK(has(t, "<li>Incompatible with Why &lt;not&gt;</li>"));
  CHECK(has(t, "<li>Depends on missing M.esm</li>"));
  CHECK(has(t, "<li>Warning: warn</li>") && has(t, "<li>Error: err</li>") && has(t, "<li>info</li>") && has(t, "<li>dbg</li>"));
  CHECK(has(t, "TES5Edit found 3 ITM record(s)") && has(t, " more</li>"));
  CHECK(has(t, "Verified clean by TES5Edit") && has(t, "Verified clean by ?"));
  CHECK(dirty.toMarkdown(false) == dirty.toString(false) && clean.toMarkdown(true) == "Verified clean by TES5Edit");
  CHECK(icons(r, "A.esp").contains(":/MO/gui/mainwindow/status/warning.svg"));
  CHECK(icons(r, "A.esp").contains(":/MO/gui/mainwindow/status/info.svg"));
  CHECK(icons(r, "A.esp").contains(":/MO/gui/mainwindow/status/cleanup.svg"));
  // The tooltip is rich text but the values in it are literal LOOT data.
  Loot::Plugin annotated;
  annotated.incompatibilities = {{"Forest & Lake.esp", ""}};
  annotated.missingMasters    = {"Core & Extras.esm"};
  annotated.messages          = {{log::Info, "Part <2> & notes"}};
  dirty.info                  = "Edition <AE>";
  clean.cleaningUtility       = "Edit & Check";
  annotated.dirty             = {dirty};
  annotated.clean             = {clean};
  r.list->addLootReport("A.esp", annotated);
  const QString annotatedTip = tip(r, "A.esp");
  CHECK(has(annotatedTip, "<li>Incompatible with Forest &amp; Lake.esp</li>"));
  CHECK(has(annotatedTip, "<li>Depends on missing Core &amp; Extras.esm</li>"));
  CHECK(has(annotatedTip, "<li>Part &lt;2&gt; &amp; notes</li>"));
  CHECK(has(annotatedTip, "Edition &lt;AE&gt;</li>"));
  CHECK(has(annotatedTip, "Verified clean by Edit &amp; Check"));
  // an empty report adds nothing to the tool tip
  Loot::Plugin none;
  r.list->addLootReport("B.esp", none);
  CHECK(!has(tip(r, "B.esp"), "<hr>"));
  CHECK(icons(r, "B.esp").isEmpty());
  // one thing at a time
  Loot::Plugin onlyMasters;
  onlyMasters.missingMasters = {"M.esm"};
  r.list->addLootReport("C.esp", onlyMasters);
  CHECK(icons(r, "C.esp") == QVariantList({":/MO/gui/mainwindow/status/warning.svg"}));
  Loot::Plugin onlyMessage;
  onlyMessage.messages = {{log::Info, "hello"}};
  r.list->addLootReport("D.esp", onlyMessage);
  CHECK(icons(r, "D.esp") == QVariantList({":/MO/gui/mainwindow/status/info.svg"}));
  r.list->clearAdditionalInformation();
  CHECK(!has(tip(r, "A.esp"), "Incompatible"));
  CHECK(icons(r, "A.esp").isEmpty());
  CHECK(g_modelFailures == 0);
}

// other threads ask by name while the list rebuilds
void testOffThread()
{
  Rig r("pluginlist-threads");
  standard(r);
  r.refresh();
  bool ok = false;
  std::thread([&] {
    ok = r.list->state("A.esp") == IPluginList::STATE_INACTIVE && r.list->priority("A.esp") == 2 &&
         r.list->loadOrder("Skyrim.esm") == 0 && r.list->masters("B.esp") == QStringList({"A.esp"}) &&
         r.list->origin("A.esp") == "ModA" && r.list->pluginNames().size() == 6 &&
         r.list->hasMasterExtension("Skyrim.esm") && !r.list->hasLightExtension("A.esp") &&
         r.list->isMasterFlagged("Skyrim.esm") && !r.list->isMediumFlagged("A.esp") &&
         !r.list->isLightFlagged("A.esp") && !r.list->hasNoRecords("A.esp");
  }).join();
  CHECK(ok);
  CHECK(g_modelFailures == 0);
}

// a list longer than what the game takes
void testLimits()
{
  Rig r("pluginlist-limits");
  r.tester.reset();
  r.plugins->medium = true;
  r.game.mechanism  = IPluginGame::LoadOrderMechanism::PluginsTxt;
  for (int i = 0; i < 258; ++i) {
    r.plugin("Many", QString("R%1.esp").arg(i, 3, 10, QChar('0')));
  }
  for (int i = 0; i < 258; ++i) {
    r.plugin("Many", QString("M%1.esm").arg(i, 3, 10, QChar('0')), {.master = true, .medium = true});
  }
  for (int i = 0; i < 4098; ++i) {
    r.plugin("Many", QString("L%1.esl").arg(i, 4, 10, QChar('0')), {.light = true});
  }
  r.refresh();
  r.list->setEnabledAll(true);
  CHECK(r.list->rowCount() == 258 + 258 + 4098);
  CHECK(cell(r, "M000.esm", PluginList::COL_MODINDEX).toString() == "FD:00");
  CHECK(cell(r, "L0000.esl", PluginList::COL_MODINDEX).toString() == "FE:000");
  CHECK(cell(r, "L4097.esl", PluginList::COL_MODINDEX).toString() == "FF:001");
  CHECK(has(tip(r, "M257.esm"), "past the game's limit of 256 medium plugins"));
  CHECK(has(tip(r, "L4096.esl"), "past the game's limit of 4096 light plugins"));
  CHECK(!has(tip(r, "L4095.esl"), "past the game's limit"));
  CHECK(icons(r, "M257.esm").contains(":/MO/gui/mainwindow/status/warning.svg"));
  // regular plugins past what the game takes (FD is the first medium index)
  QString lastRegular;
  for (const QString& n : r.names()) {
    if (n.startsWith('R') && has(tip(r, n), "limit of regular plugins")) {
      lastRegular = n;
    }
  }
  CHECK(!lastRegular.isEmpty());
  // without the game's feature the list's own text
  r.host.plugins.reset();
  r.list->generatePluginIndexes();
  CHECK(has(tip(r, "L4096.esl"), "limit of regular plugins") || has(tip(r, "L4096.esl"), "past the game's limit"));
}

// the author and the description as their authors wrote them: UTF-8, or else the
// Windows code page of Western Europe (read as Latin-1 before, which garbled UTF-8 and
// the quotes and dashes of 0x80-0x9F)
void testHeaderTexts()
{
  Rig r("pluginlist-headertexts");
  r.plugin("ModA", "U.esp",
           {.authorBytes = QString::fromWCharArray(L"J\x00F6rg \x00D1and\x00FA \x4E2D\x6587").toUtf8(),
            .descriptionBytes = QString::fromWCharArray(L"\x0420\x0443\x0441").toUtf8()});
  r.plugin("ModA", "W.esp",
           {.authorBytes = QByteArray("Ren\xE9", 4),
            .descriptionBytes = QByteArray("\x93quoted\x94 \x96 \x80", 13)});
  r.plugin("ModA", "A.esp", {.author = "plain", .description = "text"});
  r.refresh();
  CHECK(has(tip(r, "U.esp"), QString::fromWCharArray(L"J\x00F6rg \x00D1and\x00FA \x4E2D\x6587")));
  CHECK(has(tip(r, "U.esp"), QString::fromWCharArray(L"<b>Description</b>: \x0420\x0443\x0441")));
  CHECK(has(tip(r, "W.esp"), QString::fromWCharArray(L"Ren\x00E9")));
  CHECK(has(tip(r, "W.esp"), QString::fromWCharArray(L"\x201Cquoted\x201D \x2013 \x20AC")));
  CHECK(has(tip(r, "A.esp"), "plain") && has(tip(r, "A.esp"), "<b>Description</b>: text"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("pluginlist_test");
  g_oldHandler = qInstallMessageHandler(countFailures);

  testStatics();
  testRefreshFlags();testEnable();testNotifyThrows();testPriorities();testDrop();testBatchOrder();testStatesFile();testLocked();testSaveLoadOrder();testRefreshGuards();testRefreshRows();testHighlight();testHeaderCache();testSpellings();testBadFiles();testLongPath();testData();testForcedOff();testLoot();testOffThread();testLimits();testHeaderTexts();

  CHECK(g_modelFailures == 0);
  return kit::finish("pluginlist_test");
}




















