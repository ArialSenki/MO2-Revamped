// MO2 Revamped: the mod list, the core, the program runner, the programs list, the settings and
// the plugins as the Data tab (filetree.cpp, datatab.cpp) sees them, for filetree_test (not shipped). Each
// command only notes what it was asked. Force-included by coverage.ps1 into every translation
// unit of the test; the include guards keep the program's headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define SETTINGS_H

#include <Windows.h>
#include <objbase.h>
#include <shlobj.h>

#include "shared/directoryentry.h"
#include "spawn.h"

#include <utility.h>

#include <QAbstractButton>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QHeaderView>
#include <QSharedPointer>
#include <QString>
#include <QStringList>

#include <climits>
#include <optional>
#include <vector>

// Windows' headers define "interface", which the settings use as a name: undone for these
// classes only (WMI's headers, read later by envsecurity.cpp, need it); filetree_test undoes
// it again for filetree.cpp
#pragma push_macro("interface")
#undef interface

class QWidget;

namespace fake
{
inline QStringList calls;
}

// the mods by index, as ModInfo::getIndex() finds them
class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  static inline const QString s_HiddenExt = ".mohidden";
  static inline QStringList s_mods;

  QString m_name;
  QString name() const { return m_name; }

  static unsigned int getIndex(const QString& name)
  {
    const int i = static_cast<int>(s_mods.indexOf(name));
    return i < 0 ? UINT_MAX : static_cast<unsigned int>(i);
  }
  static Ptr getByIndex(unsigned int i)
  {
    auto p    = Ptr::create();
    p->m_name = s_mods.value(static_cast<int>(i));
    return p;
  }
};

class FakePreviews
{
public:
  QStringList suffixes;
  bool previewSupported(const QString& suffix, bool archive) const
  {
    return !archive && suffixes.contains(suffix);
  }
};

class PluginContainer
{
public:
  FakePreviews previews;
  const FakePreviews& previewGenerator() const { return previews; }
};

class ProcessRunner
{
public:
  enum WaitFlag
  {
    NoFlags        = 0,
    TriggerRefresh = 0x01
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
  ProcessRunner& setWaitForCompletion(WaitFlag) { return *this; }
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

// what the Data tab saves and restores: the header's layout and the two check boxes
class GeometrySettings
{
public:
  QByteArray* header;
  void saveState(const QHeaderView* view) { *header = view->saveState(); }
  bool restoreState(QHeaderView* view) const
  {
    return !header->isEmpty() && view->restoreState(*header);
  }
};

class WidgetSettings
{
public:
  QHash<QString, bool>* checks;
  void saveChecked(const QAbstractButton* b)
  {
    checks->insert(b->objectName(), b->isChecked());
  }
  void restoreChecked(QAbstractButton* b, std::optional<bool> def = {}) const
  {
    if (checks->contains(b->objectName())) {
      b->setChecked(checks->value(b->objectName()));
    } else if (def) {
      b->setChecked(*def);
    }
  }
};

class Settings
{
public:
  QString ini;
  QByteArray header;
  QHash<QString, bool> checks;
  QString filename() const { return ini; }
  GeometrySettings geometry() { return {&header}; }
  WidgetSettings widgets() { return {&checks}; }
  bool parsing = false;
  InterfaceSettings m_interface;
  bool archiveParsing() const { return parsing; }
  InterfaceSettings& interface() { return m_interface; }
  void sync() { fake::calls << "sync"; }
};

class Executable
{
public:
  QString m_title;
  QFileInfo m_binary;
  QString m_arguments;
  QString m_directory;

  Executable& title(const QString& s)
  {
    m_title = s;
    return *this;
  }
  Executable& binaryInfo(const QFileInfo& f)
  {
    m_binary = f;
    return *this;
  }
  Executable& arguments(const QString& s)
  {
    m_arguments = s;
    return *this;
  }
  Executable& workingDirectory(const QString& s)
  {
    m_directory = s;
    return *this;
  }
};

class ExecutablesList
{
public:
  std::vector<Executable> list;

  bool titleExists(const QString& title) const
  {
    for (const auto& e : list) {
      if (e.m_title.compare(title, Qt::CaseInsensitive) == 0) {
        return true;
      }
    }
    return false;
  }
  void setExecutable(const Executable& e)
  {
    list.push_back(e);
    fake::calls << "add program " + e.m_title + " " + e.m_binary.fileName();
  }
  void store(Settings&) { fake::calls << "store programs"; }
};

class FakeGame
{
public:
  QString data;
  QDir dataDirectory() const { return QDir(data); }
};

class OrganizerCore
{
public:
  MOShared::DirectoryEntry* directory = nullptr;
  Settings m_settings;
  ExecutablesList m_programs;
  FakeGame m_game;

  void refreshDirectoryStructure() { fake::calls << "refresh structure"; }
  MOShared::DirectoryEntry* directoryStructure() const { return directory; }
  Settings& settings() { return m_settings; }
  ProcessRunner processRunner() { return {}; }
  ExecutablesList* executablesList() { return &m_programs; }
  const FakeGame* managedGame() const { return &m_game; }
  bool previewFileWithAlternatives(QWidget*, const QString& path)
  {
    fake::calls << "preview " + path;
    return true;
  }
};

#pragma pop_macro("interface")
