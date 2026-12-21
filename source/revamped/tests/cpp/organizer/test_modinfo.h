// MO2 Revamped: a stand-in for the registry of ModInfo and a mod made by a test (not shipped), for the
// tests that run organizer sources which only ask ModInfo who the mods are: the real registry (modinfo.cpp)
// reads mod folders and needs OrganizerCore. Copied from modlist_test.cpp with a few more fields (the
// profile asks whether a mod is always on or off, its internal name, its kind and its INI tweaks).
// Include it from a single .cpp of the test.
#pragma once

#include "modinfo.h"

#include <QRecursiveMutex>

#include <algorithm>
#include <set>
#include <vector>

using namespace MOBase;

// ---- the registry of ModInfo: the real one is in modinfo.cpp, which reads mod folders for OrganizerCore

QRecursiveMutex ModInfo::s_Mutex;
std::vector<ModInfo::Ptr> ModInfo::s_Collection;
ModInfo::Ptr ModInfo::s_Overwrite;
std::map<QString, unsigned int, MOBase::FileNameComparator> ModInfo::s_ModsByName;
std::map<std::pair<QString, int>, std::vector<unsigned int>> ModInfo::s_ModsByModID;
int ModInfo::s_NextID = 0;
const std::set<unsigned int> ModInfo::s_EmptySet;
QString ModInfo::s_HiddenExt = ".mohidden";

// what a test decides ModInfo::deleteFolder() does
bool g_removeResult = true;
std::vector<QString> g_removedNames;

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
  if (!g_removeResult) {
    return false;
  }
  g_removedNames.push_back(s_Collection.at(index)->name());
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

namespace
{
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
  QString m_url;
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
  std::vector<QString> m_iniTweaks;
  bool m_alwaysEnabled  = false;
  bool m_alwaysDisabled = false;
  EModType m_modType    = MOD_DEFAULT;
  QString m_internalName;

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
  QString url() const override { return m_url; }
  bool hasCustomURL() const override { return !m_url.isEmpty(); }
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
  std::vector<QString> getIniTweaks() const override { return m_iniTweaks; }
  bool alwaysEnabled() const override { return m_alwaysEnabled; }
  bool alwaysDisabled() const override { return m_alwaysDisabled; }
  EModType modType() const override { return m_modType; }
  QString internalName() const override { return m_internalName.isEmpty() ? m_name : m_internalName; }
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

  QVariant sectionHint;
  QVariant pluginSetting(const QString& plugin, const QString& key,
                         const QVariant& d) const override
  {
    return plugin == "MO2Revamped" && key == "installSection" && sectionHint.isValid()
               ? sectionHint : d;
  }
  std::map<QString, QVariant> pluginSettings(const QString&) const override { return {}; }
  bool setPluginSetting(const QString&, const QString&, const QVariant&) override { return false; }
  std::map<QString, QVariant> clearPluginSettings(const QString&) override { return {}; }

  std::vector<std::pair<int, bool>> m_categoryCalls;
  std::set<int>& cats() { return m_Categories; }
};

}  // namespace
