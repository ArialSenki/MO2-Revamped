// MO2 Revamped: what wabbajackinstance.cpp asks of the rest of the program (the settings and
// paths of the instance, its game and active mods, the system's way of opening things), as one
// interface. OrganizerWabbajackInstanceHost implements it for the running program; the tests
// of wabbajackinstance.cpp implement it with a fake.
#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

#include <tuple>
#include <vector>

namespace MOBase
{
class IPluginGame;
}

class IWabbajackInstanceHost
{
public:
  virtual ~IWabbajackInstanceHost() = default;

  // the instance's ModOrganizer.ini
  virtual QString settingsFile() const = 0;
  // the instance's base and mods folders
  virtual QString baseFolder() const = 0;
  virtual QString modsFolder() const = 0;
  // the game the instance manages, or none
  virtual const MOBase::IPluginGame* managedGame() const = 0;
  // the active mods of the current profile (name, path, priority); empty without a profile
  virtual std::vector<std::tuple<QString, QString, int>> activeMods() const = 0;

  // opens an address or a file with what the system uses for it
  virtual void openUrl(const QUrl& url) = 0;
  // shows a folder in the file explorer
  virtual void explore(const QString& folder) = 0;
  // starts a program through the shell (so one that wants administrator rights gets
  // them); false when it can't
  virtual bool startProgram(const QString& program, const QString& folder) = 0;
};
