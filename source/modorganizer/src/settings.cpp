/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "settings.h"
#include "env.h"
#include "../../revamped/wine/qtstartup.h"
#include "envmetrics.h"
#include "executableslist.h"
#include "instancemanager.h"
#include "../../revamped/wine/linuxnxm.h"
#include "modelutils.h"
#include "nexusoauthcore.h"
#include "revampedversion.h"
#include "serverinfo.h"
#include "selfupdater.h"
#include "settingsutilities.h"
#include "shared/appconfig.h"
#include <expanderwidget.h>
#include <iplugingame.h>
#include <utility.h>
#include <QRegularExpression>
#include <QFile>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QUrl>
#include <QGuiApplication>
#include <QScreen>
#include <algorithm>

using namespace MOBase;
using namespace MOShared;

EndorsementState endorsementStateFromString(const QString& s)
{
  if (s == "Endorsed") {
    return EndorsementState::Accepted;
  } else if (s == "Abstained") {
    return EndorsementState::Refused;
  } else {
    return EndorsementState::NoDecision;
  }
}

QString toString(EndorsementState s)
{
  switch (s) {
  case EndorsementState::Accepted:
    return "Endorsed";

  case EndorsementState::Refused:
    return "Abstained";

  case EndorsementState::NoDecision:  // fall-through
  default:
    return {};
  }
}

Settings* Settings::s_Instance = nullptr;

Settings::Settings(const QString& path, bool globalInstance)
    : m_Settings(path, QSettings::IniFormat), m_Game(m_Settings),
      m_Geometry(m_Settings), m_Widgets(m_Settings, globalInstance),
      m_Colors(m_Settings), m_Plugins(m_Settings), m_Paths(m_Settings),
      m_Network(m_Settings, globalInstance), m_Nexus(*this, m_Settings),
      m_Steam(*this, m_Settings), m_Interface(m_Settings), m_Diagnostics(m_Settings)
{
  if (globalInstance) {
    if (s_Instance != nullptr) {
      throw std::runtime_error("second instance of \"Settings\" created");
    } else {  // cov-exclude: the jump over the else block after a throw, no line of its own runs
      s_Instance = this;
    }
  }
}

Settings::~Settings()
{
  if (s_Instance == this) {
    MOBase::QuestionBoxMemory::setCallbacks({}, {}, {});
    s_Instance = nullptr;
  }
}

Settings& Settings::instance()
{
  if (s_Instance == nullptr) {
    throw std::runtime_error("no instance of \"Settings\"");
  }

  return *s_Instance;
}

Settings* Settings::maybeInstance()
{
  return s_Instance;
}

QString Settings::defaultInterfaceStyleName()
{
  return QStringLiteral("dark.qss");
}

void Settings::processUpdates(const QVersionNumber& currentVersion,
                              const QVersionNumber& lastVersion)
{
  if (firstStart()) {
    set(m_Settings, "General", "version", currentVersion.toString());
    return;
  }

  // the me3 and Mod Engine 2 betas and their game modes are gone; Revamped
  // builds share MO2's version, so this runs on every start (a key that is
  // not there is left alone)
  for (const char* key :
       {"beta_features", "beta_me3", "beta_me2", "revamped_mode", "revamped_mode_me3",
        "revamped_mode_me2", "revamped_mode_parent", "revamped_mode_parent_dir",
        "revamped_mode_launcher"}) {
    remove(m_Settings, "Settings", key);
  }

  if (currentVersion == lastVersion) {
    return;
  }

  log::info("updating from {} to {}", lastVersion.toString(),
            currentVersion.toString());

  // save version in all case
  set(m_Settings, "General", "version", currentVersion.toString());

  log::debug("updating done");
}

QString Settings::filename() const
{
  return m_Settings.fileName();
}

bool Settings::checkForUpdates() const
{
  return get<bool>(m_Settings, "Settings", "check_for_updates", true);
}

void Settings::setCheckForUpdates(bool b)
{
  set(m_Settings, "Settings", "check_for_updates", b);
}

// the channel follows the build: a beta build hears of the next beta, a
// development build of everything, a stable build only of stable releases.
// Betas are pre-releases on GitHub, and with a fixed "stable" someone on a beta
// would never learn of the one that replaces it. Settings stores a channel only
// when the user changes it. "use_prereleases" is the older switch: earlier
// builds wrote it on every OK in Settings, so only "true" was a choice.
UpdateChannel Settings::updateChannel() const
{
  const int stored = get<int>(m_Settings, "Settings", "update_channel", -1);
  if (stored >= static_cast<int>(UpdateChannel::Stable) &&
      stored <= static_cast<int>(UpdateChannel::Dev)) {
    return static_cast<UpdateChannel>(stored);
  }

  const UpdateChannel build = SelfUpdater::buildChannel();
  if (get<bool>(m_Settings, "Settings", "use_prereleases", false) &&
      build == UpdateChannel::Stable) {
    return UpdateChannel::Beta;
  }

  return build;
}

void Settings::setUpdateChannel(UpdateChannel channel)
{
  remove(m_Settings, "Settings", "use_prereleases");
  set(m_Settings, "Settings", "update_channel", static_cast<int>(channel));
}

QString Settings::skippedUpdate() const
{
  return get<QString>(m_Settings, "Settings", "skipped_update", QString());
}

void Settings::setSkippedUpdate(const QString& tag)
{
  if (tag.isEmpty()) {
    remove(m_Settings, "Settings", "skipped_update");
  } else {
    set(m_Settings, "Settings", "skipped_update", tag);
  }
}

bool Settings::profileLocalInis() const
{
  return get<bool>(m_Settings, "Settings", "profile_local_inis", true);
}

void Settings::setProfileLocalInis(bool b)
{
  set(m_Settings, "Settings", "profile_local_inis", b);
}

bool Settings::profileLocalSaves() const
{
  return get<bool>(m_Settings, "Settings", "profile_local_saves", false);
}

void Settings::setProfileLocalSaves(bool b)
{
  set(m_Settings, "Settings", "profile_local_saves", b);
}

QString Settings::eldenRingDefaultSaveMode() const
{
  return get<QString>(m_Settings, "EldenRingSaveIsolation", "default_mode",
                      QStringLiteral("profile"));
}

void Settings::setEldenRingDefaultSaveMode(const QString& mode)
{
  set(m_Settings, "EldenRingSaveIsolation", "default_mode", mode);
}

bool Settings::profileArchiveInvalidation() const
{
  return get<bool>(m_Settings, "Settings", "profile_archive_invalidation", false);
}

void Settings::setProfileArchiveInvalidation(bool b)
{
  set(m_Settings, "Settings", "profile_archive_invalidation", b);
}

bool Settings::useSplash() const
{
  return get<bool>(m_Settings, "Settings", "use_splash", true);
}

std::size_t Settings::refreshThreadCount() const
{
  return get<std::size_t>(m_Settings, "Settings", "refresh_thread_count", 10);
}

std::optional<QVersionNumber> Settings::version() const
{
  if (auto v = getOptional<QString>(m_Settings, "General", "version")) {
    return QVersionNumber::fromString(*v).normalized();
  }

  return {};
}

bool Settings::firstStart() const
{
  return get<bool>(m_Settings, "General", "first_start", true);
}

void Settings::setFirstStart(bool b)
{
  set(m_Settings, "General", "first_start", b);
}

QString Settings::executablesBlacklist() const
{
  static const QString def = (QStringList() << "Chrome.exe"
                                            << "Firefox.exe"
                                            << "TSVNCache.exe"
                                            << "TGitCache.exe"
                                            << "Steam.exe"
                                            << "GameOverlayUI.exe"
                                            << "Discord.exe"
                                            << "GalaxyClient.exe"
                                            << "Spotify.exe"
                                            << "Brave.exe")
                                 .join(";");

  return get<QString>(m_Settings, "Settings", "executable_blacklist", def);
}

