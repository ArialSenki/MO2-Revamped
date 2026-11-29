// MO2 Revamped: the mod, the core, the program runner, the game's features and the settings as
// the Conflicts tab of the mod information window (modinfodialogconflicts.cpp) sees them, for
// conflictstab_test (not shipped). Each command only notes what it was asked. Force-included by
// coverage.ps1; the include guards keep the program's headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define SETTINGS_H
#define MODINFODIALOG_H
#define MO2_GAME_FEATURES_H

#include <Windows.h>
#include <objbase.h>
#include <shlobj.h>

#include "shared/directoryentry.h"

#include <utility.h>

#include <QFileInfo>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

#include <memory>

class QWidget;

namespace fake
{
inline QStringList calls;
}

// Windows' headers define "interface", which the settings use as a name: undone for these
// classes only; conflictstab_test undoes it again for modinfodialogconflicts.cpp
#pragma push_macro("interface")
#undef interface

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  static inline const QString s_HiddenExt = ".mohidden";

  QString m_path;
  QString absolutePath() const { return m_path; }
};

class PluginContainer
{
public:
  QStringList previews;
};

class ProcessRunner
{
public:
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
  template <class T>
  void saveState(const T*)
  {}
  template <class T>
  bool restoreState(T*) const
  {
    return false;
  }
};

class WidgetSettings
{
public:
  template <class T>
  void saveIndex(const T*)
  {}
  template <class T>
  void restoreIndex(T*, int) const
  {}
  template <class T>
  void saveChecked(const T*)
  {}
  template <class T>
  void restoreChecked(T*) const
  {}
};

class Settings
{
public:
  mutable GeometrySettings m_geometry;
  mutable WidgetSettings m_widgets;
  InterfaceSettings m_interface;
  GeometrySettings& geometry() const { return m_geometry; }
  WidgetSettings& widgets() const { return m_widgets; }
  InterfaceSettings& interface() { return m_interface; }
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};

class GameFeatures
{
public:
  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    return {};
  }
};

class OrganizerCore
{
public:
  MOShared::DirectoryEntry* directory = nullptr;
  GameFeatures features;

  MOShared::DirectoryEntry* directoryStructure() const { return directory; }
  Settings& settings() { return Settings::instance(); }
  ProcessRunner processRunner() { return {}; }
  GameFeatures& gameFeatures() { return features; }
  bool previewFileWithAlternatives(QWidget*, const QString& path)
  {
    fake::calls << "preview " + QFileInfo(path).fileName();
    return true;
  }
};

#pragma pop_macro("interface")

// what modinfodialog.h gives the conflict lists: which files can do what
#include "modinfodialogfwd.h"
