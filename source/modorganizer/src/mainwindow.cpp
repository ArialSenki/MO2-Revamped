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

#include "mainwindow.h"
#include "../../revamped/wine/qtstartup.h"
#include <QSaveFile>
#include "nolvus.h"
#include "eldenringsavesettings.h"
#include "fluenticons.h"
#include "menuutils.h"
#include "ui_mainwindow.h"

#include "aboutdialog.h"
#include "categories.h"
#include "categoriesdialog.h"
#include "datatab.h"
#include "downloadlist.h"
#include "downloadlistview.h"
#include "downloadstab.h"
#include "editexecutablesdialog.h"
#include "envshortcut.h"
#include "eventfilter.h"
#include "executableinfo.h"
#include "executableslist.h"
#include "filedialogmemory.h"
#include "fluentmotion.h"
#include "gameiconutils.h"
#include "filterlist.h"
#include "guessedvalue.h"
#include "imodinterface.h"
#include "installationmanager.h"
#include "instancemanager.h"
#include "instancemanagerdialog.h"
#include "iplugindiagnose.h"
#include "iplugingame.h"
#include "isavegame.h"
#include "isavegameinfowidget.h"
#include "listdialog.h"
#include "localsavegames.h"
#include "messagedialog.h"
#include "drophint.h"
#include "modinforegular.h"
#include "modlist.h"
#include "modlistcontextmenu.h"
#include "modlistviewactions.h"
#include "nexusinterface.h"
#include "nexuscategorygame.h"
#include "nxmaccessmanager.h"
#include "collectionbrowser.h"
#include "collectiondialog.h"
#include "wabbajackbrowser.h"
#include "wabbajackinstance.h"
#include "wabbajackdialog.h"
#include "organizercore.h"
#include "overwriteinfodialog.h"
#include "pluginlist.h"
#include "previewdialog.h"
#include "previewgenerator.h"
#include "problemsdialog.h"
#include "gamefilesdialog.h"
#include "profile.h"
#include "revampedprompts.h"
#include "revampedtheme.h"
#include "profilesdialog.h"
#include "report.h"
#include "savegameinfo.h"
#include "savestab.h"
#include "fluentdashboard.h"
#include "fluentstatusdelegate.h"
#include "fluentdialogs.h"
#include "revampedguide.h"
#include "scriptextendersetup.h"
#include "borderlesswindow.h"
#include <scriptextender.h>
#include "selectiondialog.h"
#include "serverinfo.h"
#include "settingsdialog.h"
#include "shared/appconfig.h"
#include "startupdiagnostics.h"
#include "spawn.h"
#include "statusbar.h"
#include "versioninfo.h"
#include <memory>
#include <bsainvalidation.h>
#include <dataarchives.h>
#include <safewritefile.h>
#include <scopeguard.h>
#include <taskprogressmanager.h>
#include <usvfs.h>
#include <utility.h>
#include <vector>

#include "directoryrefresher.h"
#include "shared/directoryentry.h"
#include "shared/fileentry.h"
#include "shared/filesorigin.h"
#include "shared/util.h"

#include <QAbstractItemDelegate>
#include <QAction>
#include <QApplication>
#include <QAbstractNativeEventFilter>
#include <QThread>
#include <QTextDocument>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QColor>
#include <QColorDialog>
#include <QCoreApplication>
#include <QCursor>
#include <QDebug>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDockWidget>
#include <QDropEvent>
#include <QEvent>
#include <QFIleIconProvider>
#include <QFileDialog>
#include <QFile>
#include <QFont>
#include <QFrame>
#include <QFontMetrics>
#include <QFuture>
#include <QGridLayout>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QIODevice>
#include <QIcon>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValueRef>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QModelIndex>
#include <QNetworkProxyFactory>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPixmap>
#include <QPoint>
#include <QProcess>
#include <QProgressDialog>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QRadioButton>
#include <QRect>
#include <QResizeEvent>
#include <QRectF>
#include <QScopedPointer>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSize>
#include <QSizePolicy>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTime>
#include <QScreen>
#include <QScrollBar>
#include <QTimer>
#include <QSaveFile>
#include <QDateTime>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <QLocale>
#include <QToolButton>
#include <QToolTip>
#include <QTranslator>
#include <QTreeWidget>
#include <QTreeView>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVariantAnimation>
#include <QVariantList>
#include <QVBoxLayout>
#include <QVersionNumber>
#include <QWebEngineProfile>
#include <QWhatsThis>
#include <QWidgetAction>

#include <QDebug>
#include <QtGlobal>

#ifndef Q_MOC_RUN
#include <boost/algorithm/string.hpp>
#include <boost/assign.hpp>
#include <boost/bind/bind.hpp>
#include <boost/range/adaptor/reversed.hpp>
#include <boost/thread.hpp>
#endif

#include <shlobj.h>
#include <dwmapi.h>

#include <exception>
#include <algorithm>
#include <iterator>
#include <functional>
#include <limits.h>
#include <map>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "gameplugins.h"

#ifdef TEST_MODELS
#include "modeltest.h"
#endif  // TEST_MODELS

#include "revampedversion.h"
#include "selfupdater.h"
#include "updatenoticedialog.h"
#include "usertheme.h"

#pragma warning(disable : 4428)

using namespace MOBase;
using namespace MOShared;

const QSize SmallToolbarSize(24, 24);
const QSize MediumToolbarSize(32, 32);
const QSize LargeToolbarSize(42, 36);

// Command bars use the smaller Windows 11 icon sizes. A size saved by an older
// version is mapped to them on startup.
static QSize toolbarIconSize(const QSize& saved)
{
  if (saved == QSize(16, 16) || saved == QSize(20, 20) || saved == QSize(28, 28)) {
    return saved;
  }
  if (saved.height() <= SmallToolbarSize.height()) {
    return {16, 16};
  }
  if (saved.height() <= MediumToolbarSize.height()) {
    return {20, 20};
  }
  return {28, 28};
}

// Scoped to Aetheris under Wine. Store the switch in this prefix's user
// registry, outside the game's portable profile and toolbar preferences.
static bool aetherisSession()
{
  static const bool active = mo2r::wine::nativeWine() &&
                             !qEnvironmentVariableIsEmpty("AETHERIS_SESSION");
  return active;
}

static QSettings aetherisPreferences()
{
  return QSettings(QSettings::NativeFormat, QSettings::UserScope,
                   QStringLiteral("Aetheris"), QStringLiteral("MO2Revamped"));
}

// Aetheris asks only for the free interval between the command groups.
// Publish physical client coordinates atomically, never titles or paths.
static void publishAetherisGap(QToolBar* bar)
{
  static const auto path = QDir::temp().filePath(QStringLiteral("aetheris-mo2-bar"));
  auto* window = bar->window();
  const auto scale = window->devicePixelRatioF();
  QRect area;
  for (auto* action : bar->actions()) {
    auto* widget = bar->widgetForAction(action);
    if (widget && widget->isVisible() &&
        widget->metaObject() == &QWidget::staticMetaObject &&
        widget->sizePolicy().horizontalPolicy() == QSizePolicy::MinimumExpanding) {
      area = QRect(widget->mapTo(window, QPoint()), widget->size());
      break;
    }
  }
  const int left = qRound(area.left() * scale);
  const int right = qRound((area.right() + 1) * scale);
  const auto data = QStringLiteral("%1 %2 %3 %4")
      .arg(qRound(window->width() * scale)).arg(left).arg(right)
      .arg(qRound(bar->height() * scale)).toLatin1();
  if (bar->property("aetherisGap").toByteArray() == data) {
    return;
  }
  QSaveFile file(path);
  if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit()) {
    if (!bar->property("aetherisGap").isValid()) {
      QObject::connect(bar, &QObject::destroyed, [] { QFile::remove(path); });
    }
    bar->setProperty("aetherisGap", data);
  }
}

static bool smallWineScreen(const QWidget* window)
{
  return mo2r::wine::nativeWine() && window->screen() &&
         window->screen()->availableGeometry().height() <= 800;
}

static bool wineGamingSession()
{
  static const bool gamescope =
      !qEnvironmentVariableIsEmpty("GAMESCOPE_WAYLAND_DISPLAY") ||
      !qEnvironmentVariableIsEmpty("GAMESCOPE_LIMITER_FILE") ||
      qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("gamescope", Qt::CaseInsensitive);
  return gamescope;
}

static bool compactWineDesktop(const QWidget* window)
{
  return smallWineScreen(window) && !wineGamingSession();
}

// On some X11 WMs Wine adds the invisible resize borders to the maximized
// size but anchors the frame at the work area origin. Fix the pending size
// in native pixels before the compositor sees it, preserving restore state.
class WineMaximizedFrame final : public QObject, public QAbstractNativeEventFilter
{
public:
  explicit WineMaximizedFrame(QWidget* window) : QObject(window), m_window(window)
  {
    qApp->installNativeEventFilter(this);
  }

  bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override
  {
    if (type != "windows_generic_MSG") {
      return false;
    }
    const auto* msg = static_cast<MSG*>(message);
    if (msg->message != WM_GETMINMAXINFO ||
        msg->hwnd != reinterpret_cast<HWND>(m_window->internalWinId()) ||
        m_window->isFullScreen() || !smallWineScreen(m_window)) {
      return false;
    }
    auto* limits = reinterpret_cast<MINMAXINFO*>(msg->lParam);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST), &info)) {
      const auto& work = info.rcWork;
      const LONG width = work.right - work.left, height = work.bottom - work.top;
      if (limits->ptMaxSize.x > width && limits->ptMaxSize.y > height) {
        limits->ptMaxSize = {width, height};
        limits->ptMaxPosition = {work.left - info.rcMonitor.left, work.top - info.rcMonitor.top};
      }
    }
    return false;
  }

private:
  QWidget* m_window;
};


static void fitWineBar(QToolBar* bar)
{
  if (bar->property("aetherisCenterPending").toBool()) {
    return;
  }
  bar->setProperty("aetherisCenterPending", true);
  QTimer::singleShot(0, bar, [bar] {
    // Hide labels when a half or quarter is narrow. Change only the
    // individual actions, leaving the user's saved toolbar mode intact.
    const auto preferred = bar->toolButtonStyle();
    const bool desktopControls = aetherisSession();
    if (preferred == Qt::ToolButtonTextBesideIcon ||
        preferred == Qt::ToolButtonTextOnly) {
      // Budget for the translated labels, pinned programs, the drag area
      // and the desktop controls. Keep the overflow menu reachable.
      int required = desktopControls ? 72 + 48 + (preferred == Qt::ToolButtonTextOnly ? 180 : 30)
                                     : (preferred == Qt::ToolButtonTextOnly ? 112 : 90);
      for (auto* action : bar->actions()) {
        auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
        if (!action->isVisible() || !button) {
          continue;
        }
        required += 26 + (button->menu() ? 18 : 0);
        if (preferred != Qt::ToolButtonTextOnly) {
          required += button->iconSize().width() + 6;
        }
        if (action->objectName() != "actionFluentMore") {
          required += button->fontMetrics().horizontalAdvance(button->text());
        }
      }
      const int available = bar->contentsRect().width();
      for (auto* action : bar->actions()) {
        auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
        if (!button || action->icon().isNull()) {
          continue;
        }
        const bool instance = action->objectName() == QStringLiteral("actionChange_Game");
        const bool right = action->objectName() == "actionEndorseBar" ||
                           action->objectName() == "actionNotifications";
        const bool icon = (action->objectName() == "actionFluentMore" &&
                           (desktopControls || available < required)) ||
                          (available < required && (instance || right)) ||
                          available < required - 180;
        const auto style = icon ? Qt::ToolButtonIconOnly : preferred;
        if (button->toolButtonStyle() != style) {
          button->setMinimumSize(0, 0);
          button->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
          button->setToolButtonStyle(style);
          const auto size = button->sizeHint();
          button->setFixedSize(size);
          button->setProperty("mo2RevampedToolbarButtonSize", size);
        }
      }
    }
    if (bar->property("aetherisCompact").toBool()) {
      for (auto* action : bar->actions()) {
        auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
        if (button && action->isVisible()) {
          const int top = (bar->height() - button->height()) / 2;
          if (top >= 0 && button->y() != top) {
            button->move(button->x(), top);
          }
        }
      }
    }
    if (aetherisSession()) {
      publishAetherisGap(bar);
    }
    bar->setProperty("aetherisCenterPending", false);
  });
}

static void setAetherisBar(QToolBar* bar, bool compact)
{
  bar->setProperty("aetherisCompact", compact);
  bar->setStyleSheet(compact ? QStringLiteral(
      "QToolBar#toolBar QToolButton { padding-top: 2px; padding-bottom: 2px; }")
                             : QString());
  if (!compact) {
    bar->setMinimumHeight(0);
    bar->setMaximumHeight(QWIDGETSIZE_MAX);
  }
}

QString UnmanagedModName()
{
  return QObject::tr("Base game");
}

bool runLoot(QWidget* parent, OrganizerCore& core, bool didUpdateMasterList);

namespace {

constexpr int kRevampedNexusModId = MO2R_NEXUS_MOD_ID;

// MO2 Revamped: Nexus doesn't let an author endorse their own mod (it answers
// 403, IS_OWN_MOD). Whether the signed-in account uploaded the MO2 Revamped
// page is asked at most once a day per account and kept in the global
// settings; for its author the endorse button doesn't show
const QString OwnListingUser    = QStringLiteral("revamped_listing/user");
const QString OwnListingIsOwn   = QStringLiteral("revamped_listing/own");
const QString OwnListingChecked = QStringLiteral("revamped_listing/checked");
int s_ownerCheckRequest         = -1;
// what waits for that check's answer or failure; dropped once the check ends,
// answered or not
QMetaObject::Connection s_ownerCheckAnswer, s_ownerCheckFailure;
// the endorsement request in flight (-1: none), and when the last press was:
// the button and menu wait for its answer, and a second press within a moment
// of the first is ignored
int s_endorseRequest = -1;
QElapsedTimer s_lastEndorsePress;

bool ownsRevampedListing()
{
  const auto user = NexusInterface::instance().getAPIUserAccount();
  return user.isValid() && !user.id().isEmpty() &&
         GlobalSettings::value(OwnListingUser).toString() == user.id() &&
         GlobalSettings::value(OwnListingIsOwn, false).toBool();
}

void rememberListingOwner(const QString& userId, bool own)
{
  GlobalSettings::setValue(OwnListingUser, userId);
  GlobalSettings::setValue(OwnListingIsOwn, own);
  GlobalSettings::setValue(OwnListingChecked, QDateTime::currentDateTimeUtc());
}

// the check of who uploaded the page is over: answered, failed or never sent.
// What waited for its answer goes too, or it would take the next check's
// answer for the account it was asked for
void endListingOwnerCheck()
{
  s_ownerCheckRequest = -1;
  QObject::disconnect(s_ownerCheckAnswer);
  QObject::disconnect(s_ownerCheckFailure);
}

// asks Nexus who uploaded the page unless this account was checked within a
// day; changed() runs once the answer is kept
void checkListingOwner(const APIUserAccount& user, QObject* context,
                       std::function<void()> changed)
{
  // a check still waits for its answer unless the window that waited went
  // (an earlier window, before a restart)
  const bool waiting = s_ownerCheckRequest >= 0 && s_ownerCheckAnswer;
  if (!user.isValid() || user.id().isEmpty() || waiting ||
      !Settings::instance().nexus().endorsementIntegration()) {
    return;
  }
  const QDateTime checked = GlobalSettings::value(OwnListingChecked).toDateTime();
  if (GlobalSettings::value(OwnListingUser).toString() == user.id() &&
      checked.isValid() && checked.secsTo(QDateTime::currentDateTimeUtc()) < 24 * 3600) {
    return;
  }

  auto& nexus        = NexusInterface::instance();
  s_ownerCheckAnswer = QObject::connect(
      &nexus, &NexusInterface::nxmApiV2Available, context,
      [user, changed](QVariant, QVariant result, int requestID) {
        if (requestID != s_ownerCheckRequest) {
          return;
        }
        endListingOwnerCheck();
        const QVariantMap mod      = result.toMap();
        const QVariantMap uploader = mod.value(QStringLiteral("user")).toMap();
        const bool own =
            uploader.value(QStringLiteral("member_id")).toString() == user.id() ||
            (!user.name().isEmpty() &&
             mod.value(QStringLiteral("uploaded_by")).toString().compare(
                 user.name(), Qt::CaseInsensitive) == 0);
        rememberListingOwner(user.id(), own);
        // the same answer says what this account decided about the page
        // (Endorsed, Abstained or Undecided): pressing Endorse again then
        // needs no request
        const QString status = mod.value(QStringLiteral("endorsement"))
                                   .toMap()
                                   .value(QStringLiteral("endorse_status"))
                                   .toString();
        if (!status.isEmpty()) {
          Settings::instance().nexus().setEndorsementState(
              endorsementStateFromString(status));
        }
        changed();
      });
  // MO2 Revamped: a request of this kind connects nothing for its failure; the
  // window heard of it only after another request of its own, and without one
  // no other account was asked about
  s_ownerCheckFailure = QObject::connect(
      &nexus, &NexusInterface::nxmRequestFailed, context,
      [context](QString, int, int, QVariant, int requestID, int,
                const QString& errorString) {
        if (requestID != s_ownerCheckRequest) {
          return;
        }
        // on the next turn: the window's own slot, when it is connected too,
        // still knows the request as this check's and shows nothing
        QTimer::singleShot(0, context, [requestID, errorString] {
          if (requestID == s_ownerCheckRequest) {
            endListingOwnerCheck();
            log::debug("couldn't ask Nexus who uploaded the MO2 Revamped page: {}",
                       errorString);
          }
        });
      });
  s_ownerCheckRequest = nexus.requestApiPath(
      QStringLiteral("/v1/games/%1/mods/%2.json")
          .arg(QStringLiteral(MO2R_NEXUS_DOMAIN))
          .arg(kRevampedNexusModId),
      QVariant(), QStringLiteral("listing"));
  if (s_ownerCheckRequest < 0) {
    endListingOwnerCheck();
  }
}

// MO2 Revamped: the game a Nexus answer about a domain concerns: the managed
// game or one it takes mods from (as downloads resolve it), else the first
// plugin with that domain; several games may share one (the GTA trilogy)
QString gameOfNexusDomain(const PluginContainer& plugins, const IPluginGame* managed,
                          const QString& domain)
{
  if (managed->gameNexusName().compare(domain, Qt::CaseInsensitive) == 0) {
    return managed->gameShortName();
  }
  const QStringList takesModsFrom = managed->validShortNames();
  QString first;
  for (IPluginGame* game : plugins.plugins<IPluginGame>()) {
    if (game->gameNexusName().compare(domain, Qt::CaseInsensitive) != 0) {
      continue;
    }
    if (takesModsFrom.contains(game->gameShortName(), Qt::CaseInsensitive)) {
      return game->gameShortName();
    }
    if (first.isEmpty()) {
      first = game->gameShortName();
    }
  }
  return first;
}

// QtWebEngineProcess.exe imports Qt6WebEngineCore.dll and the other Qt dlls in
// dlls/. A copy in MO's folder only finds them through the PATH set by
// addDllsToPath(), which Chromium's sandbox doesn't give the render process,
// so every page (Nexus Info, LOOT report) died with 0xC0000135, sometimes
// with a system error box. Releases ship the helper in dlls/, next to them,
// with a qt.conf that points it back at MO's folder for resources.
//
// Qt reads QTWEBENGINEPROCESS_PATH once, when the default profile creates the
// web engine; the variable is removed afterwards so the game and tools started
// by MO don't inherit it.
static bool s_webEnginePrepared = false;

class WebEngineProcessPath
{
public:
  WebEngineProcessPath()
  {
    const QString helper = QDir::toNativeSeparators(
        QCoreApplication::applicationDirPath() + "/dlls/QtWebEngineProcess.exe");

    // the wide CRT call keeps paths outside the ANSI code page intact
    m_set = !qEnvironmentVariableIsSet("QTWEBENGINEPROCESS_PATH") &&
            QFileInfo::exists(helper);
    if (m_set) {
      _wputenv_s(Name, helper.toStdWString().c_str());
    }
  }

  ~WebEngineProcessPath()
  {
    if (m_set) {
      _wputenv_s(Name, L"");
    }
  }

  WebEngineProcessPath(const WebEngineProcessPath&)            = delete;
  WebEngineProcessPath& operator=(const WebEngineProcessPath&) = delete;

private:
  static constexpr const wchar_t* Name = L"QTWEBENGINEPROCESS_PATH";
  bool m_set = false;
};

class LogDockControlButton final : public QToolButton
{
public:
  enum class Glyph
  {
    Close,
    Float
  };

  explicit LogDockControlButton(Glyph glyph, QWidget* parent = nullptr)
      : QToolButton(parent), m_Glyph(glyph)
  {
    setObjectName(glyph == Glyph::Close
                      ? QStringLiteral("logDockCloseButton")
                      : QStringLiteral("logDockFloatButton"));
    setFixedSize(24, 24);
    setAutoRaise(false);
    // reachable with Tab and pressed with Space, like any other button
    setFocusPolicy(Qt::TabFocus);
    setMouseTracking(true);
  }

  void setFloating(bool floating)
  {
    if (m_Floating == floating) {
      return;
    }

    m_Floating = floating;
    update();
  }

protected:
  void paintEvent(QPaintEvent*) override
  {
    // Keep the theme's button background, but draw the focus ring only once.
    QStyleOptionToolButton option;
    initStyleOption(&option);
    option.state.setFlag(QStyle::State_HasFocus, false);
    QPainter painter(this);
    style()->drawComplexControl(QStyle::CC_ToolButton, &option, &painter, this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor accent = palette().color(QPalette::ButtonText);
    if (underMouse() || isDown()) {
      // Fluent's subtle fill: the glyph's own color, faint, so it follows the
      // theme
      QColor fill = accent;
      fill.setAlpha(isDown() ? 42 : 22);
      QColor outline = accent;
      outline.setAlpha(isDown() ? 105 : 25);
      if (hasFocus()) {
        painter.setPen(Qt::NoPen);
      } else {
        painter.setPen(QPen(outline, 0.9));
      }
      painter.setBrush(fill);
      painter.drawEllipse(QRectF(rect()).adjusted(3.0, 3.0, -3.0, -3.0));
    }
    if (hasFocus()) {
      // the accent and thick enough to find at a glance while tabbing
      painter.setPen(QPen(FluentIcons::color(FluentIcons::Tone::Accent), 2.0));
      painter.setBrush(Qt::NoBrush);
      painter.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
    }

    QPen pen(accent);
    pen.setWidthF(1.65);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    const qreal centerX = width() / 2.0;
    const qreal centerY = height() / 2.0;
    painter.translate(centerX, centerY);
    painter.scale(0.82, 0.82);
    painter.translate(-centerX, -centerY);
    if (m_Glyph == Glyph::Close) {
      painter.drawLine(QPointF(centerX - 4.0, centerY - 4.0),
                       QPointF(centerX + 4.0, centerY + 4.0));
      painter.drawLine(QPointF(centerX + 4.0, centerY - 4.0),
                       QPointF(centerX - 4.0, centerY + 4.0));
      return;
    }

    // Centre the combined outlines, including the arrow, in glyph coordinates
    // before device scaling. Keep the title lines on fractional coordinates.
    const auto windowGlyph = [&](const QRectF& bounds, qreal radius, qreal offset) {
      painter.drawRoundedRect(bounds, radius, radius);
      painter.drawLine(bounds.topLeft() + QPointF(1.0, offset),
                       bounds.topRight() + QPointF(-1.0, offset));
    };
    if (m_Floating) {
      painter.translate(0.0, -0.5);  // y spans -7 .. 8
      windowGlyph(QRectF(centerX - 1.0, centerY - 7.0, 8.0, 7.5), 1.3, 2.4);
      windowGlyph(QRectF(centerX - 7.0, centerY - 1.5, 12.0, 9.5), 1.5, 2.8);
    } else {
      painter.translate(0.5, -1.75);  // x spans -7 .. 6, y spans -4 .. 7.5
      windowGlyph(QRectF(centerX - 7.0, centerY - 2.5, 12.0, 10.0), 1.5, 2.8);
      painter.drawLine(QPointF(centerX - 1.0, centerY + 3.0),
                       QPointF(centerX + 6.0, centerY - 4.0));
      painter.drawLine(QPointF(centerX + 2.5, centerY - 4.0),
                       QPointF(centerX + 6.0, centerY - 4.0));
      painter.drawLine(QPointF(centerX + 6.0, centerY - 4.0),
                       QPointF(centerX + 6.0, centerY - 0.5));
    }
  }

private:
  Glyph m_Glyph;
  bool m_Floating = false;
};

// Fluent v4 expander row for the log: a chevron, the title, and the latest
// message; clicking the row folds the log list away with an animation.
class LogDockTitleBar final : public QWidget
{
public:
  explicit LogDockTitleBar(QDockWidget* dock)
      : QWidget(dock), m_Dock(dock), m_Title(new QLabel(dock->windowTitle(), this)),
        m_Summary(new QLabel(this)), m_Chevron(new QToolButton(this)),
        m_FloatButton(new LogDockControlButton(
            LogDockControlButton::Glyph::Float, this)),
        m_Animation(FluentMotion::createAnimation(this)),
        m_Foldable(true)
  {
    // Keep at least one line when open, without forcing a tall initial
    // window before the saved collapsed state is restored.
    if (smallWineScreen(dock)) {
      m_ExpandedMinimum = 64;
    }
    setObjectName(QStringLiteral("logDockTitleBar"));
    setAttribute(Qt::WA_StyledBackground, true);
    // folding resizes the dock vertically: on a side it would do nothing yet be
    // saved as folded, so the log docks at the bottom (or floats)
    dock->setAllowedAreas(Qt::BottomDockWidgetArea);
    // MO2 Revamped: it floats with the float button (or a double-click) into
    // a window of its own; dragging the row folds it rather than tearing it
    // out as a frameless strip
    dock->setFeatures(dock->features() & ~QDockWidget::DockWidgetMovable);
    if (m_Foldable) {
      setCursor(Qt::PointingHandCursor);
    }

    m_Title->setObjectName(QStringLiteral("logDockTitleLabel"));
    m_Title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_Title->setContentsMargins(0, 0, 0, 0);
    m_Title->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_Summary->setObjectName(QStringLiteral("logDockSummaryLabel"));
    m_Summary->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    // log lines are never markup: "<data>" in one must show as written
    m_Summary->setTextFormat(Qt::PlainText);
    m_Summary->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_Summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    QFont glyphs;
    glyphs.setFamilies({QStringLiteral("Segoe Fluent Icons"),
                        QStringLiteral("Segoe MDL2 Assets")});
    glyphs.setPointSize(8);
    m_Chevron->setObjectName(QStringLiteral("logDockExpandButton"));
    m_Chevron->setFont(glyphs);
    m_Chevron->setFixedSize(24, 24);
    m_Chevron->setFocusPolicy(Qt::TabFocus);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 0, 8, 0);
    layout->setSpacing(6);
    layout->addWidget(m_Chevron, 0, Qt::AlignVCenter);
    layout->addWidget(m_Title, 0);
    layout->addWidget(m_Summary, 1);
    layout->addWidget(m_FloatButton, 0, Qt::AlignVCenter);

    // floating, the window's title bar says "Log" and the list is open: the
    // row names the list's columns instead, over the columns themselves
    for (QLabel** heading : {&m_TimeHeading, &m_MessageHeading}) {
      *heading = new QLabel(this);
      (*heading)->setObjectName(QStringLiteral("logDockColumnLabel"));
      (*heading)->setAttribute(Qt::WA_TransparentForMouseEvents, true);
      (*heading)->hide();
    }
    if (auto* list = logList()) {
      m_List     = list;
      m_Viewport = list->viewport();
      connect(list->header(), &QHeaderView::sectionResized, this,
              [this] { placeHeadings(); });
      connect(list->horizontalScrollBar(), &QScrollBar::valueChanged, this,
              [this] { placeHeadings(); });
      m_Viewport->installEventFilter(this);
    }
    m_Chevron->setVisible(m_Foldable);
    m_Summary->setVisible(m_Foldable);

    connect(m_Chevron, &QToolButton::clicked, this, [this] {
      setExpanded(!m_Expanded);
    });

    connect(m_Animation, &QVariantAnimation::valueChanged, this, [this](auto&& v) {
      if (auto* mw = qobject_cast<QMainWindow*>(m_Dock->parentWidget())) {
        mw->resizeDocks({m_Dock}, {v.toInt()}, Qt::Vertical);
      }
    });

    // the log list stays visible at zero height while folded; hiding it would
    // shrink the dock horizontally as well
    connect(m_Animation, &QVariantAnimation::finished, this, [this] {
      if (m_Expanded) {
        relaxContentMinimum(false);
        m_Dock->setMinimumHeight(m_ExpandedMinimum);
      }
    });

    // a burst of lines updates the summary once
    m_SummaryTimer.setSingleShot(true);
    m_SummaryTimer.setInterval(40);
    connect(&m_SummaryTimer, &QTimer::timeout, this, [this] { updateSummary(); });
    connect(&LogModel::instance(), &QAbstractItemModel::rowsInserted, this,
            [this] {
              if (!m_SummaryTimer.isActive()) {
                m_SummaryTimer.start();
              }
            });
    // Clear all resets the log at once, which inserts nothing
    connect(&LogModel::instance(), &QAbstractItemModel::modelReset, this,
            [this] { updateSummary(); });

    updateChevron();
    updateSummary();

    auto* closeButton =
        new LogDockControlButton(LogDockControlButton::Glyph::Close, this);
    m_CloseButton = closeButton;
    layout->addWidget(closeButton, 0, Qt::AlignVCenter);

    retranslate();

    connect(closeButton, &QToolButton::clicked, dock,
            [dock] { dock->hide(); });
    connect(m_FloatButton, &QToolButton::clicked, this, [this] { toggleFloating(); });
    connect(dock, &QDockWidget::windowTitleChanged, this, [this](const QString& title) {
      m_Title->setText(title);
      updateSummary();
    });
    // a log closed while folded folds once it is shown again
    connect(dock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
      if (visible && m_FoldWhenShown) {
        m_FoldWhenShown = false;
        QTimer::singleShot(0, this, [this] { setExpanded(false); });
      }
    });
    connect(dock, &QDockWidget::topLevelChanged, this, [this](bool floating) {
      markFloating(floating);
      updateFloatControl(floating);
      if (floating) {
        // shown: the user floated it now; hidden: Qt restores it floating at
        // start, at the place it was left
        const bool byUser = !m_Dock->isHidden();
        // the docked height and fold come back when it docks again (the
        // float button notes them; a log floating at start never had them)
        if (!byUser) {
          m_DockedHeight      = 0;
          m_FoldedBeforeFloat = false;
        } else if (!m_PlaceFloating) {
          m_FoldedBeforeFloat = !m_Expanded;
          m_DockedHeight      = m_Expanded ? m_Dock->height() : m_ExpandedHeight;
        }
        m_PlaceFloating = false;
        // a folded log that leaves the window opens again; a floating
        // window only one row tall would hide the list
        unfoldNow();
        makeFloatingWindow(byUser);
        QTimer::singleShot(0, m_Dock, [this] { keepFloatingOnScreen(); });
      } else {
        // docked, a window state left from a maximized float would come back
        // the next time it floats
        if (m_Dock->windowState() & Qt::WindowMaximized) {
          m_Dock->setWindowState(m_Dock->windowState() & ~Qt::WindowMaximized);  // cov-exclude: Qt drops the maximized state itself before it reports the dock docked
        }
        // after the main window has laid the dock out again
        QTimer::singleShot(0, this, [this] { restoreDockedSize(); });
      }
    });
    markFloating(dock->isFloating());
    updateFloatControl(dock->isFloating());
  }

  // the folded state is remembered between sessions (see MainWindow)
  bool isExpanded() const { return m_Expanded; }
  std::function<void(bool)> expandedChanged;

  // the height the log opens to, remembered while it is folded
  int expandedHeight() const { return m_ExpandedHeight; }

  // folds the log as it was left, opening later to the height it had then; a
  // hidden log (closed last time) folds once it is shown
  void foldAtStart(int expandedHeight)
  {
    if (expandedHeight > sizeHint().height()) {
      m_ExpandedHeight = qMax(expandedHeight, m_ExpandedMinimum);
      // kept for the fold below; a floating log doesn't fold, so it would be
      // left over for a later fold of the docked log
      m_KeepHeight = !m_Dock->isFloating();
    }
    if (m_Dock->isFloating()) {
      return;
    }
    if (m_Dock->isVisible()) {
      setExpanded(false);
    } else {
      m_FoldWhenShown = true;
    }
  }

  // the floating log is maximized, kept between sessions too
  bool floatMaximized() const { return m_Dock->isFloating() && m_Dock->isMaximized(); }

  // where Windows keeps the floating log's window when it is not maximized,
  // in the screen's own pixels: Qt places a window it restores floating by
  // its frame at the place of the window itself, so a place in Qt's terms
  // comes back a little smaller and further down each session
  QString floatPlacement() const
  {
#ifdef Q_OS_WIN
    if (m_Dock->isFloating() && m_Dock->testAttribute(Qt::WA_WState_Created)) {
      WINDOWPLACEMENT placement{};
      placement.length = sizeof(placement);
      if (GetWindowPlacement(reinterpret_cast<HWND>(m_Dock->winId()), &placement)) {
        const RECT& r = placement.rcNormalPosition;
        if (r.right > r.left && r.bottom > r.top) {
          return QStringLiteral("%1 %2 %3 %4").arg(r.left).arg(r.top).arg(r.right).arg(r.bottom);
        }
      }
    }
#endif
    return {};
  }
  void setFloatPlacement(const QString& placement) { m_FloatPlacement = placement; }

  // a log left floating and open last time: Qt restores it floating, but
  // hidden once it is a window of its own (see makeFloatingWindow()). Left
  // maximized, Qt kept the whole screen as its place: it opens maximized
  // again, over its own place, which restoring it goes back to
  void showFloating(bool maximized)
  {
    if (!m_Dock->isFloating()) {
      return;
    }
    m_Dock->show();
#ifdef Q_OS_WIN
    // its window frame was set while it was hidden: Windows applies it once
    // told (see makeFloatingWindow()), before the window is placed inside it
    SetWindowPos(reinterpret_cast<HWND>(m_Dock->winId()), nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                     SWP_NOACTIVATE);
#endif
    bool placed = false;
#ifdef Q_OS_WIN
    // where Windows had the window last session (see floatPlacement())
    const QStringList corners = m_FloatPlacement.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    m_FloatPlacement.clear();
    if (corners.size() == 4) {
      const HWND handle = reinterpret_cast<HWND>(m_Dock->winId());
      WINDOWPLACEMENT placement{};
      placement.length = sizeof(placement);
      if (GetWindowPlacement(handle, &placement)) {
        placement.rcNormalPosition = {corners[0].toInt(), corners[1].toInt(),
                                      corners[2].toInt(), corners[3].toInt()};
        placement.showCmd = SW_SHOWNOACTIVATE;
        placement.flags   = 0;
        // Windows' normal place is never a maximized one
        placed = SetWindowPlacement(handle, &placement) != FALSE;
      }
    }
#endif
    // no place kept (older versions also left a maximized log at the whole
    // screen): its usual place
    if (!placed) {
      placeFloating();
    }
    matchFloatingTitleBar();
    QTimer::singleShot(0, m_Dock, [this, maximized] {
      matchFloatingTitleBar();
      keepFloatingOnScreen();
      if (maximized) {
        m_Dock->showMaximized();
      }
    });
  }

  // the native title bar of the floating log follows a theme change
  void themeChanged()
  {
    if (m_Dock->isFloating()) {
      matchFloatingTitleBar();
    }
  }

  QSize sizeHint() const override { return QSize(180, 34); }
  QSize minimumSizeHint() const override { return QSize(82, 34); }

  void setExpanded(bool expanded)
  {
    if (!m_Foldable || expanded == m_Expanded || m_Dock->isFloating()) {
      return;
    }

    m_Expanded            = expanded;
    const int titleHeight = sizeHint().height();
    if (!expanded) {
      // the height it was open at, unless it was just restored from the
      // settings (the dock itself comes back at its folded height)
      if (m_KeepHeight) {
        m_KeepHeight = false;
      } else if (m_Animation->state() != QAbstractAnimation::Running) {
        // folded again while it was still opening: the height it was opening
        // to stays
        m_ExpandedHeight = qMax(m_Dock->height(), m_ExpandedMinimum);
      }
    }
    if (expandedChanged) {
      expandedChanged(expanded);
    }

    // the log list and the dock carry minimum heights that would stop the
    // panel from folding; lift them while the panel moves
    relaxContentMinimum(true);
    m_Dock->setMinimumHeight(titleHeight);

    if (expanded) {
      FluentMotion::start(m_Animation, titleHeight, m_ExpandedHeight,
                          FluentMotion::Normal);
    } else {
      FluentMotion::start(m_Animation, m_Dock->height(), titleHeight,
                          FluentMotion::Normal);
    }

    setListFocusable(expanded);
    updateChevron();
  }

protected:
  void changeEvent(QEvent* e) override
  {
    // built before the window's language is set, and it can change later too
    if (e->type() == QEvent::LanguageChange && m_CloseButton != nullptr) {
      retranslate();
    }
    // new font metrics: the summary is elided again
    if ((e->type() == QEvent::StyleChange || e->type() == QEvent::FontChange) &&
        !m_SummaryTimer.isActive()) {
      m_SummaryTimer.start();
    }
    QWidget::changeEvent(e);
  }

  void mousePressEvent(QMouseEvent* e) override
  {
    m_PressPosition = e->position().toPoint();
    m_PressFloating = m_Dock->isFloating();
    QWidget::mousePressEvent(e);
  }

  void mouseReleaseEvent(QMouseEvent* e) override
  {
    // the whole row toggles, like a Windows 11 expander; the buttons on the
    // right handle their own clicks, and dragging the row moves the dock
    const QPoint moved = e->position().toPoint() - m_PressPosition;
    if (m_Foldable && e->button() == Qt::LeftButton && moved.manhattanLength() < 4) {
      // a double-click that docked the log ends here: it was not a click on
      // the row
      if (m_PressFloating != m_Dock->isFloating()) {
        m_SkipRelease = false;
      } else if (m_SkipRelease) {
        m_SkipRelease = false;
      } else {
        setExpanded(!m_Expanded);
      }
    }

    QWidget::mouseReleaseEvent(e);
  }

  void mouseDoubleClickEvent(QMouseEvent* e) override
  {
    // QDockWidget floats on a title bar double-click; the expander row already
    // toggled on the first click, so a double-click counts as that one click
    // (the float button floats the log)
    // a floating log can't fold: a double-click docks it, as in any window
    if (m_Foldable && !m_Dock->isFloating()) {
      m_SkipRelease = e->button() == Qt::LeftButton;
      e->accept();
      return;
    }

    QWidget::mouseDoubleClickEvent(e);
  }

  void resizeEvent(QResizeEvent* e) override
  {
    QWidget::resizeEvent(e);
    updateSummary();
    placeHeadings();
  }

  bool eventFilter(QObject* watched, QEvent* e) override
  {
    // by the pointer only: when the window closes the list goes before this
    // row, and asking it (or the dock) for anything then would crash
    if ((e->type() == QEvent::Resize || e->type() == QEvent::Move) &&
        watched == m_Viewport.data()) {
      placeHeadings();
    }
    return QWidget::eventFilter(watched, e);
  }

private:
  // the theme squares the log's corners and fills it while it is a window of
  // its own (Windows draws that window's frame and corners), and rounds it
  // docked in the main window
  void markFloating(bool floating)
  {
    if (m_Dock->property("fluentFloating").toBool() == floating) {
      return;
    }
    m_Dock->setProperty("fluentFloating", floating);
    const auto repolish = [](QWidget* widget) {
      widget->style()->unpolish(widget);
      widget->style()->polish(widget);
      widget->update();
    };
    repolish(m_Dock);
    for (QWidget* child : m_Dock->findChildren<QWidget*>()) {
      repolish(child);
    }
  }

  void toggleFloating()
  {
    if (m_Dock->isFloating()) {
      m_Dock->setFloating(false);
      return;
    }

    // what it docks back to
    m_FoldedBeforeFloat = !m_Expanded;
    m_DockedHeight      = m_Expanded ? m_Dock->height() : m_ExpandedHeight;
    m_PlaceFloating     = true;
    m_Dock->setFloating(true);
  }

  // Qt floats a dock with a custom title bar as a frameless strip: no border,
  // shadow or resizing, laid over the window where it was docked. The log
  // becomes a window of the main window's own instead, with Windows' frame;
  // setFloating(false) gives the dock back its usual flags when it docks
  void makeFloatingWindow(bool place)
  {
    // new window flags leave a widget hidden; a log restored floating at start
    // is hidden here already and is shown by showFloating()
    const bool shown     = !m_Dock->isHidden();
    const QRect geometry = m_Dock->geometry();
    m_Dock->setWindowFlags(Qt::Window | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                           Qt::WindowSystemMenuHint | Qt::WindowMaximizeButtonHint |
                           Qt::WindowCloseButtonHint);
    // docked, the main window's surface is behind the log; as a window it
    // paints the theme's background itself
    m_Dock->setAttribute(Qt::WA_StyledBackground, true);
    // shown first: the geometry is for the window inside its new frame
    if (shown) {
      m_Dock->show();
#ifdef Q_OS_WIN
      // Qt changes the styles of the window it already had; Windows keeps the
      // frameless frame (no title bar) until it is told the frame changed
      SetWindowPos(reinterpret_cast<HWND>(m_Dock->winId()), nullptr, 0, 0, 0, 0,
                   SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                       SWP_NOACTIVATE);
#endif
    }
    // floated now: its own place; restored: where Qt put it. Qt's geometry
    // for a float now is the docked strip, which may not fit with a frame
    if (place) {
      placeFloating();
    } else {
      m_Dock->setGeometry(geometry);
    }
    matchFloatingTitleBar();
    // Qt sets the frame mode again while the window settles
    QTimer::singleShot(0, m_Dock, [this] { matchFloatingTitleBar(); });
  }

  void matchFloatingTitleBar()
  {
#ifdef Q_OS_WIN
    if (!m_Dock->isFloating() || !m_Dock->testAttribute(Qt::WA_WState_Created)) {
      return;
    }
    const HWND handle = reinterpret_cast<HWND>(m_Dock->winId());
    const BOOL dark   = MOBase::RevampedTheme::isDark() ? TRUE : FALSE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE
    DwmSetWindowAttribute(handle, 20, &dark, sizeof(dark));

    // the caption in the color of the row under it, so the two read as one
    // Fluent title area; the theme sets that color in its style sheet only,
    // so it is read from the row as drawn (between the headings and the
    // button, where nothing else is)
    if (width() > 80 && height() > 4) {
      const QImage row = grab(QRect(m_FloatButton->x() - 8, 0, 4, height() / 2)).toImage();
      if (!row.isNull()) {
        const QColor back = row.pixelColor(row.width() / 2, row.height() - 1);
        const QColor text = back.lightness() < 128 ? QColor(0xF0, 0xF0, 0xF0)
                                                    : QColor(0x1A, 0x1A, 0x1A);
        const auto ref = [](const QColor& c) {
          return static_cast<COLORREF>(c.red() | (c.green() << 8) | (c.blue() << 16));
        };
        const COLORREF caption = ref(back);
        const COLORREF ink     = ref(text);
        // DWMWA_CAPTION_COLOR and DWMWA_TEXT_COLOR (Windows 11)
        DwmSetWindowAttribute(handle, 35, &caption, sizeof(caption));
        DwmSetWindowAttribute(handle, 36, &ink, sizeof(ink));
      }
    }
#endif
  }

  // MO2 Revamped: the dock's content, or nullptr once the dock is being taken
  // apart: QDockWidget::widget() reads its layout without checking it, and as
  // the window closes the list's viewport still sends a resize or a move after
  // the dock's layout is gone (a crash in QDockWidget::widget while MO2 closed)
  QWidget* dockContent() const
  {
    return m_Dock->layout() != nullptr ? m_Dock->widget() : nullptr;
  }

  QTreeView* logList() const
  {
    return dockContent() != nullptr
               ? dockContent()->findChild<QTreeView*>(QStringLiteral("logList"))
               : nullptr;
  }

  // the headings start where the time and the message start in the rows
  void placeHeadings()
  {
    QTreeView* list = m_List.data();
    if (m_TimeHeading == nullptr || list == nullptr || m_Viewport.isNull() ||
        !m_TimeHeading->isVisible()) {
      return;
    }
    // where the text of a cell starts: the theme pads each cell by 8 px,
    // plus the view's own frame and margin
    constexpr int CellPadding = 11;
    // the list is in the dock's contents, not under this row: through the
    // screen
    const auto columnX = [&](int column) {
      return mapFromGlobal(m_Viewport->mapToGlobal(
                               QPoint(list->header()->sectionViewportPosition(column), 0)))
          .x();
    };
    const auto place = [&](QLabel* heading, int column, int right) {
      const int x = columnX(column) + CellPadding;
      heading->setGeometry(x, 0, qMax(0, right - x), height());
    };
    const int timeEnd = columnX(1);
    place(m_TimeHeading, 0, timeEnd);
    place(m_MessageHeading, 2, m_FloatButton->x() - 8);
  }

  // each time the log floats: a window at the main window's lower right, wide
  // enough for a log line and as tall as the opened log. A size the user gives
  // it while it floats lasts until it docks (and between sessions while it
  // stays floating), not to the next float
  void placeFloating()
  {
    const QWidget* window = m_Dock->parentWidget();
    if (window == nullptr) {
      return;  // cov-exclude: the log always docks in the main window
    }
    const QRect area = window->geometry();
    const int width  = std::clamp(area.width() * 55 / 100, 640, 1100);
    const int height = std::clamp(qMax(m_ExpandedHeight, 360), 240, qMax(240, area.height() / 2));
    m_Dock->setGeometry(QRect(area.right() - width - 40, area.bottom() - height - 64, width,
                              height));
  }

  // back in the window: the height it had before it floated, folded again if
  // it was folded then
  void restoreDockedSize()
  {
    if (m_Dock->isFloating()) {
      return;
    }
    m_Dock->setAttribute(Qt::WA_StyledBackground, false);
    const int height =
        qMax(m_DockedHeight > 0 ? m_DockedHeight : m_ExpandedHeight, m_ExpandedMinimum);
    if (auto* window = qobject_cast<QMainWindow*>(m_Dock->parentWidget())) {
      window->resizeDocks({m_Dock}, {height}, Qt::Vertical);
    }
    if (m_FoldedBeforeFloat) {
      m_FoldedBeforeFloat = false;
      m_ExpandedHeight    = height;
      m_KeepHeight        = true;
      setExpanded(false);
    }
    m_DockedHeight = 0;
  }

  void keepFloatingOnScreen()
  {
    if (!m_Dock->isFloating() || m_Dock->screen() == nullptr) {
      return;
    }

    const QRect area  = m_Dock->screen()->availableGeometry();
    QRect frame       = m_Dock->frameGeometry();
    const QPoint inner = m_Dock->geometry().topLeft() - frame.topLeft();
    frame.setSize(frame.size().boundedTo(area.size()));
    frame.moveLeft(std::clamp(frame.left(), area.left(), area.right() - frame.width() + 1));
    frame.moveTop(std::clamp(frame.top(), area.top(), area.bottom() - frame.height() + 1));
    if (frame != m_Dock->frameGeometry()) {
      m_Dock->setGeometry(QRect(frame.topLeft() + inner,
                                frame.size() - (m_Dock->frameGeometry().size() -
                                                m_Dock->geometry().size())));
    }
  }

  // opens the log at once, without the animation
  void unfoldNow()
  {
    if (m_Expanded) {
      return;
    }

    m_Animation->stop();
    m_Expanded   = true;
    m_KeepHeight = false;
    relaxContentMinimum(false);
    m_Dock->setMinimumHeight(m_ExpandedMinimum);
    m_Dock->resize(m_Dock->width(), qMax(m_ExpandedHeight, m_ExpandedMinimum));
    setListFocusable(true);
    updateChevron();
    if (expandedChanged) {
      expandedChanged(true);
    }
  }

  // folded, the list is still there at one pixel: Tab must not land in it
  void setListFocusable(bool focusable)
  {
    if (dockContent() == nullptr) {
      return;  // cov-exclude: no content only while the window is being taken apart
    }
    for (auto* view : dockContent()->findChildren<QAbstractItemView*>()) {
      // keys must not keep going to a list that was folded away
      if (!focusable && view->hasFocus()) {
        m_Chevron->setFocus();
      }
      view->setFocusPolicy(focusable ? Qt::StrongFocus : Qt::NoFocus);
    }
  }

  void relaxContentMinimum(bool relax)
  {
    QWidget* content = dockContent();
    if (content == nullptr) {
      return;  // cov-exclude: no content only while the window is being taken apart
    }

    if (relax) {
      if (m_SavedMinimums.isEmpty()) {
        m_ExpandedMinimum = qMax(m_ExpandedMinimum, m_Dock->minimumHeight());
        m_SavedMinimums.append({content, content->minimumHeight()});
        for (auto* child : content->findChildren<QWidget*>()) {
          if (child->minimumHeight() > 0) {
            m_SavedMinimums.append({child, child->minimumHeight()});
          }
        }
      }
      // 0 would fall back to minimumSizeHint(), which keeps a tree view
      // several rows tall; 1 lets the layout shrink it completely
      for (const auto& saved : m_SavedMinimums) {
        if (saved.first) {
          saved.first->setMinimumHeight(1);
        }
      }
    } else {
      for (const auto& saved : m_SavedMinimums) {
        if (saved.first) {
          saved.first->setMinimumHeight(saved.second);
        }
      }
      m_SavedMinimums.clear();
    }
  }

  void updateChevron()
  {
    // ChevronUp folds, ChevronDown unfolds
    // 8 pt in the style sheet, about 11 px
    FluentIcons::setGlyph(m_Chevron, m_Expanded ? 0xE70E : 0xE70D, 11,
                          FluentIcons::Tone::Muted);
    const QString action = m_Expanded ? QObject::tr("Collapse log")
                                      : QObject::tr("Expand log");
    m_Chevron->setToolTip(action);
    m_Chevron->setAccessibleName(action);
  }

  void updateSummary()
  {
    const auto& entries = LogModel::instance().entries();
    // floating, the list under the row shows the last line already
    if (entries.empty() || m_Dock->isFloating()) {
      m_Summary->clear();
      m_Summary->setToolTip({});
      return;
    }

    // the first line with text: a message can start with a line break; a
    // very long one (a dumped response) is cut before it is measured
    const QString message = QString::fromStdString(entries.back().message);
    QString text;
    for (const QStringView line : QStringView(message).split(QLatin1Char('\n'))) {
      text = line.trimmed().toString();
      if (!text.isEmpty()) {
        break;
      }
    }
    text.truncate(512);

    // a little under the label's width: at the exact width its last dot is cut
    const int width = qMax(0, m_Summary->contentsRect().width() - 4);
    m_Summary->setText(m_Summary->fontMetrics().elidedText(text, Qt::ElideRight, width));
    // as rich text, so a "<data>" in the line shows as written; it wraps
    m_Summary->setToolTip(Qt::convertFromPlainText(text, Qt::WhiteSpaceNormal));
  }

  void retranslate()
  {
    if (m_TimeHeading != nullptr) {
      m_TimeHeading->setText(QObject::tr("Time"));
      m_MessageHeading->setText(QObject::tr("Message"));
    }
    m_CloseButton->setToolTip(QObject::tr("Close log panel"));
    m_CloseButton->setAccessibleName(QObject::tr("Close log panel"));
    updateFloatControl(m_Dock->isFloating());
    updateChevron();
  }

  void updateFloatControl(bool floating)
  {
    if (m_FloatButton == nullptr) {
      return;  // cov-exclude: the float button is made in the constructor, before any call
    }

    m_FloatButton->setFloating(floating);
    // a floating log can't fold: no chevron, and the row isn't a button; its
    // window frame has the close button
    m_Chevron->setVisible(m_Foldable && !floating);
    if (m_CloseButton != nullptr) {
      m_CloseButton->setVisible(!floating);
    }
    // floating: no second "Log" and no last line (the list shows it), the
    // columns' names instead
    m_Title->setVisible(!floating);
    // the summary stays as the row's stretch (it keeps the button at the
    // right), empty while floating
    updateSummary();
    if (m_TimeHeading != nullptr) {
      m_TimeHeading->setVisible(floating);
      m_MessageHeading->setVisible(floating);
      placeHeadings();
    }
    setCursor(m_Foldable && !floating ? Qt::PointingHandCursor : Qt::ArrowCursor);
    const QString action = floating ? QObject::tr("Dock log panel")
                                    : QObject::tr("Float log panel");
    m_FloatButton->setToolTip(action);
    m_FloatButton->setAccessibleName(action);
  }

  QDockWidget* m_Dock;
  QLabel* m_Title;
  QToolButton* m_CloseButton = nullptr;
  QLabel* m_Summary;
  QToolButton* m_Chevron;
  LogDockControlButton* m_FloatButton;
  QLabel* m_TimeHeading    = nullptr;
  QPointer<QTreeView> m_List;
  QPointer<QWidget> m_Viewport;
  QLabel* m_MessageHeading = nullptr;
  QVariantAnimation* m_Animation;
  bool m_Foldable;
  bool m_SkipRelease    = false;
  bool m_KeepHeight     = false;
  bool m_FoldWhenShown  = false;
  bool m_PressFloating  = false;
  bool m_PlaceFloating     = false;
  bool m_FoldedBeforeFloat = false;
  int m_DockedHeight       = 0;
  QString m_FloatPlacement;
  QTimer m_SummaryTimer;
  bool m_Expanded       = true;
  int m_ExpandedHeight  = 175;
  int m_ExpandedMinimum = 175;
  QList<QPair<QPointer<QWidget>, int>> m_SavedMinimums;
  QPoint m_PressPosition;
};

class ResponsiveColumnSizer final : public QObject
{
public:
  explicit ResponsiveColumnSizer(QTreeView* view, QObject* parent)
      : QObject(parent), m_view(view), m_header(view ? view->header() : nullptr)
  {
    if (m_view == nullptr || m_header == nullptr) {
      return;
    }

    m_header->setStretchLastSection(false);
    for (int column = 0; column < m_header->count(); ++column) {
      m_header->setSectionResizeMode(column, QHeaderView::Interactive);
    }

    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this);
    m_header->installEventFilter(this);
    m_header->viewport()->installEventFilter(this);
    if (m_view->objectName() != QStringLiteral("modList")) {
      connect(m_header, &QHeaderView::geometriesChanged, this, [this] {
        if (!m_adjusting && !m_mouseInteraction) {
          queueResize();
        }
      });
    }

    captureWidths();
    ensureModNameResponsiveWeight();
    queueResize();
  }

protected:
  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (m_view == nullptr || m_header == nullptr) {
      return QObject::eventFilter(watched, event);
    }

    if ((watched == m_view || watched == m_view->viewport()) &&
        event->type() == QEvent::Resize) {
      queueResize();
    } else if ((watched == m_header || watched == m_header->viewport()) &&
               event->type() == QEvent::MouseButtonPress) {
      m_mouseInteraction = true;
    } else if ((watched == m_header || watched == m_header->viewport()) &&
               event->type() == QEvent::MouseButtonRelease &&
               m_mouseInteraction) {
      QTimer::singleShot(0, this, [this] {
        m_mouseInteraction = false;
        captureWidths();
        if (m_view == nullptr ||
            m_view->objectName() != QStringLiteral("modList")) {
          queueResize();
        }
      });
    }

    return QObject::eventFilter(watched, event);
  }

private:
  int minimumWidth(int column) const
  {
    QString caption;
    if (m_header->model() != nullptr) {
      caption = m_header->model()
                    ->headerData(column, Qt::Horizontal, Qt::DisplayRole)
                    .toString()
                    .trimmed();
    }
    const int naturalMinimum =
        std::max(72, m_header->fontMetrics().horizontalAdvance(caption) + 28);

    const QString objectName = m_view->objectName();
    if (objectName == QStringLiteral("modList")) {
      // Keep the mod name and status columns readable when the window narrows
      // or many columns are shown (the list then scrolls sideways); the
      // remaining width is distributed proportionally by resizeColumns(). The
      // name's cell also holds the switch.
      constexpr int widths[] = {180, 150, 130, 105, 160, 90,
                                105, 120, 130, 52, 140};
      if (column == ModList::COL_PRIORITY) {
        // the "#" column only holds short numbers
        return widths[column];
      }
      if (column == ModList::COL_CONFLICTFLAGS) {
        // its labels are longer in some languages
        return std::max({widths[column], naturalMinimum,
                         FluentStatusDelegate::widestLabel(m_view->font())});
      }
      if (column >= 0 && column < static_cast<int>(std::size(widths))) {
        return std::max(widths[column], naturalMinimum);
      }
    } else if (objectName == QStringLiteral("dataTree")) {
      // name and origin fit the side panel at its usual width without a
      // horizontal scroll bar
      constexpr int widths[] = {130, 110, 90, 90, 145};
      if (column >= 0 && column < static_cast<int>(std::size(widths))) {
        return std::max(widths[column], naturalMinimum);
      }
    } else if (objectName == QStringLiteral("savegameList")) {
      constexpr int widths[] = {200, 160};
      if (column >= 0 && column < static_cast<int>(std::size(widths))) {
        return std::max(widths[column], naturalMinimum);
      }
    } else if (objectName == QStringLiteral("downloadView")) {
      // name and status fit the side panel; more columns scroll
      constexpr int widths[] = {130, 84, 72, 124, 130, 95, 80, 125};
      if (column >= 0 && column < static_cast<int>(std::size(widths))) {
        return std::max(widths[column], naturalMinimum);
      }
    }

    return naturalMinimum;
  }

  void captureWidths()
  {
    if (m_header == nullptr || m_adjusting) {
      return;  // cov-exclude: only resizeColumns() sets m_adjusting, and nothing captures widths while it runs
    }

    m_weights.resize(m_header->count());
    for (int column = 0; column < m_header->count(); ++column) {
      m_weights[column] = std::max(1, m_header->sectionSize(column));
    }

    // the mod list's "#" column keeps its minimum instead of growing with the
    // window
    if (m_view->objectName() == QStringLiteral("modList") &&
        ModList::COL_PRIORITY < m_header->count()) {
      m_weights[ModList::COL_PRIORITY] = 1;
    }
  }

  void ensureModNameResponsiveWeight()
  {
    if (m_view == nullptr || m_header == nullptr ||
        m_view->objectName() != QStringLiteral("modList") ||
        m_weights.size() != static_cast<std::size_t>(m_header->count()) ||
        ModList::COL_NAME >= m_header->count()) {
      return;
    }

    double otherVisibleWeights = 0.0;
    for (int column = 0; column < m_header->count(); ++column) {
      if (column != ModList::COL_NAME && !m_header->isSectionHidden(column)) {
        otherVisibleWeights += m_weights[column];
      }
    }

    // The name column is the main flexible column in this list. Its saved
    // width can be zero or tiny before the first layout, which makes it look
    // fixed when the window is resized. Give it at least half the visible
    // width budget; later manual header resizing can still change the ratio.
    if (otherVisibleWeights > m_weights[ModList::COL_NAME]) {
      m_weights[ModList::COL_NAME] = otherVisibleWeights;
    }
  }

  void queueResize()
  {
    if (m_view == nullptr || m_header == nullptr || m_mouseInteraction ||
        m_updateQueued) {
      return;
    }

    m_updateQueued = true;
    QTimer::singleShot(0, this, [this] {
      m_updateQueued = false;
      if (!m_mouseInteraction) {
        resizeColumns();
      }
    });
  }

  void resizeColumns()
  {
    if (m_view == nullptr || m_header == nullptr || m_adjusting) {
      return;
    }

    const int availableWidth = m_view->viewport()->width();
    if (availableWidth <= 0 || m_header->count() <= 0) {
      return;
    }
    if (m_weights.size() != static_cast<std::size_t>(m_header->count())) {
      captureWidths();
    }

    std::vector<int> visibleColumns;
    int minimumTotal = 0;
    for (int column = 0; column < m_header->count(); ++column) {
      if (!m_header->isSectionHidden(column)) {
        visibleColumns.push_back(column);
        minimumTotal += minimumWidth(column);
      }
    }
    if (visibleColumns.empty()) {
      return;
    }

    const int targetWidth = std::max(availableWidth, minimumTotal);
    if (m_view->objectName() == QStringLiteral("downloadView")) {
      const auto policy = targetWidth > availableWidth
                              ? Qt::ScrollBarAsNeeded
                              : Qt::ScrollBarAlwaysOff;
      if (m_view->horizontalScrollBarPolicy() != policy) {
        m_view->setHorizontalScrollBarPolicy(policy);
      }
    }

    std::vector<int> widths(m_header->count(), 0);
    std::vector<int> active = visibleColumns;
    int remainingWidth = targetWidth;

    while (!active.empty()) {
      double totalWeight = 0.0;
      for (const int column : active) {
        totalWeight += m_weights[column];
      }
      if (totalWeight <= 0.0) {
        totalWeight = static_cast<double>(active.size());  // cov-exclude: every weight is at least 1 (captureWidths)
      }

      bool fixedMinimum = false;
      for (auto it = active.begin(); it != active.end(); ++it) {
        const int column = *it;
        const double weight = m_weights[column] > 0.0 ? m_weights[column] : 1.0;
        const int proposed = static_cast<int>(remainingWidth * weight / totalWeight);
        const int minimum = minimumWidth(column);
        if (proposed < minimum) {
          widths[column] = minimum;
          remainingWidth -= minimum;
          active.erase(it);
          fixedMinimum = true;
          break;
        }
      }
      if (fixedMinimum) {
        continue;
      }

      int assignedWidth = 0;
      for (const int column : active) {
        const double weight = m_weights[column] > 0.0 ? m_weights[column] : 1.0;
        widths[column] = static_cast<int>(remainingWidth * weight / totalWeight);
        assignedWidth += widths[column];
      }
      int sparePixels = remainingWidth - assignedWidth;
      for (const int column : active) {
        if (sparePixels <= 0) {
          break;
        }
        ++widths[column];
        --sparePixels;
      }
      break;
    }

    m_adjusting = true;
    for (const int column : visibleColumns) {
      m_header->resizeSection(column, widths[column]);
    }
    m_adjusting = false;
  }

  QPointer<QTreeView> m_view;
  QPointer<QHeaderView> m_header;
  std::vector<double> m_weights;
  bool m_adjusting       = false;
  bool m_mouseInteraction = false;
  bool m_updateQueued   = false;
};

QIcon makeEndorsementMenuIcon(const QString& resourcePath)
{
  // Fluent menus show plain glyphs, like every other menu
  return FluentIcons::icon(resourcePath);
}

bool askNexusEndorsement(QWidget* parent, const QString& windowTitle,
                         const QString& headingText,
                         const QString& descriptionText,
                         const QString& confirmText, const QString& cancelText)
{
  FluentContentDialog dialog(parent, QStringLiteral("revampedEndorsementDialog"), headingText,
                             descriptionText);
  dialog.setWindowTitle(windowTitle);

  auto* confirmButton = dialog.addButton(confirmText, true);
  auto* cancelButton  = dialog.addButton(cancelText);
  dialog.askFirst(cancelButton);
  QObject::connect(confirmButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
  return dialog.exec() == QDialog::Accepted;
}

struct ProfileBackupSelection
{
  bool accepted = false;
  bool modList = false;
  bool pluginOrder = false;
};

bool showProfileBackupPrompt(QWidget* parent, const QString& windowTitle,
                             const QString& headingText,
                             const QString& descriptionText,
                             const QString& primaryButtonText,
                             const QString& cancelButtonText = QString())
{
  FluentContentDialog dialog(parent, QStringLiteral("profileBackupPromptDialog"), headingText,
                             descriptionText);
  dialog.setWindowTitle(windowTitle);

  auto* primaryButton = dialog.addButton(primaryButtonText, true);
  QObject::connect(primaryButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  if (!cancelButtonText.isEmpty()) {
    auto* cancelButton = dialog.addButton(cancelButtonText);
    QObject::connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.askFirst(cancelButton);
  }
  dialog.resize(540, dialog.sizeHint().height());
  return dialog.exec() == QDialog::Accepted;
}

bool profileHasPluginOrderData(OrganizerCore& organizer)
{
  const auto* pluginList = organizer.pluginList();
  return pluginList != nullptr && !pluginList->pluginNames().isEmpty();
}

ProfileBackupSelection chooseProfileBackupContents(QWidget* parent,
                                                    bool includeModList,
                                                    bool includePluginOrder,
                                                    bool pluginOrderAvailable)
{
  FluentContentDialog dialog(
      parent, QStringLiteral("profileBackupDialog"), QObject::tr("Back up this profile"),
      QObject::tr("Choose which parts of the active profile to save. "
                  "Each selected part gets a timestamped backup."));
  dialog.setWindowTitle(QObject::tr("Create profile backup"));
  auto* layout = dialog.body();

  auto* contentsHeading = new QLabel(QObject::tr("Backup contents"), &dialog);
  contentsHeading->setObjectName(QStringLiteral("backupContentsHeading"));
  QFont contentsHeadingFont = contentsHeading->font();
  contentsHeadingFont.setBold(true);
  contentsHeading->setFont(contentsHeadingFont);
  layout->addWidget(contentsHeading);

  auto* modListCard = new QFrame(&dialog);
  modListCard->setObjectName(QStringLiteral("backupModListCard"));
  modListCard->setFrameShape(QFrame::StyledPanel);
  auto* modListCardLayout = new QVBoxLayout(modListCard);
  modListCardLayout->setContentsMargins(10, 5, 10, 5);
  modListCardLayout->setSpacing(1);

  auto* modList = new QCheckBox(QObject::tr("Mod list"), modListCard);
  modList->setObjectName(QStringLiteral("backupModList"));
  modList->setChecked(includeModList);
  auto* modListDetails = new QLabel(
      QObject::tr("All installed mods, their enabled state, and priority."),
      modListCard);
  modListDetails->setObjectName(QStringLiteral("backupModListDetails"));
  modListDetails->setIndent(22);
  modListDetails->setWordWrap(true);
  modListCardLayout->addWidget(modList);
  modListCardLayout->addWidget(modListDetails);
  layout->addWidget(modListCard);

  auto* pluginOrderCard = new QFrame(&dialog);
  pluginOrderCard->setObjectName(QStringLiteral("backupPluginOrderCard"));
  pluginOrderCard->setFrameShape(QFrame::StyledPanel);
  auto* pluginOrderCardLayout = new QVBoxLayout(pluginOrderCard);
  pluginOrderCardLayout->setContentsMargins(10, 5, 10, 5);
  pluginOrderCardLayout->setSpacing(1);

  auto* pluginOrder = new QCheckBox(QObject::tr("Plugin order"), pluginOrderCard);
  pluginOrder->setObjectName(QStringLiteral("backupPluginOrder"));
  pluginOrder->setChecked(includePluginOrder && pluginOrderAvailable);
  auto* pluginOrderDetails = new QLabel(
      pluginOrderAvailable
          ? QObject::tr("The plugin list, load order, and locked order.")
          : QObject::tr("No ESP, ESM, or ESL plugins are present in this profile. "
                        "Mod priority is included in the mod list backup."),
      pluginOrderCard);
  pluginOrderDetails->setObjectName(QStringLiteral("backupPluginOrderDetails"));
  pluginOrderDetails->setIndent(22);
  pluginOrderDetails->setWordWrap(true);
  pluginOrder->setEnabled(pluginOrderAvailable);
  pluginOrderCardLayout->addWidget(pluginOrder);
  pluginOrderCardLayout->addWidget(pluginOrderDetails);
  layout->addWidget(pluginOrderCard);

  auto* createButton = dialog.addButton(QObject::tr("Create backup"), true);
  auto* rejectButton =
      dialog.addButton(QCoreApplication::translate("QPlatformTheme", "Cancel"));
  createButton->setEnabled(modList->isChecked() ||
                           (pluginOrderAvailable && pluginOrder->isChecked()));

  const auto updateCreateButton = [createButton, modList, pluginOrder,
                                   pluginOrderAvailable] {
    createButton->setEnabled(modList->isChecked() ||
                             (pluginOrderAvailable && pluginOrder->isChecked()));
  };
  QObject::connect(modList, &QCheckBox::toggled, &dialog, updateCreateButton);
  QObject::connect(pluginOrder, &QCheckBox::toggled, &dialog,
                   updateCreateButton);
  QObject::connect(createButton, &QPushButton::clicked, &dialog, &QDialog::accept);
  QObject::connect(rejectButton, &QPushButton::clicked, &dialog, &QDialog::reject);

  ProfileBackupSelection selection;
  selection.accepted = dialog.exec() == QDialog::Accepted;
  selection.modList = selection.accepted && modList->isChecked();
  selection.pluginOrder = selection.accepted && pluginOrderAvailable &&
                          pluginOrder->isChecked();
  return selection;
}

void resizeBackupSelectionDialog(SelectionDialog& dialog)
{
  if (auto* scrollArea =
          dialog.findChild<QScrollArea*>(QStringLiteral("scrollArea"))) {
    scrollArea->setMinimumHeight(0);
  }

  constexpr int maximumVisibleChoices = 4;
  constexpr int baseHeight = 200;
  constexpr int rowHeight = 76;
  constexpr int maximumHeight = 460;
  const int visibleChoices =
      std::min(dialog.numChoices(), maximumVisibleChoices);

  dialog.setMinimumSize(520, 250);
  // wide enough for the two-sentence description to end its line
  dialog.resize(700, std::min(maximumHeight,
                              baseHeight + visibleChoices * rowHeight));
}

}  // namespace

void setFilterShortcuts(QWidget* widget, QLineEdit* edit)
{
  auto activate = [=] {
    edit->setFocus();
    edit->selectAll();
  };

  auto reset = [=] {
    edit->clear();
    widget->setFocus();
  };

  auto hookActivate = [activate](auto* w) {
    auto* s = new QShortcut(QKeySequence::Find, w);
    s->setAutoRepeat(false);
    s->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(s, &QShortcut::activated, activate);
  };

  auto hookReset = [reset](auto* w) {
    auto* s = new QShortcut(QKeySequence(Qt::Key_Escape), w);
    s->setAutoRepeat(false);
    s->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(s, &QShortcut::activated, reset);
  };

  hookActivate(widget);
  hookReset(widget);

  hookActivate(edit);
  hookReset(edit);
}

void MainWindow::prepareWebEngine()
{
  // starting it takes a noticeable part of MO2's startup, and only Mod information's
  // Nexus tab and LOOT's report show web pages: the first of them starts it
  if (s_webEnginePrepared) {
    return;
  }
  s_webEnginePrepared = true;

  const Settings& settings = Settings::instance();
  {
    WebEngineProcessPath processPath;
    QWebEngineProfile::defaultProfile()->setPersistentCookiesPolicy(
        QWebEngineProfile::NoPersistentCookies);
  }
  QWebEngineProfile::defaultProfile()->setHttpCacheMaximumSize(52428800);
  QWebEngineProfile::defaultProfile()->setCachePath(settings.paths().cache());
  QWebEngineProfile::defaultProfile()->setPersistentStoragePath(
      settings.paths().cache());

  // qt resets the thread name somewhere within the QWebEngineProfile calls
  // above
  MOShared::SetThisThreadName("main");
}

MainWindow::MainWindow(Settings& settings, OrganizerCore& organizerCore,
                       PluginContainer& pluginContainer, QWidget* parent)
    : QMainWindow(parent), ui(new Ui::MainWindow), m_WasVisible(false),
      m_FirstPaint(true), m_ToolMenuDirty(true), m_linksSeparator(nullptr),
      m_OldProfileIndex(-1), m_OldExecutableIndex(-1),
      m_CategoryFactory(CategoryFactory::instance()), m_OrganizerCore(organizerCore),
      m_PluginContainer(pluginContainer),
      m_ArchiveListWriter(std::bind(&MainWindow::saveArchiveList, this)),
      m_LinkToolbar(nullptr), m_LinkDesktop(nullptr), m_LinkStartMenu(nullptr),
      m_NumberOfProblems(0), m_ProblemsCheckRequired(false)
{
  setStartupDiagnosticPhase("mainwindow.construct.begin");
  writeStartupDiagnosticEvent("mainwindow.construct.begin");
  // MO2 Revamped: where building the window spends its time, in one debug line
  QElapsedTimer setupStage;
  setupStage.start();
  QStringList setupTimes;
  const auto setupMark = [&](const char* what) {
    setupTimes.append(QStringLiteral("%1 %2 ms").arg(QLatin1String(what)).arg(setupStage.restart()));
  };

  // the theme styles the window's surfaces by this property; set before any of
  // them is polished, MOApplication doesn't have to polish them all again.
  // OLED Black has none (see applyMica())
  if (usesFluentMica() && !qApp->property("revampedOled").toBool()) {
    setProperty("fluentMica", true);
  }

  setStartupDiagnosticPhase("mainwindow.setup_ui");
  ui->setupUi(this);
  // Aetheris supplies the window actions at the top right. Reserve native
  // layout space so the command bar moves both buttons and their hit areas.
  if (aetherisSession()) {
    auto edges = ui->toolBar->contentsMargins();
    edges.setRight(edges.right() + 88);
    ui->toolBar->setContentsMargins(edges);
    setAetherisBar(ui->toolBar, aetherisPreferences()
        .value(QStringLiteral("CompactToolbar"), true).toBool());
  }
  LCDNumber::useFrames(this);
  ui->logDock->setTitleBarWidget(new LogDockTitleBar(ui->logDock));
  // This button is a custom QToolButton subclass with its own arrow hit area.
  // Wire the main button explicitly so the Run action remains independent of
  // the menu popup and does not rely on Designer's auto-connect lookup.
  connect(ui->startButton, &QToolButton::clicked, this,
          &MainWindow::launchSelectedExecutable);
  writeStartupDiagnosticEvent("mainwindow.setup_ui.complete");
  setupMark("ui");
  // Revamped keeps the legacy menu commands on the toolbar buttons. Do not
  // restore or show the upstream top menubar for new or existing profiles.
  ui->menuBar->hide();

  setStartupDiagnosticPhase("mainwindow.build_custom_ui");
  m_FilterOptionsDialog = new QDialog(this);
  m_FilterOptionsDialog->setObjectName(QStringLiteral("filterOptionsDialog"));
  m_FilterOptionsDialog->setWindowTitle(tr("Filter options"));
  m_FilterOptionsDialog->setMinimumSize(700, 560);
  m_FilterOptionsDialog->resize(780, 740);
  m_FilterOptionsDialog->setSizeGripEnabled(false);

  auto* filterDialogLayout = new QVBoxLayout(m_FilterOptionsDialog);
  filterDialogLayout->setContentsMargins(16, 16, 16, 14);
  filterDialogLayout->setSpacing(12);

  auto* filterDialogHeader = new QFrame(m_FilterOptionsDialog);
  filterDialogHeader->setObjectName(QStringLiteral("filterDialogHeaderPanel"));
  auto* filterDialogHeaderLayout = new QHBoxLayout(filterDialogHeader);
  filterDialogHeaderLayout->setContentsMargins(0, 11, 14, 11);
  filterDialogHeaderLayout->setSpacing(12);

  auto* filterDialogIcon = new QLabel(filterDialogHeader);
  filterDialogIcon->setObjectName(QStringLiteral("filterDialogIconBadge"));
  filterDialogIcon->setFixedSize(42, 42);
  filterDialogIcon->setAlignment(Qt::AlignCenter);
  filterDialogIcon->setPixmap(
      FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/filter.svg")).pixmap(20, 20));
  filterDialogHeaderLayout->addWidget(filterDialogIcon, 0, Qt::AlignVCenter);

  auto* filterDialogHeaderText = new QWidget(filterDialogHeader);
  filterDialogHeaderText->setObjectName(
      QStringLiteral("filterDialogHeaderText"));
  auto* filterDialogHeaderTextLayout =
      new QVBoxLayout(filterDialogHeaderText);
  filterDialogHeaderTextLayout->setContentsMargins(0, 0, 0, 0);
  filterDialogHeaderTextLayout->setSpacing(3);

  m_FilterDialogTitle = new QLabel(tr("Filter options"), filterDialogHeaderText);
  m_FilterDialogTitle->setObjectName(QStringLiteral("filterDialogTitle"));
  auto filterTitleFont = m_FilterDialogTitle->font();
  filterTitleFont.setWeight(QFont::DemiBold);
  filterTitleFont.setPointSize(filterTitleFont.pointSize() + 2);
  m_FilterDialogTitle->setFont(filterTitleFont);
  filterDialogHeaderTextLayout->addWidget(m_FilterDialogTitle);

  m_FilterDialogDescription = new QLabel(filterDialogHeaderText);
  m_FilterDialogDescription->setObjectName(
      QStringLiteral("filterDialogDescription"));
  m_FilterDialogDescription->setWordWrap(true);
  filterDialogHeaderTextLayout->addWidget(m_FilterDialogDescription);
  filterDialogHeaderLayout->addWidget(filterDialogHeaderText, 1);
  filterDialogLayout->addWidget(filterDialogHeader);

  const int filterPaneIndex = ui->categoriesSplitter->indexOf(ui->categoriesGroup);
  if (filterPaneIndex >= 0) {
    auto* placeholder = new QWidget;
    placeholder->setObjectName(QStringLiteral("filterOptionsPlaceholder"));
    placeholder->hide();
    ui->categoriesSplitter->replaceWidget(filterPaneIndex, placeholder);
  }

  ui->categoriesGroup->setTitle(QString());
  ui->categoriesGroup->setMaximumWidth(QWIDGETSIZE_MAX);
  ui->categoriesGroup->setParent(m_FilterOptionsDialog);

  // Recompose the existing filter widgets into clear criteria, actions, and
  // behavior panels. The original widgets and signal connections stay intact.
  auto* filterGroupLayout =
      qobject_cast<QVBoxLayout*>(ui->categoriesGroup->layout());
  while (auto* item = filterGroupLayout->takeAt(0)) {
    delete item;
  }
  filterGroupLayout->setContentsMargins(0, 0, 0, 0);
  filterGroupLayout->setSpacing(12);

  auto* filterCriteriaCard = new QFrame(ui->categoriesGroup);
  filterCriteriaCard->setObjectName(QStringLiteral("filterCriteriaCard"));
  auto* filterCriteriaLayout = new QVBoxLayout(filterCriteriaCard);
  filterCriteriaLayout->setContentsMargins(12, 10, 12, 11);
  filterCriteriaLayout->setSpacing(8);

  auto* filterCriteriaHeading =
      new QLabel(tr("Available criteria"), filterCriteriaCard);
  filterCriteriaHeading->setObjectName(
      QStringLiteral("filterCriteriaHeading"));
  filterCriteriaHeading->setIndent(0);
  filterCriteriaLayout->addWidget(filterCriteriaHeading);
  ui->filters->setParent(filterCriteriaCard);
  filterCriteriaLayout->addWidget(ui->filters, 1);
  filterGroupLayout->addWidget(filterCriteriaCard, 1);

  auto* filterControlsRow = new QWidget(ui->categoriesGroup);
  filterControlsRow->setObjectName(QStringLiteral("filterControlsRow"));
  auto* filterControlsLayout = new QHBoxLayout(filterControlsRow);
  filterControlsLayout->setContentsMargins(0, 0, 0, 0);
  filterControlsLayout->setSpacing(12);

  auto* filterActionsCard = new QFrame(filterControlsRow);
  filterActionsCard->setObjectName(QStringLiteral("filterActionsCard"));
  auto* filterActionsLayout = new QVBoxLayout(filterActionsCard);
  filterActionsLayout->setContentsMargins(12, 9, 12, 10);
  filterActionsLayout->setSpacing(7);
  auto* filterActionsHeading = new QLabel(tr("Filter actions"), filterActionsCard);
  filterActionsHeading->setObjectName(QStringLiteral("filterActionsHeading"));
  filterActionsHeading->setIndent(0);
  filterActionsLayout->addWidget(filterActionsHeading);
  ui->widget_2->setObjectName(QStringLiteral("filterActionButtonsContainer"));
  if (auto* actionButtonsLayout =
          qobject_cast<QHBoxLayout*>(ui->widget_2->layout())) {
    // one above the other, level with the two rows of the card beside it
    actionButtonsLayout->setDirection(QBoxLayout::TopToBottom);
    actionButtonsLayout->setContentsMargins(0, 0, 0, 0);
    actionButtonsLayout->setSpacing(8);
  }
  ui->filtersClear->setIcon(FluentIcons::icon(QStringLiteral(":/MO/gui/edit_clear")));
  ui->filtersEdit->setIcon(
      FluentIcons::icon(QStringLiteral(":/MO/gui/contextmenu/categories.svg")));
  ui->filtersClear->setIconSize(QSize(16, 16));
  ui->filtersEdit->setIconSize(QSize(16, 16));
  filterActionsLayout->addWidget(ui->widget_2);
  filterActionsLayout->addStretch(1);
  filterControlsLayout->addWidget(filterActionsCard, 1);

  auto* filterBehaviorCard = new QFrame(filterControlsRow);
  filterBehaviorCard->setObjectName(QStringLiteral("filterBehaviorCard"));
  auto* filterBehaviorLayout = new QVBoxLayout(filterBehaviorCard);
  filterBehaviorLayout->setContentsMargins(12, 9, 12, 10);
  filterBehaviorLayout->setSpacing(7);
  auto* filterBehaviorHeading =
      new QLabel(tr("Filter behavior"), filterBehaviorCard);
  filterBehaviorHeading->setObjectName(
      QStringLiteral("filterBehaviorHeading"));
  filterBehaviorHeading->setIndent(0);
  filterBehaviorLayout->addWidget(filterBehaviorHeading);

  ui->widget->setObjectName(QStringLiteral("filterBehaviorControls"));
  if (auto* oldBehaviorLayout = ui->widget->layout()) {
    while (auto* item = oldBehaviorLayout->takeAt(0)) {
      delete item;
    }
    delete oldBehaviorLayout;
  }
  auto* behaviorControlsLayout = new QVBoxLayout(ui->widget);
  behaviorControlsLayout->setContentsMargins(0, 0, 0, 0);
  behaviorControlsLayout->setSpacing(8);

  auto* matchRow = new QWidget(ui->widget);
  matchRow->setObjectName(QStringLiteral("filterMatchRow"));
  matchRow->setMinimumHeight(32);
  auto* matchLayout = new QHBoxLayout(matchRow);
  matchLayout->setContentsMargins(0, 0, 0, 0);
  matchLayout->setSpacing(8);
  auto* matchLabel = new QLabel(tr("Match"), matchRow);
  matchLabel->setObjectName(QStringLiteral("filterMatchLabel"));
  matchLabel->setMinimumWidth(76);
  matchLayout->addWidget(matchLabel);
  matchLayout->addWidget(ui->filtersAnd);
  matchLayout->addWidget(ui->filtersOr);
  matchLayout->addStretch(1);
  behaviorControlsLayout->addWidget(matchRow);

  auto* separatorsRow = new QWidget(ui->widget);
  separatorsRow->setObjectName(QStringLiteral("filterSeparatorsRow"));
  auto* separatorsLayout = new QHBoxLayout(separatorsRow);
  separatorsLayout->setContentsMargins(0, 0, 0, 0);
  separatorsLayout->setSpacing(8);
  auto* separatorsLabel = new QLabel(tr("Separators"), separatorsRow);
  separatorsLabel->setObjectName(QStringLiteral("filterSeparatorsLabel"));
  separatorsLabel->setMinimumWidth(76);
  separatorsLayout->addWidget(separatorsLabel);
  separatorsLayout->addWidget(ui->filtersSeparators, 1);
  behaviorControlsLayout->addWidget(separatorsRow);
  filterBehaviorLayout->addWidget(ui->widget);
  filterBehaviorLayout->addStretch(1);
  filterControlsLayout->addWidget(filterBehaviorCard, 1);
  filterGroupLayout->addWidget(filterControlsRow);

  filterDialogLayout->addWidget(ui->categoriesGroup, 1);

  auto* filterDialogButtons =
      new QDialogButtonBox(QDialogButtonBox::Close, m_FilterOptionsDialog);
  filterDialogButtons->setObjectName(QStringLiteral("filterDialogButtons"));
  filterDialogLayout->addWidget(filterDialogButtons);
  connect(filterDialogButtons, &QDialogButtonBox::rejected,
          m_FilterOptionsDialog, &QDialog::reject);
  connect(m_FilterOptionsDialog, &QDialog::finished, this, [this] {
    if (ui->displayCategoriesBtn->isChecked()) {
      ui->displayCategoriesBtn->setChecked(false);
    }
  });

  ui->displayCategoriesBtn->setText(QString());
  ui->displayCategoriesBtn->setIcon(
      FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/filter.svg")));
  ui->displayCategoriesBtn->setIconSize(QSize(16, 16));
  ui->displayCategoriesBtn->setMaximumWidth(30);
  ui->displayCategoriesBtn->setMinimumWidth(28);
  ui->displayCategoriesBtn->setToolTip(tr("Filter options"));
  const bool smallScreen = smallWineScreen(this);
  ui->logDock->setMinimumHeight(smallScreen ? 64 : 175);
  ui->logList->setMinimumHeight(smallScreen ? 24 : 140);
  ui->startButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  ui->startButton->setPopupMode(QToolButton::MenuButtonPopup);
  ui->startButton->setMenu(ui->menuRun);
  // Center the icon and label across the full split Run button. Its menu area
  // is excluded from the label area, so account for half of that width here.
  // The height lives here too: with its own style sheet the button does not
  // pick up min-/max-height from the theme, and the Fluent row is 32px tall.
  ui->startButton->setStyleSheet(
      QStringLiteral("QToolButton#startButton { padding: 0px 0px 0px 43px; "
                     "min-height: 30px; max-height: 30px; }"
                     "QToolButton#startButton::menu-button { width: %1px; }"
                     "QToolButton#startButton[menuButtonActive=\"true\"]::menu-button { "
                     "background-color: rgba(0, 0, 0, 38); }")
          .arg(RunMenuToolButton::menuButtonWidth()));
  configureEldenRingHelp();
  languageChange(settings.interface().language());
  setupMark("custom ui");
  ui->statusBar->setup(ui, settings);

  {
    auto& ni = NexusInterface::instance();

    // there are two ways to get here:
    //  1) the user just started MO, and
    //  2) the user has changed some setting that required a restart
    //
    // "restarting" MO doesn't actually re-execute the binary, it just basically
    // executes most of main() again, so a bunch of things are actually not
    // reset
    //
    // one of these things is the api status, which will have fired its events
    // long before the execution gets here because stuff is still cached and no
    // real request to nexus is actually done
    //
    // therefore, when the user starts MO normally, the user account and stats
    // will be empty (which is fine) and populated later on when the api key
    // check has finished
    //
    // in the rare case where the user restarts MO through the settings, this
    // will correctly pick up the previous values
    updateWindowTitle(ni.getAPIUserAccount());
    ui->statusBar->setAPI(ni.getAPIStats(), ni.getAPIUserAccount());
  }

  QString catalogue;
  if (const auto* game = settings.game().plugin()) {
    catalogue = game->gameNexusName();
    if (catalogue.isEmpty()) {
      catalogue = game->gameShortName();
    }
  }
  m_CategoryFactory.loadCategories(catalogue);

  ui->logList->setCore(m_OrganizerCore);

  setupToolbar();
  toggleRevampedEndorseState();
  setupFluentLayout();
  // Allow the two cards and the launch row to shrink to a laptop half.
  // Lower only their minima, preserving the normal size hints and splitter.
  if (aetherisSession() || compactWineDesktop(this)) {
    ui->profileBox->setMinimumWidth(108);
    ui->executablesListBox->setMinimumWidth(130);
    ui->modFilterEdit->setMinimumWidth(84);
    ui->modList->setMinimumHeight(98);
    ui->tabWidget->setMinimumSize(320, 176);
  }
  setupMark("toolbar and layout");

  TaskProgressManager::instance().tryCreateTaskbar();

  setStartupDiagnosticPhase("mainwindow.setup_mod_lists");
  setupModList();
  setupMark("mod list");
  ui->espList->setup(m_OrganizerCore, this, ui);
  ui->espList->setBackupActions([this] { createPluginOrderBackup(); },
                                [this] { restorePluginOrderBackup(); });
  setupMark("plugin list");
  ui->bsaList->setLocalMoveOnly(true);
  ui->bsaList->setHeaderLabels({tr("Name")});

  bool pluginListAdjusted = settings.geometry().restoreState(ui->espList->header());

  // the 1.1.0 betas widened every plugin column a little at each start; a
  // layout they saved is measured again from the contents, once
  // (marked done when the new layout is saved, see storeSettings())
  if (!settings.geometry().pluginColumnsRemeasured()) {
    pluginListAdjusted = false;
  }

  // data tab
  setStartupDiagnosticPhase("mainwindow.create_tabs");
  setStartupDiagnosticPhase("mainwindow.create_tabs.data_tab.construct");
  m_DataTab.reset(new DataTab(m_OrganizerCore, m_PluginContainer, this, ui));
  setStartupDiagnosticPhase("mainwindow.create_tabs.data_tab.construct.complete");
  setStartupDiagnosticPhase("mainwindow.create_tabs.data_tab.restore_state");
  m_DataTab->restoreState(settings);
  setStartupDiagnosticPhase(
      "mainwindow.create_tabs.data_tab.restore_state.complete");

  connect(m_DataTab.get(), &DataTab::executablesChanged, [&] {
    refreshExecutablesList();
  });

  connect(m_DataTab.get(), &DataTab::originModified, [&](int id) {
    originModified(id);
  });

  connect(m_DataTab.get(), &DataTab::displayModInformation,
          [&](auto&& m, auto&& i, auto&& tab) {
            displayModInformation(m, i, tab);
  });

  // downloads tab
  setStartupDiagnosticPhase("mainwindow.create_tabs.downloads_tab.construct");
  m_DownloadsTab.reset(new DownloadsTab(m_OrganizerCore, ui));
  setStartupDiagnosticPhase(
      "mainwindow.create_tabs.downloads_tab.construct.complete");

  // saves tab
  m_SavesTab.reset(new SavesTab(this, m_OrganizerCore, ui));
  if (m_fluentDashboard != nullptr) {
    m_fluentDashboard->setSavesDirectory([this] { return m_SavesTab->currentSavesDir(); });
  }

  // Hide stuff we do not need:
  auto& features = m_OrganizerCore.gameFeatures();
  if (!features.gameFeature<GamePlugins>()) {
    ui->tabWidget->removeTab(ui->tabWidget->indexOf(ui->espTab));
  } else {
    // room for the plugin table's names and every tab; small enough for the
    // window to fit a 1920 px screen at 175 %
    if (!aetherisSession() && !compactWineDesktop(this)) {
      ui->tabWidget->setMinimumWidth(440);
    }
  }
  if (!features.gameFeature<DataArchives>()) {
    ui->tabWidget->removeTab(ui->tabWidget->indexOf(ui->bsaTab));
    // nothing in archives to show in the Data tab either
    ui->dataTabShowFromArchives->hide();
  }

  settings.geometry().restoreState(ui->downloadView->header());
  auto* downloadHeader = qobject_cast<DownloadListHeader*>(ui->downloadView->header());
  if (!settings.geometry().downloadColumnsCompacted()) {
    downloadHeader->compactSections();
    settings.geometry().setDownloadColumnsCompacted(true);
  }
  downloadHeader->ensureReadableSections();
  settings.geometry().restoreState(ui->savegameList->header());

  ui->splitter->setStretchFactor(0, 3);
  ui->splitter->setStretchFactor(1, 2);

  resizeLists(pluginListAdjusted);
  setupMark("tabs and columns");

  new ResponsiveColumnSizer(ui->dataTree, this);
  // the saves list sizes itself: the name stretches, the date fits (see
  // SavesTab::refreshSaveListNow()); a second sizer cut the date off
  new ResponsiveColumnSizer(ui->downloadView, this);

  m_LinkToolbar = new QAction(FluentIcons::icon(":/MO/gui/mainwindow/shortcut-add.svg"),
                              tr("Toolbar and Menu"), this);
  m_LinkDesktop = new QAction(FluentIcons::icon(":/MO/gui/mainwindow/shortcut-add.svg"),
                              tr("Desktop"), this);
  m_LinkStartMenu = new QAction(FluentIcons::icon(":/MO/gui/mainwindow/shortcut-add.svg"),
                                tr("Start Menu"), this);
  connect(m_LinkToolbar, &QAction::triggered, this, &MainWindow::linkToolbar);
  connect(m_LinkDesktop, &QAction::triggered, this, &MainWindow::linkDesktop);
  connect(m_LinkStartMenu, &QAction::triggered, this, &MainWindow::linkMenu);
  connect(ui->menuRun, &QMenu::aboutToShow, this,
          &MainWindow::updateShortcutActionIcons);

  ui->listOptionsBtn->setMenu(createModListOptionsMenu());

  ui->openFolderMenu->setMenu(openFolderMenu());
  ui->openFolderMenu->setIconSize(QSize(16, 16));

  // don't allow mouse wheel to switch grouping, too many people accidentally
  // turn on grouping and then don't understand what happened
  EventFilter* noWheel = new EventFilter(this, [](QObject*, QEvent* event) -> bool {
    return event->type() == QEvent::Wheel;
  });

  ui->groupCombo->installEventFilter(noWheel);
  ui->profileBox->installEventFilter(noWheel);

  updateSortButton();

  connect(&m_PluginContainer, SIGNAL(diagnosisUpdate()), this,
          SLOT(scheduleCheckForProblems()));

  // MO2 Revamped: "Deployed" while a real deployment is in place, next to
  // Run (the status bar without the dashboard); a click gives it back now
  auto showDeployed = [this](bool inPlace) {
    if (m_fluentDashboard != nullptr) {
      m_fluentDashboard->setDeployed(inPlace);
      ui->statusBar->setDeployed(false);
    } else {
      // cov-exclude: setupFluentLayout() always makes the dashboard
      ui->statusBar->setDeployed(inPlace);
    }
  };
  connect(&m_OrganizerCore, &OrganizerCore::deploymentStateChanged, this,
          [this, showDeployed](bool inPlace) {
            showDeployed(inPlace);
            scheduleCheckForProblems();
          });
  if (QAction* giveBack = ui->statusBar->giveBackAction()) {
    connect(giveBack, &QAction::triggered, this, [this] {
      QString why;
      if (!m_OrganizerCore.giveBackDeploymentNow(&why)) {
        QMessageBox::information(this, tr("Not given back yet"), why);
      }
    });
    if (m_fluentDashboard != nullptr && m_fluentDashboard->deployedButton() != nullptr) {
      connect(m_fluentDashboard->deployedButton(), &QPushButton::clicked, giveBack,
              &QAction::trigger);
    }
  }
  showDeployed(m_OrganizerCore.deploymentInPlace());

  connect(&m_OrganizerCore, &OrganizerCore::directoryStructureReady, this,
          &MainWindow::onDirectoryStructureChanged);
  // switching mods on or off updates the files in place without a new
  // structure: the Data tab (origins, conflict marks) follows them too, once
  // it is shown, with one refresh for a burst of switches
  m_DataTabFollowTimer.setSingleShot(true);
  m_DataTabFollowTimer.setInterval(0);
  connect(&m_DataTabFollowTimer, &QTimer::timeout, this, [this] {
    m_DataTab->updateTree();
    if (std::exchange(m_RootModEnabled, false)) {
      listNewPrograms();
    }
  });
  connect(m_OrganizerCore.modList(), &ModList::modStatesChanged, this,
          [this](const QModelIndexList& indices) {
            // a script extender installed as a mod is listed, and offered for Run,
            // as soon as its mod is switched on
            const Profile* profile = m_OrganizerCore.currentProfile();
            for (const QModelIndex& index : indices) {
              if (m_RootModEnabled || profile == nullptr) {
                break;
              }
              const auto row = static_cast<unsigned int>(index.row());
              m_RootModEnabled =
                  index.isValid() && row < profile->numMods() &&
                  profile->modEnabled(row) &&
                  QFileInfo(ModInfo::getByIndex(row)->absolutePath() + "/Root").isDir();
            }
            m_DataTabFollowTimer.start();
          });
  connect(m_OrganizerCore.directoryRefresher(),
          SIGNAL(progress(const DirectoryRefreshProgress*)), this,
          SLOT(refresherProgress(const DirectoryRefreshProgress*)));
  connect(m_OrganizerCore.directoryRefresher(), SIGNAL(error(QString)), this,
          SLOT(showError(QString)));

  connect(&m_OrganizerCore.settings(), SIGNAL(languageChanged(QString)), this,
          SLOT(languageChange(QString)));
  connect(&m_OrganizerCore.settings(), SIGNAL(styleChanged(QString)), this,
          SIGNAL(styleChanged(QString)));

  connect(m_OrganizerCore.updater(), SIGNAL(updateAvailable()), this,
          SLOT(updateAvailable()));
  connect(&m_OrganizerCore, &OrganizerCore::refreshTriggered, this, [this]() {
    updateSortButton();
  });

  connect(&NexusInterface::instance(), SIGNAL(requestNXMDownload(QString)),
          &m_OrganizerCore, SLOT(downloadRequestedNXM(QString)));
  connect(&NexusInterface::instance(),
          SIGNAL(nxmDownloadURLsAvailable(QString, int, int, QVariant, QVariant, int)),
          this, SLOT(nxmDownloadURLs(QString, int, int, QVariant, QVariant, int)));
  connect(&NexusInterface::instance(), SIGNAL(needLogin()), &m_OrganizerCore,
          SLOT(nexusApi()));

  // MO2 Revamped: collection links open the collection's window
  m_OrganizerCore.setCollectionHandler([this](const QString& url) {
    QTimer::singleShot(0, this, [this, url] {
      openCollection(url);
    });
  });
  // MO2 Revamped: a .wabbajack from the command line opens its window
  m_OrganizerCore.setWabbajackHandler([this](const QString& path) {
    QTimer::singleShot(0, this, [this, path] {
      openWabbajackList(path);
    });
  });
  // the Nexus files a Wabbajack list waits for (free accounts click them)
  m_OrganizerCore.setWabbajackClaims([this](const QString& url) {
    return m_WabbajackDialog && m_WabbajackDialog->claimNxm(url);
  });
  // a list whose downloads ran when MO2 closed opens again
  QTimer::singleShot(0, this, [this] {
    const QString resume = WabbajackDialog::resumeList();
    if (!resume.isEmpty() && !m_WabbajackDialog) {
      openWabbajackList(resume);
    }
  });
  // the file links a collection waits for start without a notice each
  m_OrganizerCore.setCollectionClaims([this](const QString& url) {
    return m_CollectionDialog && m_CollectionDialog->claims(url);
  });
  // an instance made for a collection opens it at its first start, and goes on
  QTimer::singleShot(0, this, [this] {
    openPendingCollection();
  });

  connect(NexusInterface::instance().getAccessManager(),
          &NXMAccessManager::credentialsReceived, this, &MainWindow::updateWindowTitle);
  connect(NexusInterface::instance().getAccessManager(),
          &NXMAccessManager::credentialsReceived, this, [this](const APIUserAccount& user) {
            checkListingOwner(user, this, [this] {
              toggleRevampedEndorseState();
            });
            toggleRevampedEndorseState();
          });
  connect(&NexusInterface::instance(), &NexusInterface::requestsChanged, ui->statusBar,
          &StatusBar::setAPI);
  // MO2 Revamped: one calm notice when Nexus' limit pauses the requests (a
  // running collection says it in its own window instead)
  connect(&NexusInterface::instance(), &NexusInterface::requestsPaused, this,
          [this](const QDateTime& until) {
            MessageDialog::showMessage(
                tr("Nexus request limit reached: downloads continue by themselves at "
                   "%1.")
                    .arg((QDateTime::currentDateTimeUtc().secsTo(until) < 120
                         ? QLocale().toString(until.toLocalTime().time(),
                                              QStringLiteral("HH:mm:ss"))
                         : QLocale().toString(until.toLocalTime().time(),
                                              QLocale::ShortFormat))),
                this);
          });

  connect(ui->toolBar, SIGNAL(customContextMenuRequested(QPoint)), this,
          SLOT(toolBar_customContextMenuRequested(QPoint)));
  connect(ui->actionTool->menu(), &QMenu::aboutToShow, [&] {
    updateToolMenu();
  });
  connect(&m_PluginContainer, &PluginContainer::pluginEnabled, this,
          [this](IPlugin* plugin) {
            m_ToolMenuDirty = true;
            if (m_PluginContainer.implementInterface<IPluginModPage>(plugin)) {
              updateModPageMenu();
            }
          });
  connect(&m_PluginContainer, &PluginContainer::pluginDisabled, this,
          [this](IPlugin* plugin) {
            m_ToolMenuDirty = true;
            if (m_PluginContainer.implementInterface<IPluginModPage>(plugin)) {
              updateModPageMenu();
            }
          });
  connect(&m_PluginContainer, &PluginContainer::pluginRegistered, this,
          &MainWindow::onPluginRegistrationChanged);
  connect(&m_PluginContainer, &PluginContainer::pluginUnregistered, this,
          &MainWindow::onPluginRegistrationChanged);

  connect(&m_OrganizerCore, &OrganizerCore::modInstalled, this,
          &MainWindow::modInstalled);

  connect(&m_CategoryFactory, SIGNAL(nexusCategoryRefresh(CategoriesDialog*)), this,
          SLOT(refreshNexusCategories(CategoriesDialog*)));
  connect(&m_CategoryFactory, SIGNAL(categoriesSaved()), this, SLOT(categoriesSaved()));

  m_CheckBSATimer.setSingleShot(true);
  connect(&m_CheckBSATimer, SIGNAL(timeout()), this, SLOT(checkBSAList()));

  setFilterShortcuts(ui->modList, ui->modFilterEdit);
  setFilterShortcuts(ui->espList, ui->espFilterEdit);
  setFilterShortcuts(ui->downloadView, ui->downloadFilterEdit);
  setFilterShortcuts(ui->dataTree, ui->dataTabFilter);

  m_UpdateProblemsTimer.setSingleShot(true);
  connect(&m_UpdateProblemsTimer, &QTimer::timeout, this,
          &MainWindow::checkForProblemsAsync);
  connect(this, &MainWindow::checkForProblemsDone, this,
          &MainWindow::updateProblemsButton, Qt::ConnectionType::QueuedConnection);

  m_SaveMetaTimer.setSingleShot(false);
  connect(&m_SaveMetaTimer, SIGNAL(timeout()), this, SLOT(saveModMetas()));
  m_SaveMetaTimer.start(5000);

  FileDialogMemory::restore(settings);

  fixCategories();
  setupMark("connections");

  m_OrganizerCore.setUserInterface(this);
  connect(m_OrganizerCore.modList(), &ModList::showMessage, [=](auto&& message) {
    showMessage(message);
  });
  connect(m_OrganizerCore.modList(), &ModList::modRenamed,
          [=](auto&& oldName, auto&& newName) {
            modRenamed(oldName, newName);
          });
  connect(m_OrganizerCore.modList(), &ModList::modUninstalled, [=](auto&& name) {
    modRemoved(name);
  });
  connect(m_OrganizerCore.modList(), &ModList::fileMoved, [=](auto&&... args) {
    fileMoved(args...);
  });
  connect(m_OrganizerCore.installationManager(), &InstallationManager::modReplaced,
          [=](auto&& name) {
            modRemoved(name);
          });
  connect(m_OrganizerCore.downloadManager(), &DownloadManager::showMessage,
          [=](auto&& message) {
            showMessage(message);
          });
  for (const QString& fileName : m_PluginContainer.pluginFileNames()) {
    installTranslator(QFileInfo(fileName).baseName());
  }

  updateModPageMenu();
  setupMark("translators");

  // refresh profiles so the current profile can be activated
  refreshProfiles(false);
  setupMark("profiles");

  ui->profileBox->setCurrentText(m_OrganizerCore.currentProfile()->name());

  // with archive parsing on, the toggle keeps the state the Data tab restored;
  // it is only switched on when parsing is turned on in Settings
  if (settings.archiveParsing()) {
    ui->dataTabShowFromArchives->setEnabled(true);
  } else {
    ui->dataTabShowFromArchives->setCheckState(Qt::Unchecked);
    ui->dataTabShowFromArchives->setEnabled(false);
  }

  if (mo2r::wine::nativeWine() && !aetherisSession()) {
    new WineMaximizedFrame(this);
  }
  QApplication::instance()->installEventFilter(this);

  scheduleCheckForProblems();
  refreshExecutablesList();
  setupMark("executables");
  updatePinnedExecutables();
  resetActionIcons();
  processUpdates();
  setupMark("icons and updates");

  ui->modList->updateModCount();
  ui->espList->updatePluginCount();
  ui->statusBar->updateNormalMessage(m_OrganizerCore);
  setStartupDiagnosticPhase("mainwindow.construct.complete");
  setupMark("counts");
  log::debug("main window built: {}", setupTimes.join(QStringLiteral(", ")));
  writeStartupDiagnosticEvent("mainwindow.construct.complete");
}

void MainWindow::setupModList()
{
  ui->modList->setup(m_OrganizerCore, m_CategoryFactory, this, ui);

  connect(&ui->modList->actions(), &ModListViewActions::overwriteCleared, [=]() {
    scheduleCheckForProblems();
  });
  connect(&ui->modList->actions(), &ModListViewActions::originModified, this,
          &MainWindow::originModified);

  connect(m_OrganizerCore.modList(), &ModList::modPrioritiesChanged, [&]() {
    m_ArchiveListWriter.write();
  });
}

void MainWindow::resetActionIcons()
{
  // this is a bit of a hack
  //
  // the .qss files have historically set qproperty-icon by id and these ids
  // correspond to the QActions created in the .ui file
  //
  // the problem is that QActions do not support having their icon property
  // set from a .qss because they're not widgets (they don't inherit from
  // QWidget), and styling only works on widget
  //
  // a QAction _does_ have an associated icon, it just can't be set from a .qss
  // file
  //
  // so here, a dummy QToolButton widget is created for each QAction and is
  // given the same name as the action, which makes it pick up the icon
  // specified in the .qss file
  //
  // that icon is then given to the widget used by the QAction (if it's some
  // sort of button, which typically happens on the toolbar) _and_ to the
  // QAction itself, which is used in the menu bar

  // QActions created from the .ui file are children of the main window
  for (QAction* action : findChildren<QAction*>()) {
    // creating a dummy button
    auto dummy = std::make_unique<QToolButton>();

    // reusing the action name
    dummy->setObjectName(action->objectName());

    // styling the button, this has to be done manually because the button is
    // never added anywhere
    style()->polish(dummy.get());

    // the button's icon may be null if it wasn't specified in the .qss file,
    // which can happen if the stylesheet just doesn't override icons, or for
    // other actions like the pinned custom executables
    const auto icon = dummy->icon();
    if (icon.isNull()) {
      continue;
    }

    // button associated with the action on the toolbar
    QWidget* actionWidget = ui->toolBar->widgetForAction(action);

    if (auto* actionButton = dynamic_cast<QAbstractButton*>(actionWidget)) {
      actionButton->setIcon(icon);
    }

    // the action's icon is used by the menu bar
    action->setIcon(icon);
  }

  applyFluentActionIcons();

  // update the button for the potentially new icon
  updateProblemsButton();
}

MainWindow::~MainWindow()
{
  try {
    m_OrganizerCore.setCollectionHandler({});
    m_OrganizerCore.setCollectionClaims({});
    // a window of its own, not a child of this one
    delete m_CollectionDialog.data();
    m_OrganizerCore.setWabbajackHandler({});
    m_OrganizerCore.setWabbajackClaims({});
    // closed first: a list still downloading is remembered for the next start
    if (m_WabbajackDialog) {
      m_WabbajackDialog->close();
    }
    delete m_WabbajackDialog.data();
    cleanup();
    // the answer to an endorsement on its way comes to this window: after a
    // restart in the same process the buttons waited for it for good
    s_endorseRequest = -1;

    m_OrganizerCore.setUserInterface(nullptr);

    delete ui;
    // this still filters the application's events while the children go
    ui = nullptr;
    // cov-exclude-begin: only for what the teardown above doesn't catch itself
  } catch (std::exception& e) {
    QMessageBox::critical(
        nullptr, tr("Crash on exit"),
        tr("MO2 crashed while exiting.  Some settings may not be saved.\n\nError: %1")
            .arg(e.what()),
        QMessageBox::Ok);
  }
  // cov-exclude-end
}

void MainWindow::updateWindowTitle(const APIUserAccount& user)
{
  //"\xe2\x80\x93" is an "em dash", a longer "-"
  // the MO2 Revamped release, not the 2.5.2 of the MO2 it is based on
  QString title = QString("%1 \xe2\x80\x93 Mod Organizer 2: Revamped v%2")
                      .arg(m_OrganizerCore.managedGame()->displayGameName(),
                           SelfUpdater::revampedVersionString());
  // Identify this layout to the compositor without changing the app version
  // used by the updater or the profile. Stock builds keep their original UI.
  if (aetherisSession()) {
    title.append(QStringLiteral("+aetheris"));
  }

  if (!user.name().isEmpty()) {
    const QString premium = (user.type() == APIUserAccountTypes::Premium ? "*" : "");
    title.append(QString(" (%1%2)").arg(user.name(), premium));
  }

  this->setWindowTitle(title);
}

void MainWindow::resizeLists(bool pluginListCustom)
{
  // ensure the columns aren't so small you can't see them any more
  for (int i = 0; i < ui->modList->header()->count(); ++i) {
    if (ui->modList->header()->sectionSize(i) < 10) {
      ui->modList->header()->resizeSection(i, 10);
    }
  }

  if (!pluginListCustom) {
    // resize plugin list to fit content
    for (int i = 0; i < ui->espList->header()->count(); ++i) {
      ui->espList->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    }
    ui->espList->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  }
}

void MainWindow::allowListResize()
{
  // allow resize on plugin list
  auto* header = ui->espList->header();

  // without a saved layout the name stretches (resizeLists()); it keeps doing
  // so, since its width at the first paint comes from a panel that isn't laid
  // out yet and would leave the names cut down to "..."
  const bool nameStretches =
      header->count() > 0 && header->sectionResizeMode(0) == QHeaderView::Stretch;

  // a layout saved before the switches: the name still takes what's left, and
  // the numbers keep just the room they need
  if (!nameStretches && header->count() > 0) {
    header->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < header->count(); ++i) {
      header->resizeSection(i, header->sectionSizeHint(i) + 14);
    }
  }

  for (int i = 1; i < header->count(); ++i) {
    // room for the sort arrow, which the contents' width leaves out: only for
    // a column measured from its contents, since a saved width already has it
    // and adding it again grew the columns at every start
    const bool measured = header->sectionResizeMode(i) == QHeaderView::ResizeToContents;
    header->setSectionResizeMode(i, QHeaderView::Interactive);
    if (measured && !header->isSectionHidden(i)) {
      header->resizeSection(i, header->sectionSize(i) + 14);
    }
  }
  header->setStretchLastSection(false);
}

void MainWindow::updateStyle(const QString&)
{
  if (auto* logBar = dynamic_cast<LogDockTitleBar*>(ui->logDock->titleBarWidget())) {
    logBar->themeChanged();
  }
  refreshExecutablesList();
  resetActionIcons();
  createEndorseMenu();
  toggleRevampedEndorseState();
  if (m_toolbarButtonGeometryInitialized) {
    stabilizeToolbarButtonGeometry(false);
  }
}

static void translateModMenus(QToolBar* bar)
{
  for (auto* action : bar->actions()) {
    if (action->objectName() == QStringLiteral("actionAllModsMenu")) {
      action->setText(QCoreApplication::translate("ModListContextMenu", "All mods"));
    } else if (action->objectName() == QStringLiteral("actionAddToListMenu")) {
      action->setText(QCoreApplication::translate("ModListContextMenu", "Add to list"));
    } else {
      continue;
    }
    action->setIconText(QLatin1Char(' ') + action->text());
  }
}

void MainWindow::setupToolbar()
{
  // Keep the existing Install button and its shortcut. Each additional menu
  // can be enabled independently in the current instance's toolbar settings.
  const QSettings saved(m_OrganizerCore.settings().filename(), QSettings::IniFormat);
  const auto addMenu = [&](const QString& name, const QString& key,
                           void (*populate)(QMenu*, ModListView*)) {
    auto* action = new QAction(ui->toolBar);
    action->setObjectName(name);
    action->setProperty("modToolbarSetting", key);
    ui->toolBar->insertAction(ui->actionModPage, action);
    setupActionMenu(action);
    action->setVisible(saved.value(key, false).toBool());
    connect(action->menu(), &QMenu::aboutToShow, this, [this, action, populate] {
      populate(action->menu(), ui->modList);
    });
  };
  addMenu(QStringLiteral("actionAllModsMenu"), QStringLiteral("Settings/toolbar_all_mods"),
          &ModListContextMenu::populateAllModsMenu);
  addMenu(QStringLiteral("actionAddToListMenu"), QStringLiteral("Settings/toolbar_add_to_list"),
          &ModListContextMenu::populateAddToListMenu);
  translateModMenus(ui->toolBar);

  setupActionMenu(ui->actionModPage);
  setupActionMenu(ui->actionTool);
  setupActionMenu(ui->actionHelp);
  setupActionMenu(ui->actionEndorseMO);

  createHelpMenu();
  createEndorseMenu();

  // Ctrl+N stays usable when the Nexus button leaves the command bar for the
  // mod page menu: the menu bar it is left in is hidden
  addAction(ui->actionNexus);
  // Ctrl+I opens the Tools menu, as Ctrl+H opens Help
  connect(ui->actionTool, &QAction::triggered, this, [this] {
    auto* button =
        qobject_cast<QToolButton*>(ui->toolBar->widgetForAction(ui->actionTool));
    if (button != nullptr && button->isVisible()) {
      button->showMenu();
    } else if (QMenu* menu = ui->actionTool->menu()) {
      // the button sits in the bar's overflow: open the menu under the bar
      menu->popup(ui->toolBar->mapToGlobal(QPoint(0, ui->toolBar->height())));
    }
  });

  // find last separator, add a spacer just before it so the icons are
  // right-aligned
  m_linksSeparator = nullptr;
  for (auto* a : ui->toolBar->actions()) {
    if (a->isSeparator()) {
      m_linksSeparator = a;
    }
  }

  if (m_linksSeparator) {
    auto* spacer = new QWidget(ui->toolBar);
    spacer->setSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Preferred);
    if (aetherisSession()) {
      spacer->setMinimumWidth(32);
    }
    ui->toolBar->insertWidget(m_linksSeparator, spacer);

  } else {
    log::warn("no separator found on the toolbar, icons won't be right-aligned");  // cov-exclude: the form's command bar has a separator
  }

  if (!InstanceManager::singleton().allowedToChangeInstance()) {
    ui->actionChange_Game->setVisible(false);
  }
}

void MainWindow::setupActionMenu(QAction* a)
{
  a->setMenu(new QMenu(this));

  auto* w = ui->toolBar->widgetForAction(a);
  if (auto* tb = dynamic_cast<QToolButton*>(w))
    tb->setPopupMode(QToolButton::InstantPopup);
}

// a narrow window must not push the command bar's right buttons (notifications,
// More) into its hidden overflow, nor cut the grouping choice: both ask for the
// room they take now. Called again whenever the bar's buttons change (pinned
// programs, the Nexus action, language, icon size); never wider than the screen
static void reserveRoomForControls(QWidget* window, QToolBar* bar, QComboBox* group)
{
  int barWidth = bar->sizeHint().width();
  if (QScreen* screen = window->screen()) {
    barWidth = std::min(barWidth, screen->availableGeometry().width() - 40);
  }
  // Under Aetheris the row can drop its labels. Let the actual contents
  // constrain the window instead of the widest possible toolbar.
  bar->setMinimumWidth((aetherisSession() || smallWineScreen(window)) ? 0 : barWidth);
  group->setMinimumWidth(group->sizeHint().width());
}

void MainWindow::updatePinnedExecutables()
{
  for (auto* a : ui->toolBar->actions()) {
    if (a->objectName().startsWith("custom__")) {
      ui->toolBar->removeAction(a);
      a->deleteLater();
    }
  }

  ui->menuRun->clear();

  bool hasLinks = false;

  for (const auto& exe : *m_OrganizerCore.executablesList()) {
    if (!exe.hide() && exe.isShownOnToolbar()) {
      hasLinks = true;

      // "&" in a title would turn the next letter into a mnemonic
      QAction* exeAction =
          new QAction(iconForExecutable(exe.binaryInfo().filePath()),
                      QString(exe.title()).replace(QLatin1Char('&'), QStringLiteral("&&")));

      exeAction->setObjectName(QString("custom__") + exe.title());
      exeAction->setStatusTip(exe.binaryInfo().filePath());

      if (!connect(exeAction, SIGNAL(triggered()), this, SLOT(startExeAction()))) {
        log::debug("failed to connect trigger?");  // cov-exclude: the signal and the slot are this program's own
      }

      if (m_linksSeparator) {
        ui->toolBar->insertAction(m_linksSeparator, exeAction);
      } else {
        // separator wasn't found, add it to the end
        ui->toolBar->addAction(exeAction);  // cov-exclude: the form's command bar has a separator
      }

      ui->menuRun->addAction(exeAction);
    }
  }

  if (hasLinks) {
    ui->menuRun->addSeparator();
  }

  // MO2 Revamped: the games that can start in a borderless window
  if (BorderlessWindow::supported(m_OrganizerCore.managedGame())) {
    auto* borderless = new QAction(tr("&Borderless window"), ui->menuRun);
    borderless->setCheckable(true);
    borderless->setChecked(BorderlessWindow::enabled(m_OrganizerCore));
    borderless->setToolTip(
        tr("The game starts in a window without a border that covers the screen, at "
           "its resolution. Turned off, the game gets back its display settings."));
    connect(borderless, &QAction::toggled, this, [this](bool checked) {
      BorderlessWindow::setEnabled(m_OrganizerCore, checked);
    });
    ui->menuRun->addAction(borderless);
    ui->menuRun->addSeparator();
  }
  ui->menuRun->addAction(m_LinkToolbar);
  ui->menuRun->addAction(m_LinkDesktop);
  ui->menuRun->addAction(m_LinkStartMenu);

  updateShortcutActionIcons();
  if (m_toolbarButtonGeometryInitialized) {
    stabilizeToolbarButtonGeometry(false);
  }
}

void MainWindow::updateToolbarMenu()
{
  ui->actionStatusBarToggle->setChecked(ui->statusBar->isVisible());

  const QSize iconSize = ui->toolBar->iconSize();
  ui->actionToolBarSmallIcons->setChecked(iconSize == toolbarIconSize(SmallToolbarSize));
  ui->actionToolBarMediumIcons->setChecked(iconSize ==
                                           toolbarIconSize(MediumToolbarSize));
  ui->actionToolBarLargeIcons->setChecked(iconSize == toolbarIconSize(LargeToolbarSize));

  ui->actionToolBarIconsOnly->setChecked(ui->toolBar->toolButtonStyle() ==
                                         Qt::ToolButtonIconOnly);
  ui->actionToolBarTextOnly->setChecked(ui->toolBar->toolButtonStyle() ==
                                        Qt::ToolButtonTextOnly);
  ui->actionToolBarIconsAndText->setChecked(ui->toolBar->toolButtonStyle() ==
                                            Qt::ToolButtonTextBesideIcon);
}

void MainWindow::updateViewMenu()
{
  ui->actionViewLog->setChecked(ui->logDock->isVisible());
}

QMenu* MainWindow::createPopupMenu()
{
  auto* m = new QMenu;

  // what is shown first, then the command bar's look in two submenus; the
  // command bar itself can't be hidden, it holds every main command
  m->addAction(ui->actionStatusBarToggle);
  m->addAction(ui->actionViewLog);
  m->addSeparator();

  // the submenus belong to the menu, so deleting it frees them too
  auto* size = m->addMenu(tr("Icon size"));
  size->addAction(ui->actionToolBarSmallIcons);
  size->addAction(ui->actionToolBarMediumIcons);
  size->addAction(ui->actionToolBarLargeIcons);

  auto* labels = m->addMenu(tr("Labels"));
  labels->addAction(ui->actionToolBarIconsOnly);
  labels->addAction(ui->actionToolBarTextOnly);
  labels->addAction(ui->actionToolBarIconsAndText);

  if (aetherisSession()) {
    m->addSeparator();
    auto* compact = m->addAction(QStringLiteral("Barra compacta de Aetheris (Linux)"));
    compact->setCheckable(true);
    compact->setChecked(ui->toolBar->property("aetherisCompact").toBool());
    connect(compact, &QAction::triggered, this, [this](bool on) {
      aetherisPreferences().setValue(QStringLiteral("CompactToolbar"), on);
      setAetherisBar(ui->toolBar, on);
      stabilizeToolbarButtonGeometry(true);
      updateProblemsButton();
    });
  }

  // make sure the actions are updated
  updateToolbarMenu();
  updateViewMenu();

  return m;
}

void MainWindow::on_actionStatusBarToggle_triggered()
{
  ui->statusBar->setVisible(!ui->statusBar->isVisible());
}

void MainWindow::on_actionToolBarSmallIcons_triggered()
{
  setToolbarSize(SmallToolbarSize);
}

void MainWindow::on_actionToolBarMediumIcons_triggered()
{
  setToolbarSize(MediumToolbarSize);
}

void MainWindow::on_actionToolBarLargeIcons_triggered()
{
  setToolbarSize(LargeToolbarSize);
}

void MainWindow::on_actionToolBarIconsOnly_triggered()
{
  setToolbarButtonStyle(Qt::ToolButtonIconOnly);
}

void MainWindow::on_actionToolBarTextOnly_triggered()
{
  setToolbarButtonStyle(Qt::ToolButtonTextOnly);
}

void MainWindow::on_actionToolBarIconsAndText_triggered()
{
  setToolbarButtonStyle(Qt::ToolButtonTextBesideIcon);
}

void MainWindow::on_actionViewLog_triggered()
{
  ui->logDock->setVisible(!ui->logDock->isVisible());
}

void MainWindow::setToolbarSize(const QSize& requested)
{
  const QSize s = toolbarIconSize(requested);
  for (auto* action : ui->toolBar->actions()) {
    if (auto* button = qobject_cast<QToolButton*>(
            ui->toolBar->widgetForAction(action))) {
      button->setMinimumSize(0, 0);
      button->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
      button->setProperty("mo2RevampedToolbarButtonSize", QVariant());
    }
  }

  for (auto* tb : findChildren<QToolBar*>()) {
    tb->setIconSize(s);
  }

  stabilizeToolbarButtonGeometry(true);

  // Rebuild the notification badge at the new toolbar icon size so it keeps
  // the same alignment and visual weight as the neighboring actions.
  updateProblemsButton();
}

void MainWindow::setToolbarButtonStyle(Qt::ToolButtonStyle s)
{
  for (auto* action : ui->toolBar->actions()) {
    if (auto* button = qobject_cast<QToolButton*>(
            ui->toolBar->widgetForAction(action))) {
      button->setMinimumSize(0, 0);
      button->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
      button->setProperty("mo2RevampedToolbarButtonSize", QVariant());
    }
  }

  for (auto* tb : findChildren<QToolBar*>()) {
    tb->setToolButtonStyle(s);
  }

  stabilizeToolbarButtonGeometry(true);
}

void MainWindow::stabilizeToolbarButtonGeometry(bool recapture)
{
  constexpr auto SizeProperty = "mo2RevampedToolbarButtonSize";
  const bool compact = ui->toolBar->property("aetherisCompact").toBool();
  int tallest = 0;

  auto* toolbarLayout = ui->toolBar->layout();
  if (recapture) {
    // Capture the active theme's geometry after the initial stylesheet has
    // been applied. MainWindow is constructed before MOApplication selects it.
    m_toolbarContentsMargins = ui->toolBar->contentsMargins();
    m_toolbarLayoutSpacing = toolbarLayout ? toolbarLayout->spacing() : -1;
  } else {
    // Reapplying a stylesheet can reset the toolbar layout even when both
    // themes use the same metrics. Restore the geometry captured at startup.
    ui->toolBar->setContentsMargins(m_toolbarContentsMargins);
    if (toolbarLayout) {
      toolbarLayout->setSpacing(m_toolbarLayoutSpacing);
    }
  }

  for (auto* action : ui->toolBar->actions()) {
    auto* button = qobject_cast<QToolButton*>(
        ui->toolBar->widgetForAction(action));
    if (!button) {
      continue;
    }

    if (aetherisSession()) {
      // Keep the notification counter at its native resolution.
      const QSize chosen = ui->toolBar->iconSize();
      const int compactSize = chosen.height() <= 16 ? 14 : chosen.height() <= 20 ? 16 : 20;
      const int pixels = action == ui->actionNotifications ? std::max(compactSize, 16) : compactSize;
      button->setIconSize(compact ? QSize(pixels, pixels) : chosen);
    }
    QSize stableSize = button->property(SizeProperty).toSize();
    if (recapture || !stableSize.isValid()) {
      button->setMinimumSize(0, 0);
      button->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
      stableSize = button->sizeHint();
      if (!stableSize.isValid()) {
        continue;  // cov-exclude: a tool button always has a size hint
      }
      button->setProperty(SizeProperty, stableSize);
    }

    button->setFixedSize(stableSize);
    if (action->isVisible()) {
      tallest = std::max(tallest, stableSize.height());
    }
  }

  if (compact) {
    // The title buttons are 36 screen pixels tall. Qt uses logical units
    // under Proton. Give larger fonts room rather than clipping the text.
    const int height = qRound(36.0 / ui->toolBar->devicePixelRatioF());
    ui->toolBar->setFixedHeight(std::max(height, tallest + 1));
  }
  if (compact || smallWineScreen(this)) {
    fitWineBar(ui->toolBar);
  }

  reserveRoomForControls(this, ui->toolBar, ui->groupCombo);
}

void MainWindow::on_centralWidget_customContextMenuRequested(const QPoint& pos)
{
  // this allows for getting the context menu even if both the menubar and all
  // the toolbars are hidden; an alternative is the Alt key handled in
  // keyPressEvent() below

  // the custom context menu event bubbles up to here if widgets don't actually
  // process this, which would show the menu when right-clicking button, labels,
  // etc.
  //
  // only show the context menu when right-clicking on the central widget
  // itself, which is basically just the outer edges of the main window
  //
  // MO2 Revamped: pos is in the central widget's coordinates; asked of the
  // window, it named what is a command bar higher and the menu didn't open
  if (ui->centralWidget->childAt(pos) != nullptr) {
    return;
  }

  // the menu has no parent; it goes when it closes
  std::unique_ptr<QMenu> menu(createPopupMenu());
  menu->exec(ui->centralWidget->mapToGlobal(pos));
}

void MainWindow::scheduleCheckForProblems()
{
  if (!m_UpdateProblemsTimer.isActive()) {
    m_UpdateProblemsTimer.start(500);
  }
}

void MainWindow::updateProblemsButton()
{
  const std::size_t numProblems = m_NumberOfProblems;

  if (numProblems > 0) {
    ui->actionNotifications->setToolTip(
        tr("There are notifications to read") + QStringLiteral(" (%1)").arg(numProblems));
  } else {
    ui->actionNotifications->setToolTip(
        tr("There are no notifications. Open it to see what is checked."));
  }

  const QIcon icon = fluentNotificationIcon(numProblems);
  // MO2 Revamped: opens with nothing to read too, and says what is checked
  ui->actionNotifications->setEnabled(true);
  ui->actionNotifications->setIcon(icon);
  if (auto* button = qobject_cast<QAbstractButton*>(
          ui->toolBar->widgetForAction(ui->actionNotifications))) {
    button->setIcon(icon);
  }
  // may be null very early when MO is starting
  if (ui->statusBar) {
    ui->statusBar->setNotifications(numProblems > 0);
  }
}

QFuture<void> MainWindow::checkForProblemsAsync()
{
  // MO2 Revamped: kept, so the window isn't deleted under a running check
  m_ProblemChecks.removeIf([](const QFuture<void>& f) {
    return f.isFinished();
  });
  // MO2 Revamped: the Python plugins' checks run here, on the interface thread.
  // On the worker one held the GIL while it asked for the mod list
  // (ModInfo's lock), while this thread held that lock refreshing a mod just
  // installed and waited for the GIL: a collection stopped for good after a
  // few dozen mods
  std::size_t proxied = 0;
  for (QObject* pluginObj : m_PluginContainer.plugins<QObject>()) {
    IPlugin* plugin = qobject_cast<IPlugin*>(pluginObj);
    if (plugin == nullptr || m_PluginContainer.requirements(plugin).proxy() == nullptr ||
        !m_PluginContainer.isEnabled(plugin)) {
      continue;
    }
    if (auto* diagnose = qobject_cast<IPluginDiagnose*>(pluginObj)) {
      QElapsedTimer took;
      took.start();
      try {
        proxied += diagnose->activeProblems().size();
      } catch (const std::exception& e) {
        log::warn("problem check of {} failed: {}", plugin->name(), e.what());
      }
      // they hold the interface thread: name the slow ones
      if (took.elapsed() >= 20) {
        log::debug("problem check of {}: {} ms", plugin->name(), took.elapsed());
      }
    }
  }
  // MO2 Revamped: the organizer's own notification for the files of a
  // Wabbajack list's manual steps, read here too (the instance's ini and the
  // game's folder, not from the worker)
  if (Wabbajack::manualFilesReminder(m_OrganizerCore) > 0) {
    ++proxied;
  }
  m_ProxiedProblems = proxied;
  auto future = QtConcurrent::run([this]() {
    checkForProblemsImpl();
  });
  m_ProblemChecks.append(future);
  return future;
}

void MainWindow::checkForProblemsImpl()
{
  m_ProblemsCheckRequired = true;

  std::scoped_lock lk(m_CheckForProblemsMutex);

  // another thread might already have checked while this one was waiting on the lock
  if (m_ProblemsCheckRequired) {
    m_ProblemsCheckRequired = false;
    TimeThis tt("MainWindow::checkForProblemsImpl()");
    // the Python plugins' count, made on the interface thread
    size_t numProblems = m_ProxiedProblems;
    for (QObject* pluginObj : m_PluginContainer.plugins<QObject>()) {
      IPlugin* plugin = qobject_cast<IPlugin*>(pluginObj);
      if (plugin != nullptr && m_PluginContainer.requirements(plugin).proxy() != nullptr) {
        continue;
      }
      if (plugin == nullptr || m_PluginContainer.isEnabled(plugin)) {
        IPluginDiagnose* diagnose = qobject_cast<IPluginDiagnose*>(pluginObj);
        if (diagnose != nullptr)
          numProblems += diagnose->activeProblems().size();
      }
    }
    m_NumberOfProblems = numProblems;
    emit checkForProblemsDone();
  }
}

void MainWindow::about()
{
  for (IPluginTool* tool : m_PluginContainer.plugins<IPluginTool>()) {
    // name() is not translated, unlike displayName()
    if (tool == nullptr || !m_PluginContainer.isEnabled(tool) ||
        tool->name().compare(QStringLiteral("MO2 Revamped Information"),
                             Qt::CaseInsensitive) != 0) {
      continue;
    }

    tool->setParentWidget(this);
    try {
      tool->display();
      return;
    } catch (const std::exception& e) {
      reportError(tr("Plugin \"%1\" failed: %2")
                      .arg(tool->localizedName())
                      .arg(e.what()));
    } catch (...) {
      reportError(tr("Plugin \"%1\" failed").arg(tool->localizedName()));
    }
    return;
  }

  const auto* game = m_OrganizerCore.managedGame();
  const bool eldenRingEdition =
      game && game->gameShortName().compare("eldenring", Qt::CaseInsensitive) == 0;
  // both versions: the release, and the MO2 it is based on, also in the text
  // copied for a bug report
  AboutDialog(QStringLiteral("%1 (MO2 %2)")
                  .arg(SelfUpdater::revampedVersionString(),
                       m_OrganizerCore.getVersion().displayString(3)),
              this, eldenRingEdition)
      .exec();
}

void MainWindow::createEndorseMenu()
{
  auto* menu = ui->actionEndorseMO->menu();
  if (!menu) {
    // shouldn't happen
    return;  // cov-exclude: setupToolbar() makes the menu before the first call
  }

  menu->setObjectName(QStringLiteral("revampedEndorseMenu"));
  menu->setToolTipsVisible(true);
  menu->clear();
  // Menus start without a section: the theme draws sections as plain dividers
  // (no title), so a leading one only adds a stray line above the first item.
  QAction* endorseAction = new QAction(
      makeEndorsementMenuIcon(
          QStringLiteral(":/MO/gui/contextmenu/endorse.svg")),
      tr("Endorse MO2 Revamped"), menu);
  endorseAction->setObjectName(QStringLiteral("revampedEndorseAction"));
  endorseAction->setToolTip(
      tr("Record your endorsement for MO2 Revamped on Nexus Mods."));
  connect(endorseAction, SIGNAL(triggered()), this, SLOT(actionEndorseMO()));
  menu->addAction(endorseAction);

  QAction* wontEndorseAction = new QAction(
      makeEndorsementMenuIcon(
          QStringLiteral(":/MO/gui/contextmenu/wont-endorse.svg")),
      tr("Won't Endorse"), menu);
  wontEndorseAction->setObjectName(QStringLiteral("revampedWontEndorseAction"));
  wontEndorseAction->setToolTip(
      tr("Record that you do not endorse this listing."));
  connect(wontEndorseAction, SIGNAL(triggered()), this, SLOT(actionWontEndorseMO()));
  menu->addAction(wontEndorseAction);
}

void MainWindow::createHelpMenu()
{
  auto* menu = ui->actionHelp->menu();
  if (!menu) {
    // this happens on startup because languageChanged() (which calls this) is
    // called before the menus are actually created
    return;
  }

  menu->setObjectName(QStringLiteral("revampedHelpMenu"));
  menu->setToolTipsVisible(true);
  menu->clear();

  const auto* game = m_OrganizerCore.managedGame();
  const bool isEldenRing = EldenRingSaveSettings::supports(game);

  // the guide to every part of MO2 Revamped, for every game
  QAction* revampedGuideAction = new QAction(tr("MO2 Revamped guide"), menu);
  revampedGuideAction->setObjectName(QStringLiteral("revampedGuideAction"));
  revampedGuideAction->setIcon(FluentIcons::glyph(0xE897));
  revampedGuideAction->setToolTip(
      tr("First steps, and short help on every part of MO2 Revamped and on this "
         "game."));
  // the page about this game's own plugin, when MO2 Revamped has one
  const QString gameTopic = RevampedGuide::gameTopic(game);
  // what the guide's buttons ask for, once it has closed
  const auto guideHandler = [this](const QString& id) {
    if (id.startsWith(QLatin1String("settings:"))) {
      // SettingsDialog::exec() starts on that page
      qApp->setProperty("revampedSettingsStartPage", id.mid(9));
      on_actionSettings_triggered();
    } else if (id == QLatin1String("instances")) {
      on_actionChange_Game_triggered();
    } else if (id == QLatin1String("install")) {
      ui->actionInstallMod->trigger();
    } else if (id == QLatin1String("profiles")) {
      on_actionAdd_Profile_triggered();
    } else if (id == QLatin1String("executables")) {
      on_actionModify_Executables_triggered();
    } else if (id == QLatin1String("collections")) {
      browseCollections();
    } else if (id == QLatin1String("wabbajack")) {
      browseWabbajackLists();
    } else if (id == QLatin1String("game-guide")) {
      showEldenRingGuide();
    } else if (id == QLatin1String("bugreport")) {
      if (auto* report = findChild<QAction*>(QStringLiteral("mo2RevampedDiagnosticsAction"))) {
        report->trigger();
      } else {
        // the report is made by the MO2 Revamped Information plugin
        QMessageBox::information(
            this, tr("Create bug report"),
            tr("The bug report comes from the MO2 Revamped Information plugin, which "
               "is turned off. Turn it on in Settings > Plugins and restart MO2."));
      }
    }
  };
  connect(revampedGuideAction, &QAction::triggered, this, [this, guideHandler, gameTopic] {
    RevampedGuide::show(this, {}, guideHandler, gameTopic);
  });
  menu->addAction(revampedGuideAction);

  if (!gameTopic.isEmpty()) {
    QAction* gameHelpAction = new QAction(tr("Help for %1").arg(game->gameName()), menu);
    gameHelpAction->setObjectName(QStringLiteral("revampedGameHelpAction"));
    gameHelpAction->setIcon(FluentIcons::glyph(0xE7FC));
    gameHelpAction->setToolTip(
        tr("What MO2 Revamped does for this game, and its usual problems."));
    connect(gameHelpAction, &QAction::triggered, this, [this, gameTopic, guideHandler] {
      RevampedGuide::show(this, gameTopic, guideHandler, gameTopic);
    });
    menu->addAction(gameHelpAction);
  }

  if (isEldenRing) {
    QAction* guideAction = new QAction(gameGuideTitle(game), menu);
    guideAction->setObjectName(QStringLiteral("eldenRingGuideAction"));
    guideAction->setIcon(FluentIcons::glyph(0xE82D));  // a book
    guideAction->setToolTip(
        tr("Learn about profiles, archive layouts, native DLLs, and save profiles."));
    connect(guideAction, &QAction::triggered, this,
            [this] { showEldenRingGuide(); });
    menu->addAction(guideAction);
  }

  addMenuSection(menu, tr("Resources"));

  // the original MO2 documentation still covers everything Revamped keeps
  QAction* documentationAction = new QAction(tr("Mod Organizer 2 documentation"), menu);
  documentationAction->setObjectName(QStringLiteral("mo2DocumentationAction"));
  documentationAction->setIcon(FluentIcons::glyph(MenuGlyphs::Document));
  documentationAction->setToolTip(
      tr("Open the Mod Organizer 2 documentation and guides."));
  connect(documentationAction, &QAction::triggered, this, [] {
    shell::Open(QUrl("https://modorganizer2.github.io/"));
  });
  menu->addAction(documentationAction);

  QAction* mo2GitHubAction = new QAction(tr("Mod Organizer 2 on GitHub"), menu);
  mo2GitHubAction->setObjectName(QStringLiteral("mo2GitHubAction"));
  // the same as MO2 Revamped's entry
  mo2GitHubAction->setIcon(FluentIcons::glyph(0xE8A7));
  mo2GitHubAction->setToolTip(tr("Open the original Mod Organizer 2 project on GitHub."));
  connect(mo2GitHubAction, &QAction::triggered, this, [] {
    shell::Open(QUrl("https://github.com/ModOrganizer2/modorganizer"));
  });
  menu->addAction(mo2GitHubAction);

  QAction* whatsThisAction = new QAction(tr("Help on the interface"), menu);
  whatsThisAction->setObjectName(QStringLiteral("whatsThisAction"));
  whatsThisAction->setIcon(
      FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/help.svg")));
  whatsThisAction->setToolTip(
      tr("Click this, then any part of the window to read what it does."));
  connect(whatsThisAction, &QAction::triggered, this, [] {
    QWhatsThis::enterWhatsThisMode();
  });
  menu->addAction(whatsThisAction);

  // the way back after closing the log: the window has no menu bar
  ui->actionViewLog->setText(tr("Log panel"));
  ui->actionViewLog->setIcon(FluentIcons::glyph(0xE9D9));
  menu->addAction(ui->actionViewLog);
  // whatsThisAction belongs to the menu: the next rebuild drops this connection
  connect(menu, &QMenu::aboutToShow, whatsThisAction, [this] {
    ui->actionViewLog->setChecked(ui->logDock->isVisible());
  });

  if (game && !game->getSupportURL().isEmpty()) {
    QAction* gameSupportAction = new QAction(tr("Game support wiki"), menu);
    gameSupportAction->setObjectName(QStringLiteral("gameSupportWikiAction"));
    gameSupportAction->setIcon(
        FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/mod-page.svg")));
    gameSupportAction->setToolTip(
        tr("Open the game-specific modding reference provided by its MO2 plugin."));
    connect(gameSupportAction, SIGNAL(triggered()), this, SLOT(gameSupportTriggered()));
    menu->addAction(gameSupportAction);
  }

  addMenuSection(menu, tr("Support"));

  QAction* issueAction = new QAction(tr("Report a problem"), menu);
  issueAction->setObjectName(QStringLiteral("revampedIssueAction"));
  issueAction->setIcon(
      FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/status/warning.svg")));
  issueAction->setToolTip(
      tr("Open the MO2 Revamped issue tracker on GitHub."));
  connect(issueAction, SIGNAL(triggered()), this, SLOT(issueTriggered()));
  menu->addAction(issueAction);

  // the report is made by the MO2 Revamped Information plugin
  QAction* reportAction = new QAction(tr("Create bug report"), menu);
  reportAction->setObjectName(QStringLiteral("revampedBugReportAction"));
  reportAction->setIcon(FluentIcons::glyph(0xEBE8));
  reportAction->setToolTip(
      tr("Preview the logs and versions, save the ZIP or copy the summary. "
         "Check each file for private information before sharing."));
  const auto diagnosticsAction = [this] {
    return findChild<QAction*>(QStringLiteral("mo2RevampedDiagnosticsAction"));
  };
  connect(reportAction, &QAction::triggered, this, [diagnosticsAction] {
    if (QAction* action = diagnosticsAction()) {
      action->trigger();
    }
  });
  connect(menu, &QMenu::aboutToShow, reportAction, [reportAction, diagnosticsAction] {
    reportAction->setVisible(diagnosticsAction() != nullptr);
  });
  menu->addAction(reportAction);

  // MO2 Revamped: Tester mode, made by the Tester mode plugin
  // (plugins/mo2_revamped_tester)
  QAction* testerAction = new QAction(tr("Help test MO2 Revamped…"), menu);
  testerAction->setObjectName(QStringLiteral("revampedTesterModeAction"));
  testerAction->setIcon(FluentIcons::glyph(0xE9D9));
  testerAction->setToolTip(
      tr("Record a test session, see what to try in each game and create a test "
         "report."));
  const auto testerPluginAction = [this] {
    return findChild<QAction*>(QStringLiteral("mo2RevampedTesterAction"));
  };
  connect(testerAction, &QAction::triggered, this, [testerPluginAction] {
    if (QAction* action = testerPluginAction()) {
      action->trigger();
    }
  });
  connect(menu, &QMenu::aboutToShow, testerAction, [testerAction, testerPluginAction] {
    testerAction->setVisible(testerPluginAction() != nullptr);
  });
  menu->addAction(testerAction);

  menu->addSeparator();
  menu->addAction(ui->actionUpdate);
  menu->addAction(ui->actionEndorseMO);

  addMenuSection(menu, tr("About"));
  QAction* revampedAboutAction =
      menu->addAction(tr("About MO2 Revamped"), this, SLOT(about()));
  revampedAboutAction->setObjectName(QStringLiteral("mo2RevampedAboutAction"));
  revampedAboutAction->setIcon(
      FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/status/about-revamped.svg")));
  revampedAboutAction->setToolTip(
      tr("Show MO2 Revamped information, components, and credits."));

  QAction* aboutQtAction = menu->addAction(tr("About Qt"), this, [this] {
    AboutDialog::showAboutQt(this);
  });
  aboutQtAction->setObjectName(QStringLiteral("aboutQtAction"));
    aboutQtAction->setIcon(FluentIcons::glyph(0xE946));

  aboutQtAction->setToolTip(tr("Show the version and license of the Qt framework."));

  if (m_fluentOverflowAction != nullptr) {
    m_fluentOverflowAction->setMenu(menu);
  }
}

void MainWindow::showEvent(QShowEvent* event)
{
  QMainWindow::showEvent(event);

  if (!m_WasVisible) {
    // no control looks focused on opening; Tab still reaches the first one
    setFocus(Qt::OtherFocusReason);

    logDragDropState();

    ui->modList->refreshFilters();
    // the floating log's window opens where it was left: known before
    // readSettings() shows a log left floating
    if (auto* logBar = dynamic_cast<LogDockTitleBar*>(ui->logDock->titleBarWidget())) {
      const QSettings saved(m_OrganizerCore.settings().filename(), QSettings::IniFormat);
      logBar->setFloatPlacement(saved.value("Settings/fluent_v4_log_float_placement").toString());
    }
    readSettings();
    // readSettings() restores the mod-list header state. Install its
    // responsive sizing after that restore so the saved state cannot put the
    // Mod Name section back into a non-interactive resize mode.
    new ResponsiveColumnSizer(ui->modList, this);

    // the command bar and the grouping choice keep their room once the
    // theme has sized them (see reserveRoomForControls())
    QTimer::singleShot(0, this, [this] {
      reserveRoomForControls(this, ui->toolBar, ui->groupCombo);
    });

    // Fluent v4 keeps the log folded to its one-line summary unless it was
    // left open last time
    if (auto* logBar = dynamic_cast<LogDockTitleBar*>(ui->logDock->titleBarWidget());
        logBar != nullptr) {
      const QString file = m_OrganizerCore.settings().filename();
      constexpr auto logExpandedKey = "Settings/fluent_v4_log_expanded";
      constexpr auto logHeightKey   = "Settings/fluent_v4_log_height";
      const QSettings saved(file, QSettings::IniFormat);
      if (!saved.value(logExpandedKey, false).toBool()) {
        const int height = saved.value(logHeightKey, 0).toInt();
        QTimer::singleShot(0, logBar, [logBar, height] { logBar->foldAtStart(height); });
      }
      // folded, the dock is saved at its folded height: the height it opens
      // to is kept here
      logBar->expandedChanged = [file, logBar](bool expanded) {
        QSettings settings(file, QSettings::IniFormat);
        settings.setValue("Settings/fluent_v4_log_expanded", expanded);
        if (!expanded) {
          settings.setValue("Settings/fluent_v4_log_height", logBar->expandedHeight());
        }
      };
    }

    // connected once the window is shown: the themes MOApplication applies
    // before that (the instance's own, the first start's question) are in
    // place for the first show's resetActionIcons() below
    //
    // MO2 Revamped: MOApplication applies a new style from a queued
    // connection, so styleChanged reached updateStyle() first and the action
    // icons, the executables' icons and the floating log's title bar were
    // redone in the old theme. updateStyle() now runs once the theme is in
    // place, edits to the theme's file included
    UserTheme::whenApplied(this, [this] {
      updateStyle({});
    });

    // Let the first stylesheet/layout pass finish before capturing geometry.
    // The application stylesheet is selected after construction, and Qt may
    // still be polishing toolbar buttons during this show event.
    QTimer::singleShot(0, this, [this] {
      resetActionIcons();
      if (auto* toolbarLayout = ui->toolBar->layout()) {
        toolbarLayout->activate();
      }
      stabilizeToolbarButtonGeometry(true);
      m_toolbarButtonGeometryInitialized = true;
    });

    // Validation may have finished during startup or arrive after the window
    // shows. Neither the guide nor a pending collection should wait for Nexus.
    QTimer::singleShot(0, this, [this] {
      auto& settings = m_OrganizerCore.settings();
      if (settings.firstStart()) {
        settings.setFirstStart(false);
      }
      connect(NexusInterface::instance().getAccessManager(),
              &NXMAccessManager::credentialsReceived, this, [this] {
                QTimer::singleShot(0, this, &MainWindow::syncCategoriesWhenReady);
              });
      applyCachedNexusCategories();
      syncCategoriesWhenReady();
    });

    QTimer::singleShot(0, this, [this] {
      offerReplacedModsRecovery();
    });
    QTimer::singleShot(0, this, [this] {
      offerScriptExtenderLaunch();
    });
    // an instance made from a Wabbajack list: what its guide still asks of
    // you, once, before the first Run
    QTimer::singleShot(0, this, [this] {
      Wabbajack::showListNotice(this, m_OrganizerCore);
      scheduleCheckForProblems();
    });

    m_OrganizerCore.settings().widgets().restoreIndex(ui->groupCombo);

    // starts a helper program; nothing here waits for it, so not while the
    // window is coming up
    QTimer::singleShot(250, this, [this] {
      // MO2 Revamped: a Nolvus instance leaves the nxm:// handler as it is;
      // Settings > Nexus still registers it on request
      if (Nolvus::skipsNxmRegistration(m_OrganizerCore.settings().filename())) {
        log::debug("Nolvus instance: not registering for nxm:// links");
        return;
      }
      m_OrganizerCore.settings().nexus().registerAsNXMHandler(false);
    });
    m_WasVisible = true;
    updateProblemsButton();

    QTimer::singleShot(3000, this, [this] {
      noticeLastCrash();
    });
    offerFirstSteps();

    // notify plugins that the MO2 is ready
    m_PluginContainer.startPlugins(this);

    // forces a log list refresh to display startup logs
    //
    // since the log list is not visible until this point, the automatic
    // resize of columns seems to break the log list (since Qt 5.15.1 or
    // 5.15.2), an make the list empty on startup (in debug the list is not
    // empty because some logs are added after the log list becomes visible)
    //
    // the reset() forces a re-computation of the column size, thus properly
    // the logs that are already in the log model
    //
    ui->logList->reset();
    ui->logList->scrollToBottom();
  }
}

void MainWindow::paintEvent(QPaintEvent* event)
{
  if (m_FirstPaint) {
    allowListResize();
    m_FirstPaint = false;
  }

  QMainWindow::paintEvent(event);
}

void MainWindow::onBeforeClose()
{
  storeSettings();
}

void MainWindow::requestRestartFromPlugin()
{
  if (!ExitModOrganizer(Exit::Restart)) {
    QMessageBox::information(
        this, tr("Restart not started"),
        tr("The save route remains saved, but Mod Organizer could not restart "
           "right now. Restart Mod Organizer manually before launching the game."));
  }
}

bool MainWindow::reloadProfileFromPlugin()
{
  Profile* profile = m_OrganizerCore.currentProfile();
  if (profile == nullptr) {
    return false;
  }

  log::info("reloading profile '{}' for a plugin", profile->name());
  if (profile->exists()) {
    m_OrganizerCore.saveCurrentLists();
  }

  // the same steps as choosing a profile in the profile box; MO2's lock keeps
  // plugins' windows closed while a program it started runs
  m_OrganizerCore.setCurrentProfile(profile->name(), true);
  m_SavesTab->refreshSaveList();
  m_OrganizerCore.refresh();
  ui->modList->updateModCount();
  ui->espList->updatePluginCount();
  ui->statusBar->updateNormalMessage(m_OrganizerCore);

  auto saveGames = m_OrganizerCore.gameFeatures().gameFeature<LocalSavegames>();
  if (saveGames != nullptr) {
    if (saveGames->prepareProfile(m_OrganizerCore.currentProfile())) {
      m_SavesTab->refreshSaveList();
    }
  }

  return true;
}

void MainWindow::closeEvent(QCloseEvent* event)
{
  if (isVisible()) {
    // this is messy
    //
    // the main problem this is solving is when closing MO, then getting the
    // lock overlay because processes are still running, then pressing the X
    // again
    //
    // in this case, closeEvent() is _not_ called for the second event and the
    // window is immediately hidden
    //
    // this always saves the settings here; in the event where a lock overlay
    // is then shown, it might save settings multiple times, but it's harmless
    onBeforeClose();
  }

  // this happens for two reasons:
  //  1) the user requested to close the window, such as clicking the X
  //  2) close() is called in runApplication() after application.exec()
  //     returns, which happens when qApp->exit() is called
  //
  // the window must never actually close for 1), because settings haven't been
  // saved yet: the state of many widgets is saved to the ini, which relies on
  // the window still being onscreen (or else everything is considered hidden)
  //
  // for 2), the settings have been saved and the window can just close

  if (ModOrganizerCanCloseNow()) {
    // the user has confirmed if necessary and all settings have been saved,
    // just close it
    QMainWindow::closeEvent(event);
    return;
  }

  if (UILocker::instance().locked()) {
    // don't bother asking the user to confirm if the ui is already locked
    event->ignore();
    ExitModOrganizer(Exit::Force);
    return;
  }

  if (ModOrganizerExiting()) {
    // ignore repeated attempts
    event->ignore();
    return;
  }

  // never close the window because settings might need to be changed
  event->ignore();

  // start the process of exiting, which may require confirmation by calling
  // canExit(), among other things
  ExitModOrganizer();
}

bool MainWindow::canExit()
{
  // MO2 Revamped: a Wabbajack list being installed stops, when the user says, and
  // only once nothing below refuses the quit: it goes on until then
  if (m_WabbajackDialog && m_WabbajackDialog->isInstalling()) {
    if (QMessageBox::question(this, tr("Wabbajack list"),
                              tr("A Wabbajack list is being installed. Stop it and quit? "
                                 "Installing it again into the same folder starts over."),
                              QMessageBox::Yes | QMessageBox::Cancel) != QMessageBox::Yes) {
      return false;
    }
  }

  // MO2 Revamped: a collection's install extracts with no window of its own
  // in front, so the main window can be closed in the middle of it
  // a collection's step on a worker (a bundled mod extracted, files hashed)
  // too: quitting then ended its wait loop and froze the window on the join
  if (m_OrganizerCore.installationManager()->isRunning() ||
      (m_CollectionDialog && m_CollectionDialog->isWaiting())) {
    QMessageBox::information(this, tr("Installation in progress"),
                             tr("A mod is being installed. Close Mod Organizer once "
                                "it has finished."));
    return false;
  }

  if (m_OrganizerCore.downloadManager()->downloadsInProgressNoPause()) {
    if (QMessageBox::question(
            this, tr("Downloads in progress"),
            tr("There are still downloads in progress, do you really want to quit?"),
            QMessageBox::Yes | QMessageBox::Cancel) == QMessageBox::Cancel) {
      return false;
    } else {
      m_OrganizerCore.downloadManager()->pauseAll();
    }
  }

  const auto r = m_OrganizerCore.waitForAllUSVFSProcesses();
  if (r == ProcessRunner::Cancelled) {
    return false;
  }

  // MO2 Revamped: quitting for certain (an install still going was agreed above)
  if (m_WabbajackDialog && m_WabbajackDialog->isInstalling()) {
    m_WabbajackDialog->stopInstallAndWait();
  }

  setCursor(Qt::WaitCursor);
  // Finish queued profile writes while the event loop and the plugin model
  // are still alive. After exit the refresher's completion cannot be delivered.
  // A refresh can rebuild the archive tree from disk. Flush edits first,
  // then any list scheduled by the rebuild, before the window is destroyed.
  m_ArchiveListWriter.writeImmediately(true);
  m_OrganizerCore.waitForDirectoryRefresh();
  m_ArchiveListWriter.writeImmediately(true);
  return true;
}

void MainWindow::cleanup()
{
  // starting the engine just to clear it would cost a moment at every close
  if (s_webEnginePrepared) {
    QWebEngineProfile::defaultProfile()->clearAllVisitedLinks();
  }

  m_SaveMetaTimer.stop();
  try {
    m_MetaSave.waitForFinished();
    // cov-exclude-begin: the save catches each mod's own errors (saveModMetas())
  } catch (const std::exception& e) {
    log::error("saving the mods' meta.ini failed: {}", e.what());
  }
  // cov-exclude-end

  m_UpdateProblemsTimer.stop();
  for (auto& f : m_ProblemChecks) {
    try {
      f.waitForFinished();
    } catch (const std::exception& e) {
      log::error("the problems check failed: {}", e.what());
    }
  }
  m_ProblemChecks.clear();
}

bool MainWindow::eventFilter(QObject* object, QEvent* event)
{
  // MO2 Revamped: the downloads list's drags, only watched (this filters the
  // whole application): the hint shows as soon as one with archives from
  // Explorer is over the list, whichever widget the drag is routed to, and
  // goes with the drag
  const QEvent::Type type = event->type();
  // Wine normally hands a rectangular frame to the X11 window manager.
  // Some WMs revoke the maximize action when Wine drops the resize hint.
  // A full window region keeps the non-client controls in Wine, scoped to
  // this HWND. Never change prefix-wide decoration settings or game windows.
  if (object == this && (type == QEvent::Show || type == QEvent::Resize ||
                         type == QEvent::WindowStateChange) &&
      mo2r::wine::nativeWine() && !aetherisSession()) {
    const auto hwnd = reinterpret_cast<HWND>(internalWinId());
    if (hwnd && !wineGamingSession() && !isMinimized()) {
      constexpr auto key = "mo2WineFrameRegion";
      const auto last = property(key).toSize();
      RECT r{};
      if (smallWineScreen(this) && !isFullScreen() && GetWindowRect(hwnd, &r)) {
        const QSize size(r.right - r.left, r.bottom - r.top);
        if (!size.isEmpty() && size != last) {
          HRGN region = CreateRectRgn(0, 0, size.width(), size.height());
          if (region) {
            if (SetWindowRgn(hwnd, region, TRUE)) {
              setProperty(key, size);
            } else {
              DeleteObject(region);
            }
          }
        }
      } else if (last.isValid() && SetWindowRgn(hwnd, nullptr, TRUE)) {
        setProperty(key, QVariant());
      }
    }
  }
  // Wine can keep the previous offsets even when only the toolbar
  // changes height. Centre the entire row together after layout.
  if ((type == QEvent::Resize || type == QEvent::Show ||
       type == QEvent::LayoutRequest) && ui && object == ui->toolBar &&
      (aetherisSession() || smallWineScreen(this))) {
    fitWineBar(ui->toolBar);
  }
  if ((type == QEvent::DragEnter || type == QEvent::DragMove ||
       type == QEvent::DragLeave || type == QEvent::Drop) &&
      ui != nullptr &&
      (object == ui->downloadView || object == ui->downloadView->viewport())) {
    switch (type) {
    case QEvent::DragEnter:
    case QEvent::DragMove: {
      auto* drag   = static_cast<QDragMoveEvent*>(event);
      bool anyLocal = false;
      m_dragHasArchives = droppableArchives(drag->mimeData(), &anyLocal) && anyLocal;
      updateDownloadsDropHint(static_cast<QWidget*>(object)->mapToGlobal(
          drag->position().toPoint()));
      break;
    }
    case QEvent::DragLeave:
    case QEvent::Drop:
      if (m_downloadsDropHint != nullptr) {
        m_downloadsDropHint->hideHint();
      }
      break;
    default:
      break;
    }
  }

  if (event->type() == QEvent::StatusTip && object != this) {
    QMainWindow::event(event);
    return true;
  }

  return false;
}

void MainWindow::registerPluginTool(IPluginTool* tool, QString name, QMenu* menu)
{
  if (!menu) {
    menu = ui->actionTool->menu();
  }

  if (name.isEmpty())
    name = tool->displayName();

  // the internal name: the shown one is translated ("Opciones de inicio"
  // read as an INI tool)
  // the INI Editor's own icon is the original's raster one
  const bool ownIcon =
      !tool->icon().isNull() && !tool->name().contains("ini editor", Qt::CaseInsensitive);
  const QIcon icon = ownIcon ? tool->icon() : fluentToolIcon(tool->name());
  QAction* action  = new QAction(icon, name, menu);
  action->setToolTip(tool->tooltip());
  tool->setParentWidget(this);
  connect(
      action, &QAction::triggered, this,
      [this, tool]() {
        try {
          tool->display();
        } catch (const std::exception& e) {
          reportError(
              tr("Plugin \"%1\" failed: %2").arg(tool->localizedName()).arg(e.what()));
        } catch (...) {
          reportError(tr("Plugin \"%1\" failed").arg(tool->localizedName()));
        }
      },
      Qt::QueuedConnection);

  menu->addAction(action);
}

void MainWindow::updateToolMenu()
{
  if (!m_ToolMenuDirty) {
    return;
  }

  // Clear the menu, with the submenus of the last build: clear() only deletes
  // the actions the menu owns
  for (auto* submenu :
       ui->actionTool->menu()->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) {
    submenu->deleteLater();
  }
  ui->actionTool->menu()->clear();

  std::vector<IPluginTool*> toolPlugins = m_PluginContainer.plugins<IPluginTool>();

  // Sort the plugins by display name
  std::sort(std::begin(toolPlugins), std::end(toolPlugins),
            [](IPluginTool* left, IPluginTool* right) {
              return left->displayName().toLower() < right->displayName().toLower();
            });

  // Remove disabled plugins:
  toolPlugins.erase(std::remove_if(std::begin(toolPlugins), std::end(toolPlugins),
                                   [&](auto* tool) {
                                     // compare name(), which is not translated
                                     if (!m_PluginContainer.isEnabled(tool) ||
                                         tool->name().compare(
                                             QStringLiteral("MO2 Revamped Information"),
                                             Qt::CaseInsensitive) == 0) {
                                       return true;
                                     }

                                     const auto* game =
                                         m_OrganizerCore.managedGame();
                                     if (!game) {
                                       return false;  // cov-exclude: the window is only made for an instance's game
                                     }

                                     // nothing to pack or edit in a game
                                     // without archives or INI files
                                     const QString name =
                                         tool->name().toCaseFolded();
                                     if (name.contains("bsa packer")) {
                                       return !m_PluginContainer.gameFeatures()
                                                   .gameFeature<DataArchives>();
                                     }
                                     return name.contains("ini editor") &&
                                            game->iniFiles()
                                                .filter(".ini", Qt::CaseInsensitive)
                                                .isEmpty();
                                   }),
                    toolPlugins.end());

  // Group the plugins into submenus
  QMap<QString, QList<QPair<QString, IPluginTool*>>> submenuMap;
  for (auto toolPlugin : toolPlugins) {
    QStringList toolName = toolPlugin->displayName().split("/");
    QString submenu      = toolName[0];
    toolName.pop_front();
    submenuMap[submenu].append(
        QPair<QString, IPluginTool*>(toolName.join("/"), toolPlugin));
  }

  // Start registering plugins
  for (auto submenuKey : submenuMap.keys()) {
    if (submenuMap[submenuKey].length() > 1) {
      QMenu* submenu = new QMenu(submenuKey, ui->actionTool->menu());
      submenu->setIcon(fluentToolIcon(submenuKey));
      for (auto info : submenuMap[submenuKey]) {
        registerPluginTool(info.second, info.first, submenu);
      }
      ui->actionTool->menu()->addMenu(submenu);
    } else {
      registerPluginTool(submenuMap[submenuKey].front().second);
    }
  }

  // MO2 Revamped: a game whose tools all belong to other games (Cyberpunk,
  // BG3) left the menu empty, as if it were broken
  QMenu* toolMenu = ui->actionTool->menu();
  if (toolMenu->isEmpty()) {
    QAction* none = toolMenu->addAction(tr("No tools for this game"));
    none->setEnabled(false);
  }
  toolMenu->addSeparator();
  // MO2 Revamped: lists of mods to install whole, each kind under its own
  // heading: Nexus collections and Wabbajack lists
  QMenu* collections = toolMenu->addMenu(FluentIcons::glyph(0xE896), tr("Nexus collections"));
  QAction* collection =
      new QAction(FluentIcons::glyph(0xE896), tr("Download a Nexus collection…"), collections);
  connect(collection, &QAction::triggered, this, &MainWindow::askForCollection,
          Qt::QueuedConnection);
  collections->addAction(collection);
  QAction* browse = new QAction(FluentIcons::glyph(0xE721), tr("Browse collections…"),
                                collections);
  connect(browse, &QAction::triggered, this, &MainWindow::browseCollections,
          Qt::QueuedConnection);
  collections->addAction(browse);

  QMenu* wabbajack = toolMenu->addMenu(FluentIcons::glyph(0xE8F1), tr("Wabbajack lists"));
  QAction* openList =
      new QAction(FluentIcons::glyph(0xE8E5), tr("Open a Wabbajack list…"), wabbajack);
  openList->setToolTip(tr("Shows what a .wabbajack file needs and which of its archives "
                          "are already downloaded."));
  connect(openList, &QAction::triggered, this, &MainWindow::askForWabbajackList,
          Qt::QueuedConnection);
  QAction* browseLists = new QAction(FluentIcons::glyph(0xE721), tr("Browse Wabbajack lists…"),
                                     wabbajack);
  browseLists->setToolTip(tr("Wabbajack's gallery of lists: choose one and it downloads and "
                             "opens, without the .wabbajack file at hand."));
  connect(browseLists, &QAction::triggered, this, &MainWindow::browseWabbajackLists,
          Qt::QueuedConnection);
  wabbajack->addAction(browseLists);
  wabbajack->addAction(openList);
  // an instance installed from a list: the folders its guide has you install
  // by hand ("__Files Requiring Manual Install")
  if (Wabbajack::hasManualSteps(m_OrganizerCore)) {
    QAction* steps = new QAction(FluentIcons::glyph(0xE9D5), tr("Manual steps of this list…"),
                                 wabbajack);
    steps->setToolTip(tr("Copies the files the list leaves for the game's folder, backing up "
                         "what they replace, and runs its patchers when you ask."));
    connect(
        steps, &QAction::triggered, this,
        [this] {
          Wabbajack::showManualSteps(this, m_OrganizerCore);
          scheduleCheckForProblems();
        },
        Qt::QueuedConnection);
    wabbajack->addAction(steps);
  }

  // MO2 Revamped: the game folder against Steam's own list of the game's files
  const IPluginGame* game = m_OrganizerCore.managedGame();
  if (game != nullptr && GameFilesDialog::availableFor(game->gameDirectory().absolutePath())) {
    QAction* files =
        toolMenu->addAction(FluentIcons::glyph(0xE9D9), tr("Check the game's files…"));
    files->setToolTip(tr("Which files of the game folder aren't the game's, were changed or "
                         "are missing. It changes nothing."));
    connect(files, &QAction::triggered, this, &MainWindow::checkGameFiles,
            Qt::QueuedConnection);
  }

  m_ToolMenuDirty = false;
}

void MainWindow::checkGameFiles()
{
  const IPluginGame* game = m_OrganizerCore.managedGame();
  GameFileCheck::Options options;
  options.gameDir    = QDir::cleanPath(game->gameDirectory().absolutePath());
  options.dataFolder = QDir(options.gameDir).relativeFilePath(game->dataDirectory().absolutePath());
  if (options.dataFolder == QLatin1String(".") ||
      options.dataFolder.startsWith(QLatin1String(".."))) {
    options.dataFolder.clear();
  }
  GameFilesDialog dialog(this, game->displayGameName(), options,
                         m_OrganizerCore.modFilesInGameFolder());
  dialog.exec();
}

void MainWindow::registerModPage(IPluginModPage* modPage)
{
  // owned by the menu, which deletes it on the next clear()
  QAction* action = new QAction(modPage->icon(), modPage->displayName(),
                                ui->actionModPage->menu());
  connect(
      action, &QAction::triggered, this,
      [modPage]() {
        shell::Open(QUrl(modPage->pageURL()));
      },
      Qt::QueuedConnection);

  ui->actionModPage->menu()->addAction(action);
}

bool MainWindow::registerNexusPage(const QString& gameName)
{
  // Get the plugin
  IPluginGame* plugin = m_OrganizerCore.getGame(gameName);
  if (plugin == nullptr)
    return false;

  // Get the gameURL
  QString gameURL = NexusInterface::instance().getGameURL(gameName);
  if (gameURL.isEmpty())
    return false;

  // Create an action
  // the game's own name ("Skyrim Special Edition"), not the Nexus short name
  // ("SkyrimSE") the page is looked up by
  QAction* action = new QAction(
      plugin->gameIcon(),
      QObject::tr("Visit %1 on Nexus").arg(plugin->displayGameName()),
      ui->actionModPage->menu());
  action->setProperty("nexusPageGame", gameName);

  // Bind the action
  connect(
      action, &QAction::triggered, this,
      [this, gameURL]() {
        shell::Open(QUrl(gameURL));
      },
      Qt::QueuedConnection);

  // Add the action
  ui->actionModPage->menu()->addAction(action);

  return true;
}

void MainWindow::updateModPageMenu()
{
  // Clear the menu:
  ui->actionModPage->menu()->clear();

  // Determine the loaded mod page plugins
  std::vector<IPluginModPage*> modPagePlugins =
      m_PluginContainer.plugins<IPluginModPage>();

  // Sort the plugins by display name
  std::sort(std::begin(modPagePlugins), std::end(modPagePlugins),
            [](IPluginModPage* left, IPluginModPage* right) {
              return left->displayName().toLower() < right->displayName().toLower();
            });

  // Remove disabled plugins
  modPagePlugins.erase(std::remove_if(std::begin(modPagePlugins),
                                      std::end(modPagePlugins),
                                      [&](auto* tool) {
                                        return !m_PluginContainer.isEnabled(tool);
                                      }),
                       modPagePlugins.end());

  for (auto* modPagePlugin : modPagePlugins) {
    registerModPage(modPagePlugin);
  }

  QStringList registeredSources;

  // Add the primary game
  QString gameShortName = m_OrganizerCore.managedGame()->gameShortName();
  if (registerNexusPage(gameShortName))
    registeredSources << gameShortName;

  // Add the primary sources
  for (auto gameName : m_OrganizerCore.managedGame()->primarySources()) {
    if (!registeredSources.contains(gameName) && registerNexusPage(gameName))
      registeredSources << gameName;
  }

  // Add a separator if needed
  if (registeredSources.length() > 0)
    ui->actionModPage->menu()->addSeparator();

  // Add the secondary games (sorted)
  QStringList secondaryGames = m_OrganizerCore.managedGame()->validShortNames();
  secondaryGames.sort(Qt::CaseInsensitive);
  for (auto gameName : secondaryGames) {
    if (!registeredSources.contains(gameName) && registerNexusPage(gameName))
      registeredSources << gameName;
  }

  // MO2 Revamped: Nexus collections, from a pasted address
  ui->actionModPage->menu()->addSeparator();
  QAction* collection = new QAction(FluentIcons::glyph(0xE896),
                                    tr("Download a Nexus collection…"),
                                    ui->actionModPage->menu());
  collection->setObjectName(QStringLiteral("nexusDownloadCollectionAction"));
  connect(collection, &QAction::triggered, this, &MainWindow::askForCollection,
          Qt::QueuedConnection);
  ui->actionModPage->menu()->addAction(collection);
  QAction* browse = new QAction(FluentIcons::glyph(0xE721), tr("Browse collections…"),
                                ui->actionModPage->menu());
  browse->setObjectName(QStringLiteral("nexusBrowseCollectionsAction"));
  connect(browse, &QAction::triggered, this, &MainWindow::browseCollections,
          Qt::QueuedConnection);
  ui->actionModPage->menu()->addAction(browse);

  // with no mod page plugin and one source, the Nexus button opens Nexus in
  // one click, as in MO2; the collection entries are then in Tools
  bool keepOriginalAction =
      modPagePlugins.size() == 0 && registeredSources.length() <= 1;
  if (keepOriginalAction) {
    ui->toolBar->insertAction(ui->actionAdd_Profile, ui->actionNexus);
  } else {
    ui->toolBar->removeAction(ui->actionNexus);
  }
  ui->actionModPage->setVisible(!keepOriginalAction);
  reserveRoomForControls(this, ui->toolBar, ui->groupCombo);
}

// a pinned program's title: the object name keeps it as it is, the text
// doubles any "&" so it isn't read as a mnemonic
static QString pinnedTitle(const QAction* action)
{
  const QString prefix = QStringLiteral("custom__");
  return action->objectName().startsWith(prefix) ? action->objectName().mid(prefix.size())
                                                 : action->text();
}

void MainWindow::startExeAction()
{
  // the toolbar can be made again while the question below or the program is open
  const QPointer<QAction> action = qobject_cast<QAction*>(sender());

  if (action == nullptr) {
    log::error("not an action?");
    return;
  }

  const auto& list = *m_OrganizerCore.executablesList();

  const auto title = pinnedTitle(action);
  auto itor        = list.find(title);

  if (itor == list.end()) {
    log::warn("startExeAction(): executable '{}' not found", title);
    return;
  }
  // a copy: a collection that ends behind the question can add programs to the list
  const Executable executable = *itor;

  // MO2 Revamped: the collection's files aren't in the virtual folder yet
  if (m_CollectionDialog && !m_CollectionDialog->askToPause(this, tr("Running a program"))) {
    return;
  }

  if (action) {
    action->setEnabled(false);
  }
  Guard g([&] {
    if (action) {
      action->setEnabled(true);
    }
  });

  m_OrganizerCore.processRunner()
      .setFromExecutable(executable)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

void MainWindow::activateSelectedProfile()
{
  m_OrganizerCore.setCurrentProfile(ui->profileBox->currentText());

  m_SavesTab->refreshSaveList();
  // MO2 Revamped: choosing the profile already refreshed the files for it; the
  // mods folder is the same for every profile, so the full refresh read all
  // of them again on this thread (1 s on a Nolvus list), while the refresh just
  // started was still running with the mods as they were
  updateSortButton();
  ui->modList->updateModCount();
  ui->espList->updatePluginCount();
  ui->statusBar->updateNormalMessage(m_OrganizerCore);
}

void MainWindow::on_profileBox_currentIndexChanged(int index)
{
  if (!ui->profileBox->isEnabled()) {
    return;
  }

  // MO2 Revamped: a running collection activates its mods in the current
  // profile; another one would get them
  if (m_CollectionDialog && m_OldProfileIndex > 0 && index != m_OldProfileIndex &&
      !m_CollectionDialog->askToPause(this, tr("Switching profiles"))) {
    QSignalBlocker block(ui->profileBox);
    ui->profileBox->setCurrentIndex(m_OldProfileIndex);
    return;
  }
  // nor in the middle of one mod's install (paused, the one under way ends)
  if (m_OldProfileIndex > 0 && index != m_OldProfileIndex &&
      m_OrganizerCore.installationManager()->isRunning()) {
    QSignalBlocker block(ui->profileBox);
    ui->profileBox->setCurrentIndex(m_OldProfileIndex);
    MessageDialog::showMessage(
        tr("A mod is being installed. Switch profiles once it has finished."), this,
        true);
    return;
  }

  int previousIndex = m_OldProfileIndex;
  m_OldProfileIndex = index;

  // select has changed, save stuff
  if ((previousIndex != -1) && (m_OrganizerCore.currentProfile() != nullptr) &&
      m_OrganizerCore.currentProfile()->exists()) {
    if (!m_OrganizerCore.currentProfile()->writeModlistNow(true)) {
      QSignalBlocker block(ui->profileBox);
      m_OldProfileIndex = previousIndex;
      ui->profileBox->setCurrentIndex(previousIndex);
      return;
    }
    m_OrganizerCore.saveCurrentLists();
  }

  // Avoid doing any refresh if currentProfile is already set but previous
  // index was -1 as it means that this is happening during initialization so
  // everything has already been set.
  if (previousIndex == -1 && m_OrganizerCore.currentProfile() != nullptr &&
      m_OrganizerCore.currentProfile()->exists() &&
      ui->profileBox->currentText() == m_OrganizerCore.currentProfile()->name()) {
    return;
  }

  // ensure the new index is valid
  if (index < 0 || index >= ui->profileBox->count()) {
    log::debug("invalid profile index, using last profile");
    ui->profileBox->setCurrentIndex(ui->profileBox->count() - 1);
  }

  // handle <manage> item
  if (ui->profileBox->currentIndex() == 0) {
    // remember the profile name that was selected before, previousIndex can't
    // be used again because adding/deleting profiles will change the order
    // in the list
    const QString previousName = ui->profileBox->itemText(previousIndex);

    // show the dialog; MO2 Revamped: without the saves folder watch, which
    // locks the active profile's folder, as the Profiles button does
    m_SavesTab->stopMonitorSaves();
    std::optional<QString> newSelection;
    bool activeChanged = false;
    {
      ProfilesDialog dlg(previousName, m_OrganizerCore, this);
      dlg.exec();
      // check if the user clicked 'select' to select another profile
      newSelection  = dlg.selectedProfile();
      activeChanged = dlg.activeProfileChanged();
    }

    // refresh the profile box; this loops until there is at least one profile
    // available, which shouldn't really happen because the dialog won't allow
    // it
    //
    // the `false` to refreshProfiles() is so it doesn't try to select the
    // profile in the list because 1) it's done just below, and 2) it might be
    // wrong profile if there's something in newSelection
    while (!refreshProfiles(false)) {
      ProfilesDialog dlg(previousName, m_OrganizerCore, this);
      dlg.exec();
      newSelection  = dlg.selectedProfile();
      activeChanged = activeChanged || dlg.activeProfileChanged();
    }
    m_SavesTab->refreshSaveList();

    // note that selecting another entry is recursive, it re-executes this
    // function
    selectProfileAfterDialog(newSelection.value_or(previousName), activeChanged);

    // nothing else to do because setCurrentText() is recursive and will
    // have re-executed on_profileBox_currentIndexChanged() again, doing all
    // the stuff below for the new selection
    return;
  }

  activateSelectedProfile();

  auto saveGames = m_OrganizerCore.gameFeatures().gameFeature<LocalSavegames>();
  if (saveGames != nullptr) {
    if (saveGames->prepareProfile(m_OrganizerCore.currentProfile())) {
      m_SavesTab->refreshSaveList();
    }
  }

  auto invalidation = m_OrganizerCore.gameFeatures().gameFeature<BSAInvalidation>();
  if (invalidation != nullptr) {
    if (invalidation->prepareProfile(m_OrganizerCore.currentProfile())) {
      QTimer::singleShot(5, this, [this] {
        m_OrganizerCore.refresh();
      });
    }
  }
}

bool MainWindow::refreshProfiles(bool selectProfile)
{
  QComboBox* profileBox = findChild<QComboBox*>("profileBox");

  QString currentProfileName = profileBox->currentText();
  // the profile of the row the box was last switched to (0 is "Manage profiles…")
  const QString shownProfile =
      m_OldProfileIndex > 0 ? profileBox->itemText(m_OldProfileIndex) : QString();

  profileBox->blockSignals(true);
  profileBox->clear();
  profileBox->addItem(QObject::tr("Manage profiles…"));

  QDir profilesDir(Settings::instance().paths().profiles());
  profilesDir.setFilter(QDir::AllDirs | QDir::NoDotAndDotDot);

  QDirIterator profileIter(profilesDir);

  while (profileIter.hasNext()) {
    profileIter.next();
    // MO2 Revamped: only folders that are profiles (plugins keep their own
    // folders here); the one in use stays even with its list missing
    if (!QFileInfo::exists(profileIter.filePath() + QStringLiteral("/modlist.txt")) &&
        currentProfileName.compare(profileIter.fileName(), Qt::CaseInsensitive) != 0) {
      continue;
    }
    try {
      profileBox->addItem(profileIter.fileName());
    // cov-exclude-begin: adding a name to the box throws nothing (a profile was parsed here once)
    } catch (const std::runtime_error& error) {
      reportError(QObject::tr("failed to parse profile %1: %2")
                      .arg(profileIter.fileName(), QString::fromUtf8(error.what())));
    }
    // cov-exclude-end
  }

  // now select one of the profiles, preferably the one that was selected before
  profileBox->blockSignals(false);

  // MO2 Revamped: a profile made meanwhile moves the rows. The questions asked
  // before a switch, and the way back from a refused one, go by the row of the
  // profile in use
  if (!shownProfile.isEmpty()) {
    const int row = profileBox->findText(shownProfile, Qt::MatchFixedString);
    if (row > 0) {
      m_OldProfileIndex = row;
    }
  }

  if (selectProfile) {
    if (profileBox->count() > 1) {
      profileBox->setCurrentText(currentProfileName);
      if (profileBox->currentIndex() == 0) {
        profileBox->setCurrentIndex(1);
      }
    }
  }
  return profileBox->count() > 1;
}

void MainWindow::selectProfileAfterDialog(const QString& target, bool activeChanged)
{
  QComboBox* box               = ui->profileBox;
  const Profile* current       = m_OrganizerCore.currentProfile();
  const QString currentName    = current != nullptr ? current->name() : QString();
  const bool sameProfile =
      !currentName.isEmpty() && target.compare(currentName, Qt::CaseInsensitive) == 0;

  if (sameProfile && !activeChanged) {
    const int index = box->findText(currentName, Qt::MatchFixedString);
    if (index > 0) {
      // MO2 Revamped: the box was rebuilt; showing the same profile again
      // needs no refresh (closing the dialog reloaded every mod and plugin,
      // which takes a while on big lists)
      QSignalBlocker blocker(box);
      box->setCurrentIndex(index);
      m_OldProfileIndex = index;
      return;
    }
  }

  if (sameProfile && activeChanged) {
    // the dialog wrote those settings through its own copy of the profile:
    // read them again before the refresh below
    m_OrganizerCore.setCurrentProfile(currentName, true);
  }

  // re-runs on_profileBox_currentIndexChanged(), which activates the profile
  box->setCurrentText(target);
  if (box->currentIndex() == 0 && box->count() > 1) {
    box->setCurrentIndex(1);
  }
}

void MainWindow::refreshExecutablesList()
{
  QAbstractItemModel* model = ui->executablesListBox->model();
  const auto* managedGame = m_OrganizerCore.managedGame();

  auto add = [&](const QString& title, const QFileInfo& binary) {
    QIcon icon;
    if (managedGame) {
      const auto executables = managedGame->executables();
      const auto gameExecutable = std::find_if(
          executables.begin(), executables.end(), [&](const auto& executable) {
            return title.compare(executable.title(), Qt::CaseInsensitive) == 0;
          });
      if (gameExecutable != executables.end()) {
        icon = MOBase::makeRunStyleGameIcon(managedGame->gameIcon(), this);
      }
    }

    if (title.compare(QStringLiteral("Explore Virtual Folder"),
                      Qt::CaseInsensitive) == 0) {
      icon = FluentIcons::icon(":/MO/gui/mainwindow/explore-virtual-folder.svg");
    }

    if (icon.isNull() && !binary.fileName().isEmpty()) {
      icon = iconForExecutable(binary.filePath());
    }

    ui->executablesListBox->addItem(icon, title);

    const auto i = ui->executablesListBox->count() - 1;

    model->setData(model->index(i, 0),
                   QSize(0, ui->executablesListBox->iconSize().height() + 4),
                   Qt::SizeHintRole);
  };

  // a rebuilt list keeps the program: Run must not start another one because the
  // theme changed or a program was added
  const QString selected = ui->executablesListBox->currentText();

  ui->executablesListBox->setEnabled(false);
  ui->executablesListBox->clear();

  add(tr("Edit programs…"), {});

  for (const auto& exe : *m_OrganizerCore.executablesList()) {
    if (!exe.hide()) {
      add(exe.title(), exe.binaryInfo());
    }
  }

  if (ui->executablesListBox->count() == 1) {
    // all executables are hidden, add an empty one to at least be able to
    // switch to edit
    add(tr("No programs"), QFileInfo(":badfile"));
  }

  const int selectedIndex = ui->executablesListBox->findText(selected);
  ui->executablesListBox->setCurrentIndex(selectedIndex > 0 ? selectedIndex : 1);
  // Keep the executable popup readable and within the screen even when many
  // programs are configured. Remaining entries stay accessible by scrolling.
  ui->executablesListBox->setMaxVisibleItems(8);
  ui->executablesListBox->view()->setMinimumHeight(0);
  ui->executablesListBox->view()->setMaximumHeight(320);
  ui->executablesListBox->view()->setVerticalScrollBarPolicy(
      Qt::ScrollBarAsNeeded);
  ui->executablesListBox->setEnabled(true);
  m_OldExecutableIndex = ui->executablesListBox->currentIndex();
  updateRunButton();
}

void MainWindow::updateRunButton()
{
  ui->startButton->setEnabled(getSelectedExecutable() != nullptr);
}

static bool BySortValue(const std::pair<UINT32, QTreeWidgetItem*>& LHS,
                        const std::pair<UINT32, QTreeWidgetItem*>& RHS)
{
  return LHS.first < RHS.first;
}

void MainWindow::updateBSAList(const QStringList& defaultArchives,
                               const QStringList& activeArchives)
{
  TimeThis tt("MainWindow::updateBSAList()");
  m_DefaultArchives = defaultArchives;
  ui->bsaList->clear();
  ui->bsaList->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
  std::vector<std::pair<UINT32, QTreeWidgetItem*>> items;

  auto invalidation = m_OrganizerCore.gameFeatures().gameFeature<BSAInvalidation>();
  std::vector<FileEntryPtr> files = m_OrganizerCore.directoryStructure()->getFiles();

  QStringList plugins =
      m_OrganizerCore.findFiles("", [](const QString& fileName) -> bool {
        return fileName.endsWith(".esp", Qt::CaseInsensitive) ||
               fileName.endsWith(".esm", Qt::CaseInsensitive) ||
               fileName.endsWith(".esl", Qt::CaseInsensitive);
      });

  // the base names of the active plugins, worked out once: this list is built
  // again on every mod switch, and testing each archive against every plugin
  // with file infos and state lookups was archives x plugins of both
  // MO2 Revamped: in a set, lower case: an archive goes with a plugin whose
  // base name starts its name, found by looking up each start of the name
  // instead of testing every plugin (archives x plugins, thousands each with
  // a big list, on every mod switch)
  QSet<QString> activePluginBases;
  int longestBase = 0;
  for (const QString& pluginName : plugins) {
    const QFileInfo pluginInfo(pluginName);
    if (m_OrganizerCore.pluginList()->state(pluginInfo.fileName()) ==
        IPluginList::STATE_ACTIVE) {
      const QString base = pluginInfo.completeBaseName().toLower();
      activePluginBases.insert(base);
      longestBase = std::max(longestBase, static_cast<int>(base.size()));
    }
  }
  // where each active archive is in the load order, by name (indexOf() was a
  // search through the whole list for every archive)
  QHash<QString, int> activeIndex;
  activeIndex.reserve(activeArchives.size());
  for (int i = activeArchives.size() - 1; i >= 0; --i) {
    activeIndex.insert(activeArchives[i].toCaseFolded(), i);
  }
  auto hasAssociatedPlugin = [&](const QString& bsaName) -> bool {
    // an empty base name matched every archive before
    if (activePluginBases.contains(QString())) {
      return true;
    }
    const QString lower = bsaName.toLower();
    const int longest   = std::min(longestBase, static_cast<int>(lower.size()));
    for (int length = 1; length <= longest; ++length) {
      if (activePluginBases.contains(lower.left(length))) {
        return true;
      }
    }
    return false;
  };

  for (FileEntryPtr current : files) {
    QFileInfo fileInfo(ToQString(current->getName().c_str()));

    const QString suffix = fileInfo.suffix();
    if (suffix.compare(QLatin1String("bsa"), Qt::CaseInsensitive) == 0 ||
        suffix.compare(QLatin1String("ba2"), Qt::CaseInsensitive) == 0) {
      const auto found = activeIndex.constFind(fileInfo.fileName().toCaseFolded());
      int index        = found != activeIndex.constEnd() ? found.value() : -1;
      if (index == -1) {
        index = 0xFFFF;
      } else {
        index += 2;
      }

      if ((invalidation != nullptr) &&
          invalidation->isInvalidationBSA(fileInfo.fileName())) {
        index = 1;
      }

      int originId = current->getOrigin();
      FilesOrigin& origin =
          m_OrganizerCore.directoryStructure()->getOriginByID(originId);

      QTreeWidgetItem* newItem = new QTreeWidgetItem(
          QStringList() << fileInfo.fileName() << ToQString(origin.getName()));
      newItem->setData(0, Qt::UserRole, index);
      newItem->setData(1, Qt::UserRole, originId);
      newItem->setFlags(newItem->flags() &
                        ~(Qt::ItemIsDropEnabled | Qt::ItemIsUserCheckable));
      newItem->setCheckState(0, (index != -1) ? Qt::Checked : Qt::Unchecked);
      newItem->setData(0, Qt::UserRole, false);
      if (m_OrganizerCore.settings().game().forceEnableCoreFiles() &&
          defaultArchives.contains(fileInfo.fileName(), Qt::CaseInsensitive)) {
        newItem->setCheckState(0, Qt::Checked);
        newItem->setDisabled(true);
        newItem->setData(0, Qt::UserRole, true);
      } else if (fileInfo.fileName().compare("update.bsa", Qt::CaseInsensitive) == 0) {
        newItem->setCheckState(0, Qt::Checked);
        newItem->setDisabled(true);
      } else if (hasAssociatedPlugin(fileInfo.fileName())) {
        newItem->setCheckState(0, Qt::Checked);
        newItem->setDisabled(true);
      } else {
        newItem->setCheckState(0, Qt::Unchecked);
        newItem->setDisabled(true);
      }
      if (index < 0)
        index = 0;  // cov-exclude: index is 1, 0xFFFF or a load order position + 2 here, never negative

      UINT32 sortValue = ((origin.getPriority() & 0xFFFF) << 16) | (index & 0xFFFF);
      items.push_back(std::make_pair(sortValue, newItem));
    }
  }
  std::sort(items.begin(), items.end(), BySortValue);

  // one group per mod, found by name as findItems did (case-insensitive)
  // without searching the whole list for every archive
  QHash<QString, QTreeWidgetItem*> groups;
  for (auto iter = items.begin(); iter != items.end(); ++iter) {
    int originID = iter->second->data(1, Qt::UserRole).toInt();

    const FilesOrigin& origin =
        m_OrganizerCore.directoryStructure()->getOriginByID(originID);

    QString modName;
    const unsigned int modIndex = ModInfo::getIndex(ToQString(origin.getName()));

    if (modIndex == UINT_MAX) {
      modName = UnmanagedModName();
    } else {
      ModInfo::Ptr modInfo = ModInfo::getByIndex(modIndex);
      modName              = modInfo->name();
    }

    QTreeWidgetItem*& subItem = groups[modName.toCaseFolded()];
    if (subItem == nullptr) {
      subItem = new QTreeWidgetItem(QStringList(modName));
      subItem->setFlags(subItem->flags() & ~Qt::ItemIsDragEnabled);
      ui->bsaList->addTopLevelItem(subItem);
    }
    subItem->addChild(iter->second);
    subItem->setExpanded(true);
  }
  checkBSAList();
}

void MainWindow::checkBSAList()
{
  auto archives = m_OrganizerCore.gameFeatures().gameFeature<DataArchives>();

  if (archives != nullptr) {
    ui->bsaList->blockSignals(true);
    ON_BLOCK_EXIT([&]() {
      ui->bsaList->blockSignals(false);
    });

    QStringList defaultArchives = archives->archives(m_OrganizerCore.currentProfile());

    bool warning = false;

    for (int i = 0; i < ui->bsaList->topLevelItemCount(); ++i) {
      bool modWarning         = false;
      QTreeWidgetItem* tlItem = ui->bsaList->topLevelItem(i);
      for (int j = 0; j < tlItem->childCount(); ++j) {
        QTreeWidgetItem* item = tlItem->child(j);
        QString filename      = item->text(0);
        item->setIcon(0, QIcon());
        item->setToolTip(0, QString());

        if (item->checkState(0) == Qt::Unchecked) {
          if (defaultArchives.contains(filename, Qt::CaseInsensitive)) {
            item->setIcon(0, FluentIcons::icon(":/MO/gui/mainwindow/status/warning.svg"));
            item->setToolTip(
                0, tr("This bsa is enabled in the ini file so it may be required!"));
            modWarning = true;
          }
        }
      }
      if (modWarning) {
        ui->bsaList->expandItem(ui->bsaList->topLevelItem(i));
        warning = true;
      }
    }
    // by widget: without plugins the Plugins tab is removed and index 1 is Data
    const int archivesTab = ui->tabWidget->indexOf(ui->bsaTab);
    if (archivesTab >= 0) {
      ui->tabWidget->setTabIcon(
          archivesTab, warning ? FluentIcons::icon(":/MO/gui/mainwindow/status/warning.svg")
                               : QIcon());
    }
  }
}

void MainWindow::saveModMetas()
{
  if (m_MetaSave.isFinished()) {
    // MO2 Revamped: the list is taken here, on the UI thread. Walking it by
    // index on the worker read the collection while a refresh or a removal
    // changed it: an index past the end threw, and the exception came back out
    // of waitForFinished() when MO2 closed
    std::vector<ModInfo::Ptr> mods;
    mods.reserve(ModInfo::getNumMods());
    for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
      mods.push_back(ModInfo::getByIndex(i));
    }
    m_MetaSave = QtConcurrent::run([mods = std::move(mods)]() {
      for (const ModInfo::Ptr& modInfo : mods) {
        try {
          if (modInfo) {
            modInfo->saveMeta();
          }
        // cov-exclude-begin: saveMeta() writes through QSettings, which throws nothing; only running out of memory gets here
        } catch (const std::exception& e) {
          log::error("couldn't save meta.ini of '{}': {}", modInfo->name(), e.what());
        }
        // cov-exclude-end
      }
    });
  }
}

void MainWindow::fixCategories()
{
  // An unreadable catalogue is not evidence that its categories were deleted.
  if (!m_CategoryFactory.categoriesReadable()) {
    return;
  }
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    auto mod = ModInfo::getByIndex(i);
    if (!mod) {
      continue;
    }
    const auto categories = mod->getCategories();  // setCategory changes the set
    for (int id : categories) {
      if (!m_CategoryFactory.categoryExists(id)) {
        mod->setCategory(id, false);
      }
    }
  }
}

void MainWindow::setupNetworkProxy(bool activate)
{
  QNetworkProxyFactory::setUseSystemConfiguration(activate);
}

void MainWindow::activateProxy(bool activate)
{
  QProgressDialog busyDialog(tr("Activating network proxy"), QString(), 0, 0, this);
  busyDialog.setWindowTitle(tr("Network proxy"));
  busyDialog.setMinimumWidth(420);
  busyDialog.setWindowFlags(busyDialog.windowFlags() &
                            ~Qt::WindowContextHelpButtonHint);
  busyDialog.setWindowModality(Qt::WindowModal);
  busyDialog.show();

  QFutureWatcher<void> futureWatcher;
  QEventLoop loop;
  connect(&futureWatcher, &QFutureWatcher<void>::finished, &loop, &QEventLoop::quit,
          Qt::QueuedConnection);

  futureWatcher.setFuture(QtConcurrent::run(MainWindow::setupNetworkProxy, activate));

  // wait for setupNetworkProxy while keeping ui responsive
  loop.exec();

  busyDialog.hide();
}

void MainWindow::readSettings()
{
  const auto& s = m_OrganizerCore.settings();

  if (!s.geometry().restoreGeometry(this)) {
    resize(1300, 800);
  }
  // MO2 Revamped: on the monitor MO2 was last used on, also after switching to
  // an instance that remembers another one
  GeometrySettings::moveToLastScreen(this);

  // The same monitor can now have fewer logical pixels (DPI, a dock or
  // a larger interface scale). Fit the saved normal rectangle before show.
  if (smallWineScreen(this) && !isFullScreen()) {
    const QRect area = screen()->availableGeometry().adjusted(8, 30, -8, -8);
    const QRect normal = normalGeometry().isValid() ? normalGeometry() : geometry();
    if (area.isValid() && !area.contains(normal)) {
      const auto state = windowState();
      setWindowState(state & ~Qt::WindowMaximized);
      setGeometry(GeometrySettings::placedOnScreen(normal, area, area));
      setWindowState(state);
    }
  }

  s.geometry().restoreState(this);
  s.geometry().restoreDocks(this);
  // the log folds vertically and docks at the bottom only (see
  // LogDockTitleBar); a layout saved before that can have it on a side
  if (!ui->logDock->isFloating() &&
      dockWidgetArea(ui->logDock) != Qt::BottomDockWidgetArea) {
    addDockWidget(Qt::BottomDockWidgetArea, ui->logDock);
  }
  if (auto* logBar = dynamic_cast<LogDockTitleBar*>(ui->logDock->titleBarWidget());
      logBar != nullptr && ui->logDock->isFloating() &&
      QSettings(s.filename(), QSettings::IniFormat)
          .value("Settings/fluent_v4_log_floating_open", false)
          .toBool()) {
    logBar->showFloating(QSettings(s.filename(), QSettings::IniFormat)
                             .value("Settings/fluent_v4_log_float_maximized", false)
                             .toBool());
  }
  s.geometry().restoreToolbars(this);
  // the command bar holds every main command now that the menu bar is gone, so
  // it can't stay hidden from an older session
  ui->toolBar->show();
  applyFluentToolbarDefaults(SmallToolbarSize);
  if (ui->toolBar->iconSize() != toolbarIconSize(ui->toolBar->iconSize())) {
    setToolbarSize(ui->toolBar->iconSize());
  }
  s.geometry().restoreState(ui->splitter);
  s.geometry().restoreGeometry(m_FilterOptionsDialog);
  ui->menuBar->hide();
  s.geometry().restoreVisibility(ui->statusBar);

  FilterWidget::setOptions(s.interface().filterOptions());

  {
    // special case in case someone puts 0 in the INI; without a beta entry
    // that was there the saved position may point to another program, so the
    // game is picked again
    auto v = s.widgets().index(ui->executablesListBox);
    if (!v || v == 0 || m_OrganizerCore.removedBetaLaunchers()) {
      v = 1;
    }

    // by its name: the list can change between sessions. A position is only
    // for an INI from before this, and one that went away picks the first
    if (const auto program = s.widgets().selectedProgram();
        program && !m_OrganizerCore.removedBetaLaunchers()) {
      v = qMax(ui->executablesListBox->findText(*program), 1);
    }
    if (*v >= ui->executablesListBox->count()) {
      v = 1;
    }

    ui->executablesListBox->setCurrentIndex(*v);
  }

  s.widgets().restoreIndex(ui->tabWidget);

  const auto* managedGame = m_OrganizerCore.managedGame();
  if (EldenRingSaveSettings::supports(managedGame)) {
    ui->tabWidget->setCurrentWidget(ui->dataTab);
  }

  ui->modList->restoreState(s);

  ui->categoriesGroup->show();
  {
    const QSignalBlocker blocker(ui->displayCategoriesBtn);
    ui->displayCategoriesBtn->setChecked(false);
  }

  if (s.network().useProxy()) {
    activateProxy(true);
  }
}

void MainWindow::processUpdates()
{
  auto& settings      = m_OrganizerCore.settings();
  const auto earliest = QVersionNumber::fromString("2.1.2").normalized();

  const auto lastVersion    = settings.version().value_or(earliest);
  const auto currentVersion = m_OrganizerCore.getVersion().asQVersionNumber();

  settings.processUpdates(currentVersion, lastVersion);

  if (!settings.firstStart()) {
    if (lastVersion < QVersionNumber(2, 1, 6)) {
      ui->modList->header()->setSectionHidden(ModList::COL_NOTES, true);
    }

    if (lastVersion < QVersionNumber(2, 2, 1)) {
      // hide new columns by default
      for (int i = DownloadList::COL_MODNAME; i < DownloadList::COL_COUNT; ++i) {
        ui->downloadView->header()->hideSection(i);
      }
    }

    if (lastVersion < QVersionNumber(2, 3)) {
      for (int i = 1; i < ui->dataTree->header()->count(); ++i)
        ui->dataTree->setColumnWidth(i, 150);
    }
  }

  if (currentVersion < lastVersion) {
    const auto text =
        tr("Notice: Your current MO2 version (%1) is lower than the previously used one "
           "(%2). "
           "The GUI may not downgrade gracefully, so you may experience oddities. "
           "However, there should be no serious issues.")
            .arg(currentVersion.toString())
            .arg(lastVersion.toString());

    log::warn("{}", text);
  }
}

void MainWindow::storeSettings()
{
  auto& s = m_OrganizerCore.settings();

  s.geometry().saveState(this);
  s.geometry().saveGeometry(this);
  s.geometry().saveDocks(this);
  // MO2 Revamped: a log left floating opens floating next time, where it was
  // left and maximized if it was
  if (auto* logBar = dynamic_cast<LogDockTitleBar*>(ui->logDock->titleBarWidget())) {
    QSettings saved(s.filename(), QSettings::IniFormat);
    // the place of an earlier float is not kept: each float starts at the
    // log's usual place
    saved.remove("Settings/fluent_v4_log_float_geometry");
    saved.setValue("Settings/fluent_v4_log_floating_open",
                   ui->logDock->isFloating() && ui->logDock->isVisible());
    saved.setValue("Settings/fluent_v4_log_float_maximized", logBar->floatMaximized());
    if (const QString placement = logBar->floatPlacement(); !placement.isEmpty()) {
      saved.setValue("Settings/fluent_v4_log_float_placement", placement);
    }
  }

  s.geometry().saveVisibility(ui->statusBar);
  s.geometry().saveToolbars(this);
  s.geometry().saveState(ui->splitter);
  s.geometry().saveGeometry(m_FilterOptionsDialog);
  s.geometry().saveMainWindowMonitor(this);

  s.geometry().saveState(ui->espList->header());
  s.geometry().setPluginColumnsRemeasured(true);
  s.geometry().saveState(ui->downloadView->header());
  s.geometry().saveState(ui->savegameList->header());

  s.widgets().saveIndex(ui->executablesListBox);
  if (getSelectedExecutable() != nullptr) {
    s.widgets().setSelectedProgram(ui->executablesListBox->currentText());
  }
  s.widgets().saveIndex(ui->tabWidget);

  m_DataTab->saveState(s);
  ui->modList->saveState(s);

  s.interface().setFilterOptions(FilterWidget::options());
}

QMainWindow* MainWindow::mainWindow()
{
  return this;
}

void MainWindow::on_tabWidget_currentChanged(int index)
{
  QWidget* currentWidget = ui->tabWidget->widget(index);
  if (currentWidget == ui->espTab) {
    m_OrganizerCore.refreshESPList();
  } else if (currentWidget == ui->bsaTab) {
    m_OrganizerCore.refreshBSAList();
  } else if (currentWidget == ui->dataTab) {
    m_DataTab->activated();
  } else if (currentWidget == ui->savesTab) {
    m_SavesTab->refreshSaveList();
  }
}

void MainWindow::launchSelectedExecutable()
{
  const Executable* selectedExecutable = getSelectedExecutable();
  if (!selectedExecutable) {
    return;
  }
  // a copy: see startExeAction()
  const Executable executable = *selectedExecutable;

  // MO2 Revamped: the collection's files aren't in the virtual folder yet
  if (m_CollectionDialog && !m_CollectionDialog->askToPause(this, tr("Running a program"))) {
    return;
  }

  ui->startButton->setEnabled(false);
  setRunState(RunState::Mounting);
  Guard g([&] {
    setRunState(RunState::Idle);
    updateRunButton();
  });

  m_OrganizerCore.processRunner()
      .setFromExecutable(executable)
      .setWaitForCompletion(ProcessRunner::TriggerRefresh)
      .run();
}

bool MainWindow::modifyExecutablesDialog(int selection)
{
  bool result = false;

  // the program in the list stays selected whatever else changed; the list skips
  // hidden programs, so its row isn't the dialog's
  const QString title = ui->executablesListBox->itemText(selection + 1);
  int dialogRow       = 0;
  int row             = 0;
  for (const auto& exe : *m_OrganizerCore.executablesList()) {
    if (exe.title() == title) {
      dialogRow = row;
      break;
    }
    ++row;
  }

  try {
    EditExecutablesDialog dialog(m_OrganizerCore, dialogRow, this);

    result = (dialog.exec() == QDialog::Accepted);

    refreshExecutablesList();
    updatePinnedExecutables();

    const int index = ui->executablesListBox->findText(title);
    ui->executablesListBox->setCurrentIndex(
        index > 0 ? index : qMin(1, ui->executablesListBox->count() - 1));
  } catch (const std::exception& e) {
    reportError(e.what());
  }

  return result;
}

void MainWindow::on_executablesListBox_currentIndexChanged(int index)
{
  if (!ui->executablesListBox->isEnabled()) {
    return;
  }

  const int previousIndex = (m_OldExecutableIndex > 0 ? m_OldExecutableIndex : 1);

  m_OldExecutableIndex = index;

  if (index == 0) {
    modifyExecutablesDialog(previousIndex - 1);
  }

  updateRunButton();
}

void MainWindow::configureEldenRingHelp()
{
  // every game's What's This texts first; the Elden Ring ones replace some
  RevampedGuide::applyWhatsThis(ui);

  const auto* game = m_OrganizerCore.managedGame();
  if (!EldenRingSaveSettings::supports(game)) {
    return;
  }

  ui->profileBox->setWhatsThis(tr(
      "Choose a profile to switch its enabled mods. Each profile keeps its own list, "
      "for different mod setups or playthroughs."));
  ui->executablesListBox->setWhatsThis(tr(
      "Choose the game or another configured program to start through MO2's virtual "
      "file system."));
  ui->startButton->setWhatsThis(tr(
      "Start the selected program with the active profile. The small arrow on the "
      "right has the shortcut options."));

  ui->dataTree->setWhatsThis(tr(
      "Shows the game's folder as the game sees it, with the active mods applied. "
      "The Origin column says which mod supplies each file."));
  ui->savegameList->setWhatsThis(tr(
      "Browse the save files available to this profile. Configure "
      "its route in Tools > Save isolation to keep saves separate "
      "per MO2 profile, share a named save profile in this instance, or use "
      "the global Steam save folder."));
  ui->downloadView->setWhatsThis(tr(
      "Downloaded archives for this instance appear here. Double-click an "
      "archive to install it. To choose its priority, drag it from this list "
      "onto the mod list while sorting by Priority."));

  if (game->gameShortName().compare("eldenring", Qt::CaseInsensitive) != 0) {
    return;
  }

  ui->modList->setWhatsThis(tr(
      "Installed Elden Ring mods appear here. Checked mods are active in this "
      "profile and can provide virtual game files or native DLLs. Keep only one "
      "version of a mutually exclusive mod active."));
  ui->activeModsCounter->setWhatsThis(tr(
      "Shows how many active mods are visible in the mod list. Filtering the "
      "list changes this count; hover over the counter to see the total and "
      "visible counts by mod type."));
  ui->actionChange_Game->setWhatsThis(tr(
      "Open the instance manager to switch between this Elden Ring setup and "
      "other independent MO2 instances."));
  ui->actionNexus->setWhatsThis(tr(
      "Open the Nexus Mods page for the currently managed game."));
  ui->actionSettings->setWhatsThis(tr(
      "Open MO2 settings. These settings belong to this MO2 installation and "
      "may be separate from settings in other instances."));
  ui->actionTool->setWhatsThis(tr(
      "Open tools available in this MO2 instance. Elden Ring tools include "
      "Save Isolation for save routes and named saves, Startup Options for "
      "launch and cleanup settings, and Native DLL Profile for native DLL "
      "load order and optional initializers."));
  ui->actionInstallMod->setWhatsThis(tr(
      "Install a mod archive. For Elden Ring, keep the original archive paths "
      "when the mod relies on its packaged folders; use standard MO2 layout "
      "when the archive follows common MO2 or game-data paths."));
}

QString MainWindow::gameGuideTitle(const MOBase::IPluginGame* game) const
{
  return game != nullptr &&
                 game->gameShortName().compare("nightreign", Qt::CaseInsensitive) == 0
             ? tr("Nightreign guide")
             : tr("Elden Ring guide");
}

void MainWindow::showEldenRingGuide()
{
  QDialog guide(this);
  guide.setObjectName(QStringLiteral("EldenRingGuideDialog"));
  const QString guideTitle = gameGuideTitle(m_OrganizerCore.managedGame());
  guide.setWindowTitle(guideTitle);
  guide.setWindowIcon(windowIcon());
  guide.setMinimumSize(760, 480);
  guide.resize(900, 560);
  guide.setWindowFlag(Qt::WindowType::WindowContextHelpButtonHint, false);

  auto* layout = new QVBoxLayout(&guide);
  layout->setContentsMargins(16, 16, 16, 14);
  layout->setSpacing(10);

  auto* headerPanel = new QFrame(&guide);
  headerPanel->setObjectName(QStringLiteral("eldenRingGuideHeader"));
  auto* header = new QHBoxLayout(headerPanel);
  header->setContentsMargins(12, 10, 14, 10);
  header->setSpacing(12);
  auto* logo = new QLabel(headerPanel);
  logo->setObjectName(QStringLiteral("eldenRingGuideLogo"));
  logo->setFixedSize(54, 54);
  logo->setAlignment(Qt::AlignmentFlag::AlignCenter);
  const QString appDirectory = QApplication::applicationDirPath();
  QPixmap logoPixmap(appDirectory + QStringLiteral("/resources/mo_icon.png"));
  if (logoPixmap.isNull()) {
    logoPixmap.load(appDirectory + QStringLiteral("/splash.png"));
  }
  if (!logoPixmap.isNull()) {
    logo->setPixmap(logoPixmap.scaled(
        QSize(34, 34), Qt::AspectRatioMode::KeepAspectRatio,
        Qt::TransformationMode::SmoothTransformation));
  }
  header->addWidget(logo);

  QString activeGame = tr("Not detected");
  if (const auto* game = m_OrganizerCore.managedGame()) {
    activeGame = game->gameName();
  }
  QString activeProfile = tr("Not selected");
  if (const auto* profile = m_OrganizerCore.currentProfile()) {
    activeProfile = profile->name();
  }
  auto* headingText = new QWidget(headerPanel);
  headingText->setObjectName(QStringLiteral("eldenRingGuideHeaderText"));
  auto* headingLayout = new QVBoxLayout(headingText);
  headingLayout->setContentsMargins(0, 0, 0, 0);
  headingLayout->setSpacing(3);
  auto* heading = new QLabel(guideTitle, headingText);
  heading->setObjectName(QStringLiteral("eldenRingGuideTitle"));
  auto* subtitle = new QLabel(
      tr("Profiles, archives, native DLLs, saves, and launching the game."),
      headingText);
  subtitle->setObjectName(QStringLiteral("eldenRingGuideSubtitle"));
  subtitle->setWordWrap(true);
  auto* context = new QLabel(
      tr("Current game: %1  ·  Active profile: %2")
          .arg(activeGame, activeProfile),
      headingText);
  context->setObjectName(QStringLiteral("eldenRingGuideContext"));
  context->setWordWrap(true);
  headingLayout->addWidget(heading);
  headingLayout->addWidget(subtitle);
  headingLayout->addWidget(context);
  header->addWidget(headingText, 1);
  layout->addWidget(headerPanel);

  auto* tabs = new QTabWidget(&guide);
  tabs->setObjectName(QStringLiteral("eldenRingGuideTabs"));

  const auto makeCard = [](QWidget* parent, const QString& title,
                           const QString& content) {
    auto* card = new QFrame(parent);
    card->setObjectName(QStringLiteral("eldenRingGuideCard"));
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(12, 10, 12, 10);
    cardLayout->setSpacing(6);
    auto* titleLabel = new QLabel(title, card);
    titleLabel->setObjectName(QStringLiteral("eldenRingGuideCardTitle"));
    titleLabel->setWordWrap(true);
    auto* text = new QLabel(content, card);
    text->setObjectName(QStringLiteral("eldenRingGuideCardText"));
    text->setWordWrap(true);
    text->setTextFormat(Qt::TextFormat::RichText);
    text->setAlignment(Qt::AlignmentFlag::AlignLeft |
                       Qt::AlignmentFlag::AlignTop);
    text->setMargin(0);
    cardLayout->addWidget(titleLabel);
    cardLayout->addWidget(text);
    cardLayout->addStretch(1);
    return card;
  };

  const auto addGuideTab = [&](const QString& tabTitle,
                               const QString& pageTitle,
                               const QString& pageDescription,
                               const std::vector<std::pair<QString, QString>>& cards) {
    auto* page = new QWidget(tabs);
    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(14, 12, 14, 12);
    pageLayout->setSpacing(8);

    auto* intro = new QFrame(page);
    intro->setObjectName(QStringLiteral("eldenRingGuidePageIntro"));
    auto* introLayout = new QVBoxLayout(intro);
    introLayout->setContentsMargins(12, 9, 12, 9);
    introLayout->setSpacing(3);
    auto* introHeading = new QLabel(pageTitle, intro);
    introHeading->setObjectName(QStringLiteral("eldenRingGuidePageTitle"));
    auto* introDescription = new QLabel(pageDescription, intro);
    introDescription->setObjectName(
        QStringLiteral("eldenRingGuidePageDescription"));
    introDescription->setWordWrap(true);
    introLayout->addWidget(introHeading);
    introLayout->addWidget(introDescription);
    pageLayout->addWidget(intro);

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    for (int index = 0; index < static_cast<int>(cards.size()); ++index) {
      const int row = index / 2;
      const int column = index % 2;
      grid->addWidget(makeCard(page, cards[index].first, cards[index].second),
                      row, column);
    }
    pageLayout->addLayout(grid);
    pageLayout->addStretch(1);
    tabs->addTab(page, tabTitle);
  };

  addGuideTab(
      tr("Profiles and archives"), tr("Profiles and installation"),
      tr("Choose the active profile and understand how MO2 resolves files and "
         "archive layouts."),
      {{tr("Profiles"),
        tr("<p>Enable mods with their switches. Each profile keeps its own "
           "enabled mod list. Configure save routes in "
           "<b>Tools &gt; Save isolation</b>.</p>")},
       {tr("Mod priority"),
        tr("<p>The left list controls file priority when mods provide the same "
           "file. The <b>Data</b> tab shows which mod wins. Avoid enabling two "
           "versions of the same mod at once.</p>")},
       {tr("Keep original archive structure"),
        tr("<p>Choose this when a mod expects its packaged paths to remain "
           "intact. Revamped removes only redundant outer wrappers and keeps "
           "the files inside their original folders, including DLL locations "
           "and documentation.</p>")},
       {tr("Standard MO2 layout"),
        tr("<p>Choose this when an archive follows common MO2 or game-data "
           "paths. Recognized native-mod DLLs and related files are routed to "
           "this instance's game DLLs folder.</p>")}});

  addGuideTab(
      tr("Native DLLs and saves"), tr("Native DLLs and save profiles"),
      tr("These tools keep their choices with the active MO2 profile."),
      {{tr("DLL detection"),
        tr("<p>Native DLL Profile lists DLL routes from enabled mods. MO2's "
           "route index is used when available; older mods are scanned in "
           "their native DLL folders. Detected paths are checked against MO2's "
           "virtual file system.</p>")},
       {tr("Load order and initializers"),
        tr("<p>Associate detected DLLs with their MO2 mods and set their load "
           "order for each profile. Enter the initializer export documented "
           "by a mod only when it requires one. This profile does not enable "
           "or disable the MO2 mod.</p>")},
       {tr("Save routes"),
        tr("<p>Save Isolation can keep saves per MO2 profile, share them among "
           "profiles in this instance, or use the global Steam save folder. "
           "The first two modes also support named save profiles while the "
           "game still finds its usual save file.</p>")},
       {tr("Restart and online safety"),
        tr("<p>Changes between profile-isolated and instance-shared saves "
           "take effect on the next game launch. Switching to or from the "
           "global Steam save applies when the Save Isolation window closes; "
           "MO2 never needs a restart for it. Routing only changes save files; it does not change Easy Anti-Cheat "
           "or network mode, and does not make modded saves safe for online "
           "play.</p>")}});

  addGuideTab(
      tr("Data and launch"), tr("Data, downloads, and launch"),
      tr("MO2 presents a virtual game directory and launches programs through "
         "the active profile."),
      {{tr("Data"),
        tr("<p><b>Data</b> shows the virtual game directory and the mod that "
           "provides each file. It does not copy files into the physical game "
           "folder.</p>")},
       {tr("Downloads"),
        tr("<p><b>Downloads</b> lists archives ready to install. Choose an "
           "archive there or use <b>Install</b> to browse for one.</p>")},
       {tr("Run"),
        tr("<p>The <b>Run</b> button starts the selected program with the "
           "active profile. Its arrow opens shortcut options.</p>")},
       {tr("More help"),
        tr("<p>The <b>…</b> menu offers this guide, the Mod Organizer 2 documentation, "
           "a game support wiki when its MO2 plugin provides one, <i>Report a problem</i>, "
           "<i>Create bug report</i>, and <i>About MO2 Revamped</i>.</p>")}});

  layout->addWidget(tabs, 1);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::StandardButton::Close,
                                       &guide);
  connect(buttons, &QDialogButtonBox::rejected, &guide, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &guide, &QDialog::accept);
  if (auto* closeButton =
          buttons->button(QDialogButtonBox::StandardButton::Close)) {
    connect(closeButton, &QPushButton::clicked, &guide, &QDialog::accept);
  }
  layout->addWidget(buttons);
  guide.exec();
}

void MainWindow::revampedRepositoryTriggered()
{
  shell::Open(QUrl("https://github.com/ArialSenki/MO2-Revamped"));
}

void MainWindow::gameSupportTriggered()
{
  shell::Open(QUrl(m_OrganizerCore.managedGame()->getSupportURL()));
}

void MainWindow::issueTriggered()
{
  shell::Open(QUrl("https://github.com/ArialSenki/MO2-Revamped/issues"));
}

void MainWindow::on_actionInstallMod_triggered()
{
  ui->modList->actions().installMod();
}

void MainWindow::on_action_Refresh_triggered()
{
  refreshProfile_activated();
}

void MainWindow::on_actionAdd_Profile_triggered()
{
  const QString previousName = m_OrganizerCore.currentProfile()->name();
  bool activeChanged          = false;
  for (;;) {
    QString selectedProfile;
    {
      ProfilesDialog profilesDialog(previousName, m_OrganizerCore, this);

      // workaround: need to disable monitoring of the saves directory, otherwise the
      // active profile directory is locked
      m_SavesTab->stopMonitorSaves();
      profilesDialog.exec();
      selectedProfile = profilesDialog.selectedProfile().value_or("");
      activeChanged   = activeChanged || profilesDialog.activeProfileChanged();
    }

    m_SavesTab->refreshSaveList();  // since the save list may now be outdated we have
                                    // to refresh it completely

    // the dialog opens again only while no profile is left: a profile that
    // could not be created, with others there, no longer keeps it coming back
    if (refreshProfiles(false)) {
      selectProfileAfterDialog(selectedProfile.isEmpty() ? previousName
                                                         : selectedProfile,
                               activeChanged);
      break;
    }
  }

  auto saveGames = m_OrganizerCore.gameFeatures().gameFeature<LocalSavegames>();
  if (saveGames != nullptr) {
    if (saveGames->prepareProfile(m_OrganizerCore.currentProfile())) {
      m_SavesTab->refreshSaveList();
    }
  }

  auto invalidation = m_OrganizerCore.gameFeatures().gameFeature<BSAInvalidation>();
  if (invalidation != nullptr) {
    if (invalidation->prepareProfile(m_OrganizerCore.currentProfile())) {
      QTimer::singleShot(5, this, [this] {
        m_OrganizerCore.refresh();
      });
    }
  }
}

void MainWindow::on_actionModify_Executables_triggered()
{
  const auto sel = (m_OldExecutableIndex > 0 ? m_OldExecutableIndex - 1 : 0);

  modifyExecutablesDialog(sel);
}

void MainWindow::refresherProgress(const DirectoryRefreshProgress* p)
{
  if (p->finished()) {
    setEnabled(true);
    ui->statusBar->setProgress(100);
  } else {
    setEnabled(false);
    ui->statusBar->setProgress(p->percentDone());
  }
}

void MainWindow::onDirectoryStructureChanged()
{
  // some problem-reports may rely on the virtual directory tree so they need to be
  // updated now
  scheduleCheckForProblems();
  m_DataTab->updateTree();
  listNewPrograms();
}

void MainWindow::listNewPrograms()
{
  // a mod just installed can bring a launcher the game plugin offers as an
  // executable (ELDEN RING Reforged's online mode): it is listed now instead
  // of on the next start, and saved so plugins reading the instance's
  // executables see it too
  if (const auto* game = m_OrganizerCore.managedGame()) {
    // MO2 Revamped: a program from a mod's Root folder only from a mod enabled
    // in this profile
    // (the list belongs to the core, which outlives this window)
    m_OrganizerCore.executablesList()->setRootModFilter(
        [core = &m_OrganizerCore](const QString& mod) {
          const Profile* profile   = core->currentProfile();
          const unsigned int index = ModInfo::getIndex(mod);
          if (profile == nullptr || index == UINT_MAX || index >= profile->numMods()) {
            return false;
          }
          try {
            return profile->modEnabled(index);
            // cov-exclude-begin: the index is below numMods(), the only thing modEnabled() throws for
          } catch (const std::exception&) {
            return false;
          }
          // cov-exclude-end
        });
    // MO2 Revamped: not the ones the user removed or renamed in Edit programs
    if (m_OrganizerCore.executablesList()->addMissingFromPlugin(
            game, m_OrganizerCore.settings().removedPluginExecutables(),
            m_OrganizerCore.settings().paths().mods())) {
      const QString selected = ui->executablesListBox->currentText();
      m_OrganizerCore.executablesList()->store(m_OrganizerCore.settings());
      m_OrganizerCore.settings().sync();
      refreshExecutablesList();
      const int index = ui->executablesListBox->findText(selected);
      if (index > 0) {
        ui->executablesListBox->setCurrentIndex(index);
      }
    }
  }

  // the script extender MO2 just copied into the game folder
  if (m_WasVisible && !m_ScriptExtenderOffered) {
    QTimer::singleShot(0, this, [this] {
      offerScriptExtenderLaunch();
    });
  }
}

void MainWindow::modInstalled(const QString& modName)
{
  if (!m_OrganizerCore.settings().interface().checkUpdateAfterInstallation()) {
    return;
  }
  // MO2 Revamped: not for a collection's mods: the collection names the exact
  // file, and one update check per mod (a list of all its files) is what ran
  // into Nexus' request limit with hundreds of mods
  if (qApp->property("mo2r.collectionInstall").toBool() ||
      qApp->property("mo2r.collectionQuiet").toBool()) {
    return;
  }

  unsigned int index = ModInfo::getIndex(modName);

  if (index == UINT_MAX) {
    return;
  }

  const auto installedMod = ModInfo::getByIndex(index);
  if (installedMod->nexusId() <= 0 ||
      installedMod->repository().compare("Nexus", Qt::CaseInsensitive) != 0) {
    log::info("Skipping automatic Nexus update check for '{}' (repository '{}', "
              "mod ID {}).",
              modName, installedMod->repository(), installedMod->nexusId());
    return;
  }

  // force an update to happen
  ui->modList->actions().checkModsForUpdates(
      {m_OrganizerCore.modList()->index(index, 0)});
}

// MO2 Revamped: the game whose Nexus page stands for this one. A game without a
// page of its own (Skyrim VR, TTW, Fallout 4 VR) has its first source's, else
// that of the first game it takes mods from
static QString nexusPageGame(const IPluginGame* game)
{
  if (game->gameNexusName().isEmpty()) {
    const QStringList others = game->primarySources() + game->validShortNames();
    if (!others.isEmpty()) {
      return others.first();
    }
  }
  return game->gameShortName();
}

static bool categoryEditorOpen()
{
  for (auto* window : QApplication::topLevelWidgets()) {
    if (window->isVisible() && qobject_cast<CategoriesDialog*>(window)) {
      return true;
    }
  }
  return false;
}

static bool categorySessionReady()
{
  // validated() opens a progress dialog if a login is still in flight.
  auto* access = NexusInterface::instance().getAccessManager();
  return !access->validateWaiting() && access->validated();
}

void MainWindow::syncCategoriesWhenReady()
{
  if (!m_WasVisible || m_categorySyncAttempted || m_categoryImportRequest >= 0 ||
      !m_CategoryFactory.categoriesReadable()) {
    return;
  }
  requestCategories(true);
}

void MainWindow::importCategories(bool)
{
  requestCategories(false);
}

void MainWindow::requestCategories(bool automatic)
{
  auto& settings   = m_OrganizerCore.settings();
  const auto* game = settings.game().plugin();
  if (!game || !settings.nexus().categoryMappings() ||
      settings.network().offlineMode() || (automatic && !categorySessionReady()) ||
      categoryEditorOpen()) {
    return;
  }

  const auto page = nexusPageGame(game);
  const auto* source =
      game->gameNexusName().isEmpty() ? m_OrganizerCore.getGame(page) : game;
  m_categoryImportDomain = source ? source->gameNexusName() : QString();
  if (automatic && m_categoryImportDomain.isEmpty()) {
    return;
  }
  m_categorySyncAttempted   = true;
  m_categoryImportAutomatic = automatic;
  NexusInterface& nexus = NexusInterface::instance();
  nexus.setPluginContainer(&m_OrganizerCore.pluginContainer());
  const QVariant tag = automatic ? QVariant(QStringLiteral("automaticCategories"))
                                 : QVariant();
  m_categoryImportRequest = nexus.requestGameInfo(page, this, tag, QString());
}

static bool applyNexusCategory(const ModInfo::Ptr& mod, const IPluginGame* game)
{
  auto* regular = dynamic_cast<ModInfoRegular*>(mod.data());
  if (!regular || regular->gameName().isEmpty() ||
      !NexusCategoryGame::matches(game, regular->gameName()) ||
      !regular->applyNexusCategoryIfUnset()) {
    return false;
  }
  regular->saveMeta();
  return true;
}

static std::set<int> usedCategoryIDs()
{
  std::set<int> inUse;
  for (unsigned int i = 0; i < ModInfo::getNumMods(); ++i) {
    if (const auto mod = ModInfo::getByIndex(i)) {
      const auto& ids = mod->getCategories();
      inUse.insert(ids.begin(), ids.end());
    }
  }
  return inUse;
}

void MainWindow::applyCachedNexusCategories()
{
  auto& settings   = m_OrganizerCore.settings();
  const auto* game = settings.game().plugin();
  if (!game || !settings.nexus().categoryMappings() ||
      !m_CategoryFactory.categoriesReadable() || categoryEditorOpen()) {
    return;
  }
  // Avoid writing a second copy of meta.ini while the periodic writer is
  // finishing. Only newly assigned mods need a save or a model notification.
  if (m_MetaSave.isRunning()) {
    m_MetaSave.waitForFinished();
  }
  {
    // Migration saves the local files and emits categoriesSaved() synchronously.
    // Keep its UI updates, but leave the first or pending Nexus refresh intact.
    const QScopedValueRollback<bool> attempted(m_categorySyncAttempted);
    const QScopedValueRollback<int> request(m_categoryImportRequest);
    if (m_CategoryFactory.migrateBundledCategories(usedCategoryIDs())) {
      ui->modList->refreshFilters();
    }
  }
  const auto count = ModInfo::getNumMods();
  for (unsigned int index = 0; index < count; ++index) {
    if (applyNexusCategory(ModInfo::getByIndex(index), game)) {
      m_OrganizerCore.modList()->notifyChange(index);
    }
  }
}

void MainWindow::showMessage(const QString& message)
{
  MessageDialog::showMessage(message, this);
}

void MainWindow::showError(const QString& message)
{
  reportError(message);
}

void MainWindow::modRenamed(const QString& oldName, const QString& newName)
{
  Profile::renameModInAllProfiles(oldName, newName);

  // immediately refresh the active profile because the data in memory is invalid
  m_OrganizerCore.currentProfile()->refreshModStatus();

  // also fix the directory structure
  try {
    if (m_OrganizerCore.directoryStructure()->originExists(ToWString(oldName))) {
      FilesOrigin& origin =
          m_OrganizerCore.directoryStructure()->getOriginByName(ToWString(oldName));
      origin.setName(ToWString(newName));
    } else {
    }
    // cov-exclude-begin: originExists() was just true and setName() throws nothing; only running out of memory gets here
  } catch (const std::exception& e) {
    reportError(tr("failed to change origin name: %1").arg(e.what()));
  }
  // cov-exclude-end
}

void MainWindow::fileMoved(const QString& filePath, const QString& oldOriginName,
                           const QString& newOriginName)
{
  const FileEntryPtr filePtr =
      m_OrganizerCore.directoryStructure()->findFile(ToWString(filePath));
  if (filePtr.get() != nullptr) {
    try {
      if (m_OrganizerCore.directoryStructure()->originExists(
              ToWString(newOriginName))) {
        FilesOrigin& newOrigin = m_OrganizerCore.directoryStructure()->getOriginByName(
            ToWString(newOriginName));

        QString fullNewPath = ToQString(newOrigin.getPath()) + "\\" + filePath;
        WIN32_FIND_DATAW findData;
        HANDLE hFind;
        hFind = ::FindFirstFileW(ToWString(fullNewPath).c_str(), &findData);
        filePtr->addOrigin(newOrigin.getID(), findData.ftCreationTime, L"", -1);
        FindClose(hFind);
      }
      if (m_OrganizerCore.directoryStructure()->originExists(
              ToWString(oldOriginName))) {
        FilesOrigin& oldOrigin = m_OrganizerCore.directoryStructure()->getOriginByName(
            ToWString(oldOriginName));
        filePtr->removeOrigin(oldOrigin.getID());
      }
      // cov-exclude-begin: both origins were just found and the file's own calls throw nothing; only running out of memory gets here
    } catch (const std::exception& e) {
      reportError(tr("failed to move \"%1\" from mod \"%2\" to \"%3\": %4")
                      .arg(filePath, oldOriginName, newOriginName,
                           QString::fromUtf8(e.what())));
    }
    // cov-exclude-end
  } else {
    // this is probably not an error, the specified path is likely a directory
  }
}

void MainWindow::modRemoved(const QString& fileName)
{
  if (!fileName.isEmpty() && !QFileInfo(fileName).isAbsolute()) {
    m_OrganizerCore.downloadManager()->markUninstalled(fileName);
  }
}

void MainWindow::displayModInformation(ModInfo::Ptr modInfo, unsigned int modIndex,
                                       ModInfoTabIDs tabID)
{
  ui->modList->actions().displayModInformation(modInfo, modIndex, tabID);
}

bool MainWindow::closeWindow()
{
  return close();
}

void MainWindow::setWindowEnabled(bool enabled)
{
  setEnabled(enabled);
}

void MainWindow::refreshProfile_activated()
{
  m_OrganizerCore.refresh();
}

void MainWindow::saveArchiveList()
{
  if (m_OrganizerCore.isArchivesInit()) {
    // MO2 Revamped: a list that can't be saved throws (the old file stays and
    // the next save writes it again); that reached the event loop
    try {
      SafeWriteFile archiveFile(m_OrganizerCore.currentProfile()->getArchivesFileName());
      for (int i = 0; i < ui->bsaList->topLevelItemCount(); ++i) {
        QTreeWidgetItem* tlItem = ui->bsaList->topLevelItem(i);
        for (int j = 0; j < tlItem->childCount(); ++j) {
          QTreeWidgetItem* item = tlItem->child(j);
          if (item->checkState(0) == Qt::Checked) {
            archiveFile->write(item->text(0).toUtf8().append("\r\n"));
          }
        }
      }
      archiveFile.commitIfDifferent(m_ArchiveListHash);
    } catch (const std::exception& e) {
      reportError(tr("Failed to save the archive list: %1").arg(e.what()));
    }
  } else {
    log::debug("archive list not initialised");
  }
}

void MainWindow::openInstanceFolder()
{
  QString dataPath = qApp->property("dataPath").toString();
  shell::Explore(dataPath);
}

void MainWindow::openInstallFolder()
{
  shell::Explore(qApp->applicationDirPath());
}

void MainWindow::openPluginsFolder()
{
  QString pluginsPath =
      QCoreApplication::applicationDirPath() + "/" + ToQString(AppConfig::pluginPath());
  shell::Explore(pluginsPath);
}

void MainWindow::openStylesheetsFolder()
{
  QString ssPath = QCoreApplication::applicationDirPath() + "/" +
                   ToQString(AppConfig::stylesheetsPath());
  shell::Explore(ssPath);
}

void MainWindow::openProfileFolder()
{
  shell::Explore(m_OrganizerCore.currentProfile()->absolutePath());
}

void MainWindow::openIniFolder()
{
  if (m_OrganizerCore.currentProfile()->localSettingsEnabled()) {
    shell::Explore(m_OrganizerCore.currentProfile()->absolutePath());
  } else {
    shell::Explore(m_OrganizerCore.managedGame()->documentsDirectory());
  }
}

void MainWindow::openDownloadsFolder()
{
  shell::Explore(m_OrganizerCore.settings().paths().downloads());
}

void MainWindow::openModsFolder()
{
  shell::Explore(m_OrganizerCore.settings().paths().mods());
}

void MainWindow::openGameFolder()
{
  shell::Explore(m_OrganizerCore.managedGame()->gameDirectory());
}

QDir MainWindow::myGamesFolder() const
{
  // where the documents are the saves, the profile's route can be elsewhere
  const IPluginGame* game = m_OrganizerCore.managedGame();
  return game->documentsDirectory() == game->savesDirectory()
             ? m_SavesTab->currentSavesDir()
             : game->documentsDirectory();
}

void MainWindow::openMyGamesFolder()
{
  shell::Explore(myGamesFolder());
}

QMenu* MainWindow::createModListOptionsMenu()
{
  QMenu* menu = nullptr;
  if (m_OrganizerCore.gameFeatures().gameFeature<GamePlugins>()) {
    menu = new ModListGlobalContextMenu(
        m_OrganizerCore, ui->modList, this,
        [this] { createModListBackup(); },
        [this] { restoreModListBackup(); },
        [this] { deleteProfileModListBackup(); },
        [this] { createPluginOrderBackup(); },
        [this] { restorePluginOrderBackup(); },
        [this] { deleteProfileLoadOrderBackup(); });
  } else {
    menu = new ModListGlobalContextMenu(
        m_OrganizerCore, ui->modList, this,
        [this] { createModListBackup(); },
        [this] { restoreModListBackup(); },
        [this] { deleteProfileModListBackup(); });
  }

  menu->setObjectName(QStringLiteral("modListOptionsMenu"));
  return menu;
}

QMenu* MainWindow::openFolderMenu()
{
  QMenu* FolderMenu = new QMenu(this);
  FolderMenu->setObjectName(QStringLiteral("openFolderMenuPopup"));
  auto addFolderAction = [this, FolderMenu](const QString& text, const QString& icon,
                                             const char* slot, const QString& route) {
    QAction* action = FolderMenu->addAction(text, this, slot);
    action->setIcon(FluentIcons::icon(icon));
    action->setProperty("folderRoute", route);
  };

  // games without a "My Games" folder (Elden Ring keeps its documents in
  // AppData, next to the saves) and without INI files get fitting entries
  const IPluginGame* game = m_OrganizerCore.managedGame();
  const bool documentsAreSaves =
      game->documentsDirectory() == game->savesDirectory();

  addFolderAction(tr("Game"), ":/MO/gui/mainwindow/files/game-data.svg",
                  SLOT(openGameFolder()), QStringLiteral("game"));
  FolderMenu->actions().constLast()->setIcon(FluentIcons::glyph(0xE7FC));
  if (documentsAreSaves) {
    addFolderAction(tr("Saves"), ":/MO/gui/mainwindow/files/save.svg",
                    SLOT(openMyGamesFolder()), QStringLiteral("myGames"));
  } else {
    // MO2 Revamped: "My Games" only where the game's folder is there (the
    // Bethesda games); Cyberpunk's or Baldur's Gate 3's is elsewhere
    const bool inMyGames = QDir::fromNativeSeparators(game->documentsDirectory().absolutePath())
                               .contains(QStringLiteral("/My Games/"), Qt::CaseInsensitive);
    addFolderAction(inMyGames ? tr("My Games") : tr("Documents"),
                    ":/MO/gui/mainwindow/files/folder.svg", SLOT(openMyGamesFolder()),
                    QStringLiteral("myGames"));
  }
  if (!game->iniFiles().isEmpty()) {
    addFolderAction(tr("INI files"), ":/MO/gui/mainwindow/files/config.svg",
                    SLOT(openIniFolder()), QStringLiteral("ini"));
  }

  addMenuSection(FolderMenu, tr("MO2 instance"));
  addFolderAction(tr("Instance"), ":/MO/gui/mainwindow/instance.svg",
                  SLOT(openInstanceFolder()), QStringLiteral("instance"));
  addFolderAction(tr("Mods"), ":/MO/gui/contextmenu/all-mods.svg",
                  SLOT(openModsFolder()), QStringLiteral("mods"));
  addFolderAction(tr("Profile"), ":/MO/gui/mainwindow/profile.svg",
                  SLOT(openProfileFolder()), QStringLiteral("profile"));
  addFolderAction(tr("Downloads"), ":/MO/gui/mainwindow/install.svg",
                  SLOT(openDownloadsFolder()), QStringLiteral("downloads"));

  addMenuSection(FolderMenu, tr("MO2 installation"));
  addFolderAction(tr("Program folder"), ":/MO/gui/mainwindow/files/folder.svg",
                  SLOT(openInstallFolder()), QStringLiteral("program"));
  addFolderAction(tr("Plugins"), ":/MO/gui/mainwindow/status/plugin-flag.svg",
                  SLOT(openPluginsFolder()), QStringLiteral("plugins"));
  addFolderAction(tr("Stylesheets"), ":/MO/gui/mainwindow/files/text.svg",
                  SLOT(openStylesheetsFolder()), QStringLiteral("stylesheets"));
  QAction* logsAction = FolderMenu->addAction(tr("Logs"), [=] {
    ui->logList->openLogsFolder();
  });
  logsAction->setIcon(FluentIcons::glyph(0xE9F9));
  logsAction->setProperty("folderRoute", QStringLiteral("logs"));

  connect(FolderMenu, &QMenu::aboutToShow, this, [this, FolderMenu] {
    const QString dataPath = qApp->property("dataPath").toString();
    const QString appPath = QCoreApplication::applicationDirPath();

    for (QAction* action : FolderMenu->actions()) {
      const QString route = action->property("folderRoute").toString();
      if (route.isEmpty()) {
        continue;
      }

      QString path;
      QString description;
      if (route == QLatin1String("game")) {
        path = m_OrganizerCore.managedGame()->gameDirectory().absolutePath();
        description = tr("Open the active game's installation folder.");
      } else if (route == QLatin1String("myGames")) {
        path = myGamesFolder().absolutePath();
        description = m_OrganizerCore.managedGame()->documentsDirectory() ==
                              m_OrganizerCore.managedGame()->savesDirectory()
                          ? tr("Open the saves folder this profile uses.")
                          : tr("Open the game's documents folder.");
      } else if (route == QLatin1String("ini")) {
        const auto* profile = m_OrganizerCore.currentProfile();
        path = profile->localSettingsEnabled()
                   ? profile->absolutePath()
                   : m_OrganizerCore.managedGame()->documentsDirectory().absolutePath();
        description = tr("Open the INI folder used by the active profile.");
      } else if (route == QLatin1String("instance")) {
        path = dataPath;
        description = tr("Open this MO2 instance's data folder.");
      } else if (route == QLatin1String("mods")) {
        path = m_OrganizerCore.settings().paths().mods();
        description = tr("Open this instance's managed mods folder.");
      } else if (route == QLatin1String("profile")) {
        path = m_OrganizerCore.currentProfile()->absolutePath();
        description = tr("Open the selected profile's folder.");
      } else if (route == QLatin1String("downloads")) {
        path = m_OrganizerCore.settings().paths().downloads();
        description = tr("Open this instance's downloaded archives folder.");
      } else if (route == QLatin1String("program")) {
        path = appPath;
        description = tr("Open the MO2 program folder.");
      } else if (route == QLatin1String("plugins")) {
        path = appPath + "/" + ToQString(AppConfig::pluginPath());
        description = tr("Open the MO2 plugins folder.");
      } else if (route == QLatin1String("stylesheets")) {
        path = appPath + "/" + ToQString(AppConfig::stylesheetsPath());
        description = tr("Open the installed stylesheets folder.");
      } else if (route == QLatin1String("logs")) {
        path = dataPath + "/" + QString::fromStdWString(AppConfig::logPath());
        description = tr("Open this MO2 instance's logs folder.");
      }

      if (!path.isEmpty()) {
        path = QDir::toNativeSeparators(QDir::cleanPath(path));
        action->setToolTip(tr("%1\n%2").arg(description, path));
      }
    }
  });

  return FolderMenu;
}

void MainWindow::linkToolbar()
{
  Executable* exe = getSelectedExecutable();
  if (!exe) {
    return;
  }

  exe->setShownOnToolbar(!exe->isShownOnToolbar());
  updatePinnedExecutables();
}

void MainWindow::linkDesktop()
{
  if (auto* exe = getSelectedExecutable()) {
    env::Shortcut(*exe).toggle(env::Shortcut::Desktop);
  }
}

void MainWindow::linkMenu()
{
  if (auto* exe = getSelectedExecutable()) {
    env::Shortcut(*exe).toggle(env::Shortcut::StartMenu);
  }
}

void MainWindow::updateShortcutActionIcons()
{
  const Executable* exe = getSelectedExecutable();
  if (!exe) {
    m_LinkToolbar->setEnabled(false);
    m_LinkDesktop->setEnabled(false);
    m_LinkStartMenu->setEnabled(false);
    return;
  }

  m_LinkToolbar->setEnabled(true);
  m_LinkDesktop->setEnabled(true);
  m_LinkStartMenu->setEnabled(true);

  const QIcon addIcon = FluentIcons::icon(":/MO/gui/mainwindow/shortcut-add.svg");
  const QIcon removeIcon = FluentIcons::icon(":/MO/gui/mainwindow/shortcut-remove.svg");

  env::Shortcut shortcut(*exe);

  // the icon alone told adding from removing apart; the tooltip says it
  const bool onToolbar = exe->isShownOnToolbar();
  const bool onDesktop = shortcut.exists(env::Shortcut::Desktop);
  const bool inStartMenu = shortcut.exists(env::Shortcut::StartMenu);
  m_LinkToolbar->setIcon(onToolbar ? removeIcon : addIcon);
  m_LinkToolbar->setToolTip(onToolbar ? tr("Remove this program from the command bar")
                                      : tr("Add this program to the command bar"));
  m_LinkDesktop->setIcon(onDesktop ? removeIcon : addIcon);
  m_LinkDesktop->setToolTip(onDesktop ? tr("Remove the desktop shortcut")
                                      : tr("Create a desktop shortcut"));
  m_LinkStartMenu->setIcon(inStartMenu ? removeIcon : addIcon);
  m_LinkStartMenu->setToolTip(inStartMenu ? tr("Remove the Start menu shortcut")
                                          : tr("Create a Start menu shortcut"));
  ui->menuRun->setToolTipsVisible(true);
}

void MainWindow::on_actionSettings_triggered()
{
  Settings& settings = m_OrganizerCore.settings();

  const bool oldCategoryMappings = settings.nexus().categoryMappings();
  QString oldModDirectory(settings.paths().mods());
  QString oldCacheDirectory(settings.paths().cache());
  QString oldProfilesDirectory(settings.paths().profiles());
  const QString oldOverwriteDirectory(settings.paths().overwrite());
  const QString oldDownloadsSetting(settings.paths().downloads(false));
  QString oldManagedGameDirectory(settings.game().directory().value_or(""));
  bool oldDisplayForeign(settings.interface().displayForeign());
  bool oldArchiveParsing(settings.archiveParsing());
  bool proxy                    = settings.network().useProxy();
  DownloadManager* dlManager    = m_OrganizerCore.downloadManager();
  const bool oldCheckForUpdates =
      settings.checkForUpdates() && !settings.network().offlineMode();
  const auto oldChannel         = settings.updateChannel();
  const int oldMaxDumps         = settings.diagnostics().maxCoreDumps();
  const QString oldLanguage     = settings.interface().language();

  SettingsDialog dialog(&m_PluginContainer, settings, this);
  const int settingsResult = dialog.exec();
  // Reset window geometries, only if Settings really saved and closes for it
  if (dialog.restartConfirmed() && settingsResult == QDialog::Accepted) {
    settings.geometry().requestReset();
  }

  auto e = dialog.exitNeeded();

  // the current profile and Overwrite stay open at the old paths until then
  if (oldManagedGameDirectory != settings.game().directory().value_or("") ||
      oldProfilesDirectory != settings.paths().profiles() ||
      oldOverwriteDirectory != settings.paths().overwrite()) {
    e |= Exit::Restart;
  }

  // The main window is retranslated immediately, but plugins, docks and
  // models built at startup keep their text until MO2 starts again.
  if (!e.testFlag(Exit::Restart) && oldLanguage != settings.interface().language()) {
    const auto r = MOBase::RevampedPrompts::choose(
        this, tr("Language changed"), tr("Restart to apply the language everywhere"),
        tr("MO2 Revamped restarts so every window, menu and plugin uses "
           "the new language.") +
            QStringLiteral("\n\n") +
            tr("Some text stays in the previous language until "
               "MO2 Revamped restarts."),
        {{tr("Restart now"), QMessageBox::Yes, true},
         {tr("Later"), QMessageBox::No}},
        QMessageBox::No);

    if (r == QMessageBox::Yes) {
      ExitModOrganizer(Exit::Restart);
    }
  }

  if (e.testFlag(Exit::Restart)) {
    // a restart already agreed to in Settings (Reset window geometries) isn't
    // asked again, unless Settings refused to save and was then cancelled
    const auto r =
        dialog.restartConfirmed() && settingsResult == QDialog::Accepted
            ? QMessageBox::Yes
            : MOBase::TaskDialog(this)
                  .title(tr("Restart Mod Organizer"))
                  .main(tr("Restart Mod Organizer"))
                  .content(
                      tr("Mod Organizer must restart to finish configuration changes"))
                  .icon(QMessageBox::Question)
                  .button({tr("Restart"), QMessageBox::Yes})
                  .button({tr("Continue"),
                           tr("Some changes won't apply until you restart."),
                           QMessageBox::No})
                  .exec();

    if (r == QMessageBox::Yes) {
      ExitModOrganizer(e);
    }
  }

  // a download in progress keeps the folder: the setting doesn't change either
  if (dlManager->getOutputDirectory() != settings.paths().downloads() &&
      dlManager->downloadsInProgress()) {
    // A previous %BASE_DIR% path now resolves against the new base.
    // Pin it to the active directory until the download has finished.
    const auto active = dlManager->getOutputDirectory();
    settings.paths().setDownloads(
        PathSettings::resolve(oldDownloadsSetting, settings.paths().base()) == active
            ? oldDownloadsSetting : active);
    MessageDialog::showMessage(tr("Can't change download directory while "
                                  "downloads are in progress!"),
                               this, true);
  }

  InstallationManager* instManager = m_OrganizerCore.installationManager();
  instManager->setModsDirectory(settings.paths().mods());
  // the folder the downloads really are in, which stays during a download
  instManager->setDownloadDirectory(dlManager->downloadsInProgress()
                                        ? dlManager->getOutputDirectory()
                                        : settings.paths().downloads());

  // Schedule a problem check since diagnose plugins may have been enabled / disabled.
  scheduleCheckForProblems();

  fixCategories();
  if (!oldCategoryMappings && settings.nexus().categoryMappings()) {
    applyCachedNexusCategories();
  }
  syncCategoriesWhenReady();
  ui->modList->refreshFilters();
  ui->modList->refresh();

  m_OrganizerCore.refreshLists();

  updateSortButton();

  if (settings.paths().profiles() != oldProfilesDirectory) {
    refreshProfiles();
  }

  // while a download runs the folder stays, as the message above said; a Base
  // Directory change reaches the downloads path without the setting changing
  if (dlManager->getOutputDirectory() != settings.paths().downloads() &&
      !dlManager->downloadsInProgress()) {
    dlManager->setOutputDirectory(settings.paths().downloads());
  }

  if ((settings.paths().mods() != oldModDirectory) ||
      (settings.interface().displayForeign() != oldDisplayForeign)) {
    m_OrganizerCore.refresh();
  }

  const auto state = settings.archiveParsing();
  if (state != oldArchiveParsing) {
    if (!state) {
      ui->dataTabShowFromArchives->setCheckState(Qt::Unchecked);
      ui->dataTabShowFromArchives->setEnabled(false);
    } else {
      ui->dataTabShowFromArchives->setCheckState(Qt::Checked);
      ui->dataTabShowFromArchives->setEnabled(true);
    }
    m_OrganizerCore.refresh();
  }

  if (settings.paths().cache() != oldCacheDirectory) {
    NexusInterface::instance().setCacheDirectory(settings.paths().cache());
  }

  if (proxy != settings.network().useProxy()) {
    activateProxy(settings.network().useProxy());
  }

  ui->statusBar->checkSettings(m_OrganizerCore.settings());
  m_DownloadsTab->update();

  m_OrganizerCore.setLogLevel(settings.diagnostics().logLevel());

  if (settings.diagnostics().maxCoreDumps() != oldMaxDumps) {
    m_OrganizerCore.cycleDiagnostics();
  }

  toggleRevampedEndorseState();

  // Retire the old channel's notice even if the new check finds no data.
  const bool enabled = settings.checkForUpdates() && !settings.network().offlineMode();
  const bool channelChanged = oldChannel != settings.updateChannel();
  if (!enabled || channelChanged) {
    clearUpdateAvailable();
  }
  if (enabled && (!oldCheckForUpdates || channelChanged)) {
    m_OrganizerCore.checkForUpdates();
  }
}

void MainWindow::onPluginRegistrationChanged()
{
  m_ToolMenuDirty = true;
  updateModPageMenu();
  scheduleCheckForProblems();
  m_DownloadsTab->update();
}

void MainWindow::refreshNexusCategories(CategoriesDialog* dialog)
{
  auto& settings   = m_OrganizerCore.settings();
  const auto* game = settings.game().plugin();
  if (!game || !settings.nexus().categoryMappings() || settings.network().offlineMode()) {
    dialog->setNexusRequest(-1);
    return;
  }
  // A refresh in the editor supersedes the background request, even if the
  // user subsequently cancels the draft.
  m_categoryImportRequest = -1;
  m_categorySyncAttempted = true;
  NexusInterface& nexus = NexusInterface::instance();
  nexus.setPluginContainer(&m_PluginContainer);
  // Use the same game as the initial import. A game with its own Nexus page
  // may also support mods from a game with different category IDs.
  dialog->setNexusRequest(
      nexus.requestGameInfo(nexusPageGame(game), dialog, QVariant(), QString()));
}

void MainWindow::categoriesSaved()
{
  // Manual changes made while Nexus was replying take precedence.
  m_categoryImportRequest = -1;
  m_categorySyncAttempted = true;
  fixCategories();
  // The Category column and its sort can change even on a rename, without
  // any change to the set of IDs held by an individual mod.
  const int count = static_cast<int>(ModInfo::getNumMods());
  if (count > 0) {
    m_OrganizerCore.modList()->notifyChange(0, count - 1);
  }
}

void MainWindow::openPendingCollection(int idleChecks)
{
  // Wait for the first start and theme choice to finish. Check twice, a
  // second apart, so a question that follows another one isn't overtaken.
  const auto& settings = m_OrganizerCore.settings();
  const bool busy = QApplication::activeModalWidget() != nullptr || !isVisible() ||
                    isMinimized() || settings.firstStart() ||
                    !settings.interface().themeChoicePromptCompleted();
  if (busy || idleChecks < 2) {
    QTimer::singleShot(1000, this, [this, busy, idleChecks] {
      openPendingCollection(busy ? 0 : idleChecks + 1);
    });
    return;
  }

  const QString pending = CollectionSession::takePendingCollection();
  if (!pending.isEmpty()) {
    openCollection(pending, true);
    return;
  }

  // MO2 Revamped: a collection left midway (MO2 closed or crashed)
  if (m_CollectionDialog) {
    return;
  }
  const auto unfinished = CollectionSession::findUnfinished();
  if (!unfinished) {
    return;
  }
  const QString text =
      unfinished->total > 0
          ? tr("The collection \"%1\" wasn't finished the last time (%2 of %3 mods "
               "done). Continue installing it?")
                .arg(unfinished->name, QString::number(unfinished->done),
                     QString::number(unfinished->total))
          : tr("The collection \"%1\" wasn't finished the last time. Continue "
               "installing it?")
                .arg(unfinished->name);
  FluentContentDialog dialog(this, QStringLiteral("CollectionResumeDialog"),
                             tr("Unfinished collection"), text);
  auto* resume = dialog.addButton(tr("Continue"), true);
  auto* later  = dialog.addButton(tr("Not now"));
  auto* never  = dialog.addButton(tr("Don't ask again"));
  QPushButton* clicked = nullptr;
  for (auto* b : {resume, later, never}) {
    connect(b, &QPushButton::clicked, &dialog, [&dialog, &clicked, b] {
      clicked = b;
      dialog.accept();
    });
  }
  dialog.askFirst(later);
  dialog.exec();
  if (clicked == resume) {
    openCollection(unfinished->link, true);
  } else if (clicked == never) {
    CollectionSession::stopOfferingResume(unfinished->statePath);
  }
}

void MainWindow::noticeLastCrash(int tries)
{
  const QString path = QString::fromStdWString(OrganizerCore::getGlobalCoreDumpPath());
  if (path.isEmpty()) {
    return;
  }
  // the dumps go here; without the folder they land in MO2's folder or %TEMP%
  QDir dir(path);
  if (!dir.exists() && !QDir().mkpath(path)) {
    log::warn("the crash dumps folder couldn't be created: {}", path);
    return;
  }

  // MO2's own dumps: the newest one, from the last week, not told about yet
  const QFileInfoList dumps = dir.entryInfoList({QStringLiteral("ModOrganizer-*.dmp")},
                                                QDir::Files, QDir::Time);
  if (dumps.isEmpty() ||
      dumps.first().lastModified().daysTo(QDateTime::currentDateTime()) > 7) {
    return;
  }
  const QFileInfo newest = dumps.first();
  const QString marker   = dir.filePath(QStringLiteral("last-noticed.txt"));
  {
    QFile f(marker);
    if (f.open(QIODevice::ReadOnly) &&
        QString::fromUtf8(f.readAll()).trimmed() == newest.fileName()) {
      return;
    }
  }

  // not over a question or the first-start dialogs
  if (QApplication::activeModalWidget() != nullptr || !isVisible() || isMinimized()) {
    if (tries < 60) {
      QTimer::singleShot(2000, this, [this, tries] {
        noticeLastCrash(tries + 1);
      });
    }
    return;
  }

  {
    QSaveFile f(marker);
    if (!f.open(QIODevice::WriteOnly) || f.write(newest.fileName().toUtf8()) < 0 ||
        !f.commit()) {
      log::warn("couldn't write {}", marker);
    }
  }

  log::warn("the last run left a crash dump: {}", newest.absoluteFilePath());
  FluentContentDialog dialog(
      this, QStringLiteral("CrashDumpNoticeDialog"), tr("Mod Organizer crashed"),
      tr("Mod Organizer closed unexpectedly on %1 and saved a crash report:\n%2\n\n"
         "If it happens again, create a bug report and attach it, together with "
         "this file, when you report the problem.")
          .arg(QLocale().toString(newest.lastModified(), QLocale::ShortFormat),
               QDir::toNativeSeparators(newest.absoluteFilePath())));
  // the report is made by the MO2 Revamped Information plugin, when it's on
  QAction* reportAction =
      findChild<QAction*>(QStringLiteral("mo2RevampedDiagnosticsAction"));
  bool report = false;
  if (reportAction != nullptr) {
    auto* create = dialog.addButton(tr("Create bug report"), true);
    connect(create, &QPushButton::clicked, &dialog, [&dialog, &report] {
      report = true;
      dialog.accept();
    });
  }
  auto* open  = dialog.addButton(tr("Open the folder"), reportAction == nullptr);
  auto* close = dialog.addButton(tr("Close"));
  connect(open, &QPushButton::clicked, &dialog, &QDialog::accept);
  connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  if (report) {
    reportAction->trigger();
  } else {
    shell::Explore(newest.absoluteFilePath());
  }
}

void MainWindow::offerFirstSteps(int ticks, int idle)
{
  const QString file = m_OrganizerCore.settings().filename();
  constexpr auto offeredKey = "Settings/revamped_first_steps_offered";
  if (file.isEmpty() || QSettings(file, QSettings::IniFormat).value(offeredKey, false).toBool()) {
    return;
  }
  // only an instance nothing was installed in yet
  if (!QDir(m_OrganizerCore.settings().paths().mods())
           .entryList(QDir::Dirs | QDir::NoDotAndDotDot)
           .isEmpty()) {
    QSettings(file, QSettings::IniFormat).setValue(offeredKey, true);
    return;
  }
  // a new instance made for a collection or a list is already on its way:
  // its window is open (openPendingCollection opens it after two idle seconds)
  if (m_CollectionDialog || m_WabbajackDialog || m_WabbajackBrowser) {
    QSettings(file, QSettings::IniFormat).setValue(offeredKey, true);
    return;
  }
  // after the first-start questions, the pending collection and the crash
  // notice, never over a question: idle twice in a row, as
  // openPendingCollection checks, so a question that follows another one
  // isn't overtaken. The first check waits for the crash notice's 3 seconds;
  // after four minutes of questions it gives up until the next start
  const auto& settings = m_OrganizerCore.settings();
  // A user picking an action from a menu or combo box is still busy. Let
  // the popup close and observe two quiet checks before offering the guide.
  const bool busy = ticks == 0 || QApplication::activeModalWidget() != nullptr ||
                    QApplication::activePopupWidget() != nullptr ||
                    !isVisible() || isMinimized() || settings.firstStart() ||
                    !settings.interface().themeChoicePromptCompleted();
  const int nowIdle = busy ? 0 : idle + 1;
  if (nowIdle < 2) {
    if (ticks < 120) {
      QTimer::singleShot(ticks == 0 ? 4000 : 2000, this, [this, ticks, nowIdle] {
        offerFirstSteps(ticks + 1, nowIdle);
      });
    }
    return;
  }
  QSettings(file, QSettings::IniFormat).setValue(offeredKey, true);

  FluentContentDialog dialog(
      this, QStringLiteral("FirstStepsOfferDialog"), tr("New to MO2 Revamped?"),
      tr("This instance has no mods yet. The first steps show how to connect your "
         "Nexus account, install mods or a whole collection, and start the game.\n\n"
         "The guide is always in the … menu."));
  auto* show  = dialog.addButton(tr("Show the first steps"), true);
  auto* later = dialog.addButton(tr("Not now"));
  connect(show, &QPushButton::clicked, &dialog, &QDialog::accept);
  connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  // the guide opens at the first steps, with its buttons working
  if (auto* guide = findChild<QAction*>(QStringLiteral("revampedGuideAction"))) {
    guide->trigger();
  }
}

void MainWindow::browseCollections()
{
  // every game MO2 Revamped has a plugin for, as the Wabbajack gallery; the
  // instance's own game (and those it takes links for) install from here
  std::vector<CollectionBrowser::Game> games;
  QSet<QString> seen;
  for (IPluginGame* g : m_PluginContainer.plugins<IPluginGame>()) {
    const QString domain = g != nullptr ? g->gameNexusName().trimmed().toLower() : QString();
    if (!domain.isEmpty() && !seen.contains(domain)) {
      seen.insert(domain);
      games.push_back({domain, g->displayGameName()});
    }
  }
  QStringList instanceDomains;
  if (const IPluginGame* game = m_OrganizerCore.managedGame(); game != nullptr) {
    if (!game->gameNexusName().isEmpty()) {
      instanceDomains << game->gameNexusName().trimmed().toLower();
    }
    for (const QString& name : game->validShortNames()) {
      if (const IPluginGame* other = m_OrganizerCore.getGame(name);
          other != nullptr && !other->gameNexusName().isEmpty() &&
          !instanceDomains.contains(other->gameNexusName(), Qt::CaseInsensitive)) {
        instanceDomains << other->gameNexusName().trimmed().toLower();
      }
    }
  }
  if (games.empty()) {
    QMessageBox::information(this, tr("Nexus collections"),
                             tr("This game has no collections on Nexus Mods."));
    return;
  }
  auto* browser = new CollectionBrowser(
      std::move(games), instanceDomains,
      [this](const QString& url) {
        openCollection(url);
      },
      this);
  browser->show();
}

void MainWindow::browseWabbajackLists()
{
  // the lists' files go next to the lists' downloads
  QString downloads = m_OrganizerCore.settings()
                          .instanceValue(QStringLiteral("Settings/wabbajack_downloads_folder"),
                                         QStringLiteral("Wabbajack/downloadsFolder"))
                          .toString();
  if (downloads.isEmpty() && m_OrganizerCore.downloadManager() != nullptr) {
    downloads = m_OrganizerCore.downloadManager()->getOutputDirectory();
  }
  // one gallery: two would download the same list file into one part file
  if (m_WabbajackBrowser) {
    m_WabbajackBrowser->showNormal();
    m_WabbajackBrowser->raise();
    m_WabbajackBrowser->activateWindow();
    return;
  }
  auto* browser = new Wabbajack::ListBrowser(
      m_PluginContainer.plugins<IPluginGame>(), m_OrganizerCore.managedGame(), downloads,
      [this](const QString& path) {
        openWabbajackList(path);
      },
      [this](const QString& path) {
        // the list an open window or a paused install of this instance reads
        const QFileInfo file(path);
        if (m_WabbajackDialog && QFileInfo(m_WabbajackDialog->path()) == file) {
          return true;
        }
        // it reads the instance's ini: once
        const QString resume = WabbajackDialog::resumeList();
        return !resume.isEmpty() && QFileInfo(resume) == file;
      },
      this);
  m_WabbajackBrowser = browser;
  browser->show();
}

void MainWindow::askForWabbajackList()
{
  const QString file = WabbajackDialog::askFile(this);
  if (!file.isEmpty()) {
    openWabbajackList(file);
  }
}

void MainWindow::openWabbajackList(const QString& path)
{
  if (m_WabbajackDialog) {
    if (QFileInfo(m_WabbajackDialog->path()) == QFileInfo(path)) {
      m_WabbajackDialog->showNormal();
      m_WabbajackDialog->raise();
      m_WabbajackDialog->activateWindow();
      return;
    }
    if (m_WabbajackDialog->isRunning()) {
      QMessageBox::information(this, tr("Wabbajack list"),
                               tr("Another list is downloading or checking its files. Pause "
                                  "it and close its window first."));
      m_WabbajackDialog->showNormal();
      m_WabbajackDialog->raise();
      m_WabbajackDialog->activateWindow();
      return;
    }
    if (m_WabbajackDialog->hasModalOpen() || QApplication::activeModalWidget() != nullptr) {
      // closing it now would delete it under its own question or menu: the
      // new list waits, and opens once that is answered
      const bool waiting = !m_WabbajackPending.isEmpty();
      m_WabbajackPending = path;
      m_WabbajackDialog->raise();
      if (!waiting) {
        openPendingWabbajackList();
      }
      return;
    }
    m_WabbajackDialog->close();
  }
  m_WabbajackDialog = new WabbajackDialog(m_OrganizerCore, path, this);
  m_WabbajackDialog->show();
  m_WabbajackDialog->raise();
  m_WabbajackDialog->activateWindow();
}

void MainWindow::openPendingWabbajackList()
{
  QTimer::singleShot(300, this, [this] {
    if (m_WabbajackPending.isEmpty()) {
      return;
    }
    if (m_WabbajackDialog &&
        (m_WabbajackDialog->hasModalOpen() || QApplication::activeModalWidget() != nullptr)) {
      openPendingWabbajackList();
      return;
    }
    // as if asked now: the open window may have started an install meanwhile
    openWabbajackList(std::exchange(m_WabbajackPending, QString()));
  });
}

void MainWindow::askForCollection()
{
  if (auto link = CollectionDialog::askLink(this)) {
    openCollection(link->game.isEmpty()
                       ? link->slug
                       : QStringLiteral("https://www.nexusmods.com/games/%1/collections/%2%3")
                             .arg(link->game)
                             .arg(link->slug)
                             .arg(link->revision > 0
                                      ? QStringLiteral("/revisions/%1").arg(link->revision)
                                      : QString()));
  }
}

void MainWindow::openCollection(const QString& text, bool autoStart, int updateFrom)
{
  const auto link = Collections::parseCollectionLink(text);
  if (!link) {
    QMessageBox::warning(this, tr("Nexus collection"),
                         tr("This isn't the address of a Nexus collection."));
    return;
  }

  if (m_CollectionDialog) {
    const auto& open = m_CollectionDialog->link();
    // A bare slug and the managed game's short name refer to its Nexus domain.
    // Recheck a corrected game even if the collection and revision are unchanged.
    const auto* game = m_OrganizerCore.managedGame();
    const auto domain = [game](const QString& name) {
      if (game && (name.isEmpty() ||
                   name.compare(game->gameShortName(), Qt::CaseInsensitive) == 0)) {
        return game->gameNexusName();
      }
      return name;
    };
    if (open.slug.compare(link->slug, Qt::CaseInsensitive) == 0 &&
        domain(open.game).compare(domain(link->game), Qt::CaseInsensitive) == 0 &&
        open.revision == link->revision) {
      m_CollectionDialog->showNormal();
      m_CollectionDialog->raise();
      m_CollectionDialog->activateWindow();
      return;
    }
    if (m_CollectionDialog->isRunning()) {
      QMessageBox::information(this, tr("Nexus collection"),
                               tr("Another collection is being installed. Pause it and "
                                  "close its window first."));
      m_CollectionDialog->raise();
      m_CollectionDialog->activateWindow();
      return;
    }
    // a question, menu or file dialog of the window (or of its session) is up:
    // closing it now would delete it under that question. The link waits
    // until no modal loop runs, as a Wabbajack list does
    if (QApplication::activeModalWidget() != nullptr || QThread::currentThread()->loopLevel() > 1) {
      m_CollectionDialog->raise();
      QTimer::singleShot(300, this, [this, text, autoStart, updateFrom] {
        openCollection(text, autoStart, updateFrom);
      });
      return;
    }
    m_CollectionDialog->close();
  }

  auto* dlg = new CollectionDialog(m_OrganizerCore, *link, this);
  dlg->setAutoStart(autoStart);
  if (updateFrom > 0) {
    dlg->setUpdateFrom(updateFrom);
  }
  dlg->setOpenUpdate([this](const QString& link, int from) {
    QTimer::singleShot(0, this, [this, link, from] {
      openCollection(link, false, from);
    });
  });
  dlg->setSwitchProfile([this](const QString& name) {
    return selectProfileByName(name);
  });
  dlg->setRunLoot([this] {
    QMetaObject::invokeMethod(ui->espList, "onSortButtonClicked");
  });
  m_CollectionDialog = dlg;
  dlg->show();
  // never over a dialog the user is answering
  if (QApplication::activeModalWidget() == nullptr) {
    dlg->raise();
    dlg->activateWindow();
  }
}

bool MainWindow::selectProfileByName(const QString& name)
{
  const Profile* current = m_OrganizerCore.currentProfile();
  if (current != nullptr && current->name().compare(name, Qt::CaseInsensitive) == 0) {
    return true;
  }

  // the list as the profiles folder has it; a profile's name is its folder's,
  // which Windows matches without case. Never another profile
  refreshProfiles(false);
  QComboBox* box = ui->profileBox;
  const int index = box->findText(name, Qt::MatchFixedString);
  if (index <= 0) {
    // index 0 is "Manage profiles...": the box goes back to the current one
    QSignalBlocker block(box);
    if (current != nullptr) {
      box->setCurrentIndex(box->findText(current->name(), Qt::MatchFixedString));
    }
    return false;
  }

  box->setCurrentIndex(index);
  current = m_OrganizerCore.currentProfile();
  return current != nullptr &&
         current->name().compare(box->itemText(index), Qt::CaseInsensitive) == 0;
}

void MainWindow::on_actionNexus_triggered()
{
  // Ctrl+N lives on the window, which the lock while a program runs leaves on
  if (UILocker::instance().locked()) {
    return;
  }
  shell::Open(QUrl(NexusInterface::instance().getGameURL(
      nexusPageGame(m_OrganizerCore.managedGame()))));
}

void MainWindow::installTranslator(const QString& name)
{
  InstallLanguageTranslator(name);
}

void MainWindow::languageChange(const QString& newLanguage)
{
  m_ToolMenuDirty = true;

  // MO2 Revamped: not written globally here. This also runs on every start
  // with the instance's language, so the last instance opened set the global
  // language, and instances without their own (a linked Nolvus one) followed
  // it. The Settings dialog stores the user's choice globally instead.
  InstallLanguageTranslators(newLanguage);
  for (const QString& fileName : m_PluginContainer.pluginFileNames()) {
    installTranslator(QFileInfo(fileName).baseName());
  }
  ui->retranslateUi(this);
  // These entries are created after setupUi. Keep the menu, its current action
  // and the toolbar button in place when the user postpones the restart.
  if (auto* pages = ui->actionModPage->menu()) {
    for (auto* action : pages->actions()) {
      const auto game = action->property("nexusPageGame");
      if (game.isValid()) {
        if (auto* plugin = m_OrganizerCore.getGame(game.toString())) {
          action->setText(QObject::tr("Visit %1 on Nexus").arg(plugin->displayGameName()));
        }
      } else if (action->objectName() == QStringLiteral("nexusDownloadCollectionAction")) {
        action->setText(tr("Download a Nexus collection…"));
      } else if (action->objectName() == QStringLiteral("nexusBrowseCollectionsAction")) {
        action->setText(tr("Browse collections…"));
      }
    }
  }
  // the Data tree's column titles come from its model
  ui->dataTree->header()->viewport()->update();
  // that also put back the original help on the interface
  configureEldenRingHelp();
  // not in the .ui, so retranslateUi() left it; its short label is rebuilt below
  if (m_fluentOverflowAction != nullptr) {
    m_fluentOverflowAction->setText(tr("More"));
    m_fluentOverflowAction->setIconText(QString());
    m_fluentOverflowAction->setToolTip(tr("Links, updates and help"));
  }
  // the command bar labels carry a leading gap; rebuild them in the new language
  translateModMenus(ui->toolBar);
  applyFluentActionIcons();
  // a change while the window is up: the buttons were sized for the old
  // labels, and retranslateUi() put back the texts the dashboard replaces
  if (m_toolbarButtonGeometryInitialized) {
    // the texts retranslateUi() knows nothing about or put back: Run, the
    // "more" button and a waiting update's command
    setRunState(m_runState);
    if (m_moreActionsButton != nullptr) {
      m_moreActionsButton->setToolTip(tr("Mod list actions, backups, and folders"));
      m_moreActionsButton->setAccessibleName(tr("More actions"));
    }
    m_UpdateActionText.clear();
    m_UpdateActionTip.clear();
    if (m_UpdateShown) {
      applyUpdateActionTexts();
    }
    createEndorseMenu();
    toggleRevampedEndorseState();

    setToolbarButtonStyle(ui->toolBar->toolButtonStyle());
    if (m_fluentDashboard != nullptr) {
      m_fluentDashboard->retranslate();
    }
  }
  if (m_FilterOptionsDialog) {
    m_FilterOptionsDialog->setWindowTitle(tr("Filter options"));
    m_FilterDialogTitle->setText(tr("Filter options"));
    m_FilterDialogDescription->setText(
        ui->filters->headerItem()->toolTip(1));
    if (auto* label =
            m_FilterOptionsDialog->findChild<QLabel*>("filterCriteriaHeading")) {
      label->setText(tr("Available criteria"));
    }
    if (auto* label =
            m_FilterOptionsDialog->findChild<QLabel*>("filterActionsHeading")) {
      label->setText(tr("Filter actions"));
    }
    if (auto* label = m_FilterOptionsDialog->findChild<QLabel*>(
            "filterBehaviorHeading")) {
      label->setText(tr("Filter behavior"));
    }
    if (auto* label =
            m_FilterOptionsDialog->findChild<QLabel*>("filterMatchLabel")) {
      label->setText(tr("Match"));
    }
    if (auto* label = m_FilterOptionsDialog->findChild<QLabel*>(
            "filterSeparatorsLabel")) {
      label->setText(tr("Separators"));
    }
    ui->categoriesGroup->setTitle(QString());
    ui->displayCategoriesBtn->setText(QString());
    ui->displayCategoriesBtn->setIcon(
        FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/filter.svg")));
    ui->displayCategoriesBtn->setIconSize(QSize(16, 16));
    ui->displayCategoriesBtn->setToolTip(tr("Filter options"));

    if (auto* buttons = m_FilterOptionsDialog->findChild<QDialogButtonBox*>()) {
      if (auto* closeButton = buttons->button(QDialogButtonBox::Close)) {
        closeButton->setText(tr("Close"));
      }
    }
  }
  log::debug("loaded language {}", newLanguage);

  ui->profileBox->setItemText(0, QObject::tr("Manage profiles…"));

  createHelpMenu();

  if (m_DownloadsTab) {
    m_DownloadsTab->update();
  }

  // the buttons don't own their menus, the previous ones go with the language
  for (QPushButton* button : {ui->listOptionsBtn, ui->openFolderMenu}) {
    if (QMenu* old = button->menu()) {
      old->deleteLater();
    }
  }
  ui->listOptionsBtn->setMenu(createModListOptionsMenu());
  ui->openFolderMenu->setMenu(openFolderMenu());
  updateMoreActionsMenu();
}

void MainWindow::originModified(int originID)
{
  DirectoryRefresher::reloadOrigin(m_OrganizerCore.directoryStructure(), originID);
}

void MainWindow::updateAvailable()
{
  const auto& releases = m_OrganizerCore.updater()->newerReleases();
  if (releases.empty()) {
    clearUpdateAvailable();
    return;
  }

  ui->actionUpdate->setEnabled(true);
  m_UpdateShown = true;
  applyUpdateActionTexts();
  ui->statusBar->setUpdateAvailable(true);

  // a new answer (another channel) replaces a notice that is open
  if (!m_UpdateNotice.isNull()) {
    m_UpdateNotice->close();
    m_UpdateNotice = nullptr;
  }
  showUpdateNotice(true);
}

void MainWindow::applyUpdateActionTexts()
{
  const auto& releases = m_OrganizerCore.updater()->newerReleases();
  if (releases.empty()) {
    return;
  }

  if (m_UpdateActionText.isEmpty()) {
    m_UpdateActionText = ui->actionUpdate->text();
    m_UpdateActionTip  = ui->actionUpdate->toolTip();
  }

  QString version = releases.front().tag;
  if (version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
    version.remove(0, 1);
  }

  // the command opens the notice from now on, in the menu and the status bar
  ui->actionUpdate->setText(tr("MO2 Revamped %1 is out").arg(version));
  const QString updateHint =
      tr("MO2 Revamped %1 is out. Click to see what it changes.").arg(version);
  ui->actionUpdate->setToolTip(updateHint);
  ui->actionUpdate->setStatusTip(updateHint);
}

void MainWindow::clearUpdateAvailable()
{
  m_UpdateShown = false;
  if (!m_UpdateNotice.isNull()) {
    m_UpdateNotice->close();
    m_UpdateNotice = nullptr;
  }
  if (m_UpdateActionText.isEmpty()) {
    return;
  }
  ui->actionUpdate->setText(m_UpdateActionText);
  ui->actionUpdate->setToolTip(m_UpdateActionTip);
  ui->actionUpdate->setStatusTip(m_UpdateActionTip);
  ui->statusBar->setUpdateAvailable(false);
}

void MainWindow::showUpdateNotice(bool onlyIfNotSkipped)
{
  // Opening manually or replacing a notice supersedes its pending timer.
  const auto request = ++m_UpdateNoticeRequest;
  const auto& releases = m_OrganizerCore.updater()->newerReleases();
  // Turning checks off restores the GitHub action, even when the updater
  // still remembers releases from the last successful check.
  if (!m_UpdateShown || releases.empty()) {
    revampedRepositoryTriggered();
    return;
  }

  if (onlyIfNotSkipped &&
      m_OrganizerCore.settings().skippedUpdate() == releases.front().tag) {
    log::debug("update notice: {} was skipped, only the status bar shows it",
               releases.front().tag);
    return;
  }

  if (!m_UpdateNotice.isNull()) {
    m_UpdateNotice->raise();
    m_UpdateNotice->activateWindow();
    return;
  }

  // the check answers while the window is still starting, or while a question
  // or the instance setup is open: the notice waits its turn
  if (!isVisible() || QApplication::activeModalWidget() != nullptr ||
      UILocker::instance().locked()) {
    QTimer::singleShot(1000, this, [this, onlyIfNotSkipped, request] {
      if (m_UpdateShown && request == m_UpdateNoticeRequest) {
        showUpdateNotice(onlyIfNotSkipped);
      }
    });
    return;
  }

  auto* notice = new UpdateNoticeDialog(
      this, m_OrganizerCore.settings(), SelfUpdater::revampedVersionString(), releases);
  notice->setAttribute(Qt::WA_DeleteOnClose);
  m_UpdateNotice = notice;
  notice->show();
}

void MainWindow::on_actionUpdate_triggered()
{
  showUpdateNotice(false);
}

// MO2 Revamped: one endorsement request at a time, and none that Nexus would
// refuse or that changes nothing
bool MainWindow::revampedEndorsementBlocked(bool endorse)
{
  if (s_endorseRequest >= 0) {
    return true;  // the answer to the last press is on its way
  }
  if (s_lastEndorsePress.isValid() && s_lastEndorsePress.elapsed() < 1500) {
    return true;  // a double click
  }
  s_lastEndorsePress.start();

  if (ownsRevampedListing()) {
    MessageDialog::showMessage(NexusInterface::knownProblem(QStringLiteral("IS_OWN_MOD")),
                               this);
    return true;
  }
  if (!NexusInterface::instance().getAccessManager()->validated()) {
    MessageDialog::showMessage(NexusInterface::knownProblem(QStringLiteral("UNAUTHORIZED")),
                               this);
    return true;
  }
  if (endorse &&
      m_OrganizerCore.settings().nexus().endorsementState() == EndorsementState::Accepted) {
    MessageDialog::showMessage(tr("You've already endorsed MO2 Revamped. Thank you!"), this);
    return true;
  }
  return false;
}

void MainWindow::sendRevampedEndorsement(bool endorse)
{
  // the Modding Tools page has no game plugin
  s_endorseRequest = NexusInterface::instance().requestToggleEndorsement(
      QStringLiteral(MO2R_NEXUS_DOMAIN), kRevampedNexusModId,
      SelfUpdater::revampedVersionString(), endorse, this, QVariant(), QString(), nullptr);
  toggleRevampedEndorseState();
}

void MainWindow::actionEndorseMO()
{
  if (revampedEndorsementBlocked(true)) {
    return;
  }
  if (askNexusEndorsement(
          this, tr("Endorse MO2 Revamped"), tr("Support MO2 Revamped"),
          tr("This will submit your endorsement to the MO2 Revamped listing on Nexus Mods."),
          tr("Endorse"), tr("Cancel"))) {
    sendRevampedEndorsement(true);
  }
}

void MainWindow::actionWontEndorseMO()
{
  if (revampedEndorsementBlocked(false)) {
    return;
  }
  const auto state = m_OrganizerCore.settings().nexus().endorsementState();
  if (state == EndorsementState::Refused) {
    MessageDialog::showMessage(
        tr("You already chose not to endorse MO2 Revamped. You can still endorse it "
           "from this menu."),
        this);
    return;
  }
  // after an endorsement this entry withdraws it (Nexus' "abstain")
  const bool withdraw = state == EndorsementState::Accepted;
  const bool confirmed =
      withdraw ? askNexusEndorsement(
                     this, tr("Withdraw endorsement"), tr("Withdraw your endorsement"),
                     tr("This will take back your endorsement of MO2 Revamped on Nexus "
                        "Mods."),
                     tr("Withdraw"), tr("Cancel"))
               : askNexusEndorsement(
                     this, tr("Endorsement preference"), tr("Don't endorse MO2 Revamped"),
                     tr("This will record your choice not to endorse the listing on "
                        "Nexus Mods."),
                     tr("Won't Endorse"), tr("Cancel"));
  if (confirmed) {
    sendRevampedEndorsement(false);
  }
}

void MainWindow::toggleRevampedEndorseState()
{
  const auto& s = m_OrganizerCore.settings();

  // the command bar's button: only while there is a decision to make
  // (never for the page's own author: Nexus refuses it)
  const bool own = ownsRevampedListing();
  if (m_endorseBarAction != nullptr) {
    m_endorseBarAction->setVisible(s.nexus().endorsementIntegration() && !own &&
                                   s.nexus().endorsementState() ==
                                       EndorsementState::NoDecision);
  }

  if (!s.nexus().endorsementIntegration() || own) {
    ui->actionEndorseMO->setVisible(false);
    return;
  }

  ui->actionEndorseMO->setVisible(true);

  QString text;
  const auto state = s.nexus().endorsementState();
  switch (state) {
  case EndorsementState::Accepted: {
    text = tr("Thank you for endorsing MO2 Revamped! :)");
    break;
  }

  case EndorsementState::Refused: {
    text = tr("You chose not to endorse MO2 Revamped on Nexus Mods.");
    break;
  }

  case EndorsementState::NoDecision: {
    break;
  }
  }

  // MO2 Revamped: the menu stays usable after a decision. Endorse says when it
  // is done already, and after an endorsement the second entry withdraws it;
  // both wait while a request is on its way
  const bool waiting = s_endorseRequest >= 0;
  if (m_endorseBarAction != nullptr) {
    m_endorseBarAction->setEnabled(!waiting);
  }
  if (auto* menu = ui->actionEndorseMO->menu()) {
    menu->setEnabled(!waiting);
    if (auto* second =
            menu->findChild<QAction*>(QStringLiteral("revampedWontEndorseAction"))) {
      const bool withdraw = state == EndorsementState::Accepted;
      second->setText(withdraw ? tr("Withdraw endorsement") : tr("Won't Endorse"));
      second->setToolTip(withdraw ? tr("Take back your endorsement of MO2 Revamped.")
                                  : tr("Record that you do not endorse this listing."));
    }
  }
  ui->actionEndorseMO->setToolTip(text);
  ui->actionEndorseMO->setStatusTip(text);
}

void MainWindow::updateSortButton()
{
  if (m_OrganizerCore.managedGame()->sortMechanism() !=
      IPluginGame::SortMechanism::NONE) {
    ui->sortButton->setEnabled(true);
    ui->sortButton->setToolTip(tr("Sort the plugins using LOOT."));
  } else {
    ui->sortButton->setDisabled(true);
    ui->sortButton->setToolTip(tr("There is no supported sort mechanism for this game. "
                                  "You will probably have to use a third-party tool."));
  }
}

void MainWindow::nxmEndorsementsAvailable(QVariant userData, QVariant resultData, int)
{
  QVariantList data = resultData.toList();
  std::multimap<QString, std::pair<int, QString>> sorted;
  QStringList games = m_OrganizerCore.managedGame()->validShortNames();
  games += m_OrganizerCore.managedGame()->gameShortName();
  const bool endorsementIntegration =
      m_OrganizerCore.settings().nexus().endorsementIntegration();
  if (endorsementIntegration) {
    m_OrganizerCore.settings().nexus().setEndorsementState(
        EndorsementState::NoDecision);
  }
  QString revampedStatus, oldPageStatus;

  for (auto endorsementData : data) {
    QVariantMap endorsement      = endorsementData.toMap();
    const QString domainName     = endorsement["domain_name"].toString();
    const int modId              = endorsement["mod_id"].toInt();
    const QString status         = endorsement["status"].toString();
    sorted.emplace(domainName.toLower(), std::make_pair(modId, status));

    if (domainName.compare(QStringLiteral(MO2R_NEXUS_DOMAIN), Qt::CaseInsensitive) == 0 &&
        modId == kRevampedNexusModId) {
      revampedStatus = status;
    } else if (domainName.compare(QStringLiteral(MO2R_NEXUS_OLD_DOMAIN),
                                  Qt::CaseInsensitive) == 0 &&
               modId == MO2R_NEXUS_OLD_MOD_ID) {
      oldPageStatus = status;
    }
  }

  // the Modding Tools page decides; a decision made on the old Elden Ring page
  // still counts, so the button doesn't ask again
  if (endorsementIntegration && (!revampedStatus.isEmpty() || !oldPageStatus.isEmpty())) {
    m_OrganizerCore.settings().nexus().setEndorsementState(endorsementStateFromString(
        !revampedStatus.isEmpty() ? revampedStatus : oldPageStatus));
  }

  for (auto game : games) {
    IPluginGame* gamePlugin = m_OrganizerCore.getGame(game);
    if (gamePlugin == nullptr) {
      continue;
    }
    // MO2 Revamped: Nexus writes domains in lower case, some plugins don't
    // (Oblivion, Morrowind); the mods name their game by its short name, not by
    // its domain (Skyrim Special Edition's mods got no endorsement state)
    auto iter = sorted.equal_range(gamePlugin->gameNexusName().toLower());
    for (auto result = iter.first; result != iter.second; ++result) {
      std::vector<ModInfo::Ptr> modsList =
          ModInfo::getByModID(gamePlugin->gameShortName(), result->second.first);

      for (auto mod : modsList) {
        if (result->second.second == "Endorsed")
          mod->setIsEndorsed(true);
        else if (result->second.second == "Abstained")
          mod->setNeverEndorse();
        else
          mod->setIsEndorsed(false);
      }

    }
  }

  toggleRevampedEndorseState();
}

void MainWindow::nxmUpdateInfoAvailable(QString gameName, QVariant userData,
                                        QVariant resultData, int)
{
  const QString gameNameReal = gameOfNexusDomain(
      m_PluginContainer, m_OrganizerCore.managedGame(), gameName);
  QVariantList resultList = resultData.toList();

  // MO2 Revamped: owned by the window, so a close before the worker ends
  // doesn't call into a deleted one
  auto* watcher = new QFutureWatcher<NxmUpdateInfoData>(this);
  QObject::connect(watcher, &QFutureWatcher<NxmUpdateInfoData>::finished, this,
                   [this, watcher]() {
                     finishUpdateInfo(watcher->result());
                     watcher->deleteLater();
                   });
  auto future = QtConcurrent::run([=]() {
    return NxmUpdateInfoData{
        gameNameReal,
        ModInfo::filteredMods(gameNameReal, resultList, userData.toBool(), true)};
  });
  watcher->setFuture(future);
  ui->modList->invalidateFilter();
}

void MainWindow::finishUpdateInfo(const NxmUpdateInfoData& data)
{
  if (data.finalMods.empty()) {
    log::info("{}", tr("None of your %1 mods appear to have had recent file updates.")
                        .arg(data.game));
  }

  std::set<std::pair<QString, int>> organizedGames;
  for (auto& mod : data.finalMods) {
    if (mod->canBeUpdated()) {
      organizedGames.insert(
          std::make_pair<QString, int>(mod->gameName().toLower(), mod->nexusId()));
    }
  }

  if (!data.finalMods.empty() && organizedGames.empty())
    log::info("{}", tr("All of your mods have been checked recently. We restrict "
                       "update checks to help preserve your available API requests."));

  for (const auto& game : organizedGames) {
    NexusInterface::instance().requestUpdates(game.second, this, QVariant(), game.first,
                                              QString());
  }
}

// The mod index uses game and ID only. A different repository can use the
// very same number, and the mod's source can change while Nexus is replying.
static bool matchesNexusReply(const ModInfo::Ptr& mod, const QString& game, int id)
{
  if (!mod || id <= 0 || game.isEmpty() || mod->nexusId() != id ||
      mod->gameName().compare(game, Qt::CaseInsensitive) != 0) {
    return false;
  }
  const auto repository = mod->repository().trimmed();
  return repository.isEmpty() || repository.compare("Nexus", Qt::CaseInsensitive) == 0;
}

void MainWindow::nxmUpdatesAvailable(QString gameName, int modID, QVariant userData,
                                     QVariant resultData, int requestID)
{
  QVariantMap resultInfo = resultData.toMap();
  QList files            = resultInfo["files"].toList();
  QList fileUpdates      = resultInfo["file_updates"].toList();
  const QString gameNameReal = gameOfNexusDomain(
      m_PluginContainer, m_OrganizerCore.managedGame(), gameName);

  std::vector<ModInfo::Ptr> modsList = ModInfo::getByModID(gameNameReal, modID);

  bool requiresInfo          = false;
  bool missingCategory       = false;
  const bool manualCheck     = userData.toString() == QStringLiteral("manualUpdateCheck");

  for (auto mod : modsList) {
    if (!matchesNexusReply(mod, gameNameReal, modID)) {
      continue;
    }
    missingCategory |= manualCheck && mod->getNexusCategory() <= 0;
    QString validNewVersion;
    int newModStatus      = -1;
    QString installedFile = QFileInfo(mod->installationFile()).fileName();

    if (!installedFile.isEmpty()) {
      QVariantMap foundFileData;

      // update the file status
      for (auto& file : files) {
        QVariantMap fileData = file.toMap();

        if (fileData["file_name"].toString().compare(installedFile,
                                                     Qt::CaseInsensitive) == 0) {
          foundFileData = fileData;
          newModStatus  = foundFileData["category_id"].toInt();

          if (newModStatus != NexusInterface::FileStatus::OLD_VERSION &&
              newModStatus != NexusInterface::FileStatus::REMOVED &&
              newModStatus != NexusInterface::FileStatus::ARCHIVED) {

            // since the file is still active if there are no updates for it, use this
            // as current version
            validNewVersion = foundFileData["version"].toString();
          }
          break;
        }
      }

      if (foundFileData.isEmpty()) {
        // The file was not listed, the file is likely archived and archived files are
        // being hidden on the mod
        newModStatus = NexusInterface::FileStatus::ARCHIVED_HIDDEN;
      }

      // look for updates of the file
      int currentUpdateId = -1;

      // find installed file ID from the updates list since old filenames are not
      // guaranteed to be unique
      for (auto& updateEntry : fileUpdates) {
        const QVariantMap& updateData = updateEntry.toMap();

        if (installedFile.compare(updateData["old_file_name"].toString(),
                                  Qt::CaseInsensitive) == 0) {
          currentUpdateId = updateData["old_file_id"].toInt();
          break;
        }
      }

      bool foundActiveUpdate = false;

      // there is at least one update
      if (currentUpdateId > 0) {
        bool lookForMoreUpdates = true;
        std::set<int> followed;

        // follow the update chain until there are no more updates
        // MO2 Revamped: or it comes back to a file already followed, which hung
        // MO2 for good
        while (lookForMoreUpdates && followed.insert(currentUpdateId).second) {
          lookForMoreUpdates = false;

          for (auto& updateEntry : fileUpdates) {
            const QVariantMap& updateData = updateEntry.toMap();

            if (currentUpdateId == updateData["old_file_id"].toInt()) {
              currentUpdateId = updateData["new_file_id"].toInt();

              // check if the new file is still active
              for (auto& file : files) {
                const QVariantMap& fileData = file.toMap();

                if (currentUpdateId == fileData["file_id"].toInt()) {
                  int updateStatus = fileData["category_id"].toInt();

                  if (updateStatus != NexusInterface::FileStatus::OLD_VERSION &&
                      updateStatus != NexusInterface::FileStatus::REMOVED &&
                      updateStatus != NexusInterface::FileStatus::ARCHIVED) {

                    // new version is active, so record it
                    validNewVersion   = fileData["version"].toString();
                    foundActiveUpdate = true;
                  }
                  break;
                }
              }

              lookForMoreUpdates = true;
              break;
            }
          }
        }
      }

      // if there were no active direct file updates for the installedFile
      if (!foundActiveUpdate) {
        // get the global mod version in case the file isn't an optional
        if (newModStatus != NexusInterface::FileStatus::OPTIONAL_FILE &&
            newModStatus != NexusInterface::FileStatus::MISCELLANEOUS) {
          requiresInfo = true;
        }
      }
    } else {
      // No installedFile means we don't know what to look at for a version so
      // just get the global mod version
      requiresInfo = true;
    }

    if (newModStatus > 0) {
      mod->setNexusFileStatus(newModStatus);
    }

    if (!validNewVersion.isEmpty()) {
      mod->setNewestVersion(validNewVersion);
      mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
    }
  }

  // invalidate the filter to display mods with an update
  ui->modList->invalidateFilter();

  if (requiresInfo) {
    NexusInterface::instance().requestModInfo(gameNameReal, modID, this, QVariant(),
                                              QString());
  } else if (missingCategory) {
    // All versions are already known from the files. A separate request
    // for the mod's category must not overwrite those versions.
    NexusInterface::instance().requestModInfo(
        gameNameReal, modID, this, QStringLiteral("missingModCategory"), QString());
  }
}

void MainWindow::nxmModInfoAvailable(QString gameName, int modID, QVariant userData,
                                     QVariant resultData, int requestID)
{
  QVariantMap result = resultData.toMap();
  const QString gameNameReal = gameOfNexusDomain(
      m_PluginContainer, m_OrganizerCore.managedGame(), gameName);
  bool foundUpdate = false;

  std::vector<ModInfo::Ptr> modsList = ModInfo::getByModID(gameNameReal, modID);

  if (result.contains("mod_id") && result.value("mod_id").toString().toInt() != modID) {
    return;
  }
  const int category = result.value("category_id").toString().toInt();
  const bool categoryOnly = userData.toString() == QStringLiteral("missingModCategory");
  const auto* activeGame = m_OrganizerCore.managedGame();
  const bool applyCategory = category > 0 && activeGame &&
                             m_OrganizerCore.settings().nexus().categoryMappings() &&
                             gameNameReal.compare(nexusPageGame(activeGame),
                                                  Qt::CaseInsensitive) == 0 &&
                             !categoryEditorOpen();
  if (applyCategory && m_MetaSave.isRunning()) {
    m_MetaSave.waitForFinished();
  }
  for (auto mod : modsList) {
    if (!matchesNexusReply(mod, gameNameReal, modID)) {
      continue;
    }
    if (category > 0 && category != mod->getNexusCategory() &&
        (!categoryOnly || mod->getNexusCategory() <= 0)) {
      mod->setNexusCategory(category);
    }
    const bool assigned = applyCategory && applyNexusCategory(mod, activeGame);
    if (categoryOnly) {
      if (assigned) {
        m_OrganizerCore.modList()->notifyChange(ModInfo::getIndex(mod->name()));
      }
      continue;
    }

    // if file is still listed as optional or miscellaneous don't update the version as
    // often optional files are left with an older version than the main mod version.
    if (!result["version"].toString().isEmpty() &&
        mod->getNexusFileStatus() != NexusInterface::FileStatus::OPTIONAL_FILE &&
        mod->getNexusFileStatus() != NexusInterface::FileStatus::MISCELLANEOUS) {

      // MO2 Revamped: authors often leave the page's version behind their files
      // (a page at 5.0.0 with its main file at 5.0.1). The installed file's own
      // version came from Nexus too, so a page below it is not a newer version:
      // the mod no longer shows as newer than Nexus, nor asks to change its
      // version scheme
      const VersionInfo pageVersion(result["version"].toString());
      if (pageVersion.isValid() && mod->version().isValid() &&
          pageVersion < mod->version()) {
        mod->setNewestVersion(mod->version());
      } else {
        mod->setNewestVersion(result["version"].toString());
      }
      foundUpdate = true;
    }

    // update the LastNexusUpdate time in any case since we did perform the check.
    mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());

    mod->setNexusDescription(result["description"].toString());

    if ((mod->endorsedState() != EndorsedState::ENDORSED_NEVER) &&
        (result.contains("endorsement"))) {
      QVariantMap endorsement   = result["endorsement"].toMap();
      QString endorsementStatus = endorsement["endorse_status"].toString();

      if (endorsementStatus.compare("Endorsed") == 00)
        mod->setIsEndorsed(true);
      else if (endorsementStatus.compare("Abstained") == 00)
        mod->setNeverEndorse();
      else
        mod->setIsEndorsed(false);
    }

    mod->setLastNexusQuery(QDateTime::currentDateTimeUtc());
    mod->setNexusLastModified(
        QDateTime::fromSecsSinceEpoch(result["updated_timestamp"].toInt(), Qt::UTC));

    m_OrganizerCore.modList()->notifyChange(ModInfo::getIndex(mod->name()));
  }

  if (foundUpdate) {
    // invalidate the filter to display mods with an update
    ui->modList->invalidateFilter();
  }
}

void MainWindow::nxmEndorsementToggled(QString gameName, int modID, QVariant,
                                       QVariant resultData, int)
{
  // the signal is shared by every endorsement: after a failed one for MO2
  // Revamped this slot stays connected, and endorsing any other mod must not
  // count as endorsing MO2 Revamped
  if (gameName.compare(QStringLiteral(MO2R_NEXUS_DOMAIN), Qt::CaseInsensitive) != 0 ||
      modID != kRevampedNexusModId) {
    return;
  }

  const bool ours    = s_endorseRequest >= 0;
  s_endorseRequest   = -1;
  const auto before  = m_OrganizerCore.settings().nexus().endorsementState();
  const QMap results = resultData.toMap();

  auto itor = results.find("status");
  if (itor == results.end()) {
    log::error("endorsement response has no status");
    toggleRevampedEndorseState();
    return;
  }

  const auto s = endorsementStateFromString(itor->toString());
  // an answer that changes nothing ("already endorsed") isn't thanked twice
  const bool already = results.value(QStringLiteral("message"))
                           .toString()
                           .startsWith(QLatin1String("ALREADY"), Qt::CaseInsensitive);

  switch (s) {
  case EndorsementState::Accepted: {
    if (already || before == EndorsementState::Accepted) {
      MessageDialog::showMessage(tr("You've already endorsed MO2 Revamped. Thank you!"),
                                 this);
    } else {
      QMessageBox::information(this, tr("Thank you!"),
                               tr("Thank you for your endorsement!"));
    }
    break;
  }

  case EndorsementState::Refused: {
    if (ours && before == EndorsementState::Accepted) {
      MessageDialog::showMessage(tr("Your endorsement of MO2 Revamped was withdrawn."),
                                 this);
    }
    // don't spam message boxes if the user doesn't want to endorse
    log::info(
        "MO2 Revamped will not be endorsed and will no longer ask you to endorse.");
    break;
  }

  case EndorsementState::NoDecision: {
    log::error("bad status '{}' in endorsement response", itor->toString());
    toggleRevampedEndorseState();
    return;
  }
  }

  m_OrganizerCore.settings().nexus().setEndorsementState(s);
  toggleRevampedEndorseState();

  if (!disconnect(sender(),
                  SIGNAL(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)),
                  this,
                  SLOT(nxmEndorsementToggled(QString, int, QVariant, QVariant, int)))) {
    log::error("failed to disconnect endorsement slot");
  }
}

void MainWindow::nxmTrackedModsAvailable(QVariant userData, QVariant resultData, int)
{
  // MO2 Revamped: Nexus writes domains in lower case, some plugins don't
  // (Oblivion, Morrowind), and several games may share one (the GTA trilogy)
  QMultiHash<QString, QString> gameNames;
  for (auto game : m_PluginContainer.plugins<IPluginGame>()) {
    gameNames.insert(game->gameNexusName().toLower(), game->gameShortName().toLower());
  }

  // MO2 Revamped: the tracked mods in a set, read once, not the whole reply
  // converted again for each mod
  std::set<std::pair<QString, int>> tracked;
  for (const auto& item : resultData.toList()) {
    const auto results = item.toMap();
    for (const QString& game :
         gameNames.values(results["domain_name"].toString().toLower())) {
      tracked.emplace(game, results["mod_id"].toInt());
    }
  }

  for (unsigned int i = 0; i < ModInfo::getNumMods(); i++) {
    auto modInfo = ModInfo::getByIndex(i);
    if (modInfo->nexusId() <= 0)
      continue;

    const bool found =
        tracked.count({modInfo->gameName().toLower(), modInfo->nexusId()}) > 0;

    modInfo->setIsTracked(found);
    modInfo->saveMeta();
  }
}

void MainWindow::nxmDownloadURLs(QString, int, int, QVariant, QVariant resultData, int)
{
  auto servers = m_OrganizerCore.settings().network().servers();

  for (const QVariant& var : resultData.toList()) {
    const QVariantMap map = var.toMap();

    const auto name = map["short_name"].toString();
    const auto isPremium =
        map["name"].toString().contains("Premium", Qt::CaseInsensitive);
    const auto isCDN =
        map["short_name"].toString().contains("CDN", Qt::CaseInsensitive);

    bool found = false;

    for (auto& server : servers) {
      if (server.name() == name) {
        // already exists, update
        server.setPremium(isPremium);
        server.updateLastSeen();
        found = true;
        break;
      }
    }

    if (!found) {
      // new server
      ServerInfo server(name, isPremium, QDate::currentDate(), isCDN ? 1 : 0, {});
      servers.add(std::move(server));
    }
  }

  m_OrganizerCore.settings().network().updateServers(servers);
}

void MainWindow::nxmGameInfoAvailable(QString gameName, QVariant, QVariant resultData,
                                      int requestID)
{
  // MO2 Revamped: only the import's own reply; the connection also brings the
  // categories dialog's "Load from Nexus", which must not reset the categories
  // behind the dialog's Cancel
  if (requestID != m_categoryImportRequest || m_categoryImportRequest < 0) {
    return;
  }
  m_categoryImportRequest = -1;
  const bool automatic = m_categoryImportAutomatic;
  auto& settings       = m_OrganizerCore.settings();
  const auto* game     = settings.game().plugin();
  if (!game || !settings.nexus().categoryMappings() ||
      settings.network().offlineMode() || categoryEditorOpen() ||
      (automatic && !categorySessionReady()) ||
      gameName.isEmpty() ||
      m_categoryImportDomain.compare(gameName, Qt::CaseInsensitive) != 0) {
    return;
  }
  const auto* source = game->gameNexusName().isEmpty()
                           ? m_OrganizerCore.getGame(nexusPageGame(game))
                           : game;
  if (!source || source->gameNexusName().compare(gameName, Qt::CaseInsensitive) != 0) {
    return;
  }
  QStringList gameNames{gameName, game->gameName(), game->gameShortName(),
                        source->gameName(), source->gameShortName()};
  const auto rows = resultData.toMap().value("categories").toList();
  std::vector<CategoryFactory::NexusCategory> categories;
  categories.reserve(rows.size());
  for (const auto& row : rows) {
    const auto fields = row.toMap();
    const auto name   = fields.value("name");
    const int id      = fields.value("category_id").toString().toInt();
    if (name.typeId() == QMetaType::QString &&
        !CategoryFactory::isNexusGameRootCategory(name.toString(), id, gameNames)) {
      categories.emplace_back(name.toString().trimmed(), id);
    }
  }
  // An answer consisting solely of conflicting or empty rows must leave the
  // saved list and unmapped entries intact, just like an empty reply.
  categories = CategoryFactory::uniqueNexusCategories(categories);
  if (categories.empty()) {
    log::warn("Nexus returned no categories to import for {}", gameName);
    if (!automatic) {
      MessageDialog::showMessage(
          tr("Nexus returned no valid categories. The current list and mappings were "
             "kept."),
          this);
    }
    return;
  }

  // Capture assignments at commit time, including those of backups and
  // other repositories. They may have changed since we asked for the list.
  if (m_MetaSave.isRunning()) {
    m_MetaSave.waitForFinished();
  }
  if (!m_CategoryFactory.syncNexusCategories(categories, usedCategoryIDs(), automatic)) {
    return;
  }
  applyCachedNexusCategories();
  ui->modList->refreshFilters();
}

void MainWindow::nxmRequestFailed(QString gameName, int modID, int fileID, QVariant data,
                                  int requestID, int errorCode,
                                  const QString& errorString)
{
  if (requestID >= 0 && requestID == m_categoryImportRequest) {
    m_categoryImportRequest = -1;
    if (m_categoryImportAutomatic) {
      log::warn("Nexus category refresh failed for {} ({})", gameName, errorCode);
      return;
    }
  }
  // The editor may have superseded the refresh before this failure arrived.
  if (data.toString() == QStringLiteral("automaticCategories")) {
    return;
  }
  // MO2 Revamped: the check of who uploaded the MO2 Revamped page fails quietly
  if (requestID >= 0 && requestID == s_ownerCheckRequest) {
    endListingOwnerCheck();
    log::debug("couldn't ask Nexus who uploaded the MO2 Revamped page: {}", errorString);
    return;
  }
  // MO2 Revamped's own endorsement: one sentence for each refusal Nexus
  // explains, its answer for anything else, never the bare error code
  if (requestID >= 0 && requestID == s_endorseRequest) {
    s_endorseRequest   = -1;
    const QString code = errorCode == 401 ? QStringLiteral("UNAUTHORIZED")
                                          : NexusInterface::problemCode(errorString);
    QString text;
    if (code == QLatin1String("IS_OWN_MOD")) {
      rememberListingOwner(NexusInterface::instance().getAPIUserAccount().id(), true);
      text = NexusInterface::knownProblem(code);
    } else if (code == QLatin1String("ALREADY_ENDORSED")) {
      m_OrganizerCore.settings().nexus().setEndorsementState(EndorsementState::Accepted);
      text = tr("You've already endorsed MO2 Revamped. Thank you!");
    } else if (code == QLatin1String("ALREADY_ABSTAINED")) {
      m_OrganizerCore.settings().nexus().setEndorsementState(EndorsementState::Refused);
      text = tr("You already chose not to endorse MO2 Revamped. You can still endorse it "
                "from this menu.");
    } else if (!code.isEmpty()) {
      text = NexusInterface::knownProblem(code);
    } else {
      // what the server said, not Qt's "Error transferring <address> - server
      // replied: ..." around it
      static const QRegularExpression replied(QStringLiteral("server replied: (.+)$"));
      const auto m = replied.match(errorString);
      text = tr("Nexus didn't accept the endorsement: %1")
                 .arg(m.hasMatch() ? m.captured(1).trimmed() : errorString);
    }
    log::warn("MO2 Revamped endorsement: {} ({})", text, errorCode);
    toggleRevampedEndorseState();
    MessageDialog::showMessage(text, this);
    return;
  }
  // a refusal Nexus explains for any other mod: its sentence, without the
  // error code and address
  if (!NexusInterface::problemCode(errorString).isEmpty()) {
    log::info("{}", errorString);
    MessageDialog::showMessage(errorString, this);
    return;
  }
  // MO2 Revamped: the code is Nexus' HTTP status (403 hidden, 404 removed);
  // compared with Qt's error numbers, every removed mod showed an error. Only
  // about a mod itself: a refused download link names a file too
  if (modID > 0 && fileID <= 0 && (errorCode == 403 || errorCode == 404)) {
    log::debug("{}",
               tr("Mod ID %1 no longer seems to be available on Nexus.").arg(modID));

    // update last checked timestamp on orphaned mods as well to avoid repeating
    // requests
    const auto game = gameOfNexusDomain(
        m_PluginContainer, m_OrganizerCore.managedGame(), gameName);
    auto orphanedMods = ModInfo::getByModID(game, modID);
    for (auto mod : orphanedMods) {
      if (!matchesNexusReply(mod, game, modID)) {
        continue;
      }
      mod->setLastNexusUpdate(QDateTime::currentDateTimeUtc());
      mod->setLastNexusQuery(QDateTime::currentDateTimeUtc());
    }
  } else if (errorCode == 429) {
    // MO2 Revamped: the limit was hit again after waiting several times; the
    // pause already had its one notice
    log::warn("{}", tr("Error %1: Request to Nexus failed: %2")
                        .arg(errorCode)
                        .arg(errorString));
  } else {
    MessageDialog::showMessage(
        tr("Error %1: Request to Nexus failed: %2").arg(errorCode).arg(errorString),
        this, true);
  }
}

bool MainWindow::extractProgress(QProgressDialog& progress, int percentage,
                                 std::string fileName)
{
  const QString path = QString::fromStdString(fileName);
  QString display = path;
  if (auto* label = progress.findChild<QLabel*>(Qt::FindDirectChildrenOnly)) {
    if (label->toolTip() != path) {
      label->setToolTip(path);
      label->setAccessibleName(path);
    }
    const int room = label->contentsRect().width() - 2 * label->margin() - 2;
    if (room > 0) {
      display = label->fontMetrics().elidedText(path, Qt::ElideLeft, room);
    }
  }
  if (display != progress.labelText()) {
    progress.setLabelText(display);
  }
  progress.setValue(percentage);
  QCoreApplication::processEvents();
  return !progress.wasCanceled();
}

QStringList MainWindow::archivePaths(const QTreeWidgetItem* item) const
{
  // each archive row keeps its origin's ID; a group's title is a display name
  // ("Base game"), not an origin
  QStringList paths;
  const auto addArchive = [&](const QTreeWidgetItem* archiveItem) {
    const QVariant originID = archiveItem->data(1, Qt::UserRole);
    if (!originID.isValid()) {
      return;
    }
    const FilesOrigin& origin =
        m_OrganizerCore.directoryStructure()->getOriginByID(originID.toInt());
    paths.append(QDir::fromNativeSeparators(ToQString(origin.getPath())) + "/" +
                 archiveItem->text(0));
  };
  if (!item->parent()) {
    for (int i = 0; i < item->childCount(); ++i) {
      addArchive(item->child(i));
    }
  } else {
    addArchive(item);
  }
  return paths;
}

void MainWindow::extractBSATriggered(const QStringList& archivePaths)
{
  using namespace boost::placeholders;

  if (archivePaths.isEmpty()) {
    return;
  }

  QString targetFolder =
      FileDialogMemory::getExistingDirectory("extractBSA", this, tr("Extract BSA"));
  if (!targetFolder.isEmpty()) {
    for (const auto& archivePath : archivePaths) {
      BSA::Archive archive;
      // the archive library takes wide paths, so names outside the system code
      // page work; the short 8.3 form used before is missing on volumes without
      // short names
      BSA::EErrorCode result = BSA::ERROR_INVALIDDATA;
      try {
        result = archive.read(
            std::filesystem::path(QDir::toNativeSeparators(archivePath).toStdWString()),
            true);
      } catch (const std::exception& e) {
        // MO2 Revamped: a damaged or crafted archive is refused with an
        // exception (bsatk); out of this slot it closed MO2
        log::error("failed to read archive {}: {}", archivePath, e.what());
        reportError(tr("failed to read %1: %2").arg(archivePath).arg(e.what()));
        return;
      }
      if ((result != BSA::ERROR_NONE) && (result != BSA::ERROR_INVALIDHASHES)) {
        reportError(
            tr("failed to read %1: %2").arg(archivePath, QString::number(result)));
        return;
      }

      QProgressDialog progress(this);
      progress.setWindowTitle(tr("Extract BSA"));
      progress.setFixedWidth(600);
      progress.setMaximum(100);
      progress.setValue(0);
      progress.show();
      const BSA::EErrorCode extracted = archive.extractAll(
          std::filesystem::path(QDir::toNativeSeparators(targetFolder).toStdWString()),
          boost::bind(&MainWindow::extractProgress, this, boost::ref(progress), _1,
                      _2));
      // MO2 Revamped: files that couldn't be written (a full disk, a folder that
      // can't be written to) went unsaid, as if the archive had been extracted
      if (extracted != BSA::ERROR_NONE) {
        archive.close();
        reportError(tr("Some files of %1 couldn't be extracted to %2. Check that the "
                       "folder can be written to and that the disk has room.")
                        .arg(QDir::toNativeSeparators(archivePath),
                             QDir::toNativeSeparators(targetFolder)));
        return;
      }
      if (result == BSA::ERROR_INVALIDHASHES) {
        reportError(
            tr("This archive contains invalid hashes. Some files may be broken."));
      }
      archive.close();
      if (progress.wasCanceled()) {
        return;
      }
    }
  }
}

void MainWindow::on_bsaList_customContextMenuRequested(const QPoint& pos)
{
  QTreeWidgetItem* item = ui->bsaList->itemAt(pos);
  if (item == nullptr) {
    return;
  }

  // MO2 Revamped: the archives are taken now. The menu runs events while it is
  // open, and a refresh then rebuilt the list and deleted the item: Extract read
  // the deleted item and could crash
  const QStringList archives = archivePaths(item);
  QMenu menu;
  QAction* extractAction = menu.addAction(
      tr("Extract..."), [this, archives]() {
    extractBSATriggered(archives);
  });
  extractAction->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/export.svg"));

  menu.exec(ui->bsaList->viewport()->mapToGlobal(pos));
}

void MainWindow::on_bsaList_itemChanged(QTreeWidgetItem*, int)
{
  m_ArchiveListWriter.write();
  m_CheckBSATimer.start(500);
}

void MainWindow::on_actionNotifications_triggered()
{
  // Keep the list available while the user resolves missing masters.
  for (auto* open : findChildren<ProblemsDialog*>(QString(), Qt::FindDirectChildrenOnly)) {
    if (open->isVisible()) {
      if (open->isMinimized()) {
        open->showNormal();
      }
      open->raise();
      open->activateWindow();
      return;
    }
  }

  auto future = checkForProblemsAsync();
  future.waitForFinished();
  auto* problems = new ProblemsDialog(m_PluginContainer, this);
  problems->setAttribute(Qt::WA_DeleteOnClose);
  m_OrganizerCore.settings().geometry().restoreGeometry(problems);
  connect(problems, &QDialog::finished, this, [this, problems] {
    m_OrganizerCore.settings().geometry().saveGeometry(problems);
    scheduleCheckForProblems();
  });
  connect(problems, &ProblemsDialog::manageOverwriteRequested, this, [this, problems] {
    problems->accept();
    ui->modList->actions().displayModInformation(QStringLiteral("Overwrite"));
  });
  problems->show();
}

void MainWindow::on_actionChange_Game_triggered()
{
  InstanceManagerDialog dlg(m_PluginContainer, this);
  dlg.exec();
}

void MainWindow::on_displayCategoriesBtn_toggled(bool checked)
{
  if (!m_FilterOptionsDialog) {
    return;  // cov-exclude: the dialog is made in the constructor, before the button can be toggled
  }

  if (checked) {
    // the dialog itself takes the focus: given to the list, Qt marks its first
    // row as if it were selected. Tab still goes to the list
    if (ui->filters->currentIndex().isValid()) {
      ui->filters->setCurrentIndex({});
    }
    m_FilterOptionsDialog->setFocus();
    m_FilterOptionsDialog->show();
    m_FilterOptionsDialog->raise();
    m_FilterOptionsDialog->activateWindow();
  } else {
    m_FilterOptionsDialog->hide();
  }
}

void MainWindow::removeFromToolbar(QAction* action)
{
  const auto title = pinnedTitle(action);
  auto& list        = *m_OrganizerCore.executablesList();

  auto itor = list.find(title);
  if (itor == list.end()) {
    log::warn("removeFromToolbar(): executable '{}' not found", title);
    return;
  }

  itor->setShownOnToolbar(false);
  updatePinnedExecutables();
}

void MainWindow::toolBar_customContextMenuRequested(const QPoint& point)
{
  QAction* action = ui->toolBar->actionAt(point);

  if (action != nullptr) {
    if (action->objectName().startsWith("custom_")) {
      QMenu menu;
      QAction* removeAction = menu.addAction(
          tr("Remove '%1' from the toolbar").arg(action->text()),
          [&, action]() { removeFromToolbar(action); });
      removeAction->setIcon(FluentIcons::icon(":/MO/gui/contextmenu/remove.svg"));
      menu.exec(ui->toolBar->mapToGlobal(point));
      return;
    }
  }

  // did not click a link button, show the default context menu
  std::unique_ptr<QMenu> m(createPopupMenu());
  // with no menu bar, nothing would bring a hidden command bar back
  m->removeAction(ui->toolBar->toggleViewAction());
  m->exec(ui->toolBar->mapToGlobal(point));
}

Executable* MainWindow::getSelectedExecutable()
{
  const QString name =
      ui->executablesListBox->itemText(ui->executablesListBox->currentIndex());

  try {
    return &m_OrganizerCore.executablesList()->get(name);
  } catch (std::runtime_error&) {
    return nullptr;
  }
}

void MainWindow::on_showHiddenBox_toggled(bool checked)
{
  m_OrganizerCore.downloadManager()->setShowHidden(checked);
}

const char* MainWindow::PATTERN_BACKUP_GLOB = ".????_??_??_??_??_??";
const char* MainWindow::PATTERN_BACKUP_REGEX =
    "\\.(\\d\\d\\d\\d_\\d\\d_\\d\\d_\\d\\d_\\d\\d_\\d\\d)";
const char* MainWindow::PATTERN_BACKUP_DATE = "yyyy_MM_dd_hh_mm_ss";

namespace
{
// MO2 Revamped: keeps the newest ten backups of a set of files saved together (the
// plugin order's), counted by the first file's; each older one goes with all its files
void removeOldBackupSets(const QStringList& files, const QString& glob)
{
  constexpr int keep = 10;
  const QFileInfo first(files.front());
  const QStringList backups =
      first.absoluteDir().entryList({first.fileName() + glob}, QDir::Files, QDir::Name);
  QStringList old;
  for (int i = 0; i < backups.size() - keep; ++i) {
    const QString suffix = backups.at(i).mid(first.fileName().size());
    for (const QString& file : files) {
      if (QFileInfo::exists(file + suffix)) {
        old.append(file + suffix);
      }
    }
  }
  if (!old.isEmpty() && !shellDelete(old)) {
    const auto e = ::GetLastError();
    log::warn("failed to remove old backups: {}", formatSystemMessage(e));
  }
}
}  // namespace

bool MainWindow::createBackup(const QString& filePath, const QDateTime& time,
                              bool removeOld)
{
  QString outPath = filePath + "." + time.toString(PATTERN_BACKUP_DATE);
  if (shellCopy(QStringList(filePath), QStringList(outPath), this)) {
    if (removeOld) {
      QFileInfo fileInfo(filePath);
      removeOldFiles(fileInfo.absolutePath(), fileInfo.fileName() + PATTERN_BACKUP_GLOB,
                     10, QDir::Name);
    }
    return true;
  } else {
    return false;
  }
}

void MainWindow::offerScriptExtenderLaunch()
{
  if (m_ScriptExtenderOffered || m_ScriptExtenderOfferPending) {
    return;
  }
  // not over another question (the first start's category setup, an install):
  // one retry waits for it, however many refreshes come meanwhile
  if (QApplication::activeModalWidget() != nullptr) {
    m_ScriptExtenderOfferPending = true;
    QTimer::singleShot(1000, this, [this] {
      m_ScriptExtenderOfferPending = false;
      offerScriptExtenderLaunch();
    });
    return;
  }
  const auto extender = m_OrganizerCore.gameFeatures().gameFeature<ScriptExtender>();
  if (extender == nullptr) {
    return;
  }

  const QString file = m_OrganizerCore.settings().filename();
  constexpr auto offeredKey = "Settings/script_extender_launch_offered";
  if (QSettings(file, QSettings::IniFormat).value(offeredKey, false).toBool()) {
    m_ScriptExtenderOffered = true;
    return;
  }

  // the program in the list that starts the loader: the game folder's, or the
  // one in an enabled mod's Root folder
  QString title;
  const bool inGame = extender->isInstalled();
  // a program can stay listed after its mod is switched off; only an enabled mod's
  // Root folder (or Overwrite's) goes to the game folder
  const auto inUse = [this](QDir mod) {
    mod.cdUp();
    const auto same = [&mod](const QString& path) {
      return QDir::cleanPath(mod.absolutePath())
                 .compare(QDir::cleanPath(path), Qt::CaseInsensitive) == 0;
    };
    if (same(m_OrganizerCore.settings().paths().overwrite())) {
      return true;
    }
    const Profile* profile   = m_OrganizerCore.currentProfile();
    const unsigned int index = ModInfo::getIndex(mod.dirName());
    return profile != nullptr && index < profile->numMods() && profile->modEnabled(index) &&
           same(ModInfo::getByIndex(index)->absolutePath());
  };
  for (const auto& exe : *m_OrganizerCore.executablesList()) {
    const QFileInfo binary = exe.binaryInfo();
    const bool inMod =
        binary.fileName().compare(extender->loaderName(), Qt::CaseInsensitive) == 0 &&
        binary.dir().dirName().compare(QStringLiteral("Root"), Qt::CaseInsensitive) == 0 &&
        binary.isFile() && inUse(binary.dir());
    if (!exe.hide() &&
        (inMod ||
         (inGame && ScriptExtenderSetup::isLoader(binary.absoluteFilePath(), *extender)))) {
      title = exe.title();
      break;
    }
  }
  const int index = title.isEmpty() ? -1 : ui->executablesListBox->findText(title);
  if (index <= 0) {
    return;
  }

  m_ScriptExtenderOffered = true;
  QSettings(file, QSettings::IniFormat).setValue(offeredKey, true);
  if (ui->executablesListBox->currentIndex() == index) {
    return;
  }

  const QString name = ScriptExtenderSetup::displayName(*extender);
  FluentContentDialog dialog(
      this, QStringLiteral("ScriptExtenderLaunchDialog"),
      tr("Start the game with %1?").arg(name),
      tr("%1 is installed. Mods that need it work only when the game starts through it: "
         "the Run button can start \"%2\" instead of \"%3\". You can change it later in "
         "the list next to Run.")
          .arg(name, title, ui->executablesListBox->currentText()));
  auto* use   = dialog.addButton(tr("Use %1").arg(name), true);
  auto* later = dialog.addButton(tr("Not now"));
  connect(use, &QPushButton::clicked, &dialog, &QDialog::accept);
  connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
  ScriptExtenderSetup::fitHeight(dialog, 500);
  if (dialog.exec() == QDialog::Accepted) {
    ui->executablesListBox->setCurrentIndex(index);
  }
}

void MainWindow::offerMergeRecovery()
{
  // not over another question (the replaced mods' one)
  if (QApplication::activeModalWidget() != nullptr) {
    QTimer::singleShot(1000, this, [this] {
      offerMergeRecovery();
    });
    return;
  }
  auto* installer      = m_OrganizerCore.installationManager();
  // also removes what a merge had extracted when it stopped before touching the mod
  const auto leftovers = installer->mergeLeftovers();
  if (leftovers.empty()) {
    return;
  }
  QStringList names;
  for (const auto& leftover : leftovers) {
    names.append(leftover.mod);
  }

  enum
  {
    Later = 0,
    Finish,
    Undo
  };
  FluentContentDialog dialog(
      this, QStringLiteral("UnfinishedMergeDialog"), tr("Finish merging mods"),
      tr("Mod Organizer stopped while it was adding an archive's files to these "
         "installed mods, so each has only part of them:\n\n%1\n\nFinish adds the rest "
         "of the files. Undo takes out the ones already added and puts back the files "
         "they replaced, so the mods are as they were before. Later changes nothing, "
         "and Mod Organizer asks again at the next start.")
          .arg(names.join(QLatin1Char('\n'))));
  auto* finish = dialog.addButton(tr("Finish"), true);
  auto* undo   = dialog.addButton(tr("Undo"));
  auto* later  = dialog.addButton(tr("Later"));
  connect(finish, &QPushButton::clicked, &dialog, [&dialog] {
    dialog.done(Finish);
  });
  connect(undo, &QPushButton::clicked, &dialog, [&dialog] {
    dialog.done(Undo);
  });
  connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.resize(560, dialog.sizeHint().height());

  const int choice = dialog.exec();
  if (choice != Finish && choice != Undo) {
    return;
  }
  QStringList failed;
  for (const auto& leftover : leftovers) {
    if (!(choice == Finish ? installer->finishMerge(leftover)
                           : installer->undoMerge(leftover))) {
      failed.append(QStringLiteral("%1: %2").arg(leftover.mod,
                                                 QDir::toNativeSeparators(leftover.slot)));
    }
  }
  if (!failed.isEmpty()) {
    QMessageBox::warning(this, tr("Finish merging mods"),
                         tr("These could not be completed; close any program using the "
                            "mods' files. Their files stay in these folders, and Mod "
                            "Organizer asks again at the next start:\n\n%1")
                             .arg(failed.join(QLatin1Char('\n'))));
  }
  m_OrganizerCore.refresh();
}

void MainWindow::offerReplacedModsRecovery()
{
  // not over another question (the first start's category setup)
  if (QApplication::activeModalWidget() != nullptr) {
    QTimer::singleShot(1000, this, [this] {
      offerReplacedModsRecovery();
    });
    return;
  }
  // after this one's question, or at once when it has none
  QTimer::singleShot(0, this, [this] {
    offerMergeRecovery();
  });
  auto* installer            = m_OrganizerCore.installationManager();
  QStringList older;
  const QStringList leftovers = installer->replacedLeftovers(&older);
  if (leftovers.isEmpty()) {
    return;
  }

  QStringList names;
  for (const QString& path : leftovers) {
    names.append(QFileInfo(path).fileName());
  }

  enum
  {
    Later = 0,
    Restore,
    Discard
  };
  QString text =
      tr("These mods still have a previous version from a Replace that did not finish: "
         "Mod Organizer stopped partway, or the previous version could not go to the "
         "Recycle Bin.\n\n%1\n\nRestore puts each previous version back and sends the "
         "version in its place, if there is one, to the Recycle Bin. Discard sends the "
         "previous versions to the Recycle Bin and keeps the versions in place. Later "
         "changes nothing, and Mod Organizer asks again at the next start.")
          .arg(names.join(QLatin1Char('\n')));
  if (!older.isEmpty()) {
    QStringList shown;
    for (const QString& path : older) {
      shown.append(QDir::toNativeSeparators(path));
    }
    text += QStringLiteral("\n\n") +
            tr("Older copies of these mods stay where they are, and Mod Organizer offers "
               "them at a later start:\n%1")
                .arg(shown.join(QLatin1Char('\n')));
  }
  FluentContentDialog dialog(this, QStringLiteral("ReplacedModsDialog"),
                             tr("Finish replacing mods"), text);
  auto* restore = dialog.addButton(tr("Restore"), true);
  auto* discard = dialog.addButton(tr("Discard"));
  auto* later   = dialog.addButton(tr("Later"));
  connect(restore, &QPushButton::clicked, &dialog, [&dialog] {
    dialog.done(Restore);
  });
  connect(discard, &QPushButton::clicked, &dialog, [&dialog] {
    dialog.done(Discard);
  });
  connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.resize(560, dialog.sizeHint().height());

  const int choice = dialog.exec();
  if (choice != Restore && choice != Discard) {
    return;
  }

  QStringList failed;
  for (const QString& path : leftovers) {
    if (!(choice == Restore ? installer->restoreLeftover(path)
                            : installer->discardLeftover(path))) {
      failed.append(QDir::toNativeSeparators(path));
    }
  }
  if (!failed.isEmpty()) {
    QMessageBox::warning(this, tr("Finish replacing mods"),
                         tr("These stay where they are, and Mod Organizer asks again at "
                            "the next start:\n\n%1")
                             .arg(failed.join(QLatin1Char('\n'))));
  }
  m_OrganizerCore.refresh();
}

bool MainWindow::backUpBeforeRestore(const QStringList& files)
{
  const QDateTime now = QDateTime::currentDateTime();
  for (const QString& file : files) {
    // keeps the older ones: the backup being restored can be the oldest
    if (QFileInfo::exists(file) && !createBackup(file, now, false)) {
      return false;
    }
  }
  return true;
}

void MainWindow::createProfileBackup(bool includeModList, bool includePluginOrder)
{
  if (!includeModList && !includePluginOrder) {
    return;
  }

  if (includePluginOrder && !profileHasPluginOrderData(m_OrganizerCore)) {
    if (!includeModList) {
      showProfileBackupPrompt(
          this, tr("Plugin order unavailable"),
          tr("There is no plugin order to back up."),
          tr("This profile has no ESP, ESM, or ESL plugins. Mod priorities are "
             "included in the mod list backup."),
          tr("OK"));
      return;
    }
    includePluginOrder = false;
  }

  const auto profile = m_OrganizerCore.currentProfile();
  const QDateTime now = QDateTime::currentDateTime();
  QStringList failedParts;

  if (includeModList) {
    if (!profile->writeModlistNow(true) ||
        !createBackup(profile->getModlistFileName(), now)) {
      failedParts.append(tr("mod list"));
    }
  }

  if (includePluginOrder) {
    m_OrganizerCore.savePluginList();
    const QStringList pluginOrderFiles{
        profile->getPluginsFileName(), profile->getLoadOrderFileName(),
        profile->getLockedOrderFileName()};
    // MO2 Revamped: the older backups are trimmed once the whole set is saved, and as
    // sets. File by file, a backup that failed half way had already deleted an older
    // complete set's plugin list, which then couldn't be restored
    bool pluginOrderCreated = true;
    QStringList made;
    for (const QString& filePath : pluginOrderFiles) {
      if (!createBackup(filePath, now, false)) {
        pluginOrderCreated = false;
        break;
      }
      made.append(filePath + "." + now.toString(PATTERN_BACKUP_DATE));
    }
    if (pluginOrderCreated) {
      removeOldBackupSets(pluginOrderFiles, PATTERN_BACKUP_GLOB);
    } else {
      // the files of this set already made go: it can't be restored without all of them,
      // and kept, it would count as one of the ten and push out a complete one
      for (const QString& file : made) {
        QFile::remove(file);
      }
      failedParts.append(tr("plugin order"));
    }
  }

  if (!failedParts.isEmpty()) {
    QString message =
        tr("MO2 could not create these backup parts: %1.")
            .arg(failedParts.join(tr(", ")));
    message += tr("\n\nAny parts that succeeded are still available to restore.");
    if (includePluginOrder && failedParts.contains(tr("plugin order"))) {
      message += tr(" An incomplete plugin-order backup cannot be restored.");
    }
    showProfileBackupPrompt(this, tr("Backup incomplete"),
                            tr("The backup is incomplete."), message,
                            tr("OK"));
    return;
  }

  if (includeModList && includePluginOrder) {
    showProfileBackupPrompt(
        this, tr("Profile backup created"), tr("Backup created"),
        tr("The selected parts of this profile were saved and are ready to "
           "restore."),
        tr("OK"));
  } else if (includeModList) {
    showProfileBackupPrompt(
        this, tr("Backup of mod list created"), tr("Backup created"),
        tr("The mod list backup is ready to restore."), tr("OK"));
  } else {
    showProfileBackupPrompt(
        this, tr("Backup of load order created"), tr("Backup created"),
        tr("The plugin-order backup is ready to restore."), tr("OK"));
  }
}

void MainWindow::createPluginOrderBackup()
{
  const bool pluginOrderAvailable =
      profileHasPluginOrderData(m_OrganizerCore);
  if (!pluginOrderAvailable) {
    showProfileBackupPrompt(
        this, tr("Plugin order unavailable"),
        tr("There is no plugin order to back up."),
        tr("This profile has no ESP, ESM, or ESL plugins. Mod priorities are "
           "included in the mod list backup."),
        tr("OK"));
    return;
  }

  const ProfileBackupSelection selection =
      chooseProfileBackupContents(this, false, true, pluginOrderAvailable);
  if (!selection.accepted) {
    return;
  }
  createProfileBackup(selection.modList, selection.pluginOrder);
}

QString MainWindow::queryRestore(const QString& filePath)
{
  QFileInfo pluginFileInfo(filePath);
  QString pattern     = pluginFileInfo.fileName() + ".*";
  QFileInfoList files = pluginFileInfo.absoluteDir().entryInfoList(
      QStringList(pattern), QDir::Files, QDir::Name);

  const bool isModListBackup =
      pluginFileInfo.fileName() ==
      QFileInfo(m_OrganizerCore.currentProfile()->getModlistFileName()).fileName();
  const QString loadOrderFileName =
      m_OrganizerCore.currentProfile()->getLoadOrderFileName();
  const QString lockedOrderFileName =
      m_OrganizerCore.currentProfile()->getLockedOrderFileName();
  bool incompleteLoadOrderBackupFound = false;
  const auto hasCompleteLoadOrderBackup = [&](const QString& suffix) {
    const QDir backupDirectory(pluginFileInfo.absolutePath());
    const QString loadOrderBackup = backupDirectory.filePath(
        QFileInfo(loadOrderFileName).fileName() + "." + suffix);
    const QString lockedOrderBackup = backupDirectory.filePath(
        QFileInfo(lockedOrderFileName).fileName() + "." + suffix);
    return QFileInfo(loadOrderBackup).isFile() &&
           QFileInfo(lockedOrderBackup).isFile();
  };
  const QString dialogTitle = isModListBackup ? tr("Restore mod list backup")
                                               : tr("Restore load order backup");
  const QString dialogDescription =
      isModListBackup
          ? tr("Choose a saved mod list for this profile. Restoring it replaces "
               "the current mod list; MO2 backs up the current one first.")
          : tr("Choose a saved plugin load order for this profile. Restoring it "
               "replaces the current plugin load order; MO2 backs up the current "
               "one first.");
  const QString choiceDescription =
      isModListBackup ? tr("Restore this saved mod list.")
                      : tr("Restore this saved plugin load order.");
  SelectionDialog dialog(
      dialogDescription, this);
  dialog.setWindowTitle(dialogTitle);
  if (auto* titleLabel = dialog.findChild<QLabel*>(QStringLiteral("titleLabel"))) {
    titleLabel->setText(dialogTitle);
  }

  QRegularExpression exp(QRegularExpression::anchoredPattern(pluginFileInfo.fileName() +
                                                             PATTERN_BACKUP_REGEX));
  QRegularExpression exp2(
      QRegularExpression::anchoredPattern(pluginFileInfo.fileName() + "\\.(.*)"));
  const auto addBackupChoice = [&](const QString& suffix,
                                   const QString& displayName) {
    if (!isModListBackup && !hasCompleteLoadOrderBackup(suffix)) {
      incompleteLoadOrderBackupFound = true;
      return;
    }
    dialog.addChoice(displayName,
                     choiceDescription, suffix);
  };
  for (const QFileInfo& info : boost::adaptors::reverse(files)) {
    auto match  = exp.match(info.fileName());
    auto match2 = exp2.match(info.fileName());
    if (match.hasMatch()) {
      QDateTime time = QDateTime::fromString(match.captured(1), PATTERN_BACKUP_DATE);
      addBackupChoice(match.captured(1),
                      tr("Backup from %1").arg(QLocale().toString(time, QLocale::ShortFormat)));
    } else if (match2.hasMatch()) {
      addBackupChoice(match2.captured(1), match2.captured(1));
    }
  }

  if (dialog.numChoices() == 0) {
    const QString message =
        incompleteLoadOrderBackupFound
            ? tr("No complete plugin order backup is available. The saved "
                 "plugin list, load order, and locked order must all be present.")
            : tr("There are no backups to restore");
    // the body says what is missing; the heading already says there are none
    const bool modList =
        QFileInfo(filePath).fileName().compare("modlist.txt", Qt::CaseInsensitive) == 0;
    showProfileBackupPrompt(
        this, tr("No backups"),
        incompleteLoadOrderBackupFound
            ? tr("No complete plugin-order backup is available.")
            : tr("There are no backups to restore."),
        incompleteLoadOrderBackupFound ? message
        : modList ? tr("This profile has no saved mod list backups.")
                  : tr("This profile has no saved plugin order backups."),
        tr("OK"));
    return QString();
  }

  resizeBackupSelectionDialog(dialog);

  if (dialog.exec() == QDialog::Accepted) {
    return dialog.getChoiceData().toString();
  } else {
    return QString();
  }
}

void MainWindow::restorePluginOrderBackup()
{
  const QString pluginName =
      m_OrganizerCore.currentProfile()->getPluginsFileName();
  const QString choice = queryRestore(pluginName);
  if (!choice.isEmpty()) {
    const QString loadOrderName =
        m_OrganizerCore.currentProfile()->getLoadOrderFileName();
    const QString lockedName =
        m_OrganizerCore.currentProfile()->getLockedOrderFileName();
    const QStringList destinationFiles{pluginName, loadOrderName, lockedName};
    const QStringList backupFiles{pluginName + "." + choice,
                                  loadOrderName + "." + choice,
                                  lockedName + "." + choice};
    for (const QString& backupFile : backupFiles) {
      if (!QFileInfo(backupFile).isFile()) {
        showProfileBackupPrompt(
            this, tr("Restore failed"),
            tr("The plugin-order backup is incomplete or unavailable."),
            tr("The selected backup is no longer available. No files were "
               "restored."),
            tr("OK"));
        return;
      }
    }

    const QString backupName = QFileInfo(pluginName).fileName() + "." + choice;
    if (!showProfileBackupPrompt(
            this, tr("Confirm restore"), tr("Restore this plugin order?"),
            tr("This replaces the current plugin list and load order. MO2 backs "
               "up the current ones first.\n\n%1")
                .arg(backupName),
            tr("Restore backup"), tr("Cancel"))) {
      return;
    }

    // MO2 Revamped: a refresh under way ends first. A save asked for during it
    // waited for its end, and then wrote the list in memory over the restored
    // files (MO 2448); now it is written here, before the files are kept
    m_OrganizerCore.waitForDirectoryRefresh();
    m_OrganizerCore.savePluginList();
    if (!backUpBeforeRestore(destinationFiles)) {
      showProfileBackupPrompt(
          this, tr("Restore failed"), tr("The current plugin order could not be backed up."),
          tr("No files were restored."), tr("OK"));
      return;
    }

    struct RestoreEntry
    {
      QString destination;
      QString stagedBackup;
      QString stagedOriginal;
      bool hadOriginal = false;
    };

    const QString profileDirectory = QFileInfo(pluginName).absolutePath();
    QTemporaryDir stagingDirectory(
        QDir(profileDirectory).filePath(".mo2-load-order-restore-XXXXXX"));
    if (!stagingDirectory.isValid()) {
      showProfileBackupPrompt(
          this, tr("Restore failed"),
          tr("MO2 could not prepare the restore."),
          tr("Temporary recovery files could not be prepared. No files were "
             "restored."),
          tr("OK"));
      return;
    }

    QList<RestoreEntry> entries;
    entries.reserve(destinationFiles.size());
    QString stagingError;
    for (qsizetype index = 0; index < destinationFiles.size(); ++index) {
      RestoreEntry entry;
      entry.destination = destinationFiles.at(index);
      entry.stagedBackup = stagingDirectory.filePath(
          QStringLiteral("backup-%1").arg(index));
      entry.stagedOriginal = stagingDirectory.filePath(
          QStringLiteral("original-%1").arg(index));

      if (!QFile::copy(backupFiles.at(index), entry.stagedBackup)) {
        stagingError = tr("MO2 could not prepare the selected backup. "
                          "No files were restored.");
        break;
      }

      const QFileInfo destinationInfo(entry.destination);
      if (destinationInfo.exists()) {
        if (!destinationInfo.isFile()) {
          stagingError = tr("A destination for the plugin order is not a file. "
                            "No files were restored.");
          break;
        }
        entry.hadOriginal = true;
        if (!QFile::copy(entry.destination, entry.stagedOriginal)) {
          stagingError =
              tr("MO2 could not preserve the current plugin order before "
                 "restoring. No files were restored.");
          break;
        }
      }
      entries.append(std::move(entry));
    }

    if (!stagingError.isEmpty()) {
      showProfileBackupPrompt(this, tr("Restore failed"),
                              tr("MO2 could not prepare the restore."),
                              stagingError, tr("OK"));
      return;
    }

    for (qsizetype index = 0; index < entries.size(); ++index) {
      const RestoreEntry& entry = entries.at(index);
      if (shellCopy(entry.stagedBackup, entry.destination, true, this)) {
        continue;
      }

      const auto e = GetLastError();
      QStringList rollbackFailures;
      for (qsizetype rollbackIndex = index + 1; rollbackIndex > 0;
           --rollbackIndex) {
        const RestoreEntry& rollbackEntry = entries.at(rollbackIndex - 1);
        if (rollbackEntry.hadOriginal) {
          if (!shellCopy(rollbackEntry.stagedOriginal,
                         rollbackEntry.destination, true, this)) {
            rollbackFailures.append(rollbackEntry.destination);
          }
        } else if (QFileInfo::exists(rollbackEntry.destination) &&
                   !QFile::remove(rollbackEntry.destination)) {
          rollbackFailures.append(rollbackEntry.destination);
        }
      }

      QString errorMessage =
          tr("Failed to restore the plugin order backup. Errorcode: %1")
              .arg(QString::fromStdWString(formatSystemMessage(e)));
      if (rollbackFailures.isEmpty()) {
        errorMessage +=
            tr("\n\nMO2 restored the original files that were in place "
               "before this operation.");
      } else {
        stagingDirectory.setAutoRemove(false);
        errorMessage +=
            tr("\n\nMO2 could not fully recover these files: %1\n"
               "Recovery snapshots were kept at: %2")
                .arg(rollbackFailures.join(", "), stagingDirectory.path());
      }

      showProfileBackupPrompt(
          this, tr("Restore failed"),
          tr("The plugin-order backup could not be restored."), errorMessage,
          tr("OK"));
      m_OrganizerCore.refreshESPList(true);
      return;
    }

    m_OrganizerCore.refreshESPList(true);
  }
}

void MainWindow::createModListBackup()
{
  const ProfileBackupSelection selection =
      chooseProfileBackupContents(
          this, true, false, profileHasPluginOrderData(m_OrganizerCore));
  if (!selection.accepted) {
    return;
  }
  createProfileBackup(selection.modList, selection.pluginOrder);
}

void MainWindow::restoreModListBackup()
{
  QString modlistName = m_OrganizerCore.currentProfile()->getModlistFileName();
  QString choice      = queryRestore(modlistName);
  if (!choice.isEmpty()) {
    const QString backupPath = modlistName + "." + choice;
    const QString backupName = QFileInfo(backupPath).fileName();
    if (!QFileInfo(backupPath).isFile()) {
      showProfileBackupPrompt(this, tr("Restore failed"),
                              tr("The selected backup is no longer available."),
                              backupName, tr("OK"));
      return;
    }
    if (!showProfileBackupPrompt(
            this, tr("Confirm restore"), tr("Restore this mod list?"),
            tr("This replaces the current mod list. MO2 backs up the current "
               "one first.\n\n%1")
                .arg(backupName),
            tr("Restore backup"), tr("Cancel"))) {
      return;
    }
    if (!m_OrganizerCore.currentProfile()->writeModlistNow(true) ||
        !backUpBeforeRestore({modlistName})) {
      showProfileBackupPrompt(this, tr("Restore failed"),
                              tr("The current mod list could not be backed up."),
                              tr("No files were restored."), tr("OK"));
      return;
    }
    if (!shellCopy(modlistName + "." + choice, modlistName, true, this)) {
      const auto e = GetLastError();
      showProfileBackupPrompt(
          this, tr("Restore failed"), tr("The backup could not be restored."),
          tr("Error code: %1").arg(formatSystemMessage(e)), tr("OK"));
    }
    m_OrganizerCore.refresh(false);
  }
}

void MainWindow::deleteProfileModListBackup()
{
  const QString modlistPath =
      m_OrganizerCore.currentProfile()->getModlistFileName();
  const QFileInfo modlistInfo(modlistPath);
  const QString pattern = modlistInfo.fileName() + ".*";
  const QFileInfoList files = modlistInfo.absoluteDir().entryInfoList(
      QStringList(pattern), QDir::Files, QDir::Name);

  SelectionDialog dialog(
      tr("Choose a saved mod list backup to delete. The current mod list will "
         "not be changed."),
      this, QSize(28, 28));
  const QString dialogTitle = tr("Delete mod list backup");
  dialog.setWindowTitle(dialogTitle);
  if (auto* titleLabel = dialog.findChild<QLabel*>(QStringLiteral("titleLabel"))) {
    titleLabel->setText(dialogTitle);
  }

  const QRegularExpression timestampPattern(
      QRegularExpression::anchoredPattern(
          QRegularExpression::escape(modlistInfo.fileName()) +
          PATTERN_BACKUP_REGEX));
  const QRegularExpression legacyPattern(
      QRegularExpression::anchoredPattern(
          QRegularExpression::escape(modlistInfo.fileName()) + "\\.(.*)"));

  for (const QFileInfo& info : boost::adaptors::reverse(files)) {
    const auto timestampMatch = timestampPattern.match(info.fileName());
    const auto legacyMatch = legacyPattern.match(info.fileName());
    if (timestampMatch.hasMatch()) {
      const QDateTime time = QDateTime::fromString(
          timestampMatch.captured(1), PATTERN_BACKUP_DATE);
      dialog.addChoice(tr("Backup from %1").arg(QLocale().toString(time, QLocale::ShortFormat)),
                       tr("Send this saved mod list backup to the Recycle Bin."),
                       info.absoluteFilePath());
    } else if (legacyMatch.hasMatch()) {
      dialog.addChoice(legacyMatch.captured(1),
                       tr("Send this saved mod list backup to the Recycle Bin."),
                       info.absoluteFilePath());
    }
  }

  if (dialog.numChoices() == 0) {
    showProfileBackupPrompt(this, tr("No backups"),
                            tr("There are no mod list backups to delete."),
                            tr("This profile has no saved mod list backups."),
                            tr("OK"));
    return;
  }

  resizeBackupSelectionDialog(dialog);

  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString selectedPath = dialog.getChoiceData().toString();
  const QFileInfo selectedInfo(selectedPath);
  if (selectedPath.isEmpty() ||
      selectedInfo.absolutePath() != modlistInfo.absolutePath() ||
      !selectedInfo.fileName().startsWith(modlistInfo.fileName() + ".")) {
    return;  // cov-exclude: the dialog accepts only its choices, files of this folder with this name listed above
  }

  if (!showProfileBackupPrompt(
          this, tr("Delete mod list backup"), tr("Delete this backup?"),
          tr("Send this saved mod list backup to the Recycle Bin?\n\n%1")
              .arg(selectedInfo.fileName()),
          tr("Delete backup"), tr("Cancel"))) {
    return;
  }

  if (!shellRemove({selectedInfo.absoluteFilePath()}, true, this).removed()) {
    showProfileBackupPrompt(
        this, tr("Delete failed"), tr("The backup could not be deleted."),
        tr("Could not delete the selected mod list backup."), tr("OK"));
  } else {
    showProfileBackupPrompt(
        this, tr("Mod list backup deleted"), tr("Backup deleted"),
        tr("The mod list backup went to the Recycle Bin."), tr("OK"));
  }
}

void MainWindow::deleteProfileLoadOrderBackup()
{
  const QString pluginPath =
      m_OrganizerCore.currentProfile()->getPluginsFileName();
  const QFileInfo pluginInfo(pluginPath);
  const QFileInfoList files = pluginInfo.absoluteDir().entryInfoList(
      QStringList(pluginInfo.fileName() + ".*"), QDir::Files, QDir::Name);

  SelectionDialog dialog(
      tr("Choose a saved plugin load order to delete. The current load order "
         "will not be changed."),
      this, QSize(28, 28));
  const QString dialogTitle = tr("Delete plugin order backup");
  dialog.setWindowTitle(dialogTitle);
  if (auto* titleLabel = dialog.findChild<QLabel*>(QStringLiteral("titleLabel"))) {
    titleLabel->setText(dialogTitle);
  }

  const QRegularExpression timestampPattern(
      QRegularExpression::anchoredPattern(
          QRegularExpression::escape(pluginInfo.fileName()) +
          PATTERN_BACKUP_REGEX));
  const QRegularExpression legacyPattern(
      QRegularExpression::anchoredPattern(
          QRegularExpression::escape(pluginInfo.fileName()) + "\\.(.*)"));

  for (const QFileInfo& info : boost::adaptors::reverse(files)) {
    const auto timestampMatch = timestampPattern.match(info.fileName());
    const auto legacyMatch = legacyPattern.match(info.fileName());
    if (timestampMatch.hasMatch()) {
      const QDateTime time = QDateTime::fromString(
          timestampMatch.captured(1), PATTERN_BACKUP_DATE);
      dialog.addChoice(tr("Backup from %1").arg(QLocale().toString(time, QLocale::ShortFormat)),
                       tr("Send this saved plugin load order to the Recycle Bin."),
                       info.absoluteFilePath());
    } else if (legacyMatch.hasMatch()) {
      dialog.addChoice(legacyMatch.captured(1),
                       tr("Send this saved plugin load order to the Recycle Bin."),
                       info.absoluteFilePath());
    }
  }

  if (dialog.numChoices() == 0) {
    showProfileBackupPrompt(
        this, tr("No backups"),
        tr("There are no plugin-order backups to delete."),
        tr("This profile has no saved plugin-order backups."), tr("OK"));
    return;
  }

  resizeBackupSelectionDialog(dialog);

  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const QString selectedPath = dialog.getChoiceData().toString();
  const QFileInfo selectedInfo(selectedPath);
  if (selectedPath.isEmpty() ||
      selectedInfo.absolutePath() != pluginInfo.absolutePath() ||
      !selectedInfo.fileName().startsWith(pluginInfo.fileName() + ".")) {
    return;  // cov-exclude: the dialog accepts only its choices, files of this folder with this name listed above
  }

  const QString suffix = selectedInfo.fileName().mid(pluginInfo.fileName().size());
  const QStringList backupPaths{
      pluginPath + suffix,
      m_OrganizerCore.currentProfile()->getLoadOrderFileName() + suffix,
      m_OrganizerCore.currentProfile()->getLockedOrderFileName() + suffix};
  if (!showProfileBackupPrompt(
          this, tr("Delete plugin order backup"), tr("Delete this backup?"),
          tr("Send this saved plugin-order backup to the Recycle Bin?\n\n%1")
              .arg(selectedInfo.fileName()),
          tr("Delete backup"), tr("Cancel"))) {
    return;
  }

  QStringList existing;
  for (const QString& path : backupPaths) {
    if (QFileInfo::exists(path)) {
      existing.append(path);
    }
  }
  QStringList failedFiles;
  for (const QString& path : shellRemove(existing, true, this).remaining) {
    failedFiles.append(QFileInfo(path).fileName());
  }
  const bool removedAny = failedFiles.size() < existing.size();

  if (!failedFiles.isEmpty()) {
    showProfileBackupPrompt(
        this, tr("Delete failed"),
        tr("Some files could not be deleted."),
        tr("The plugin-order backup is incomplete. These files remain:\n%1")
            .arg(failedFiles.join("\n")),
        tr("OK"));
  } else if (removedAny) {
    showProfileBackupPrompt(
        this, tr("Plugin order backup deleted"), tr("Backup deleted"),
        tr("The plugin-order backup went to the Recycle Bin."), tr("OK"));
  }
}

void MainWindow::on_managedArchiveLabel_linkHovered(const QString&)
{
  QToolTip::showText(QCursor::pos(), ui->managedArchiveLabel->toolTip());
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
  // Accept copy or move drags. Link drags are not meaningful (Well, they are -
  // we could drop a link in the download folder, but you need privileges to do
  // that).
  // MO2 Revamped: archives dropped anywhere in the window install (the mod
  // list's own drop says where); on the downloads they are only copied there
  log::info("window: drag entered, action {}, {} url(s)",
            static_cast<int>(event->proposedAction()),
            event->mimeData() != nullptr ? event->mimeData()->urls().size() : 0);
  if (event->proposedAction() != Qt::CopyAction &&
      event->proposedAction() != Qt::MoveAction) {
    return;
  }

  bool anyLocal = false;
  if (!droppableArchives(event->mimeData(), &anyLocal)) {
    return;
  }
  // a web link only means something to the downloads (it starts a download)
  if (anyLocal || ui->downloadView->isVisible()) {
    event->accept();
    m_dragHasArchives = anyLocal;
    updateDownloadsDropHint(mapToGlobal(event->position().toPoint()));
  }
}

bool MainWindow::droppableArchives(const QMimeData* data, bool* anyLocal) const
{
  *anyLocal = false;
  if (data == nullptr || !data->hasUrls()) {
    return false;
  }
  const QStringList extensions =
      m_OrganizerCore.installationManager()->getSupportedExtensions();
  for (const QUrl& url : data->urls()) {
    if (!url.isLocalFile()) {
      continue;
    }
    *anyLocal = true;
    const QFileInfo info(url.toLocalFile());
    if (!info.isFile() || !extensions.contains(info.suffix(), Qt::CaseInsensitive)) {
      return false;
    }
  }
  return true;
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event)
{
  updateDownloadsDropHint(mapToGlobal(event->position().toPoint()));
  QMainWindow::dragMoveEvent(event);
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent* event)
{
  // also when the drag is cancelled (Escape), or the mod list takes it
  m_dragHasArchives = false;
  if (m_downloadsDropHint != nullptr) {
    m_downloadsDropHint->hideHint();
  }
  QMainWindow::dragLeaveEvent(event);
}

void MainWindow::updateDownloadsDropHint(const QPoint& globalPos)
{
  // by where the list is, not by the widget under the point: that depends on
  // which widget the drag went to, and the hints over the lists are widgets too
  const QPoint local = ui->downloadView->mapFromGlobal(globalPos);
  const bool over    = m_dragHasArchives && ui->downloadView->isVisible() &&
                    ui->downloadView->rect().contains(local);
  if (over) {
    if (auto* hint = DropHintOverlay::forView(m_downloadsDropHint, ui->downloadView,
                                              tr("Drop to add to Downloads"),
            FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/files/archive.svg")))) {
      hint->showHint();
    }
  } else if (m_downloadsDropHint != nullptr) {
    m_downloadsDropHint->hideHint();
  }
}

void MainWindow::dropLocalFile(const QUrl& url, const QString& outputDir, bool move)
{
  QFileInfo file(url.toLocalFile());
  if (!file.exists()) {
    log::warn("invalid source file: {}", file.absoluteFilePath());
    return;
  }
  QString target = outputDir + "/" + file.fileName();
  if (QFile::exists(target)) {
    QMessageBox box(QMessageBox::Question, file.fileName(),
                    tr("A file with the same name has already been downloaded. "
                       "What would you like to do?"));
    box.addButton(tr("Overwrite"), QMessageBox::ActionRole);
    box.addButton(tr("Rename new file"), QMessageBox::YesRole);
    box.addButton(tr("Ignore file"), QMessageBox::RejectRole);

    box.exec();
    switch (box.buttonRole(box.clickedButton())) {
    case QMessageBox::RejectRole:
      return;
    case QMessageBox::ActionRole:
      break;
    default:
    case QMessageBox::YesRole:
      // MO2 Revamped: a free name; without rename the same path came back and
      // the copy (told yes to all) replaced the archive already there
      target = m_OrganizerCore.downloadManager()->getDownloadFileName(file.fileName(), true);
      break;
    }
  }

  bool success = false;
  if (move) {
    success = shellMove(file.absoluteFilePath(), target, true, this);
  } else {
    success = shellCopy(file.absoluteFilePath(), target, true, this);
  }
  if (!success) {
    const auto e = GetLastError();
    log::error("file operation failed: {}", formatSystemMessage(e));
  }
}

void MainWindow::logDragDropState()
{
  // OLE needs a single-threaded apartment: in a multithreaded one Qt can't
  // register the windows as drop targets and every drag ends at once
  APTTYPE type          = APTTYPE_CURRENT;
  APTTYPEQUALIFIER qual = APTTYPEQUALIFIER_NONE;
  const HRESULT apt     = CoGetApartmentType(&type, &qual);
  // S_FALSE: already initialized here (as Qt does); RPC_E_CHANGED_MODE: the
  // thread is multithreaded
  const HRESULT ole = OleInitialize(nullptr);
  if (SUCCEEDED(ole)) {
    OleUninitialize();
  }

  // drops from Explorer are refused by a process running elevated
  bool elevated = false;
  HANDLE token  = nullptr;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation),
                            &size)) {
      elevated = elevation.TokenIsElevated != 0;
    }
    CloseHandle(token);
  }

  const bool sta = SUCCEEDED(apt) &&
                   (type == APTTYPE_STA || type == APTTYPE_MAINSTA);
  // the log panel shows warnings to everyone: say it in words, keep the codes
  // for the debug level
  if (elevated) {
    log::warn("Dragging files from Explorer into MO2 won't work while MO2 runs as "
              "administrator.");
  } else if (!sta || ole == RPC_E_CHANGED_MODE) {
    log::warn("Dragging files from other programs into MO2 may not work.");
  }
  log::debug("drag and drop: apartment {} (hr 0x{:x}), OleInitialize 0x{:x}, "
             "elevated {}",
             static_cast<int>(type), static_cast<unsigned>(apt),
             static_cast<unsigned>(ole), elevated);
}

void MainWindow::dropEvent(QDropEvent* event)
{
  m_dragHasArchives = false;
  if (m_downloadsDropHint != nullptr) {
    m_downloadsDropHint->hideHint();
  }
  const QList<QUrl> urls = event->mimeData()->urls();

  // MO2 Revamped: onto the downloads, they are copied (or moved) into the
  // downloads folder; anywhere else, the archives install one after another
  QWidget* at = childAt(event->position().toPoint());
  const bool onDownloads =
      ui->downloadView->isVisible() && at != nullptr &&
      (at == ui->downloadView || ui->downloadView->isAncestorOf(at));

  // the mod list's own drops (archives, downloads, a folder) are its own;
  // only its rows take them: on its header or scroll bars the drop comes
  // here and installs like anywhere else in the window
  QWidget* modRows = ui->modList->viewport();
  if (at != nullptr && (at == modRows || modRows->isAncestorOf(at))) {
    event->ignore();
    return;
  }

  if (!onDownloads) {
    QStringList archives;
    QStringList links;
    for (const QUrl& url : urls) {
      if (url.isLocalFile()) {
        archives << url.toLocalFile();
      } else {
        links << url.url();
      }
    }
    if (archives.isEmpty()) {
      event->ignore();
      return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    log::info("{} archive(s) dropped on the window", archives.size());
    // web links that came along start their downloads, as on the downloads
    for (const QString& link : links) {
      log::info("link dropped with the archives, downloading: {}", link);
      m_OrganizerCore.downloadManager()->startDownloadURLs(QStringList() << link);
    }
    // after the drop has ended: Explorer waits for it, and the installers open
    // their own windows
    QTimer::singleShot(0, this, [this, archives] {
      activateWindow();
      m_OrganizerCore.installArchives(archives);
    });
    return;
  }

  const QString outputDir = m_OrganizerCore.downloadManager()->getOutputDirectory();
  bool anyLocal           = false;
  for (const QUrl& url : urls) {
    anyLocal = anyLocal || url.isLocalFile();
  }

  if (anyLocal) {
    // asked after the drop, so Explorer isn't held while the question is open
    // (a move is told to Explorer as a copy: the shell move removes them)
    event->setDropAction(Qt::CopyAction);
    event->accept();
    QTimer::singleShot(0, this, [this, urls, outputDir] {
      const auto answer =
          MOBase::TaskDialog(this, tr("Add to downloads"))
              .main(tr("Copy or move the dropped files into the downloads folder?"))
              .content(tr("They aren't installed: install them from the downloads "
                          "when you want. To install them now, drop them on the mod "
                          "list instead."))
              .icon(QMessageBox::Question)
              .button({tr("Copy"), QMessageBox::Yes})
              .button({tr("Move"), QMessageBox::No})
              .button({tr("Cancel"), QMessageBox::Cancel})
              .exec();
      if (answer == QMessageBox::Cancel) {
        return;
      }
      const bool moveFiles = answer == QMessageBox::No;
      for (const QUrl& url : urls) {
        if (url.isLocalFile()) {
          dropLocalFile(url, outputDir, moveFiles);
        } else {
          m_OrganizerCore.downloadManager()->startDownloadURLs(QStringList()
                                                               << url.url());
        }
      }
    });
    return;
  }

  for (const QUrl& url : urls) {
    m_OrganizerCore.downloadManager()->startDownloadURLs(QStringList() << url.url());
  }
  event->accept();
}
