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

#include "../../revamped/safeinput.h"
#include "moapplication.h"
#include "../../revamped/wine/linuxedition.h"
#include "../../revamped/wine/winefonts.h"
#include <QAbstractButton>
#include <QAbstractNativeEventFilter>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPointer>
#include <QStyleOptionButton>
#include <QTabBar>
#include <QWheelEvent>
#include <QComboBox>
#include "revampedtheme.h"
#include "fluentchoices.h"
#include "fluentdialogs.h"
#include "dialogplacement.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "fluentswitch.h"
#include "fluentscrollbar.h"
#include "commandline.h"
#include "env.h"
#include "instancemanager.h"
#include "../../revamped/wine/protonprefix.h"
#include "loglist.h"
#include "mainwindow.h"
#include "messagedialog.h"
#include "multiprocess.h"
#include "nexusinterface.h"
#include "nxmaccessmanager.h"
#include "organizercore.h"
#include "sanitychecks.h"
#include "selfupdater.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include "startupdiagnostics.h"
#include "testerevents.h"
#include "testeruitrace.h"
#include "thread_utils.h"
#include "tutorialmanager.h"
#include "usertheme.h"
#include <QThread>
#include <QWindow>
#include <QAbstractItemView>
#include <QColor>
#include <QDebug>
#include <QDialog>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QMainWindow>
#include <QLayout>
#include <QAbstractButton>
#include <QMenu>
#include <QCryptographicHash>
#include <QMessageBox>
#include <QTreeView>
#include <QMouseEvent>
#include <QPalette>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QRectF>
#include <QRegion>
#include <QScreen>
#include <QScrollBar>
#include <QStyle>
#include <QStyleHintReturnMask>
#include <QVariant>
#include <QProxyStyle>
#include <QStyleHints>
#include <QCheckBox>
#include <QDockWidget>
#include <QRegularExpression>
#include <QDir>
#include <QTextDocument>
#include <QSSLSocket>
#include <QStringList>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTimer>
#include <QWidget>
#include <iplugingame.h>
#include <log.h>
#include <report.h>
#include "wabbajacklist.h"
#include <scopeguard.h>
#include <utility.h>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

// see addDllsToPath() below
#pragma comment(linker, "/manifestDependency:\""                                       \
                        "name='dlls' "                                                 \
                        "processorArchitecture='x86' "                                 \
                        "version='1.0.0.0' "                                           \
                        "type='win32' \"")

using namespace MOBase;
using namespace MOShared;

namespace
{

void applyNativeTitleBarTheme(QWidget* window, const QString& styleName);
void keepNativeTitleBarTheme(QWidget* window, std::function<QString()> styleName);

// MO2_REVAMPED_PERF=1 writes "[perf]" lines to the log: events that keep the
// UI thread busy for a frame or more, how long a dialog takes from the click
// that opened it to its first paint, and repaint bursts
namespace Perf
{
bool enabled()
{
  static const bool on = qEnvironmentVariableIsSet("MO2_REVAMPED_PERF");
  return on;
}

QElapsedTimer& clock()
{
  static QElapsedTimer timer = [] {
    QElapsedTimer t;
    t.start();
    return t;
  }();
  return timer;
}

int depth          = 0;
qint64 lastInput   = -1;
qint64 paintSecond = 0;
int paints         = 0;
int paintsOutside  = 0;

class Scope
{
public:
  Scope(QObject* receiver, QEvent* event)
      : m_type(event->type()), m_class(receiver->metaObject()->className()),
        m_name(receiver->objectName()), m_start(clock().nsecsElapsed())
  {
    ++depth;
    const qint64 now = m_start / 1000000;
    if (m_type == QEvent::MouseButtonRelease || m_type == QEvent::MouseButtonDblClick ||
        m_type == QEvent::KeyPress) {
      lastInput = now;
    }

    if (m_type == QEvent::Paint) {
      if (now / 1000 != paintSecond) {
        if (paints >= 240) {
          log::info("[perf] {} paint events in one second ({} outside the main window)",
                    paints, paintsOutside);
        }
        paintSecond   = now / 1000;
        paints        = 0;
        paintsOutside = 0;
      }
      ++paints;
      if (auto* w = qobject_cast<QWidget*>(receiver);
          w != nullptr && qobject_cast<QMainWindow*>(w->window()) == nullptr) {
        ++paintsOutside;
      }

      // first paint of a dialog: the time since the click or key that opened it
      if (auto* dialog = qobject_cast<QDialog*>(receiver);
          dialog != nullptr && dialog->property("perfShownAt").isValid()) {
        const qint64 shown = dialog->property("perfShownAt").toLongLong();
        dialog->setProperty("perfShownAt", QVariant());
        log::info("[perf] dialog {}#{} painted {} ms after input, {} ms after show",
                  m_class, m_name, lastInput >= 0 ? now - lastInput : -1, now - shown);
      }
    } else if (m_type == QEvent::Show) {
      if (auto* dialog = qobject_cast<QDialog*>(receiver);
          dialog != nullptr && dialog->isWindow()) {
        dialog->setProperty("perfShownAt", now);
      }
    }
  }

  ~Scope()
  {
    --depth;
    const qint64 ms = (clock().nsecsElapsed() - m_start) / 1000000;
    if (depth == 0 && ms >= 16) {
      log::info("[perf] {} ms in event {} for {}#{}", ms, static_cast<int>(m_type),
                m_class, m_name);
    }
  }

private:
  QEvent::Type m_type;
  const char* m_class;
  QString m_name;
  qint64 m_start;
};
}  // namespace Perf

class ItemViewSelectionHighlightFilter final : public QObject
{
public:
  explicit ItemViewSelectionHighlightFilter(QObject* parent) : QObject(parent) {}

  void installForWindow(QWidget* window)
  {
    if (qApp == nullptr || m_installed) {
      return;
    }

    // One application-level filter also covers item views created later in
    // dialogs. Tracking every child widget separately made selection painting
    // depend on widget lifetime and event-filter installation order.
    qApp->installEventFilter(this);
    m_installed = true;
    updateAllItemViews(window);
  }

  void clearActiveView()
  {
    m_dragView = nullptr;
    m_dragSawItem       = false;
    m_dragMoved         = false;
    setActiveView(nullptr);
  }

  bool eventFilter(QObject* watched, QEvent* event) override
  {
    const QEvent::Type eventType = event->type();
    if (eventType != QEvent::MouseButtonPress &&
        !(eventType == QEvent::MouseMove &&
          (static_cast<QMouseEvent*>(event)->buttons() & Qt::LeftButton)) &&
        !(eventType == QEvent::MouseButtonRelease &&
          static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) &&
        eventType != QEvent::Leave && eventType != QEvent::HoverLeave &&
        eventType != QEvent::KeyPress) {
      return QObject::eventFilter(watched, event);
    }

    auto* widget = qobject_cast<QWidget*>(watched);

    if (eventType == QEvent::MouseButtonPress) {
      auto* mouseEvent = static_cast<QMouseEvent*>(event);
      if (mouseEvent->button() == Qt::LeftButton) {
        if (auto* view = itemViewAtViewport(widget)) {
          const bool onItem =
              view->indexAt(eventPositionInViewport(view, widget, mouseEvent))
                  .isValid();
          m_dragView   = view;
          m_dragSawItem = onItem;
          m_dragMoved  = false;
          // Apply the translucent palette before the view processes selection
          // so dragging never flashes the theme's opaque selection color.
          setActiveView(view);
        } else {
          setActiveView(nullptr);
          m_dragView = nullptr;
          m_dragSawItem = false;
          m_dragMoved = false;
        }
      } else {
        m_dragView = nullptr;
        m_dragSawItem       = false;
        m_dragMoved         = false;
      }
    } else if (eventType == QEvent::MouseMove &&
               (static_cast<QMouseEvent*>(event)->buttons() & Qt::LeftButton)) {
      // Track the actual event coordinates. The global cursor can be ahead of
      // the queued mouse event during a drag and can point into another view.
      if (!m_dragView.isNull()) {
        m_dragMoved = true;
        const QPoint viewportPosition =
            eventPositionInViewport(m_dragView, widget,
                                    static_cast<QMouseEvent*>(event));
        if (m_dragView->viewport()->rect().contains(viewportPosition) &&
            m_dragView->indexAt(viewportPosition).isValid()) {
          m_dragSawItem = true;
        }
      }
    } else if (eventType == QEvent::MouseButtonRelease &&
               static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
      QPointer<QAbstractItemView> dragView = m_dragView;
      const bool completedSelectionDrag = m_dragMoved && m_dragSawItem;
      m_dragView = nullptr;
      m_dragSawItem       = false;
      m_dragMoved         = false;
      auto* view = itemViewAtViewport(widget);
      if (view != nullptr) {
        const QPoint viewportPosition =
            eventPositionInViewport(view, widget, static_cast<QMouseEvent*>(event));
        const bool releasedOnItem = view->indexAt(viewportPosition).isValid();
        const bool finishedRubberBandInsideView =
            view == dragView && completedSelectionDrag &&
            view->viewport()->rect().contains(viewportPosition);
        if (!releasedOnItem && !finishedRubberBandInsideView) {
          view = nullptr;
        }
      }
      // A normal click on blank space clears the visual highlight. A completed
      // row-selection drag remains highlighted when released inside its view.
      setActiveView(view);
    } else if (eventType == QEvent::Leave ||
               eventType == QEvent::HoverLeave) {
      // Repaint after Qt clears transient hover state to avoid stale decoration colors.
      if (auto* view = itemViewAtViewport(widget)) {
        QPointer<QAbstractItemView> repaintView(view);
        QTimer::singleShot(0, view, [repaintView]() {
          if (!repaintView.isNull()) {
            repaintView->viewport()->update();
            repaintView->update();
          }
        });
      }
    } else if (eventType == QEvent::KeyPress) {
      setActiveView(itemViewAtViewport(widget));
    } else {
      return QObject::eventFilter(watched, event);  // cov-exclude: the first test lets through only the events the branches above handle
    }

    return QObject::eventFilter(watched, event);
  }

private:
  static QAbstractItemView* itemViewAtViewport(QWidget* widget)
  {
    for (QWidget* parent = widget; parent != nullptr; parent = parent->parentWidget()) {
      auto* view = qobject_cast<QAbstractItemView*>(parent);
      if (view != nullptr &&
          (widget == view || widget == view->viewport() ||
           view->viewport()->isAncestorOf(widget))) {
        return isPopupView(view) ? nullptr : view;
      }
    }

    return nullptr;
  }

  static bool isPopupView(const QAbstractItemView* view)
  {
    // Combo-box and completer popups use item views too, but their highlighted
    // option is transient feedback and must retain the active theme's styling.
    return view->windowFlags().testFlag(Qt::Popup);
  }

  static QPoint eventPositionInViewport(QAbstractItemView* view,
                                        QWidget* eventWidget,
                                        const QMouseEvent* event)
  {
    if (eventWidget == nullptr) {
      return QPoint(-1, -1);
    }

    return view->viewport()->mapFromGlobal(
        eventWidget->mapToGlobal(event->position().toPoint()));
  }

  void setActiveView(QAbstractItemView* activeView)
  {
    if (m_activeView == activeView) {
      return;
    }

    QPointer<QAbstractItemView> previousView = m_activeView;
    m_activeView = activeView;
    updateView(previousView, false);
    updateView(m_activeView, true);
  }

