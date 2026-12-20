// MO2 Revamped: what Loot (loot.cpp) asks of OrganizerCore (the profile, the
// virtual file system, the enabled plugins, two settings, the managed game and
// how lootcli is started), as one interface. OrganizerLootHost implements it by
// forwarding to OrganizerCore; the tests of loot.cpp implement it with a fake
// that starts a stand-in for lootcli, so Loot compiles and runs without
// OrganizerCore.
#pragma once

#include <lootcli/lootcli.h>

#include <QString>
#include <QWidget>

#include <windows.h>

#include <vector>

namespace spawn
{
struct SpawnParameters;
}

class ILootHost
{
public:
  virtual ~ILootHost() = default;

  virtual QString profilePath() const = 0;

  // the temporary file lootcli writes its json report to
  virtual QString reportPath() const = 0;

  // sets up usvfs for lootcli
  virtual void prepareVFS() = 0;

  // the names of the enabled plugins, as the plugin list has them
  virtual std::vector<QString> enabledPlugins() const = 0;

  virtual lootcli::LogLevels lootLogLevel() const = 0;
  virtual QString language() const                = 0;
  virtual QString lootGameName() const            = 0;
  virtual QString gameDirectory() const           = 0;

  // starts lootcli with these parameters; INVALID_HANDLE_VALUE when it didn't
  virtual HANDLE startLootcli(QWidget* parent, const spawn::SpawnParameters& sp) = 0;
};
