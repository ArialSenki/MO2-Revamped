#include "testeruitrace.h"
#include "testerevents.h"

#include <QAbstractButton>
#include <QAction>
#include <QActionEvent>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPointer>
#include <QTabBar>
#include <QWidget>

#include <mutex>

namespace TesterUiTrace
{

namespace
{
std::mutex g_mutex;
QHash<QByteArray, int> g_counts;
int g_total = 0;

// a property set on what is already connected, so a control is followed once
constexpr const char* TracedProperty = "mo2rUiTraced";

QString classOf(const QObject* o)
{
  return o == nullptr ? QString() : QString::fromLatin1(o->metaObject()->className());
}

// the window a control belongs to: a menu counts as the window it opened from
QWidget* ownerWindow(QWidget* w)
{
  QWidget* top = w == nullptr ? nullptr : w->window();
  for (int guard = 0; top != nullptr && guard < 8; ++guard) {
    auto* menu = qobject_cast<QMenu*>(top);
    if (menu == nullptr || menu->parentWidget() == nullptr) {
      break;
    }
    top = menu->parentWidget()->window();
  }
  return top;
}

void write(const QString& kind, QWidget* window, const QString& widgetClass,
           const QString& name, const QString& text)
{
  if (!TesterEvents::active()) {
    return;
  }
  const QString file = traceFile();
  if (file.isEmpty()) {
    return;
  }
  const QString windowClass = classOf(window);
  const QString windowName  = window != nullptr ? window->objectName() : QString();
  const QString windowId =
      windowName.isEmpty() ? windowClass : windowClass + QLatin1Char('#') + windowName;
  const QString cleaned = cleanText(text);
  const QByteArray key =
      (kind + QLatin1Char('|') + windowId + QLatin1Char('|') + name + QLatin1Char('|') +
       cleaned)
          .toUtf8();

  std::scoped_lock lock(g_mutex);
  if (!admit(key)) {
    return;
  }
  const QByteArray line =
      formatLine(QDateTime::currentDateTimeUtc(), kind, windowId,
                 window != nullptr ? window->windowTitle() : QString(), widgetClass,
                 name, cleaned);
  QDir().mkpath(QFileInfo(file).absolutePath());
  QFile f(file);
  if (f.exists() && f.size() + line.size() > MaxFileSize) {
    QFile::remove(previousTraceFile());
    f.rename(previousTraceFile());
    f.setFileName(file);
  }
  if (f.open(QIODevice::Append)) {
    f.write(line);
  }
}

void followAction(QAction* action)
{
  if (action == nullptr || action->isSeparator() ||
      action->property(TracedProperty).toBool()) {
    return;
  }
  action->setProperty(TracedProperty, true);
  QObject::connect(action, &QAction::triggered, action, [action] {
    QWidget* from = nullptr;
    for (QObject* o : action->associatedObjects()) {
      if (auto* w = qobject_cast<QWidget*>(o); w != nullptr) {
        from = w;
        // a menu says more than the toolbar button that shares the action
        if (qobject_cast<QMenu*>(w) != nullptr) {
          break;
        }
      }
    }
    if (from == nullptr) {
      from = qobject_cast<QWidget*>(action->parent());
    }
    QString text = action->text();
    if (auto* menu = qobject_cast<QMenu*>(from);
        menu != nullptr && !menu->title().isEmpty()) {
      text = cleanText(menu->title()) + QStringLiteral(" > ") + cleanText(text);
    }
    write(QStringLiteral("action"), ownerWindow(from), classOf(action),
          action->objectName(), text);
  });
}

void followWidget(QWidget* w)
{
  if (w->property(TracedProperty).toBool()) {
    return;
  }
  if (auto* button = qobject_cast<QAbstractButton*>(w); button != nullptr) {
    w->setProperty(TracedProperty, true);
    QObject::connect(button, &QAbstractButton::clicked, button, [button] {
      QString text = button->text();
      if (text.isEmpty()) {
        text = button->toolTip();
      }
      if (button->isCheckable()) {
        text += button->isChecked() ? QStringLiteral(" [on]") : QStringLiteral(" [off]");
      }
      write(QStringLiteral("click"), ownerWindow(button), classOf(button),
            button->objectName(), text);
    });
  } else if (auto* combo = qobject_cast<QComboBox*>(w); combo != nullptr) {
    w->setProperty(TracedProperty, true);
    QObject::connect(combo, &QComboBox::activated, combo, [combo](int index) {
      write(QStringLiteral("choice"), ownerWindow(combo), classOf(combo),
            combo->objectName(), combo->itemText(index));
    });
  } else if (auto* tabs = qobject_cast<QTabBar*>(w); tabs != nullptr) {
    w->setProperty(TracedProperty, true);
    // currentChanged, not a click: windows with a side list for navigation
    // (FluentNavigation) hide the tab bar and switch pages from code. While
    // the window is hidden it's the last page being restored, not a choice
    QObject::connect(tabs, &QTabBar::currentChanged, tabs, [tabs](int index) {
      if (index >= 0 && tabs->window()->isVisible()) {
        QString name = tabs->objectName();
        if ((name.isEmpty() || name.startsWith(QLatin1String("qt_"))) &&
            tabs->parentWidget() != nullptr) {
          name = tabs->parentWidget()->objectName();
        }
        write(QStringLiteral("tab"), ownerWindow(tabs), classOf(tabs), name,
              tabs->tabText(index));
      }
    });
  }
}

class Filter : public QObject
{
public:
  using QObject::QObject;

  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (!TesterEvents::active() || !watched->isWidgetType()) {
      return false;
    }
    auto* w = static_cast<QWidget*>(watched);
    switch (event->type()) {
    case QEvent::Polish:
      followWidget(w);
      break;
    case QEvent::ActionAdded:
      followAction(static_cast<QActionEvent*>(event)->action());
      break;
    case QEvent::Show:
      if (w->isWindow()) {
        shown(w);
      }
      break;
    default:
      break;
    }
    return false;
  }

private:
  static void shown(QWidget* w)
  {
    const Qt::WindowType type = w->windowType();
    if (type == Qt::ToolTip || type == Qt::SplashScreen) {
      return;
    }
    if (auto* menu = qobject_cast<QMenu*>(w); menu != nullptr) {
      for (QAction* a : menu->actions()) {
        followAction(a);
      }
      write(QStringLiteral("menu"), ownerWindow(menu), classOf(menu),
            menu->objectName(), menu->title());
      return;
    }
    // the popup list of a combo box, a completer
    if (type == Qt::Popup) {
      return;
    }
    // actions created before the filter saw them (a window built before
    // Tester mode was turned on)
    for (QAction* a : w->findChildren<QAction*>()) {
      followAction(a);
    }
    for (QWidget* child : w->findChildren<QWidget*>()) {
      followWidget(child);
    }
    write(QStringLiteral("window"), w, classOf(w), w->objectName(), w->windowTitle());
  }
};

QPointer<Filter> g_filter;
}  // namespace

