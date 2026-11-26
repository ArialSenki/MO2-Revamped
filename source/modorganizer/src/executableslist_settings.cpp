// The executables list's part that reads and writes Settings; the list itself
// (executableslist.cpp) works on plain values, see loadFrom() and toSaved().
#include "executableslist.h"
#include "settings.h"

void ExecutablesList::load(const MOBase::IPluginGame* game, const Settings& s)
{
  loadFrom(game, s.executables(), s.removedPluginExecutables(), s.paths().mods());
}

void ExecutablesList::store(Settings& s)
{
  s.setExecutables(toSaved());
}
