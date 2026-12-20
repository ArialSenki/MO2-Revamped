// MO2 Revamped: what the color table of Settings (colortable.cpp) and the mod list's icon
// delegates it borrows see of the program, for colortable_test (not shipped): the flags of a
// mod, the mod list and its view, and the colors in the settings. Force-included by
// coverage.ps1; the include guards keep the real headers out.
#pragma once

#define MODINFO_H
#define MODLIST_H
#define MODLISTVIEW_H
#define SETTINGS_H

#include <QColor>
#include <QColorDialog>
#include <QMap>
#include <QSharedPointer>
#include <QString>
#include <QTreeView>

#include <functional>
#include <vector>

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  enum EConflictFlag
  {
    FLAG_CONFLICT_OVERWRITE,
    FLAG_CONFLICT_OVERWRITTEN,
    FLAG_CONFLICT_MIXED,
    FLAG_CONFLICT_REDUNDANT,
    FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE,
    FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN,
    FLAG_ARCHIVE_CONFLICT_OVERWRITE,
    FLAG_ARCHIVE_CONFLICT_OVERWRITTEN,
    FLAG_ARCHIVE_CONFLICT_MIXED,
    FLAG_OVERWRITE_CONFLICT,
  };
  enum EFlag
  {
    FLAG_INVALID,
    FLAG_BACKUP,
    FLAG_SEPARATOR,
    FLAG_OVERWRITE,
    FLAG_FOREIGN,
    FLAG_HIDDEN_FILES,
    FLAG_NOTENDORSED,
    FLAG_NOTES,
    FLAG_PLUGIN_SELECTED,
    FLAG_ALTERNATE_GAME,
    FLAG_TRACKED,
  };

  static unsigned int getNumMods() { return 0; }
  static Ptr getByIndex(unsigned int) { return {}; }
  std::vector<EFlag> getFlags() const { return {}; }
};

class ModList
{
public:
  static constexpr int IndexRole = Qt::UserRole + 2;
};

class ModListView : public QTreeView
{
public:
  std::vector<ModInfo::EFlag> modFlags(const QModelIndex&, bool*) const { return {}; }
  std::vector<ModInfo::EConflictFlag> conflictFlags(const QModelIndex&, bool*) const
  {
    return {};
  }
};

// the colors, and which of them were saved
class ColorSettings
{
public:
  QMap<QString, QColor> colors;
  QStringList saved;

  QColor get(const char* name) const { return colors.value(name); }
  void set(const char* name, const QColor& c)
  {
    saved << name;
    colors[name] = c;
  }

  QColor modlistOverwrittenLoose() const { return get("overwritten"); }
  void setModlistOverwrittenLoose(const QColor& c) { set("overwritten", c); }
  QColor modlistOverwritingLoose() const { return get("overwriting"); }
  void setModlistOverwritingLoose(const QColor& c) { set("overwriting", c); }
  QColor modlistOverwrittenArchive() const { return get("archiveOverwritten"); }
  void setModlistOverwrittenArchive(const QColor& c) { set("archiveOverwritten", c); }
  QColor modlistOverwritingArchive() const { return get("archiveOverwriting"); }
  void setModlistOverwritingArchive(const QColor& c) { set("archiveOverwriting", c); }
  QColor modlistContainsPlugin() const { return get("containsPlugin"); }
  void setModlistContainsPlugin(const QColor& c) { set("containsPlugin", c); }
  QColor pluginListContained() const { return get("contained"); }
  void setPluginListContained(const QColor& c) { set("contained", c); }
};

class Settings
{
public:
  ColorSettings m_colors;
  ColorSettings& colors() { return m_colors; }
};
