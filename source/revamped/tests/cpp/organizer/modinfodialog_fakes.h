// MO2 Revamped: the core, the mods, the mod list, the settings and the other pages as the mod
// information window (modinfodialog.cpp) and its Images and Notes pages see them, for
// modinfodialog_test (not shipped). Force-included by coverage.ps1; the include guards keep the
// program's headers out. The stand-in pages note what the window asks of them.
#pragma once

#define MODINFO_H
#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define NEXUSINTERFACE_H
#define PROFILE_H
#define MODLIST_H
#define MODLISTVIEW_H
#define MO2_GAME_FEATURES_H
#define MAINWINDOW_H
#define SETTINGS_H
#define MODINFODIALOGCONFLICTS_H
#define MODINFODIALOGESPS_H
#define MODINFODIALOGFILETREE_H
#define MODINFODIALOGNEXUS_H
#define MODINFODIALOGTEXTFILES_H
#define MO_REGISTER_DIRECTORYENTRY_INCLUDED
#define MO_REGISTER_FILESORIGIN_INCLUDED

#include <utility.h>
#include <versioninfo.h>

#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QHash>
#include <QMap>
#include <QMessageBox>
#include <QSet>
#include <QSharedPointer>
#include <QSplitter>
#include <QString>
#include <QStringList>
#include <QTabWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QWidget>

#include <climits>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QAbstractButton;
class QListView;
class TextEditor;
class CategoryFactory;

namespace fake
{
inline QStringList calls;
// a page (by its number) that tells the window it has no ID of its own
inline QSet<int> noID;
// called with each file a page takes
inline std::function<void(const QString&)> onFed;
}

class ModInfo
{
public:
  using Ptr = QSharedPointer<ModInfo>;
  enum EFlag
  {
    FLAG_FOREIGN,
    FLAG_SEPARATOR
  };

  static inline const QString s_HiddenExt = ".mohidden";

  QString m_name, m_path, m_comments, m_notes, m_game = "SkyrimSE";
  QColor m_color;
  QString m_version;
  QUrl m_url;
  int m_nexus = 0;
  std::set<EFlag> m_flags;
  bool m_overwrite = false;

  static inline std::vector<Ptr> s_mods;

  static unsigned int getIndex(const QString& name)
  {
    for (unsigned int i = 0; i < s_mods.size(); ++i) {
      if (s_mods[i]->m_name == name) {
        return i;
      }
    }
    return UINT_MAX;
  }
  // a mod the list still names but no longer gives
  bool m_gone = false;
  static Ptr getByIndex(unsigned int i)
  {
    return i < s_mods.size() && !s_mods[i]->m_gone ? s_mods[i] : Ptr();
  }

  QString name() const { return m_name; }
  QString absolutePath() const { return m_path; }
  bool hasFlag(EFlag f) const { return m_flags.contains(f); }
  bool isSeparator() const { return hasFlag(FLAG_SEPARATOR); }
  bool isForeign() const { return hasFlag(FLAG_FOREIGN); }
  bool isOverwrite() const { return m_overwrite; }
  MOBase::VersionInfo version() const { return MOBase::VersionInfo(m_version); }
  int nexusId() const { return m_nexus; }
  QUrl parseCustomURL() const { return m_url; }
  QString gameName() const { return m_game; }
  QString comments() const { return m_comments; }
  void setComments(const QString& s) { m_comments = s; }
  QString notes() const { return m_notes; }
  void setNotes(const QString& s) { m_notes = s; }
  QColor color() const { return m_color; }
  void setColor(const QColor& c) { m_color = c; }
  // what is saved: the comment as it stands then
  void saveMeta() { fake::calls << "save " + m_name + " [" + m_comments + "]"; }
  void diskContentModified() { fake::calls << "disk " + m_name; }
};

class ColorSettings
{
public:
  static QColor idealTextColor(const QColor& background)
  {
    return background.lightness() > 127 ? QColor(Qt::black) : QColor(Qt::white);
  }
};

