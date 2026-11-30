// MO2 Revamped: the mods, the profile, the mod list and the core as FluentDashboard asks
// them, for fluentdashboard_test (not shipped). Force-included by coverage.ps1; the include
// guards keep the real headers out.
#pragma once

#include <QAbstractItemModel>
#include <QObject>
#include <QStandardItemModel>
#include <QString>
#include <QWidget>

#include <iplugingame.h>

#include <memory>
#include <vector>

#define CATEGORIES_H
#define MODINFO_H
#define MODLIST_H
#define MODLISTVIEW_H
#define MODLISTVIEWACTIONS_H
#define ORGANIZERCORE_H
#define PROFILE_H
#define SETTINGS_H

class CategoryFactory
{
public:
  enum SpecialCategories
  {
    Checked         = 10000,
    Conflict        = 10005,
    UpdateAvailable = 10003
  };
};

class ModInfo
{
public:
  using Ptr = std::shared_ptr<ModInfo>;

  QString m_name;
  bool separator = false, foreign = false, backup = false, overwrite = false;
  bool update = false, downgrade = false;
  int conflicts = 0;
  // how long asking for the conflicts takes
  int slow = 0;

  QString name() const { return m_name; }
  bool isSeparator() const { return separator; }
  bool isForeign() const { return foreign; }
  bool isBackup() const { return backup; }
  bool isOverwrite() const { return overwrite; }
  bool updateAvailable() const { return update; }
  bool downgradeAvailable() const { return downgrade; }
  std::vector<int> getConflictFlags() const;

  static inline std::vector<Ptr> all;
  static unsigned int getNumMods() { return static_cast<unsigned int>(all.size()); }
  static Ptr getByIndex(unsigned int i) { return all.at(i); }
  static Ptr getOverwrite()
  {
    for (const auto& m : all) {
      if (m->overwrite) {
        return m;
      }
    }
    return {};
  }
  static unsigned int getIndex(const QString& name)
  {
    for (unsigned int i = 0; i < all.size(); ++i) {
      if (all[i]->m_name == name) {
        return i;
      }
    }
    return static_cast<unsigned int>(-1);
  }
};

class Profile
{
public:
  std::vector<bool> enabled;
  unsigned int numMods() const { return static_cast<unsigned int>(enabled.size()); }
  bool modEnabled(unsigned int i) const { return enabled.at(i); }
};

class ModListViewActions
{
public:
  std::vector<unsigned int> shown;
  void displayModInformation(unsigned int index) { shown.push_back(index); }
};

class ModListView : public QWidget
{
  Q_OBJECT

public:
  using QWidget::QWidget;

  std::vector<int> filters;
  ModListViewActions m_actions;
  void setQuickFilter(int category)
  {
    filters.push_back(category);
    emit quickFilterChanged(category);
  }
  ModListViewActions& actions() { return m_actions; }

signals:
  void modCountChanged();
  void quickFilterChanged(int specialCategory);
};

class OrganizerCore : public QObject
{
  Q_OBJECT

public:
  QStandardItemModel model;
  QString overwrite;
  MOBase::IPluginGame* game = nullptr;
  Profile* profile          = nullptr;

  QAbstractItemModel* modList() { return &model; }
  QString overwritePath() const { return overwrite; }
  const MOBase::IPluginGame* managedGame() const { return game; }
  Profile* currentProfile() const { return profile; }

signals:
  void directoryStructureReady();
  void profileChanged(Profile* before, Profile* now);
};