bool Settings::isExecutableBlacklisted(const QString& s) const
{
  for (auto exec : executablesBlacklist().split(";")) {
    // MO2 Revamped: an empty blacklist is saved as "", don't match on it
    exec = exec.trimmed();
    if (exec.isEmpty()) {
      continue;
    }
    if (exec.compare(s, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }

  return false;
}

void Settings::setExecutablesBlacklist(const QString& s)
{
  set(m_Settings, "Settings", "executable_blacklist", s);
}

QStringList Settings::skipFileSuffixes() const
{
  static const QStringList def = QStringList() << ".mohidden";

  auto setting = get<QStringList>(m_Settings, "Settings", "skip_file_suffixes", def);

  return setting;
}

void Settings::setSkipFileSuffixes(const QStringList& s)
{
  set(m_Settings, "Settings", "skip_file_suffixes", s);
}

QStringList Settings::skipDirectories() const
{
  static const QStringList def = QStringList() << ".git";

  auto setting = get<QStringList>(m_Settings, "Settings", "skip_directories", def);

  return setting;
}

void Settings::setSkipDirectories(const QStringList& s)
{
  set(m_Settings, "Settings", "skip_directories", s);
}

bool Settings::archiveParsing() const
{
  return get<bool>(m_Settings, "Settings", "archive_parsing_experimental", false);
}

void Settings::setArchiveParsing(bool b)
{
  set(m_Settings, "Settings", "archive_parsing_experimental", b);
}

std::vector<std::map<QString, QVariant>> Settings::executables() const
{
  ScopedReadArray sra(m_Settings, "customExecutables");
  std::vector<std::map<QString, QVariant>> v;

  sra.for_each([&] {
    std::map<QString, QVariant> map;

    for (auto&& key : sra.keys()) {
      map[key] = sra.get<QVariant>(key);
    }

    v.push_back(map);
  });

  return v;
}

void Settings::setExecutables(const std::vector<std::map<QString, QVariant>>& v)
{
  const auto current = executables();

  if (current == v) {
    // no change
    return;
  }

  // MO2 Revamped: a key the new entries don't have (the legacy "custom" one)
  // would stay behind, and upgradeFromCustom() would run on every start
  bool staleKeys = false;
  for (std::size_t i = 0; i < current.size() && i < v.size() && !staleKeys; ++i) {
    for (auto&& p : current[i]) {
      if (v[i].find(p.first) == v[i].end()) {
        staleKeys = true;
        break;
      }
    }
  }

  if (current.size() > v.size() || staleKeys) {
    // Qt can't remove array elements, the section must be cleared
    removeSection(m_Settings, "customExecutables");
  }

  ScopedWriteArray swa(m_Settings, "customExecutables", v.size());

  for (const auto& map : v) {
    swa.next();

    for (auto&& p : map) {
      swa.set(p.first, p.second);
    }
  }
}

QStringList Settings::removedPluginExecutables() const
{
  return get<QStringList>(m_Settings, "Settings", "removed_plugin_executables",
                          QStringList());
}

void Settings::setRemovedPluginExecutables(const QStringList& titles)
{
  if (titles.isEmpty()) {
    remove(m_Settings, "Settings", "removed_plugin_executables");
  } else {
    set(m_Settings, "Settings", "removed_plugin_executables", titles);
  }
}

bool Settings::keepBackupOnInstall() const
{
  return get<bool>(m_Settings, "General", "backup_install", false);
}

void Settings::setKeepBackupOnInstall(bool b)
{
  set(m_Settings, "General", "backup_install", b);
}

GameSettings& Settings::game()
{
  return m_Game;
}

const GameSettings& Settings::game() const
{
  return m_Game;
}

GeometrySettings& Settings::geometry()
{
  return m_Geometry;
}

const GeometrySettings& Settings::geometry() const
{
  return m_Geometry;
}

WidgetSettings& Settings::widgets()
{
  return m_Widgets;
}

const WidgetSettings& Settings::widgets() const
{
  return m_Widgets;
}

ColorSettings& Settings::colors()
{
  return m_Colors;
}

const ColorSettings& Settings::colors() const
{
  return m_Colors;
}

PluginSettings& Settings::plugins()
{
  return m_Plugins;
}

const PluginSettings& Settings::plugins() const
{
  return m_Plugins;
}

PathSettings& Settings::paths()
{
  return m_Paths;
}

const PathSettings& Settings::paths() const
{
  return m_Paths;
}

NetworkSettings& Settings::network()
{
  return m_Network;
}

const NetworkSettings& Settings::network() const
{
  return m_Network;
}

NexusSettings& Settings::nexus()
{
  return m_Nexus;
}

const NexusSettings& Settings::nexus() const
{
  return m_Nexus;
}

SteamSettings& Settings::steam()
{
  return m_Steam;
}

const SteamSettings& Settings::steam() const
{
  return m_Steam;
}

InterfaceSettings& Settings::interface()
{
  return m_Interface;
}

const InterfaceSettings& Settings::interface() const
{
  return m_Interface;
}

DiagnosticsSettings& Settings::diagnostics()
{
  return m_Diagnostics;
}

const DiagnosticsSettings& Settings::diagnostics() const
{
  return m_Diagnostics;
}

QSettings::Status Settings::sync() const
{
  m_Settings.sync();

  auto s = m_Settings.status();

  // MO2 Revamped: a status is never cleared, so one failed save was reported at
  // every later one. A new object on the same file shares the changes still
  // unsaved and tries to write them: its status is how things are now. Twice,
  // as a format error met while reading hides an error met while writing
  for (int attempt = 0; attempt < 2 && s != QSettings::NoError; ++attempt) {
    QSettings again(m_Settings.fileName(), m_Settings.format());
    again.sync();
    s = again.status();
  }

  // there's a bug in Qt at least until 5.15.0 where a utf-8 bom in the ini is
  // handled correctly but still sets FormatError
  //
  // see qsettings.cpp, in QConfFileSettingsPrivate::readIniFile(), there's a
  // specific check for utf-8, which adjusts `dataPos` so it's skipped, but
  // the FLUSH_CURRENT_SECTION() macro uses `currentSectionStart`, and that one
  // isn't adjusted when changing `dataPos` on the first line and so stays 0
  //
  // this puts the bom in `unparsedIniSections` and eventually sets FormatError
  // somewhere
  //
  //
  // the other problem is that a FormatError returned here is from reading the
  // ini, not writing it
  //
  //
  // since it's impossible to get a FormatError on write, it's considered to
  // be a NoError here

  if (s == QSettings::FormatError) {
    return QSettings::NoError;  // cov-exclude: the retries meet no format error with this Qt, which reports one only to the object that parses the broken section
  } else {
    return s;
  }
}

QSettings::Status Settings::iniStatus() const
{
  return m_Settings.status();
}

void Settings::dump() const
{
  static const QStringList ignore({"username", "password", "nexus_api_key",
                                   "nexus_username", "nexus_password",
                                   "steam_username"});

  log::debug("settings:");

  {
    ScopedGroup sg(m_Settings, "Settings");

    for (auto k : m_Settings.allKeys()) {
      if (ignore.contains(k, Qt::CaseInsensitive)) {
        continue;
      }

      log::debug("  . {}={}", k, m_Settings.value(k).toString());
    }
  }

  m_Network.dump();
  m_Nexus.dump();
}

void Settings::managedGameChanged(IPluginGame const* gamePlugin)
{
  m_Game.setPlugin(gamePlugin);
}

GameSettings::GameSettings(QSettings& settings)
    : m_Settings(settings), m_GamePlugin(nullptr)
{}

const MOBase::IPluginGame* GameSettings::plugin()
{
  return m_GamePlugin;
}

void GameSettings::setPlugin(const MOBase::IPluginGame* gamePlugin)
{
  m_GamePlugin = gamePlugin;
}

bool GameSettings::forceEnableCoreFiles() const
{
  return get<bool>(m_Settings, "Settings", "force_enable_core_files", true);
}

void GameSettings::setForceEnableCoreFiles(bool b)
{
  set(m_Settings, "Settings", "force_enable_core_files", b);
}

// MO2 Revamped: [Settings] deployment=real|classic; anything else is real
bool GameSettings::realDeployment(bool byDefault) const
{
  // MO2 Revamped: "classic" (Settings > Workarounds) keeps the VFS and "real"
  // doesn't; anything else (nothing written, the "vfs" of an earlier test
  // build's switch) is the game's default
  const QString v =
      get<QString>(m_Settings, "Settings", "deployment", QString()).trimmed();
  if (v.compare(QLatin1String("classic"), Qt::CaseInsensitive) == 0) {
    return false;
  }
  return byDefault || v.compare(QLatin1String("real"), Qt::CaseInsensitive) == 0;
}

void GameSettings::setRealDeployment(bool b)
{
  set(m_Settings, "Settings", "deployment", b ? QStringLiteral("real") : QStringLiteral("classic"));
}

std::optional<QString> GameSettings::directory() const
{
  if (auto v = getOptional<QByteArray>(m_Settings, "General", "gamePath")) {
    return QString::fromUtf8(*v);
  }

  return {};
}

void GameSettings::setDirectory(const QString& path)
{
  set(m_Settings, "General", "gamePath", QDir::toNativeSeparators(path).toUtf8());
}

std::optional<QString> GameSettings::name() const
{
  return getOptional<QString>(m_Settings, "General", "gameName");
}

void GameSettings::setName(const QString& name)
{
  set(m_Settings, "General", "gameName", name);
}

std::optional<QString> GameSettings::edition() const
{
  return getOptional<QString>(m_Settings, "General", "game_edition");
}

void GameSettings::setEdition(const QString& name)
{
  set(m_Settings, "General", "game_edition", name);
}

std::optional<QString> GameSettings::selectedProfileName() const
{
  if (auto v = getOptional<QByteArray>(m_Settings, "General", "selected_profile")) {
    return QString::fromUtf8(*v);
  }

  return {};
}

void GameSettings::setSelectedProfileName(const QString& name)
{
  set(m_Settings, "General", "selected_profile", name.toUtf8());
}

GeometrySettings::GeometrySettings(QSettings& s) : m_Settings(s), m_Reset(false) {}

void GeometrySettings::requestReset()
{
  m_Reset = true;
}

void GeometrySettings::resetIfNeeded()
{
  if (!m_Reset) {
    return;
  }

  removeSection(m_Settings, "Geometry");
}

void GeometrySettings::saveGeometry(const QMainWindow* w)
{
  saveWindowGeometry(w);
}

bool GeometrySettings::restoreGeometry(QMainWindow* w) const
{
  return restoreWindowGeometry(w);
}

void GeometrySettings::saveGeometry(const QDialog* d)
{
  saveWindowGeometry(d);
}

bool GeometrySettings::restoreGeometry(QDialog* d) const
{
  const auto r = restoreWindowGeometry(d);

  if (centerDialogs()) {
    centerOnParent(d);
  }

  return r;
}

void GeometrySettings::saveWindowGeometry(const QWidget* w)
{
  set(m_Settings, "Geometry", geoSettingName(w), w->saveGeometry());
}

bool GeometrySettings::restoreWindowGeometry(QWidget* w) const
{
  if (auto v = getOptional<QByteArray>(m_Settings, "Geometry", geoSettingName(w))) {
    w->restoreGeometry(*v);
    ensureWindowOnScreen(w);
    return true;
  }

  return false;
}

void GeometrySettings::ensureWindowOnScreen(QWidget* w) const
{
  // users report that the main window and/or dialogs are displayed off-screen;
  // the usual workaround is keyboard navigation to move it
  //
  // qt should have code that deals with multiple monitors and off-screen
  // geometries, but there seems to be bugs or inconsistencies that can't be
  // reproduced
  //
  // the closest would probably be https://bugreports.qt.io/browse/QTBUG-64498,
  // which is about multiple monitors and high dpi, but it seems fixed as of
  // 5.12.4, which is shipped with 2.2.1
  //
  // without being to reproduce the problem, some simple checks are made in a
  // timer, which may mitigate the issues

  QTimer::singleShot(100, w, [w] {
    const auto borders = 20;

    // desktop geometry, made smaller to make sure there isn't just a few pixels
    const auto originalDg = env::Environment().metrics().desktopGeometry();
    const auto dg         = originalDg.adjusted(borders, borders, -borders, -borders);

    const auto g = w->geometry();

    if (!dg.intersects(g)) {
      log::warn("window '{}' is offscreen, moving to main monitor; geo={}, desktop={}",
                w->objectName(), g, originalDg);

      // widget is off-screen, center it on main monitor
      centerOnMonitor(w, -1);

      log::warn("window '{}' now at {}", w->objectName(), w->geometry());
      return;
    }

    // MO2 Revamped: partly off its screen (a size saved on a larger screen or
    // at another scale, or opened from an instance switch): moved, and made
    // smaller if needed, to fit the screen's work area
    if (w->isMaximized() || w->isFullScreen() || w->isMinimized()) {
      return;
    }
    QScreen* screen = QGuiApplication::screenAt(w->frameGeometry().center());
    if (screen == nullptr) {
      screen = w->screen();
    }
    if (screen == nullptr) {
      return;  // cov-exclude: QWidget::screen() of a window that has a screen never gives none
    }
    const QRect area  = screen->availableGeometry();
    const QRect frame = w->frameGeometry();
    if (area.contains(frame)) {
      return;
    }
    const QSize frameRoom = frame.size() - w->geometry().size();
    const QSize size      = frame.size().boundedTo(area.size());
    const QPoint topLeft(std::clamp(frame.left(), area.left(), area.right() - size.width() + 1),
                         std::clamp(frame.top(), area.top(), area.bottom() - size.height() + 1));
    if (size != frame.size()) {
      w->resize(size - frameRoom);
    }
    w->move(topLeft);
    log::debug("window '{}' was partly off its screen, now at {}", w->objectName(),
               w->frameGeometry());
  });
}

void GeometrySettings::saveState(const QMainWindow* w)
{
  set(m_Settings, "Geometry", stateSettingName(w), w->saveState());
}

bool GeometrySettings::restoreState(QMainWindow* w) const
{
  if (auto v = getOptional<QByteArray>(m_Settings, "Geometry", stateSettingName(w))) {
    w->restoreState(*v);
    return true;
  }

  return false;
}

void GeometrySettings::saveState(const QHeaderView* w)
{
  set(m_Settings, "Geometry", stateSettingName(w), w->saveState());
}

bool GeometrySettings::restoreState(QHeaderView* w) const
{
  if (auto v = getOptional<QByteArray>(m_Settings, "Geometry", stateSettingName(w))) {
    w->restoreState(*v);
    return true;
  }

  return false;
}

void GeometrySettings::saveState(const QSplitter* w)
{
  set(m_Settings, "Geometry", stateSettingName(w), w->saveState());
}

bool GeometrySettings::restoreState(QSplitter* w) const
{
  if (auto v = getOptional<QByteArray>(m_Settings, "Geometry", stateSettingName(w))) {
    w->restoreState(*v);
    return true;
  }

  return false;
}

void GeometrySettings::saveState(const ExpanderWidget* expander)
{
  set(m_Settings, "Geometry", stateSettingName(expander), expander->saveState());
}

bool GeometrySettings::restoreState(ExpanderWidget* expander) const
{
  if (auto v =
          getOptional<QByteArray>(m_Settings, "Geometry", stateSettingName(expander))) {
    expander->restoreState(*v);
    return true;
  }

  return false;
}

void GeometrySettings::saveVisibility(const QWidget* w)
{
  set(m_Settings, "Geometry", visibilitySettingName(w), w->isVisible());
}

bool GeometrySettings::restoreVisibility(QWidget* w, std::optional<bool> def) const
{
  if (auto v =
          getOptional<bool>(m_Settings, "Geometry", visibilitySettingName(w), def)) {
    w->setVisible(*v);
    return true;
  }

  return false;
}

void GeometrySettings::restoreToolbars(QMainWindow* w) const
{
  // all toolbars have the same size and button style settings
  const auto size  = getOptional<QSize>(m_Settings, "Geometry", "toolbar_size");
  const auto style = getOptional<int>(m_Settings, "Geometry", "toolbar_button_style");

  for (auto* tb : w->findChildren<QToolBar*>()) {
    if (size) {
      tb->setIconSize(*size);
    }

    if (style) {
      tb->setToolButtonStyle(static_cast<Qt::ToolButtonStyle>(*style));
    }

    restoreVisibility(tb);
  }
}

// the key names the command bar layout it applies; a new key applies the
// current compact bar (16 px glyphs, labels beside) once more to instances
// that took an earlier one ("fluent_toolbar_v4" stored 28 px icons only)
static constexpr auto FluentToolbarKey = "fluent_toolbar_v4_compact";

bool GeometrySettings::downloadColumnsCompacted() const
{
  return get<bool>(m_Settings, "Geometry", "download_columns_compact_3", false);
}

void GeometrySettings::setDownloadColumnsCompacted(bool b)
{
  set(m_Settings, "Geometry", "download_columns_compact_3", b);
}

bool GeometrySettings::pluginColumnsRemeasured() const
{
  return get<bool>(m_Settings, "Geometry", "plugin_columns_remeasured", false);
}

void GeometrySettings::setPluginColumnsRemeasured(bool b)
{
  set(m_Settings, "Geometry", "plugin_columns_remeasured", b);
}

bool GeometrySettings::fluentToolbarApplied() const
{
  return get<bool>(m_Settings, "Geometry", FluentToolbarKey, false);
}

void GeometrySettings::setFluentToolbarApplied(bool b)
{
  set(m_Settings, "Geometry", FluentToolbarKey, b);
  remove(m_Settings, "Geometry", "fluent_toolbar_v4");
}

void GeometrySettings::saveToolbars(const QMainWindow* w)
{
  const auto tbs = w->findChildren<QToolBar*>();

  // save visibility for all
  for (auto* tb : tbs) {
    saveVisibility(tb);
  }

  // all toolbars have the same size and button style settings, just save the
  // first one
  if (!tbs.isEmpty()) {
    const auto* tb = tbs[0];

    set(m_Settings, "Geometry", "toolbar_size", tb->iconSize());
    set(m_Settings, "Geometry", "toolbar_button_style",
        static_cast<int>(tb->toolButtonStyle()));
  }
}

QStringList GeometrySettings::modInfoTabOrder() const
{
  QStringList v;

  QString string = get<QString>(m_Settings, "Widgets", "ModInfoTabOrder", "");
  QTextStream stream(&string);

  while (!stream.atEnd()) {
    QString s;
    stream >> s;
    v.push_back(s);
  }

  return v;
}

void GeometrySettings::setModInfoTabOrder(const QString& names)
{
  set(m_Settings, "Widgets", "ModInfoTabOrder", names);
}

bool GeometrySettings::centerDialogs() const
{
  return get<bool>(m_Settings, "Settings", "center_dialogs", false);
}

void GeometrySettings::setCenterDialogs(bool b)
{
  set(m_Settings, "Settings", "center_dialogs", b);
}

namespace
{
// the monitor with that name, null when it isn't connected (or no name)
QScreen* screenNamed(const QString& name)
{
  for (QScreen* screen : QGuiApplication::screens()) {
    if (!name.isEmpty() && screen->name() == name) {
      return screen;
    }
  }
  return nullptr;
}
}  // namespace

QRect GeometrySettings::placedOnScreen(const QRect& window, const QRect& from,
                                       const QRect& to)
{
  const QSize size(qMin(window.width(), to.width()),
                   qMin(window.height(), to.height()));
  const QPoint offset = window.topLeft() - from.topLeft();
  const int x = qBound(to.left(), to.left() + offset.x(),
                       to.left() + to.width() - size.width());
  const int y = qBound(to.top(), to.top() + offset.y(),
                       to.top() + to.height() - size.height());
  return QRect(QPoint(x, y), size);
}

void GeometrySettings::moveToLastScreen(QWidget* w)
{
  QScreen* target = screenNamed(GlobalSettings::lastMainWindowScreen());
  if (target == nullptr) {
    return;
  }

  const bool maximized = w->windowState().testFlag(Qt::WindowMaximized);
  QRect window         = w->normalGeometry();
  if (!window.isValid()) {
    window = w->geometry();
  }
  // where it would open: a maximized window may have its normal place elsewhere
  const QRect shown = maximized ? w->geometry() : window;
  const QScreen* source = QGuiApplication::screenAt(shown.center());
  if (source == target) {
    return;
  }

  // MO2 Revamped: onto that monitor, the same place from its corner; a window that
  // was maximized is maximized there
  const QRect from = source != nullptr ? source->availableGeometry() : window;
  w->setWindowState(w->windowState() & ~Qt::WindowMaximized);
  w->setGeometry(placedOnScreen(window, from, target->availableGeometry()));
  if (maximized) {
    w->setWindowState(w->windowState() | Qt::WindowMaximized);
  }
  // (placedOnScreen() keeps the whole window on the monitor)
}

void GeometrySettings::centerOnMainWindowMonitor(QWidget* w) const
{
  auto monitor =
      getOptional<int>(m_Settings, "Geometry", "MainWindow_monitor").value_or(-1);
  // MO2 Revamped: the splash goes where the main window will open
  if (QScreen* last = screenNamed(GlobalSettings::lastMainWindowScreen())) {
    monitor = static_cast<int>(QGuiApplication::screens().indexOf(last));
  }

  centerOnMonitor(w, monitor);
}

void GeometrySettings::centerOnMonitor(QWidget* w, int monitor)
{
  QPoint center;

  if (monitor >= 0 && monitor < QGuiApplication::screens().size()) {
    center = QGuiApplication::screens().at(monitor)->geometry().center();
  } else if (const QScreen* screen = QGuiApplication::primaryScreen()) {
    // no screen at all happens under Wine/Proton while it starts
    center = screen->geometry().center();
  } else {
    return;  // cov-exclude: a test always has a screen; this is Wine/Proton before the first one exists
  }

  w->move(center - w->rect().center());
}

void GeometrySettings::centerOnParent(QWidget* w, QWidget* parent)
{
  if (!parent) {
    parent = w->parentWidget();

    if (!parent) {
      parent = qApp->activeWindow();
    }
  }

  if (parent && parent->isVisible()) {
    const auto pr = parent->geometry();
    w->move(pr.center() - w->rect().center());
  }
}

void GeometrySettings::saveMainWindowMonitor(const QMainWindow* w)
{
  if (auto* handle = w->windowHandle()) {
    if (auto* screen = handle->screen()) {
      const int screenId = QGuiApplication::screens().indexOf(screen);
      set(m_Settings, "Geometry", "MainWindow_monitor", screenId);
      GlobalSettings::setLastMainWindowScreen(screen->name());
    }
  }
}

Qt::Orientation dockOrientation(const QMainWindow* mw, const QDockWidget* d)
{
  // docks in these areas are horizontal
  const auto horizontalAreas = Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea;

  if (mw->dockWidgetArea(const_cast<QDockWidget*>(d)) & horizontalAreas) {
    return Qt::Horizontal;
  } else {
    return Qt::Vertical;
  }
}

void GeometrySettings::saveDocks(const QMainWindow* mw)
{
  // this attempts to fix https://bugreports.qt.io/browse/QTBUG-46620 where dock
  // sizes are not restored when the main window is maximized; it is used in
  // MainWindow::readSettings() and MainWindow::storeSettings()
  //
  // there's also https://stackoverflow.com/questions/44005852, which has what
  // seems to be a popular fix, but it breaks the restored size of the window
  // by setting it to the desktop's resolution, so that doesn't work
  //
  // the only fix I could find is to remember the sizes of the docks and manually
  // setting them back; saving is straightforward, but restoring is messy
  //
  // this also depends on the window being visible before the timer in restore()
  // is fired and the timer must be processed by application.exec(); therefore,
  // the splash screen _must_ be closed before readSettings() is called, because
  // it has its own event loop, which seems to interfere with this
  //
  // all of this should become unnecessary when QTBUG-46620 is fixed
  //

  // saves the size of each dock
  for (const auto* dock : mw->findChildren<QDockWidget*>()) {
    int size = 0;

    // save the width for horizontal docks, or the height for vertical
    if (dockOrientation(mw, dock) == Qt::Horizontal) {
      size = dock->size().width();
    } else {
      size = dock->size().height();
    }

    set(m_Settings, "Geometry", dockSettingName(dock), size);
  }
}

void GeometrySettings::restoreDocks(QMainWindow* mw) const
{
  struct DockInfo
  {
    QDockWidget* d;
    int size = 0;
    Qt::Orientation ori;
  };

  std::vector<DockInfo> dockInfos;

  // for each dock
  for (auto* dock : mw->findChildren<QDockWidget*>()) {
    if (auto size = getOptional<int>(m_Settings, "Geometry", dockSettingName(dock))) {
      // remember this dock, its size and orientation
      dockInfos.push_back({dock, *size, dockOrientation(mw, dock)});
    }
  }

  // the main window must have had time to process the settings from
  // readSettings() or it seems to override whatever is set here
  //
  // some people said a single processEvents() call is enough, but it doesn't
  // look like it
  QTimer::singleShot(5, [=] {
    for (const auto& info : dockInfos) {
      mw->resizeDocks({info.d}, {info.size}, info.ori);
    }
  });
}

WidgetSettings::WidgetSettings(QSettings& s, bool globalInstance) : m_Settings(s)
{
  if (globalInstance) {
    MOBase::QuestionBoxMemory::setCallbacks(
        [this](auto&& w, auto&& f) {
          return questionButton(w, f);
        },
        [this](auto&& w, auto&& b) {
          setQuestionWindowButton(w, b);
        },
        [this](auto&& w, auto&& f, auto&& b) {
          setQuestionFileButton(w, f, b);
        });
  }
}

void WidgetSettings::saveTreeCheckState(const QTreeView* tv, int role)
{
  QVariantList data;
  for (auto index : flatIndex(tv->model())) {
    data.append(index.data(role));
  }
  set(m_Settings, "Widgets", indexSettingName(tv), data);
}

void WidgetSettings::restoreTreeCheckState(QTreeView* tv, int role) const
{
  if (auto states =
          getOptional<QVariantList>(m_Settings, "Widgets", indexSettingName(tv))) {
    auto allIndex = flatIndex(tv->model());
    MOBase::log::debug("restoreTreeCheckState: {}, {}", states->size(),
                       allIndex.size());
    if (states->size() != allIndex.size()) {
      return;
    }
    for (int i = 0; i < states->size(); ++i) {
      tv->model()->setData(allIndex[i], states->at(i), role);
    }
  }
}

void WidgetSettings::saveTreeExpandState(const QTreeView* tv, int role)
{
  QVariantList expanded;
  for (auto index : flatIndex(tv->model())) {
    if (tv->isExpanded(index)) {
      expanded.append(index.data(role));
    }
  }
  set(m_Settings, "Widgets", indexSettingName(tv), expanded);
}

void WidgetSettings::restoreTreeExpandState(QTreeView* tv, int role) const
{
  if (auto expanded =
          getOptional<QVariantList>(m_Settings, "Widgets", indexSettingName(tv))) {
    tv->collapseAll();
    for (auto index : flatIndex(tv->model())) {
      if (expanded->contains(index.data(role))) {
        tv->expand(index);
      }
    }
  }
}

std::optional<QString> WidgetSettings::selectedProgram() const
{
  return getOptional<QString>(m_Settings, "Widgets", "selected_program");
}

void WidgetSettings::setSelectedProgram(const QString& title)
{
  set(m_Settings, "Widgets", "selected_program", title);
}

std::optional<int> WidgetSettings::index(const QComboBox* cb) const
{
  return getOptional<int>(m_Settings, "Widgets", indexSettingName(cb));
}

void WidgetSettings::saveIndex(const QComboBox* cb)
{
  set(m_Settings, "Widgets", indexSettingName(cb), cb->currentIndex());
}

void WidgetSettings::restoreIndex(QComboBox* cb, std::optional<int> def) const
{
  if (auto v = getOptional<int>(m_Settings, "Widgets", indexSettingName(cb), def)) {
    cb->setCurrentIndex(*v);
  }
}

std::optional<int> WidgetSettings::index(const QTabWidget* w) const
{
  return getOptional<int>(m_Settings, "Widgets", indexSettingName(w));
}

void WidgetSettings::saveIndex(const QTabWidget* w)
{
  set(m_Settings, "Widgets", indexSettingName(w), w->currentIndex());
}

void WidgetSettings::restoreIndex(QTabWidget* w, std::optional<int> def) const
{
  if (auto v = getOptional<int>(m_Settings, "Widgets", indexSettingName(w), def)) {
    w->setCurrentIndex(*v);
  }
}

std::optional<bool> WidgetSettings::checked(const QAbstractButton* w) const
{
  warnIfNotCheckable(w);
  return getOptional<bool>(m_Settings, "Widgets", checkedSettingName(w));
}

void WidgetSettings::saveChecked(const QAbstractButton* w)
{
  warnIfNotCheckable(w);
  set(m_Settings, "Widgets", checkedSettingName(w), w->isChecked());
}

void WidgetSettings::restoreChecked(QAbstractButton* w, std::optional<bool> def) const
{
  warnIfNotCheckable(w);

  if (auto v = getOptional<bool>(m_Settings, "Widgets", checkedSettingName(w), def)) {
    w->setChecked(*v);
  }
}

QuestionBoxMemory::Button WidgetSettings::questionButton(const QString& windowName,
                                                         const QString& filename) const
{
  const QString sectionName("DialogChoices");

  if (!filename.isEmpty()) {
    const auto fileSetting = windowName + "/" + filename;
    if (auto v = getOptional<int>(m_Settings, sectionName, fileSetting)) {
      return static_cast<QuestionBoxMemory::Button>(*v);
    }
  }

  if (auto v = getOptional<int>(m_Settings, sectionName, windowName)) {
    return static_cast<QuestionBoxMemory::Button>(*v);
  }

  return QuestionBoxMemory::NoButton;
}

void WidgetSettings::setQuestionWindowButton(const QString& windowName,
                                             QuestionBoxMemory::Button button)
{
  const QString sectionName("DialogChoices");

  if (button == QuestionBoxMemory::NoButton) {
    remove(m_Settings, sectionName, windowName);
  } else {
    set(m_Settings, sectionName, windowName, button);
  }
}

void WidgetSettings::setQuestionFileButton(const QString& windowName,
                                           const QString& filename,
                                           QuestionBoxMemory::Button button)
{
  const QString sectionName("DialogChoices");
  const QString settingName(windowName + "/" + filename);

  if (button == QuestionBoxMemory::NoButton) {
    remove(m_Settings, sectionName, settingName);
  } else {
    set(m_Settings, sectionName, settingName, button);
  }
}

void WidgetSettings::resetQuestionButtons()
{
  removeSection(m_Settings, "DialogChoices");
}

ColorSettings::ColorSettings(QSettings& s) : m_Settings(s) {}

QColor ColorSettings::modlistOverwrittenLoose() const
{
  return get<QColor>(m_Settings, "Settings", "overwrittenLooseFilesColor",
                     QColor(0, 255, 0, 64));
}

void ColorSettings::setModlistOverwrittenLoose(const QColor& c)
{
  set(m_Settings, "Settings", "overwrittenLooseFilesColor", c);
}

QColor ColorSettings::modlistOverwritingLoose() const
{
  return get<QColor>(m_Settings, "Settings", "overwritingLooseFilesColor",
                     QColor(255, 0, 0, 64));
}

void ColorSettings::setModlistOverwritingLoose(const QColor& c)
{
  set(m_Settings, "Settings", "overwritingLooseFilesColor", c);
}

QColor ColorSettings::modlistOverwrittenArchive() const
{
  return get<QColor>(m_Settings, "Settings", "overwrittenArchiveFilesColor",
                     QColor(0, 255, 255, 64));
}

void ColorSettings::setModlistOverwrittenArchive(const QColor& c)
{
  set(m_Settings, "Settings", "overwrittenArchiveFilesColor", c);
}

QColor ColorSettings::modlistOverwritingArchive() const
{
  return get<QColor>(m_Settings, "Settings", "overwritingArchiveFilesColor",
                     QColor(255, 0, 255, 64));
}

void ColorSettings::setModlistOverwritingArchive(const QColor& c)
{
  set(m_Settings, "Settings", "overwritingArchiveFilesColor", c);
}

QColor ColorSettings::modlistContainsPlugin() const
{
  return get<QColor>(m_Settings, "Settings", "containsPluginColor",
                     QColor(0, 0, 255, 64));
}

void ColorSettings::setModlistContainsPlugin(const QColor& c)
{
  set(m_Settings, "Settings", "containsPluginColor", c);
}

QColor ColorSettings::pluginListContained() const
{
  return get<QColor>(m_Settings, "Settings", "containedColor", QColor(0, 0, 255, 64));
}

void ColorSettings::setPluginListContained(const QColor& c)
{
  set(m_Settings, "Settings", "containedColor", c);
}

std::optional<QColor> ColorSettings::previousSeparatorColor() const
{
  const auto c = getOptional<QColor>(m_Settings, "General", "previousSeparatorColor");
  if (c && c->isValid()) {
    return c;
  }

  return {};
}

void ColorSettings::setPreviousSeparatorColor(const QColor& c) const
{
  set(m_Settings, "General", "previousSeparatorColor", c);
}

void ColorSettings::removePreviousSeparatorColor()
{
  remove(m_Settings, "General", "previousSeparatorColor");
}

ColorSettings::NewSeparatorColor ColorSettings::newSeparatorColor() const
{
  const int mode = get<int>(m_Settings, "Settings", "newSeparatorColor", 0);
  return mode >= 0 && mode <= static_cast<int>(NewSeparatorColor::None)
             ? static_cast<NewSeparatorColor>(mode)
             : NewSeparatorColor::Random;
}

void ColorSettings::setNewSeparatorColor(NewSeparatorColor mode)
{
  set(m_Settings, "Settings", "newSeparatorColor", static_cast<int>(mode));
}

bool ColorSettings::colorSeparatorScrollbar() const
{
  return get<bool>(m_Settings, "Settings", "colorSeparatorScrollbars", false);
}

void ColorSettings::setColorSeparatorScrollbar(bool b)
{
  set(m_Settings, "Settings", "colorSeparatorScrollbars", b);
}

QColor ColorSettings::idealTextColor(const QColor& rBackgroundColor)
{
  if (rBackgroundColor.alpha() < 50)
    return QColor(Qt::black);

  // "inverse' of luminance of the background
  int iLuminance = (rBackgroundColor.red() * 0.299) +
                   (rBackgroundColor.green() * 0.587) +
                   (rBackgroundColor.blue() * 0.114);
  return QColor(iLuminance >= 128 ? Qt::black : Qt::white);
}

PluginSettings::PluginSettings(QSettings& settings) : m_Settings(settings) {}

void PluginSettings::clearPlugins()
{
  m_Plugins.clear();
  m_PluginSettings.clear();
  m_PluginBlacklist.clear();

  m_PluginBlacklist = readBlacklist();
}

void PluginSettings::registerPlugin(IPlugin* plugin)
{
  m_Plugins.push_back(plugin);
  m_PluginSettings.insert(plugin->name(), QVariantMap());
  m_PluginDescriptions.insert(plugin->name(), QVariantMap());

  for (const PluginSetting& setting : plugin->settings()) {
    const QString settingName = plugin->name() + "/" + setting.key;

    QVariant temp = get<QVariant>(m_Settings, "Plugins", settingName, QVariant());

    // No previous enabled? Skip.
    if (setting.key == "enabled" && (!temp.isValid() || !temp.canConvert<bool>())) {
      continue;
    }

    if (!temp.isValid()) {
      temp = setting.defaultValue;
    } else if (!temp.convert(setting.defaultValue.type())) {
      log::warn("failed to interpret \"{}\" as correct type for \"{}\" in plugin "
                "\"{}\", using default",
                temp.toString(), setting.key, plugin->name());

      temp = setting.defaultValue;
    }

    m_PluginSettings[plugin->name()][setting.key] = temp;

    m_PluginDescriptions[plugin->name()][setting.key] =
        QString("%1 (default: %2)")
            .arg(setting.description)
            .arg(setting.defaultValue.toString());
  }

  // Handle previous "enabled" settings:
  if (m_PluginSettings[plugin->name()].contains("enabled")) {
    setPersistent(plugin->name(), "enabled",
                  m_PluginSettings[plugin->name()]["enabled"].toBool(), true);
    m_PluginSettings[plugin->name()].remove("enabled");
    m_PluginDescriptions[plugin->name()].remove("enabled");

    // We need to drop it manually in Settings since it is not possible to remove plugin
    // settings:
    remove(m_Settings, "Plugins", plugin->name() + "/enabled");
  }
}

void PluginSettings::unregisterPlugin(IPlugin* plugin)
{
  auto it = std::find(m_Plugins.begin(), m_Plugins.end(), plugin);
  if (it != m_Plugins.end()) {
    m_Plugins.erase(it);
  }
  m_PluginSettings.remove(plugin->name());
  m_PluginDescriptions.remove(plugin->name());
}

std::vector<MOBase::IPlugin*> PluginSettings::plugins() const
{
  return m_Plugins;
}

QVariant PluginSettings::setting(const QString& pluginName, const QString& key) const
{
  auto iterPlugin = m_PluginSettings.find(pluginName);
  if (iterPlugin == m_PluginSettings.end()) {
    return QVariant();
  }

  auto iterSetting = iterPlugin->find(key);
  if (iterSetting == iterPlugin->end()) {
    return QVariant();
  }

  return *iterSetting;
}

void PluginSettings::setSetting(const QString& pluginName, const QString& key,
                                const QVariant& value)
{
  auto iterPlugin = m_PluginSettings.find(pluginName);

  if (iterPlugin == m_PluginSettings.end()) {
    throw MyException(QObject::tr("attempt to store setting for unknown plugin \"%1\"")
                          .arg(pluginName));
  }

  QVariant oldValue = m_PluginSettings[pluginName][key];

  // store the new setting both in memory and in the ini
  m_PluginSettings[pluginName][key] = value;
  set(m_Settings, "Plugins", pluginName + "/" + key, value);

  // emit signal:
  emit pluginSettingChanged(pluginName, key, oldValue, value);
}

QVariantMap PluginSettings::settings(const QString& pluginName) const
{
  return m_PluginSettings[pluginName];
}

void PluginSettings::setSettings(const QString& pluginName, const QVariantMap& map)
{
  auto iterPlugin = m_PluginSettings.find(pluginName);

  if (iterPlugin == m_PluginSettings.end()) {
    throw MyException(QObject::tr("attempt to store setting for unknown plugin \"%1\"")
                          .arg(pluginName));
  }

  QVariantMap oldSettings      = m_PluginSettings[pluginName];
  m_PluginSettings[pluginName] = map;

  // Emit signals for settings that have been changed or added:
  for (auto& k : map.keys()) {
    // .value() return a default-constructed QVariant if k is not in oldSettings:
    QVariant oldValue = oldSettings.value(k);
    if (oldValue != map[k]) {
      emit pluginSettingChanged(pluginName, k, oldSettings.value(k), map[k]);
    }
  }

  // Emit signals for settings that have been removed:
  for (auto& k : oldSettings.keys()) {
    if (!map.contains(k)) {
      emit pluginSettingChanged(pluginName, k, oldSettings[k], QVariant());
    }
  }
}

QVariantMap PluginSettings::descriptions(const QString& pluginName) const
{
  return m_PluginDescriptions[pluginName];
}

QVariant PluginSettings::persistent(const QString& pluginName, const QString& key,
                                    const QVariant& def) const
{
  if (!m_PluginSettings.contains(pluginName)) {
    return def;
  }

  return get<QVariant>(m_Settings, "PluginPersistance", pluginName + "/" + key, def);
}

void PluginSettings::setPersistent(const QString& pluginName, const QString& key,
                                   const QVariant& value, bool sync)
{
  if (!m_PluginSettings.contains(pluginName)) {
    throw MyException(QObject::tr("attempt to store setting for unknown plugin \"%1\"")
                          .arg(pluginName));
  }

  set(m_Settings, "PluginPersistance", pluginName + "/" + key, value);

  if (sync) {
    m_Settings.sync();
  }
}

void PluginSettings::addBlacklist(const QString& fileName)
{
  m_PluginBlacklist.insert(fileName);
  writeBlacklist();
}

bool PluginSettings::blacklisted(const QString& fileName) const
{
  // Keep the original spelling in the settings even if an update changes it on disk.
  return std::any_of(m_PluginBlacklist.cbegin(), m_PluginBlacklist.cend(),
                     [&fileName](const QString& name) {
                       return name.compare(fileName, Qt::CaseInsensitive) == 0;
                     });
}

void PluginSettings::setBlacklist(const QStringList& pluginNames)
{
  m_PluginBlacklist.clear();

  for (const auto& name : pluginNames) {
    m_PluginBlacklist.insert(name);
  }
}

const QSet<QString>& PluginSettings::blacklist() const
{
  return m_PluginBlacklist;
}

void PluginSettings::save()
{
  for (auto iterPlugins = m_PluginSettings.begin();
       iterPlugins != m_PluginSettings.end(); ++iterPlugins) {
    for (auto iterSettings = iterPlugins->begin(); iterSettings != iterPlugins->end();
         ++iterSettings) {
      const auto key = iterPlugins.key() + "/" + iterSettings.key();
      set(m_Settings, "Plugins", key, iterSettings.value());
    }
  }

  writeBlacklist();
}

void PluginSettings::writeBlacklist()
{
  const auto current = readBlacklist();

  if (current.size() > m_PluginBlacklist.size()) {
    // Qt can't remove array elements, the section must be cleared
    removeSection(m_Settings, "pluginBlacklist");
  }

  ScopedWriteArray swa(m_Settings, "pluginBlacklist", m_PluginBlacklist.size());

  for (const QString& plugin : m_PluginBlacklist) {
    swa.next();
    swa.set("name", plugin);
  }
}

QSet<QString> PluginSettings::readBlacklist() const
{
  QSet<QString> set;

  ScopedReadArray sra(m_Settings, "pluginBlacklist");
  sra.for_each([&] {
    set.insert(sra.get<QString>("name"));
  });

  return set;
}

const QString PathSettings::BaseDirVariable = "%BASE_DIR%";

PathSettings::PathSettings(QSettings& settings) : m_Settings(settings) {}

std::map<QString, QString> PathSettings::recent() const
{
  std::map<QString, QString> map;

  ScopedReadArray sra(m_Settings, "recentDirectories");

  sra.for_each([&] {
    const QVariant name = sra.get<QVariant>("name");
    const QVariant dir  = sra.get<QVariant>("directory");

    if (name.isValid() && dir.isValid()) {
      map.emplace(name.toString(), dir.toString());
    }
  });

  return map;
}

void PathSettings::setRecent(const std::map<QString, QString>& map)
{
  const auto current = recent();

  if (current.size() > map.size()) {
    // Qt can't remove array elements, the section must be cleared
    removeSection(m_Settings, "recentDirectories");
  }

  ScopedWriteArray swa(m_Settings, "recentDirectories", map.size());

  for (auto&& p : map) {
    swa.next();

    swa.set("name", p.first);
    swa.set("directory", p.second);
  }
}

QString PathSettings::getConfigurablePath(const QString& key, const QString& def,
                                          bool resolve) const
{
  QString result = QDir::fromNativeSeparators(
      get<QString>(m_Settings, "Settings", key, makeDefaultPath(def)));

  if (resolve) {
    result = PathSettings::resolve(result, base());
  }

  return result;
}

void PathSettings::setConfigurablePath(const QString& key, const QString& path)
{
  if (path.isEmpty()) {
    remove(m_Settings, "Settings", key);
  } else {
    set(m_Settings, "Settings", key, path);
  }
}

QString PathSettings::resolve(const QString& path, const QString& baseDir)
{
  QString s = path;
  // as Windows' variables, whatever the case: "%base_dir%" taken literally was a
  // folder of that name beside the program's working folder
  s.replace(BaseDirVariable, baseDir, Qt::CaseInsensitive);
  return s;
}

QString PathSettings::makeDefaultPath(const QString dirName)
{
  return BaseDirVariable + "/" + dirName;
}

QString PathSettings::base() const
{
  const QString dataPath = QFileInfo(m_Settings.fileName()).dir().path();

  return QDir::fromNativeSeparators(
      get<QString>(m_Settings, "Settings", "base_directory", dataPath));
}

QString PathSettings::downloads(bool resolve) const
{
  return getConfigurablePath("download_directory", ToQString(AppConfig::downloadPath()),
                             resolve);
}

QString PathSettings::cache(bool resolve) const
{
  return getConfigurablePath("cache_directory", ToQString(AppConfig::cachePath()),
                             resolve);
}

QString PathSettings::mods(bool resolve) const
{
  return getConfigurablePath("mod_directory", ToQString(AppConfig::modsPath()),
                             resolve);
}

QString PathSettings::profiles(bool resolve) const
{
  return getConfigurablePath("profiles_directory", ToQString(AppConfig::profilesPath()),
                             resolve);
}

QString PathSettings::overwrite(bool resolve) const
{
  return getConfigurablePath("overwrite_directory",
                             ToQString(AppConfig::overwritePath()), resolve);
}

void PathSettings::setBase(const QString& path)
{
  if (path.isEmpty()) {
    remove(m_Settings, "Settings", "base_directory");
  } else {
    set(m_Settings, "Settings", "base_directory", path);
  }
}

void PathSettings::setDownloads(const QString& path)
{
  setConfigurablePath("download_directory", path);
}

void PathSettings::setMods(const QString& path)
{
  setConfigurablePath("mod_directory", path);
}

void PathSettings::setCache(const QString& path)
{
  setConfigurablePath("cache_directory", path);
}

void PathSettings::setProfiles(const QString& path)
{
  setConfigurablePath("profiles_directory", path);
}

void PathSettings::setOverwrite(const QString& path)
{
  setConfigurablePath("overwrite_directory", path);
}

NetworkSettings::NetworkSettings(QSettings& settings, bool globalInstance)
    : m_Settings(settings)
{
  if (globalInstance) {
    updateCustomBrowser();
  }
}

void NetworkSettings::updateCustomBrowser()
{
  if (useCustomBrowser()) {
    MOBase::shell::SetUrlHandler(customBrowserCommand());
  } else {
    MOBase::shell::SetUrlHandler("");
  }
}

bool NetworkSettings::offlineMode() const
{
  return get<bool>(m_Settings, "Settings", "offline_mode", false);
}

void NetworkSettings::setOfflineMode(bool b)
{
  set(m_Settings, "Settings", "offline_mode", b);
}

bool NetworkSettings::useProxy() const
{
  return get<bool>(m_Settings, "Settings", "use_proxy", false);
}

void NetworkSettings::setUseProxy(bool b)
{
  set(m_Settings, "Settings", "use_proxy", b);
}

void NetworkSettings::setDownloadSpeed(const QString& name, int bytesPerSecond)
{
  auto current = servers();

  for (auto& server : current) {
    if (server.name() == name) {
      server.addDownload(bytesPerSecond);
      updateServers(current);
      return;
    }
  }

  log::error("server '{}' not found while trying to add a download with bps {}", name,
             bytesPerSecond);
}

ServerList NetworkSettings::servers() const
{
  ServerList list;

  {
    ScopedReadArray sra(m_Settings, "Servers");

    sra.for_each([&] {
      ServerInfo::SpeedList lastDownloads;

      const auto lastDownloadsString = sra.get<QString>("lastDownloads", "");

      for (const auto& s : lastDownloadsString.split(" ")) {
        const auto bytesPerSecond = s.toInt();
        if (bytesPerSecond > 0) {
          lastDownloads.push_back(bytesPerSecond);
        }
      }

      ServerInfo server(
          sra.get<QString>("name", ""), sra.get<bool>("premium", false),
          QDate::fromString(sra.get<QString>("lastSeen", ""), Qt::ISODate),
          sra.get<int>("preferred", 0), lastDownloads);

      list.add(std::move(server));
    });
  }

  return list;
}

void NetworkSettings::updateServers(ServerList newServers)
{
  // clean up unavailable servers
  newServers.cleanup();

  const auto current = servers();

  if (current.size() > newServers.size()) {
    // Qt can't remove array elements, the section must be cleared
    removeSection(m_Settings, "Servers");
  }

  ScopedWriteArray swa(m_Settings, "Servers", newServers.size());

  for (const auto& server : newServers) {
    swa.next();

    swa.set("name", server.name());
    swa.set("premium", server.isPremium());
    swa.set("lastSeen", server.lastSeen().toString(Qt::ISODate));
    swa.set("preferred", server.preferred());

    QString lastDownloads;
    for (const auto& speed : server.lastDownloads()) {
      if (speed > 0) {
        lastDownloads += QString("%1 ").arg(speed);
      }
    }

    swa.set("lastDownloads", lastDownloads.trimmed());
  }
}

bool NetworkSettings::useCustomBrowser() const
{
  return get<bool>(m_Settings, "Settings", "use_custom_browser", false);
}

void NetworkSettings::setUseCustomBrowser(bool b)
{
  set(m_Settings, "Settings", "use_custom_browser", b);
  updateCustomBrowser();
}

QString NetworkSettings::customBrowserCommand() const
{
  return get<QString>(m_Settings, "Settings", "custom_browser", "");
}

void NetworkSettings::setCustomBrowserCommand(const QString& s)
{
  set(m_Settings, "Settings", "custom_browser", s);
  updateCustomBrowser();
}

void NetworkSettings::dump() const
{
  log::debug("servers:");

  for (const auto& server : servers()) {
    QString lastDownloads;
    for (auto speed : server.lastDownloads()) {
      lastDownloads += QString("%1 ").arg(speed);
    }

    log::debug("  . {} premium={} lastSeen={} preferred={} lastDownloads={}",
               server.name(), server.isPremium() ? "yes" : "no",
               server.lastSeen().toString(Qt::ISODate), server.preferred(),
               lastDownloads.trimmed());
  }
}

NexusSettings::NexusSettings(Settings& parent, QSettings& settings)
    : m_Parent(parent), m_Settings(settings)
{}

bool NexusSettings::endorsementIntegration() const
{
  return get<bool>(m_Settings, "Settings", "endorsement_integration", true);
}

void NexusSettings::setEndorsementIntegration(bool b) const
{
  set(m_Settings, "Settings", "endorsement_integration", b);
}

EndorsementState NexusSettings::endorsementState() const
{
  return endorsementStateFromString(
      get<QString>(m_Settings, "General", "revamped_endorse_state", ""));
}

void NexusSettings::setEndorsementState(EndorsementState s)
{
  const auto v = toString(s);

  if (v.isEmpty()) {
    remove(m_Settings, "General", "revamped_endorse_state");
  } else {
    set(m_Settings, "General", "revamped_endorse_state", v);
  }
}

bool NexusSettings::trackedIntegration() const
{
  return get<bool>(m_Settings, "Settings", "tracked_integration", true);
}

void NexusSettings::setTrackedIntegration(bool b) const
{
  set(m_Settings, "Settings", "tracked_integration", b);
}

bool NexusSettings::categoryMappings() const
{
  return get<bool>(m_Settings, "Settings", "category_mappings", true);
}

void NexusSettings::setCategoryMappings(bool b) const
{
  set(m_Settings, "Settings", "category_mappings", b);
}

bool NexusSettings::registerAsNXMHandler(bool force, QWidget* parent)
{
  const auto nxmPath = QCoreApplication::applicationDirPath() + "/" +
                       QString::fromStdWString(AppConfig::nxmHandlerExe());

  const auto executable = QCoreApplication::applicationFilePath();

  const auto* game = m_Parent.game().plugin();

  // MO2 Revamped: links carry the game's Nexus domain (e.g. eldenringnightreign),
  // which nxmhandler only maps to a short name for a few old games, so the
  // Nexus name is registered too
  QStringList names;
  auto addName = [&names](const QString& name) {
    if (!name.trimmed().isEmpty() && !names.contains(name.trimmed(), Qt::CaseInsensitive)) {
      names.append(name.trimmed());
    }
  };
  addName(game->gameShortName());
  addName(game->gameNexusName());
  for (const QString& altGame : game->validShortNames()) {
    addName(altGame);
  }

  if (mo2r::wine::nativeWine() && !qEnvironmentVariableIsEmpty("STEAM_COMPAT_DATA_PATH")) {
    auto& manager = InstanceManager::singleton();
    const auto instance = manager.currentInstance();
    QString error;
    if (instance && QFileInfo(instance->iniPath()) == QFileInfo(m_Parent.filename()) &&
        mo2r::wine::registerLinuxNxm({game->gameNexusName(), game->gameShortName()},
            instance->commandLineIdentifier(),
            instance->isPortable() ? QString() : manager.globalInstancesRootPath(),
            game->steamAPPId(), game->gameDirectory().absolutePath(), force, error)) {
      log::debug("Linux Nexus route saved for {}", game->gameNexusName());
      return true;
    }
    log::warn("Could not register Linux Nexus route for {}: {}", game->gameNexusName(), error);
    if (force) QMessageBox::critical(parent, QObject::tr("Nexus"),
        QObject::tr("Could not associate Linux Nexus links. %1").arg(error));
    return false;
  }

  QString mode       = force ? "forcereg" : "reg";
  QString parameters = mode + " " + names.join(",");
  parameters += " \"" + executable + "\"";

  const auto r = shell::Execute(nxmPath, parameters);

  if (!r.success()) {
    QMessageBox::critical(
        parent, QObject::tr("Failed"),
        QObject::tr("Failed to start the helper application: %1").arg(r.toString()));
    return false;
  }

  return true;
}

std::vector<std::chrono::seconds> NexusSettings::validationTimeouts() const
{
  using namespace std::chrono_literals;

  const auto s = get<QString>(m_Settings, "Settings", "validation_timeouts", "");

  const auto numbers = s.split(" ");
  std::vector<std::chrono::seconds> v;

  for (auto ns : numbers) {
    ns = ns.trimmed();
    if (ns.isEmpty())
      continue;

    bool ok      = false;
    const auto n = ns.toInt(&ok);

    if (!ok || n < 0 || n > 100) {
      log::error("bad validation_timeouts number '{}'", ns);
      continue;
    }

    v.push_back(std::chrono::seconds(n));
  }

  if (v.empty())
    v = {10s, 15s, 20s};

  return v;
}

void NexusSettings::dump() const
{
  const auto iniPath = InstanceManager::singleton().globalInstancesRootPath() + "/" +
                       QString::fromStdWString(AppConfig::nxmHandlerIni());

  if (!QFileInfo(iniPath).exists()) {
    log::debug("nxm ini not found at {}", iniPath);
    return;
  }

  QSettings s(iniPath, QSettings::IniFormat);
  if (const auto st = s.status(); st != QSettings::NoError) {
    log::debug("can't read nxm ini from {}", iniPath);
    return;
  }

  log::debug("nxmhandler settings:");

  QSettings handler("HKEY_CURRENT_USER\\Software\\Classes\\nxm\\",
                    QSettings::NativeFormat);
  log::debug(" . primary: {}", handler.value("shell/open/command/Default").toString());

  const auto noregister = getOptional<bool>(s, "General", "noregister");

  if (noregister) {
    log::debug(" . noregister: {}", *noregister);
  } else {
    log::debug(" . noregister: (not found)");
  }

  ScopedReadArray sra(s, "handlers");

  sra.for_each([&] {
    const auto games      = sra.get<QVariant>("games");
    const auto executable = sra.get<QVariant>("executable");
    const auto arguments  = sra.get<QVariant>("arguments");

    log::debug(" . handler:");
    log::debug("    . games:      {}", games.toString());
    log::debug("    . executable: {}", executable.toString());
    log::debug("    . arguments:  {}", arguments.toString());
  });
}

SteamSettings::SteamSettings(Settings& parent, QSettings& settings)
    : m_Parent(parent), m_Settings(settings)
{}

QString SteamSettings::appID() const
{
  return get<QString>(m_Settings, "Settings", "app_id",
                      m_Parent.game().plugin()->steamAPPId());
}

void SteamSettings::setAppID(const QString& id)
{
  if (id.isEmpty()) {
    remove(m_Settings, "Settings", "app_id");
  } else {
    set(m_Settings, "Settings", "app_id", id);
  }
}

bool SteamSettings::login(QString& username, QString& password) const
{
  username = get<QString>(m_Settings, "Settings", "steam_username", "");
  password = getWindowsCredential("steam_password");

  return !username.isEmpty() && !password.isEmpty();
}

void SteamSettings::setLogin(QString username, QString password)
{
  if (username == "") {
    remove(m_Settings, "Settings", "steam_username");
    password = "";
  } else {
    set(m_Settings, "Settings", "steam_username", username);
  }

  if (!setWindowsCredential("steam_password", password)) {
    const auto e = GetLastError();
    log::error("Storing or deleting password failed: {}", formatSystemMessage(e));
  }
}

InterfaceSettings::InterfaceSettings(QSettings& settings) : m_Settings(settings) {}

bool InterfaceSettings::lockGUI() const
{
  return get<bool>(m_Settings, "Settings", "lock_gui", true);
}

void InterfaceSettings::setLockGUI(bool b)
{
  set(m_Settings, "Settings", "lock_gui", b);
}

bool InterfaceSettings::animationsEnabled() const
{
  return get<bool>(m_Settings, "Settings", "animations", true);
}

void InterfaceSettings::setAnimationsEnabled(bool b)
{
  set(m_Settings, "Settings", "animations", b);
}

QString InterfaceSettings::animationLevel() const
{
  // animations turned off in an older version, which keeps only the on/off
  // value, stay off
  if (!animationsEnabled()) {
    return QStringLiteral("off");
  }
  if (auto v = getOptional<QString>(m_Settings, "Settings", "animation_level")) {
    return *v;
  }
  return QStringLiteral("standard");
}

void InterfaceSettings::setAnimationLevel(const QString& level)
{
  set(m_Settings, "Settings", "animation_level", level);
  setAnimationsEnabled(level.compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0);
}

std::optional<QString> InterfaceSettings::styleName() const
{
  return getOptional<QString>(m_Settings, "Settings", "style");
}

void InterfaceSettings::setStyleName(const QString& name)
{
  set(m_Settings, "Settings", "style", name);
}

bool InterfaceSettings::oledBackground() const
{
  return get<bool>(m_Settings, "Settings", "revamped_oled_background", false);
}

void InterfaceSettings::setOledBackground(bool b)
{
  set(m_Settings, "Settings", "revamped_oled_background", b);
}

bool InterfaceSettings::themeChoicePromptCompleted() const
{
  return get<bool>(m_Settings, "Settings",
                   "revamped_theme_choice_prompt_completed", false);
}

void InterfaceSettings::setThemeChoicePromptCompleted(bool completed)
{
  set(m_Settings, "Settings", "revamped_theme_choice_prompt_completed",
      completed);
}

bool InterfaceSettings::collapsibleSeparators(Qt::SortOrder order) const
{
  return get<bool>(m_Settings, "Settings",
                   order == Qt::AscendingOrder ? "collapsible_separators_asc"
                                               : "collapsible_separators_dsc",
                   true);
}

void InterfaceSettings::setCollapsibleSeparators(bool ascending, bool descending)
{
  set(m_Settings, "Settings", "collapsible_separators_asc", ascending);
  set(m_Settings, "Settings", "collapsible_separators_dsc", descending);
}

bool InterfaceSettings::collapsibleSeparatorsHighlightTo() const
{
  return get<bool>(m_Settings, "Settings", "collapsible_separators_conflicts_to", true);
}

void InterfaceSettings::setCollapsibleSeparatorsHighlightTo(bool b)
{
  set(m_Settings, "Settings", "collapsible_separators_conflicts_to", b);
}

bool InterfaceSettings::collapsibleSeparatorsHighlightFrom() const
{
  return get<bool>(m_Settings, "Settings", "collapsible_separators_conflicts_from",
                   true);
}

void InterfaceSettings::setCollapsibleSeparatorsHighlightFrom(bool b)
{
  set(m_Settings, "Settings", "collapsible_separators_conflicts_from", b);
}

bool InterfaceSettings::collapsibleSeparatorsIcons(int column) const
{
  return get<bool>(m_Settings, "Settings",
                   QString("collapsible_separators_icons_%1").arg(column), true);
}

void InterfaceSettings::setCollapsibleSeparatorsIcons(int column, bool show)
{
  set(m_Settings, "Settings", QString("collapsible_separators_icons_%1").arg(column),
      show);
}

bool InterfaceSettings::collapsibleSeparatorsPerProfile() const
{
  return get<bool>(m_Settings, "Settings", "collapsible_separators_per_profile", false);
}

void InterfaceSettings::setCollapsibleSeparatorsPerProfile(bool b)
{
  set(m_Settings, "Settings", "collapsible_separators_per_profile", b);
}

bool InterfaceSettings::saveFilters() const
{
  return get<bool>(m_Settings, "Settings", "save_filters", false);
}

void InterfaceSettings::setSaveFilters(bool b)
{
  set(m_Settings, "Settings", "save_filters", b);
}

bool InterfaceSettings::autoCollapseOnHover() const
{
  return get<bool>(m_Settings, "Settings", "auto_collapse_on_hover", false);
}

void InterfaceSettings::setAutoCollapseOnHover(bool b)
{
  set(m_Settings, "Settings", "auto_collapse_on_hover", b);
}

bool InterfaceSettings::checkUpdateAfterInstallation() const
{
  return get<bool>(m_Settings, "Settings", "autocheck_update_install", true);
}

void InterfaceSettings::setCheckUpdateAfterInstallation(bool b)
{
  set(m_Settings, "Settings", "autocheck_update_install", b);
}

bool InterfaceSettings::compactDownloads() const
{
  return get<bool>(m_Settings, "Settings", "compact_downloads", false);
}

void InterfaceSettings::setCompactDownloads(bool b)
{
  set(m_Settings, "Settings", "compact_downloads", b);
}

bool InterfaceSettings::metaDownloads() const
{
  return get<bool>(m_Settings, "Settings", "meta_downloads", false);
}

void InterfaceSettings::setMetaDownloads(bool b)
{
  set(m_Settings, "Settings", "meta_downloads", b);
}

bool InterfaceSettings::hideDownloadsAfterInstallation() const
{
  return get<bool>(m_Settings, "Settings", "autohide_downloads", false);
}

void InterfaceSettings::setHideDownloadsAfterInstallation(bool b)
{
  set(m_Settings, "Settings", "autohide_downloads", b);
}

bool InterfaceSettings::hideAPICounter() const
{
  return get<bool>(m_Settings, "Settings", "hide_api_counter", false);
}

void InterfaceSettings::setHideAPICounter(bool b)
{
  set(m_Settings, "Settings", "hide_api_counter", b);
}

bool InterfaceSettings::displayForeign() const
{
  return get<bool>(m_Settings, "Settings", "display_foreign", true);
}

void InterfaceSettings::setDisplayForeign(bool b)
{
  set(m_Settings, "Settings", "display_foreign", b);
}

QString InterfaceSettings::language()
{
  QString result = get<QString>(m_Settings, "Settings", "language", "");

  if (result.isEmpty()) {
    // A new instance has no language yet; keep the one the instance dialogs
    // were shown in instead of switching back to English.
    result = GlobalSettings::language();
  }

  if (result.isEmpty()) {
    // a first start follows Windows when MO2 is translated into its language
    result = GlobalSettings::systemLanguage();
  }

  // Accept BCP 47 tags written by older versions or edited by hand.
  result.replace('-', '_');

  return result;
}

void InterfaceSettings::setLanguage(const QString& name)
{
  set(m_Settings, "Settings", "language", name);
}

bool InterfaceSettings::showChangeGameConfirmation() const
{
  return get<bool>(m_Settings, "Settings", "show_change_game_confirmation", true);
}

void InterfaceSettings::setShowChangeGameConfirmation(bool b)
{
  set(m_Settings, "Settings", "show_change_game_confirmation", b);
}

bool InterfaceSettings::doubleClicksOpenPreviews() const
{
  return get<bool>(m_Settings, "Settings", "double_click_previews", true);
}

void InterfaceSettings::setDoubleClicksOpenPreviews(bool b)
{
  set(m_Settings, "Settings", "double_click_previews", b);
}

FilterWidget::Options InterfaceSettings::filterOptions() const
{
  FilterWidget::Options o;

  o.useRegex = get<bool>(m_Settings, "Settings", "filter_regex", false);
  o.regexCaseSensitive =
      get<bool>(m_Settings, "Settings", "regex_case_sensitive", false);
  o.regexExtended = get<bool>(m_Settings, "Settings", "regex_extended", false);
  o.scrollToSelection =
      get<bool>(m_Settings, "Settings", "filter_scroll_to_selection", false);

  return o;
}

void InterfaceSettings::setFilterOptions(const FilterWidget::Options& o)
{
  set(m_Settings, "Settings", "filter_regex", o.useRegex);
  set(m_Settings, "Settings", "regex_case_sensitive", o.regexCaseSensitive);
  set(m_Settings, "Settings", "regex_extended", o.regexExtended);
  set(m_Settings, "Settings", "filter_scroll_to_selection", o.scrollToSelection);
}

DiagnosticsSettings::DiagnosticsSettings(QSettings& settings) : m_Settings(settings) {}

log::Levels DiagnosticsSettings::logLevel() const
{
  return get<log::Levels>(m_Settings, "Settings", "log_level", log::Levels::Info);
}

void DiagnosticsSettings::setLogLevel(log::Levels level)
{
  set(m_Settings, "Settings", "log_level", level);
}

lootcli::LogLevels DiagnosticsSettings::lootLogLevel() const
{
  return get<lootcli::LogLevels>(m_Settings, "Settings", "loot_log_level",
                                 lootcli::LogLevels::Info);
}

void DiagnosticsSettings::setLootLogLevel(lootcli::LogLevels level)
{
  set(m_Settings, "Settings", "loot_log_level", level);
}

env::CoreDumpTypes DiagnosticsSettings::coreDumpType() const
{
  return get<env::CoreDumpTypes>(m_Settings, "Settings", "crash_dumps_type",
                                 env::CoreDumpTypes::Mini);
}

void DiagnosticsSettings::setCoreDumpType(env::CoreDumpTypes type)
{
  set(m_Settings, "Settings", "crash_dumps_type", type);
}

int DiagnosticsSettings::maxCoreDumps() const
{
  return get<int>(m_Settings, "Settings", "crash_dumps_max", 5);
}

void DiagnosticsSettings::setMaxCoreDumps(int n)
{
  set(m_Settings, "Settings", "crash_dumps_max", n);
}

std::chrono::seconds DiagnosticsSettings::spawnDelay() const
{
  return std::chrono::seconds(get<int>(m_Settings, "Settings", "spawn_delay", 0));
}

QString GlobalSettings::currentInstance()
{
  return settings().value("CurrentInstance", "").toString();
}

void GlobalSettings::setCurrentInstance(const QString& s)
{
  settings().setValue("CurrentInstance", s);
}

std::optional<QString> GlobalSettings::currentInstanceForInstallation(
    const QString& installationId)
{
  const QString key = "CurrentInstanceByInstallation/" + installationId;
  auto globalSettings = settings();

  if (!globalSettings.contains(key)) {
    return {};
  }

  return globalSettings.value(key).toString();
}

void GlobalSettings::setCurrentInstanceForInstallation(
    const QString& s, const QString& installationId)
{
  const QString key = "CurrentInstanceByInstallation/" + installationId;
  settings().setValue(key, s);
}

// where the global settings file is, without opening it
static QString globalSettingsPathFor(const QString& applicationDirectory)
{
  const QDir localDirectory(applicationDirectory);
  const QString isolatedMarker =
      localDirectory.filePath("eldenring-only.portable");
  if (QFileInfo::exists(isolatedMarker)) {
    return localDirectory.filePath("EldenRingOnly.ini");
  }

  // settings already kept beside the program stay there, also once its
  // portable instance is deleted; otherwise the groups, notes and last used
  // instances would be swapped for those in the user's AppData
  const bool portable =
      QFileInfo::exists(localDirectory.filePath("portable.txt")) ||
      QFileInfo::exists(localDirectory.filePath("ModOrganizer.ini")) ||
      QFileInfo::exists(localDirectory.filePath("MO2-Revamped-Global.ini"));
  const QString settingsDirectory = portable
      ? applicationDirectory
      : QDir(QStandardPaths::writableLocation(
                 QStandardPaths::GenericDataLocation))
            .filePath("MO2 Revamped");
  return QDir(settingsDirectory).filePath("MO2-Revamped-Global.ini");
}

// the folder the program is in, unless a test says another
static QString s_applicationDirectory;

static QStringList s_uiLanguages;

void GlobalSettings::setApplicationDirectory(const QString& directory)
{
  s_applicationDirectory = directory;
}

void GlobalSettings::setUiLanguages(const QStringList& languages)
{
  s_uiLanguages = languages;
}

static QString applicationDirectory()
{
  return s_applicationDirectory.isEmpty() ? QCoreApplication::applicationDirPath()
                                          : s_applicationDirectory;
}

static QString globalSettingsPath()
{
  return globalSettingsPathFor(applicationDirectory());
}

QSettings GlobalSettings::settings()
{
  const QString path = globalSettingsPath();
  QDir().mkpath(QFileInfo(path).absolutePath());
  return QSettings(path, QSettings::IniFormat);
}

QString GlobalSettings::directory()
{
  return QFileInfo(globalSettingsPath()).absolutePath();
}

QVariant Settings::instanceValue(const QString& iniKey, const QString& globalKey)
{
  QVariant value = m_Settings.value(iniKey);
  // New instance-only preferences have no legacy global key to migrate.
  if (globalKey.isEmpty()) {
    return value;
  }
  if (!value.isValid()) {
    const QVariant old = GlobalSettings::value(globalKey);
    if (old.isValid()) {
      m_Settings.setValue(iniKey, old);
      value = old;
    }
  }
  if (GlobalSettings::value(globalKey).isValid()) {
    GlobalSettings::remove(globalKey);
  }
  return value;
}

void Settings::setInstanceValue(const QString& iniKey, const QVariant& value)
{
  m_Settings.setValue(iniKey, value);
}

QVariant GlobalSettings::value(const QString& key, const QVariant& defaultValue)
{
  return settings().value(key, defaultValue);
}

void GlobalSettings::setValue(const QString& key, const QVariant& value)
{
  settings().setValue(key, value);
}

void GlobalSettings::remove(const QString& key)
{
  settings().remove(key);
}

// MO2 Revamped: the size of the whole interface, in percent of Windows' own
int GlobalSettings::interfaceScale()
{
  const int fallback = mo2r::wine::defaultScale(mo2r::wine::nativeWine());
  return normalizedInterfaceScale(value(QStringLiteral("interface_scale"), fallback).toInt());
}

void GlobalSettings::setInterfaceScale(int percent)
{
  setValue(QStringLiteral("interface_scale"), normalizedInterfaceScale(percent));
}

int GlobalSettings::normalizedInterfaceScale(int percent)
{
  for (int allowed : interfaceScales()) {
    if (allowed == percent) {
      return percent;
    }
  }
  return 100;
}

QList<int> GlobalSettings::interfaceScales()
{
  return {80, 90, 100, 110, 125};
}

int GlobalSettings::interfaceScaleBeforeApplication()
{
  // no QCoreApplication yet: its folder is the program's
  wchar_t buffer[32768] = {};
  const DWORD length = ::GetModuleFileNameW(nullptr, buffer, 32767);
  if (length == 0) {
    return 100;  // cov-exclude: GetModuleFileNameW(nullptr) for the running program doesn't fail
  }
  const QString program = QString::fromWCharArray(buffer, static_cast<int>(length));
  const QString path    = globalSettingsPathFor(s_applicationDirectory.isEmpty()
                                                    ? QFileInfo(program).absolutePath()
                                                    : s_applicationDirectory);
  const int fallback = mo2r::wine::defaultScale(mo2r::wine::nativeWine());
  if (!QFileInfo::exists(path)) {
    return fallback;
  }
  const QSettings file(path, QSettings::IniFormat);
  return normalizedInterfaceScale(file.value(QStringLiteral("interface_scale"), fallback).toInt());
}

bool GlobalSettings::greyscaleText()
{
  return value(QStringLiteral("greyscale_text"), false).toBool();
}

void GlobalSettings::setGreyscaleText(bool on)
{
  setValue(QStringLiteral("greyscale_text"), on);
}

bool GlobalSettings::noticeSoundOnly()
{
  return value(QStringLiteral("notice_sound_only"), false).toBool();
}

void GlobalSettings::setNoticeSoundOnly(bool on)
{
  setValue(QStringLiteral("notice_sound_only"), on);
}

bool GlobalSettings::developerMode()
{
  return value(QStringLiteral("developer_mode"), false).toBool();
}

void GlobalSettings::setDeveloperMode(bool on)
{
  if (on) {
    setValue(QStringLiteral("developer_mode"), true);
  } else {
    remove(QStringLiteral("developer_mode"));
  }
}

bool GlobalSettings::testerMode()
{
  return value(QStringLiteral("tester_mode"), false).toBool();
}

void GlobalSettings::setTesterMode(bool on)
{
  if (on) {
    setValue(QStringLiteral("tester_mode"), true);
  } else {
    remove(QStringLiteral("tester_mode"));
  }
}

namespace
{
QString instanceKey(const QString& section, const QString& identifier)
{
  // the portable instance in the Mod Organizer folder has no identifier
  return section + QStringLiteral("/") +
         (identifier.isEmpty()
              ? QStringLiteral("portable-root")
              : QString::fromLatin1(QUrl::toPercentEncoding(identifier)));
}
}  // namespace

QString GlobalSettings::instanceValue(const QString& section, const QString& identifier)
{
  return settings().value(instanceKey(section, identifier)).toString();
}

void GlobalSettings::setInstanceValue(const QString& section, const QString& identifier,
                                      const QString& value)
{
  if (value.trimmed().isEmpty()) {
    settings().remove(instanceKey(section, identifier));
  } else {
    settings().setValue(instanceKey(section, identifier), value.trimmed());
  }
}

QString GlobalSettings::lastMainWindowScreen()
{
  return settings().value("MainWindowScreen", QString()).toString();
}

void GlobalSettings::setLastMainWindowScreen(const QString& name)
{
  settings().setValue("MainWindowScreen", name);
}

bool GlobalSettings::hideCreateInstanceIntro()
{
  return settings().value("HideCreateInstanceIntro", false).toBool();
}

void GlobalSettings::setHideCreateInstanceIntro(bool b)
{
  settings().setValue("HideCreateInstanceIntro", b);
}

QString GlobalSettings::language()
{
  const QString language = settings().value("Language", QString()).toString();
  if (!language.isEmpty()) {
    return language;
  }

  // a new installation leaves the language picked in its setup: the first start
  // takes it as the choice, so it also outlasts the file
  QFile file(QDir(applicationDirectory()).filePath("setup-language.txt"));
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }
  const QString fromSetup = QString::fromLatin1(file.read(16)).trimmed();
  static const QRegularExpression valid("^[a-z]{2}(_[A-Z]{2})?$");
  if (!valid.match(fromSetup).hasMatch()) {
    return {};
  }
  setLanguage(fromSetup);
  return fromSetup;
}

void GlobalSettings::setLanguage(const QString& language)
{
  settings().setValue("Language", language);
}

QString GlobalSettings::systemLanguage()
{
  // QLocale::uiLanguages() returns BCP 47 tags such as "es-ES", while the
  // translation files are named "organizer_es" or "organizer_pt_BR", and
  // QTranslator only strips "_" suffixes: passing the tag on loaded nothing.
  // Look for the file of the full tag, of the language alone, and then of any
  // territory of that language.
  const QDir translations(applicationDirectory() + "/translations");
  // a language with no file of MO2's own has everything in Revamped's
  const QStringList prefixes = {
      QString::fromStdWString(AppConfig::translationPrefix()) + "_",
      QStringLiteral("revamped_")};
  for (const QString& tag :
       s_uiLanguages.isEmpty() ? QLocale::system().uiLanguages() : s_uiLanguages) {
    const QLocale locale(tag);
    if (locale.language() == QLocale::English) {
      break;
    }
    const QString name     = locale.name();  // "es_ES"
    const QString language = name.section('_', 0, 0);
    QStringList codes{name, language};
    if (locale.script() == QLocale::TraditionalHanScript) {
      codes.append(QStringLiteral("zh_TW"));  // Hong Kong and Macao read it too
    }
    for (const QString& code : codes) {
      for (const QString& prefix : prefixes) {
        if (translations.exists(prefix + code + ".qm")) {
          return code;
        }
      }
    }
    for (const QString& prefix : prefixes) {
      const QStringList variants = translations.entryList(
          {prefix + language + "_*.qm"}, QDir::Files, QDir::Name);
      if (!variants.isEmpty()) {
        return QFileInfo(variants.first()).completeBaseName().mid(prefix.size());
      }
    }
  }
  return QStringLiteral("en_US");
}

bool GlobalSettings::hideCategoryReminder()
{
  return settings().value("HideCategoryReminder", false).toBool();
}

void GlobalSettings::setHideCategoryReminder(bool b)
{
  settings().setValue("HideCategoryReminder", b);
}

bool GlobalSettings::hideAssignCategoriesQuestion()
{
  return settings().value("HideAssignCategoriesQuestion", false).toBool();
}

void GlobalSettings::setHideAssignCategoriesQuestion(bool b)
{
  settings().setValue("HideAssignCategoriesQuestion", b);
}

bool GlobalSettings::nexusApiKey(QString& apiKey)
{
  QString tempKey = getWindowsCredential("APIKEY");
  if (tempKey.isEmpty())
    return false;

  apiKey = tempKey;
  return true;
}

bool GlobalSettings::setNexusApiKey(const QString& apiKey)
{
  if (!setWindowsCredential("APIKEY", apiKey)) {
    const auto e = GetLastError();
    log::error("Storing API key failed: {}", formatSystemMessage(e));
    return false;
  }

  return true;
}

bool GlobalSettings::clearNexusApiKey()
{
  return setNexusApiKey("");
}

bool GlobalSettings::hasNexusApiKey()
{
  return !getWindowsCredential("APIKEY").isEmpty();
}

namespace
{

// MO2 Revamped: a value kept in Credential Manager as "<key>", "<key>_1",
// "<key>_2"... (a generic credential holds at most 1280 UTF-16 characters)
constexpr int MaxOAuthPieces = 8;

QString readCredentialPieces(const QString& key)
{
  QString value = getWindowsCredential(key);
  if (value.isEmpty()) {
    return {};
  }
  for (int i = 1; i < MaxOAuthPieces; ++i) {
    const QString piece = getWindowsCredential(QStringLiteral("%1_%2").arg(key).arg(i));
    if (piece.isEmpty()) {
      break;
    }
    value += piece;
  }
  return value;
}

bool writeCredentialPieces(const QString& key, const QString& value)
{
  const QStringList pieces = NexusOAuthCore::splitForCredential(value);
  if (pieces.size() > MaxOAuthPieces) {
    log::error("the Nexus sign-in's {} is too long to store", key);
    return false;
  }

  bool ok = true;
  for (int i = 0; i < MaxOAuthPieces; ++i) {
    const QString name = i == 0 ? key : QStringLiteral("%1_%2").arg(key).arg(i);
    // the pieces a longer value left are removed as well
    ok = setWindowsCredential(name, i < pieces.size() ? pieces[i] : QString()) && ok;
  }
  return ok;
}

const QString OAuthRefreshCredential = QStringLiteral("NexusOAuth_refresh");
const QString OAuthAccessCredential  = QStringLiteral("NexusOAuth_access");

}  // namespace

bool GlobalSettings::nexusOAuthTokens(QString& refreshToken, QString& access)
{
  const QString refresh = readCredentialPieces(OAuthRefreshCredential);
  if (refresh.isEmpty()) {
    return false;
  }
  refreshToken = refresh;
  access       = readCredentialPieces(OAuthAccessCredential);
  return true;
}

bool GlobalSettings::setNexusOAuthTokens(const QString& refreshToken,
                                         const QString& access)
{
  const bool refreshOk = writeCredentialPieces(OAuthRefreshCredential, refreshToken);
  const bool accessOk  = writeCredentialPieces(OAuthAccessCredential, access);
  if (!refreshOk || !accessOk) {
    // the values never go to the log
    log::error("Storing the Nexus sign-in failed");
    return false;
  }
  return true;
}

bool GlobalSettings::clearNexusOAuthTokens()
{
  return setNexusOAuthTokens({}, {});
}

bool GlobalSettings::hasNexusOAuthSession()
{
  if (QStringLiteral(MO2R_NEXUS_OAUTH_CLIENT_ID).isEmpty()) {
    return false;
  }
  return !getWindowsCredential(OAuthRefreshCredential).isEmpty();  // cov-exclude: MO2R_NEXUS_OAUTH_CLIENT_ID is empty until Nexus issues one, so the line before always returns
}

bool GlobalSettings::hasNexusCredentials()
{
  return hasNexusApiKey() || hasNexusOAuthSession();
}

void GlobalSettings::resetDialogs()
{
  setHideCreateInstanceIntro(false);
  setHideCategoryReminder(false);
  setHideAssignCategoriesQuestion(false);
}
