// MO2 Revamped: tests for the mod list model itself (modlist.cpp, with modrules.cpp, modlistdropinfo.cpp,
// categories.cpp and the Fluent icons under it): mods that are ModInfo objects made here (the registry of
// ModInfo is a stand-in too: the real one reads mod folders and needs OrganizerCore), a fake host
// (modlisthost.h) standing in for the profile, the plugin container, the settings and the windows, and real
// files in temporary folders for the drops. The model runs under QAbstractItemModelTester the whole time.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modlist_test
#include "modlist.h"

#include "categories.h"
#include "fluenticons.h"
#include "modlisthost.h"
#include "modrules.h"
#include "test_fakes.h"
#include "testkit.h"
#include "testlog.h"
#include "downloadlist.h"
#include "qtgroupingproxy.h"
#include "revampedtheme.h"
#include <widgetutility.h>

#include <QTranslator>
#include <QApplication>
#include <QDataStream>
#include <QMimeData>
#include <QSignalSpy>
#include <QtTest/QAbstractItemModelTester>

#include <algorithm>
#include <deque>

using namespace MOBase;
using kit::read;
using kit::write;
#define CHECK(...) kit::check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

void setExceptionHandlers() {}

// ---- the registry of ModInfo: the real one is in modinfo.cpp, which reads mod folders for OrganizerCore

QRecursiveMutex ModInfo::s_Mutex;
std::vector<ModInfo::Ptr> ModInfo::s_Collection;
ModInfo::Ptr ModInfo::s_Overwrite;
std::map<QString, unsigned int, MOBase::FileNameComparator> ModInfo::s_ModsByName;
std::map<std::pair<QString, int>, std::vector<unsigned int>> ModInfo::s_ModsByModID;
int ModInfo::s_NextID = 0;
const std::set<unsigned int> ModInfo::s_EmptySet;
QString ModInfo::s_HiddenExt = ".mohidden";

// what a test decides ModInfo::deleteFolder() does, and what happens while it is at
// it (Windows' own window is open)
bool g_removeResult = true;
std::vector<QString> g_removedNames;
std::function<void()> g_whileDeleting;

ModInfo::ModInfo(OrganizerCore& core)
    : m_Core(core), m_Index(0), m_PrimaryCategory(-1)
{}

QString ModInfo::reservedModNameMessage(const QString& name)
{
  return QString("reserved:%1").arg(name.trimmed());
}

unsigned int ModInfo::getNumMods()
{
  return static_cast<unsigned int>(s_Collection.size());
}

ModInfo::Ptr ModInfo::getByIndex(unsigned int index)
{
  if (index >= s_Collection.size()) {
    throw std::out_of_range("invalid mod index");
  }
  return s_Collection[index];
}

unsigned int ModInfo::getIndex(const QString& name)
{
  const auto iter = s_ModsByName.find(name);
  return iter == s_ModsByName.end() ? UINT_MAX : iter->second;
}

void ModInfo::updateIndices()
{
  s_ModsByName.clear();
  for (unsigned int i = 0; i < s_Collection.size(); ++i) {
    s_Collection[i]->m_Index = i;
    s_ModsByName[s_Collection[i]->name()] = i;
  }
}

bool ModInfo::deleteFolder(unsigned int index)
{
  const QString name = s_Collection.at(index)->name();
  if (g_whileDeleting) {
    g_whileDeleting();
  }
  if (!g_removeResult) {
    return false;
  }
  g_removedNames.push_back(name);
  return true;
}

void ModInfo::forgetMod(unsigned int index)
{
  s_Collection.erase(s_Collection.begin() + index);
  updateIndices();
}

void ModInfo::forgetMods(const QStringList& names)
{
  std::set<QString, MOBase::FileNameComparator> gone(names.begin(), names.end());
  s_Collection.erase(std::remove_if(s_Collection.begin(), s_Collection.end(),
                                    [&gone](const ModInfo::Ptr& mod) {
                                      return mod->isRegular() && gone.contains(mod->name());
                                    }),
                     s_Collection.end());
  updateIndices();
}

void ModInfo::setVersion(const VersionInfo& version)
{
  m_Version = version;
}

void ModInfo::addCategory(const QString&) {}

bool ModInfo::removeCategory(const QString&)
{
  return false;
}

QStringList ModInfo::categories() const
{
  return {};
}

bool ModInfo::hasFlag(ModInfo::EFlag flag) const
{
  switch (flag) {
  case FLAG_BACKUP:
    return isBackup();
  case FLAG_SEPARATOR:
    return isSeparator();
  case FLAG_OVERWRITE:
    return isOverwrite();
  case FLAG_FOREIGN:
    return isForeign();
  default:
    break;
  }
  const std::vector<EFlag> flags = getFlags();
  return std::find(flags.begin(), flags.end(), flag) != flags.end();
}

bool ModInfo::categorySet(int categoryID) const
{
  return m_Categories.find(categoryID) != m_Categories.end();
}

// the version tooltip names the host of an update page outside Nexus; same rule as
// modinfo.cpp (a custom http or https address with a host)
QUrl ModInfo::parseCustomURL() const
{
  if (!hasCustomURL() || url().isEmpty()) {
    return {};
  }
  const QUrl page = QUrl::fromUserInput(url());
  const QString scheme = page.scheme().toLower();
  if (!page.isValid() || (scheme != "http" && scheme != "https") ||
      page.host().isEmpty()) {
    return {};
  }
  return page;
}

bool ModInfo::updatePageOutsideNexus() const
{
  return nexusId() <= 0 && parseCustomURL().isValid();
}

namespace
{
std::wstring W(const QString& s)
{
  return QDir::toNativeSeparators(s).toStdWString();
}

// ---- a mod

class TestMod : public ModInfo
{
public:
  // everything the model asks of a mod is a field
  QString m_name;
  QString m_path;
  QString m_comments;
  QString m_notes;
  QString m_game = "SkyrimSE";
  QString m_installationFile = "mod.zip";
  int m_nexusId = 0;
  VersionInfo m_newest;
  QDateTime m_created;
  QColor m_color;
  QDateTime m_expires;
  int m_fileStatus = 0;
  bool m_regular      = true;
  bool m_separator    = false;
  bool m_overwrite    = false;
  bool m_backup       = false;
  bool m_foreign      = false;
  bool m_valid        = true;
  bool m_validated    = false;
  bool m_converted    = false;
  bool m_update       = false;
  bool m_downgrade    = false;
  bool m_canUpdate    = false;
  bool m_canEnable    = true;
  bool m_empty        = false;
  bool m_endorsed     = false;
  bool m_renameWorks  = true;
  bool m_descriptionThrows = false;
  int m_highlight     = HIGHLIGHT_NONE;
  std::vector<EFlag> m_flags;
  std::vector<EConflictFlag> m_conflictFlags;
  int m_diskModified = 0;
  std::set<int> m_noContents;

  explicit TestMod(const QString& name)
      : ModInfo(core()), m_name(name)
  {}

  // the registry never uses it
  static OrganizerCore& core()
  {
    alignas(16) static char storage[64];
    return reinterpret_cast<OrganizerCore&>(storage);
  }

  static std::vector<ModInfo::Ptr>& collection() { return s_Collection; }
  static void reindex() { updateIndices(); }
  static void forgetOverwrite() { s_Overwrite.clear(); }
  static QSharedPointer<TestMod> add(const QString& name)
  {
    QSharedPointer<TestMod> mod(new TestMod(name));
    mod->m_Index = static_cast<int>(s_Collection.size());
    s_Collection.push_back(mod);
    updateIndices();
    return mod;
  }

  QString name() const override { return m_name; }
  QString absolutePath() const override { return m_path; }
  QString comments() const override { return m_comments; }
  QString notes() const override { return m_notes; }
  QString gameName() const override { return m_game; }
  int nexusId() const override { return m_nexusId; }
  VersionInfo newestVersion() const override { return m_newest; }
  VersionInfo ignoredVersion() const override { return {}; }
  QString installationFile() const override { return m_installationFile; }
  std::set<std::pair<int, int>> installedFiles() const override { return {}; }
  bool converted() const override { return m_converted; }
  bool validated() const override { return m_validated; }
  QColor color() const override { return m_color; }
  EndorsedState endorsedState() const override
  {
    return m_endorsed ? EndorsedState::ENDORSED_TRUE : EndorsedState::ENDORSED_NEVER;
  }
  std::shared_ptr<const IFileTree> fileTree() const override { return nullptr; }
  bool isRegular() const override { return m_regular; }
  bool isOverwrite() const override { return m_overwrite; }
  bool isBackup() const override { return m_backup; }
  bool isSeparator() const override { return m_separator; }
  bool isForeign() const override { return m_foreign; }
  void setInstallationFile(const QString& f) override { m_installationFile = f; }
  void setNewestVersion(const VersionInfo& v) override { m_newest = v; }
  void setIsEndorsed(bool) override {}
  void setNexusID(int id) override { m_nexusId = id; }
  void addNexusCategory(int) override {}
  void setGameName(const QString& g) override { m_game = g; }
  bool setName(const QString& n) override
  {
    if (!m_renameWorks) {
      return false;
    }
    const QString old = m_name;
    m_name            = n;
    updateIndices();
    return true;
  }
  bool isEmpty() const override { return m_empty; }
  bool updateAvailable() const override { return m_update; }
  bool updateIgnored() const override { return false; }
  bool downgradeAvailable() const override { return m_downgrade; }
  bool updateNXMInfo() override { return false; }
  void setCategory(int id, bool active) override
  {
    if (active) {
      m_Categories.insert(id);
    } else {
      m_Categories.erase(id);
    }
    m_categoryCalls.push_back({id, active});
  }
  QString m_url;
  bool hasCustomURL() const override { return !m_url.isEmpty(); }
  QString url() const override { return m_url; }
  void setComments(const QString& c) override { m_comments = c; }
  void setNotes(const QString& n) override { m_notes = n; }
  void setNeverEndorse() override {}
  void setIsTracked(bool) override {}
  void endorse(bool) override {}
  void track(bool) override {}
  void ignoreUpdate(bool) override {}
  bool canBeUpdated() const override { return m_canUpdate; }
  QDateTime getExpires() const override { return m_expires; }
  bool canBeEnabled() const override { return m_canEnable; }
  std::vector<EFlag> getFlags() const override { return m_flags; }
  std::vector<EConflictFlag> getConflictFlags() const override { return m_conflictFlags; }
  const std::set<int>& getContents() const override { return m_noContents; }
  bool hasContent(int) const override { return false; }
  int getHighlight() const override { return m_highlight; }
  std::vector<QString> getIniTweaks() const override { return {}; }
  QString getDescription() const override
  {
    if (m_descriptionThrows) {
      throw std::runtime_error("broken description");
    }
    return "about " + m_name;
  }
  QDateTime creationTime() const override { return m_created; }
  QStringList archives(bool) override { return {}; }
  void addInstalledFile(int, int) override {}
  bool isValid() const override { return m_valid; }
  void setNexusDescription(const QString&) override {}
  int getNexusFileStatus() const override { return m_fileStatus; }
  void setNexusFileStatus(int s) override { m_fileStatus = s; }
  QString getNexusDescription() const override { return {}; }
  QDateTime getLastNexusUpdate() const override { return {}; }
  void setLastNexusUpdate(QDateTime) override {}
  QDateTime getLastNexusQuery() const override { return {}; }
  void setLastNexusQuery(QDateTime) override {}
  QDateTime getNexusLastModified() const override { return {}; }
  void setNexusLastModified(QDateTime) override {}
  int getNexusCategory() const override { return 0; }
  void setNexusCategory(int) override {}
  void diskContentModified() override { ++m_diskModified; }
  void prefetch() override {}

  QVariant pluginSetting(const QString&, const QString&, const QVariant& d) const override { return d; }
  std::map<QString, QVariant> pluginSettings(const QString&) const override { return {}; }
  bool setPluginSetting(const QString&, const QString&, const QVariant&) override { return false; }
  std::map<QString, QVariant> clearPluginSettings(const QString&) override { return {}; }

  std::vector<std::pair<int, bool>> m_categoryCalls;
  std::set<int>& cats() { return m_Categories; }
};

void clearMods()
{
  TestMod::collection().clear();
  TestMod::forgetOverwrite();
  TestMod::reindex();
  g_removeResult = true;
  g_removedNames.clear();
  g_whileDeleting = nullptr;
}

// ---- the host

class Host : public IModListHost
{
public:
  bool profile = true;
  // the profile's state, by mod name: whether it is on and the order of the priorities
  std::map<QString, bool> enabled;
  std::vector<QString> order;
  std::vector<QString> calls;
  std::vector<QList<unsigned int>> statusChanged;
  QStringList secondary;
  std::map<QString, QString> gameNames;  // short name -> name
  std::vector<std::pair<QString, QString>> contents;
  std::map<QString, QStringList> extenderFiles;  // mod path -> its files
  QStringList extenderFailed;
  QStringList extenderRemoved;
  bool scrollbarColors = true;
  QString root;
  QStringList messages;
  QStringList errors;
  std::deque<bool> askFilesAnswers;                // askRemoveScriptExtenderFiles
  std::deque<std::optional<bool>> askAloneAnswers;  // askRemoveWithScriptExtender
  std::deque<bool> askRemoveAnswers;
  QStringList warned;
  QStringList asked;
  MOShared::ShellRemoveResult removal;
  bool deleteFolders = true;
  QStringList removedFolders;
  std::optional<std::map<int, unsigned int>> otherProfile;