  static void updateView(QAbstractItemView* view, bool active)
  {
    if (view == nullptr || isPopupView(view)) {
      return;
    }

    // Update the view palette directly. Re-polishing a view when focus moves
    // can invalidate Qt's item-view internals while switching between lists.
    // The per-view palette keeps selection local and preserves each row brush.
    const QColor highlight = active ? UserTheme::recolor(QColor(75, 146, 198, 82))
                                    : QColor(0, 0, 0, 0);
    QPalette palette = view->palette();
    for (QPalette::ColorGroup group :
         {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
      palette.setColor(group, QPalette::Highlight, highlight);
      palette.setColor(group, QPalette::HighlightedText,
                       palette.color(group, QPalette::Text));
    }
    view->setPalette(palette);
    view->viewport()->setPalette(palette);
    view->viewport()->update();
  }

  static void updateAllItemViews(QWidget* window)
  {
    if (window == nullptr) {
      return;
    }

    QList<QWidget*> widgets = window->findChildren<QWidget*>();
    widgets.prepend(window);
    for (QWidget* widget : widgets) {
      if (auto* view = qobject_cast<QAbstractItemView*>(widget);
          view != nullptr && !isPopupView(view)) {
        updateView(view, false);
      }
    }
  }

  QPointer<QAbstractItemView> m_activeView;
  QPointer<QAbstractItemView> m_dragView;
  bool m_dragSawItem       = false;
  bool m_dragMoved         = false;
  bool m_installed         = false;
};

void installItemViewSelectionHighlightFilter(QWidget* window)
{
  static auto* filter = new ItemViewSelectionHighlightFilter(qApp);
  static bool signalsConnected = false;
  if (qApp != nullptr) {
    filter->installForWindow(window);
    if (!signalsConnected) {
      QObject::connect(qApp, &QGuiApplication::applicationStateChanged, filter,
                       [](Qt::ApplicationState state) {
                         if (state != Qt::ApplicationActive) {
                           filter->clearActiveView();
                         }
                       });
      signalsConnected = true;
    }
  }
}

}  // namespace

// style proxy that changes the appearance of drop indicators
//
class ProxyStyle : public QProxyStyle
{
public:
  ProxyStyle(QStyle* baseStyle = 0) : QProxyStyle(baseStyle) {}

  int styleHint(StyleHint hint, const QStyleOption* option = nullptr,
                const QWidget* widget = nullptr,
                QStyleHintReturn* returnData = nullptr) const override
  {
    // Let Windows 11 DWM round menus natively. Use the Qt region mask only
    // when the native small-radius popup treatment is unavailable.
    if (hint == SH_Menu_Mask) {
      return 0;
    }

    // Use a regular, control-anchored list popup for every combo box. Some
    // platform styles replace it with a scrolling menu and ignore
    // maxVisibleItems(), which can make the list jump or display only a few
    // rows with extra up/down scroll buttons.
    if (hint == SH_ComboBox_Popup) {
      return 0;
    }

    // Windows 11 only underlines access keys while Alt is held; Fluent
    // themes keep menus and buttons free of the underlines
    if (hint == SH_UnderlineShortcut) {
      return 0;
    }

    return QProxyStyle::styleHint(hint, option, widget, returnData);
  }

  QIcon standardIcon(StandardPixmap standardIcon, const QStyleOption* option,
                     const QWidget* widget) const override
  {
    switch (standardIcon) {
    case SP_MessageBoxInformation:
    case SP_MessageBoxQuestion:
      return FluentIcons::glyph(standardIcon == SP_MessageBoxQuestion ? 0xE897 : 0xE946,
                                FluentIcons::Tone::Accent);
    case SP_MessageBoxWarning:
      return FluentIcons::glyph(0xE7BA, FluentIcons::Tone::Caution);
    case SP_MessageBoxCritical:
      return FluentIcons::glyph(0xEA39, FluentIcons::Tone::Critical);
    default:
      break;
    }

    return QProxyStyle::standardIcon(standardIcon, option, widget);
  }

  void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                     QPainter* painter, const QWidget* widget) const override
  {
    if (element == QStyle::PE_IndicatorItemViewItemDrop) {

      // 0. Fix a bug that made the drop indicator sometimes appear on top
      // of the mod list when selecting a mod.
      if (option->rect.height() == 0 && option->rect.bottomRight() == QPoint(-1, -1)) {
        return;
      }

      // 1. full-width drop indicator
      QRect rect(option->rect);
      if (auto* view = qobject_cast<const QTreeView*>(widget)) {
        rect.setLeft(view->indentation());
        rect.setRight(widget->width());
      }

      // 2. stylish drop indicator
      painter->setRenderHint(QPainter::Antialiasing, true);

      QColor col(option->palette.windowText().color());
      QPen pen(col);
      pen.setWidth(2);
      col.setAlpha(50);

      painter->setPen(pen);
      painter->setBrush(QBrush(col));
      if (rect.height() == 0) {
        QPoint tri[3] = {rect.topLeft(), rect.topLeft() + QPoint(-5, 5),
                         rect.topLeft() + QPoint(-5, -5)};
        painter->drawPolygon(tri, 3);
        painter->drawLine(rect.topLeft(), rect.topRight());
      } else {
        painter->drawRoundedRect(rect, 5, 5);
      }
    } else {
      QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
  }
};

// This adds the `dlls` directory to the path so the dlls can be found. How
// MO is able to find dlls in there is a bit convoluted:
//
// Dependencies on DLLs can be baked into an executable by passing a
// `manifestdependency` option to the linker. This can be done on the command
// line or with a pragma. Typically, the dependency will not be a hardcoded
// filename, but an assembly name, such as Microsoft.Windows.Common-Controls.
//
// When Windows loads the exe, it will look for this assembly in a variety of
// places, such as in the WinSxS folder, but also in the program's folder. It
// will look for `assemblyname.dll` or `assemblyname/assemblyname.dll` and try
// to load that.
//
// If these files don't exist, then the loader gets creative and looks for
// `assemblyname.manifest` and `assemblyname/assemblyname.manifest`. A manifest
// file is just an XML file that can contain a list of DLLs to load for this
// assembly.
//
// In MO's case, there's a `pragma` at the beginning of this file which adds
// `dlls` as an "assembly" dependency. This is a bit of a hack to just force
// the loader to eventually find `dlls/dlls.manifest`, which contains the list
// of all the DLLs MO requires to load.
//
// This file was handwritten in `modorganizer/src/dlls.manifest.qt5` and
// is copied and renamed in CMakeLists.txt into `bin/dlls/dlls.manifest`. Note
// that the useless and incorrect .qt5 extension is removed.
//
void addDllsToPath()
{
  const auto dllsPath =
      QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/dlls");

  QCoreApplication::setLibraryPaths(QStringList(dllsPath) +
                                    QCoreApplication::libraryPaths());

  env::prependToPath(dllsPath);
}

#ifdef Q_OS_WIN
namespace
{
// MO2 Revamped: a game's fullscreen mode lowers the screen's resolution and
// leaves the other windows as large as they were. What MO2 draws meanwhile
// leaves its window cut to the smaller screen, and it stays so when the screen
// comes back: drawing it again doesn't help, only a new size does. So after the
// display changes each window is made one pixel taller and put back, right away
// and once more when the driver has settled
class DisplayChangeRepaint : public QObject, public QAbstractNativeEventFilter
{
public:
  explicit DisplayChangeRepaint(QObject* parent) : QObject(parent)
  {
    // every window is told of the change: the timers make one pass of it
    for (QTimer* timer : {&m_soon, &m_settled}) {
      timer->setSingleShot(true);
      connect(timer, &QTimer::timeout, this, &DisplayChangeRepaint::resizeWindows);
    }
    m_soon.setInterval(0);
    m_settled.setInterval(1500);
  }

  // Wine can deliver window state, monitor and size changes out of order.
  // Let the compositor finish, then reconcile only the affected main window.
  bool eventFilter(QObject* object, QEvent* event) override
  {
    switch (event->type()) {
    case QEvent::WindowStateChange:
    case QEvent::ScreenChangeInternal:
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::Show:
      if (auto* w = qobject_cast<QMainWindow*>(object); w && w->isWindow()) {
        m_window = w;
        m_sync.start(180);
      }
      break;
    default:
      break;
    }
    return false;
  }

  void watchWineWindows()
  {
    m_sync.setSingleShot(true);
    connect(&m_sync, &QTimer::timeout, this, [this] {
      auto* w = m_window.data();
      if (!w || !w->isVisible() || w->isMinimized() || !w->windowHandle()) {
        return;
      }
      RECT rect{};
      const HWND hwnd = reinterpret_cast<HWND>(w->winId());
      if (!GetClientRect(hwnd, &rect) || rect.right <= 0 || rect.bottom <= 0) {
        return;
      }
      const QSize client = QSize(rect.right, rect.bottom) / w->devicePixelRatioF();
      if (qAbs(client.width() - w->width()) > 1 ||
           qAbs(client.height() - w->height()) > 1) {
        // Replay the actual client extent without moving the native window
        // or overwriting its normal geometry when it is maximized.
        SendMessageW(hwnd, WM_SIZE, IsZoomed(hwnd) ? SIZE_MAXIMIZED : SIZE_RESTORED,
                     MAKELPARAM(rect.right, rect.bottom));
      }
      if (auto* layout = w->layout()) {
        layout->invalidate();
        layout->activate();
      }
      w->update();
    });
    qApp->installEventFilter(this);
  }

  bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override
  {
    const auto* msg = static_cast<const MSG*>(message);
    if (msg != nullptr && msg->message == WM_DISPLAYCHANGE) {
      m_soon.start();
      m_settled.start();
    }
    return false;
  }

private:
  static void resizeWindows()
  {
    for (QWidget* window : QApplication::topLevelWidgets()) {
      // a minimized window gets its surface when it comes back
      if (!window->isVisible() || window->isMinimized() ||
          !window->testAttribute(Qt::WA_WState_Created)) {
        continue;
      }
      const HWND handle = reinterpret_cast<HWND>(window->winId());
      RECT r{};
      MONITORINFO screen{};
      screen.cbSize = sizeof(screen);
      if (!::GetWindowRect(handle, &r) ||
          !::GetMonitorInfoW(::MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST),
                             &screen)) {
        continue;  // cov-exclude: a shown window has a rectangle and a screen
      }
      const int width  = r.right - r.left;
      const int height = r.bottom - r.top;
      // only a window whose size suits the screen as it is now. While a game
      // has the screen at another size, a maximized window made smaller or
      // larger here would keep that size; it gets its turn when the screen is
      // back. The 64 pixels are the frame a maximized window hides off screen
      if (width > screen.rcMonitor.right - screen.rcMonitor.left + 64 ||
          height > screen.rcMonitor.bottom - screen.rcMonitor.top + 64 ||
          (::IsZoomed(handle) &&
           (width < screen.rcWork.right - screen.rcWork.left ||
            height < screen.rcWork.bottom - screen.rcWork.top))) {
        continue;
      }
      // a maximized or snapped window stays so
      constexpr UINT flags =
          SWP_NOMOVE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE;
      ::SetWindowPos(handle, nullptr, 0, 0, width, height + 1, flags);
      ::SetWindowPos(handle, nullptr, 0, 0, width, height, flags);
    }
  }

  QPointer<QMainWindow> m_window;
  QTimer m_sync;
  QTimer m_soon;
  QTimer m_settled;
};
}  // namespace
#endif

