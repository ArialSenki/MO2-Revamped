// MO2 Revamped: the settings and the main window as filedialogmemory.cpp and
// shared/utilapp.cpp see them, force-included into smallui_test (not shipped)
#pragma once

#define SETTINGS_H
#define MAINWINDOW_H

// the main window's header gives shared/utilapp.cpp uibase's utilities (Guard)
#include <utility.h>

#include <QMainWindow>
#include <QString>

#include <functional>
#include <map>

class PathSettings
{
public:
  std::map<QString, QString> recent() const { return m_recent; }
  void setRecent(const std::map<QString, QString>& map)
  {
    m_recent = map;
    ++saved;
  }

  std::map<QString, QString> m_recent;
  int saved = 0;
};

class Settings
{
public:
  PathSettings& paths() { return m_paths; }
  const PathSettings& paths() const { return m_paths; }

private:
  PathSettings m_paths;
};

class MainWindow : public QMainWindow
{
public:
  // what canExit() answers; the question counts
  std::function<bool()> answer = [] {
    return true;
  };
  int asked = 0;

  bool canExit()
  {
    ++asked;
    return answer();
  }
};