  // the model's mods in the order the profile has them
  void sync()
  {
    std::vector<QString> names;
    for (auto& m : TestMod::collection()) {
      names.push_back(m->name());
    }
    std::vector<QString> kept;
    for (const QString& n : order) {
      if (std::find(names.begin(), names.end(), n) != names.end()) {
        kept.push_back(n);
      }
    }
    for (const QString& n : names) {
      if (std::find(kept.begin(), kept.end(), n) == kept.end()) {
        kept.push_back(n);
      }
      if (!enabled.count(n)) {
        enabled[n] = false;
      }
    }
    order = kept;
  }
  QString nameOf(unsigned int i) const { return TestMod::collection().at(i)->name(); }

  bool hasProfile() const override { return profile; }
  bool modEnabled(unsigned int i) const override { return enabled.at(nameOf(i)); }
  int modPriority(unsigned int i) const override
  {
    const QString n = nameOf(i);
    return static_cast<int>(std::find(order.begin(), order.end(), n) - order.begin());
  }
  bool setModPriority(unsigned int i, int& priority) override
  {
    sync();
    std::map<int, unsigned int> byPriority;
    for (int p = 0; p < static_cast<int>(order.size()); ++p) {
      byPriority[p] = ModInfo::getIndex(order[p]);
    }
    const int old = modPriority(i);
    const auto changes =
        ModRules::planMove(byPriority, old, priority, static_cast<int>(order.size()), i);
    if (changes.empty()) {
      return false;
    }
    std::vector<QString> next(order.size());
    for (const auto& [p, idx] : byPriority) {
      next[p] = order[p];
    }
    for (const auto& c : changes) {
      next[c.priority] = nameOf(c.index);
    }
    order = next;
    return true;
  }
  void setModEnabled(unsigned int i, bool on) override
  {
    enabled[nameOf(i)] = on;
    calls.push_back(QString("enable %1 %2").arg(nameOf(i)).arg(on));
  }
  void setModsEnabled(const QList<unsigned int>& on, const QList<unsigned int>& off) override
  {
    for (unsigned int i : on) {
      enabled[nameOf(i)] = true;
    }
    for (unsigned int i : off) {
      enabled[nameOf(i)] = false;
    }
    calls.push_back(QString("enableMany %1 %2").arg(on.size()).arg(off.size()));
  }
  // what the profile has on disk: refreshModStatus() reads it back
  bool diskWritten = false;
  std::vector<QString> savedOrder;
  std::map<QString, bool> disk;
  void save()
  {
    diskWritten = true;
    savedOrder = order;
    disk        = enabled;
  }
  void cancelModlistWrite() override { calls.push_back("cancelWrite"); }
  void writeModlist() override
  {
    calls.push_back("write");
    save();
  }
  bool writeWorks = true;
  bool writeModlistNow(bool only) override
  {
    calls.push_back(only ? "writeNow(pending)" : "writeNow");
    if (writeWorks) {
      save();
    }
    return writeWorks;
  }
  void refreshModStatus() override
  {
    calls.push_back("refreshStatus");
    sync();
    if (diskWritten) {
      for (auto& [n, on] : enabled) {
        if (disk.count(n)) {
          on = disk[n];
        }
      }
    }
  }
  void modStatusChanged(const QList<unsigned int>& l) override { statusChanged.push_back(l); }
  std::optional<std::map<int, unsigned int>> modsByPriority(IProfile* p) const override
  {
    if (p != nullptr) {
      return otherProfile;
    }
    if (!profile) {
      return std::nullopt;
    }
    std::map<int, unsigned int> result;
    for (int i = 0; i < static_cast<int>(order.size()); ++i) {
      result[i] = ModInfo::getIndex(order[i]);
    }
    return result;
  }

  QStringList secondaryDataFolders() const override { return secondary; }
  std::optional<QString> gameNameOf(const QString& shortName) const override
  {
    for (const auto& [k, v] : gameNames) {
      if (k.compare(shortName, Qt::CaseInsensitive) == 0) {
        return v;
      }
    }
    return std::nullopt;
  }
  std::vector<std::pair<QString, QString>> modContents() const override { return contents; }
  QStringList scriptExtenderFiles(const QString& path) const override
  {
    const auto it = extenderFiles.find(path);
    return it == extenderFiles.end() ? QStringList() : it->second;
  }
  QStringList removeScriptExtenderFiles(const QStringList& files) override
  {
    extenderRemoved += files;
    return extenderFailed;
  }
  bool separatorScrollbarColors() const override { return scrollbarColors; }
  ModListDropInfo::Environment dropEnvironment() const override
  {
    return {[] { return QStringList({"zip", "7z"}); }, [this] { return root + "/mods"; },
            [this] { return root + "/overwrite"; }, [] { return QString("Overwrite"); }};
  }
  QString notesHtml(const QString& notes) const override { return "<n>" + notes.toHtmlEscaped() + "</n>"; }

  void showMessage(const QString& m) override { messages.append(m); }
  void reportError(const QString& m) override { errors.append(m); }
  bool askRemoveScriptExtenderFiles(const QString& n, const QStringList& f) override
  {
    asked.append("files:" + n + ":" + f.join(","));
    if (askFilesAnswers.empty()) {
      return true;
    }
    const bool a = askFilesAnswers.front();
    askFilesAnswers.pop_front();
    return a;
  }
  std::optional<bool> askRemoveWithScriptExtender(const QString& n, const QStringList& f) override
  {
    asked.append("alone:" + n + ":" + f.join(","));
    if (askAloneAnswers.empty()) {
      return true;
    }
    const auto a = askAloneAnswers.front();
    askAloneAnswers.pop_front();
    return a;
  }
  QList<bool> singleRemovals;
  bool askRemove(const QString& n, bool single) override
  {
    singleRemovals.append(single);
    asked.append("remove:" + n);
    if (askRemoveAnswers.empty()) {
      return true;
    }
    const bool a = askRemoveAnswers.front();
    askRemoveAnswers.pop_front();
    return a;
  }
  void warnScriptExtenderFilesKept(const QStringList& failed) override { warned += failed; }
  MOShared::ShellRemoveResult removeFolders(const QStringList& paths) override
  {
    removedFolders += paths;
    if (deleteFolders) {
      for (const QString& p : paths) {
        if (!removal.remaining.contains(p)) {
          QDir(p).removeRecursively();
        }
      }
    }
    return removal;
  }
};

int g_modelFailures = 0;
QtMessageHandler g_oldHandler = nullptr;

// the failures the model tester found since the last time a test asked
int g_seenFailures = 0;
bool modelOk()
{
  const bool ok  = g_modelFailures == g_seenFailures;
  g_seenFailures = g_modelFailures;
  return ok;
}

// a removal that fails: the list has told the views the row went (it can't know before), and resets them
// when it didn't; the tester objects to that announcement
void forgiveModel()
{
  g_seenFailures = g_modelFailures;
}

void countFailures(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
  if (msg.contains("FAIL!") || msg.contains("QAbstractItemModelTester")) {
    ++g_modelFailures;
    std::printf("MODEL %s\n", msg.toUtf8().constData());
  }
  if (g_oldHandler) {
    g_oldHandler(type, ctx, msg);
  }
}

struct Rig
{
  QString root;
  Host host;
  QObject parent;
  std::unique_ptr<ModList> list;
  std::unique_ptr<QAbstractItemModelTester> tester;

  explicit Rig(const QString& name)
  {
    clearMods();
    root      = kit::scratch(name);
    host.root = root;
    QDir().mkpath(root + "/mods");
    QDir().mkpath(root + "/overwrite");
    list = std::make_unique<ModList>(host, &parent);
    // the profile follows a renamed mod (OrganizerCore does that for the real one)
    QObject::connect(list.get(), &ModList::modRenamed, list.get(), [this](const QString& from, const QString& to) {
      host.enabled[to] = host.enabled[from];
      host.enabled.erase(from);
      std::replace(host.order.begin(), host.order.end(), from, to);
    });
  }

  void startTester()
  {
    tester = std::make_unique<QAbstractItemModelTester>(
        list.get(), QAbstractItemModelTester::FailureReportingMode::Warning);
  }

  QSharedPointer<TestMod> mod(const QString& name, bool on = false)
  {
    auto m    = TestMod::add(name);
    m->m_path = root + "/mods/" + name;
    QDir().mkpath(m->m_path);
    host.enabled[name] = on;
    host.order.push_back(name);
    return m;
  }