MOApplication::MOApplication(int& argc, char** argv) : QApplication(argc, argv)
{
  TimeThis tt("MOApplication()");

#ifdef Q_OS_WIN
  auto* repaint = new DisplayChangeRepaint(this);
  installNativeEventFilter(repaint);
  if (mo2r::wine::nativeWine()) {
    repaint->watchWineWindows();
  }
#endif

  qputenv("QML_DISABLE_DISK_CACHE", "true");

  // the MO2 Revamped release, for the plugins (About, diagnostic report): the
  // file version they could read is the MO2 base's, 2.5.2
  setProperty("revampedVersion",
              mo2r::wine::reportVersion(SelfUpdater::revampedVersionString()));
  // the commit it was built from, for the bug report
  setProperty("revampedBuild", QString::fromLatin1(GITID));

  // every window gets the icon with its drawn small sizes; scaling the large
  // logo down would shrink its "M2" into a smudge at 16 px
  setWindowIcon(QIcon(QStringLiteral(":/MO/gui/app_icon_sizes")));

  connect(&m_styleWatcher, &QFileSystemWatcher::fileChanged, [&](auto&& file) {
    log::debug("style file '{}' changed, reloading", file);
    // a user theme is two files (it and the built-in theme under it): either
    // one reloads the whole theme. An editor that saves by replacing the file
    // drops it from the watch, so it's watched again
    if (QFile::exists(file) && !m_styleWatcher.files().contains(file)) {
      m_styleWatcher.addPath(file);
    }
    const QString applied =
        m_appliedStyleFile.isEmpty()
            ? QString()
            : applicationDirPath() + "/" +
                  MOBase::ToQString(AppConfig::stylesheetsPath()) + "/" +
                  m_appliedStyleFile;
    updateStyle(!applied.isEmpty() && QFile::exists(applied) ? applied : file);
  });

  m_defaultStyle = "windowsvista";
  updateStyle(m_defaultStyle);
  addDllsToPath();
  if (mo2r::wine::nativeWine()) {
    // Keep this plugin outside the normal TLS search path on Windows.
    const QString path = applicationDirPath() + "/dlls/wine";
    if (QFileInfo::exists(path + "/tls/qopensslbackend.dll")) {
      addLibraryPath(path);
      if (!QSslSocket::setActiveBackend(QStringLiteral("openssl")) ||
          !QSslSocket::supportsSsl()) {
        log::warn("Wine TLS: OpenSSL unavailable, falling back to Schannel");
        QSslSocket::setActiveBackend(QStringLiteral("schannel"));
      }
    }
  }

  // from MO2 f80ad04 (#2379)
  // When MO2 is launched by nxmhandler, CWD is set to `C:\Windows\System32`.
  // QtWebEngineProcess crashes if CWD is not set to the application directory.
  // Relative paths given to the `run` command are resolved against the original
  // directory, see commandline.cpp.
  QDir::setCurrent(QCoreApplication::applicationDirPath());
}

OrganizerCore& MOApplication::core()
{
  return *m_core;
}

void MOApplication::firstTimeSetup(MOMultiProcess& multiProcess)
{
  // Instance selection and the creation wizard are shown before an instance's
  // own settings are available. Use the bundled Revamped default for those
  // startup dialogs; setup() will apply the selected instance's saved theme.
  setStyleFile(Settings::defaultInterfaceStyleName());

  connect(
      &multiProcess, &MOMultiProcess::messageSent, this,
      [this](auto&& s) {
        externalMessage(s);
      },
      Qt::QueuedConnection);
}

int MOApplication::setup(MOMultiProcess& multiProcess, bool forceSelect)
{
  TimeThis tt("MOApplication setup()");
  setStartupDiagnosticPhase("application.setup.resolve_instance");
  writeStartupDiagnosticEvent("application.setup.resolve_instance.begin");

  // makes plugin data path available to plugins, see
  // IOrganizer::getPluginDataPath()
  MOBase::details::setPluginDataPath(OrganizerCore::pluginDataPath());

  // the instance dialogs below run before any instance settings are loaded;
  // show them in the language that was last chosen, or on a first start in
  // the Windows language
  QString language = GlobalSettings::language();
  if (language.isEmpty()) {
    language = GlobalSettings::systemLanguage();
  }
  InstallLanguageTranslators(language);

  // figuring out the current instance
  m_instance = getCurrentInstance(forceSelect);
  if (!RestartExecutable().isEmpty()) {
    // an isolated copy was created from the startup dialogs and starts in
    // place of this process, see main()
    writeStartupDiagnosticEvent("application.setup.hand_off");
    m_instance = {};
    return RestartExitCode;
  }
  if (!m_instance) {
    writeStartupDiagnosticEvent("application.setup.no_instance_selected");
    // Cancelling the first-run wizard is a normal desktop exit. A nonzero
    // status here makes Proton report a failed launch after the user closes it.
    if (!mo2r::wine::linuxVersion().isEmpty() && arguments().size() == 1) {
      return mo2r::wine::instanceCancelled;
    }
    return 1;
  }
  writeStartupDiagnosticEvent("application.setup.instance_selected");

  // first time the data path is available, set the global property and log
  // directory, then log a bunch of debug stuff
  const QString dataPath = m_instance->directory();
  setProperty("dataPath", dataPath);

  setStartupDiagnosticPhase("application.setup.log_directory");
  if (!setLogDirectory(dataPath)) {
    writeStartupDiagnosticEvent("application.setup.log_directory.failed");
    reportError(tr("Failed to create log folder."));
    InstanceManager::singleton().clearCurrentInstance();
    return 1;
  }
  writeStartupDiagnosticEvent("application.setup.log_directory.ready");

  log::debug("startup arguments processed");

  log::info("starting Mod Organizer version {} revision {} in {}, usvfs: {}",
            createVersionInfo().displayString(3), GITID,
            QCoreApplication::applicationDirPath(), MOShared::getUsvfsVersionString());

  if (multiProcess.secondary()) {
    log::debug("another instance of MO is running but --multiple was given");
  }

  log::info("data path: {}", m_instance->directory());
  log::info("working directory: {}", QDir::currentPath());

  tt.start("MOApplication::doOneRun() settings");

  // deleting old files, only for the main instance
  if (!multiProcess.secondary()) {
    purgeOldFiles();
  }

  // loading settings
  setStartupDiagnosticPhase("application.setup.settings");
  writeStartupDiagnosticEvent("application.setup.settings.begin");
  m_settings.reset(new Settings(m_instance->iniPath(), true));
  // the instance's own language, before the organizer names anything: the
  // "DLC:" and "Creation Club:" rows are named once, when the mod list is
  // read, and kept the global language's words when the instance had another
  {
    const QString instanceLanguage = m_settings->interface().language();
    if (instanceLanguage != language) {
      InstallLanguageTranslators(instanceLanguage);
    }
  }
  const QString configuredStyle =
      m_settings->interface().styleName().value_or(QString());
  QString selectedStyle;
  if (configuredStyle.compare("Light.qss", Qt::CaseInsensitive) == 0) {
    selectedStyle = "Light.qss";
  } else if (configuredStyle.compare("classic-refined-light.qss", Qt::CaseInsensitive) == 0) {
    // the classic themes were retired; their users get the same shade
    selectedStyle = "Light.qss";
  } else if (configuredStyle.compare("dark.qss", Qt::CaseInsensitive) == 0) {
    selectedStyle = "dark.qss";
  } else {
    selectedStyle = Settings::defaultInterfaceStyleName();
  }

  const QString stylesheetsPath =
      QDir(applicationDirPath())
          .filePath(ToQString(AppConfig::stylesheetsPath()));
  // a theme of the user's own in the stylesheets folder, on top of Light or Dark
  // (the retired classic themes still map to Light above)
  if (const auto userTheme =
          configuredStyle.startsWith("classic-refined", Qt::CaseInsensitive)
              ? std::nullopt
              : UserTheme::load(stylesheetsPath, configuredStyle);
      userTheme && QFile::exists(QDir(stylesheetsPath).filePath(
                       UserTheme::baseFileName(userTheme->dark)))) {
    selectedStyle = configuredStyle;
  }
  const auto stylePath = [&stylesheetsPath](const QString& fileName) {
    return QDir(stylesheetsPath).filePath(fileName);
  };
  if (!QFile::exists(stylePath(selectedStyle))) {
    selectedStyle = selectedStyle == "Light.qss" ? "dark.qss" : "Light.qss";
  }

  if (QFile::exists(stylePath(selectedStyle))) {
    if (configuredStyle != selectedStyle) {
      m_settings->interface().setStyleName(selectedStyle);
      log::info("normalized interface style '{}' to Revamped theme '{}'",
                configuredStyle.isEmpty() ? QStringLiteral("<unset>")
                                          : configuredStyle,
                selectedStyle);
    }
    // what comes before the main window (a plugin's error, a shortcut's lock
    // window) already uses this instance's theme
    setStyleFile(selectedStyle);
  } else {
    log::error("Revamped Light and Dark stylesheets are missing from '{}'",
               stylesheetsPath);
  }
  log::getDefault().setLevel(m_settings->diagnostics().logLevel());
  log::debug("using ini at '{}'", m_settings->filename());
  // read by plugins before they add executables or hook a launch
  setProperty("revampedDeveloperMode", GlobalSettings::developerMode());
  // MO2 Revamped: Tester mode (testerevents.h); the plugin turns it on and off
  // through revampedTesterMode and reads the events from revampedTesterDir
  TesterEvents::setDirectory(QDir(GlobalSettings::directory()).filePath("Tester"));
  TesterEvents::setActive(GlobalSettings::testerMode());
  setProperty("revampedTesterDir", TesterEvents::directory());
  setProperty("revampedTesterMode", GlobalSettings::testerMode());
  TesterUiTrace::install();

  OrganizerCore::setGlobalCoreDumpType(m_settings->diagnostics().coreDumpType());
  writeStartupDiagnosticEvent("application.setup.settings.ready");

  tt.start("MOApplication::doOneRun() log and checks");

  // logging and checking
  setStartupDiagnosticPhase("application.setup.environment_checks");
  env::Environment env;
  env.dump(*m_settings);
  m_settings->dump();
  sanity::checkEnvironment(env);

  m_modules = std::move(env.onModuleLoaded(qApp, [](auto&& m) {
    if (m.interesting()) {
      log::debug("loaded module {}", m.toString());
    }

    sanity::checkIncompatibleModule(m);
  }));

  if (mo2r::wine::nativeWine()) {
    log::info("Wine TLS: {} ({})", QSslSocket::activeBackend(),
              QSslSocket::sslLibraryVersionString());
  }
  auto sslBuildVersion = QSslSocket::sslLibraryBuildVersionString();
  auto sslVersion      = QSslSocket::sslLibraryVersionString();
  log::debug("SSL Build Version: {}, SSL Runtime Version {}", sslBuildVersion,
             sslVersion);

  // nexus interface
  setStartupDiagnosticPhase("application.setup.nexus");
  tt.start("MOApplication::doOneRun() NexusInterface");
  log::debug("initializing nexus interface");
  m_nexus.reset(new NexusInterface(m_settings.get()));

  // organizer core
  setStartupDiagnosticPhase("application.setup.organizer_core");
  tt.start("MOApplication::doOneRun() OrganizerCore");
  log::debug("initializing core");

  m_core.reset(new OrganizerCore(*m_settings));
  if (!m_core->bootstrap()) {
    writeStartupDiagnosticEvent("application.setup.organizer_core.bootstrap_failed");
    reportError(tr("Failed to set up data paths."));
    InstanceManager::singleton().clearCurrentInstance();
    return 1;
  }
  writeStartupDiagnosticEvent("application.setup.organizer_core.ready");

  // plugins
  setStartupDiagnosticPhase("application.setup.plugins");
  tt.start("MOApplication::doOneRun() plugins");
  log::debug("initializing plugins");

  // MO2 Revamped: the instance's game, so that plugins can skip the code of
  // other games while they load (basic_games imports only this game's module)
  setProperty("revampedInstanceGame", m_settings->game().name().value_or(QString()));

  m_plugins = std::make_unique<PluginContainer>(m_core.get());
  m_plugins->loadPlugins();
  writeStartupDiagnosticEvent("application.setup.plugins.loaded");

  // instance
  setStartupDiagnosticPhase("application.setup.instance_loop");
  if (auto r = setupInstanceLoop(*m_instance, *m_plugins)) {
    writeStartupDiagnosticEvent("application.setup.instance_loop.exit");
    return *r;
  }
  writeStartupDiagnosticEvent("application.setup.instance_loop.complete");
  if (mo2r::wine::nativeWine()) {
    auto* game = m_instance->gamePlugin();
    QString error;
    const auto result = mo2r::wine::selectPrefix(
        game->steamAPPId(), game->gameShortName(), m_instance->gameDirectory(),
        m_instance->commandLineIdentifier(),
        m_instance->isPortable() ? QString() : InstanceManager::singleton().globalInstancesRootPath(),
        error);
    if (result == mo2r::wine::Transfer::Started) {
      log::info("Proton prefix confirmed for Steam AppID {}", game->steamAPPId());
      return mo2r::wine::prefixTransferred;
    }
    if (result == mo2r::wine::Transfer::Failed) {
      reportError(tr("Could not switch Proton prefix. %1\n"
                     "Start MO2 in the game's prefix or set MO2R_AUTO_PREFIX=0.").arg(error));
      return 1;
    }
  }

  if (m_instance->isPortable()) {
    log::debug("this is a portable instance");
  }

  tt.start("MOApplication::doOneRun() OrganizerCore setup");

  sanity::checkPaths(*m_instance->gamePlugin(), *m_settings);

  // setting up organizer core
  setStartupDiagnosticPhase("application.setup.game_plugin");
  m_core->setManagedGame(m_instance->gamePlugin());
  m_core->createDefaultProfile();
  writeStartupDiagnosticEvent("application.setup.game_plugin.ready");

  if (TesterEvents::active()) {
    const auto* game = m_instance->gamePlugin();
    TesterEvents::setGame(game->gameShortName());
    const QString variant = m_settings->game().edition().value_or("");
    TesterEvents::record(QStringLiteral("instance.open"), TesterEvents::Result::Ok,
                         QStringLiteral("%1 %2%3, %4 instance")
                             .arg(game->gameName(), game->gameVersion(),
                                  variant.isEmpty() ? QString() : ", " + variant,
                                  m_instance->isPortable() ? "portable" : "global"));
  } else {
    TesterEvents::setGame(m_instance->gamePlugin()->gameShortName());
  }

  log::info("using game plugin '{}' ('{}', variant {}, steam id '{}') at {}",
            m_instance->gamePlugin()->gameName(),
            m_instance->gamePlugin()->gameShortName(),
            (m_settings->game().edition().value_or("").isEmpty()
                 ? "(none)"
                 : *m_settings->game().edition()),
            m_instance->gamePlugin()->steamAPPId(),
            m_instance->gamePlugin()->gameDirectory().absolutePath());

  CategoryFactory::instance().loadCategories();
  setStartupDiagnosticPhase("application.setup.populate_ui_data");
  m_core->updateExecutablesList();
  m_core->updateModInfoFromDisc();
  m_core->setCurrentProfile(m_instance->profileName());
  setStartupDiagnosticPhase("application.setup.complete");
  writeStartupDiagnosticEvent("application.setup.complete");

  return 0;
}

