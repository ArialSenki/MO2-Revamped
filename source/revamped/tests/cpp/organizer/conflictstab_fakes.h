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

#include <expanderwidget.h>
#include <utility.h>

#include <QAbstractButton>
#include <QFileInfo>
#include <QHeaderView>
#include <QList>
#include <QMap>
#include <QTabWidget>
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
  QStringList archivePreviews;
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

// what the tab saves is kept, by the name of the widget (the lists are found by their own),
// and given back by restoreState
class GeometrySettings
{
public:
  QMap<QString, QByteArray> headers;
  mutable QList<QByteArray> expanders;
  void saveState(const QHeaderView* header)
  {
    headers[header->parentWidget()->objectName()] = header->saveState();
  }
  bool restoreState(QHeaderView* header) const
  {
    const auto it = headers.find(header->parentWidget()->objectName());
    return it != headers.end() && header->restoreState(*it);
  }
  // the expanders have no name: given back in the order they were saved
  void saveState(const MOBase::ExpanderWidget* expander)
  {
    expanders << expander->saveState();
  }
  void restoreState(MOBase::ExpanderWidget* expander) const
  {
    if (!expanders.isEmpty()) {
      expander->restoreState(expanders.takeFirst());
    }
  }
};

class WidgetSettings
{
public:
  QMap<QString, int> values;
  void saveIndex(const QTabWidget* tabs)
  {
    values[tabs->objectName()] = tabs->currentIndex();
  }
  void restoreIndex(QTabWidget* tabs, int fallback) const
  {
    tabs->setCurrentIndex(values.value(tabs->objectName(), fallback));
  }
  void saveChecked(const QAbstractButton* button)
  {
    values[button->objectName()] = button->isChecked();
  }
  void restoreChecked(QAbstractButton* button) const
  {
    if (values.contains(button->objectName())) {
      button->setChecked(values.value(button->objectName()) != 0);
    }
  }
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
  // the game has archives: the feature is only asked whether it is there, never used
  bool archives = false;
  template <class T>
  std::shared_ptr<T> gameFeature() const
  {
    if (!archives) {
      return {};
    }
    return std::shared_ptr<T>(std::shared_ptr<void>(), reinterpret_cast<T*>(1));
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