  QModelIndex ix(const QString& name, int column = 0) const
  {
    return list->index(static_cast<int>(ModInfo::getIndex(name)), column);
  }
  QVariant cell(const QString& name, int column, int role = Qt::DisplayRole) const
  {
    return list->data(ix(name, column), role);
  }
  QStringList priorityOrder() const { return QStringList(host.order.begin(), host.order.end()); }
};

using C = ModList;

QVariant cellOf(const Rig& r, const QString& n, int column, int role = Qt::DisplayRole)
{
  return r.cell(n, column, role);
}

bool has(const QString& text, const QString& part)
{
  return text.contains(part);
}

void testColumns()
{
  Rig r("modlist-columns");
  r.mod("A");
  r.startTester();
  CHECK(C::getColumnName(C::COL_CONFLICTFLAGS) == "Status");
  CHECK(C::getColumnName(C::COL_FLAGS) == "Flags");
  CHECK(C::getColumnName(C::COL_CONTENT) == "Content");
  CHECK(C::getColumnName(C::COL_NAME) == "Name");
  CHECK(C::getColumnName(C::COL_VERSION) == "Version");
  CHECK(C::getColumnName(C::COL_PRIORITY) == "#");
  CHECK(C::getColumnName(C::COL_CATEGORY) == "Category");
  CHECK(C::getColumnName(C::COL_GAME) == "Source Game");
  CHECK(C::getColumnName(C::COL_MODID) == "Nexus ID");
  CHECK(C::getColumnName(C::COL_INSTALLTIME) == "Installation");
  CHECK(C::getColumnName(C::COL_NOTES) == "Notes");
  CHECK(C::getColumnName(77) == "unknown");

  const auto head = [&](int column, int role) {
    return r.list->headerData(column, Qt::Horizontal, role);
  };
  for (int c = 0; c <= C::COL_LASTCOLUMN; ++c) {
    CHECK(head(c, Qt::DisplayRole).toString() == C::getColumnName(c));
    CHECK(!head(c, Qt::ToolTipRole).toString().isEmpty() || c == C::COL_CONTENT);
  }
  CHECK(head(77, Qt::ToolTipRole).toString() == "unknown");
  CHECK(head(C::COL_NAME, Qt::ToolTipRole).toString() == "Mod name");
  CHECK(head(C::COL_FLAGS, Qt::TextAlignmentRole).toInt() == int(Qt::AlignCenter));
  CHECK(head(C::COL_CONTENT, Qt::TextAlignmentRole).toInt() == int(Qt::AlignCenter));
  CHECK(head(C::COL_NAME, Qt::TextAlignmentRole).toInt() == int(Qt::AlignLeft | Qt::AlignVCenter));
  CHECK(head(C::COL_NAME, MOBase::EnabledColumnRole).toBool());
  // the content column is off for a game without contents
  CHECK(!head(C::COL_CONTENT, MOBase::EnabledColumnRole).toBool());
  CHECK(head(C::COL_CONTENT, Qt::ToolTipRole).toString().isEmpty());
  r.host.contents = {{":/MO/gui/content/plugin", "Plugins"}, {":/MO/gui/content/texture", "Textures"}};
  CHECK(head(C::COL_CONTENT, MOBase::EnabledColumnRole).toBool());
  const QString contents = head(C::COL_CONTENT, Qt::ToolTipRole).toString();
  CHECK(has(contents, "Depicts the content of the mod:") && has(contents, "Plugins") && has(contents, "Textures"));
  CHECK(!head(C::COL_NAME, Qt::FontRole).isValid());
  CHECK(r.list->headerData(0, Qt::Vertical, Qt::DisplayRole).toInt() == 1);

  CHECK(r.list->columnCount() == C::COL_LASTCOLUMN + 1);
  CHECK(r.list->rowCount() == 1);
  CHECK(r.list->rowCount(r.ix("A")) == 0);
  CHECK(r.list->hasChildren());
  CHECK(!r.list->hasChildren(r.ix("A")));
  CHECK(!r.list->parent(r.ix("A")).isValid());
  CHECK(!r.list->index(-1, 0).isValid() && !r.list->index(0, 99).isValid() && !r.list->index(5, 0).isValid());
  CHECK(r.list->mimeTypes().contains("text/uri-list"));
  CHECK(r.list->supportedDropActions() == (Qt::MoveAction | Qt::CopyAction));
  clearMods();
  r.list->notifyChange(-1);
  CHECK(!r.list->hasChildren());
  CHECK(modelOk());
}

// answers one message, as a loaded translation does
class OneWord : public QTranslator
{
public:
  OneWord(const char* context, const char* source, const QString& word)
      : m_context(context), m_source(source), m_word(word)
  {
    QCoreApplication::installTranslator(this);
  }
  ~OneWord() override { QCoreApplication::removeTranslator(this); }
  bool isEmpty() const override { return false; }
  QString translate(const char* context, const char* source, const char*,
                    int) const override
  {
    return qstrcmp(context, m_context) == 0 && qstrcmp(source, m_source) == 0
               ? m_word
               : QString();
  }

private:
  const char* m_context;
  const char* m_source;
  QString m_word;
};

void testDataBasics()
{
  Rig r("modlist-data");
  CategoryFactory::instance().loadCategories();
  auto a    = r.mod("A", true);
  a->setVersion(VersionInfo("1.2", VersionInfo::SCHEME_REGULAR));
  a->m_nexusId  = 1234;
  a->m_game     = "SkyrimSE";
  a->m_comments = "my <b>note";
  a->m_created  = QDateTime(QDate(2020, 5, 6), QTime(7, 8, 9));
  a->setPrimaryCategory(2);
  a->cats() = {2, 4};
  auto b = r.mod("B", false);
  b->m_canEnable = false;
  r.host.gameNames["skyrimse"] = "Skyrim Special Edition";
  r.startTester();

  // display and edit
  CHECK(cellOf(r, "A", C::COL_NAME).toString() == "A");
  CHECK(cellOf(r, "A", C::COL_NAME, Qt::EditRole).toString() == "A");
  CHECK(!cellOf(r, "A", C::COL_FLAGS).isValid());
  CHECK(!cellOf(r, "A", C::COL_CONTENT).isValid());
  CHECK(!cellOf(r, "A", C::COL_CONFLICTFLAGS).isValid());
  CHECK(cellOf(r, "A", C::COL_VERSION).toString() == "1.2");
  CHECK(cellOf(r, "A", C::COL_PRIORITY).toString() == "0");
  CHECK(cellOf(r, "A", C::COL_MODID).toInt() == 1234);
  CHECK(cellOf(r, "A", C::COL_GAME).toString() == "Skyrim Special Edition");
  CHECK(cellOf(r, "A", C::COL_CATEGORY).toString() == "Armour");
  CHECK(cellOf(r, "A", C::COL_INSTALLTIME).toDateTime() == a->m_created);
  CHECK(cellOf(r, "A", C::COL_NOTES).toString() == "my <b>note");
  // no id, no category, no creation time
  CHECK(!cellOf(r, "B", C::COL_MODID).isValid());
  CHECK(!cellOf(r, "B", C::COL_CATEGORY).isValid());
  CHECK(!cellOf(r, "B", C::COL_INSTALLTIME).isValid());
  // a version that isn't known: "?" where one can ask for it, nothing in the editor
  CHECK(cellOf(r, "B", C::COL_VERSION).toString().isEmpty());
  b->m_canUpdate = true;
  CHECK(cellOf(r, "B", C::COL_VERSION).toString() == "?");
  CHECK(cellOf(r, "B", C::COL_VERSION, Qt::EditRole).toString().isEmpty());
  // a game that no plugin names: the game's own name
  b->m_game = "Starfield";
  CHECK(cellOf(r, "B", C::COL_GAME).toString() == "Starfield");
  // the mods nobody can change keep no priority and no check box
  b->m_backup = true;
  CHECK(!cellOf(r, "B", C::COL_PRIORITY).isValid());
  CHECK(!cellOf(r, "B", 0, Qt::CheckStateRole).isValid());
  CHECK(cellOf(r, "A", 0, Qt::CheckStateRole).toInt() == Qt::Checked);
  r.host.enabled["A"] = false;
  CHECK(cellOf(r, "A", 0, Qt::CheckStateRole).toInt() == Qt::Unchecked);
  CHECK(!cellOf(r, "A", C::COL_VERSION, Qt::CheckStateRole).isValid());
  // a category the list doesn't have is dropped from the mod
  a->setPrimaryCategory(31337);
  CHECK(cellOf(r, "A", C::COL_CATEGORY).toString().isEmpty());
  CHECK(a->m_categoryCalls.size() == 1 && a->m_categoryCalls[0] == std::make_pair(31337, false));
  CHECK(kit::logHas("category 31337 doesn't exist", true));
  // a foreign mod
  b->m_foreign = true;
  b->m_flags   = {ModInfo::FLAG_FOREIGN};
  CHECK(cellOf(r, "B", C::COL_CATEGORY).toString() == "Non-MO2");

  // the other roles
  CHECK(cellOf(r, "A", C::COL_NAME, C::IndexRole).toInt() == 0);
  CHECK(cellOf(r, "B", C::COL_NAME, C::IndexRole).toInt() == 1);
  CHECK(cellOf(r, "A", C::COL_NAME, C::GameNameRole).toString() == "SkyrimSE");
  CHECK(cellOf(r, "A", C::COL_NAME, C::PriorityRole).toInt() == 0);
  CHECK(cellOf(r, "B", C::COL_NAME, C::PriorityRole).toInt() == 1);
  CHECK(cellOf(r, "A", C::COL_MODID, C::AggrRole).toInt() == QtGroupingProxy::AGGR_FIRST);
  CHECK(cellOf(r, "A", C::COL_VERSION, C::AggrRole).toInt() == QtGroupingProxy::AGGR_MAX);
  CHECK(cellOf(r, "A", C::COL_CATEGORY, C::AggrRole).toInt() == QtGroupingProxy::AGGR_FIRST);
  CHECK(cellOf(r, "A", C::COL_PRIORITY, C::AggrRole).toInt() == QtGroupingProxy::AGGR_MIN);
  CHECK(cellOf(r, "A", C::COL_NAME, C::AggrRole).toInt() == QtGroupingProxy::AGGR_NONE);
  // grouping: by category names, or by Nexus id
  a->cats() = {2, 4};
  const QVariantList groups = cellOf(r, "A", C::COL_CATEGORY, C::GroupingRole).toList();
  CHECK(groups.size() == 2 && groups[0].toString() == "Armour");
  a->cats().insert(31337);
  CHECK(cellOf(r, "A", C::COL_CATEGORY, C::GroupingRole).toList() == groups);
  CHECK(a->cats().count(31337) == 1);
  a->cats() = {31337};
  CHECK(!cellOf(r, "A", C::COL_CATEGORY, C::GroupingRole).isValid());
  a->cats().clear();
  CHECK(!cellOf(r, "A", C::COL_CATEGORY, C::GroupingRole).isValid());
  CHECK(cellOf(r, "A", C::COL_NAME, C::GroupingRole).toInt() == 1234);
  // the "None" category is shown in the interface's language
  {
    OneWord spanish("CategoryFactory", "None", "Ninguna");
    a->setPrimaryCategory(0);
    a->cats() = {0};
    CHECK(cellOf(r, "A", C::COL_CATEGORY).toString() == "Ninguna");
    CHECK(cellOf(r, "A", C::COL_CATEGORY, C::GroupingRole).toList() ==
          QVariantList{QString("Ninguna")});
    CHECK(cellOf(r, "A", C::COL_CATEGORY, Qt::ToolTipRole)
              .toString()
              .contains("<i>Ninguna</i>"));
    a->cats().clear();
  }
  CHECK(!cellOf(r, "B", C::COL_NAME, C::GroupingRole).isValid());
  // alignment
  for (int c : {C::COL_NAME, C::COL_VERSION, C::COL_NOTES, C::COL_CATEGORY, C::COL_GAME, C::COL_INSTALLTIME,
                C::COL_PRIORITY, C::COL_MODID}) {
    CHECK(cellOf(r, "A", c, Qt::TextAlignmentRole).toInt() == int(Qt::AlignLeft | Qt::AlignVCenter));
  }
  CHECK(cellOf(r, "A", C::COL_FLAGS, Qt::TextAlignmentRole).toInt() == int(Qt::AlignCenter | Qt::AlignVCenter));
  // other roles and the model without a profile or an index
  CHECK(!cellOf(r, "A", 0, Qt::UserRole + 50).isValid());
  CHECK(!r.list->data(QModelIndex(), Qt::DisplayRole).isValid());
  r.host.profile = false;
  CHECK(!cellOf(r, "A", 0).isValid());
  r.host.profile = true;
  CHECK(modelOk());
}
void testDataLook()
{
  Rig r("modlist-look");
  CategoryFactory::instance().loadCategories();
  auto a = r.mod("A", true);
  auto sep = r.mod("Sep_separator", true);
  sep->m_separator = true;
  sep->m_canEnable = false;
  auto ow = r.mod("Overwrite", true);
  ow->m_overwrite = true;
  ow->m_canEnable = false;
  auto bad = r.mod("Bad", true);
  bad->m_highlight = ModInfo::HIGHLIGHT_INVALID;
  auto imp = r.mod("Important", true);
  imp->m_highlight = ModInfo::HIGHLIGHT_IMPORTANT;
  auto fr = r.mod("Foreign", true);
  fr->m_foreign = true;
  r.startTester();
  const auto font = [&](const QString& n, int column) { return cellOf(r, n, column, Qt::FontRole).value<QFont>(); };

  // fonts
  CHECK(font("Sep_separator", C::COL_NAME).weight() == QFont::DemiBold);
  CHECK(font("Bad", C::COL_NAME).italic());
  CHECK(!font("A", C::COL_NAME).italic() && font("A", C::COL_NAME).weight() != QFont::DemiBold);
  CHECK(font("Foreign", C::COL_CATEGORY).italic());
  CHECK(!font("A", C::COL_CATEGORY).italic());
  CHECK(font("A", C::COL_VERSION).weight() != QFont::Bold);
  a->m_update = true;
  CHECK(font("A", C::COL_VERSION).weight() == QFont::Bold);
  a->m_update    = false;
  a->m_downgrade = true;
  CHECK(font("A", C::COL_VERSION).weight() == QFont::Bold);
  CHECK(!font("A", C::COL_NOTES).italic());

  // icons
  CHECK(!cellOf(r, "Overwrite", C::COL_NAME, Qt::DecorationRole).value<QIcon>().isNull());
  CHECK(!cellOf(r, "A", C::COL_NAME, Qt::DecorationRole).isValid());
  // the old Nexus version shows a warning, but not when a new one is out
  CHECK(!cellOf(r, "A", C::COL_VERSION, Qt::DecorationRole).value<QIcon>().isNull());
  a->m_update = true;
  CHECK(!cellOf(r, "A", C::COL_VERSION, Qt::DecorationRole).isValid());
  a->m_update    = false;
  a->m_downgrade = false;
  CHECK(!cellOf(r, "A", C::COL_VERSION, Qt::DecorationRole).isValid());

  // text colors
  CHECK(cellOf(r, "Important", C::COL_NAME, Qt::ForegroundRole).value<QBrush>().color() == FluentIcons::color(FluentIcons::Tone::Caution));
  CHECK(cellOf(r, "Bad", C::COL_NAME, Qt::ForegroundRole).value<QBrush>().color() == MOBase::RevampedTheme::dimmedText());
  CHECK(!cellOf(r, "A", C::COL_NAME, Qt::ForegroundRole).isValid());
  CHECK(!cellOf(r, "A", C::COL_VERSION, Qt::ForegroundRole).isValid());  // no newest version
  a->m_newest = VersionInfo("2.0", VersionInfo::SCHEME_REGULAR);
  a->setVersion(VersionInfo("1.0", VersionInfo::SCHEME_REGULAR));
  a->m_update = true;
  CHECK(cellOf(r, "A", C::COL_VERSION, Qt::ForegroundRole).value<QBrush>().color() == FluentIcons::color(FluentIcons::Tone::Accent));
  a->m_update    = false;
  a->m_downgrade = true;
  CHECK(cellOf(r, "A", C::COL_VERSION, Qt::ForegroundRole).value<QBrush>().color() == FluentIcons::color(FluentIcons::Tone::Caution));
  a->m_downgrade = false;
  CHECK(cellOf(r, "A", C::COL_VERSION, Qt::ForegroundRole).value<QBrush>().color() == MOBase::RevampedTheme::successText());
  CHECK(!cellOf(r, "A", C::COL_PRIORITY, Qt::ForegroundRole).isValid());

  // a separator's color is a band: a tint over the list, the exact one on the scroll bar
  sep->m_color = QColor(200, 100, 50, 255);
  QColor tint = cellOf(r, "Sep_separator", C::COL_NAME, Qt::BackgroundRole).value<QColor>();
  CHECK(tint.isValid() && tint.alpha() == 255 * 115 / 255);
  CHECK(cellOf(r, "Sep_separator", C::COL_NAME, C::ScrollMarkRole).value<QColor>().alpha() == 255);
  r.host.scrollbarColors = false;
  CHECK(!cellOf(r, "Sep_separator", C::COL_NAME, C::ScrollMarkRole).isValid());
  CHECK(cellOf(r, "Sep_separator", C::COL_NAME, Qt::BackgroundRole).value<QColor>().isValid());
  r.host.scrollbarColors = true;
  // the notes column takes the color of any mod
  a->m_color = QColor(1, 2, 3);
  CHECK(cellOf(r, "A", C::COL_NOTES, Qt::BackgroundRole).value<QColor>() == QColor(1, 2, 3));
  CHECK(!cellOf(r, "A", C::COL_NAME, Qt::BackgroundRole).isValid());
  CHECK(!cellOf(r, "Bad", C::COL_NAME, Qt::BackgroundRole).isValid());
  sep->m_color = QColor();
  CHECK(!cellOf(r, "Sep_separator", C::COL_NAME, Qt::BackgroundRole).isValid());

  // the separator's name without the suffix
  CHECK(cellOf(r, "Sep_separator", C::COL_NAME).toString() == "Sep");
  CHECK(modelOk());
}

void testToolTips()
{
  Rig r("modlist-tips");
  CategoryFactory::instance().loadCategories();
  auto a = r.mod("A", true);
  r.startTester();
  const auto tip = [&](const QString& n, int column) { return cellOf(r, n, column, Qt::ToolTipRole).toString(); };

  // flags
  a->m_flags = {ModInfo::FLAG_BACKUP, ModInfo::FLAG_SEPARATOR, ModInfo::FLAG_INVALID, ModInfo::FLAG_NOTENDORSED,
                ModInfo::FLAG_ALTERNATE_GAME, ModInfo::FLAG_TRACKED, ModInfo::FLAG_HIDDEN_FILES,
                ModInfo::FLAG_PLUGIN_SELECTED};
  const QString flags = tip("A", C::COL_FLAGS);
  CHECK(flags.startsWith("Backup<br>Separator<br>No valid game data<br>Not endorsed yet<br>This mod is for another game"));
  CHECK(has(flags, "Mod is being tracked on the website<br>Contains hidden files<br>"));
  a->m_flags = {ModInfo::FLAG_NOTES};
  a->m_comments = "a <i>comment";
  a->m_notes    = "<b>notes</b>";
  const QString noted = tip("A", C::COL_FLAGS);
  CHECK(has(noted, "<i>a &lt;i&gt;comment</i>") && has(noted, "<i><n>&lt;b&gt;notes&lt;/b&gt;</n></i>"));
  a->m_comments.clear();
  a->m_notes.clear();
  CHECK(tip("A", C::COL_FLAGS).isEmpty());
  CHECK(tip("A", C::COL_NOTES).isEmpty());
  a->m_notes = "x";
  CHECK(has(tip("A", C::COL_NOTES), "<n>x</n>"));
  a->m_flags.clear();
  CHECK(tip("A", C::COL_FLAGS).isEmpty());

  // the status column: what Nexus says, then the conflicts
  a->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITE, ModInfo::FLAG_CONFLICT_OVERWRITTEN, ModInfo::FLAG_CONFLICT_MIXED,
                        ModInfo::FLAG_CONFLICT_REDUNDANT, ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE,
                        ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN, ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE,
                        ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN, ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED,
                        ModInfo::FLAG_OVERWRITE_CONFLICT};
  const QString conflicts = tip("A", C::COL_CONFLICTFLAGS);
  CHECK(conflicts.startsWith("Its files win over other mods<br>Some of its files are overwritten by other mods"));
  CHECK(has(conflicts, "Its archives win some conflicts and lose others<br>"));
  CHECK(conflicts.endsWith("<br>"));
  a->m_conflictFlags.clear();
  CHECK(tip("A", C::COL_CONFLICTFLAGS).isEmpty());
  a->m_newest = VersionInfo("2.0.1", VersionInfo::SCHEME_REGULAR);
  a->setVersion(VersionInfo("1.0", VersionInfo::SCHEME_REGULAR));
  a->m_update = true;
  CHECK(tip("A", C::COL_CONFLICTFLAGS) == "New version on Nexus: 2.0.1");
  a->m_update    = false;
  a->m_downgrade = true;
  CHECK(has(tip("A", C::COL_CONFLICTFLAGS), "The newest version on Nexus, 2.0.1, is older than yours."));
  a->m_downgrade   = false;
  a->m_fileStatus  = NexusInterface::FileStatus::REMOVED;
  a->m_conflictFlags = {ModInfo::FLAG_CONFLICT_MIXED};
  CHECK(has(tip("A", C::COL_CONFLICTFLAGS), "Its author removed this file from Nexus. There may be no update.<br>Some of its files win"));
  CHECK(has(cellOf(r, "A", C::COL_CONFLICTFLAGS, Qt::AccessibleTextRole).toString(), "no update.; Some of its files"));
  CHECK(!cellOf(r, "A", C::COL_NAME, Qt::AccessibleTextRole).isValid());
  a->m_conflictFlags.clear();
  a->m_fileStatus = 0;
  CHECK(!cellOf(r, "A", C::COL_FLAGS, Qt::AccessibleTextRole).isValid());