int MOApplication::run(MOMultiProcess& multiProcess)
{
  setStartupDiagnosticPhase("application.run.begin");
  writeStartupDiagnosticEvent("application.run.begin");
  // checking command line
  TimeThis tt("MOApplication::run()");

  // show splash
  setStartupDiagnosticPhase("application.run.splash");
  tt.start("MOApplication::doOneRun() splash");

  MOSplash splash(*m_settings, m_instance->directory(), m_instance->gamePlugin());
  writeStartupDiagnosticEvent("application.run.splash.ready");

  tt.start("MOApplication::doOneRun() finishing");

  // start an api check
  setStartupDiagnosticPhase("application.run.nexus_api_check");
  // MO2 Revamped: the Nexus sign-in (OAuth) when there is one, else the API key
  m_nexus->getAccessManager()->startStoredCheck();

  // tutorials
  setStartupDiagnosticPhase("application.run.tutorials");
  log::debug("initializing tutorials");
  TutorialManager::init(qApp->applicationDirPath() + "/" +
                            QString::fromStdWString(AppConfig::tutorialsPath()) + "/",
                        m_core.get());
  writeStartupDiagnosticEvent("application.run.tutorials.ready");

  // styling
  setStartupDiagnosticPhase("application.run.style");
  // setup() has normally applied this theme already; no window can be missing
  // it, the style sheet is application-wide
  const QString runStyle = m_settings->interface().styleName().value_or("");
  const bool styleApplied = !styleSheet().isEmpty() && m_appliedStyleFile == runStyle;
  if (!styleApplied && !setStyleFile(runStyle)) {
    // disable invalid stylesheet
    m_settings->interface().setStyleName("");  // cov-exclude: setStyleFile() always returns true
  }

  int res = 1;

  {
    setStartupDiagnosticPhase("application.run.main_window.construct");
    writeStartupDiagnosticEvent("application.run.main_window.construct.begin");
    tt.start("MOApplication::doOneRun() MainWindow setup");
    MainWindow mainWindow(*m_settings, *m_core, *m_plugins);
    writeStartupDiagnosticEvent("application.run.main_window.construct.complete");

    // the nexus interface can show dialogs, make sure they're parented to the
    // main window
    setStartupDiagnosticPhase("application.run.main_window.prepare");
    m_nexus->getAccessManager()->setTopLevelWidget(&mainWindow);

    connect(
        &mainWindow, &MainWindow::styleChanged, this,
        [this](auto&& file) {
          setStyleFile(file);
        },
        Qt::QueuedConnection);

    auto& interfaceSettings = m_settings->interface();
    if (!interfaceSettings.themeChoicePromptCompleted()) {
      // the splash stays on top of everything: it goes once the question is
      // on screen (closed before, MO2 would have no window in front and the
      // question could open behind another program)
      QTimer::singleShot(0, this, [&splash] {
        splash.close();
      });
      const QString currentTheme = interfaceSettings.styleName().value_or(
          Settings::defaultInterfaceStyleName());

      using FluentChoices::Theme;
      // OLED Black is dark.qss with a setting of its own
      const bool currentOled = interfaceSettings.oledBackground() &&
                               currentTheme.compare(UserTheme::baseFileName(true),
                                                    Qt::CaseInsensitive) == 0;
      const Theme currentChoice = currentTheme == "Light.qss" ? Theme::Light
                                  : currentOled               ? Theme::OledBlack
                                                              : Theme::Dark;
      const auto selectedChoice = FluentChoices::chooseTheme(
          &mainWindow, tr("MO2 Revamped"), tr("Choose a theme for this instance."),
          tr("You can change it later in Settings > Appearance."), tr("Light"), tr("Dark"),
          QCoreApplication::translate("QObject", "OLED Black"), tr("Use this theme"),
          currentChoice);
      const QString selectedTheme =
          !selectedChoice                   ? currentTheme
          : *selectedChoice == Theme::Light ? QStringLiteral("Light.qss")
                                            : QStringLiteral("dark.qss");
      const bool selectedOled =
          selectedChoice ? *selectedChoice == Theme::OledBlack : currentOled;

      if (selectedTheme != currentTheme || selectedOled != currentOled) {
        interfaceSettings.setStyleName(selectedTheme);
        interfaceSettings.setOledBackground(selectedOled);
        setStyleFile(selectedTheme);
      }

      interfaceSettings.setThemeChoicePromptCompleted(true);
      if (m_settings->sync() != QSettings::NoError) {
        log::warn("failed to save the initial Revamped theme choice");
      }
    }

    log::debug("displaying main window");
    setStartupDiagnosticPhase("application.run.main_window.show");
    installItemViewSelectionHighlightFilter(&mainWindow);
    keepNativeTitleBarTheme(&mainWindow, [this] {
      return m_settings->interface().styleName().value_or(QString());
    });
    // the backdrop is there for the first frame: the window's surfaces are
    // already transparent, and dialogs can open from its first show
    applyNativeTitleBarTheme(
        &mainWindow, m_settings->interface().styleName().value_or(QString()));
    mainWindow.show();
    mainWindow.activateWindow();
    applyNativeTitleBarTheme(
        &mainWindow, m_settings->interface().styleName().value_or(QString()));
    splash.close();
    writeStartupDiagnosticEvent("application.run.main_window.visible");

    tt.stop();

    // links that came before there was an instance to take them
    if (!m_waitingLinks.isEmpty()) {
      QTimer::singleShot(0, this, [this] {
        const QStringList links = std::exchange(m_waitingLinks, {});
        for (const QString& link : links) {
          externalMessage(link);
        }
      });
    }

    setStartupDiagnosticPhase("application.run.event_loop");
    writeStartupDiagnosticEvent("application.run.event_loop.begin");
    res = exec();
    log::debug("exit: event loop ended");
    setStartupDiagnosticPhase("application.run.shutdown");
    writeStartupDiagnosticEvent("application.run.event_loop.returned");
    mainWindow.close();

    // main window is about to be destroyed
    m_nexus->getAccessManager()->setTopLevelWidget(nullptr);
  }
  log::debug("exit: main window closed");

  // reset geometry if the flag was set from the settings dialog
  m_settings->geometry().resetIfNeeded();

  setStartupDiagnosticPhase("application.run.complete");
  writeStartupDiagnosticEvent("application.run.complete");
  return res;
}

void MOApplication::externalMessage(const QString& message)
{
  // IPC is a small data protocol, never a command line or executable shortcut.
  if (!m_core) {
    if (Revamped::downloadLink(message)) m_waitingLinks.append(message);
    return;
  }
  if (message == QStringLiteral("refresh")) {
    m_core->refresh();
  } else if (Revamped::downloadLink(message)) {
    m_core->downloadRequestedNXM(message);
  }
}

std::unique_ptr<Instance> MOApplication::getCurrentInstance(bool forceSelect)
{
  auto& m              = InstanceManager::singleton();
  auto currentInstance = m.currentInstance();

  if (forceSelect || !currentInstance) {
    // clear any overrides that might have been given on the command line
    m.clearOverrides();
    currentInstance = selectInstance();
  } else {
    if (!QDir(currentInstance->directory()).exists()) {
      // the previously used instance doesn't exist anymore

      // clear any overrides that might have been given on the command line
      m.clearOverrides();

      if (m.hasAnyInstances()) {
        reportError(QObject::tr("The instance folder %1 isn't there anymore. Choose "
                                "another instance.")
                        .arg(QDir::toNativeSeparators(currentInstance->directory())));
      } else {
        reportError(
            QObject::tr("The instance folder %1 isn't there anymore. Create an instance to "
                        "continue.")
                .arg(QDir::toNativeSeparators(currentInstance->directory())));
      }

      currentInstance = selectInstance();
    }
  }

  // MO2 Revamped: Nexus links that came while no instance was chosen would
  // go with MO2 closing; the user is told they weren't opened
  if (!currentInstance && !m_waitingLinks.isEmpty()) {
    log::warn("{} Nexus links weren't opened: no instance was chosen",
              m_waitingLinks.size());
    reportError(QObject::tr("No instance was chosen, so the %n Nexus link(s) that came "
                            "meanwhile weren't opened. Open them again from the browser.",
                            nullptr, static_cast<int>(m_waitingLinks.size())));
    m_waitingLinks.clear();
  }

  return currentInstance;
}

std::optional<int> MOApplication::setupInstanceLoop(Instance& currentInstance,
                                                    PluginContainer& pc)
{
  for (;;) {
    const auto setupResult = setupInstance(currentInstance, pc);

    if (setupResult == SetupInstanceResults::Okay) {
      return {};
    } else if (setupResult == SetupInstanceResults::TryAgain) {
      continue;
    } else if (setupResult == SetupInstanceResults::SelectAnother) {
      InstanceManager::singleton().clearCurrentInstance();
      return ReselectExitCode;
    } else {
      return 1;
    }
  }
}

void MOApplication::purgeOldFiles()
{
  // Keep only the newest five usvfs logs. Avoid shellDelete here: its Windows
  // error UI can block startup when an older log is locked or access is denied.
  const QString logDirectory =
      qApp->property("dataPath").toString() + "/" +
      QString::fromStdWString(AppConfig::logPath());
  const QFileInfoList usvfsLogs =
      QDir(logDirectory).entryInfoList(QStringList{"usvfs*.log"}, QDir::Files,
                                       QDir::Name);
  const int excessLogs =
      usvfsLogs.size() > 5 ? static_cast<int>(usvfsLogs.size() - 5) : 0;
  for (int i = 0; i < excessLogs; ++i) {
    QFile oldLog(usvfsLogs.at(i).absoluteFilePath());
    if (!oldLog.remove()) {
      log::warn("failed to remove old usvfs log '{}': {}", oldLog.fileName(),
                oldLog.errorString());
    }
  }
}

void MOApplication::resetForRestart()
{
  LogModel::instance().clear();
  ResetExitFlag();

  // make sure the log file isn't locked in case MO was restarted and
  // the previous instance gets deleted
  log::getDefault().setFile({});

  // clear instance and profile overrides
  InstanceManager::singleton().clearOverrides();

  m_core     = {};
  m_plugins  = {};
  m_nexus    = {};
  m_settings = {};
  m_instance = {};

  // MO2 Revamped: the instance picker that may come next loads every plugin;
  // with the last instance's game still set, its Python side took the other
  // games for stand-ins and the Elden Ring tools were skipped
  setProperty("revampedInstanceGame", QVariant());
}

