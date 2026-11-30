// MO2 Revamped: what the LOOT window (lootdialog.cpp) sees of Qt WebEngine and of the program,
// for lootdialog_test (not shipped): a web view and page that keep what they are given (no
// Chromium is started), the LOOT run as signals the test emits, and the core's settings and
// plugin list. Force-included by coverage.ps1; the include guards keep the real headers out.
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

class QWebChannel : public QObject
{
  Q_OBJECT
public:
  using QObject::QObject;
  QMap<QString, QObject*> objects;
  void registerObject(const QString& id, QObject* object) { objects[id] = object; }
};

class QWebEnginePage : public QObject
{
  Q_OBJECT
public:
  enum NavigationType
  {
    NavigationTypeLinkClicked
  };
  explicit QWebEnginePage(QObject* parent = nullptr) : QObject(parent) {}
  QWebChannel* channel = nullptr;
  QColor background;
  void setWebChannel(QWebChannel* c) { channel = c; }
  void setBackgroundColor(const QColor& color) { background = color; }
  // as the engine asks before it follows a link
  bool navigate(const QUrl& url)
  {
    return acceptNavigationRequest(url, NavigationTypeLinkClicked, true);
  }

protected:
  virtual bool acceptNavigationRequest(const QUrl&, NavigationType, bool) { return true; }
};

class QWebEngineView : public QWidget
{
public:
  using QWidget::QWidget;
  QWebEnginePage* shownPage = nullptr;
  QString html;
  int htmlSet = 0;
  void setUrl(const QUrl&) {}
  void setPage(QWebEnginePage* page) { shownPage = page; }
  void setHtml(const QString& text)
  {
    html = text;
    ++htmlSet;
  }
};

namespace fake
{
inline int webEnginePrepared = 0;
inline QWidget* rhiKeptIn    = nullptr;
// what the program's parts were asked, in order
inline QStringList calls;
}  // namespace fake

class MainWindow
{
public:
  static void prepareWebEngine() { ++fake::webEnginePrepared; }
};

namespace FluentDialogs
{
inline void keepRhiContentInside(QWidget* window)
{
  fake::rhiKeptIn = window;
}
}  // namespace FluentDialogs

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