  // the name: the mod's description
  CHECK(tip("A", C::COL_NAME) == "about A");
  a->m_descriptionThrows = true;
  CHECK(tip("A", C::COL_NAME).isEmpty());
  CHECK(kit::logHas("invalid mod description: broken description"));
  a->m_descriptionThrows = false;

  // the version
  a->setVersion(VersionInfo("1.0", VersionInfo::SCHEME_REGULAR));
  a->m_newest = VersionInfo();
  QString version = tip("A", C::COL_VERSION);
  CHECK(version == "Installed version: 1.0.0");
  a->setVersion(VersionInfo("d2020.1.2", VersionInfo::SCHEME_DATE));
  CHECK(has(tip("A", C::COL_VERSION), "Version not known: this is the date of the file."));
  a->setVersion(VersionInfo("1.0", VersionInfo::SCHEME_REGULAR));
  a->m_newest    = VersionInfo("2.0", VersionInfo::SCHEME_REGULAR);
  a->m_downgrade = true;
  a->m_fileStatus = NexusInterface::FileStatus::OLD_VERSION;
  version = tip("A", C::COL_VERSION);
  CHECK(has(version, "<br>Newest version on Nexus: 2.0"));
  CHECK(has(version, "has been withdrawn"));
  CHECK(has(version, "marked as \"Old\""));
  for (int status : {int(NexusInterface::FileStatus::REMOVED), int(NexusInterface::FileStatus::ARCHIVED),
                     int(NexusInterface::FileStatus::ARCHIVED_HIDDEN)}) {
    a->m_fileStatus = status;
    CHECK(has(tip("A", C::COL_VERSION), "removed or archived this file on Nexus"));
  }
  a->m_fileStatus = 0;
  a->m_downgrade  = false;
  a->m_nexusId    = 5;
  a->m_canUpdate  = true;
  CHECK(!has(tip("A", C::COL_VERSION), "will be available to check"));
  a->m_canUpdate = false;
  a->m_expires   = QDateTime::currentDateTimeUtc().addSecs(95);
  CHECK(has(tip("A", C::COL_VERSION), "This mod will be available to check in 1 minute(s) and"));
  a->m_nexusId = 0;
  CHECK(!has(tip("A", C::COL_VERSION), "will be available to check"));
  // a mod from another site: the notices name that site, not Nexus
  a->m_url    = "https://mod.io/g/baldursgate3/m/a";
  a->m_update = true;
  CHECK(tip("A", C::COL_CONFLICTFLAGS) ==
        "New version on mod.io: 2.0.0. Double-click to open its page.");
  CHECK(has(tip("A", C::COL_VERSION), "<br>Newest version on mod.io: 2.0"));
  a->m_update = false;
  a->m_url.clear();

  // the category
  CHECK(!cellOf(r, "A", C::COL_CATEGORY, Qt::ToolTipRole).isValid());
  a->cats() = {2, 4};
  const QString categories = tip("A", C::COL_CATEGORY);
  CHECK(has(categories, "Categories: <br>") && has(categories, "<i>Armour</i>") && has(categories, " , "));
  a->cats().insert(31337);
  CHECK(tip("A", C::COL_CATEGORY) == categories);
  CHECK(a->cats().count(31337) == 1);
  a->cats() = {31337};
  CHECK(tip("A", C::COL_CATEGORY).isEmpty());
  CHECK(!cellOf(r, "A", C::COL_CATEGORY, Qt::ToolTipRole).isValid());
  a->cats().clear();

  // other columns
  CHECK(!cellOf(r, "A", C::COL_MODID, Qt::ToolTipRole).isValid());
  CHECK(modelOk());
}
// four mods: A B C D, in that priority
void four(Rig& r)
{
  for (const char* n : {"A", "B", "C", "D"}) {
    r.mod(n, false);
  }
}

