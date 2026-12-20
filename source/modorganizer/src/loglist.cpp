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
#include "loglist.h"
#include "testerevents.h"
#include "menuutils.h"
#include "fluenticons.h"
#include "copyeventfilter.h"
#include "env.h"
#include "organizercore.h"

#include <QScrollBar>
#include <QStyle>
#include <QIcon>

using namespace MOBase;

static LogModel* g_instance = nullptr;
const std::size_t MaxLines  = 1000;

static std::unique_ptr<env::Console> m_console;
static bool m_stdout = false;
static std::mutex m_stdoutMutex;

LogModel::LogModel() {}

void LogModel::create()
{
  g_instance = new LogModel;
}

LogModel& LogModel::instance()
{
  return *g_instance;
}

void LogModel::add(MOBase::log::Entry e)
{
  QMetaObject::invokeMethod(
      this,
      [this, e] {
        onEntryAdded(std::move(e));
      },
      Qt::QueuedConnection);
}

QString LogModel::formattedMessage(const QModelIndex& index) const
{
  if (!index.isValid()) {
    return "";
  }
  return QString::fromStdString(m_entries[index.row()].formattedMessage);
}

void LogModel::clear()
{
  beginResetModel();
  m_entries.clear();
  endResetModel();
}

const std::deque<MOBase::log::Entry>& LogModel::entries() const
{
  return m_entries;
}

void LogModel::onEntryAdded(MOBase::log::Entry e)
{
  if (m_entries.size() >= MaxLines) {
    beginRemoveRows(QModelIndex(), 0, 0);
    m_entries.pop_front();
    endRemoveRows();
  }

  const int row = static_cast<int>(m_entries.size());
  beginInsertRows(QModelIndex(), row, row);
  m_entries.emplace_back(std::move(e));
  endInsertRows();
}

QModelIndex LogModel::index(int row, int column, const QModelIndex&) const
{
  return createIndex(row, column, row);
}

QModelIndex LogModel::parent(const QModelIndex&) const
{
  return QModelIndex();
}

int LogModel::rowCount(const QModelIndex& parent) const
{
  if (parent.isValid())
    return 0;
  else
    return static_cast<int>(m_entries.size());
}

int LogModel::columnCount(const QModelIndex&) const
{
  return 3;
}

QVariant LogModel::data(const QModelIndex& index, int role) const
{
  using namespace std::chrono;

  const auto row = static_cast<std::size_t>(index.row());
  if (row >= m_entries.size()) {
    return {};
  }

  const auto& e = m_entries[row];

  if (role == Qt::DisplayRole) {
    if (index.column() == 0) {
      const auto ms = duration_cast<milliseconds>(e.time.time_since_epoch());
      const auto s  = duration_cast<seconds>(ms);

      const std::time_t tt = s.count();
      const int frac       = static_cast<int>(ms.count() % 1000);

      const auto time = QDateTime::fromSecsSinceEpoch(tt).time().addMSecs(frac);
      return time.toString("hh:mm:ss.zzz");
    } else if (index.column() == 2) {
      return QString::fromStdString(e.message);
    }
  }

  if (role == Qt::DecorationRole) {
    if (index.column() == 1) {
      switch (e.level) {
      case log::Warning:
        return FluentIcons::icon(":/MO/gui/mainwindow/status/warning.svg");

      case log::Error:
        return FluentIcons::icon(":/MO/gui/mainwindow/status/error.svg");

      case log::Debug:
        return FluentIcons::icon(":/MO/gui/mainwindow/status/debug.svg");
      case log::Info:
        return FluentIcons::icon(":/MO/gui/mainwindow/status/info.svg");
      default:
        return {};
      }
    }
  }

  return QVariant();
}

QVariant LogModel::headerData(int, Qt::Orientation, int) const
{
  return {};
}