void install()
{
  if (qApp == nullptr || g_filter != nullptr) {
    return;
  }
  g_filter = new Filter(qApp);
  qApp->installEventFilter(g_filter);
}

QString traceFile()
{
  const QString dir = TesterEvents::directory();
  return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("ui-trace.jsonl"));
}

QString previousTraceFile()
{
  const QString dir = TesterEvents::directory();
  return dir.isEmpty() ? QString()
                       : QDir(dir).filePath(QStringLiteral("ui-trace.previous.jsonl"));
}

QByteArray formatLine(const QDateTime& utc, const QString& kind, const QString& window,
                      const QString& windowTitle, const QString& widgetClass,
                      const QString& name, const QString& text)
{
  QJsonObject o;
  o.insert(QStringLiteral("time"), utc.toUTC().toString(Qt::ISODateWithMs));
  o.insert(QStringLiteral("kind"), kind);
  o.insert(QStringLiteral("window"), window);
  if (!windowTitle.isEmpty()) {
    o.insert(QStringLiteral("title"), cleanText(windowTitle));
  }
  o.insert(QStringLiteral("class"), widgetClass);
  if (!name.isEmpty()) {
    o.insert(QStringLiteral("name"), name);
  }
  if (!text.isEmpty()) {
    o.insert(QStringLiteral("text"), text);
  }
  return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

QString cleanText(QString text)
{
  // the shortcut Qt shows after a tab in a menu ("Open\tCtrl+O")
  if (const auto tab = text.indexOf(QLatin1Char('\t')); tab >= 0) {
    text.truncate(tab);
  }
  // "&&" is a literal '&'; a single '&' marks the accelerator
  text.replace(QLatin1String("&&"), QStringLiteral("\x01"));
  text.remove(QLatin1Char('&'));
  text.replace(QChar(1), QLatin1Char('&'));
  text.replace(QLatin1Char('\r'), QLatin1Char(' '));
  text.replace(QLatin1Char('\n'), QLatin1Char(' '));
  text = text.simplified();
  if (text.size() > MaxText) {
    text = text.left(MaxText - 1) + QChar(0x2026);
  }
  return text;
}

bool admit(const QByteArray& key)
{
  if (g_total >= MaxTotal) {
    return false;
  }
  int& count = g_counts[key];
  if (count >= MaxPerKey) {
    return false;
  }
  ++count;
  ++g_total;
  return true;
}

void resetCountsForTest()
{
  std::scoped_lock lock(g_mutex);
  g_counts.clear();
  g_total = 0;
}

}  // namespace TesterUiTrace