void testSetData()
{
  Rig r("modlist-setdata");
  four(r);
  r.startTester();
  QSignalSpy changed(r.list.get(), &QAbstractItemModel::dataChanged);
  QSignalSpy before(r.list.get(), &ModList::aboutToChangeData);
  QSignalSpy after(r.list.get(), &ModList::postDataChanged);
  QSignalSpy renamed(r.list.get(), &ModList::modRenamed);
  // A plugin edit invalidates only the affected row. An obsolete name must
  // never turn into a model reset or an update for row zero.
  QSignalSpy resetByCategory(r.list.get(), &QAbstractItemModel::modelReset);
  CategoryFactory::instance().modCategoriesChanged("C");
  CategoryFactory::instance().modCategoriesChanged("Missing");
  QCoreApplication::sendPostedEvents(r.list.get(), QEvent::MetaCall);
  CHECK(changed.count() == 1 && resetByCategory.isEmpty());
  if (changed.count() == 1) {
    CHECK(changed.first().at(0).toModelIndex() == r.ix("C", 0));
    CHECK(changed.first().at(1).toModelIndex() ==
          r.ix("C", r.list->columnCount() - 1));
  }
  changed.clear();
  const auto set = [&](const QString& n, int column, const QVariant& v, int role = Qt::EditRole) {
    return r.list->setData(r.ix(n, column), v, role);
  };

  // the check box
  CHECK(set("A", 0, Qt::Checked, Qt::CheckStateRole));
  CHECK(r.host.enabled["A"]);
  CHECK(r.host.calls.back() == "enable A 1");
  CHECK(changed.count() == 1 && before.count() == 0);
  r.host.calls.clear();
  CHECK(set("A", 0, Qt::Checked, Qt::CheckStateRole));  // already: nothing to tell the profile
  CHECK(r.host.calls.empty());
  CHECK(set("A", 0, Qt::Unchecked, Qt::CheckStateRole));
  CHECK(!r.host.enabled["A"]);
  CHECK(r.list->timeElapsedSinceLastChecked() < 2000);
  // other roles do nothing
  CHECK(!set("A", 0, "x", Qt::DisplayRole));
  CHECK(!r.list->setData(QModelIndex(), 1, Qt::EditRole));
  CHECK(!r.list->setData(r.list->index(0, 0).siblingAtRow(40), 1, Qt::EditRole));

  // an edit lifts the filter around it
  changed.clear();
  CHECK(set("B", C::COL_NOTES, "my notes"));
  CHECK(before.count() == 1 && after.count() == 1 && changed.count() == 1);
  CHECK(ModInfo::getByIndex(1)->notes().isEmpty());
  CHECK(ModInfo::getByIndex(1)->comments() == "my notes");
  CHECK(set("B", C::COL_MODID, "777"));
  CHECK(ModInfo::getByIndex(1)->nexusId() == 777);
  CHECK(!set("B", C::COL_MODID, "x"));
  CHECK(set("B", C::COL_VERSION, "3.4"));
  CHECK(ModInfo::getByIndex(1)->version().displayString() == "3.4");
  CHECK(!set("B", C::COL_VERSION, ""));
  // a cell left as it was keeps the stored version: a date is shown in the
  // system's format, which doesn't parse back as it is
  {
    auto b = ModInfo::getByIndex(1);
    for (const char* stored : {"d2026.11.27.0", "f1.05", "1.2b3", "n1.2.0.0"}) {
      const VersionInfo before(QString::fromLatin1(stored), VersionInfo::SCHEME_DISCOVER);
      b->setVersion(before);
      CHECK(set("B", C::COL_VERSION, cellOf(r, "B", C::COL_VERSION, Qt::EditRole)));
      CHECK(b->version().canonicalString() == before.canonicalString());
      CHECK(b->version().scheme() == before.scheme());
    }
    // another date, typed as dates are shown
    b->setVersion(VersionInfo("d2026.11.27.0", VersionInfo::SCHEME_DISCOVER));
    CHECK(set("B", C::COL_VERSION,
              QLocale::system().toString(QDate(2026, 12, 3), QLocale::ShortFormat)));
    CHECK(b->version().canonicalString() == "d2026.12.3.0");
    // and a version number in its place
    CHECK(set("B", C::COL_VERSION, "3.4"));
    CHECK(b->version().canonicalString() == "3.4.0.0");
  }
  CHECK(!set("B", C::COL_CATEGORY, "x"));
  CHECK(kit::logHas("edit on column \"Category\" not supported"));
  CHECK(set("B", C::COL_PRIORITY, "0"));
  CHECK(r.priorityOrder() == QStringList({"B", "A", "C", "D"}));
  CHECK(!set("B", C::COL_PRIORITY, "x"));

  // renaming
  const auto name = [&](const char* n) { return static_cast<void>(n), r.host.messages.isEmpty() ? QString() : r.host.messages.last(); };
  CHECK(set("C", C::COL_NAME, "Charlie"));
  CHECK(ModInfo::getByIndex(2)->name() == "Charlie");
  CHECK(renamed.count() == 1 && renamed.at(0).at(0).toString() == "C" && renamed.at(0).at(1).toString() == "Charlie");
  CHECK(std::find(r.host.calls.begin(), r.host.calls.end(), "writeNow(pending)") != r.host.calls.end());
  CHECK(set("Charlie", C::COL_NAME, "Charlie"));  // the same name: nothing happens
  CHECK(renamed.count() == 1);
  r.host.messages.clear();
  CHECK(!set("Charlie", C::COL_NAME, "con"));
  CHECK(has(name("x"), "Windows doesn't allow \"con\" as a folder name"));
  CHECK(!set("Charlie", C::COL_NAME, ""));
  CHECK(name("x") == "Invalid name");
  CHECK(!set("Charlie", C::COL_NAME, "Overwrite"));
  CHECK(name("x") == "reserved:Overwrite");
  r.host.secondary = {"skse"};
  CHECK(!set("Charlie", C::COL_NAME, "SKSE"));
  CHECK(name("x") == "reserved:SKSE");
  CHECK(!set("Charlie", C::COL_NAME, "D"));
  CHECK(name("x") == "Name is already in use by another mod");
  CHECK(!set("Charlie", C::COL_NAME, "Old_backup"));
  CHECK(has(name("x"), "_backup"));
  CHECK(!set("Charlie", C::COL_NAME, "Bar_separator"));
  CHECK(has(name("x"), "_separator"));
  CHECK(renamed.count() == 1);

  // changes that can't be saved first: not renamed, so nothing is given to another mod
  r.host.calls.clear();
  r.host.writeWorks = false;
  CHECK(!set("D", C::COL_NAME, "Delta"));
  CHECK(r.host.calls == std::vector<QString>({"writeNow(pending)"}));
  CHECK(ModInfo::getByIndex(3)->name() == "D" && renamed.count() == 1);
  r.host.writeWorks = true;

  // a rename that fails is told, with the profile's changes saved
  static_cast<TestMod*>(ModInfo::getByIndex(3).data())->m_renameWorks = false;
  r.host.calls.clear();
  CHECK(!set("D", C::COL_NAME, "Delta"));
  CHECK(has(name("x"), "\"D\" couldn't be renamed"));
  CHECK(r.host.calls == std::vector<QString>({"writeNow(pending)"}));
  CHECK(renamed.count() == 1);

  // a separator keeps its suffix
  auto sep = r.mod("Sep_separator", false);
  sep->m_separator = true;
  CHECK(set("Sep_separator", C::COL_NAME, "Band"));
  CHECK(ModInfo::getByIndex(ModInfo::getIndex("Band_separator"))->name() == "Band_separator");
  // and a backup keeps its name
  auto bak = r.mod("Old_backup", false);
  bak->m_backup = true;
  CHECK(set("Old_backup", C::COL_NAME, "Older_backup"));

  // without a profile nothing is changed
  r.host.profile = false;
  CHECK(!set("A", 0, Qt::Checked, Qt::CheckStateRole));
  r.host.profile = true;
  CHECK(modelOk());
}

void testFlags()
{
  Rig r("modlist-flags");
  auto a = r.mod("A");
  auto sep = r.mod("Sep_separator");
  sep->m_separator = true;
  auto ow = r.mod("Overwrite");
  ow->m_overwrite = true;
  auto bak = r.mod("B_backup");
  bak->m_backup = true;
  auto fr = r.mod("Foreign");
  fr->m_foreign = true;
  r.startTester();
  const auto flags = [&](const QString& n, int column) { return r.list->flags(r.ix(n, column)); };

  CHECK(flags("A", C::COL_NAME) & Qt::ItemIsDragEnabled);
  CHECK(flags("A", C::COL_NAME) & Qt::ItemIsUserCheckable);
  CHECK(flags("A", C::COL_NAME) & Qt::ItemIsEditable);
  CHECK(flags("A", C::COL_NOTES) & Qt::ItemIsEditable);
  CHECK(flags("A", C::COL_PRIORITY) & Qt::ItemIsEditable);
  CHECK(flags("A", C::COL_VERSION) & Qt::ItemIsEditable);
  CHECK(flags("A", C::COL_MODID) & Qt::ItemIsEditable);
  CHECK(!(flags("A", C::COL_CATEGORY) & Qt::ItemIsEditable));
  CHECK(!(flags("A", C::COL_NAME) & Qt::ItemIsDropEnabled));
  CHECK(!(flags("Foreign", C::COL_NAME) & Qt::ItemIsEditable));
  CHECK(!(flags("Foreign", C::COL_NOTES) & Qt::ItemIsEditable));
  CHECK(flags("Foreign", C::COL_PRIORITY) & Qt::ItemIsEditable);
  CHECK(flags("Sep_separator", C::COL_NAME) & Qt::ItemIsDropEnabled);
  for (const char* n : {"Overwrite", "B_backup"}) {
    CHECK(!(flags(n, C::COL_NAME) & Qt::ItemIsDragEnabled));
    CHECK(!(flags(n, C::COL_NAME) & Qt::ItemIsUserCheckable));
    CHECK(!(flags(n, C::COL_PRIORITY) & Qt::ItemIsEditable));
  }
  // nothing under the rows: the list takes drops, unless the drag is of files for a mod
  CHECK(r.list->flags(QModelIndex()) & Qt::ItemIsDropEnabled);
  QMimeData files;
  files.setUrls({QUrl::fromLocalFile(r.root + "/overwrite/f.txt")});
  write(r.root + "/overwrite/f.txt", "x");
  r.list->onDragEnter(&files);
  CHECK(!(r.list->flags(QModelIndex()) & Qt::ItemIsDropEnabled));
  CHECK(flags("A", C::COL_NAME) & Qt::ItemIsDropEnabled);
  QMimeData none;
  r.list->onDragEnter(&none);
  CHECK(r.list->flags(QModelIndex()) & Qt::ItemIsDropEnabled);
  CHECK(!(flags("A", C::COL_NAME) & Qt::ItemIsDropEnabled));
  CHECK(modelOk());
}

void testPriorityBatch()
{
  Rig r("modlist-batch");
  four(r);
  r.startTester();
  QSignalSpy prios(r.list.get(), &ModList::modPrioritiesChanged);
  QSignalSpy layouts(r.list.get(), &QAbstractItemModel::layoutChanged);
  QSignalSpy before(r.list.get(), &QAbstractItemModel::layoutAboutToBeChanged);
  QStringList moves;
  r.list->onModMoved([&](const QString& name, int from, int to) {
    moves << QString("%1 %2 %3").arg(name).arg(from).arg(to);
  });
  CHECK(!r.list->applyPriorityBatch({}, [] { return true; }));
  CHECK(!r.list->applyPriorityBatch({4}, [] { return true; }));
  CHECK(!r.list->applyPriorityBatch({2, 3}, [] { return false; }));
  CHECK(prios.isEmpty() && moves.isEmpty() && layouts.count() == before.count());
  CHECK(r.list->applyPriorityBatch({2, 3}, [&] {
    r.host.order = {"C", "A", "D", "B"};
    return true;
  }));
  CHECK(prios.count() == 1 && layouts.count() == 2 && layouts.count() == before.count());
  CHECK(prios.first().first().value<QModelIndexList>().size() == 2);
  CHECK(moves == QStringList({"C 2 0", "D 3 2"}));
  CHECK(modelOk());
}

void testPriorities()
{
  Rig r("modlist-priorities");
  four(r);
  r.startTester();
  QSignalSpy prios(r.list.get(), &ModList::modPrioritiesChanged);
  QSignalSpy layouts(r.list.get(), &QAbstractItemModel::layoutChanged);
  std::vector<std::tuple<QString, int, int>> moves;
  r.list->onModMoved([&](const QString& n, int a, int b) { moves.emplace_back(n, a, b); });

  r.list->changeModPriority(0, 2);
  CHECK(r.priorityOrder() == QStringList({"B", "C", "A", "D"}));
  CHECK(r.host.savedOrder == r.host.order);
  CHECK(prios.count() == 1 && layouts.count() == 1);
  // several at once keep their order
  r.list->changeModPriority(std::vector<int>{3, 1}, 0);  // D and B to the top
  CHECK(r.priorityOrder() == QStringList({"B", "D", "C", "A"}));
  CHECK(!moves.empty());
  CHECK(prios.count() == 2);
  r.list->changeModsPriority({}, 1);  // nothing
  CHECK(prios.count() == 2);
  r.list->changeModsPriority({r.ix("A")}, 0);
  CHECK(r.priorityOrder().first() == "A");
  r.list->changeModsPriority({r.ix("C"), r.ix("D")}, 0);
  CHECK(r.priorityOrder().mid(0, 2) == QStringList({"D", "C"}) || r.priorityOrder().mid(0, 2) == QStringList({"C", "D"}));

  // shifting
  r.list->changeModPriority(std::vector<int>{0}, 0);
  const QStringList start = r.priorityOrder();
  r.list->shiftModsPriority({r.ix(start[3])}, -1);
  CHECK(r.priorityOrder()[2] == start[3]);
  r.list->shiftModsPriority({r.ix(start[0]), r.ix(start[1])}, 1);
  r.list->shiftModsPriority({r.ix(r.priorityOrder().last())}, 5);  // past the end: stays
  const QStringList end = r.priorityOrder();
  CHECK(r.priorityOrder().last() == end.last());

  // by name
  CHECK(r.list->priority("nobody") == -1);
  CHECK(r.list->priority("A") == r.host.modPriority(ModInfo::getIndex("A")));
  CHECK(!r.list->setPriority("nobody", 0));
  CHECK(r.list->setPriority("A", 3));
  CHECK(r.priorityOrder().last() == "A");
  CHECK(r.list->setPriority("A", 3));  // already there: nobody is told
  // without a profile
  r.host.profile = false;
  prios.clear();
  r.list->changeModPriority(0, 1);
  r.list->changeModPriority(std::vector<int>{0}, 1);
  CHECK(prios.count() == 0);
  r.host.profile = true;
  CHECK(modelOk());
}

void testActive()
{
  Rig r("modlist-active");
  four(r);
  r.startTester();
  QSignalSpy changed(r.list.get(), &QAbstractItemModel::dataChanged);
  r.list->setActive({r.ix("A"), r.ix("B")}, true);
  CHECK(r.host.enabled["A"] && r.host.enabled["B"] && !r.host.enabled["C"]);
  r.list->setActive({r.ix("A")}, false);
  CHECK(!r.host.enabled["A"]);
  CHECK(r.list->toggleState({r.ix("A"), r.ix("B"), r.ix("C")}));
  CHECK(r.host.enabled["A"] && !r.host.enabled["B"] && r.host.enabled["C"]);
  CHECK(changed.count() >= 1);
  CHECK(r.list->timeElapsedSinceLastChecked() < 2000);

  // by name
  CHECK(r.list->setActive("D", true) && r.host.enabled["D"]);
  CHECK(!r.list->setActive("nobody", true));
  CHECK(kit::logHas("Trying to enable mod nobody which does not exist."));
  CHECK(!r.list->setActive("nobody", false));
  CHECK(kit::logHas("Trying to disable mod nobody which does not exist."));
  CHECK(r.list->setActive(QStringList({"A", "nobody", "B"}), true) == 2);
  CHECK(r.host.enabled["A"] && r.host.enabled["B"]);
  CHECK(r.list->setActive(QStringList({"A", "B"}), false) == 2);
  CHECK(!r.host.enabled["A"] && !r.host.enabled["B"]);

  // notifications
  std::vector<std::map<QString, IModList::ModStates>> told;
  r.list->onModStateChanged([&](const std::map<QString, IModList::ModStates>& m) { told.push_back(m); });
  QSignalSpy states(r.list.get(), &ModList::modStatesChanged);
  r.list->notifyModStateChanged({0, 2});
  CHECK(states.count() == 1 && states.at(0).at(0).value<QModelIndexList>().size() == 2);
  CHECK(told.size() == 1 && told[0].size() == 2 && told[0].count("A") == 1);
  CHECK(modelOk());
}

