// MO2 Revamped: the plugin list's host (pluginlisthost.h) for the running program: each call
// goes to OrganizerCore, the settings, ModInfo or the theme that used to be called from
// pluginlist.cpp itself.
#ifndef ORGANIZERPLUGINLISTHOST_H
#define ORGANIZERPLUGINLISTHOST_H

#include "pluginlisthost.h"

class OrganizerCore;

class OrganizerPluginListHost : public IPluginListHost
{
public:
  explicit OrganizerPluginListHost(OrganizerCore& core);

  const MOBase::IPluginGame* managedGame() const override;
  std::shared_ptr<MOBase::GamePlugins> gamePlugins() const override;
  MOBase::IPluginList* gamePluginList() const override;
  bool forceEnableCoreFiles() const override;
  bool modEnabled(unsigned int modIndex) const override;
  std::optional<ModSummary> modAt(unsigned int modIndex) const override;
  unsigned int modIndexOf(const QString& name) const override;
  QColor mutedTextColor() const override;
  QColor criticalTextColor() const override;
  QColor containedHighlightColor() const override;
  void reportError(const QString& message) override;

private:
  OrganizerCore& m_Core;
};

#endif  // ORGANIZERPLUGINLISTHOST_H
