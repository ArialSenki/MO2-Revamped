#include "organizerloothost.h"

#include "loot.h"
#include "organizercore.h"
#include "pluginlist.h"
#include "spawn.h"

#include <QDir>

OrganizerLootHost::OrganizerLootHost(OrganizerCore& core) : m_core(core) {}

QString OrganizerLootHost::profilePath() const
{
  return m_core.profilePath();
}

QString OrganizerLootHost::reportPath() const
{
  return QDir::temp().absoluteFilePath("lootreport.json");
}

void OrganizerLootHost::prepareVFS()
{
  m_core.prepareVFS();
}

std::vector<QString> OrganizerLootHost::enabledPlugins() const
{
  std::vector<QString> names;

  if (auto* list = m_core.pluginList()) {
    for (int i = 0; i < list->rowCount(); ++i) {
      if (list->isEnabled(i)) {
        names.push_back(list->getName(i));
      }
    }
  }

  return names;
}

lootcli::LogLevels OrganizerLootHost::lootLogLevel() const
{
  return m_core.settings().diagnostics().lootLogLevel();
}

QString OrganizerLootHost::language() const
{
  return m_core.settings().interface().language();
}

QString OrganizerLootHost::lootGameName() const
{
  return m_core.managedGame()->lootGameName();
}

QString OrganizerLootHost::gameDirectory() const
{
  return m_core.managedGame()->gameDirectory().absolutePath();
}

HANDLE OrganizerLootHost::startLootcli(QWidget* parent, const spawn::SpawnParameters& sp)
{
  return spawn::startBinary(parent, sp);
}

// the Loot that works on the running program's OrganizerCore
Loot::Loot(OrganizerCore& core) : Loot(std::make_unique<OrganizerLootHost>(core)) {}
