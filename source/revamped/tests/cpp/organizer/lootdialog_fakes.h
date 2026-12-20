// LOOT and organizer test doubles. The report uses the real QTextBrowser.
#pragma once

#define QWEBENGINEPAGE_H
#define QWEBENGINEVIEW_H
#define QWEBCHANNEL_H
#define MAINWINDOW_H
#define FLUENTDIALOGS_H
#define ORGANIZERCORE_H
#define SETTINGS_H
#define MODORGANIZER_LOOT_H

#include <expanderwidget.h>
#include <log.h>
#include <lootcli/lootcli.h>

#include <QByteArray>
#include <QColor>
#include <QDialog>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QWidget>

#include <vector>

namespace fake
{
inline QStringList calls;
}

class DiagnosticsSettings
{
public:
  lootcli::LogLevels level = lootcli::LogLevels::Info;
  lootcli::LogLevels lootLogLevel() const { return level; }
};

class GeometrySettings
{
public:
  QByteArray expander;
  void saveState(const MOBase::ExpanderWidget* e)
  {
    fake::calls << "save expander";
    expander = e->saveState();
  }
  bool restoreState(MOBase::ExpanderWidget* e) const
  {
    fake::calls << "restore expander";
    if (expander.isEmpty()) {
      return false;
    }
    e->restoreState(expander);
    return true;
  }
};

class Settings
{
public:
  DiagnosticsSettings m_diagnostics;
  GeometrySettings m_geometry;
  DiagnosticsSettings& diagnostics() { return m_diagnostics; }
  GeometrySettings& geometry() { return m_geometry; }
};

class GeometrySaver
{
public:
  GeometrySaver(Settings&, QDialog*) { fake::calls << "restore window"; }
  ~GeometrySaver() { fake::calls << "save window"; }
};

Q_DECLARE_METATYPE(lootcli::Progress);
Q_DECLARE_METATYPE(MOBase::log::Levels);

// a LOOT run: the test says what it reports
class Loot : public QObject
{
  Q_OBJECT
public:
  struct Plugin
  {
    QString name;
  };
  struct Report
  {
    std::vector<Plugin> plugins;
    QString markdown;
    QString toMarkdown() const { return markdown; }
  };

  bool succeeded = false;
  QString reportPath;
  Report lootReport;
  int cancels = 0;

  void cancel() { ++cancels; }
  bool result() const { return succeeded; }
  const QString& outPath() const { return reportPath; }
  const Report& report() const { return lootReport; }

signals:
  void output(const QString& s);
  void progress(const lootcli::Progress p);
  void log(MOBase::log::Levels level, const QString& s) const;
  void finished();
};

class PluginList
{
public:
  void clearAdditionalInformation() { fake::calls << "clear information"; }
  void addLootReport(const QString& name, Loot::Plugin plugin)
  {
    fake::calls << "report " + name + " " + plugin.name;
  }
};

class OrganizerCore
{
public:
  Settings m_settings;
  PluginList m_plugins;
  Settings& settings() { return m_settings; }
  PluginList* pluginList() { return &m_plugins; }
};
