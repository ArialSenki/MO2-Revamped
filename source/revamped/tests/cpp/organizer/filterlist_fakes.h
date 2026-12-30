// MO2 Revamped: the mods, the core, the game's features, the categories window and the mod
// list's filter types as the filter pane (filterlist.cpp) sees them, for filterlist_test (not
// shipped). The categories and the settings are the real ones. Force-included by coverage.ps1;
// the include guards keep the program's headers out.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define MO2_GAME_FEATURES_H
#define CATEGORIESDIALOG_H
#define MODLIST_H
#define MODLISTSORTPROXY_H
#define NEXUSINTERFACE_H

#include <QDialog>
#include <QList>
#include <QSharedPointer>
#include <QStandardItemModel>
#include <QString>

#include <functional>
#include <set>
#include <vector>

class Settings;

class ModList : public QStandardItemModel
{
public:
  enum { COL_CATEGORY = 4 };
  ModList() : QStandardItemModel(2, 5) {}
  void notifyChange(int first, int last)
  {
    emit dataChanged(index(first, 0), index(last, COL_CATEGORY));
  }
};

class ModListSortProxy
{
public:
  enum FilterMode
  {
    FilterAnd,
    FilterOr
  };
  enum CriteriaType
  {
    TypeSpecial,
    TypeCategory,
    TypeContent
  };
  enum SeparatorsMode
  {
    SeparatorFilter,
    SeparatorShow,
    SeparatorHide
  };
  struct Criteria
  {
    CriteriaType type;
    int id;
    bool inverse;
    bool operator==(const Criteria& other) const
    {
      return (type == other.type) && (id == other.id) && (inverse == other.inverse);
    }
    bool operator!=(const Criteria& other) const { return !(*this == other); }
  };
};

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  std::set<int> categories;
  static inline std::vector<Ptr> all;
  static unsigned int getNumMods() { return static_cast<unsigned int>(all.size()); }
  static Ptr getByIndex(unsigned int i) { return all.at(i); }
  const std::set<int>& getCategories() const { return categories; }
};

struct FakeContent
{
  int m_id;
  QString m_name;
  int id() const { return m_id; }
  QString name() const { return m_name; }
};

class ModDataContents
{
public:
  std::vector<FakeContent> contents;
  mutable bool filterOnly = false;
  template <class F>
  void forEachContent(F&& f, bool includeFilterOnly = false) const
  {
    filterOnly = includeFilterOnly;
    for (const auto& content : contents) {
      f(content);
    }
  }
};

// whether the game tells managed mods from unmanaged ones
class GameFeatures
{
public:
  bool unmanaged = true;
  template <class T>
  bool gameFeature() const
  {
    return unmanaged;
  }
};

class PluginContainer
{
public:
  GameFeatures features;
  GameFeatures& gameFeatures() { return features; }
};

class OrganizerCore
{
public:
  Settings* m_settings = nullptr;
  ModList list;
  ModList* modList() { return &list; }
  ModDataContents contents;
  PluginContainer plugins;
  ModDataContents& modDataContents() { return contents; }
  PluginContainer& pluginContainer() { return plugins; }
  Settings& settings() { return *m_settings; }
};

class CategoriesDialog : public QDialog
{
  Q_OBJECT
public:
  static inline int answer  = QDialog::Rejected;
  static inline int shown   = 0;
  static inline int commits = 0;
  static inline QWidget* shownOver = nullptr;
  // what committing changes in the categories
  static inline std::function<void()> onCommit;

  explicit CategoriesDialog(QWidget* parent = nullptr) : QDialog(parent)
  {
    shownOver = parent;
  }
  int exec() override
  {
    ++shown;
    return answer;
  }
  void commitChanges()
  {
    ++commits;
    if (onCommit) {
      onCommit();
    }
  }
};
