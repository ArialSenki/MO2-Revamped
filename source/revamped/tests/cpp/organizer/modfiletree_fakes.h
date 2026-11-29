// MO2 Revamped: the mod, the core, the program runner and the settings as the Filetree tab of the
// mod information window (modinfodialogfiletree.cpp) sees them, for modfiletree_test (not
// shipped). Each command only notes what it was asked. Force-included by coverage.ps1; the include
// guards keep the program's headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define SETTINGS_H
#define MODINFODIALOG_H

// Windows' headers define "interface", which the settings use as a name (settings.h undoes it
// the same way): included first, so they are done with it
#include <Windows.h>
#include <objbase.h>
#include <shlobj.h>
#undef interface

#include <QByteArray>
#include <QFileInfo>
#include <QHeaderView>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

class QWidget;

namespace fake
{
inline QStringList calls;
}

class PluginContainer
{};

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  static inline const QString s_HiddenExt = ".mohidden";

  QString m_path;
  QString m_name   = "TheMod";
  bool m_canEnable = true;

  QString absolutePath() const { return m_path; }
  QString name() const { return m_name; }
  bool canBeEnabled() const { return m_canEnable; }

  static inline unsigned int s_index = 0;
  static unsigned int getIndex(const QString&) { return s_index; }
  static bool isReservedDeviceName(const QString& name)
  {
    return name.compare("con", Qt::CaseInsensitive) == 0;
  }
};

class Profile
{
public:
  bool m_enabled = true;
  bool modEnabled(unsigned int) const { return m_enabled; }
};

class ProcessRunner
{
public:
  enum WaitFlags
  {
    NoFlags = 0
  };
  QString file;
  bool hooked = false;

  ProcessRunner& setFromFile(QWidget*, const QFileInfo& info)
  {
    file = info.fileName();
    return *this;
  }
  ProcessRunner& setHooked(bool b)
  {
    hooked = b;
    return *this;
  }
  ProcessRunner& setWaitForCompletion() { return *this; }
  int run()
  {
    fake::calls << QString("run %1 %2").arg(file).arg(hooked ? "vfs" : "plain");
    return 0;
  }
};

class InterfaceSettings
{
public:
  bool previews = false;
  bool doubleClicksOpenPreviews() const { return previews; }
};

class GeometrySettings
{
public:
  bool hasState = false;
  QStringList saved;
  bool restoreState(QHeaderView*) const { return hasState; }
  void saveState(const QHeaderView*) { saved << "state"; }
};

class Settings
{
public:
  mutable GeometrySettings m_geometry;
  InterfaceSettings m_interface;
  GeometrySettings& geometry() const { return m_geometry; }
  InterfaceSettings& interface() { return m_interface; }
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};

class OrganizerCore
{
public:
  Profile* profile = nullptr;

  Profile* currentProfile() const { return profile; }
  Settings& settings() { return Settings::instance(); }
  ProcessRunner processRunner() { return {}; }
  bool previewFile(QWidget*, const QString& mod, const QString& path)
  {
    fake::calls << "preview " + mod + " " + QFileInfo(path).fileName();
    return true;
  }
};
