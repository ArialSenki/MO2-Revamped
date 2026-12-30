// MO2 Revamped: stand-ins for the core, the plugins, Nexus and the main window that
// moapplication.cpp uses (not shipped). moapplication_test.cpp includes this before
// moapplication.cpp: the include guards below keep the real headers out of that one
// translation unit, so MOApplication runs its own code against these. Everything they are
// asked is written to app_fakes::calls. moc runs on this file (MainWindow has a signal).
#pragma once

#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define NEXUSINTERFACE_H
#define NXMACCESSMANAGER_H
#define MAINWINDOW_H
#define SELFUPDATER_H
#define LOGBUFFER_H
#define MODORGANIZER_COMMANDLINE_INCLUDED

#include "env.h"
#include "envmodule.h"
#include "instancemanager.h"
#include "moshortcut.h"
#include "settings.h"
#include "updatechannel.h"

#include <iplugingame.h>

#include <QMainWindow>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>

class MainWindow;

namespace app_fakes
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}

// OrganizerCore
inline bool bootstrapWorks = true;
inline bool runThrows      = false;
inline QString profile     = QStringLiteral("Default");

// NXMAccessManager
inline QWidget* topLevel = nullptr;

// CommandLine::process() of an external message
inline std::optional<int> processResult;
inline std::optional<QString> messageInstance;
inline std::optional<QString> messageProfile;

// run when MOApplication::run() makes its main window
inline std::function<void(MainWindow*)> onMainWindow;

inline QString version = QStringLiteral("1.1.0-test");
}  // namespace app_fakes

class SelfUpdater
{
public:
  static QString revampedVersionString() { return app_fakes::version; }
  static UpdateChannel buildChannel();
};

class ProcessRunner
{
public:
  enum WaitFlags
  {
    NoFlags        = 0,
    TriggerRefresh = 1
  };
  ProcessRunner& setFromShortcut(const MOShortcut& s)
  {
    app_fakes::note("runner.shortcut " + s.toString());
    return *this;
  }
  ProcessRunner& setWaitForCompletion(WaitFlags f)
  {
    app_fakes::note(QString("runner.wait %1").arg(static_cast<int>(f)));
    return *this;
  }
  void run()
  {
    app_fakes::note("runner.run");
    if (app_fakes::runThrows) {
      throw std::runtime_error("the program didn't start");
    }
  }
};

class OrganizerCore : public QObject
{
public:
  explicit OrganizerCore(Settings&) { app_fakes::note("core.make"); }
  ~OrganizerCore() override { app_fakes::note("core.destroy"); }

  static QString pluginDataPath() { return QStringLiteral("plugins/data"); }
  static void setGlobalCoreDumpType(env::CoreDumpTypes type)
  {
    app_fakes::note(QString("core.dumpType %1").arg(static_cast<int>(type)));
  }

  bool bootstrap()
  {
    app_fakes::note("core.bootstrap");
    return app_fakes::bootstrapWorks;
  }
  void setManagedGame(MOBase::IPluginGame* game)
  {
    app_fakes::note("core.game " + game->gameName());
  }
  void createDefaultProfile() { app_fakes::note("core.defaultProfile"); }
  void updateExecutablesList() { app_fakes::note("core.executables"); }
  void updateModInfoFromDisc() { app_fakes::note("core.mods"); }
  void setCurrentProfile(const QString& name)
  {
    app_fakes::note("core.profile " + name);
  }
  QString profileName() const { return app_fakes::profile; }
  ProcessRunner processRunner() { return {}; }
  void refresh() { app_fakes::note("core.refresh"); }
  void downloadRequestedNXM(const QString& url) { app_fakes::note("core.nxm " + url); }
  void requestWabbajackList(const QString& path)
  {
    app_fakes::note("core.wabbajack " + path);
  }
};

class CategoryFactory
{
public:
  static CategoryFactory& instance()
  {
    static CategoryFactory factory;
    return factory;
  }
  void loadCategories(const QString& = {}) { app_fakes::note("categories.load"); }
};

class PluginContainer
{
public:
  explicit PluginContainer(OrganizerCore*) { app_fakes::note("plugins.make"); }
  ~PluginContainer() { app_fakes::note("plugins.destroy"); }
  void loadPlugins() { app_fakes::note("plugins.load"); }
};

class NXMAccessManager
{
public:
  bool startStoredCheck(bool = false)
  {
    app_fakes::note("nexus.check");
    return false;
  }
  void setTopLevelWidget(QWidget* w)
  {
    app_fakes::topLevel = w;
    app_fakes::note(w ? "nexus.window" : "nexus.noWindow");
  }
};

class NexusInterface
{
public:
  explicit NexusInterface(Settings*) { app_fakes::note("nexus.make"); }
  ~NexusInterface() { app_fakes::note("nexus.destroy"); }
  NXMAccessManager* getAccessManager() { return &m_access; }

private:
  NXMAccessManager m_access;
};

class MainWindow : public QMainWindow
{
  Q_OBJECT

public:
  MainWindow(Settings&, OrganizerCore&, PluginContainer&)
  {
    setObjectName("MainWindow");
    resize(320, 240);
    app_fakes::note("window.make");
    if (app_fakes::onMainWindow) {
      app_fakes::onMainWindow(this);
    }
  }
  ~MainWindow() override { app_fakes::note("window.destroy"); }

signals:
  void styleChanged(const QString& file);
};

// Qt's own popup effect window, which gets no corners or entrance of its own
class QRollEffect : public QWidget
{
  Q_OBJECT

public:
  QRollEffect() : QWidget(nullptr, Qt::ToolTip) { resize(20, 20); }
};

class LogModel
{
public:
  static LogModel& instance()
  {
    static LogModel model;
    return model;
  }
  void clear() { app_fakes::note("log.clear"); }
};

void initLogging();
bool setLogDirectory(const QString& dir);

namespace cl
{
class CommandLine
{
public:
  std::optional<int> process(const std::wstring& line)
  {
    app_fakes::note("cl.process " + QString::fromStdWString(line));
    return app_fakes::processResult;
  }
  std::optional<QString> instance() const { return app_fakes::messageInstance; }
  std::optional<QString> profile() const { return app_fakes::messageProfile; }
  std::optional<int> runPostOrganizer(OrganizerCore&)
  {
    app_fakes::note("cl.postOrganizer");
    return {};
  }
};
}  // namespace cl