class GeometrySettings
{
public:
  QString tabOrder;
  template <class W>
  void saveGeometry(const W*)
  {
    fake::calls << "save geometry";
  }
  template <class W>
  bool restoreGeometry(W*)
  {
    return false;
  }
  void saveState(const QSplitter* s) { fake::calls << "save " + s->objectName(); }
  bool restoreState(QSplitter*) const { return false; }
  QStringList modInfoTabOrder() const
  {
    return tabOrder.split(' ', Qt::SkipEmptyParts);
  }
  void setModInfoTabOrder(const QString& names) { tabOrder = names; }
};

class WidgetSettings
{
public:
  std::optional<int> index;
  QHash<QString, bool> checks;
  void saveIndex(const QTabWidget* w) { index = w->currentIndex(); }
  void restoreIndex(QTabWidget* w) const
  {
    if (index) {
      w->setCurrentIndex(*index);
    }
  }
  template <class B>
  void saveChecked(const B* b)
  {
    checks.insert(b->objectName(), b->isChecked());
  }
  template <class B>
  void restoreChecked(B* b) const
  {
    if (checks.contains(b->objectName())) {
      b->setChecked(checks.value(b->objectName()));
    }
  }
};

class NexusSettings
{
public:
  bool endorsement = true;
  bool tracked     = false;
  bool endorsementIntegration() const { return endorsement; }
  bool trackedIntegration() const { return tracked; }
};

class Settings
{
public:
  GeometrySettings m_geometry;
  WidgetSettings m_widgets;
  NexusSettings m_nexus;
  static inline Settings* s_instance = nullptr;
  static Settings& instance() { return *s_instance; }
  GeometrySettings& geometry() { return m_geometry; }
  const GeometrySettings& geometry() const { return m_geometry; }
  WidgetSettings& widgets() { return m_widgets; }
  const WidgetSettings& widgets() const { return m_widgets; }
  NexusSettings& nexus() { return m_nexus; }
};

template <class W>
class GeometrySaver
{
public:
  GeometrySaver(Settings& s, W* w) : m_settings(s), m_widget(w)
  {
    m_settings.geometry().restoreGeometry(m_widget);
  }
  ~GeometrySaver() { m_settings.geometry().saveGeometry(m_widget); }

private:
  Settings& m_settings;
  W* m_widget;
};

class NexusInterface
{
public:
  static NexusInterface& instance()
  {
    static NexusInterface n;
    return n;
  }
  QString getModURL(int id, QString game) const
  {
    return QString("https://example.invalid/%1/mods/%2").arg(game).arg(id);
  }
};

class Profile
{
public:
  bool modEnabled(unsigned int i) const { return i % 2 == 0; }
  int getModPriority(unsigned int i) const { return int(i) + 3; }
};

class ModList
{
public:
  void notifyChange(int i) { fake::calls << QString("changed %1").arg(i); }
};

// the main window's list: the mods above and below
class ModListView : public QWidget
{
public:
  using QWidget::QWidget;
  std::optional<unsigned int> nextMod(unsigned int i) const
  {
    return i + 1 < ModInfo::s_mods.size() ? std::optional<unsigned int>(i + 1)
                                          : std::nullopt;
  }
  std::optional<unsigned int> prevMod(unsigned int i) const
  {
    return i > 0 && i != UINT_MAX ? std::optional<unsigned int>(i - 1) : std::nullopt;
  }
};

class GameFeatures
{
public:
  bool plugins = true;
  template <class T>
  std::shared_ptr<int> gameFeature() const
  {
    return plugins ? std::make_shared<int>(1) : nullptr;
  }
};

namespace MOShared
{
class FilesOrigin
{
public:
  int id        = 1;
  bool disabled = false;
  int getID() const { return id; }
  bool isDisabled() const { return disabled; }
};

class DirectoryEntry
{
public:
  QMap<QString, FilesOrigin> origins;
  bool originExists(const std::wstring& name) const
  {
    return origins.contains(QString::fromStdWString(name));
  }
  FilesOrigin& getOriginByName(const std::wstring& name)
  {
    return origins[QString::fromStdWString(name)];
  }
};
}  // namespace MOShared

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

