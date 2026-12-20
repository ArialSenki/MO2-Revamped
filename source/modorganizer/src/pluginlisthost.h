// MO2 Revamped: what the plugin list asks of the rest of the program (the game plugin and its
// features, the settings, the profile, the mod list's mods, the theme and the error box), as
// one interface. OrganizerPluginListHost implements it by forwarding to them; the tests of
// pluginlist.cpp implement it with a fake, so the list compiles and runs without
// OrganizerCore.
#pragma once

#include <QColor>
#include <QString>

#include <memory>
#include <optional>

namespace MOBase
{
class IPluginGame;
class IPluginList;
class GamePlugins;
}  // namespace MOBase

class IPluginListHost
{
public:
  // what the list needs to know of a mod of the mod list
  struct ModSummary
  {
    QString name;
    QString internalName;
    QString absolutePath;
  };

  virtual ~IPluginListHost() = default;

  // the managed game; null when there is none
  virtual const MOBase::IPluginGame* managedGame() const = 0;
  // the game's feature that reads and writes plugins.txt and loadorder.txt; null when
  // it has none
  virtual std::shared_ptr<MOBase::GamePlugins> gamePlugins() const = 0;
  // the list as the game plugins see it (the one they are given to read and write)
  virtual MOBase::IPluginList* gamePluginList() const = 0;

  // the setting "force-enable the game's own files"
  virtual bool forceEnableCoreFiles() const = 0;

  // the mod list: whether the current profile has the mod on, the mod with the index
  // (none when there is no such mod) and the index of the mod with the name
  // (UINT_MAX for none)
  virtual bool modEnabled(unsigned int modIndex) const = 0;
  virtual std::optional<ModSummary> modAt(unsigned int modIndex) const = 0;
  virtual unsigned int modIndexOf(const QString& name) const = 0;

  // the colors of the theme: names of plugins the game enforces, of those it can't load,
  // and the background of the ones in the selected mods
  virtual QColor mutedTextColor() const = 0;
  virtual QColor criticalTextColor() const = 0;
  virtual QColor containedHighlightColor() const = 0;

  // an error for the user
  virtual void reportError(const QString& message) = 0;
};