void testNotifyChange()
{
  Rig r("modlist-notify");
  four(r);
  r.startTester();
  QSignalSpy changed(r.list.get(), &QAbstractItemModel::dataChanged);
  QSignalSpy resets(r.list.get(), &QAbstractItemModel::modelReset);
  r.list->notifyChange(1);
  CHECK(changed.count() == 1);
  CHECK(changed.at(0).at(0).value<QModelIndex>().row() == 1 && changed.at(0).at(1).value<QModelIndex>().row() == 1);
  r.list->notifyChange(1, 2);
  CHECK(changed.at(1).at(1).value<QModelIndex>().row() == 2);
  r.list->notifyChange(-1);
  CHECK(resets.count() == 1);
  // a view that asks for a change inside the change doesn't recurse
  int depth = 0;
  QObject::connect(r.list.get(), &QAbstractItemModel::dataChanged, [&] {
    if (++depth < 5) {
      r.list->notifyChange(0);
    }
  });
  changed.clear();
  r.list->notifyChange(3);
  CHECK(depth == 1);
  CHECK(changed.count() == 1);
  CHECK(modelOk());
}
// what a drag of rows of another model carries
QByteArray rowsData(const std::vector<int>& rows)
{
  QByteArray encoded;
  QDataStream stream(&encoded, QIODevice::WriteOnly);
  for (int row : rows) {
    stream << row << 0 << QMap<int, QVariant>();
  }
  return encoded;
}

std::unique_ptr<QMimeData> downloadDrag(const std::vector<int>& rows, const QStringList& names = {})
{
  auto mime = std::make_unique<QMimeData>();
  mime->setData("application/x-qabstractitemmodeldatalist", rowsData(rows));
  mime->setText(ModListDropInfo::DownloadText);
  if (!names.isEmpty()) {
    mime->setData(DownloadList::namesMimeType(), names.join('\n').toUtf8());
  }
  return mime;
}

std::unique_ptr<QMimeData> urlsDrag(const QList<QUrl>& urls)
{
  auto mime = std::make_unique<QMimeData>();
  mime->setUrls(urls);
  return mime;
}