LogList::LogList(QWidget* parent)
    : QTreeView(parent), m_core(nullptr), m_copyFilter(this, [=](auto&& index) {
        return LogModel::instance().formattedMessage(index);
      })
{
  // a full log drops its oldest line for each new one; someone reading further
  // up keeps the same line in view instead of watching the text creep up (the
  // rows are moved back below). Connected before setModel(): the tree forgets
  // its rows when one is about to go, and then it has no line at the top
  connect(&LogModel::instance(), &LogModel::rowsAboutToBeRemoved, this,
          [&](const QModelIndex&, int first) {
            m_keepRow = -1;
            if (first == 0 && !m_atEnd) {
              m_keepRow = indexAt(QPoint(1, 1)).row();
            }
          });

  setModel(&LogModel::instance());

  header()->setMinimumSectionSize(0);
  // The refined theme adds 6 px of horizontal padding on both sides of each
  // item. Keep enough room for the style-sized icon plus a small safety gap.
  const int logIconSize = style()->pixelMetric(QStyle::PM_SmallIconSize);
  header()->resizeSection(1, logIconSize + 14);
  header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);

  setAutoScroll(true);
  scrollToBottom();

  connect(this, &QWidget::customContextMenuRequested, [&](auto&& pos) {
    onContextMenu(pos);
  });

  connect(model(), &LogModel::rowsInserted, this, [&] {
    onNewEntry();
  });
  connect(model(), &LogModel::dataChanged, this, [&] {
    onNewEntry();
  });

  connect(model(), &LogModel::rowsRemoved, this, [&](const QModelIndex&, int first, int last) {
    if (m_keepRow < 0) {
      return;
    }
    const int row = m_keepRow - (last - first + 1);
    m_keepRow     = -1;
    if (row >= 0) {
      scrollTo(model()->index(row, 0), QAbstractItemView::PositionAtTop);
    }
  });

  // a range that changes keeps a list at its end there: new lines, and a
  // panel that folds or unfolds
  connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
    // per item, one step up is one line: only the very end counts as the end
    const int slack = verticalScrollMode() == QAbstractItemView::ScrollPerPixel ? 2 : 0;
    m_atEnd         = value >= verticalScrollBar()->maximum() - slack;
  });
  connect(verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int max) {
    // emptied or enlarged, the list can end up at its last line without the
    // scroll bar moving; a range that grows never clears this
    const int slack = verticalScrollMode() == QAbstractItemView::ScrollPerPixel ? 2 : 0;
    if (verticalScrollBar()->value() >= max - slack) {
      m_atEnd = true;
    }
    // started once per burst: restarting it on every line would hold the
    // scroll back for as long as lines keep coming
    if (m_atEnd && !m_timer.isActive()) {
      m_timer.start(std::chrono::milliseconds(10));
    }
  });

  m_timer.setSingleShot(true);
  connect(&m_timer, &QTimer::timeout, [&] {
    scrollToBottom();
  });

  installEventFilter(&m_copyFilter);
}

void LogList::onNewEntry()
{
  // follow new lines only while the list is at its end: someone who scrolled
  // up to read keeps their place
  if (m_atEnd && !m_timer.isActive()) {
    m_timer.start(std::chrono::milliseconds(10));
  }
}

void LogList::setCore(OrganizerCore& core)
{
  m_core = &core;
}

void LogList::copyToClipboard()
{
  std::string s;

  for (const auto& e : LogModel::instance().entries()) {
    s += e.formattedMessage + "\n";
  }

  if (!s.empty()) {
    // last newline
    s.pop_back();
  }

  QApplication::clipboard()->setText(QString::fromStdString(s));
}

void LogList::clear()
{
  static_cast<LogModel*>(model())->clear();
}

void LogList::openLogsFolder()
{
  QString logsPath = qApp->property("dataPath").toString() + "/" +
                     QString::fromStdWString(AppConfig::logPath());
  shell::Explore(logsPath);
}

QMenu* LogList::createMenu(QWidget* parent)
{
  auto* menu = new QMenu(parent);

  menu->addAction(menuGlyph(MenuGlyphs::Copy), tr("&Copy"), [&] {
    m_copyFilter.copySelection();
  });
  menu->addAction(tr("Copy &all"), [&] {
    copyToClipboard();
  });
  menu->addSeparator();
  QAction* openLogsAction = menu->addAction(tr("&Open logs folder"), [&] {
    openLogsFolder();
  });
  openLogsAction->setIcon(menuGlyph(MenuGlyphs::Folder));

  auto* levels = new QMenu(tr("&Level"), menu);
  levels->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/status/info.svg"));
  menu->addMenu(levels);

  auto* ag = new QActionGroup(menu);

  auto addAction = [&](auto&& text, auto&& level, const QString& iconPath) {
    auto* a = new QAction(text, ag);
    a->setIcon(FluentIcons::icon(iconPath));

    a->setCheckable(true);
    a->setChecked(log::getDefault().level() == level);

    connect(a, &QAction::triggered, [this, level] {
      if (m_core) {
        m_core->setLogLevel(level);
      }
    });

    levels->addAction(a);
  };

  addAction(tr("&Debug"), log::Debug, ":/MO/gui/mainwindow/status/debug.svg");
  addAction(tr("&Info"), log::Info, ":/MO/gui/mainwindow/status/info.svg");
  addAction(tr("&Warnings"), log::Warning,
            ":/MO/gui/mainwindow/status/warning.svg");
  addAction(tr("&Errors"), log::Error, ":/MO/gui/mainwindow/status/error.svg");

  menu->addSeparator();
  QAction* clearAction = menu->addAction(tr("C&lear all"), [&] {
    clear();
  });
  clearAction->setIcon(FluentIcons::icon(":/MO/gui/mainwindow/clear.svg"));

  return menu;
}