namespace
{

std::optional<UserTheme::Theme> userThemeNamed(const QString& styleName);

QColor styleWindowBackgroundColor(const QString& styleName)
{
  // a user theme: the built-in theme's background in the theme's colors
  if (const auto theme = userThemeNamed(styleName)) {
    if (UserTheme::active()) {
      // the built-in theme's color comes back recolored
      return styleWindowBackgroundColor(UserTheme::baseFileName(theme->dark));
    }
    return {};
  }

  QFile stylesheet(styleName);
  if (!stylesheet.exists()) {
    const QString styleFile = QFileInfo(styleName).fileName();
    if (!styleFile.isEmpty()) {
      stylesheet.setFileName(
          QApplication::applicationDirPath() + "/" +
          MOBase::ToQString(AppConfig::stylesheetsPath()) + "/" + styleFile);
    }
  }

  if (stylesheet.exists() && stylesheet.open(QIODevice::ReadOnly | QIODevice::Text)) {
    const QString contents = QString::fromUtf8(stylesheet.readAll());
    const QRegularExpression widgetRule(
        QStringLiteral("(?:^|\\n)\\s*(?:QWidget|QMainWindow|QDialog)"
                       "[^\\{]*\\{([^}]*)\\}"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpression backgroundColor(
        QStringLiteral("background(?:-color)?\\s*:\\s*[^;]*?#"
                       "([0-9a-f]{6})\\b"),
        QRegularExpression::CaseInsensitiveOption);

    auto rule = widgetRule.globalMatch(contents);
    while (rule.hasNext()) {
      const auto match = rule.next();
      const auto colorMatch = backgroundColor.match(match.captured(1));
      if (colorMatch.hasMatch()) {
        const QColor color(QStringLiteral("#") + colorMatch.captured(1));
        if (color.isValid()) {
          // in the colors of the theme on top of it (OLED Black, a user
          // theme), the color itself otherwise
          return UserTheme::recolor(color);
        }
      }
    }
  }

  return {};
}

std::optional<UserTheme::Theme> userThemeNamed(const QString& styleName)
{
  const QString file = QFileInfo(styleName).fileName();
  return UserTheme::load(QApplication::applicationDirPath() + "/" +
                             MOBase::ToQString(AppConfig::stylesheetsPath()),
                         file);
}

bool stylePrefersDarkTitleBar(const QString& styleName)
{
  if (const auto theme = userThemeNamed(styleName)) {
    return theme->dark;
  }

  const QString styleId = QFileInfo(styleName).completeBaseName().toCaseFolded();
  if (styleId.contains("dark") || styleId.contains("dracula") ||
      styleId.contains("night") || styleId.contains("midnight") ||
      styleId.contains("nord") || styleId.contains("obsidian") ||
      styleId.contains("black")) {
    return true;
  }

  if (styleId.contains("light") || styleId.contains("paper") ||
      styleId.contains("parchment") || styleId.contains("white")) {
    return false;
  }

  const QColor background = styleWindowBackgroundColor(styleName);
  return background.isValid() && background.lightness() < 128;
}

#ifdef Q_OS_WIN
// Windows 11 Mica behind a translucent main window (see MainWindow). The
// stylesheet leaves the window surfaces transparent while the
// fluentMica property is set; cards stay opaque on top of it.
bool applyMica(QWidget* window)
{
  const HWND handle = reinterpret_cast<HWND>(window->winId());
  // OLED Black has no Mica: its backdrop would turn the black grey
  const bool mica = window->testAttribute(Qt::WA_TranslucentBackground) &&
                    !qApp->property("revampedOled").toBool();

  // DWMWA_SYSTEMBACKDROP_TYPE: 2 is DWMSBT_MAINWINDOW (Mica), 1 is none
  const int backdrop = mica ? 2 : 1;
  DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(38), &backdrop,
                        sizeof(backdrop));
  const MARGINS margins = mica ? MARGINS{-1, -1, -1, -1} : MARGINS{0, 0, 0, 0};
  DwmExtendFrameIntoClientArea(handle, &margins);

  if (window->property("fluentMica").toBool() != mica) {
    window->setProperty("fluentMica", mica);
    window->style()->unpolish(window);
    window->style()->polish(window);
    for (QWidget* child : window->findChildren<QWidget*>()) {
      child->style()->unpolish(child);
      child->style()->polish(child);
    }
    window->update();
  }
  return mica;
}
#endif

// OLED Black: the other windows (dialogs, tool windows) get a black caption
// and a dim frame, instead of Windows' grey dark caption; with the other
// themes Windows' own colors. The main window gets its colors below
void applyWindowCaptionColors(QWidget* window)
{
#ifdef Q_OS_WIN
  if (window == nullptr || qobject_cast<QMainWindow*>(window) != nullptr ||
      !window->testAttribute(Qt::WA_WState_Created) ||
      window->windowType() == Qt::Popup || window->windowType() == Qt::ToolTip ||
      window->windowFlags().testFlag(Qt::FramelessWindowHint) ||
      // the floating log matches its caption to its rows itself
      qobject_cast<QDockWidget*>(window) != nullptr) {
    return;
  }

  const bool oled = qApp->property("revampedOled").toBool();
  // DWMWA_COLOR_DEFAULT puts Windows' colors back after OLED Black
  const COLORREF caption = oled ? RGB(0x00, 0x00, 0x00) : static_cast<COLORREF>(0xFFFFFFFFu);
  const COLORREF frame   = oled ? RGB(0x26, 0x26, 0x26) : static_cast<COLORREF>(0xFFFFFFFFu);
  const COLORREF text    = oled ? RGB(0xE6, 0xE6, 0xE6) : static_cast<COLORREF>(0xFFFFFFFFu);
  const HWND handle      = reinterpret_cast<HWND>(window->winId());
  // DWMWA_CAPTION_COLOR, DWMWA_BORDER_COLOR, DWMWA_TEXT_COLOR
  DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(35), &caption,
                        sizeof(caption));
  DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(34), &frame,
                        sizeof(frame));
  DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(36), &text,
                        sizeof(text));
#else
  Q_UNUSED(window);
#endif
}

void applyNativeTitleBarTheme(QWidget* window, const QString& styleName)
{
#ifdef Q_OS_WIN
  if (window != nullptr && !qobject_cast<QMainWindow*>(window)) {
    applyWindowCaptionColors(window);
    return;
  }
  if (window == nullptr) {
    return;
  }

  const HWND handle = reinterpret_cast<HWND>(window->winId());
  const bool mica   = applyMica(window);
  const BOOL useDarkMode = stylePrefersDarkTitleBar(styleName) ? TRUE : FALSE;

  // Attribute 20 is supported on current Windows 11 builds; 19 is the
  // compatibility value used by earlier Windows 10 releases.
  const HRESULT result = DwmSetWindowAttribute(
      handle, static_cast<DWMWINDOWATTRIBUTE>(20), &useDarkMode,
      sizeof(useDarkMode));
  if (FAILED(result)) {
    // cov-exclude-begin: attribute 20 is only refused by Windows builds before 2004
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(19),
                          &useDarkMode, sizeof(useDarkMode));
    // cov-exclude-end
  }
  if (mica) {
    // Qt re-evaluates the frame mode when the repolish above is processed;
    // the Mica backdrop follows that mode, so restore ours afterwards.
    QTimer::singleShot(0, window, [handle, useDarkMode] {
      DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(20), &useDarkMode,
                            sizeof(useDarkMode));
      // the backdrop keeps its old colors until the frame is redrawn
      SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                       SWP_FRAMECHANGED);
    });
  }

  // Match the native caption to the background in the active Revamped QSS.
  // Windows 11 supports custom caption/text colors; older builds retain the
  // standard dark/light caption supplied above.
  const QColor background = styleWindowBackgroundColor(styleName);
  const COLORREF defaultColor = static_cast<COLORREF>(0xFFFFFFFFu);
  if (mica) {
    // DWMWA_COLOR_NONE lets the Mica backdrop show through the caption too
    const COLORREF noColor = static_cast<COLORREF>(0xFFFFFFFEu);
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(35), &noColor,
                          sizeof(noColor));
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(36),
                          &defaultColor, sizeof(defaultColor));
  } else if (background.isValid()) {
    const QColor text = background.lightness() < 128 ? QColor("#D3D3D3")
                                                     : QColor("#293847");
    const auto toColorRef = [](const QColor& color) {
      return static_cast<COLORREF>(color.red() | (color.green() << 8) |
                                   (color.blue() << 16));
    };
    const COLORREF captionColor = toColorRef(background);
    const COLORREF textColor    = toColorRef(text);
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(35),
                          &captionColor, sizeof(captionColor));
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(36),
                          &textColor, sizeof(textColor));
  } else {
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(35),
                          &defaultColor, sizeof(defaultColor));
    DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(36),
                          &defaultColor, sizeof(defaultColor));
  }
#else
  Q_UNUSED(window);
  Q_UNUSED(styleName);
#endif
}

// Qt can replace a window's native window while it is open (on Direct3D, for
// one, see FluentDialogs::keepRhiContentInside()). The new native window has
// none of the DWM attributes, so it is given the backdrop, frame and caption
// again
class NativeThemeKeeper : public QObject
{
public:
  NativeThemeKeeper(QWidget* window, std::function<QString()> styleName)
      : QObject(window), m_window(window), m_styleName(std::move(styleName))
  {
    window->installEventFilter(this);
  }

  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (watched == m_window && event->type() == QEvent::WinIdChange) {
      // after Qt has finished setting up the new native window
      QTimer::singleShot(0, m_window, [this] {
        if (m_window->testAttribute(Qt::WA_WState_Created)) {
          applyNativeTitleBarTheme(m_window, m_styleName());
        }
      });
    }
    return QObject::eventFilter(watched, event);
  }

private:
  QWidget* m_window;
  std::function<QString()> m_styleName;
};

void keepNativeTitleBarTheme(QWidget* window, std::function<QString()> styleName)
{
  new NativeThemeKeeper(window, std::move(styleName));
}

void applyNativeTitleBarThemeToVisibleMainWindows(const QString& styleName)
{
  for (QWidget* window : QApplication::topLevelWidgets()) {
    if (window->isVisible()) {
      applyNativeTitleBarTheme(window, styleName);
    }
  }
}

// Qt's own popup effects (a slow fade, the combo box roll-down) give way to the
// Fluent entrance in MOApplication::dispatch. This has to happen with the theme,
// not with the main window: the instance wizard and the instance manager open
// before it, and there Qt rolled a grabbed picture of a combo box list down and
// then showed the real list, which the Fluent entrance faded and slid in again.
void applyPopupEffects()
{
  QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
  QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
  QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);
}

}  // namespace