class OrganizerCore
{
public:
  Settings m_settings;
  GameFeatures m_features;
  MOShared::DirectoryEntry m_directory;
  Profile m_profile;
  ModList m_modList;
  Settings& settings() { return m_settings; }
  const GameFeatures& gameFeatures() const { return m_features; }
  MOShared::DirectoryEntry* directoryStructure() { return &m_directory; }
  const Profile* currentProfile() const { return &m_profile; }
  ModList* modList() { return &m_modList; }
  bool previewFileWithAlternatives(QWidget*, const QString& path)
  {
    fake::calls << "preview " + path;
    return true;
  }
};

// ---- the other pages

#include "modinfodialogtab.h"

namespace fake
{
struct Page
{
  QStringList fed;
  QStringList mods;
  int clears = 0, updates = 0, firsts = 0, selections = 0, deletes = 0;
  int saves = 0, restores = 0;
  bool close = true, data = true, separators = false, unmanaged = false;
  bool originFiles = true;
  QString wants;  // the suffix of the files it takes
  ModInfoDialogTab* tab = nullptr;
};

inline QMap<int, Page> pages;
inline Page& page(ModInfoTabIDs id)
{
  return pages[int(id)];
}
}  // namespace fake

class FakeTab : public ModInfoDialogTab
{
public:
  explicit FakeTab(ModInfoDialogTabContext cx)
      : ModInfoDialogTab(withID(cx)), m_id(cx.id)
  {
    fake::page(m_id).tab = this;
  }
  static ModInfoDialogTabContext withID(const ModInfoDialogTabContext& cx)
  {
    return {cx.core,
            cx.plugin,
            cx.parent,
            cx.ui,
            fake::noID.contains(int(cx.id)) ? ModInfoTabIDs::None : cx.id,
            cx.mod,
            cx.origin};
  }
  void setMod(ModInfoPtr mod, MOShared::FilesOrigin* origin) override
  {
    ModInfoDialogTab::setMod(mod, origin);
    fake::page(m_id).mods << mod->name();
  }
  void clear() override { ++fake::page(m_id).clears; }
  bool feedFile(const QString&, const QString& path) override
  {
    const QString wants = fake::page(m_id).wants;
    if (wants.isEmpty() || !path.endsWith(wants, Qt::CaseInsensitive)) {
      return false;
    }
    fake::page(m_id).fed << QFileInfo(path).fileName();
    if (fake::onFed) {
      fake::onFed(path);
    }
    return true;
  }
  void update() override
  {
    ++fake::page(m_id).updates;
    setHasData(fake::page(m_id).data);
  }
  void firstActivation() override { ++fake::page(m_id).firsts; }
  void selected() override { ++fake::page(m_id).selections; }
  bool canClose() override
  {
    if (!fake::page(m_id).close) {
      fake::calls << QString("refused by %1").arg(int(m_id));
    }
    return fake::page(m_id).close;
  }
  void saveState(Settings&) override { ++fake::page(m_id).saves; }
  void restoreState(const Settings&) override { ++fake::page(m_id).restores; }
  bool deleteRequested() override
  {
    ++fake::page(m_id).deletes;
    return true;
  }
  bool canHandleSeparators() const override { return fake::page(m_id).separators; }
  bool canHandleUnmanaged() const override { return fake::page(m_id).unmanaged; }
  bool usesOriginFiles() const override { return fake::page(m_id).originFiles; }

  // what a page tells the window
  void originChanged() { emitOriginModified(); }
  void openMod(const QString& name) { emitModOpen(name); }
  void askFocus() { setFocus(); }
  void data(bool b) { setHasData(b); }

private:
  ModInfoTabIDs m_id;
};

class GenericFilesTab : public FakeTab
{
public:
  using FakeTab::FakeTab;
};
class TextFilesTab : public GenericFilesTab
{
public:
  using GenericFilesTab::GenericFilesTab;
};
class IniFilesTab : public GenericFilesTab
{
public:
  using GenericFilesTab::GenericFilesTab;
};
class ESPsTab : public FakeTab
{
public:
  using FakeTab::FakeTab;
};
class ConflictsTab : public FakeTab
{
public:
  using FakeTab::FakeTab;
};
class NexusTab : public FakeTab
{
public:
  using FakeTab::FakeTab;
};
class FileTreeTab : public FakeTab
{
public:
  using FakeTab::FakeTab;
};
