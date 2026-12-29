// MO2 Revamped: stand-ins for wabbajackinstall_test (not shipped), force-included before any
// source: the settings, the core, the plugins, the instances and the wizard that makes one,
// over files in the test's temp folder.
#pragma once

#include <QDir>
#include <QMap>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <iplugingame.h>
#include <versioninfo.h>

#include <functional>
#include <optional>
#include <vector>

#define SETTINGS_H
#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define DOWNLOADMANAGER_H
#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define MODORGANIZER_CREATEINSTANCEDIALOG_INCLUDED

class GameSettings
{
public:
  std::optional<QString> chosen;
  std::optional<QString> edition() const { return chosen; }
};

class InterfaceSettings
{
public:
  bool themeDone = false;
  std::optional<QString> style;
  bool themeChoicePromptCompleted() const { return themeDone; }
  std::optional<QString> styleName() const { return style; }
};

class GlobalSettings
{
public:
  static QMap<QString, QVariant>& values()
  {
    static QMap<QString, QVariant> v;
    return v;
  }
  static QVariant value(const QString& key, const QVariant& fallback = {})
  {
    return values().value(key, fallback);
  }
  static void setValue(const QString& key, const QVariant& v) { values().insert(key, v); }
  static void remove(const QString& key) { values().remove(key); }
};

// "interface" is a word of Settings' (settings.h undefines Windows' macro); here only
// for the class, as the other sources include COM headers that need it
#pragma push_macro("interface")
#undef interface

class Settings
{
public:
  QString file;
  QMap<QString, QVariant> kept;
  GameSettings gameSettings;
  InterfaceSettings interfaceSettings;

  static Settings*& current()
  {
    static Settings* s = nullptr;
    return s;
  }
  static Settings* maybeInstance() { return current(); }
  static Settings& instance() { return *current(); }

  QString filename() const { return file; }
  QVariant instanceValue(const QString& iniKey, const QString& globalKey) const
  {
    return kept.contains(iniKey) ? kept.value(iniKey) : GlobalSettings::value(globalKey);
  }
  void setInstanceValue(const QString& iniKey, const QVariant& v)
  {
    kept.insert(iniKey, v);
  }
  bool profileLocalInis() const { return true; }
  bool profileLocalSaves() const { return false; }
  bool profileArchiveInvalidation() const { return false; }
  int eldenRingDefaultSaveMode() const { return 0; }
  const GameSettings& game() const { return gameSettings; }
  const InterfaceSettings& interface() const { return interfaceSettings; }
};

#pragma pop_macro("interface")

class DownloadManager
{
public:
  QString directory;
  QString getOutputDirectory() const { return directory; }
};

class PluginContainer
{
public:
  std::vector<MOBase::IPluginGame*> games;
  QStringList on;
  template <class T>
  std::vector<T*> plugins() const
  {
    return games;
  }
  bool isEnabled(const QString& name) const { return on.contains(name); }
};

class OrganizerCore
{
public:
  mutable Settings m_settings;
  DownloadManager* downloads = nullptr;
  MOBase::IPluginGame* managed = nullptr;
  mutable PluginContainer m_plugins;

  Settings& settings() const { return m_settings; }
  DownloadManager* downloadManager() const { return downloads; }
  MOBase::IPluginGame const* managedGame() const { return managed; }
  PluginContainer& pluginContainer() const { return m_plugins; }
  MOBase::VersionInfo getVersion() const { return MOBase::VersionInfo(3, 1, 0); }
};

class Instance
{
public:
  QString directory;
  Instance(QString dir, bool, QString = {}) : directory(std::move(dir)) {}
};

class InstanceManager
{
public:
  QString root;
  QStringList global;
  QStringList portable;
  QStringList switched;
  static InstanceManager& singleton()
  {
    static InstanceManager m;
    return m;
  }
  QString instancePath(const QString& name) const { return root + "/" + name; }
  QString globalInstancesRootPath() const { return root; }
  std::vector<QString> globalInstancePaths() const
  {
    return std::vector<QString>(global.begin(), global.end());
  }
  std::vector<QString> portableInstancePaths() const
  {
    return std::vector<QString>(portable.begin(), portable.end());
  }
  void setCurrentInstance(const Instance& i) { switched << i.directory; }
};

class CreateInstanceDialog
{
public:
  struct ProfileSettings
  {
    bool localInis           = false;
    bool localSaves          = false;
    bool archiveInvalidation = false;
    int eldenRingSaveMode    = 0;
  };
  struct Paths
  {
    QString base, downloads;
  };
  struct CreationInfo
  {
    QString name, gameLocation, edition;
    QString dataPath, iniPath;
    Paths paths;
  };

  // what the test sees of the instances made, and how the next one goes
  static std::vector<CreationInfo>& made()
  {
    static std::vector<CreationInfo> m;
    return m;
  }
  static bool& fails()
  {
    static bool f = false;
    return f;
  }

  static CreationInfo globalCreationInfo(const QString& name, MOBase::IPluginGame*,
                                         const QString& gameLocation,
                                         const QString& edition, const ProfileSettings&)
  {
    CreationInfo c;
    c.name         = name;
    c.gameLocation = gameLocation;
    c.edition      = edition;
    c.dataPath     = InstanceManager::singleton().instancePath(name);
    c.iniPath      = c.dataPath + "/ModOrganizer.ini";
    return c;
  }

  // as the wizard's: the folder and its ini
  static bool createInstance(const CreationInfo& c,
                             const std::function<void(QString)>& log)
  {
    if (fails()) {
      log("the folder can't be written");
      return false;
    }
    made().push_back(c);
    QDir().mkpath(c.dataPath);
    QSettings ini(c.iniPath, QSettings::IniFormat);
    ini.setValue("gamePath", c.gameLocation.toUtf8());
    ini.setValue("selected_profile", QByteArray("Default"));
    ini.setValue("Settings/base_directory", c.paths.base);
    ini.sync();
    InstanceManager::singleton().global << c.dataPath;
    return true;
  }
};