bool MOApplication::setStyleFile(const QString& styleName)
{
  // already applied: startup sets the default theme for the instance dialogs
  // and then the instance's own, usually the same 6,000-line sheet, and each
  // pass parses it again. Edits to the file still reload through the watcher
  // OLED Black is dark.qss with a setting of its own
  const bool oled = m_settings && m_settings->interface().oledBackground() &&
                    styleName.compare(UserTheme::baseFileName(true),
                                      Qt::CaseInsensitive) == 0;
  if (!styleName.isEmpty() && styleName == m_appliedStyleFile &&
      oled == m_appliedOled && !styleSheet().isEmpty()) {
    // an editor that saves by replacing the file drops it from the watch
    const QString watched = applicationDirPath() + "/" +
                            MOBase::ToQString(AppConfig::stylesheetsPath()) + "/" +
                            styleName;
    if (QFile::exists(watched) && !m_styleWatcher.files().contains(watched)) {
      m_styleWatcher.addPath(watched);
    }
    return true;
  }

  m_oledStyle = oled;

  // MO2 Revamped: the open windows keep showing the old theme until the new one
  // is in place everywhere, then it fades in, as when Windows changes its own.
  // Without this the cards and lists turned dark (or light) first, and the
  // window's backdrop, the command bar and the status bar over it a moment
  // later: Windows redraws the Mica backdrop in the new theme only after the
  // window has drawn itself
  FluentMotion::coverWindows();

  // remove all files from watch
  QStringList currentWatch = m_styleWatcher.files();
  if (currentWatch.count() != 0) {
    m_styleWatcher.removePaths(currentWatch);
  }
  // set new stylesheet or clear it
  if (styleName.length() != 0) {
    QString styleSheetName = applicationDirPath() + "/" +
                             MOBase::ToQString(AppConfig::stylesheetsPath()) + "/" +
                             styleName;
    if (QFile::exists(styleSheetName)) {
      m_styleWatcher.addPath(styleSheetName);
      // a user theme also reloads when the built-in theme under it changes
      if (const auto theme = UserTheme::load(QFileInfo(styleSheetName).absolutePath(),
                                             styleName)) {
        const QString base = QFileInfo(styleSheetName).absoluteDir().filePath(
            UserTheme::baseFileName(theme->dark));
        if (QFile::exists(base)) {
          m_styleWatcher.addPath(base);
        }
      }
      updateStyle(styleSheetName);
    } else {
      updateStyle(styleName);
    }
  } else {
    setStyle(new ProxyStyle(QStyleFactory::create(m_defaultStyle)));
    m_activeBaseStyle = m_defaultStyle;
    setStyleSheet("");
    // no style sheet: the system palette comes back, and the glyph inks
    // follow it rather than the theme that was active before
    setPalette(style()->standardPalette());
    setProperty("revampedDark", palette().color(QPalette::Window).lightness() < 128);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // the frame Qt gives the windows follows the palette now in use (the base
    // style's is light even on a dark Windows), see updateStyle()
    FluentMotion::whenRevealed([this, dark = property("revampedDark").toBool()] {
      styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    });
#endif
    // no user theme's colors either
    UserTheme::publishColors(nullptr);
    setProperty("revampedOled", false);
    UserTheme::notifyApplied();
  }
  FluentMotion::whenRevealed([styleName] {
    applyNativeTitleBarThemeToVisibleMainWindows(styleName);
  });
  // a change, not the theme of the start
  if (TesterEvents::active() && !m_appliedStyleFile.isEmpty()) {
    TesterEvents::record(QStringLiteral("theme.change"),
                         styleSheet().isEmpty() && !styleName.isEmpty()
                             ? TesterEvents::Result::Failed
                             : TesterEvents::Result::Ok,
                         styleName + (oled ? " (OLED black)" : ""));
  }
  m_appliedStyleFile = styleName;
  m_appliedOled      = oled;
  FluentMotion::uncoverWindows();
  return true;
}

bool MOApplication::event(QEvent* event)
{
  if (event->type() == QEvent::DynamicPropertyChange &&
      static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() ==
          "revampedDeveloperMode") {
    const bool on = property("revampedDeveloperMode").toBool();
    if (on != GlobalSettings::developerMode()) {
      GlobalSettings::setDeveloperMode(on);
      log::info("developer mode {}", on ? "on" : "off");
    }
  } else if (event->type() == QEvent::DynamicPropertyChange &&
             static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() ==
                 "revampedTesterMode") {
    const bool on = property("revampedTesterMode").toBool();
    if (on != TesterEvents::active()) {
      GlobalSettings::setTesterMode(on);
      TesterEvents::setActive(on);
      log::info("tester mode {}", on ? "on" : "off");
    }
  }
  return QApplication::event(event);
}

namespace
{
// Menus, combo-box lists, completers and tooltips are windows of their own,
// square and opaque. A theme's border-radius on them leaves pixels outside its
// curve that only the window's background shows through, and Windows 11 rounds
// and outlines the window itself on top: two curves and two borders at every
// corner. The window keeps a square surface instead (whatever the theme says),
// Windows 11 rounds it smoothly and draws its outline in the theme's border
// color; Windows 10 shows it square and clean.
const char* const NativeCornersProperty = "fluentNativeCorners";

void squarePopupSurface(QWidget* popup)
{
  static const QString rule =
      QStringLiteral("\n*[fluentNativeCorners=\"true\"] { border-radius: 0px; }");

  // only the popups the theme draws a full border and surface for: a border
  // rule of any kind replaces the native frame of a popup the theme leaves
  // alone (a plugin's own picker, a rubber band)
  if (qobject_cast<QMenu*>(popup) == nullptr && !popup->inherits("QTipLabel") &&
      !popup->inherits("QComboBoxPrivateContainer") &&
      qobject_cast<QAbstractItemView*>(popup) == nullptr) {
    return;
  }

  const auto mark = [](QWidget* w) {
    bool refresh = !w->property(NativeCornersProperty).toBool();
    if (refresh) {
      w->setProperty(NativeCornersProperty, true);
    }
    if (qobject_cast<QMenu*>(w)) {
      // Re-evaluate each time a menu opens, including on another monitor.
      // Other scales keep the theme's full, solid separator.
      const qreal quarters = w->devicePixelRatioF() * 4;
      const bool fine = quarters >= 5 && quarters <= 8 &&
                        qFuzzyCompare(quarters, qreal(qRound(quarters)));
      if (w->property("fluentFineSeparators").toBool() != fine) {
        w->setProperty("fluentFineSeparators", fine);
        refresh = true;
      }
    }
    if (refresh) {
      // a list added after the rule was set reads its style again
      if (w->testAttribute(Qt::WA_WState_Polished)) {
        w->style()->unpolish(w);
        w->style()->polish(w);
      }
    }
  };
  mark(popup);
  // a combo box's list fills its popup: rounded on its own, its corners would
  // show the popup's surface (a QCompleter's list is the popup itself)
  for (auto* view :
       popup->findChildren<QAbstractItemView*>(Qt::FindDirectChildrenOnly)) {
    mark(view);
  }
  // kept when code sets a style sheet of its own on the popup later
  if (!popup->styleSheet().contains(rule)) {
    popup->setStyleSheet(popup->styleSheet() + rule);
  }
}

#ifdef Q_OS_WIN
void roundPopupNatively(QWidget* popup, bool smallCorners)
{
  const HWND handle = reinterpret_cast<HWND>(popup->winId());
  const DWM_WINDOW_CORNER_PREFERENCE preference = smallCorners ? DWMWCP_ROUNDSMALL : DWMWCP_ROUND;
  if (FAILED(DwmSetWindowAttribute(handle, DWMWA_WINDOW_CORNER_PREFERENCE, &preference,
                                   sizeof(preference)))) {
    // Windows 10: no rounding, no outline of its own; the square surface
    // keeps the theme's border
    return;  // cov-exclude: Windows 10 only: Windows 11 takes the corner preference
  }

  // Windows 11 draws its outline over the window's outer pixel: in the color
  // the theme gives the border there (read from the popup as drawn, the
  // theme sets it in its style sheet only)
  if (popup->width() < 3 || popup->height() < 3) {
    return;
  }
  const QImage edge = popup->grab(QRect(popup->width() / 2, 0, 1, 1)).toImage();
  if (edge.isNull()) {
    return;  // cov-exclude: grabbing a pixel of a window at least 3 px wide always gives an image
  }
  const QColor color = edge.pixelColor(0, 0);
  if (color.alpha() < 255) {
    return;
  }
  const COLORREF border =
      static_cast<COLORREF>(color.red() | (color.green() << 8) | (color.blue() << 16));
  // DWMWA_BORDER_COLOR
  DwmSetWindowAttribute(handle, static_cast<DWMWINDOWATTRIBUTE>(34), &border,
                        sizeof(border));
}
#endif
}  // namespace

bool MOApplication::notify(QObject* receiver, QEvent* event)
{
  // its counters are the UI thread's: notify() also runs for the events of
  // worker threads
  if (!Perf::enabled() || receiver == nullptr ||
      QThread::currentThread() != thread()) {
    return dispatch(receiver, event);
  }
  Perf::Scope scope(receiver, event);
  return dispatch(receiver, event);
}

namespace
{
// a ring around the control the keyboard reached, as in Windows; a click shows
// none. Fields keep their own focus line. It's a widget over the control, not
// a style change, so nothing in the layout moves
class KeyboardFocusRing : public QWidget
{
public:
  static void follow(QObject* receiver, QEvent* event)
  {
    auto* target = qobject_cast<QWidget*>(receiver);
    if (target == nullptr || !isRingControl(target)) {
      return;
    }

    static QPointer<KeyboardFocusRing> ring;
    if (event->type() == QEvent::FocusOut) {
      if (ring != nullptr && ring->m_target == target) {
        ring->detach();
      }
      return;
    }

    // a window also hands its first control the focus with the Tab reason, so
    // only a key really pressed just before counts
    const auto reason = static_cast<QFocusEvent*>(event)->reason();
    if ((reason != Qt::TabFocusReason && reason != Qt::BacktabFocusReason) ||
        target->isWindow() || !s_tabPressed.isValid() || s_tabPressed.elapsed() > 300) {
      return;
    }
    if (ring == nullptr) {
      ring = new KeyboardFocusRing(target->window());
    }
    ring->attach(target);
  }

  static void noteKey(QEvent* event)
  {
    const int key = static_cast<QKeyEvent*>(event)->key();
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
      s_tabPressed.start();
    }
  }

protected:
  bool eventFilter(QObject* watched, QEvent* event) override
  {
    switch (event->type()) {
    case QEvent::Move:
    case QEvent::Resize:
      // the control, or anything it sits in: a scrolled page moves its contents
      place();
      break;
    case QEvent::Hide:
      if (watched == m_target) {
        hide();
      }
      break;
    case QEvent::Show:
      if (watched == m_target) {
        place();
        show();
      }
      break;
    default:
      break;
    }
    return false;
  }

  void paintEvent(QPaintEvent*) override
  {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(FluentIcons::color(FluentIcons::Tone::Ink), 2));
    painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 5, 5);
  }

private:
  explicit KeyboardFocusRing(QWidget* parent) : QWidget(parent)
  {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
  }

  static bool isRingControl(QWidget* widget)
  {
    return qobject_cast<QAbstractButton*>(widget) != nullptr ||
           qobject_cast<QTabBar*>(widget) != nullptr ||
           qobject_cast<QAbstractItemView*>(widget) != nullptr;
  }

  void attach(QWidget* target)
  {
    detach();
    m_target = target;
    // on the window, so that no panel around the control cuts the ring
    setParent(target->window());
    for (QWidget* widget = target; widget != nullptr && !widget->isWindow();
         widget          = widget->parentWidget()) {
      widget->installEventFilter(this);
      m_watched.append(widget);
    }
    place();
    show();
  }

  void detach()
  {
    for (const auto& widget : std::as_const(m_watched)) {
      if (widget != nullptr) {
        widget->removeEventFilter(this);
      }
    }
    m_watched.clear();
    m_target = nullptr;
    hide();
  }

  // the part of the control that is what you act on, in the parent's coordinates
  void place()
  {
    if (m_target == nullptr) {
      return;
    }

    QRect area = m_target->rect();
    if (auto* box = qobject_cast<QCheckBox*>(m_target.data());
        box != nullptr && box->property("fluentSwitch").toBool()) {
      QStyleOptionButton option;
      option.initFrom(box);
      const QRect indicator =
          box->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, box);
      if (indicator.isValid()) {
        area = indicator;
      }
    } else if (auto* bar = qobject_cast<QTabBar*>(m_target.data())) {
      area = bar->tabRect(bar->currentIndex());
    }

    // inside a scrolled page a control can be out of sight
    setVisible(!m_target->visibleRegion().isEmpty());
    const QPoint origin = m_target->mapTo(parentWidget(), area.topLeft());
    setGeometry(QRect(origin, area.size()).adjusted(-3, -3, 3, 3));
    raise();
  }

  QPointer<QWidget> m_target;
  QList<QPointer<QWidget>> m_watched;
  static inline QElapsedTimer s_tabPressed;
};
}  // namespace

namespace
{
// MO2 Revamped: notify() runs for the worker threads' events too, and a message
// box made on one of them can crash or hang: it goes to the UI thread
void reportOnUiThread(const QString& message)
{
  if (QThread::currentThread() == qApp->thread()) {
    reportError(message);
    return;
  }
  QMetaObject::invokeMethod(
      qApp,
      [message] {
        reportError(message);
      },
      Qt::QueuedConnection);
}
}  // namespace