void testDrops()
{
  Rig r("modlist-drops");
  four(r);
  r.startTester();
  QSignalSpy downloads(r.list.get(), &ModList::downloadArchiveDropped);
  QSignalSpy manyDownloads(r.list.get(), &ModList::downloadArchivesDropped);
  QSignalSpy archive(r.list.get(), &ModList::externalArchiveDropped);
  QSignalSpy archives(r.list.get(), &ModList::externalArchivesDropped);
  QSignalSpy folder(r.list.get(), &ModList::externalFolderDropped);
  QSignalSpy moved(r.list.get(), &ModList::fileMoved);
  const auto drop = [&](const QMimeData* m, int row, const QModelIndex& parent = QModelIndex(),
                        Qt::DropAction action = Qt::MoveAction) {
    return r.list->dropMimeData(m, action, row, 0, parent);
  };
  const auto canDrop = [&](const QMimeData* m, int row, const QModelIndex& parent = QModelIndex(),
                           Qt::DropAction action = Qt::MoveAction) {
    return r.list->canDropMimeData(m, action, row, 0, parent);
  };

  // mods dragged inside the list
  std::unique_ptr<QMimeData> mods(r.list->mimeData({r.ix("B")}));
  CHECK(mods->text() == "mod");
  CHECK(!drop(mods.get(), 3));  // dropping never says it was handled: the list changed the priorities itself
  CHECK(r.priorityOrder() == QStringList({"A", "C", "B", "D"}));
  CHECK(!drop(mods.get(), -1));  // below the last: nowhere
  CHECK(r.priorityOrder() == QStringList({"A", "C", "B", "D"}));
  CHECK(!drop(mods.get(), -1, r.ix("A")));  // on a mod: its place
  CHECK(r.priorityOrder() == QStringList({"B", "A", "C", "D"}));
  CHECK(drop(mods.get(), 0, QModelIndex(), Qt::IgnoreAction));
  CHECK(canDrop(mods.get(), 0, QModelIndex(), Qt::MoveAction));
  CHECK(!canDrop(mods.get(), 0, QModelIndex(), Qt::IgnoreAction));
  CHECK(canDrop(mods.get(), -1, r.ix("A")));  // on a mod
  CHECK(canDrop(mods.get(), 2));              // between mods: regular ones aren't dropped on
  CHECK(canDrop(mods.get(), -1));             // under the list
  auto bak = r.mod("X_backup");
  bak->m_backup = true;
  CHECK(!canDrop(mods.get(), r.ix("X_backup").row()));
  auto sep = r.mod("Sep_separator");
  sep->m_separator = true;
  CHECK(canDrop(mods.get(), r.ix("Sep_separator").row(), r.ix("Sep_separator")));

  // downloads
  auto one = downloadDrag({3});
  CHECK(!drop(one.get(), 2));
  CHECK(downloads.count() == 1 && downloads.at(0).at(0).toInt() == 3 &&
        downloads.at(0).at(1).toInt() == r.host.modPriority(2));
  CHECK(!drop(one.get(), -1));  // below the last: the install goes last
  CHECK(downloads.count() == 2 && downloads.at(1).at(1).toInt() == -1);
  auto manyD = downloadDrag({1, 2}, {"a.zip", "b.zip"});
  CHECK(!drop(manyD.get(), 1));
  CHECK(manyDownloads.count() == 1 && manyDownloads.at(0).at(0).toStringList() == QStringList({"a.zip", "b.zip"}));
  auto noNames = downloadDrag({1, 2});
  CHECK(!drop(noNames.get(), 1));
  CHECK(downloads.count() == 3 && downloads.at(2).at(0).toInt() == 1);
  CHECK(canDrop(one.get(), 1));

  // archives and folders from outside
  write(r.root + "/one.zip", "x");
  write(r.root + "/two.7z", "x");
  write(r.root + "/note.txt", "x");
  QDir().mkpath(r.root + "/some folder");
  auto zip = urlsDrag({QUrl::fromLocalFile(r.root + "/one.zip")});
  CHECK(!drop(zip.get(), 1));
  CHECK(archive.count() == 1 && archive.at(0).at(0).toUrl().toLocalFile().endsWith("one.zip"));
  CHECK(!drop(zip.get(), -1));
  CHECK(archive.count() == 2 && archive.at(1).at(1).toInt() == -1);
  CHECK(canDrop(zip.get(), 1));
  auto both = urlsDrag({QUrl::fromLocalFile(r.root + "/one.zip"), QUrl::fromLocalFile(r.root + "/two.7z")});
  CHECK(!drop(both.get(), 1));
  CHECK(archives.count() == 1 && archives.at(0).at(0).toStringList().size() == 2);
  auto mixed = urlsDrag({QUrl::fromLocalFile(r.root + "/one.zip"), QUrl::fromLocalFile(r.root + "/note.txt")});
  CHECK(!drop(mixed.get(), 1));
  CHECK(archives.count() == 1);
  auto dir = urlsDrag({QUrl::fromLocalFile(r.root + "/some folder")});
  CHECK(!drop(dir.get(), 1));
  CHECK(folder.count() == 1 && folder.at(0).at(0).toUrl().toLocalFile().endsWith("some folder"));
  auto text = urlsDrag({QUrl::fromLocalFile(r.root + "/note.txt")});
  CHECK(!drop(text.get(), 1));
  auto remote = urlsDrag({QUrl("https://example.com/x.zip")});
  CHECK(!drop(remote.get(), 1));
  CHECK(!canDrop(remote.get(), 1));
  QMimeData nothing;
  CHECK(!drop(&nothing, 1));
  r.host.profile = false;
  CHECK(!drop(zip.get(), 1));
  r.host.profile = true;

  // files of a mod or of Overwrite moved to another mod
  write(r.root + "/mods/A/sub/f.txt", "x");
  write(r.root + "/overwrite/g.txt", "x");
  auto local = urlsDrag({QUrl::fromLocalFile(r.root + "/mods/A/sub/f.txt")});
  CHECK(canDrop(local.get(), -1, r.ix("B")));
  CHECK(!canDrop(local.get(), -1, r.ix("Sep_separator")));
  CHECK(canDrop(local.get(), -1, r.ix("X_backup")));  // the mod is regular as far as the list knows
  CHECK(!canDrop(local.get(), 1));
  CHECK(drop(local.get(), -1, r.ix("B")) == true);
  CHECK(QFileInfo::exists(r.root + "/mods/B/sub/f.txt") && !QFileInfo::exists(r.root + "/mods/A/sub/f.txt"));
  CHECK(moved.count() == 1 && moved.at(0).at(0).toString() == "sub/f.txt" && moved.at(0).at(1).toString() == "A" &&
        moved.at(0).at(2).toString() == "B");
  static_cast<TestMod*>(ModInfo::getByIndex(ModInfo::getIndex("C")).data())->m_valid = false;
  auto fromOverwrite = urlsDrag({QUrl::fromLocalFile(r.root + "/overwrite/g.txt")});
  CHECK(drop(fromOverwrite.get(), 2) == true);
  CHECK(QFileInfo::exists(r.root + "/mods/C/g.txt"));
  CHECK(moved.count() == 2 && moved.at(1).at(1).toString() == "Overwrite");
  CHECK(static_cast<TestMod*>(ModInfo::getByIndex(ModInfo::getIndex("C")).data())->m_diskModified == 1);
  // a file another program holds can't be moved
  write(r.root + "/mods/A/h.txt", "x");
  auto held = urlsDrag({QUrl::fromLocalFile(r.root + "/mods/A/h.txt")});
  HANDLE h = CreateFileW(W(r.root + "/mods/A/h.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  kit::logLines().clear();
  CHECK(!drop(held.get(), -1, r.ix("B")));
  CloseHandle(h);
  CHECK(kit::logHas("Failed to move file (error"));
  CHECK(moved.count() == 2);
  // a file from outside is never taken for one of Overwrite's (that moved it): not
  // from a folder whose name only starts like Overwrite's, and not when Overwrite
  // is missing (removed by hand), whose empty path every path "started" with
  write(r.root + "/overwrite_old/k.txt", "x");
  auto lookalike = urlsDrag({QUrl::fromLocalFile(r.root + "/overwrite_old/k.txt")});
  CHECK(!canDrop(lookalike.get(), -1, r.ix("B")));
  CHECK(!drop(lookalike.get(), -1, r.ix("B")));
  CHECK(QFileInfo::exists(r.root + "/overwrite_old/k.txt"));
  CHECK(QDir(r.root).rename("overwrite", "overwrite.away"));
  write(r.root + "/desktop/t.dds", "x");
  auto outside = urlsDrag({QUrl::fromLocalFile(r.root + "/desktop/t.dds")});
  CHECK(!canDrop(outside.get(), -1, r.ix("B")));
  CHECK(!drop(outside.get(), -1, r.ix("B")));
  CHECK(QFileInfo::exists(r.root + "/desktop/t.dds"));
  CHECK(!QFileInfo::exists(r.root + "/mods/B/t.dds") && !QFileInfo::exists(r.root + "/mods/B/desktop/t.dds"));
  CHECK(QDir(r.root).rename("overwrite.away", "overwrite"));
  CHECK(moved.count() == 2);
  // an archive that isn't there is a drop, but one nobody knows what to do with
  auto missing = urlsDrag({QUrl::fromLocalFile(r.root + "/missing.zip")});
  CHECK(canDrop(missing.get(), 1));
  CHECK(!drop(missing.get(), 1));
  CHECK(archive.count() == 2 && folder.count() == 1);
  // an environment that fails: the drop is none
  ModListDropInfo::Environment broken = r.host.dropEnvironment();
  broken.supportedExtensions          = []() -> QStringList { throw std::runtime_error("no extensions"); };
  const ModListDropInfo failed(zip.get(), broken);
  CHECK(!failed.isValid());
  CHECK(modelOk());
}

// a plain IModInterface that isn't a ModInfo
class Outsider : public IModInterface
{
public:
  QString m_name = "Outsider";
  QString name() const override { return m_name; }
  QString absolutePath() const override { return {}; }
  QString comments() const override { return {}; }
  QString notes() const override { return {}; }
  QString gameName() const override { return {}; }
  QString repository() const override { return {}; }
  int nexusId() const override { return 0; }
  VersionInfo version() const override { return {}; }
  VersionInfo newestVersion() const override { return {}; }
  VersionInfo ignoredVersion() const override { return {}; }
  QString installationFile() const override { return {}; }
  std::set<std::pair<int, int>> installedFiles() const override { return {}; }
  bool converted() const override { return false; }
  bool validated() const override { return false; }
  QColor color() const override { return {}; }
  QString url() const override { return {}; }
  int primaryCategory() const override { return -1; }
  QStringList categories() const override { return {}; }
  TrackedState trackedState() const override { return TrackedState::TRACKED_FALSE; }
  EndorsedState endorsedState() const override { return EndorsedState::ENDORSED_NEVER; }
  std::shared_ptr<const IFileTree> fileTree() const override { return nullptr; }
  bool isOverwrite() const override { return false; }
  bool isBackup() const override { return false; }
  bool isSeparator() const override { return false; }
  bool isForeign() const override { return false; }
  void setVersion(const VersionInfo&) override {}
  void setInstallationFile(const QString&) override {}
  void setNewestVersion(const VersionInfo&) override {}
  void setIsEndorsed(bool) override {}
  void setNexusID(int) override {}
  void addNexusCategory(int) override {}
  void addCategory(const QString&) override {}
  bool removeCategory(const QString&) override { return false; }
  void setGameName(const QString&) override {}
  void setUrl(const QString&) override {}
  QVariant pluginSetting(const QString&, const QString&, const QVariant& d) const override { return d; }
  std::map<QString, QVariant> pluginSettings(const QString&) const override { return {}; }
  bool setPluginSetting(const QString&, const QString&, const QVariant&) override { return false; }
  std::map<QString, QVariant> clearPluginSettings(const QString&) override { return {}; }
};

void testApi()
{
  Rig r("modlist-api");
  four(r);
  r.host.enabled["A"] = true;
  auto sep = r.mod("Sep_separator");
  sep->m_separator = true;
  auto ow = r.mod("Overwrite");
  ow->m_overwrite = true;
  auto bak = r.mod("B_backup");
  bak->m_backup = true;
  r.startTester();

  CHECK(r.list->displayName("A") == "A");
  CHECK(r.list->displayName("Sep_separator") == "Sep_separator");
  CHECK(r.list->displayName("nobody") == "nobody");
  CHECK(r.list->allMods().size() == 7);
  CHECK(r.list->allModsByProfilePriority() == QStringList({"A", "B", "C", "D", "Sep_separator"}));
  r.host.profile = false;
  CHECK(r.list->allModsByProfilePriority().isEmpty());
  r.host.profile = true;
  r.host.otherProfile = std::map<int, unsigned int>{{0, 3}, {1, 0}};
  CHECK(r.list->allModsByProfilePriority(reinterpret_cast<IProfile*>(&r)) == QStringList({"D", "A"}));
  r.host.otherProfile.reset();
  CHECK(r.list->allModsByProfilePriority(reinterpret_cast<IProfile*>(&r)).isEmpty());
  CHECK(r.list->getMod("A") != nullptr && r.list->getMod("A")->name() == "A");
  CHECK(r.list->getMod("nobody") == nullptr);

  // the states a plugin asks about
  const auto st = [&](const QString& n) { return r.list->state(n); };
  CHECK(st("nobody") == IModList::ModStates());
  CHECK(st("A").testFlag(IModList::STATE_EXISTS) && st("A").testFlag(IModList::STATE_VALID) &&
        st("A").testFlag(IModList::STATE_ACTIVE));
  CHECK(!st("B").testFlag(IModList::STATE_ACTIVE));
  auto b = static_cast<TestMod*>(ModInfo::getByIndex(1).data());
  b->m_empty    = true;
  b->m_endorsed = true;
  b->m_valid    = false;
  CHECK(st("B").testFlag(IModList::STATE_EMPTY) && st("B").testFlag(IModList::STATE_ENDORSED) &&
        !st("B").testFlag(IModList::STATE_VALID));
  b->m_validated = true;
  CHECK(st("B").testFlag(IModList::STATE_VALID));
  b->m_valid = true;
  b->m_flags = {ModInfo::FLAG_ALTERNATE_GAME};
  CHECK(st("B").testFlag(IModList::STATE_ALTERNATE));
  b->m_flags.clear();
  b->m_canEnable = false;
  CHECK(st("B").testFlag(IModList::STATE_ESSENTIAL));
  // a mod that isn't a regular one has no alternate game
  b->m_regular = false;
  b->m_flags   = {ModInfo::FLAG_ALTERNATE_GAME};
  CHECK(!st("B").testFlag(IModList::STATE_ALTERNATE));
  b->m_regular = true;
  b->m_flags.clear();
  b->m_canEnable = true;

  // the callbacks
  QStringList installed, removed;
  r.list->onModInstalled([&](IModInterface* m) { installed.append(m->name()); });
  r.list->onModRemoved([&](const QString& n) { removed.append(n); });
  r.list->notifyModInstalled(b);
  CHECK(installed == QStringList({"B"}));
  r.list->notifyModRemoved("Z");
  CHECK(removed == QStringList({"Z"}));

  // changes of a mod from the outside: the state tells
  std::vector<std::map<QString, IModList::ModStates>> told;
  r.list->onModStateChanged([&](const std::map<QString, IModList::ModStates>& m) { told.push_back(m); });
  auto info = ModInfo::getByIndex(0);
  CHECK(r.list->modInfoAboutToChange(info));
  CHECK(!r.list->modInfoAboutToChange(info));  // one at a time
  r.host.enabled["A"] = false;
  r.list->modInfoChanged(info);
  CHECK(told.size() == 1 && told[0].count("A") == 1);
  CHECK(static_cast<TestMod*>(info.data())->m_diskModified == 1);
  CHECK(r.list->modInfoAboutToChange(info));
  r.list->modInfoChanged(info);  // nothing changed
  CHECK(told.size() == 1);
  r.list->modInfoChanged(info);
  CHECK(kit::logHas("modInfoChanged not called after modInfoAboutToChange"));
  CHECK(r.list->itemData(r.ix("A")).contains(C::IndexRole));

  // renaming from a plugin
  CHECK(r.list->renameMod(info.data(), "Alpha") == info.data());
  CHECK(info->name() == "Alpha");
  CHECK(r.list->renameMod(info.data(), "con") == nullptr);
  TestMod floating("Floating");
  CHECK(r.list->renameMod(&floating, "Floaty") == &floating);
  CHECK(floating.name() == "Floaty");
  floating.m_renameWorks = false;
  CHECK(r.list->renameMod(&floating, "Again") == nullptr);
  Outsider outsider;
  CHECK(r.list->renameMod(&outsider, "Anything") == nullptr);
  CHECK(modelOk());
}
void testRemoveRows()
{
  Rig r("modlist-removerows");
  four(r);
  r.host.enabled["B"] = true;
  r.host.save();
  r.startTester();
  QSignalSpy origin(r.list.get(), &ModList::removeOrigin);
  QSignalSpy uninstalled(r.list.get(), &ModList::modUninstalled);
  QSignalSpy cleared(r.list.get(), &ModList::clearOverwrite);
  QStringList removedNames;
  r.list->onModRemoved([&](const QString& n) { removedNames.append(n); });

  CHECK(!r.list->removeRows(40, 1, QModelIndex()));
  CHECK(!r.list->removeRows(-1, 1, QModelIndex()));
  CHECK(!r.list->removeRows(0, 0, QModelIndex()));
  CHECK(!r.list->removeRows(1, INT_MAX, QModelIndex()));
  CHECK(r.host.singleRemovals.isEmpty());
  r.host.profile = false;
  CHECK(!r.list->removeRows(0, 1, QModelIndex()));
  r.host.profile = true;

  // a mod the user says no to stays
  r.host.askRemoveAnswers = {false};
  CHECK(r.list->removeRows(0, 1, QModelIndex()));
  CHECK(r.host.singleRemovals == QList<bool>{true});
  CHECK(r.list->rowCount() == 4 && r.host.asked.last() == "remove:A");
  // yes: it goes, the profile is written, everybody is told
  r.host.askRemoveAnswers = {true};
  r.host.calls.clear();
  CHECK(r.list->removeRows(1, 1, QModelIndex()));  // B
  CHECK(r.list->rowCount() == 3 && ModInfo::getIndex("B") == UINT_MAX);
  CHECK(removedNames == QStringList({"B"}));
  CHECK(origin.count() == 1 && origin.at(0).at(0).toString() == "B");
  CHECK(uninstalled.count() == 1 && uninstalled.at(0).at(0).toString() == "mod.zip");
  CHECK(r.host.calls.back() == "write");
  // a mod that can't be removed keeps its state
  r.host.enabled["A"] = true;
  r.host.save();
  g_removeResult = false;
  r.host.calls.clear();
  r.host.askRemoveAnswers = {true};
  QSignalSpy resets(r.list.get(), &QAbstractItemModel::modelReset);
  QSignalSpy going(r.list.get(), &QAbstractItemModel::rowsAboutToBeRemoved);
  CHECK(r.list->removeRows(0, 1, QModelIndex()));
  CHECK(r.list->rowCount() == 3 && resets.count() == 0 && going.count() == 0);
  CHECK(r.host.enabled["A"]);
  CHECK(r.host.calls.back() == "write");
  g_removeResult = true;
  // not a regular mod: nothing to remove
  auto bak = r.mod("X_backup");
  bak->m_regular = false;
  bak->m_backup  = true;
  r.host.asked.clear();
  CHECK(!r.list->removeRows(ModInfo::getIndex("X_backup"), 1, QModelIndex()));
  CHECK(r.host.asked.isEmpty());
  // Overwrite with files is cleared, not removed
  auto ow = r.mod("Overwrite");
  ow->m_regular   = false;
  ow->m_overwrite = true;
  ow->m_path      = r.root + "/overwrite";
  write(r.root + "/overwrite/file.txt", "x");
  CHECK(r.list->removeRows(ModInfo::getIndex("Overwrite"), 1, QModelIndex()));
  CHECK(cleared.count() == 1);
  // several at once, by name: the rows move as they go
  r.host.askRemoveAnswers = {true, true};
  r.host.singleRemovals.clear();
  CHECK(r.list->removeRows(0, 2, QModelIndex()));
  CHECK((r.host.singleRemovals == QList<bool>{false, false}));
  CHECK(ModInfo::getIndex("A") == UINT_MAX && ModInfo::getIndex("C") == UINT_MAX);
  // a mod that is gone when its turn comes (something answering the first one's removal took it)
  four(r);
  r.host.askRemoveAnswers = {true, true};
  QObject::connect(r.list.get(), &ModList::modUninstalled, r.list.get(), [] {
    ModInfo::forgetMods({"B"});
  });
  const QStringList before = r.list->allMods();
  r.list->removeRows(ModInfo::getIndex("A"), 2, QModelIndex());
  CHECK(!r.list->allMods().contains("A"));

  // script extender files go with their mod when the user says so
  Rig q("modlist-removerows-se");
  four(q);
  q.host.enabled["A"] = true;
  q.host.save();
  q.startTester();
  q.host.extenderFiles[q.root + "/mods/A"] = {"C:/game/loader.exe", "C:/game/loader.dll"};
  q.host.extenderFiles[q.root + "/mods/B"] = {"C:/game/b.dll"};
  q.host.extenderFiles[q.root + "/mods/C"] = {"C:/game/c.dll"};
  q.host.askAloneAnswers = {true, false, std::nullopt};
  q.host.extenderFailed  = {"C:/game/loader.dll"};
  CHECK(q.list->removeRows(0, 1, QModelIndex()));  // A: with the files
  CHECK(q.host.asked.first() == "alone:A:loader.exe, loader.dll" || has(q.host.asked.first(), "alone:A:loader.exe,loader.dll") ||
        has(q.host.asked.first(), "alone:A"));
  CHECK(q.host.extenderRemoved == QStringList({"C:/game/loader.exe", "C:/game/loader.dll"}));
  CHECK(q.host.warned == QStringList({"C:/game/loader.dll"}));
  q.host.extenderRemoved.clear();
  CHECK(q.list->removeRows(0, 1, QModelIndex()));  // B: without
  CHECK(ModInfo::getIndex("B") == UINT_MAX && q.host.extenderRemoved.isEmpty());
  CHECK(q.list->removeRows(0, 1, QModelIndex()));  // C: cancelled
  CHECK(ModInfo::getIndex("C") != UINT_MAX);
  CHECK(modelOk());
}

void testRemoveForce()
{
  Rig r("modlist-removeforce");
  four(r);
  r.host.enabled["A"] = true;
  r.host.enabled["B"] = true;
  r.host.save();
  r.startTester();
  QSignalSpy origin(r.list.get(), &ModList::removeOrigin);
  QSignalSpy uninstalled(r.list.get(), &ModList::modUninstalled);
  // A failed flush must not delete folders or change indices before retry.
  r.host.writeWorks = false;
  r.list->removeRowForce(0, QModelIndex());
  CHECK(r.list->rowCount() == 4 && r.host.enabled["A"]);
  r.list->removeModsForce({"A", "B"});
  CHECK(r.list->rowCount() == 4 && r.host.enabled["A"] && r.host.enabled["B"]);
  CHECK(origin.count() == 0 && uninstalled.count() == 0);
  r.host.writeWorks = true;
  r.list->removeRowForce(77, QModelIndex());  // no such row
  r.host.profile = false;
  r.list->removeRowForce(0, QModelIndex());
  r.host.profile = true;
  CHECK(r.list->rowCount() == 4);
  r.list->removeRowForce(0, QModelIndex());
  CHECK(r.list->rowCount() == 3 && origin.count() == 1 && uninstalled.count() == 1);
  // a backup says nothing about an install
  auto bak = r.mod("D_backup");
  bak->m_backup = true;
  r.host.enabled["D_backup"] = false;
  r.list->removeRowForce(ModInfo::getIndex("D_backup"), QModelIndex());
  CHECK(uninstalled.count() == 1);

  // the files of a script extender: asked once for the mod, then removed once it is gone
  r.host.extenderFiles[r.root + "/mods/C"] = {"C:/g/x.dll"};
  r.host.askFilesAnswers = {false};
  r.list->removeRowForce(ModInfo::getIndex("C"), QModelIndex());
  CHECK(r.host.extenderRemoved.isEmpty());
  r.host.extenderFiles[r.root + "/mods/D"] = {"C:/g/y.dll"};
  r.host.askFilesAnswers = {true};
  r.list->removeRowForce(ModInfo::getIndex("D"), QModelIndex());
  CHECK(r.host.extenderRemoved == QStringList({"C:/g/y.dll"}));
  CHECK(modelOk());
}

void testRemoveMods()
{
  Rig r("modlist-removemods");
  for (const char* n : {"A", "B", "C", "D", "E"}) {
    r.mod(n, true);
  }
  r.host.save();
  auto bak = r.mod("X_backup");
  bak->m_regular = false;
  bak->m_backup  = true;
  r.startTester();
  QSignalSpy origin(r.list.get(), &ModList::removeOrigin);
  QSignalSpy uninstalled(r.list.get(), &ModList::modUninstalled);
  QStringList removedNames;
  r.list->onModRemoved([&](const QString& n) { removedNames.append(n); });

  r.list->removeModsForce({"nobody", "X_backup"});  // nothing that can go
  CHECK(r.host.removedFolders.isEmpty());
  r.host.profile = false;
  r.list->removeModsForce({"A"});
  r.host.profile = true;
  CHECK(r.host.removedFolders.isEmpty());

  // two go, with their folders
  r.host.calls.clear();
  r.list->removeModsForce({"A", "B", "nobody"});
  CHECK(r.host.removedFolders.size() == 2);
  CHECK(removedNames == QStringList({"A", "B"}));
  CHECK(origin.count() == 2 && uninstalled.count() == 2);
  CHECK(ModInfo::getIndex("A") == UINT_MAX && ModInfo::getIndex("C") != UINT_MAX);
  CHECK(r.host.calls.front() == "writeNow(pending)");
  CHECK(r.host.errors.isEmpty());

  // one stays (a file in use), and it is turned on again for the program
  r.host.removedFolders.clear();
  r.host.removal.remaining = {r.root + "/mods/C"};
  r.host.removal.error     = 32;
  r.host.deleteFolders     = true;
  r.host.extenderFiles[r.root + "/mods/D"] = {"C:/g/d.dll"};
  r.host.askFilesAnswers = {false};
  r.list->removeModsForce({"C", "D"});
  CHECK(ModInfo::getIndex("C") != UINT_MAX && ModInfo::getIndex("D") == UINT_MAX);
  CHECK(r.host.statusChanged.size() == 1);
  CHECK(r.host.errors.size() == 1 && has(r.host.errors[0], "These mods couldn't be removed") && has(r.host.errors[0], "C"));
  CHECK(kit::logHas("removing mods left C (error 32)"));
  CHECK(r.host.extenderRemoved.isEmpty());
  CHECK(r.host.enabled["C"]);

  // the user said no to Windows' question: no message
  r.host.errors.clear();
  r.host.removal.aborted = true;
  r.list->removeModsForce({"C"});
  CHECK(r.host.errors.isEmpty());
  // a mod that was off and stays isn't announced
  r.host.statusChanged.clear();
  r.host.enabled["C"] = false;
  r.host.save();
  r.list->removeModsForce({"C"});
  CHECK(r.host.statusChanged.empty());
  // with its script extender files, which go when the mod does
  r.host.removal = {};
  r.host.extenderFiles[r.root + "/mods/E"] = {"C:/g/e.dll"};
  r.host.askFilesAnswers = {true};
  r.host.extenderFailed.clear();
  r.list->removeModsForce({"E"});
  CHECK(r.host.extenderRemoved == QStringList({"C:/g/e.dll"}));
  CHECK(modelOk());
}

void testRemoveApi()
{
  Rig r("modlist-removeapi");
  four(r);
  r.host.enabled["A"] = true;
  r.host.save();
  r.startTester();
  QSignalSpy origin(r.list.get(), &ModList::removeOrigin);
  QSignalSpy uninstalled(r.list.get(), &ModList::modUninstalled);
  QStringList removedNames;
  r.list->onModRemoved([&](const QString& n) { removedNames.append(n); });

  TestMod stranger("Stranger");
  CHECK(!r.list->removeMod(&stranger));
  CHECK(r.list->removeMod(ModInfo::getByIndex(0).data()));
  CHECK(r.list->rowCount() == 3 && removedNames == QStringList({"A"}));
  CHECK(origin.count() == 1 && uninstalled.count() == 1);
  // one that can't be removed
  g_removeResult = false;
  r.host.enabled["B"] = true;
  r.host.save();
  QSignalSpy resets(r.list.get(), &QAbstractItemModel::modelReset);
  QSignalSpy going(r.list.get(), &QAbstractItemModel::rowsAboutToBeRemoved);
  CHECK(!r.list->removeMod(ModInfo::getByIndex(0).data()));
  CHECK(resets.count() == 0 && going.count() == 0 && removedNames.size() == 1);
  CHECK(r.host.enabled["B"] && r.host.disk["B"]);
  CHECK(origin.count() == 1 && uninstalled.count() == 1);
  g_removeResult = true;
  // a backup says nothing about an install, and has no script extender files
  auto bak = r.mod("X_backup");
  bak->m_backup  = true;
  bak->m_regular = false;
  CHECK(r.list->removeMod(bak.data()));
  CHECK(uninstalled.count() == 1);
  // a mod with files of a script extender: they stay
  r.host.extenderFiles[r.root + "/mods/C"] = {"C:/g/x.dll"};
  CHECK(r.list->removeMod(ModInfo::getByIndex(ModInfo::getIndex("C")).data()));
  CHECK(kit::logHas("was removed by a plugin; its script extender files stay in the game folder: C:/g/x.dll"));
  // without a profile
  r.host.profile = false;
  CHECK(r.list->removeMod(ModInfo::getByIndex(0).data()));
  r.host.profile = true;
  CHECK(modelOk());
}

// the folder goes first: the list hears of it once it is gone, and only then
void testRemoveOrder()
{
  Rig r("modlist-removeorder");
  four(r);
  r.host.enabled["B"] = true;
  r.host.save();
  r.startTester();
  QSignalSpy origin(r.list.get(), &ModList::removeOrigin);
  QSignalSpy uninstalled(r.list.get(), &ModList::modUninstalled);
  QSignalSpy resets(r.list.get(), &QAbstractItemModel::modelReset);
  QSignalSpy going(r.list.get(), &QAbstractItemModel::rowsAboutToBeRemoved);
  QSignalSpy gone(r.list.get(), &QAbstractItemModel::rowsRemoved);
  QSignalSpy changed(r.list.get(), &QAbstractItemModel::dataChanged);
  QStringList removedNames;
  r.list->onModRemoved([&](const QString& n) { removedNames.append(n); });
  auto b = ModInfo::getByIndex(ModInfo::getIndex("B"));

  int during       = 0;
  const auto watch = [&] {
    ++during;
    CHECK(r.list->rowCount() == 4 && going.count() == 0 && resets.count() == 0);
    // off while its folder goes; the list on disk still has it on
    CHECK(!r.host.enabled["B"] && r.host.disk["B"]);
  };

  // it can't go, with part of its files gone already
  r.host.extenderFiles[r.root + "/mods/B"] = {"C:/g/b.dll"};
  write(r.root + "/mods/B/one.txt", "1");
  write(r.root + "/mods/B/two.txt", "2");
  g_whileDeleting = [&] {
    watch();
    QFile::remove(r.root + "/mods/B/one.txt");
  };
  g_removeResult = false;
  r.host.calls.clear();
  changed.clear();
  r.list->removeRowForce(ModInfo::getIndex("B"), QModelIndex());
  CHECK(during == 1);
  CHECK(r.list->rowCount() == 4 && ModInfo::getIndex("B") != UINT_MAX);
  CHECK(going.count() == 0 && gone.count() == 0 && resets.count() == 0);
  CHECK(r.host.enabled["B"] && r.host.disk["B"]);
  CHECK((r.host.calls == std::vector<QString>{"writeNow(pending)", "enable B 0",
                                              "cancelWrite", "enable B 1", "write"}));
  CHECK(static_cast<TestMod*>(b.data())->m_diskModified == 1);
  CHECK(changed.count() >= 1);
  CHECK(removedNames.isEmpty() && origin.count() == 0 && uninstalled.count() == 0);
  CHECK(r.host.extenderRemoved.isEmpty());

  // it goes: one row, no reset
  g_whileDeleting = watch;
  g_removeResult  = true;
  r.host.calls.clear();
  r.list->removeRowForce(ModInfo::getIndex("B"), QModelIndex());
  CHECK(during == 2);
  CHECK(r.list->rowCount() == 3 && ModInfo::getIndex("B") == UINT_MAX);
  CHECK(going.count() == 1 && gone.count() == 1 && resets.count() == 0);
  CHECK((r.host.calls == std::vector<QString>{"writeNow(pending)", "enable B 0",
                                              "cancelWrite", "refreshStatus", "write"}));
  CHECK(removedNames == QStringList({"B"}) && origin.count() == 1 &&
        uninstalled.count() == 1);
  CHECK(r.host.extenderRemoved == QStringList({"C:/g/b.dll"}));

  // a mod that was off and stays is left off
  g_whileDeleting = nullptr;
  g_removeResult  = false;
  r.list->removeRowForce(ModInfo::getIndex("C"), QModelIndex());
  CHECK(ModInfo::getIndex("C") != UINT_MAX && !r.host.enabled["C"] && !r.host.disk["C"]);
  g_removeResult = true;

  // backups and separators are regular mods: the same steps
  r.mod("A_backup")->m_backup        = true;
  r.mod("Part_separator")->m_separator = true;
  r.list->notifyChange(-1);
  for (const QString& name : {QString("A_backup"), QString("Part_separator")}) {
    g_removeResult = false;
    resets.clear();
    going.clear();
    CHECK(r.list->removeRows(ModInfo::getIndex(name), 1, QModelIndex()));
    CHECK(ModInfo::getIndex(name) != UINT_MAX && going.count() == 0 &&
          resets.count() == 0);
    g_removeResult = true;
    CHECK(r.list->removeRows(ModInfo::getIndex(name), 1, QModelIndex()));
    CHECK(ModInfo::getIndex(name) == UINT_MAX && going.count() == 1);
  }
  CHECK(uninstalled.count() == 2);  // the separator, not the backup
  CHECK(removedNames == QStringList({"B", "A_backup", "Part_separator"}));

  // the list read again while Windows' window was open: the rows moved
  g_whileDeleting = [] { ModInfo::forgetMods({"A"}); };
  r.list->removeRowForce(ModInfo::getIndex("D"), QModelIndex());
  forgiveModel();  // the stand-in takes A out without telling the model
  CHECK(ModInfo::getIndex("D") == UINT_MAX && ModInfo::getIndex("C") != UINT_MAX);
  CHECK(removedNames.last() == "D");
  // and with the mod itself already out of it
  g_whileDeleting = [] { ModInfo::forgetMods({"C"}); };
  going.clear();
  r.list->removeRowForce(ModInfo::getIndex("C"), QModelIndex());
  forgiveModel();
  CHECK(going.count() == 0 && removedNames.last() == "C" && r.list->rowCount() == 0);
  g_whileDeleting = nullptr;
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("modlist_test");
  g_oldHandler = qInstallMessageHandler(countFailures);
  std::set_terminate([] {
    std::printf("TERMINATE\n");
    std::fflush(stdout);
    try {
      throw;
    } catch (const std::exception& e) {
      std::printf("exception: %s\n", e.what());
    } catch (...) {
    }
    std::fflush(stdout);
    std::_Exit(7);
  });
  app.setProperty("dataPath", kit::scratch("modlist-data"));

  testColumns();testDataBasics();testDataLook();testToolTips();testSetData();testFlags();testPriorities();testPriorityBatch();testActive();testNotifyChange();testDrops();testApi();testRemoveRows();testRemoveForce();testRemoveMods();testRemoveApi();testRemoveOrder();

  CHECK(modelOk());
  return kit::finish("modlist_test");
}











