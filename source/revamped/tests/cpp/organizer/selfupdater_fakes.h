// MO2 Revamped: stand-ins for what selfupdater.cpp asks of the program (not shipped): the
// settings, the global settings' folder and Nexus. coverage.ps1 force-includes this into
// every translation unit of the selfupdater tests, and the include guards below keep the
// real headers out. GitHub itself is the real class, with the test's own definitions
// instead of githubpp's: nothing goes on the network.
#pragma once

#define SETTINGS_H
#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define DOWNLOADMANAGER_H
#define MESSAGEDIALOG_H
#define NEXUSINTERFACE_H
#define NXMACCESSMANAGER_H

#include "updatechannel.h"

#include <QString>

class PluginContainer;

struct FakeNetworkSettings
{
  bool offline = false;
  bool offlineMode() const { return offline; }
};

class Settings
{
public:
  FakeNetworkSettings m_network;
  bool m_check            = true;
  UpdateChannel m_channel = UpdateChannel::Beta;

  static Settings& instance()
  {
    static Settings s;
    return s;
  }

  const FakeNetworkSettings& network() const { return m_network; }
  bool checkForUpdates() const { return m_check; }
  UpdateChannel updateChannel() const { return m_channel; }
};

class GlobalSettings
{
public:
  static inline QString folder;
  static QString directory() { return folder; }
};

class NexusInterface
{
public:
  PluginContainer* container = nullptr;
  void setPluginContainer(PluginContainer* c) { container = c; }
};