bool MOApplication::dispatch(QObject* receiver, QEvent* event)
{
  // MO2 Revamped: the wheel scrolls; it doesn't switch tabs when the pointer
  // crosses a tab bar while scrolling a page, nor change a choice in a combo
  // box the user isn't using (in windows that ask for it). The parent gets
  // the wheel instead, so the page under it keeps scrolling
  if (event->type() == QEvent::Wheel) {
    if (auto* widget = qobject_cast<QWidget*>(receiver); widget != nullptr) {
      auto* combo = qobject_cast<QComboBox*>(widget);
      const bool tabs = qobject_cast<QTabBar*>(widget) != nullptr;
      const bool idleChoice = combo != nullptr && !combo->hasFocus() &&
                              !combo->view()->isVisible() &&
                              widget->window()->property("fluentWheelScrollsPage").toBool();
      if ((tabs || idleChoice) && widget->parentWidget() != nullptr &&
          !widget->isWindow()) {
        auto* wheel  = static_cast<QWheelEvent*>(event);
        QWidget* to  = widget->parentWidget();
        QWheelEvent passed(to->mapFromGlobal(wheel->globalPosition()),
                           wheel->globalPosition(), wheel->pixelDelta(),
                           wheel->angleDelta(), wheel->buttons(), wheel->modifiers(),
                           wheel->phase(), wheel->inverted(),
                           Qt::MouseEventNotSynthesized, wheel->pointingDevice());
        QCoreApplication::sendEvent(to, &passed);
        return true;
      }
    }
  }

  if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
    KeyboardFocusRing::follow(receiver, event);
  } else if (event->type() == QEvent::KeyPress) {
    KeyboardFocusRing::noteKey(event);
  }

  // Fluent v4: trees open and close their branches with a slide
  if (event->type() == QEvent::Polish) {
    if (auto* tree = qobject_cast<QTreeView*>(receiver)) {
      tree->setAnimated(FluentMotion::enabled());
    }
    // Fluent v4: scroll bars that widen under the mouse, as in Windows 11
    if (auto* bar = qobject_cast<QScrollBar*>(receiver)) {
      FluentScrollBar::attach(bar);
    }
  }

  // MO2 Revamped: a dialog that closes, or the main window coming back from
  // minimized, leaves dialogs without a visible owner: they get one again
  if ((event->type() == QEvent::Hide && qobject_cast<QDialog*>(receiver) != nullptr &&
       static_cast<QWidget*>(receiver)->isWindow()) ||
      (event->type() == QEvent::WindowStateChange &&
       qobject_cast<QMainWindow*>(receiver) != nullptr)) {
    static bool queued = false;
    if (!queued) {
      queued = true;
      QTimer::singleShot(0, this, [] {
        queued = false;
        DialogPlacement::reownShownDialogs();
      });
    }
  }

  // MO2 Revamped: placed once Qt has handled the show (its own centring,
  // a message box's size), before the window reaches the screen
  QPointer<QDialog> placing;
  bool placingFluentSize = false;

  if (event->type() == QEvent::Show && !event->spontaneous()) {
    if (auto* dialog = qobject_cast<QDialog*>(receiver);
        dialog != nullptr && dialog->isWindow()) {
      // Fluent trims a dialog to its opening size once, so the user can
      // still make it larger; message boxes keep their own size
      placing           = dialog;
      placingFluentSize = !FluentDialogs::polished(dialog) &&
                          qobject_cast<QMessageBox*>(dialog) == nullptr;
      FluentDialogs::polish(dialog);
      if (auto* box = qobject_cast<QMessageBox*>(dialog)) {
        // MO2 Revamped: Tester mode notes the warnings and errors shown,
        // before the Fluent icon replaces the box's own
        if (TesterEvents::active() && !box->property("fluentPolished").toBool() &&
            (box->icon() == QMessageBox::Warning ||
             box->icon() == QMessageBox::Critical)) {
          QString text = box->text();
          if (!box->informativeText().isEmpty()) {
            text += " " + box->informativeText();
          }
          if (Qt::mightBeRichText(text)) {
            text.remove(QRegularExpression(QStringLiteral("<[^>]*>")));
          }
          TesterEvents::record(box->icon() == QMessageBox::Critical
                                   ? QStringLiteral("ui.error_dialog")
                                   : QStringLiteral("ui.warning_dialog"),
                               box->icon() == QMessageBox::Critical
                                   ? TesterEvents::Result::Failed
                                   : TesterEvents::Result::Warning,
                               box->windowTitle() + ": " + text);
        }
        FluentDialogs::polishMessageBox(box);
      }
    }

    // Fluent v4: menu and button icons in the theme's ink
    if (auto* menu = qobject_cast<QMenu*>(receiver)) {
      FluentIcons::apply(menu);
    } else if (auto* window = qobject_cast<QWidget*>(receiver);
               window != nullptr && window->isWindow() &&
               window->windowType() != Qt::Popup && window->windowType() != Qt::ToolTip) {
      // pages hidden in tabs and stacks take their style sheet now: polished
      // only when first shown, their first frame drew the plain style and
      // then their controls moved (as the Settings pages did)
      for (QWidget* child : window->findChildren<QWidget*>()) {
        child->ensurePolished();
      }
      // the theme may have set button icons after the buttons were shown
      for (QAbstractButton* child : window->findChildren<QAbstractButton*>()) {
        FluentIcons::apply(child);
      }
      // OLED Black: a black caption on dialogs too; Windows' own again after
      // it, for a window that was hidden while the theme changed
      applyWindowCaptionColors(window);
    } else if (auto* button = qobject_cast<QAbstractButton*>(receiver);
               button != nullptr && !button->icon().isNull()) {
      FluentIcons::apply(button);
    }
    // switches made anywhere (the Python tools' windows too) slide and are
    // drawn smooth, instead of showing the theme's still image
    if (auto* box = qobject_cast<QCheckBox*>(receiver);
        box != nullptr && box->property("fluentSwitch").toBool()) {
      FluentSwitch::animate(box);
    }

  }

  if (event->type() == QEvent::Show) {
    // Qt implements menus, combo-box lists, completers, and tooltips as
    // separate top-level windows. Apply rounded native corners to both popup
    // pickers and tooltips so their outer shadows follow the rounded surface.
    if (auto* popup = qobject_cast<QWidget*>(receiver);
        popup != nullptr && popup->isWindow() &&
        (popup->windowType() == Qt::Popup ||
         popup->windowType() == Qt::ToolTip)) {
      const bool isToolTip = popup->windowType() == Qt::ToolTip;
      // Qt's own effect windows (a picture of a popup it rolls or fades in)
      const bool effect = popup->inherits("QRollEffect") || popup->inherits("QAlphaWidget");
      // a popup that paints its own see-through shape keeps it
      const bool translucent = popup->testAttribute(Qt::WA_TranslucentBackground);
      if (!effect && !translucent) {
        squarePopupSurface(popup);
      }
#ifdef Q_OS_WIN
      // not under Wine: it accepts the corner request without rounding, and the
      // outline color below would then be read for nothing on every popup
      if (!translucent && !env::runningUnderWine()) {
        // tooltips round small, as Windows 11's own; menus and lists as its
        // flyouts
        roundPopupNatively(popup, isToolTip);
      }
#endif

      // Fluent v4: menus and lists slide in, tooltips fade in; effect windows
      // are left alone
      if (!event->spontaneous() && !effect) {
        int lift = isToolTip ? 0 : 6;
        // Qt can anchor a menu to the full screen instead of the work area.
        // Set the destination before the animation captures it.
        // Native Windows can place a tall menu over the taskbar as well.
        // Leave the platform placement of other native popups unchanged.
        const bool menu = qobject_cast<QMenu*>(popup) != nullptr;
        if (menu || mo2r::wine::nativeWine()) {
          const QRect frame = popup->frameGeometry();
          // On first show the native window can still report the primary
          // screen. Qt has already positioned the menu in global coordinates.
          QScreen* screen = menu ? QGuiApplication::screenAt(frame.center()) : nullptr;
          if (!screen && menu)
            screen = QGuiApplication::screenAt(frame.topLeft());
          if (!screen)
            screen = popup->screen();
          const QRect area = screen ? screen->availableGeometry() : QRect();
          if (area.isValid() && !area.contains(frame)) {
            const int x = qBound(area.left(), frame.left(),
                                 qMax(area.left(), area.right() - frame.width() + 1));
            const int y = qBound(area.top(), frame.top(),
                                 qMax(area.top(), area.bottom() - frame.height() + 1));
            popup->move(x, y);
          }
          if (area.isValid())
            lift = qBound(0, popup->y() - area.top(), lift);
        }
        FluentMotion::popIn(popup, lift);
      }
    }
  }

  try {
    const bool result = QApplication::notify(receiver, event);
    if (placing) {
      DialogPlacement::place(placing, placingFluentSize);
    }
    return result;
  } catch (const std::exception& e) {
    log::error("uncaught exception in handler (object {}, eventtype {}): {}",
               receiver->objectName(), event->type(), e.what());
    reportOnUiThread(tr("an error occurred: %1").arg(QString::fromUtf8(e.what())));
    return false;
  } catch (...) {
    log::error("uncaught non-std exception in handler (object {}, eventtype {})",
               receiver->objectName(), event->type());
    reportOnUiThread(tr("an error occurred"));
    return false;
  }
}

namespace
{
QStringList extractTopStyleSheetComments(QFile& stylesheet)
{
  if (!stylesheet.open(QFile::ReadOnly)) {
    log::error("failed to open stylesheet file {}", stylesheet.fileName());
    return {};
  }
  ON_BLOCK_EXIT([&stylesheet]() {
    stylesheet.close();
  });

  QStringList topComments;

  while (true) {
    const auto byteLine = stylesheet.readLine();
    if (byteLine.isNull()) {
      break;
    }

    const auto line = QString(byteLine).trimmed();

    // skip empty lines
    if (line.isEmpty()) {
      continue;
    }

    // only handle single line comments
    if (!line.startsWith("/*")) {
      break;
    }

    topComments.push_back(line.mid(2, line.size() - 4).trimmed());
  }

  return topComments;
}

QString extractBaseStyleFromStyleSheet(QFile& stylesheet, const QString& defaultStyle)
{
  // read the first line of the files that are either empty or comments
  //
  const auto topLines = extractTopStyleSheetComments(stylesheet);

  const auto factoryStyles = QStyleFactory::keys();

  QString style = defaultStyle;

  for (const auto& line : topLines) {
    if (!line.startsWith("mo2-base-style")) {
      continue;
    }

    const auto parts = line.split(":");
    if (parts.size() != 2) {
      log::warn("found invalid top-comment for mo2 in {}: {}", stylesheet.fileName(),
                line);
      continue;
    }

    const auto tmpStyle = parts[1].trimmed();
    const auto index    = factoryStyles.indexOf(tmpStyle, 0, Qt::CaseInsensitive);
    if (index == -1) {
      log::warn("base style '{}' from style '{}' not found", tmpStyle,
                stylesheet.fileName(), line);
      continue;
    }

    style = factoryStyles[index];
    log::info("found base style '{}' for style '{}'", style, stylesheet.fileName());
    break;
  }

  return style;
}

}  // namespace

