#include "organizerpluginlisthost.h"

#include "fluenticons.h"
#include "modinfo.h"
#include "organizercore.h"
#include "profile.h"
#include "revampedtheme.h"
#include "settings.h"
#include "usertheme.h"
#include <gameplugins.h>
#include <iplugingame.h>
#include <report.h>

OrganizerPluginListHost::OrganizerPluginListHost(OrganizerCore& core) : m_Core(core) {}

const MOBase::IPluginGame* OrganizerPluginListHost::managedGame() const
{
  return m_Core.managedGame();
}

std::shared_ptr<MOBase::GamePlugins> OrganizerPluginListHost::gamePlugins() const
{
  return m_Core.gameFeatures().gameFeature<MOBase::GamePlugins>();
}

MOBase::IPluginList* OrganizerPluginListHost::gamePluginList() const
{
  return m_Core.managedGameOrganizer()->pluginList();
}

bool OrganizerPluginListHost::forceEnableCoreFiles() const
{
  return Settings::instance().game().forceEnableCoreFiles();
}

bool OrganizerPluginListHost::modEnabled(unsigned int modIndex) const
{
  return m_Core.currentProfile()->modEnabled(modIndex);
}

std::optional<IPluginListHost::ModSummary>
OrganizerPluginListHost::modAt(unsigned int modIndex) const
{
  ModInfo::Ptr mod = ModInfo::getByIndex(modIndex);
  if (mod.isNull()) {
    return std::nullopt;
  }
  return ModSummary{mod->name(), mod->internalName(), mod->absolutePath()};
}

unsigned int OrganizerPluginListHost::modIndexOf(const QString& name) const
{
  return ModInfo::getIndex(name);
}

QColor OrganizerPluginListHost::mutedTextColor() const
{
  return FluentIcons::color(FluentIcons::Tone::Muted);
}

QColor OrganizerPluginListHost::criticalTextColor() const
{
  return MOBase::RevampedTheme::criticalText();
}

QColor OrganizerPluginListHost::containedHighlightColor() const
{
  return UserTheme::highlight(Settings::instance().colors().pluginListContained());
}

void OrganizerPluginListHost::reportError(const QString& message)
{
  MOBase::reportError(message);
}