void LogList::onContextMenu(const QPoint& pos)
{
  // a new menu per click; it used to stay alive, hidden, until the list went
  std::unique_ptr<QMenu> menu(createMenu(this));
  menu->exec(viewport()->mapToGlobal(pos));
}

log::Levels convertQtLevel(QtMsgType t)
{
  switch (t) {
  case QtDebugMsg:
    return log::Debug;

  case QtWarningMsg:
    return log::Warning;

  case QtCriticalMsg:  // fall-through
  case QtFatalMsg:
    return log::Error;

  case QtInfoMsg:  // fall-through
  default:
    return log::Info;
  }
}

void qtLogCallback(QtMsgType type, const QMessageLogContext& context,
                   const QString& message)
{
  // Windows' old bitmap fonts (Fixedsys, Modern, MS Sans Serif...) cannot be
  // opened by DirectWrite; Qt warns about each one the first time it looks for
  // a fallback font, which is harmless
  if (type == QtWarningMsg &&
      message.startsWith(QLatin1String("DirectWrite: CreateFontFaceFromHDC() failed"))) {
    type = QtDebugMsg;
  }

  std::string_view file = "";

  if (type != QtDebugMsg) {
    if (context.file) {
      file = context.file;

      const auto lastSep = file.find_last_of("/\\");
      if (lastSep != std::string_view::npos) {
        file = {context.file + lastSep + 1};
      }
    }
  }

  if (file.empty()) {
    log::log(convertQtLevel(type), "{}", Revamped::safeLog(message).toStdString());
  } else {
    log::log(convertQtLevel(type), "[{}:{}] {}", file, context.line,
             Revamped::safeLog(message).toStdString());
  }
}

void logToStdout(bool b)
{
  m_stdout = b;

  // logging to stdout is already set up in uibase by log::createDefault(),
  // all it needs is to redirect stdout to the console, which is done by
  // creating an env::Console object

  if (m_stdout) {
    m_console.reset(new env::Console);
  } else {
    m_console.reset();
  }
}

void initLogging()
{
  LogModel::create();

  log::LoggerConfiguration conf;
  conf.maxLevel = MOBase::log::Debug;
  conf.pattern  = "%^[%Y-%m-%d %H:%M:%S.%e %L] %v%$";
  conf.utc      = true;

  log::createDefault(conf);

  log::getDefault().setCallback([](log::Entry e) {
    // MO2 Revamped: Tester mode keeps the errors (and Python's exceptions)
    if (e.level == log::Error && TesterEvents::active()) {
      TesterEvents::recordLogError(e.message);
    }
    LogModel::instance().add(e);
  });

  log::getDefault().addToBlacklist(std::string("\\") + getenv("USERNAME"),
                                   "\\USERNAME");
  log::getDefault().addToBlacklist(std::string("/") + getenv("USERNAME"), "/USERNAME");

  qInstallMessageHandler(qtLogCallback);
}

bool createAndMakeWritable(const std::wstring& subPath)
{
  QString const dataPath = qApp->property("dataPath").toString();
  QString fullPath       = dataPath + "/" + QString::fromStdWString(subPath);

  if (!QDir(fullPath).exists() && !QDir().mkdir(fullPath)) {
    QMessageBox::critical(nullptr, QObject::tr("Error"),
                          QObject::tr("Failed to create \"%1\". Your user "
                                      "account probably lacks permission.")
                              .arg(fullPath));
    return false;
  } else {
    return true;
  }
}

bool setLogDirectory(const QString& dir)
{
  const auto logFile = dir + "/" + QString::fromStdWString(AppConfig::logPath()) + "/" +
                       QString::fromStdWString(AppConfig::logFileName());

  if (!createAndMakeWritable(AppConfig::logPath())) {
    return false;
  }

  log::getDefault().setFile(MOBase::log::File::single(logFile.toStdWString()));

  return true;
}