void MOApplication::updateStyle(const QString& fileName)
{
  // a user theme: its own file on top of Light or Dark, in its colors
  std::optional<UserTheme::Theme> userTheme;
  if (!QStyleFactory::keys().contains(fileName) && QFile::exists(fileName)) {
    userTheme = UserTheme::load(QFileInfo(fileName).absolutePath(),
                                QFileInfo(fileName).fileName());
  }
  // OLED Black: Dark in its own colors, like a user theme without a file
  if (!userTheme && m_oledStyle && !QStyleFactory::keys().contains(fileName) &&
      QFileInfo(fileName).fileName().compare(UserTheme::baseFileName(true),
                                             Qt::CaseInsensitive) == 0 &&
      QFile::exists(fileName)) {
    userTheme = UserTheme::oledTheme(QFileInfo(fileName).absolutePath());
  }
  UserTheme::publishColors(userTheme ? &*userTheme : nullptr);
  setProperty("revampedOled", userTheme && userTheme->oled);

  setProperty("revampedDark",
              userTheme ? userTheme->dark : stylePrefersDarkTitleBar(fileName));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
  // MO2 Revamped: since Qt 6.8 Qt sets the windows' light or dark frame and
  // backdrop itself, from its color scheme, and sets it again whenever a window
  // is activated or deactivated. Left to follow Windows, a dark theme on a light
  // Windows turned the Mica backdrop behind the toolbar light whenever MO2 lost
  // the focus, and the light toolbar icons disappeared on it
  // While a theme switch covers the windows (see setStyleFile()) the frames
  // change as the new look fades in, as in Windows' own switch: Windows
  // animates the frame and the backdrop by itself, and started at once they
  // ran ahead of the windows still showing the old theme
  FluentMotion::whenRevealed([this, dark = property("revampedDark").toBool()] {
    styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
  });
#endif
  applyPopupEffects();
  const auto applyBaseStyle = [this](const QString& baseStyleName) {
    if (m_activeBaseStyle.compare(baseStyleName, Qt::CaseInsensitive) == 0) {
      return;
    }

    setStyle(new ProxyStyle(QStyleFactory::create(baseStyleName)));
    m_activeBaseStyle = baseStyleName;
  };

  if (QStyleFactory::keys().contains(fileName)) {
    setStyleSheet("");
    applyBaseStyle(fileName);
  } else {
    QFile stylesheet(userTheme ? QFileInfo(fileName).absoluteDir().filePath(
                                     UserTheme::baseFileName(userTheme->dark))
                               : fileName);
    if (stylesheet.exists()) {
      applyBaseStyle(
          extractBaseStyleFromStyleSheet(stylesheet, m_defaultStyle));
      QPalette themePalette = style()->standardPalette();
      if (property("revampedDark").toBool()) {
        // Fluent Dark tokens. A dark palette also keeps Qt from switching the
        // native frame (and the Mica backdrop) back to light when it repolishes.
        themePalette.setColor(QPalette::Window, QColor("#202226"));
        themePalette.setColor(QPalette::WindowText, QColor("#FFFFFF"));
        themePalette.setColor(QPalette::Base, QColor("#2B2B2B"));
        themePalette.setColor(QPalette::AlternateBase, QColor("#2E2E2E"));
        themePalette.setColor(QPalette::Text, QColor("#FFFFFF"));
        themePalette.setColor(QPalette::PlaceholderText, QColor("#9A9A9A"));
        themePalette.setColor(QPalette::Button, QColor("#2D2D2D"));
        themePalette.setColor(QPalette::ButtonText, QColor("#FFFFFF"));
        themePalette.setColor(QPalette::Highlight, QColor("#343B44"));
        themePalette.setColor(QPalette::HighlightedText, QColor("#FFFFFF"));
        themePalette.setColor(QPalette::Link, QColor("#60CDFF"));
        themePalette.setColor(QPalette::LinkVisited, QColor("#99EBFF"));
        themePalette.setColor(QPalette::ToolTipBase, QColor("#2C2C2C"));
        themePalette.setColor(QPalette::ToolTipText, QColor("#FFFFFF"));
        for (const auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText}) {
          themePalette.setColor(QPalette::Disabled, role, QColor("#9A9A9A"));
        }
      } else {
        // Fluent Light tokens. The standard palette follows Windows, so on a dark
        // system it would keep the native frame and the Mica backdrop dark.
        themePalette.setColor(QPalette::Window, QColor("#F3F3F3"));
        themePalette.setColor(QPalette::WindowText, QColor("#1B1B1B"));
        themePalette.setColor(QPalette::Base, QColor("#FFFFFF"));
        themePalette.setColor(QPalette::AlternateBase, QColor("#F7F7F7"));
        themePalette.setColor(QPalette::Text, QColor("#1B1B1B"));
        themePalette.setColor(QPalette::PlaceholderText, QColor("#6E6E6E"));
        themePalette.setColor(QPalette::Button, QColor("#FBFBFB"));
        themePalette.setColor(QPalette::ButtonText, QColor("#1B1B1B"));
        themePalette.setColor(QPalette::Highlight, QColor("#E5E5E5"));
        themePalette.setColor(QPalette::HighlightedText, QColor("#1B1B1B"));
        themePalette.setColor(QPalette::Link, QColor("#005FB8"));
        themePalette.setColor(QPalette::LinkVisited, QColor("#003E92"));
        themePalette.setColor(QPalette::ToolTipBase, QColor("#F9F9F9"));
        themePalette.setColor(QPalette::ToolTipText, QColor("#1B1B1B"));
        for (const auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText}) {
          themePalette.setColor(QPalette::Disabled, role, QColor("#8A8A8A"));
        }
      }
      if (userTheme) {
        // the palette in the theme's colors too: what reads it (the scroll bars,
        // the navigation pane, text) follows the theme
        for (const auto group :
             {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
          for (int role = 0; role < QPalette::NColorRoles; ++role) {
            const auto r = static_cast<QPalette::ColorRole>(role);
            themePalette.setColor(group, r,
                                  UserTheme::recolor(themePalette.color(group, r)));
          }
        }
      }
      setPalette(themePalette);
      if (userTheme && userTheme->oled) {
        if (stylesheet.open(QIODevice::ReadOnly | QIODevice::Text)) {
          setStyleSheet(UserTheme::composeStyleSheet(
                            *userTheme, QString::fromUtf8(stylesheet.readAll()),
                            UserTheme::oledRules()) +
                        mo2r::wine::sansFamilyRule());
          log::info("theme OLED Black on top of {}", stylesheet.fileName());
        } else {
          log::warn("can't read '{}' for OLED Black", stylesheet.fileName());
        }
      } else if (userTheme) {
        QFile own(fileName);
        if (stylesheet.open(QIODevice::ReadOnly | QIODevice::Text) &&
            own.open(QIODevice::ReadOnly | QIODevice::Text)) {
          setStyleSheet(UserTheme::composeStyleSheet(
                            *userTheme, QString::fromUtf8(stylesheet.readAll()),
                            QString::fromUtf8(own.readAll())) +
                        mo2r::wine::sansFamilyRule());
          log::info("theme '{}' on top of {}", userTheme->name,
                    UserTheme::baseFileName(userTheme->dark));
        } else {
          log::warn("can't read the theme '{}'", fileName);
        }
      } else if (const QString wineFont = mo2r::wine::sansFamilyRule();
                 !wineFont.isEmpty()) {
        // under Wine: the theme with a sans-serif face in place of Segoe UI last
        // cov-exclude-begin: only Wine lacks Segoe UI
        if (stylesheet.open(QIODevice::ReadOnly | QIODevice::Text)) {
          // Appending the Wine font loads QSS from memory. Resolve the original
          // theme's relative SVG paths before Qt loses the file location.
          const auto sheet = UserTheme::resolveStyleUrls(
              QString::fromUtf8(stylesheet.readAll()),
              QFileInfo(stylesheet.fileName()).absolutePath());
          setStyleSheet(sheet + wineFont);
        } else {
          setStyleSheet(QString("file:///%1").arg(fileName));
        }
      } else {
        // cov-exclude-end
        setStyleSheet(QString("file:///%1").arg(fileName));
      }
    } else {
      log::warn("invalid stylesheet: {}", fileName);
    }
  }
  FluentMotion::whenRevealed([fileName] {
    applyNativeTitleBarThemeToVisibleMainWindows(fileName);
  });
  // last: what keeps colors of its own reads the theme now in place
  UserTheme::notifyApplied();
}

namespace
{
// QSplashScreen blocks in its Show event until the window is exposed, which takes
// its full second here; the wait below only needs the first paint
class QuickSplashScreen : public QSplashScreen
{
public:
  using QSplashScreen::QSplashScreen;

protected:
  bool event(QEvent* e) override
  {
    if (e->type() == QEvent::Show) {
      return QWidget::event(e);
    }
    return QSplashScreen::event(e);
  }
};
}  // namespace

MOSplash::MOSplash(const Settings& settings, const QString& dataPath,
                   const MOBase::IPluginGame* game)
{
  const auto splashPath = getSplashPath(settings, dataPath, game);
  if (splashPath.isEmpty()) {
    return;
  }

  QPixmap image(splashPath);
  if (image.isNull()) {
    log::error("failed to load splash from {}", splashPath);
    return;
  }

  ss_.reset(new QuickSplashScreen(image));
  ss_->setAttribute(Qt::WA_TranslucentBackground);
  settings.geometry().centerOnMainWindowMonitor(ss_.get());
  if (mo2r::wine::nativeWine() && ss_->screen()) {
    const QRect area = ss_->screen()->availableGeometry();
    const qreal scale = ss_->devicePixelRatioF();
    if (area.isValid() && (ss_->width() > area.width() || ss_->height() > area.height())) {
      const QSize pixels(qFloor(area.width() * scale), qFloor(area.height() * scale));
      auto fitted = image.scaled(pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
      fitted.setDevicePixelRatio(scale);
      ss_->setPixmap(fitted);
      ss_->move(area.center() - ss_->rect().center());
    }
  }

  ss_->show();
  ss_->activateWindow();

  // the startup work that follows doesn't return to the event loop
  QElapsedTimer waited;
  waited.start();
  do {
    QCoreApplication::processEvents();
    ss_->repaint();
  } while (waited.elapsed() < 50 && !(ss_->windowHandle() && ss_->windowHandle()->isExposed()));
}

void MOSplash::close()
{
  if (ss_) {
    // don't pass mainwindow as it just waits half a second for it
    // instead of proceding
    ss_->finish(nullptr);
  }
}

QString MOSplash::getSplashPath(const Settings& settings, const QString& dataPath,
                                const MOBase::IPluginGame*) const
{
  if (!settings.useSplash()) {
    return {};
  }

  // a splash of the user's own in the instance directory
  const QString splashPath = dataPath + "/splash.png";
  if (QFile::exists(dataPath + "/splash.png")) {
    // earlier versions left a copy of their logo here, which would show
    // forever: by file for MO2 Revamped's first one, and by pixels for the ones
    // MO2 2.5.2 saved again itself (its own, and the Fallout 4, Fallout 4 VR
    // and Morrowind plugins')
    static const QStringList oldLogoFiles = {
        "4e77a09b7ca9969486d7167d4349a947f15acef8"};
    static const QStringList oldLogoPixels = {
        "71c5aece7ff771864eea661a3fd239de15272059",
        "bd70a1840cd2cb439865795d68f0c3d7d7c15dcf",
        "e891aec2faf5d51876fed6d97cd8d71ef1a9b298"};
    QFile copy(splashPath);
    bool oldLogo =
        copy.open(QIODevice::ReadOnly) &&
        oldLogoFiles.contains(QString::fromLatin1(
            QCryptographicHash::hash(copy.readAll(), QCryptographicHash::Sha1).toHex()));
    copy.close();

    QImage image(splashPath);
    if (!oldLogo && !image.isNull()) {
      const QImage pixels = image.convertToFormat(QImage::Format_ARGB32);
      oldLogo = oldLogoPixels.contains(QString::fromLatin1(
          QCryptographicHash::hash(
              QByteArrayView(reinterpret_cast<const char*>(pixels.constBits()),
                             pixels.sizeInBytes()),
              QCryptographicHash::Sha1)
              .toHex()));
    }
    if (oldLogo) {
      QFile::remove(splashPath);
    } else if (!image.isNull()) {
      return splashPath;
    }
  }

  // MO2 Revamped: no splash from the game plugin. 2.5.2 showed
  // ":/<game>/splash" (Fallout 4, Fallout 4 VR and Morrowind had one, with the
  // old "Mod Organizer 2" logo), so the logo changed with the game, and only
  // when the plugin happened to be loaded this early

  // try default splash from resource
  QString defaultSplash = ":/MO/gui/splash";
  if (QFile::exists(defaultSplash)) {
    QImage image(defaultSplash);
    if (!image.isNull()) {
      return defaultSplash;
    }
  }

  return splashPath;
}
