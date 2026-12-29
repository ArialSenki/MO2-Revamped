#include "instancemanagerdialog.h"
#include "fluentpanels.h"
#include "menuutils.h"
#include "createinstancedialog.h"
#include "envshortcut.h"
#include "filesystemutilities.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "gameiconutils.h"
#include "instancemanager.h"
#include "nolvustransfer.h"
#include "plugincontainer.h"
#include "instancesquickbridge.h"
#include "quickui.h"
#include "settings.h"
#include "shared/appconfig.h"
#include "shared/util.h"
#include <iplugingame.h>
#include <report.h>
#include <utility.h>

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QGuiApplication>
#include <QScreen>
#include <QUrl>
#include <algorithm>
#include <numeric>
#include <QDateTime>
#include <QFile>
#include <QLocale>
#include <QMenu>
#include <QPointer>
#include <QElapsedTimer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QQuickWidget>
#include <QSaveFile>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

using namespace MOBase;

namespace
{
// Windows device names (CON, NUL, COM1...) can't be folders, in any case and
// with any extension; fixDirectoryName() only catches the exact upper case
// hidden on purpose: the Qt Quick version never shows the controls, so
// isHidden() would be true for every one of them there
bool hiddenOnPurpose(const QWidget* w)
{
  return w->testAttribute(Qt::WA_WState_ExplicitShowHide) &&
         w->testAttribute(Qt::WA_WState_Hidden);
}

bool isReservedDeviceName(const QString& name)
{
  QString stem = name.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
  if (stem.isEmpty()) {
    return false;
  }
  return !fixDirectoryName(stem);
}

// Segoe Fluent Icons code points
constexpr char16_t AddGlyph      = 0xE710;
constexpr char16_t RenameGlyph   = 0xE8AC;
constexpr char16_t EditGlyph     = 0xE70F;  // pencil, for group and notes
constexpr char16_t OpenGlyph     = 0xE838;  // FolderOpen
constexpr char16_t DocumentGlyph = 0xE8A5;
constexpr char16_t DeleteGlyph   = 0xE74D;
constexpr char16_t HelpGlyph     = 0xE897;
constexpr char16_t GameGlyph     = 0xE7FC;
constexpr char16_t DriveGlyph    = 0xE88E;  // USB, a portable folder
constexpr char16_t FolderGlyph   = 0xE8B7;
constexpr char16_t LibraryGlyph  = 0xE8F1;
constexpr char16_t HomeGlyph     = 0xE80F;
constexpr char16_t PeopleGlyph   = 0xE716;
constexpr char16_t SizeGlyph     = 0xEDA2;  // HardDrive
constexpr char16_t CopyGlyph     = 0xE8C8;
constexpr char16_t PinGlyph      = 0xE71B;
constexpr char16_t PlayGlyph     = 0xE768;
constexpr char16_t DocumentOpenGlyph = 0xE8E5;  // OpenFile
constexpr char16_t TagGlyph      = 0xE8EC;
constexpr char16_t NoteGlyph     = 0xE70B;  // QuickNote

using FluentPanels::CaptionRole;
using FluentPanels::ElidedLabel;
using FluentPanels::glyphLabel;
using FluentPanels::HeaderRole;
constexpr int IndexRole   = Qt::UserRole + 2;  // the instance's index, -1 on a heading
constexpr int GroupRole   = Qt::UserRole + 4;  // a heading's group name
constexpr int NotesRole   = Qt::UserRole + 5;  // searched along with the name

// when the instance was last used: its settings and its log are written
// while it runs; "today at 13:20", "yesterday", "3 days ago" or a date like
// the main window's "Last played"
QDateTime lastUsedTime(const Instance& i)
{
  QDateTime newest;
  for (const QString& file :
       {i.iniPath(), QDir(i.directory()).filePath(QStringLiteral("logs/mo_interface.log"))}) {
    const QDateTime modified = QFileInfo(file).lastModified();
    if (modified.isValid() && (!newest.isValid() || modified > newest)) {
      newest = modified;
    }
  }
  return newest;
}

QString lastUsed(const Instance& i)
{
  const QDateTime newest = lastUsedTime(i);
  if (!newest.isValid()) {
    return {};
  }

  auto tr = [](const char* text) {
    return QCoreApplication::translate("InstanceManagerDialog", text);
  };
  const qint64 days = newest.date().daysTo(QDate::currentDate());
  if (days == 0) {
    return tr("today at %1").arg(QLocale().toString(newest.time(), QLocale::ShortFormat));
  } else if (days == 1) {
    return tr("yesterday");
  } else if (days < 7) {
    return tr("%1 days ago").arg(days);
  }
  return QLocale().toString(newest.date(), QLocale::ShortFormat);
}

// what the user keeps about an instance (its group, its notes), in the
// global settings so it is there whether the instance is open or not
QString instanceValue(const QString& section, const QString& identifier)
{
  return GlobalSettings::instanceValue(section, identifier);
}

void setInstanceValue(const QString& section, const QString& identifier,
                      const QString& value)
{
  GlobalSettings::setInstanceValue(section, identifier, value);
}

const QString GroupsSection = QStringLiteral("InstanceGroups");
const QString NotesSection  = QStringLiteral("InstanceNotes");

QString instanceGroup(const QString& identifier)
{
  return instanceValue(GroupsSection, identifier);
}

void setInstanceGroup(const QString& identifier, const QString& group)
{
  setInstanceValue(GroupsSection, identifier, group);
}

// a group and notes follow an instance that was renamed or copied, and go
// away with it when it is deleted
void moveInstanceValues(const QString& from, const QString& to, bool keepSource)
{
  for (const QString& section : {GroupsSection, NotesSection}) {
    const QString value = instanceValue(section, from);
    if (!keepSource) {
      setInstanceValue(section, from, {});
    }
    if (!to.isEmpty() || !value.isEmpty()) {
      setInstanceValue(section, to, value);
    }
  }
}

// points the paths of an instance's settings file that lead into `source`
// at `destination` instead (a duplicated or renamed instance folder); false
// when the file couldn't be read or written, in which case it is unchanged
bool retargetInstancePaths(const QString& ini, const QString& source,
                           const QString& destination)
{
  QFile file(ini);
  if (!file.open(QIODevice::ReadOnly)) {
    log::error("can't read {} to update its paths: {}", ini, file.errorString());
    return false;
  }

  bool byteArrays = false;
  {
    QString contents = QString::fromUtf8(file.readAll());
    file.close();
    const QString forward = source;
    QString escaped       = QDir::toNativeSeparators(source);
    escaped.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
    // only whole folder names: ...\Skyrim must not turn ...\Skyrim SE into
    // ...\Skyrim copy SE
    auto replaceFolder = [](QString& text, const QString& from, const QString& to) {
      QString result;
      qsizetype position = 0;
      for (;;) {
        const qsizetype found = text.indexOf(from, position, Qt::CaseInsensitive);
        if (found < 0) {
          break;
        }
        const qsizetype end = found + from.size();
        const QChar next    = end < text.size() ? text.at(end) : QChar(u'\n');
        result += text.mid(position, found - position);
        const bool boundary = next == u'/' || next == u'\\' || next == u'"' ||
                              next == u'\n' || next == u'\r';
        result += boundary ? to : text.mid(found, from.size());
        position = end;
      }
      result += text.mid(position);
      text = result;
    };
    // a @ByteArray(...) value (gamePath) keeps its bytes escaped in the file
    // (\xNN for anything past ASCII): those lines are left out here and
    // rewritten below through QSettings
    QStringList lines = contents.split(QLatin1Char('\n'));
    for (QString& line : lines) {
      if (line.contains(QStringLiteral("@ByteArray("))) {
        byteArrays = true;
        continue;
      }
      for (const auto& [from, to] :
           {std::pair{forward, QDir::cleanPath(destination)},
            std::pair{escaped, QDir::toNativeSeparators(QDir::cleanPath(destination))
                                   .replace(QStringLiteral("\\"), QStringLiteral("\\\\"))}}) {
        replaceFolder(line, from, to);
      }
    }
    contents = lines.join(QLatin1Char('\n'));
    // written whole or not at all, and on disk before the list reads the
    // instance back
    QSaveFile out(ini);
    const QByteArray bytes = contents.toUtf8();
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() ||
        !out.commit()) {
      log::error("can't write {} to update its paths: {}", ini, out.errorString());
      return false;
    }
  }

  // the byte array values, as the UTF-8 text MO2 stores in them
  if (byteArrays) {
    QSettings settings(ini, QSettings::IniFormat);
    const QString from = QDir::cleanPath(source);
    const QString to   = QDir::cleanPath(destination);
    for (const QString& key : settings.allKeys()) {
      const QVariant v = settings.value(key);
      if (v.typeId() != QMetaType::QByteArray) {
        continue;
      }
      const QString text  = QString::fromUtf8(v.toByteArray());
      const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(text));
      if (clean.compare(from, Qt::CaseInsensitive) != 0 &&
          !clean.startsWith(from + QLatin1Char('/'), Qt::CaseInsensitive)) {
        continue;
      }
      QString moved = to + clean.mid(from.size());
      if (text.contains(QLatin1Char('\\'))) {
        moved = QDir::toNativeSeparators(moved);
      }
      settings.setValue(key, moved.toUtf8());
    }
    settings.sync();
    if (settings.status() != QSettings::NoError) {
      log::error("can't write {} to update its paths", ini);
      return false;
    }
  }

  return true;
}

}  // namespace

// returns the icon for the given instance or an empty 32x32 icon if the game
// plugin couldn't be found
//
QIcon instanceIcon(PluginContainer& pc, const Instance& i,
                   const QWidget* themeWidget)
{
  auto* game = InstanceManager::singleton().gamePluginForDirectory(i.directory(), pc);

  if (!game) {
    QPixmap empty(32, 32);
    empty.fill(QColor(0, 0, 0, 0));
    return QIcon(empty);
  }

  // it's possible to have the game installed in a way that the game plugin
  // couldn't auto detect; in this case, the instance would have a valid game
  // directory, but the plugin wouldn't know about it
  //
  // it's also possible, but unlikely, to have multiple installations of the
  // same game that have different icons for the same exe
  //
  // so the game directory specified for the instance needs to be given to the
  // game plugin to get the appropriate icon, but since these game plugin
  // objects are created on startup and are global, they should retain their
  // auto detected path
  //
  // if not, creating a new instance for a specific plugin would use the game
  // directory of the instance for which the icon was most recently shown, which
  // would be really inconsistent
  //
  //
  // this game plugin could also be the currently active plugin for the
  // current instance, which should _definitely_ keep pointing to the same
  // directory as before

  // remember old game directory
  //
  // note that gameDirectory() returns a QDir, which doesn't support empty
  // strings (they get converted to "." automatically!), but the plugin _will_
  // try to return an empty string when the game has not been auto-detected
  //
  // so gameDirectory() _cannot_ reliably be used if `isInstalled()` is false
  const QString old = game->isInstalled() ? game->gameDirectory().path() : "";

  // revert
  Guard g([&] {
    game->setGamePath(old);
  });

  // set directory for this instance
  game->setGamePath(i.gameDirectory());

  return MOBase::makeRunStyleGameIcon(game->gameIcon(), themeWidget,
                                      QSize(36, 36));
}

// pops up a dialog to ask for an instance name when renaming
//
QString getInstanceName(QWidget* parent, const QString& title, const QString& moreText,
                        const QString& label, const QString& parentDirectory,
                        const QString& oldName = {}, const QString& okText = {},
                        bool renaming = true)
{
  FluentContentDialog dlg(parent, QStringLiteral("InstanceNameDialog"), title, moreText);

  auto* caption = new QLabel(label, &dlg);
  caption->setObjectName(QStringLiteral("instanceNameLabel"));
  auto* text = new QLineEdit(oldName, &dlg);
  text->setObjectName(QStringLiteral("instanceNameEdit"));
  text->setPlaceholderText(QObject::tr("Enter an instance name"));
  text->selectAll();
  auto* error = new QLabel(&dlg);
  error->setObjectName(QStringLiteral("instanceNameValidation"));
  error->setWordWrap(true);

  dlg.body()->addWidget(caption);
  dlg.body()->addWidget(text);
  dlg.body()->addWidget(error);
  // a taller window keeps the label right above its field
  dlg.body()->addStretch(1);

  auto* ok     = dlg.addButton(okText.isEmpty() ? QObject::tr("Rename") : okText, true);
  auto* cancel = dlg.addButton(QObject::tr("Cancel"));

  // spaces around the name are dropped, as in the New instance wizard: a
  // leading one would become part of the folder's name
  const auto typed = [text] {
    return text->text().trimmed();
  };

  auto check = [&] {
    bool okay = false;

    if (typed().isEmpty()) {
      error->setText("");
    } else if (!MOBase::validFileName(typed()) || isReservedDeviceName(typed())) {
      error->setText(QObject::tr("Use a name that's a valid folder name."));
    } else {
      const auto name = MOBase::sanitizeFileName(typed());
      // renaming to a different case of the same name is allowed; the same
      // name is not a rename
      const bool sameFolder =
          renaming && name.compare(oldName, Qt::CaseInsensitive) == 0;

      if (renaming && name == oldName) {
        okay = false;
      } else if (!sameFolder && QDir(parentDirectory).exists(name)) {
        error->setText(QObject::tr("An instance with this name already exists."));
      } else {
        okay = true;
      }
    }

    error->setVisible(!error->text().isEmpty());
    ok->setEnabled(okay);
  };

  QObject::connect(text, &QLineEdit::textChanged, &dlg, check);
  QObject::connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);

  check();

  dlg.resize(480, dlg.sizeHint().height());
  if (dlg.exec() != QDialog::Accepted) {
    return {};
  }

  return MOBase::sanitizeFileName(typed());
}

void showInstanceExample(QWidget* parent)
{
  FluentContentDialog dlg(
      parent, QStringLiteral("InstanceHelpDialog"), QObject::tr("What is an instance?"),
      // plain text, as the other windows' help
      QObject::tr("An instance is its own Mod Organizer workspace. It keeps one game's "
                  "profiles, mods, downloads and settings together, so separate setups "
                  "never mix.") +
          QStringLiteral("\n\n%1: %2\n%3: %4\n%5: %6")
              .arg(QObject::tr("Elden Ring"),
                   QObject::tr("Its mods, profiles and saves stay in this instance."),
                   QObject::tr("Skyrim Special Edition"),
                   QObject::tr("A second instance manages Skyrim without touching Elden Ring."),
                   QObject::tr("Global or portable"),
                   QObject::tr("Global instances are stored in your user folder; portable ones "
                               "live next to Mod Organizer and move with it.")));


  auto* close = dlg.addButton(QObject::tr("Close"), true);
  QObject::connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
  // the wrapped texts are shorter at the final width than at the size hint's
  constexpr int width = 520;
  auto* layout        = dlg.layout();
  dlg.resize(width, layout != nullptr && layout->hasHeightForWidth()
                        ? layout->totalHeightForWidth(width)
                        : dlg.sizeHint().height());
  dlg.exec();
}

void InstanceManagerDialog::stopSizeScan()
{
  if (m_sizeScan) {
    *m_sizeScan = true;
  }
  if (!m_sizeScanDone) {
    return;
  }
  // the scan checks the flag after every file: this is a few milliseconds
  QElapsedTimer waited;
  waited.start();
  while (!*m_sizeScanDone && waited.elapsed() < 2000) {
    QThread::msleep(10);
  }
}

InstanceManagerDialog::~InstanceManagerDialog()
{
  if (m_sizeScan) {
    *m_sizeScan = true;
  }
}

InstanceManagerDialog::InstanceManagerDialog(PluginContainer& pc, QWidget* parent)
    : QDialog(parent), m_pc(pc), m_model(new QStandardItemModel(this)),
      m_restartOnSelect(true),
      m_groupBy(GlobalSettings::value(QStringLiteral("InstanceManager/groupBy"),
                                      QStringLiteral("game"))
                    .toString()),
      m_sortBy(GlobalSettings::value(QStringLiteral("InstanceManager/sortBy"),
                                     QStringLiteral("name"))
                   .toString())
{
  setupUi();
  if (m_headless != nullptr) {
    setupQuick();
  }

  updateInstances();
  updateList();
  m_list->clearSelection();
  m_list->setCurrentIndex(QModelIndex());
  clearData();

  selectActiveInstance();
}

void InstanceManagerDialog::setupUi()
{
  setObjectName(QStringLiteral("InstanceManagerDialog"));
  setWindowTitle(tr("Instances"));
  setMinimumSize(880, 560);
  resize(1000, 680);

  // MO2 Revamped: with Qt Quick on, the controls go in a widget that is never
  // shown (see setupQuick())
  QWidget* host = this;
  if (QuickUi::enabled()) {
    m_headless = new QWidget(this);
    m_headless->setObjectName(QStringLiteral("instanceControls"));
    m_headless->hide();
    host = m_headless;
  }
  auto* layout = new QVBoxLayout(host);
  layout->setContentsMargins(16, 16, 16, 12);
  layout->setSpacing(10);

  auto* body = new QHBoxLayout;
  body->setSpacing(8);
  body->addWidget(createListCard());
  body->addWidget(createDetails(), 1);
  layout->addLayout(body, 1);

  // help on the left, Switch and Close on the right
  auto* footer = new QHBoxLayout;
  footer->setSpacing(8);
  auto* help = new QToolButton(this);
  help->setObjectName(QStringLiteral("instanceHelpButton"));
  help->setText(tr("What is an instance?"));
  help->setIcon(FluentIcons::glyph(HelpGlyph, FluentIcons::Tone::Muted));
  help->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  help->setAutoRaise(true);
  help->setCursor(Qt::PointingHandCursor);
  footer->addWidget(help);
  footer->addStretch(1);

  m_switch = new QPushButton(this);
  m_switch->setObjectName(QStringLiteral("switchToInstance"));
  m_switch->setProperty("fluentPrimary", true);
  m_switch->setAutoDefault(false);
  m_switch->setToolTip(tr("Restart Mod Organizer with this instance"));
  auto* close = new QPushButton(tr("Close"), this);
  close->setMinimumWidth(102);
  close->setObjectName(QStringLiteral("close"));
  close->setAutoDefault(false);
  footer->addWidget(m_switch);
  footer->addWidget(close);
  layout->addLayout(footer);

  connect(help, &QToolButton::clicked, this, [this] {
    showInstanceExample(this);
  });

  // keyboard: Enter opens (the list does that), F2 renames, Delete deletes,
  // Ctrl+D duplicates, Ctrl+N creates and Ctrl+F searches; each only does
  // what its button could do right now
  auto shortcut = [this](const QKeySequence& keys, auto action) {
    auto* sc = new QShortcut(keys, this);
    sc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(sc, &QShortcut::activated, this, action);
  };
  auto when = [](QWidget* button, void (InstanceManagerDialog::*slot)(),
                 InstanceManagerDialog* self) {
    return [button, slot, self] {
      if (button->isEnabled() && !hiddenOnPurpose(button)) {
        (self->*slot)();
      }
    };
  };
  shortcut(QKeySequence(Qt::Key_F2), when(m_rename, &InstanceManagerDialog::rename, this));
  shortcut(QKeySequence(Qt::Key_Delete),
           when(m_delete, &InstanceManagerDialog::deleteInstance, this));
  shortcut(QKeySequence(Qt::CTRL | Qt::Key_D),
           when(m_duplicate, &InstanceManagerDialog::duplicateInstance, this));
  shortcut(QKeySequence(Qt::CTRL | Qt::Key_N),
           when(m_new, &InstanceManagerDialog::createNew, this));
  shortcut(QKeySequence::Find, [this] {
    if (m_quick != nullptr) {
      m_quick->openSearch();
      return;
    }
    m_filter->setVisible(true);
    m_filter->setFocus();
    m_filter->selectAll();
  });
  connect(m_switch, &QPushButton::clicked, this,
          &InstanceManagerDialog::openSelectedInstance);
  connect(close, &QPushButton::clicked, this, &QDialog::close);
}

bool InstanceManagerDialog::setupQuick()
{
  m_quick    = new InstancesQuickBridge(this);
  auto* view = m_quick->createView(this);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  if (view == nullptr) {
    // the Widgets version after all
    delete m_quick;
    m_quick = nullptr;
    layout->addWidget(m_headless);
    m_headless->show();
    m_headless = nullptr;
    return false;
  }
  layout->addWidget(view);
  view->setFocus();
  // tall enough for every details row, as the Widgets version, unless the
  // screen is shorter: then they scroll
  const QScreen* screen = QGuiApplication::primaryScreen();
  const int available   = screen != nullptr ? screen->availableGeometry().height() : 1000;
  view->setMinimumHeight(qMin(800, available - 80));
  return true;
}

void InstanceManagerDialog::quickChanged()
{
  if (m_quick != nullptr) {
    m_quick->scheduleSync();
  }
}

QWidget* InstanceManagerDialog::createListCard()
{
  auto* card = new QFrame(this);
  card->setObjectName(QStringLiteral("instanceListCard"));
  card->setProperty("fluentCard", true);
  card->setFixedWidth(260);

  auto* layout = new QVBoxLayout(card);
  layout->setContentsMargins(8, 10, 8, 8);
  layout->setSpacing(6);

  auto* title = new QHBoxLayout;
  title->setContentsMargins(6, 0, 6, 2);
  auto* heading = new QLabel(tr("Instances"), card);
  heading->setObjectName(QStringLiteral("fluentCardTitle"));
  m_listCount = new QLabel(card);
  m_listCount->setObjectName(QStringLiteral("fluentStatCaption"));
  // at the top of its row: the group button beside it makes the row taller
  title->addWidget(heading, 0, Qt::AlignTop);
  title->addStretch(1);
  title->addWidget(m_listCount);

  // says how the list is grouped; its menu changes the grouping and order
  m_view = new QToolButton(card);
  m_view->setObjectName(QStringLiteral("instanceViewButton"));
  m_view->setAutoRaise(true);
  m_view->setToolTip(tr("Group and sort the instances"));
  m_view->setCursor(Qt::PointingHandCursor);
  m_view->setPopupMode(QToolButton::InstantPopup);
  m_view->setProperty("fluentKeepStyle", true);
  auto* viewMenu = new QMenu(m_view);
  m_view->setMenu(viewMenu);
  FluentMotion::animateMenuChevron(m_view);
  title->addWidget(m_view);
  layout->addLayout(title);

  // the menu is built when it opens, so its checks follow the current choice
  connect(viewMenu, &QMenu::aboutToShow, this, [this, viewMenu] {
    viewMenu->clear();
    auto addChoices = [&](const QString& section, QString& current, const char* key,
                          const std::vector<std::pair<QString, QString>>& choices) {
      // the theme hides section titles, so the title is a dimmed entry
      if (!viewMenu->isEmpty()) {
        viewMenu->addSeparator();
      }
      viewMenu->addAction(section)->setEnabled(false);
      auto* group = new QActionGroup(viewMenu);
      for (const auto& [value, text] : choices) {
        auto* action = viewMenu->addAction(text);
        action->setCheckable(true);
        action->setChecked(current == value);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, &current, key, value = value] {
          current = value;
          GlobalSettings::setValue(QString::fromLatin1(key), value);
          updateList();
        });
      }
    };
    addChoices(tr("Group by"), m_groupBy, "InstanceManager/groupBy",
               {{QStringLiteral("game"), tr("Game")},
                {QStringLiteral("custom"), tr("My groups")},
                {QStringLiteral("storage"), tr("Storage")},
                {QStringLiteral("none"), tr("No groups")}});
    addChoices(tr("Sort by"), m_sortBy, "InstanceManager/sortBy",
               {{QStringLiteral("name"), tr("Name")},
                {QStringLiteral("used"), tr("Last used")}});
    if (!InstanceManager::singleton().isEldenRingOnlyPortableMode()) {
      viewMenu->addSeparator();
      viewMenu->addAction(tr("Find Nolvus instances in a folder…"), this,
                          &InstanceManagerDialog::findNolvusElsewhere);
    }
    FluentIcons::apply(viewMenu);
  });

  // only shown when there are enough instances to need it
  m_filter = new QLineEdit(card);
  m_filter->setObjectName(QStringLiteral("instanceFilter"));
  m_filter->setPlaceholderText(tr("Search instances"));
  m_filter->setClearButtonEnabled(true);
  layout->addWidget(m_filter);
  connect(m_filter, &QLineEdit::textChanged, this, &InstanceManagerDialog::applyFilter);

  m_list = new QListView(card);
  m_list->setObjectName(QStringLiteral("instanceList"));
  m_list->setModel(m_model);
  m_list->setItemDelegate(new FluentPanels::RowDelegate(m_list));
  m_list->setFrameShape(QFrame::NoFrame);
  m_list->setMouseTracking(true);
  m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_list->setAccessibleName(tr("Instances"));
  m_list->setContextMenuPolicy(Qt::CustomContextMenu);
  layout->addWidget(m_list, 1);
  connect(m_list, &QListView::customContextMenuRequested, this,
          &InstanceManagerDialog::showListMenu);

  // MO2 Revamped: the Nolvus instances found that aren't linked yet
  m_nolvusCard = new QFrame(card);
  m_nolvusCard->setObjectName(QStringLiteral("nolvusCard"));
  auto* nolvusLayout = new QVBoxLayout(m_nolvusCard);
  nolvusLayout->setContentsMargins(6, 4, 6, 4);
  nolvusLayout->setSpacing(4);
  auto* nolvusTitle = new QLabel(tr("Found in Nolvus"), m_nolvusCard);
  nolvusTitle->setObjectName(QStringLiteral("fluentStatCaption"));
  nolvusLayout->addWidget(nolvusTitle);
  m_nolvusRows = new QVBoxLayout;
  m_nolvusRows->setSpacing(4);
  nolvusLayout->addLayout(m_nolvusRows);
  m_nolvusCard->hide();
  layout->addWidget(m_nolvusCard);

  m_new = new QPushButton(FluentIcons::glyph(AddGlyph), tr("New instance"), card);
  m_new->setObjectName(QStringLiteral("createNew"));
  m_new->setAutoDefault(false);
  m_new->setToolTip(tr("Create an instance for another game or setup (Ctrl+N)"));
  m_new->setVisible(!InstanceManager::singleton().isEldenRingOnlyPortableMode());
  layout->addWidget(m_new);

  connect(m_new, &QPushButton::clicked, this, &InstanceManagerDialog::createNew);
  connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          &InstanceManagerDialog::onSelection);
  connect(m_list, &QListView::activated, this, &InstanceManagerDialog::openSelectedInstance);

  return card;
}

QWidget* InstanceManagerDialog::createDetails()
{
  m_detailsStack = new QStackedWidget(this);
  m_detailsStack->setObjectName(QStringLiteral("instanceDetailsStack"));

  // nothing selected
  auto* empty = new QFrame(m_detailsStack);
  empty->setProperty("fluentCard", true);
  auto* emptyLayout = new QVBoxLayout(empty);
  m_emptyText = new QLabel(empty);
  m_emptyText->setObjectName(QStringLiteral("instanceEmptyText"));
  m_emptyText->setAlignment(Qt::AlignCenter);
  m_emptyText->setWordWrap(true);
  emptyLayout->addWidget(m_emptyText);
  m_detailsStack->addWidget(empty);

  auto* card = new QFrame(m_detailsStack);
  card->setObjectName(QStringLiteral("instanceDetailsCard"));
  card->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(card);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  // the name, its game, storage and last use below it, and the pencil to
  // rename it
  auto* head = new QHBoxLayout;
  head->setContentsMargins(18, 14, 12, 14);
  head->setSpacing(10);
  auto* names = new QVBoxLayout;
  names->setSpacing(2);
  m_name = new QLabel(card);
  m_name->setObjectName(QStringLiteral("instanceDetailName"));
  m_caption = new QLabel(card);
  m_caption->setObjectName(QStringLiteral("instanceDetailCaption"));
  names->addWidget(m_name);
  names->addWidget(m_caption);
  head->addLayout(names, 1);
  m_rename = new QToolButton(card);
  m_rename->setObjectName(QStringLiteral("instanceIconButton"));
  m_rename->setIcon(FluentIcons::glyph(RenameGlyph));
  m_rename->setAutoRaise(true);
  m_rename->setAccessibleName(tr("Rename"));
  m_rename->setCursor(Qt::PointingHandCursor);
  head->addWidget(m_rename, 0, Qt::AlignVCenter);
  layout->addLayout(head);
  connect(m_rename, &QToolButton::clicked, this, &InstanceManagerDialog::rename);

  // the rows scroll when the window is too short for all of them
  auto* scroll = new QScrollArea(card);
  scroll->setObjectName(QStringLiteral("instanceDetailsScroll"));
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  auto* rows = new QWidget(scroll);
  rows->setObjectName(QStringLiteral("instanceDetailRows"));
  auto* rowsLayout = new QVBoxLayout(rows);
  rowsLayout->setContentsMargins(0, 0, 0, 0);
  rowsLayout->setSpacing(0);
  scroll->setWidget(rows);
  layout->addWidget(scroll, 1);

  m_locationRow = addDetailRow(rows, FolderGlyph, tr("Instance folder"),
                               tr("Open the instance folder"));
  m_baseRow = addDetailRow(rows, LibraryGlyph, tr("Mod data"), tr("Open the mod data folder"));
  m_gameRow = addDetailRow(rows, GameGlyph, tr("Game folder"), tr("Open the game folder"));
  m_profilesRow = addDetailRow(rows, PeopleGlyph, tr("Profiles"), tr("Open the profiles folder"));
  m_sizeRow     = addDetailRow(rows, SizeGlyph, tr("Size on disk"), {});
  m_iniRow      = addDetailRow(rows, DocumentGlyph, tr("Configuration file"),
                               tr("Open ModOrganizer.ini in its editor"), DocumentOpenGlyph);
  m_storageRow  = addDetailRow(rows, HomeGlyph, tr("Storage"), {});
  m_groupRow    = addDetailRow(rows, TagGlyph, tr("Group"), tr("Move to another group"),
                               EditGlyph);
  m_notesRow    = addDetailRow(rows, NoteGlyph, tr("Notes"), tr("Edit the notes"), EditGlyph);
  rowsLayout->addStretch(1);

  // the rows only scroll when the screen is too short for all of them
  const QScreen* screen = QGuiApplication::primaryScreen();
  const int available   = screen != nullptr ? screen->availableGeometry().height() : 1000;
  scroll->setMinimumHeight(qMin(rows->sizeHint().height(), available - 330));

  connect(m_locationRow.action, &QToolButton::clicked, this,
          &InstanceManagerDialog::exploreLocation);
  connect(m_baseRow.action, &QToolButton::clicked, this,
          &InstanceManagerDialog::exploreBaseDirectory);
  connect(m_gameRow.action, &QToolButton::clicked, this, &InstanceManagerDialog::exploreGame);
  connect(m_profilesRow.action, &QToolButton::clicked, this, [this] {
    if (const auto* i = singleSelection()) {
      Settings s(i->iniPath());
      shell::Explore(s.paths().profiles());
    }
  });
  connect(m_iniRow.action, &QToolButton::clicked, this, &InstanceManagerDialog::openINI);
  connect(m_groupRow.action, &QToolButton::clicked, this,
          &InstanceManagerDialog::changeGroup);
  connect(m_notesRow.action, &QToolButton::clicked, this, &InstanceManagerDialog::editNotes);

  // copy and shortcut on the left, delete on the right
  auto* actions = new QFrame(card);
  actions->setObjectName(QStringLiteral("fluentSettingRow"));
  auto* actionsLayout = new QHBoxLayout(actions);
  actionsLayout->setContentsMargins(12, 12, 12, 12);
  actionsLayout->setSpacing(8);
  const bool isolated = InstanceManager::singleton().isEldenRingOnlyPortableMode();
  m_duplicate = new QPushButton(FluentIcons::glyph(CopyGlyph), tr("Duplicate"), actions);
  m_duplicate->setObjectName(QStringLiteral("duplicateInstance"));
  m_duplicate->setAutoDefault(false);
  m_duplicate->setVisible(!isolated);
  m_shortcut = new QPushButton(FluentIcons::glyph(PinGlyph), tr("Desktop shortcut"), actions);
  m_shortcut->setObjectName(QStringLiteral("instanceShortcut"));
  m_shortcut->setAutoDefault(false);
  m_delete = new QPushButton(FluentIcons::glyph(DeleteGlyph, FluentIcons::Tone::Critical),
                             tr("Delete instance"), actions);
  m_delete->setObjectName(QStringLiteral("deleteInstance"));
  m_delete->setAutoDefault(false);
  m_delete->setVisible(!isolated);
  actionsLayout->addWidget(m_duplicate);
  actionsLayout->addWidget(m_shortcut);
  actionsLayout->addStretch(1);
  actionsLayout->addWidget(m_delete);
  layout->addWidget(actions);
  connect(m_duplicate, &QPushButton::clicked, this, &InstanceManagerDialog::duplicateInstance);
  connect(m_shortcut, &QPushButton::clicked, this, &InstanceManagerDialog::toggleShortcut);
  connect(m_delete, &QPushButton::clicked, this, &InstanceManagerDialog::deleteInstance);

  m_detailsStack->addWidget(card);
  return m_detailsStack;
}

InstanceManagerDialog::DetailRow
InstanceManagerDialog::addDetailRow(QWidget* parent, char16_t glyph, const QString& title,
                                    const QString& tip, char16_t actionGlyph)
{
  // a Settings row: glyph, title with the value below it, and a button that
  // opens it when there is something to open
  const auto shared = FluentPanels::addDetailRow(parent, glyph, title, tip, actionGlyph);
  DetailRow row;
  row.value       = shared.value;
  row.action      = shared.action;
  row.title       = title;
  row.glyph       = glyph;
  row.actionGlyph = tip.isEmpty() ? 0 : actionGlyph;
  return row;
}

void InstanceManagerDialog::showListMenu(const QPoint& pos)
{
  showRowMenu(m_list->indexAt(pos), m_list->viewport()->mapToGlobal(pos));
}

void InstanceManagerDialog::showRowMenu(const QModelIndex& index, const QPoint& globalPos)
{
  if (!index.isValid()) {
    return;
  }
  if (index.data(HeaderRole).toBool()) {
    showGroupMenu(index.data(GroupRole).toString(), globalPos);
    return;
  }
  select(static_cast<std::size_t>(index.data(IndexRole).toInt()));
  const auto* i = singleSelection();
  if (!i) {
    return;
  }

  // the same actions as the buttons, in the same states
  QMenu menu(this);
  auto add = [&](char16_t glyph, const QString& text, const QWidget* twin, auto slot,
                 const QKeySequence& keys = {}) {
    // the key shows at the menu's right edge; the dialog's own shortcut
    // handles it, a second one on the action would make both ambiguous
    const QString label =
        keys.isEmpty() ? text
                       : text + QLatin1Char('	') + keys.toString(QKeySequence::NativeText);
    auto* action = menu.addAction(FluentIcons::glyph(glyph), label, this, slot);
    action->setEnabled(twin == nullptr || twin->isEnabled());
    action->setVisible(twin == nullptr || !hiddenOnPurpose(twin));
    return action;
  };
  add(PlayGlyph, m_switch->text(), m_switch, &InstanceManagerDialog::openSelectedInstance,
      QKeySequence(Qt::Key_Enter));
  menu.addSeparator();
  add(RenameGlyph, tr("Rename…"), m_rename, &InstanceManagerDialog::rename,
      QKeySequence(Qt::Key_F2));
  add(CopyGlyph, tr("Duplicate…"), m_duplicate, &InstanceManagerDialog::duplicateInstance,
      QKeySequence(Qt::CTRL | Qt::Key_D));
  add(PinGlyph, m_shortcut->text(), m_shortcut, &InstanceManagerDialog::toggleShortcut);
  add(TagGlyph, tr("Move to group\u2026"), nullptr, &InstanceManagerDialog::changeGroup);
  add(NoteGlyph, tr("Edit notes\u2026"), nullptr, &InstanceManagerDialog::editNotes);
  if (Nolvus::isLinked(i->iniPath())) {
    add(CopyGlyph, tr("Copy Nolvus' profiles again…"), nullptr,
        &InstanceManagerDialog::copyNolvusProfilesAgain);
    add(CopyGlyph, tr("Transfer to MO2 Revamped…"), nullptr,
        &InstanceManagerDialog::transferSelectedNolvus);
  }
  if (Nolvus::canUndoTransfer(i->directory())) {
    add(CopyGlyph, tr("Undo the Nolvus transfer…"), nullptr,
        &InstanceManagerDialog::undoNolvusTransfer);
  }
  menu.addSeparator();

  // every folder of the instance, as the main window's Open folder lists them
  auto* folders = menu.addMenu(menuGlyph(MenuGlyphs::Folder), tr("Open folder"));
  {
    const Settings settings(i->iniPath());
    auto addFolder = [&](const QString& text, const QString& path) {
      auto* action = folders->addAction(text, this, [path] {
        shell::Explore(path);
      });
      action->setEnabled(!path.isEmpty() && QDir(path).exists());
    };
    addFolder(tr("Instance"), i->directory());
    addFolder(tr("Mod data"), settings.paths().base());
    addFolder(tr("Downloads"), settings.paths().downloads());
    addFolder(tr("Mods"), settings.paths().mods());
    addFolder(tr("Profiles"), settings.paths().profiles());
    addFolder(tr("Overwrite"), settings.paths().overwrite());
    addFolder(tr("Game"), i->gameDirectory());
    folders->addSeparator();
    folders->addAction(tr("ModOrganizer.ini"), this, &InstanceManagerDialog::openINI);
  }
  // the same Copy submenu as the other lists
  addCopyMenu(&menu, {{tr("Name"), i->displayName()},
                      {tr("Folder path"), QDir::toNativeSeparators(i->directory())},
                      {tr("ModOrganizer.ini"), QDir::toNativeSeparators(i->iniPath())}});
  menu.addSeparator();
  add(DeleteGlyph, tr("Delete instance…"), m_delete, &InstanceManagerDialog::deleteInstance,
      QKeySequence(Qt::Key_Delete));

  FluentIcons::apply(&menu);
  menu.exec(globalPos);
}

void InstanceManagerDialog::showEvent(QShowEvent* e)
{
  // there might not be a global Settings object if this is called on startup
  // when there's no current instance
  const auto* s = Settings::maybeInstance();

  if (s) {
    s->geometry().restoreGeometry(this);
  }

  // never shorter than the details need, so their rows don't scroll; a size
  // saved before the rows were added grows to fit
  // (a minimum height grows a shorter window by itself)
  setMinimumHeight(qMax(560, layout()->minimumSize().height()));

  // MO2 Revamped: DialogPlacement keeps the grown window inside its
  // screen before its first frame; moving it here, a moment later, made it
  // jump

  QDialog::showEvent(e);
}

void InstanceManagerDialog::done(int r)
{
  // there might not be a global Settings object if this is called on startup
  // when there's no current instance
  auto* s = Settings::maybeInstance();

  if (s) {
    s->geometry().saveGeometry(this);
  }

  QDialog::done(r);
}

void InstanceManagerDialog::updateInstances()
{
  auto& m = InstanceManager::singleton();

  m_instances.clear();

  for (auto&& d : m.portableInstancePaths()) {
    m_instances.push_back(std::make_unique<Instance>(d, true));
  }

  for (auto&& d : m.globalInstancePaths()) {
    m_instances.push_back(std::make_unique<Instance>(d, false));
  }

  // Keep portable storage together, with the legacy root entry first.
  std::sort(m_instances.begin(), m_instances.end(), [](auto&& a, auto&& b) {
    if (a->isPortable() != b->isPortable()) {
      return a->isPortable();
    }

    const auto root = InstanceManager::singleton().portablePath();
    const auto normalizedRoot =
        QDir::cleanPath(QDir::fromNativeSeparators(root)).toCaseFolded();
    const auto normalizedA = QDir::cleanPath(
                                 QDir::fromNativeSeparators(a->directory()))
                                 .toCaseFolded();
    const auto normalizedB = QDir::cleanPath(
                                 QDir::fromNativeSeparators(b->directory()))
                                 .toCaseFolded();
    const bool aIsRoot = a->isPortable() && normalizedA == normalizedRoot;
    const bool bIsRoot = b->isPortable() && normalizedB == normalizedRoot;
    if (aIsRoot != bIsRoot) {
      return aIsRoot;
    }

    return (MOBase::naturalCompare(a->displayName(), b->displayName()) < 0);
  });

  // read all inis, ignore errors
  m_nolvusLabels.clear();
  for (auto&& i : m_instances) {
    i->readFromIni();
    if (i->isPortable()) {
      if (const auto link = Nolvus::readLink(i->iniPath()); link.valid) {
        m_nolvusLabels.insert(i->directory(), Nolvus::label(link.version, link.variant));
      }
    }
  }

  updateNolvus();
}

void InstanceManagerDialog::updateNolvus()
{
  if (!m_nolvusRows || InstanceManager::singleton().isEldenRingOnlyPortableMode()) {
    return;
  }

  while (auto* item = m_nolvusRows->takeAt(0)) {
    if (auto* w = item->widget()) {
      w->deleteLater();
    }
    delete item;
  }

  QElapsedTimer timer;
  timer.start();
  m_nolvus.clear();
  for (auto& info : Nolvus::findInstances()) {
    if (info.linkedInstance.isEmpty()) {
      m_nolvus.push_back(std::move(info));
    }
  }
  log::debug("Nolvus: {} instances to link found in {} ms", m_nolvus.size(),
             timer.elapsed());

  for (std::size_t k = 0; k < m_nolvus.size(); ++k) {
    const auto& info = m_nolvus[k];
    QStringList parts{Nolvus::label(info.version, info.variant)};
    if (info.modCount > 0) {
      parts << tr("%n mods", nullptr, info.modCount);
    }

    auto* caption = new QLabel(QStringLiteral("<b>%1</b><br>%2")
                                   .arg(info.name.toHtmlEscaped(),
                                        parts.join(QStringLiteral(" · ")).toHtmlEscaped()),
                               m_nolvusCard);
    caption->setWordWrap(true);
    caption->setToolTip(QDir::toNativeSeparators(info.installPath));
    m_nolvusRows->addWidget(caption);

    auto* open = new QPushButton(tr("Open in MO2 Revamped…"), m_nolvusCard);
    open->setObjectName(QStringLiteral("openNolvus"));
    open->setAutoDefault(false);
    open->setToolTip(tr("Make an instance for %1 that uses Nolvus' mods and leaves "
                        "Nolvus' own MO2 as it is")
                         .arg(info.name));
    connect(open, &QPushButton::clicked, this, [this, k] {
      openNolvus(k);
    });
    m_nolvusRows->addWidget(open);

    auto* transfer = new QPushButton(tr("Transfer to MO2 Revamped…"), m_nolvusCard);
    transfer->setObjectName(QStringLiteral("transferNolvus"));
    transfer->setAutoDefault(false);
    transfer->setToolTip(tr("Make %1 a normal instance that owns its mods, profiles and "
                            "stock game: moved, copied or kept in place")
                             .arg(info.name));
    connect(transfer, &QPushButton::clicked, this, [this, k] {
      transferNolvus(k);
    });
    m_nolvusRows->addWidget(transfer);
  }

  // a transfer that was cut off (MO2 closed or crashed during it)
  const auto interrupted = Nolvus::interruptedTransfers();
  for (const QString& dir : interrupted) {
    auto* caption = new QLabel(tr("A Nolvus transfer into %1 didn't finish.")
                                   .arg(QDir::toNativeSeparators(dir)),
                               m_nolvusCard);
    caption->setWordWrap(true);
    m_nolvusRows->addWidget(caption);
    auto* back = new QPushButton(tr("Put everything back…"), m_nolvusCard);
    back->setAutoDefault(false);
    connect(back, &QPushButton::clicked, this, [this, dir] {
      if (QMessageBox::question(
              this, tr("Put everything back"),
              tr("What the transfer into %1 moved goes back to Nolvus, and what it "
                 "copied is deleted.")
                  .arg(QDir::toNativeSeparators(dir)),
              QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok) {
        return;
      }
      // the size scan keeps folders open, and a folder in use can't move back
      stopSizeScan();
      QString error;
      if (!Nolvus::undoTransfer(dir, &error, this)) {
        QMessageBox::warning(this, tr("Put everything back"), error);
      }
      updateInstances();
      updateList();
    });
    m_nolvusRows->addWidget(back);
  }

  m_nolvusCard->setVisible(!m_nolvus.empty() || !interrupted.empty());
  quickChanged();
}

void InstanceManagerDialog::openNolvus(std::size_t index)
{
  if (index >= m_nolvus.size()) {
    return;
  }
  const Nolvus::InstanceInfo info = m_nolvus[index];

  if (!Nolvus::confirmLink(this, info)) {
    return;
  }

  QString error;
  const QString dir = Nolvus::createLinkedInstance(info, &error);
  if (dir.isEmpty()) {
    QMessageBox::warning(this, tr("Open %1").arg(info.name),
                         tr("The instance couldn't be made: %1").arg(error));
    return;
  }

  updateInstances();
  updateList();
  for (std::size_t i = 0; i < m_instances.size(); ++i) {
    if (QDir::cleanPath(m_instances[i]->directory())
            .compare(QDir::cleanPath(dir), Qt::CaseInsensitive) == 0) {
      select(i);
      m_list->scrollTo(m_model->index(rowOf(i), 0));
      openSelectedInstance();
      return;
    }
  }  // cov-exclude: the instance just made is in PortableInstances, which the list reads
}

void InstanceManagerDialog::transferNolvus(std::size_t index)
{
  if (index >= m_nolvus.size()) {
    return;
  }
  Nolvus::TransferSource source;
  source.info = m_nolvus[index];

  const QString dir = Nolvus::runTransferWizard(this, source);
  if (dir.isEmpty()) {
    updateNolvus();
    return;
  }

  updateInstances();
  updateList();
  for (std::size_t i = 0; i < m_instances.size(); ++i) {
    if (QDir::cleanPath(m_instances[i]->directory())
            .compare(QDir::cleanPath(dir), Qt::CaseInsensitive) == 0) {
      select(i);
      m_list->scrollTo(m_model->index(rowOf(i), 0));
      openSelectedInstance();
      return;
    }
  }  // cov-exclude: the folder the wizard made is in PortableInstances, which the list reads
}

void InstanceManagerDialog::transferSelectedNolvus()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }
  if (i->isActive()) {
    QMessageBox::information(this, tr("Transfer to MO2 Revamped"),
                             tr("The instance in use can't be transferred. Open another "
                                "instance first, then do this from its Instances window."));
    return;
  }

  const auto link = Nolvus::readLink(i->iniPath());
  if (!link.valid) {
    return;
  }
  Nolvus::TransferSource source;
  source.linkedInstance   = i->directory();
  source.info.root        = link.root;
  source.info.name        = link.name;
  source.info.version     = link.version;
  source.info.variant     = link.variant;
  source.info.enb         = link.enb;
  source.info.installPath = link.installPath;
  source.info.archivePath = link.archivePath;
  source.info.stockGame   = link.stockGame;
  source.info.mo2Path     = link.mo2Path;
  source.info.modsPath    = link.modsPath;

  stopSizeScan();
  if (!Nolvus::runTransferWizard(this, source).isEmpty()) {
    updateInstances();
    updateList();
  }
}

void InstanceManagerDialog::undoNolvusTransfer()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }
  if (i->isActive()) {
    QMessageBox::information(this, tr("Undo the Nolvus transfer"),
                             tr("The instance in use can't be changed. Open another "
                                "instance first, then do this from its Instances window."));
    return;
  }
  if (QMessageBox::question(
          this, tr("Undo the Nolvus transfer"),
          tr("The folders the transfer moved (mods, overwrite, profiles, stock game, tools, "
             "archives) go back to Nolvus, with any changes made since. %1 stops being an "
             "instance, unless it was linked to Nolvus before: then it is linked again.")
              .arg(i->displayName()),
          QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok) {
    return;
  }
  stopSizeScan();
  QString error;
  QStringList left;
  if (!Nolvus::undoTransfer(i->directory(), &error, this, &left)) {
    QMessageBox::warning(this, tr("Undo the Nolvus transfer"),
                         tr("Some things couldn't be put back:\n%1").arg(error));
  } else if (!left.isEmpty()) {
    QMessageBox::information(
        this, tr("Undo the Nolvus transfer"),
        tr("The folders the transfer copied are still there, and no instance uses them:\n%1")
            .arg(left.join(QLatin1Char('\n'))));
  }
  updateInstances();
  updateList();
}

void InstanceManagerDialog::findNolvusElsewhere()
{
  QString dir = QFileDialog::getExistingDirectory(
      this, tr("Folder the Nolvus Dashboard installed to"), Nolvus::defaultRoot());
  if (dir.isEmpty()) {
    return;
  }

  // the Instances folder or an instance's own folder lead to the same place
  QDir d(dir);
  if (QFileInfo(d.filePath(QStringLiteral("MO2/ModOrganizer.ini"))).isFile()) {
    d.cdUp();
  }
  if (d.dirName().compare(QStringLiteral("Instances"), Qt::CaseInsensitive) == 0) {
    d.cdUp();
  }

  if (!Nolvus::looksLikeRoot(d.absolutePath())) {
    QMessageBox::information(
        this, tr("Nolvus"),
        tr("No Nolvus instance was found in %1. Choose the folder the Nolvus "
           "Dashboard installs to: the one with the Instances folder.")
            .arg(QDir::toNativeSeparators(dir)));
    return;
  }

  Nolvus::addRoot(d.absolutePath());
  updateNolvus();
  if (m_nolvus.empty()) {
    QMessageBox::information(this, tr("Nolvus"),
                             tr("The Nolvus instances in %1 already have an instance "
                                "here.")
                                 .arg(QDir::toNativeSeparators(d.absolutePath())));
  }
}

void InstanceManagerDialog::copyNolvusProfilesAgain()
{
  const auto* i = singleSelection();
  if (!i || !Nolvus::isLinked(i->iniPath())) {
    return;
  }
  if (i->isActive()) {
    QMessageBox::information(this, tr("Copy Nolvus' profiles again"),
                             tr("The profiles of the instance in use can't be replaced. "
                                "Open another instance first, then do this from its "
                                "Instances window."));
    return;
  }

  const auto answer = QMessageBox::question(
      this, tr("Copy Nolvus' profiles again"),
      tr("The profiles of %1 are replaced with a new copy of Nolvus' profiles (after a "
         "Nolvus update, for instance). The saves made here stay in use; the rest of "
         "the current copy is kept beside them, in a profiles-backup folder.")
          .arg(i->displayName()),
      QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel);
  if (answer != QMessageBox::Ok) {
    return;
  }

  stopSizeScan();
  QString error;
  if (!Nolvus::refreshProfiles(i->iniPath(), &error)) {
    QMessageBox::warning(this, tr("Copy Nolvus' profiles again"), error);
  }
}

void InstanceManagerDialog::updateList()
{
  const auto prevSelIndex = singleSelectionIndex();
  const auto* prevSel     = singleSelection();

  m_model->clear();

  // the order inside each group
  std::vector<std::size_t> order(m_instances.size());
  std::iota(order.begin(), order.end(), 0);
  if (m_sortBy == QLatin1String("used")) {
    std::vector<QDateTime> used;
    for (const auto& ii : m_instances) {
      used.push_back(lastUsedTime(*ii));
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      return used[a] > used[b];
    });
  } else {
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      return MOBase::naturalCompare(m_instances[a]->displayName(),
                                    m_instances[b]->displayName()) < 0;
    });
  }

  // the group of each instance; an empty name is "no group", listed last
  auto groupOf = [&](const Instance& ii) -> QString {
    if (m_groupBy == QLatin1String("game")) {
      return ii.gameName().isEmpty() ? tr("Unknown game") : ii.gameName();
    } else if (m_groupBy == QLatin1String("storage")) {
      return ii.isPortable() ? tr("Portable") : tr("Global");
    } else if (m_groupBy == QLatin1String("custom")) {
      return instanceGroup(ii.instanceIdentifier());
    }
    return {};
  };

  QStringList groups;
  std::vector<QString> groupOfIndex(m_instances.size());
  for (std::size_t i = 0; i < m_instances.size(); ++i) {
    groupOfIndex[i] = groupOf(*m_instances[i]);
    if (!groups.contains(groupOfIndex[i])) {
      groups.push_back(groupOfIndex[i]);
    }
  }
  std::sort(groups.begin(), groups.end(), [](const QString& a, const QString& b) {
    if (a.isEmpty() != b.isEmpty()) {
      return b.isEmpty();
    }
    return MOBase::naturalCompare(a, b) < 0;
  });

  // headings only help when there is more than one group, or when the user
  // has made groups of their own
  const bool headings = m_groupBy != QLatin1String("none") &&
                        (groups.size() > 1 || (m_groupBy == QLatin1String("custom") &&
                                               !groups.isEmpty() && !groups[0].isEmpty()));

  std::size_t sel = NoSelection;

  for (const QString& group : groups) {
    std::vector<std::size_t> members;
    for (const auto i : order) {
      if (groupOfIndex[i] == group) {
        members.push_back(i);
      }
    }

    if (headings) {
      auto* heading = new QStandardItem(
          // one arg() call: a "%1" typed in a group name stays as written
          QStringLiteral("%1 (%2)")
              .arg(group.isEmpty() ? tr("No group") : group,
                   QString::number(members.size())));
      heading->setData(true, HeaderRole);
      heading->setData(-1, IndexRole);
      heading->setData(group, GroupRole);
      heading->setFlags(Qt::ItemIsEnabled);
      m_model->appendRow(heading);
    }

    for (const auto i : members) {
      const auto& ii = *m_instances[i];

      QString caption = ii.isPortable() ? tr("Portable") : tr("Global");
      if (const auto nolvus = m_nolvusLabels.constFind(ii.directory());
          nolvus != m_nolvusLabels.constEnd()) {
        caption += QStringLiteral(" · ") + nolvus.value();
      }
      if (ii.isActive()) {
        caption += QStringLiteral(" · ") + tr("current");
      } else if (!ii.gameName().isEmpty() && m_groupBy != QLatin1String("game")) {
        caption += QStringLiteral(" · ") + ii.gameName();
      } else if (const QString used = lastUsed(ii); !used.isEmpty()) {
        caption += QStringLiteral(" · ") + used;
      }

      auto* item = new QStandardItem(ii.displayName());
      item->setIcon(instanceIcon(m_pc, ii, this));
      item->setData(caption, CaptionRole);
      item->setData(static_cast<int>(i), IndexRole);
      item->setData(instanceValue(NotesSection, ii.instanceIdentifier()), NotesRole);
      item->setToolTip(QDir::toNativeSeparators(ii.directory()));
      m_model->appendRow(item);

      if (&ii == prevSel) {
        sel = i;
      }
    }
  }

  m_listCount->setText(QString::number(m_instances.size()));

  const QString grouping = m_groupBy == QLatin1String("custom")    ? tr("My groups")
                           : m_groupBy == QLatin1String("storage") ? tr("By storage")
                           : m_groupBy == QLatin1String("none")    ? tr("All instances")
                                                                   : tr("By game");
  m_view->setText(grouping);
  m_view->setAccessibleName(tr("Grouping: %1").arg(grouping));

  // a short list hides the search, unless Ctrl+F opened it and it is in use
  m_filter->setVisible(m_instances.size() > 6 || m_filter->hasFocus() ||
                       !m_filter->text().isEmpty());
  if (m_quick != nullptr) {
    m_quick->listRefilled();
  }
  if (m_filter->isHidden()) {
    m_filter->clear();
  }

  applyFilter();

  // keep current selection or select the next one if there was a selection;
  // there's no selection when opening the dialog, that's handled in the ctor
  if (prevSelIndex != NoSelection) {
    if (m_instances.empty()) {
      select(-1);
    } else {
      if (sel == NoSelection) {
        // the selection was past the end of what is left: the last one
        sel = m_instances.size() - 1;
      }

      select(sel);
    }
  }
}

int InstanceManagerDialog::rowOf(std::size_t index) const
{
  for (int row = 0; row < m_model->rowCount(); ++row) {
    if (m_model->item(row)->data(IndexRole).toInt() == static_cast<int>(index)) {
      return row;
    }
  }
  return -1;  // cov-exclude: every instance has a row, and only indexes of instances are asked for
}

void InstanceManagerDialog::applyFilter()
{
  // a heading hides when none of its instances match
  const QString text = m_filter->text().trimmed();
  int heading        = -1;
  bool anyShown      = false;
  auto closeHeading  = [&] {
    if (heading >= 0) {
      m_list->setRowHidden(heading, !anyShown);
    }
  };

  for (int row = 0; row < m_model->rowCount(); ++row) {
    const QStandardItem* item = m_model->item(row);
    if (item->data(HeaderRole).toBool()) {
      closeHeading();
      heading  = row;
      anyShown = false;
      continue;
    }
    const bool textMatch =
        text.isEmpty() || item->text().contains(text, Qt::CaseInsensitive) ||
        item->data(CaptionRole).toString().contains(text, Qt::CaseInsensitive) ||
        item->data(NotesRole).toString().contains(text, Qt::CaseInsensitive);
    m_list->setRowHidden(row, !textMatch);
    anyShown |= textMatch;
  }
  closeHeading();
  // QListView keeps hidden rows selected. Do not let Enter, Delete or a
  // detail button act on an instance the search just hid.
  const auto selected = m_list->selectionModel()->selectedIndexes();
  if (!selected.isEmpty() && m_list->isRowHidden(selected.first().row())) {
    m_list->selectionModel()->clear();
  }
  quickChanged();
}

void InstanceManagerDialog::select(std::size_t i)
{
  if (i < m_instances.size()) {
    const int row = rowOf(i);
    // A rename or a new copy can fall outside the current search.
    if (m_list->isRowHidden(row)) {
      m_filter->clear();
    }
    const auto index = m_model->index(row, 0);
    if (m_list->selectionModel()->isSelected(index)) {
      fillData(*m_instances[i]);
    }
    m_list->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
    m_list->scrollTo(index);
  } else {
    clearData();
  }
}

void InstanceManagerDialog::select(const QString& name)
{
  for (std::size_t i = 0; i < m_instances.size(); ++i) {
    if (m_instances[i]->displayName() == name) {
      select(i);
      return;
    }
  }

  // a named portable instance shows as "Portable - name": its folder name
  // matches when no shown name does
  for (std::size_t i = 0; i < m_instances.size(); ++i) {
    if (QFileInfo(m_instances[i]->directory()).fileName() == name) {
      select(i);
      return;
    }
  }

  log::error("can't select instance {}, not in list", name);
}

void InstanceManagerDialog::selectActiveInstance()
{
  const auto active = InstanceManager::singleton().currentInstance();

  if (active) {
    for (std::size_t i = 0; i < m_instances.size(); ++i) {
      if (m_instances[i]->instanceIdentifier() ==
          active->instanceIdentifier()) {
        select(i);

        m_list->scrollTo(m_model->index(rowOf(i), 0));

        return;
      }
    }
  }

  if (!m_instances.empty()) {
    select(0);
    m_list->scrollTo(m_model->index(rowOf(0), 0));
    return;
  }

  clearData();
}

void InstanceManagerDialog::openSelectedInstance()
{
  const auto i = singleSelectionIndex();
  if (i == NoSelection) {
    return;
  }

  const auto& to = *m_instances[i];

  if (to.isActive()) {
    accept();
    return;
  }

  // Enter and a double click do what the button could: no plugin, no opening
  if (!m_switch->isEnabled()) {
    return;
  }

  // removed or moved outside MO2 since the list was filled
  if (!QFileInfo(to.iniPath()).isFile()) {
    QMessageBox::warning(this, tr("Open instance"),
                         tr("This instance's folder or settings file no longer "
                            "exists:\n%1")
                             .arg(QDir::toNativeSeparators(to.iniPath())));
    updateInstances();
    updateList();
    return;
  }

  if (!confirmSwitch(this, to)) {
    return;
  }

  // the current instance only changes once Mod Organizer is sure to close;
  // otherwise the next start would open the other instance unasked
  if (m_restartOnSelect && !ExitModOrganizer(Exit::Restart)) {
    return;
  }

  InstanceManager::singleton().setCurrentInstance(to);

  accept();
}

bool InstanceManagerDialog::confirmSwitch(QWidget* parent, const Instance& to)
{
  // there might not be a global Settings object if this is called on startup
  // when there's no current instance
  auto* s = Settings::maybeInstance();

  // if there is are no settings, no instances are loaded and the confirmation
  // wouldn't make sense
  if (!s) {
    return true;
  }

  if (!s->interface().showChangeGameConfirmation()) {
    // user disabled confirmation
    return true;
  }

  FluentContentDialog dlg(
      parent, QStringLiteral("SwitchInstanceDialog"),
      tr("Restart to open %1?").arg(to.displayName()),
      tr("Mod Organizer closes and opens again with the instance %1. Programs started "
         "from Mod Organizer should be closed first.")
          .arg(to.displayName()));

  auto* dontAsk = new QCheckBox(tr("Don't ask me again"), &dlg);
  dontAsk->setObjectName(QStringLiteral("switchInstanceDontAsk"));
  dlg.body()->addWidget(dontAsk);

  auto* restart = dlg.addButton(tr("Restart"), true);
  auto* cancel  = dlg.addButton(tr("Cancel"));
  QObject::connect(restart, &QPushButton::clicked, &dlg, &QDialog::accept);
  QObject::connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
  dlg.resize(480, dlg.sizeHint().height());

  if (dlg.exec() != QDialog::Accepted) {
    return false;
  }

  if (dontAsk->isChecked()) {
    s->interface().setShowChangeGameConfirmation(false);
  }

  return true;
}

void InstanceManagerDialog::rename()
{
  auto* i = singleSelection();
  if (!i) {
    return;
  }

  const auto selIndex = singleSelectionIndex();

  auto& m = InstanceManager::singleton();
  if (i->isActive()) {
    QMessageBox::information(this, tr("Rename instance"),
                             tr("The active instance cannot be renamed."));
    return;
  }

  const bool isRootPortable =
      i->isPortable() &&
      QDir::cleanPath(QDir::fromNativeSeparators(i->directory()))
              .compare(QDir::cleanPath(QDir::fromNativeSeparators(m.portablePath())),
                       Qt::CaseInsensitive) == 0;
  if (isRootPortable) {
    QMessageBox::information(
        this, tr("Rename instance"),
        tr("The portable instance in the MO2 installation folder cannot be renamed."));
    return;
  }

  // getting new name
  const auto parentDirectory = QFileInfo(i->directory()).dir().absolutePath();
  const auto oldName = QFileInfo(i->directory()).fileName();
  const auto newName = getInstanceName(
      this, tr("Rename instance"), tr("The instance folder is renamed too."),
      tr("Instance name"), parentDirectory, oldName);

  if (newName.isEmpty()) {
    return;
  }

  // renaming
  const QString src = i->directory();

  // another instance using this folder keeps its old path, with empty folders
  QStringList usedBy;
  const QString srcKey = QDir::cleanPath(QDir::fromNativeSeparators(src)).toLower() + "/";
  for (const auto& other : m_instances) {
    if (!other || other.get() == i) {
      continue;
    }
    const Settings s(other->iniPath());
    if (s.iniStatus() != QSettings::NoError) {
      continue;
    }
    for (const QString& used : {s.paths().downloads(), s.paths().mods(), s.paths().profiles(),
                                s.paths().overwrite()}) {
      if (!used.isEmpty() &&
          (QDir::cleanPath(QDir::fromNativeSeparators(used)).toLower() + "/").startsWith(srcKey)) {
        usedBy.append(other->displayName());
        break;
      }
    }
  }
  if (!usedBy.isEmpty()) {
    const auto answer = QMessageBox::warning(
        this, tr("Rename instance"),
        tr("These instances use folders of this one: %1\n\nThey will keep looking in the "
           "old folder and find nothing until their paths are changed. Rename anyway?")
            .arg(usedBy.join(QStringLiteral(", "))),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
      return;
    }
  }
  const QString dest =
      QDir::toNativeSeparators(QFileInfo(src).dir().path() + "/" + newName);

  log::info("renaming {} to {}", src, dest);

  // the desktop shortcut names the instance and opens it by name
  const bool hadShortcut = shortcutExists(*i);

  // MO2 Revamped: the size scan of the selection held folders open inside it
  stopSizeScan();
  const auto r = shell::Rename(QFileInfo(src), QFileInfo(dest), false);

  if (!r) {
    QMessageBox::critical(this, tr("Error"),
                          tr("Failed to rename \"%1\" to \"%2\": %3")
                              .arg(src, dest, r.toString()));

    return;
  }

  // its settings still pointed into the old folder, and so did a Nolvus
  // transfer's record and the linked settings it keeps for an undo
  const QString newIni = QDir(dest).filePath(QFileInfo(i->iniPath()).fileName());
  Nolvus::retargetTransfer(QDir::cleanPath(QDir::fromNativeSeparators(src)),
                           QDir::cleanPath(QDir::fromNativeSeparators(dest)));
  if (QFileInfo(newIni + QStringLiteral(".linked-backup")).isFile()) {
    retargetInstancePaths(newIni + QStringLiteral(".linked-backup"),
                          QDir::cleanPath(QDir::fromNativeSeparators(src)),
                          QDir::fromNativeSeparators(dest));
  }
  if (!retargetInstancePaths(newIni, QDir::cleanPath(QDir::fromNativeSeparators(src)),
                             QDir::fromNativeSeparators(dest))) {
    QMessageBox::warning(
        this, tr("Rename instance"),
        tr("The folder was renamed, but its settings file could not be updated "
           "and may still point to the old folder:\n%1")
            .arg(QDir::toNativeSeparators(newIni)));
  }

  // updating ui; the group follows the new name
  auto newInstance = std::make_unique<Instance>(dest, i->isPortable());
  newInstance->readFromIni();
  moveInstanceValues(i->instanceIdentifier(), newInstance->instanceIdentifier(), false);

  // the old shortcut would open an instance that no longer exists
  if (hadShortcut) {
    env::instanceShortcut(*i).remove(env::Shortcut::Desktop);
    if (!env::instanceShortcut(*newInstance).add(env::Shortcut::Desktop)) {
      log::warn("the desktop shortcut of {} could not be renamed", dest);
    }
  }

  m_instances[selIndex] = std::move(newInstance);
  updateList();
  select(selIndex);
}

void InstanceManagerDialog::exploreLocation()
{
  if (const auto* i = singleSelection()) {
    shell::Explore(i->directory());
  }
}

void InstanceManagerDialog::exploreBaseDirectory()
{
  if (const auto* i = singleSelection()) {
    shell::Explore(i->baseDirectory());
  }
}

void InstanceManagerDialog::exploreGame()
{
  if (const auto* i = singleSelection()) {
    shell::Explore(i->gameDirectory());
  }
}

void InstanceManagerDialog::openINI()
{
  if (const auto* i = singleSelection()) {
    shell::Open(i->iniPath());
  }
}

bool InstanceManagerDialog::rootPortableKeepsGlobalInstances() const
{
  // portable.txt keeps portable mode on by itself
  const QDir install(InstanceManager::singleton().portablePath());
  if (QFileInfo(install.filePath("portable.txt")).isFile()) {
    return false;
  }
  const QDir globals(install.filePath("GlobalInstances"));
  return globals.exists() &&
         !globals.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty();
}

void InstanceManagerDialog::deleteInstance()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }

  if (i->isActive()) {
    QMessageBox::information(this, tr("Delete instance"),
                             tr("The active instance cannot be deleted."));
    return;
  }

  const auto& manager = InstanceManager::singleton();
  if (i->isPortable() &&
      QDir::cleanPath(QDir::fromNativeSeparators(manager.portablePath()))
              .compare(QDir::cleanPath(QDir::fromNativeSeparators(i->directory())),
                       Qt::CaseInsensitive) == 0 &&
      rootPortableKeepsGlobalInstances()) {
    // its ModOrganizer.ini is what puts MO2 in portable mode; without it the
    // instances in GlobalInstances would no longer be listed
    QMessageBox::information(
        this, tr("Delete instance"),
        tr("This portable instance keeps the instances in the GlobalInstances "
           "folder listed, so it can't be deleted."));
    return;
  }

  auto files = i->objectsForDeletion();

  // MO2 Revamped: a Nolvus instance (linked, or kept in place) uses Nolvus'
  // own mods, overwrite, profiles and stock game: nothing inside the Nolvus
  // folders is ever offered for deletion
  const auto link   = Nolvus::readLink(i->iniPath());
  bool keptNolvus   = false;
  if (link.valid) {
    QStringList nolvusFolders;
    for (const QString& f : {link.root, link.installPath, link.archivePath, link.mo2Path,
                             link.transferred ? QString() : link.modsPath,
                             link.transferred ? QString() : link.stockGame}) {
      if (!f.trimmed().isEmpty()) {
        nolvusFolders << Nolvus::cleanPath(f);
      }
    }
    const auto inNolvus = [&](const QString& path) {
      const QString p = Nolvus::cleanPath(path);
      for (const QString& f : nolvusFolders) {
        if (p.compare(f, Qt::CaseInsensitive) == 0 ||
            p.startsWith(f + QLatin1Char('/'), Qt::CaseInsensitive)) {
          return true;
        }
      }
      return false;
    };
    const auto before = files.size();
    files.erase(std::remove_if(files.begin(), files.end(),
                               [&](const Instance::Object& o) {
                                 return inNolvus(o.path);
                               }),
                files.end());
    keptNolvus = files.size() != before;
  }

  FluentContentDialog dlg(
      this, QStringLiteral("DeleteInstanceDialog"),
      tr("Delete %1?").arg(i->displayName()),
      tr("Choose what to remove. Items the instance can't do without stay checked."));

  if (keptNolvus) {
    auto* note = new QLabel(tr("Nolvus' own folders (its mods, profiles, stock game and "
                               "archives) are not listed: they are never deleted from "
                               "here."),
                            &dlg);
    note->setWordWrap(true);
    dlg.body()->addWidget(note);
  }
  if (Nolvus::canUndoTransfer(i->directory())) {
    auto* note = new QLabel(tr("<b>This instance holds the list moved out of Nolvus.</b> "
                               "Deleting its folder deletes those mods and the stock game. "
                               "To give them back to Nolvus, use \"Undo the Nolvus "
                               "transfer\" first."),
                            &dlg);
    note->setWordWrap(true);
    note->setTextFormat(Qt::RichText);
    dlg.body()->addWidget(note);
  }

  // the paths in a card of check box rows
  auto* list = new QFrame(&dlg);
  list->setObjectName(QStringLiteral("deleteInstanceList"));
  auto* listLayout = new QVBoxLayout(list);
  listLayout->setContentsMargins(0, 0, 0, 0);
  listLayout->setSpacing(0);

  QList<std::pair<QCheckBox*, QString>> checks;
  for (const auto& f : files) {
    auto* row = new QFrame(list);
    row->setObjectName(QStringLiteral("fluentSettingRow"));
    if (checks.isEmpty()) {
      row->setProperty("fluentGridRow", true);
    }
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(14, 8, 14, 8);
    auto* check = new QCheckBox(QDir::toNativeSeparators(f.path), row);
    check->setObjectName(QStringLiteral("deleteInstancePathCheck"));
    check->setToolTip(f.path);
    check->setChecked(f.mandatoryDelete);
    check->setEnabled(!f.mandatoryDelete);
    rowLayout->addWidget(check, 1);
    listLayout->addWidget(row);
    checks.append({check, f.path});
  }

  if (checks.isEmpty()) {
    auto* none = new QLabel(tr("No files or folders were found."), list);
    none->setObjectName(QStringLiteral("fluentSettingDescription"));
    none->setContentsMargins(14, 10, 14, 10);
    listLayout->addWidget(none);
  }
  listLayout->addStretch(1);

  auto* scroll = new QScrollArea(&dlg);
  scroll->setObjectName(QStringLiteral("deleteInstanceScroll"));
  scroll->setWidget(list);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  // as tall as its rows, so one folder leaves no empty well below it
  scroll->setFixedHeight(qMin(list->sizeHint().height() + 2, 260));
  dlg.body()->addWidget(scroll, 1);

  enum Choice
  {
    Cancelled = 0,
    Recycle,
    Permanent
  };

  auto* recycle   = dlg.addButton(tr("Move to Recycle Bin"), true);
  auto* permanent = dlg.addButton(tr("Delete permanently"));
  auto* cancel    = dlg.addButton(tr("Cancel"));
  // Enter must not delete an instance
  dlg.askFirst(cancel);
  connect(recycle, &QPushButton::clicked, &dlg, [&dlg] {
    dlg.done(Recycle);
  });
  connect(permanent, &QPushButton::clicked, &dlg, [&dlg] {
    dlg.done(Permanent);
  });
  connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
  dlg.resize(620, dlg.sizeHint().height());

  const auto r = dlg.exec();

  if (r != Recycle && r != Permanent) {
    return;
  }

  // gathering all the selected items
  QStringList selected;

  for (const auto& [check, path] : checks) {
    if (check->isChecked()) {
      selected.append(path);
    }
  }

  if (selected.isEmpty()) {
    QMessageBox::information(this, tr("Delete instance"), tr("Nothing to delete."));

    return;
  }

  // another instance can use folders in this list, such as downloads shared
  // with this instance when it was created; deleting them takes its files too
  {
    auto folderKey = [](const QString& path) {
      QString s = QDir::cleanPath(QDir::fromNativeSeparators(path)).toLower();
      if (!s.endsWith(QLatin1Char('/'))) {
        s += QLatin1Char('/');
      }
      return s;
    };

    QStringList usedElsewhere;
    for (const auto& other : m_instances) {
      if (!other || other.get() == i) {
        continue;
      }

      Settings s(other->iniPath());
      if (s.iniStatus() != QSettings::NoError) {
        continue;
      }

      // MO2 Revamped: also its base and cache folders, and both ways: one of
      // its folders inside a deleted one, or a deleted one inside its folder
      // (downloads in D:\Downloads\Skyrim while it uses D:\Downloads)
      const QStringList used = {s.paths().downloads(), s.paths().mods(),
                                s.paths().profiles(), s.paths().overwrite(),
                                s.paths().cache()};
      // its base only one way: a deleted folder inside another instance's base
      // (portable instances inside the installation's) doesn't take its files
      const QString base = s.paths().base();
      for (const auto& path : selected) {
        const QString root = folderKey(path);
        const bool inside  = std::any_of(used.begin(), used.end(), [&](const QString& u) {
          if (u.isEmpty()) {
            return false;
          }
          const QString other = folderKey(u);
          return other.startsWith(root) || root.startsWith(other);
        }) || (!base.isEmpty() && folderKey(base).startsWith(root));
        if (inside) {
          usedElsewhere.append(tr("%1 (used by %2)")
                                   .arg(QDir::toNativeSeparators(path),
                                        other->displayName()));
        }
      }
    }

    if (!usedElsewhere.isEmpty()) {
      const auto answer = QMessageBox::warning(
          this, tr("Delete instance"),
          tr("Other instances use these folders:\n\n%1\n\nDeleting them also "
             "removes those instances' files. Delete anyway?")
              .arg(usedElsewhere.join(QLatin1Char('\n'))),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
      if (answer != QMessageBox::Yes) {
        return;
      }
    }
  }

  // deleting
  const QString identifier = i->instanceIdentifier();
  const bool hadShortcut   = shortcutExists(*i);
  stopSizeScan();
  const QStringList remaining = doDelete(selected, (r == Recycle));
  if (!remaining.isEmpty()) {
    QStringList shown;
    for (const QString& path : remaining) {
      shown.append(QDir::toNativeSeparators(path));
    }
    QMessageBox::warning(
        this, tr("Delete instance"),
        tr("These were not removed, so the instance keeps its shortcut, group and "
           "notes:\n\n%1")
            .arg(shown.join(QLatin1Char('\n'))));
    // part of it may be gone already: the list shows what is left
    updateInstances();
    updateList();
    return;
  }
  // it would open an instance that no longer exists
  if (hadShortcut) {
    env::instanceShortcut(*i).remove(env::Shortcut::Desktop);
  }
  setInstanceValue(GroupsSection, identifier, {});
  setInstanceValue(NotesSection, identifier, {});

  // updating ui
  updateInstances();
  updateList();
}

void InstanceManagerDialog::setRestartOnSelect(bool b)
{
  m_restartOnSelect = b;

  if (const auto* i = singleSelection()) {
    fillData(*i);
  }
}

QStringList InstanceManagerDialog::doDelete(const QStringList& files, bool recycle)
{
  // logging
  for (auto&& f : files) {
    if (recycle) {
      log::info("will recycle {}", f);
    } else {
      log::info("will delete {}", f);
    }
  }

  const auto result = MOShared::shellRemove(files, recycle, this);
  if (!result.removed()) {
    log::error("failed to delete {}, error {}", result.remaining.join(", "), result.error);
  }

  return result.remaining;
}

void InstanceManagerDialog::onSelection()
{
  const auto i = singleSelectionIndex();
  if (i == NoSelection) {
    clearData();
    return;
  }

  fillData(*m_instances[i]);
}

void InstanceManagerDialog::createNew()
{
  if (InstanceManager::singleton().isEldenRingOnlyPortableMode()) {
    return;
  }

  // there might not be settings available; the dialog can be shown when the
  // last selected instance doesn't exist anymore
  CreateInstanceDialog dlg(m_pc, Settings::maybeInstance(), this);

  if (dlg.exec() != QDialog::Accepted) {
    return;
  }

  if (dlg.switching()) {
    // restarting MO
    accept();
    return;
  }

  updateInstances();
  updateList();

  const auto info = dlg.creationInfo();
  Instance created(info.dataPath, info.type == CreateInstanceDialog::Portable);
  for (std::size_t i = 0; i < m_instances.size(); ++i) {
    if (m_instances[i]->instanceIdentifier() ==
        created.instanceIdentifier()) {
      select(i);
      break;
    }
  }
}

std::size_t InstanceManagerDialog::singleSelectionIndex() const
{
  const auto sel = m_list->selectionModel()->selectedIndexes();

  if (sel.size() != 1) {
    return NoSelection;
  }

  const int index = sel[0].data(IndexRole).toInt();
  return index < 0 ? NoSelection : static_cast<std::size_t>(index);
}

const Instance* InstanceManagerDialog::singleSelection() const
{
  // the selection can still be the previous list's while the list is rebuilt:
  // an index past the instances there are now is no instance
  const auto i = singleSelectionIndex();
  if (i == NoSelection || i >= m_instances.size()) {
    return nullptr;
  }

  return m_instances[i].get();
}

void InstanceManagerDialog::fillData(const Instance& ii)
{
  m_detailsStack->setCurrentIndex(1);

  const auto& m     = InstanceManager::singleton();
  const bool active = ii.isActive();
  auto setValue     = [](DetailRow& row, const QString& text, const QString& tone = {}) {
    static_cast<ElidedLabel*>(row.value)->setFullText(text);
    if (row.value->property("tone").toString() != tone) {
      row.value->setProperty("tone", tone);
      row.value->style()->unpolish(row.value);
      row.value->style()->polish(row.value);
    }
  };

  // name and caption: game, storage, and when it was last used
  m_name->setText(ii.displayName());
  QStringList caption;
  if (!ii.gameName().isEmpty()) {
    caption << ii.gameName();
  }
  caption << (ii.isPortable() ? tr("Portable") : tr("Global"));
  if (const auto nolvus = m_nolvusLabels.constFind(ii.directory());
      nolvus != m_nolvusLabels.constEnd()) {
    caption << nolvus.value();
  }
  if (active) {
    caption << tr("Current instance");
  } else if (const QString used = lastUsed(ii); !used.isEmpty()) {
    caption << tr("Last used %1").arg(used);
  }
  m_caption->setText(caption.join(QStringLiteral(" · ")));

  // folders
  Settings settings(ii.iniPath());
  const bool settingsRead = settings.iniStatus() == QSettings::NoError;

  setValue(m_locationRow, QDir::toNativeSeparators(ii.directory()));
  const bool sameBase = QDir::cleanPath(QDir::fromNativeSeparators(ii.baseDirectory()))
                            .compare(QDir::cleanPath(QDir::fromNativeSeparators(ii.directory())),
                                     Qt::CaseInsensitive) == 0;
  setValue(m_baseRow, sameBase ? tr("Same as the instance folder")
                               : QDir::toNativeSeparators(ii.baseDirectory()));

  // the game: a missing folder or plugin is said right away, before a switch
  // would fail
  const bool hasPlugin = m.gamePluginForDirectory(ii.directory(), m_pc) != nullptr;
  const bool gameFound = !ii.gameDirectory().isEmpty() && QDir(ii.gameDirectory()).exists();
  if (!hasPlugin) {
    setValue(m_gameRow,
             tr("No game plugin can manage %1. The instance can't be opened.")
                 .arg(ii.gameName().isEmpty() ? tr("this game") : ii.gameName()),
             QStringLiteral("critical"));
  } else if (!gameFound) {
    setValue(m_gameRow,
             tr("Folder not found: %1").arg(QDir::toNativeSeparators(ii.gameDirectory())),
             QStringLiteral("critical"));
  } else {
    setValue(m_gameRow, QDir::toNativeSeparators(ii.gameDirectory()));
  }

  // profiles, the last used one first
  QStringList profiles;
  if (settingsRead) {
    // only folders that are profiles (plugins keep their own folders there)
    const QDir profilesDir(settings.paths().profiles());
    for (const QString& name : profilesDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                     QDir::Name | QDir::IgnoreCase)) {
      if (QFileInfo::exists(profilesDir.filePath(name + QStringLiteral("/modlist.txt")))) {
        profiles << name;
      }
    }
    const QString selected = settings.game().selectedProfileName().value_or(QString());
    if (profiles.removeOne(selected)) {
      profiles.prepend(tr("%1 (last used)").arg(selected));
    }
  }
  setValue(m_profilesRow, profiles.isEmpty() ? tr("No profiles yet")
                                             : profiles.join(QStringLiteral(", ")));

  setValue(m_iniRow, QDir::toNativeSeparators(ii.iniPath()));
  setValue(m_storageRow,
           ii.isPortable()
               ? tr("Portable: kept in its own folder, moves with Mod Organizer")
               : tr("Global: kept in your user folder, %1")
                     .arg(QDir::toNativeSeparators(m.globalInstancesRootPath())));

  const QString group = instanceGroup(ii.instanceIdentifier());
  setValue(m_groupRow, group.isEmpty() ? tr("No group") : group);
  const QString notes = instanceValue(NotesSection, ii.instanceIdentifier());
  setValue(m_notesRow, notes.isEmpty() ? tr("No notes")
                                       : notes.simplified());
  m_notesRow.value->setToolTip(notes);

  startSizeScan(ii);

  setButtonsEnabled(true);

  const auto portableRoot = QDir::cleanPath(QDir::fromNativeSeparators(m.portablePath()));
  const auto instanceRoot = QDir::cleanPath(QDir::fromNativeSeparators(ii.directory()));
  const bool isRootPortable =
      ii.isPortable() && portableRoot.compare(instanceRoot, Qt::CaseInsensitive) == 0;

  m_rename->setEnabled(!active && !isRootPortable);
  m_rename->setToolTip(active ? tr("The open instance can't be renamed")
                       : isRootPortable
                           ? tr("The portable instance in the Mod Organizer folder can't "
                                "be renamed")
                           : tr("Rename this instance and its folder (F2)"));
  const bool keepsGlobals = isRootPortable && rootPortableKeepsGlobalInstances();
  m_delete->setEnabled(!active && !keepsGlobals);
  m_delete->setToolTip(
      active         ? tr("The open instance can't be deleted")
      : keepsGlobals ? tr("This portable instance keeps the instances in the "
                          "GlobalInstances folder listed; it can't be deleted")
                     : tr("Choose which of this instance's folders to remove (Delete)"));
  m_duplicate->setEnabled(!isRootPortable);
  m_duplicate->setToolTip(
      isRootPortable
          ? tr("The portable instance in the Mod Organizer folder can't be duplicated")
          : tr("Copy this instance, with its profiles, mods and settings, to a new one "
               "(Ctrl+D)"));
  m_gameRow.action->setEnabled(gameFound);

  const bool hasShortcut = shortcutExists(ii);
  m_shortcut->setText(hasShortcut ? tr("Remove desktop shortcut") : tr("Desktop shortcut"));
  m_shortcut->setToolTip(hasShortcut
                             ? tr("Remove the desktop shortcut that opens this instance")
                             : tr("Add a desktop shortcut that opens this instance directly"));

  // at startup nothing is open yet, so the current instance opens like any
  // other; once MO runs, it's the one already open
  const bool alreadyOpen = active && m_restartOnSelect;
  m_switch->setText(alreadyOpen ? tr("Current instance")
                                : (m_restartOnSelect ? tr("Switch to this instance")
                                                     : tr("Open")));
  m_switch->setEnabled(!alreadyOpen && hasPlugin);
  quickChanged();
}

void InstanceManagerDialog::startSizeScan(const Instance& ii)
{
  // the previous scan stops; its result would belong to another instance
  if (m_sizeScan) {
    *m_sizeScan = true;
  }
  m_sizeScan     = std::make_shared<std::atomic_bool>(false);
  m_sizeScanDone = std::make_shared<std::atomic_bool>(false);
  static_cast<ElidedLabel*>(m_sizeRow.value)->setFullText(tr("Calculating…"));

  Settings settings(ii.iniPath());
  if (settings.iniStatus() != QSettings::NoError) {
    static_cast<ElidedLabel*>(m_sizeRow.value)->setFullText(tr("Unknown"));
    *m_sizeScanDone = true;
    return;
  }

  const QStringList folders = {settings.paths().mods(), settings.paths().downloads(),
                               settings.paths().overwrite()};
  auto stop                 = m_sizeScan;
  auto done                 = m_sizeScanDone;
  QPointer<InstanceManagerDialog> self(this);

  QThreadPool::globalInstance()->start([folders, stop, done, self] {
    std::vector<qint64> sizes;
    for (const QString& folder : folders) {
      if (*stop) {
        break;
      }
      qint64 total = 0;
      {
        QDirIterator it(folder, QDir::Files | QDir::Hidden | QDir::System,
                        QDirIterator::Subdirectories);
        while (it.hasNext() && !*stop) {
          it.next();
          total += it.fileInfo().size();
        }
      }
      sizes.push_back(total);
    }
    // the folders are let go of here (the iterators are gone)
    *done = true;
    if (*stop) {
      return;
    }

    QMetaObject::invokeMethod(
        qApp,
        [sizes, stop, self] {
          if (!self || *stop) {
            return;
          }
          const QString text = InstanceManagerDialog::tr("Mods %1 · Downloads %2 · "
                                                         "Overwrite %3")
                                   .arg(localizedByteSize(sizes[0]))
                                   .arg(localizedByteSize(sizes[1]))
                                   .arg(localizedByteSize(sizes[2]));
          static_cast<ElidedLabel*>(self->m_sizeRow.value)->setFullText(text);
          self->quickChanged();
        },
        Qt::QueuedConnection);
  });
}

bool InstanceManagerDialog::shortcutExists(const Instance& ii) const
{
  return env::instanceShortcut(ii).exists(env::Shortcut::Desktop);
}

void InstanceManagerDialog::toggleShortcut()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }

  auto shortcut = env::instanceShortcut(*i);
  if (!shortcut.toggle(env::Shortcut::Desktop)) {
    QMessageBox::critical(this, tr("Desktop shortcut"),
                          tr("The desktop shortcut could not be changed."));
  }
  fillData(*i);
}

void InstanceManagerDialog::duplicateInstance()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }

  auto& m                    = InstanceManager::singleton();
  const QString source       = QDir::cleanPath(i->directory());
  const auto parentDirectory = QFileInfo(source).dir().absolutePath();

  // MO2 Revamped: what is copied and what stays shared, folder by folder: only what
  // is inside the instance folder comes along (the profiles are copied wherever
  // they are), so mods or downloads set to a folder elsewhere stay shared even
  // when the base folder is the instance's own
  QString text;
  {
    const Settings original(i->iniPath());
    auto inSourceFolder = [&source](const QString& path) {
      const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
      return (clean + QStringLiteral("/"))
          .startsWith(source + QStringLiteral("/"), Qt::CaseInsensitive);
    };

    QStringList copied{tr("Settings"), tr("Profiles")};
    QStringList shared;
    const std::pair<QString, QString> folders[] = {
        {tr("Mods"), original.paths().mods()},
        {tr("Downloads"), original.paths().downloads()},
        {tr("Overwrite"), original.paths().overwrite()}};
    for (const auto& [label, path] : folders) {
      if (inSourceFolder(path)) {
        copied.append(label);
      } else {
        shared.append(QStringLiteral("%1: %2").arg(label, QDir::toNativeSeparators(path)));
      }
    }

    text = tr("The copy gets its own folder with copies of: %1.")
               .arg(copied.join(QStringLiteral(", ")));
    if (!shared.isEmpty()) {
      text += QStringLiteral("\n\n") +
              tr("These folders are outside the instance folder, so the copy uses the "
                 "same ones as the original:\n%1")
                  .arg(shared.join(QLatin1Char('\n')));
    }
  }

  const auto name = getInstanceName(
      this, tr("Duplicate instance"), text, tr("Name of the copy"), parentDirectory,
      m.makeUniqueName(tr("%1 copy").arg(QFileInfo(i->directory()).fileName()),
                       parentDirectory),
      tr("Duplicate"), false);
  if (name.isEmpty()) {
    return;
  }

  const QString destination = QDir(parentDirectory).filePath(name);
  log::info("duplicating instance {} to {}", source, destination);

  if (!shellCopy(QStringList{QDir::toNativeSeparators(source)},
                 QStringList{QDir::toNativeSeparators(destination)}, this)) {
    const auto e = GetLastError();
    if (e != ERROR_CANCELLED) {
      QMessageBox::critical(this, tr("Duplicate instance"),
                            tr("The instance could not be copied: %1")
                                .arg(QString::fromStdWString(formatSystemMessage(e))));
    }
    // what was copied before it stopped may show as an instance
    updateInstances();
    updateList();
    return;
  }

  // a copied Nolvus transfer record would undo the original's transfer
  for (const QString& f : QDir(destination).entryList(
           {QStringLiteral("nolvus-transfer*.jsonl")}, QDir::Files)) {
    QFile::remove(QDir(destination).filePath(f));
  }

  // paths in the copied settings that pointed into the original now point
  // into the copy
  const QString newIni =
      QDir(destination).filePath(QFileInfo(i->iniPath()).fileName());
  if (!retargetInstancePaths(newIni, source, destination)) {
    QMessageBox::warning(
        this, tr("Duplicate instance"),
        tr("The instance was copied, but the copy's settings file could not be "
           "updated and may still point to the original's folders:\n%1")
            .arg(QDir::toNativeSeparators(newIni)));
  } else {
    // with the base folder elsewhere the profiles are usually there too (or they
    // were set to a folder of their own); the copy gets its own, or both
    // instances would change the same mod lists
    const Settings original(i->iniPath());
    const QString profiles =
        QDir::cleanPath(QDir::fromNativeSeparators(original.paths().profiles()));
    const QString copied = QDir(destination).filePath(QStringLiteral("profiles"));
    const bool inSource =
        (profiles + QStringLiteral("/")).startsWith(source + QStringLiteral("/"),
                                                    Qt::CaseInsensitive);

    if (!inSource && QDir(profiles).exists()) {
      // an old "profiles" folder left in the instance (from before its profiles
      // were set elsewhere) came along with the copy, which then kept using the
      // original's profiles without saying so: it is set aside
      if (QFileInfo::exists(copied)) {
        QString aside = copied + QStringLiteral("-old");
        for (int n = 2; QFileInfo::exists(aside); ++n) {
          aside = copied + QStringLiteral("-old%1").arg(n);
        }
        if (!QDir().rename(copied, aside)) {
          log::error("can't set the old profiles folder {} aside", copied);
        }
      }
      if (!QFileInfo::exists(copied) &&
          shellCopy(QStringList{QDir::toNativeSeparators(profiles)},
                    QStringList{QDir::toNativeSeparators(copied)}, this)) {
        Settings s(newIni);
        s.paths().setProfiles(copied);
        if (s.sync() != QSettings::NoError) {
          log::error("can't set the profiles folder of {}", newIni);
        }
      } else {
        log::error("can't copy the profiles {} to {}", profiles, copied);
        QMessageBox::warning(
            this, tr("Duplicate instance"),
            tr("The copy's profiles could not be created, so it shares its mod lists with "
               "the original:\n%1")
                .arg(QDir::toNativeSeparators(profiles)));
      }
    }
  }

  // A global and a portable instance can have the same display name.
  // Keep the new instance's identity across the rebuild, as createNew does.
  const QString copiedId = Instance(destination, i->isPortable()).instanceIdentifier();
  moveInstanceValues(i->instanceIdentifier(), copiedId, true);

  updateInstances();
  updateList();
  for (std::size_t index = 0; index < m_instances.size(); ++index) {
    if (m_instances[index]->instanceIdentifier() == copiedId) {
      select(index);
      break;
    }
  }
}

void InstanceManagerDialog::clearData()
{
  if (m_sizeScan) {
    *m_sizeScan = true;
  }
  m_emptyText->setText(
      !m_instances.empty() ? tr("Select an instance to see its folders.")
      : !m_nolvus.empty()
          ? tr("No instances yet. Open the Nolvus list found on the left, or "
               "create an instance with New instance.")
          : tr("No instances yet. Create one with New instance."));
  m_detailsStack->setCurrentIndex(0);
  setButtonsEnabled(false);
  quickChanged();
}

void InstanceManagerDialog::setButtonsEnabled(bool b)
{
  m_rename->setEnabled(b);
  m_locationRow.action->setEnabled(b);
  m_baseRow.action->setEnabled(b);
  m_gameRow.action->setEnabled(b);
  m_profilesRow.action->setEnabled(b);
  m_iniRow.action->setEnabled(b);
  m_groupRow.action->setEnabled(b);
  m_notesRow.action->setEnabled(b);
  m_duplicate->setEnabled(b);
  m_shortcut->setEnabled(b);
  m_delete->setEnabled(b);
  m_switch->setEnabled(b);
}

void InstanceManagerDialog::changeGroup()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }

  // the groups already in use, to pick from or to type a new one
  QStringList groups;
  for (const auto& other : m_instances) {
    const QString group = instanceGroup(other->instanceIdentifier());
    if (!group.isEmpty() && !groups.contains(group, Qt::CaseInsensitive)) {
      groups.push_back(group);
    }
  }
  groups.sort(Qt::CaseInsensitive);

  FluentContentDialog dlg(
      this, QStringLiteral("InstanceGroupDialog"), tr("Move to group"),
      tr("Instances in the same group are listed together. Type a new name to make a "
         "group, or leave it empty for no group."));

  auto* caption = new QLabel(tr("Group"), &dlg);
  auto* combo   = new QComboBox(&dlg);
  combo->setObjectName(QStringLiteral("instanceGroupCombo"));
  combo->setAccessibleName(tr("Group"));
  combo->setEditable(true);
  combo->addItems(groups);
  combo->setCurrentText(instanceGroup(i->instanceIdentifier()));
  combo->lineEdit()->setPlaceholderText(tr("No group"));
  combo->lineEdit()->selectAll();
  dlg.body()->addWidget(caption);
  dlg.body()->addWidget(combo);

  auto* move   = dlg.addButton(tr("Move"), true);
  auto* cancel = dlg.addButton(tr("Cancel"));
  connect(move, &QPushButton::clicked, &dlg, &QDialog::accept);
  connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
  dlg.resize(460, dlg.sizeHint().height());

  if (dlg.exec() != QDialog::Accepted) {
    return;
  }

  setInstanceGroup(i->instanceIdentifier(), combo->currentText());

  // grouping by the user's groups shows where the instance went
  if (!combo->currentText().trimmed().isEmpty() && m_groupBy != QLatin1String("custom")) {
    m_groupBy = QStringLiteral("custom");
    GlobalSettings::setValue(QStringLiteral("InstanceManager/groupBy"), m_groupBy);
  }
  updateList();
}

void InstanceManagerDialog::editNotes()
{
  const auto* i = singleSelection();
  if (!i) {
    return;
  }

  FluentContentDialog dlg(
      this, QStringLiteral("InstanceNotesDialog"), tr("Notes for %1").arg(i->displayName()),
      tr("What this instance is for, what's in it, or anything to remember. The notes "
         "are also found by the search."));

  auto* edit = new QPlainTextEdit(instanceValue(NotesSection, i->instanceIdentifier()), &dlg);
  edit->setObjectName(QStringLiteral("instanceNotesEdit"));
  edit->setAccessibleName(tr("Notes"));
  edit->setPlaceholderText(tr("Main playthrough, for example"));
  edit->setMinimumHeight(130);
  dlg.body()->addWidget(edit, 1);

  auto* save   = dlg.addButton(tr("Save"), true);
  auto* cancel = dlg.addButton(tr("Cancel"));
  connect(save, &QPushButton::clicked, &dlg, &QDialog::accept);
  connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
  dlg.resize(520, dlg.sizeHint().height());
  edit->setFocus();

  if (dlg.exec() != QDialog::Accepted) {
    return;
  }

  setInstanceValue(NotesSection, i->instanceIdentifier(), edit->toPlainText());
  updateList();
}

void InstanceManagerDialog::showGroupMenu(const QString& group, const QPoint& globalPos)
{
  // only the user's own groups can be renamed or removed
  if (m_groupBy != QLatin1String("custom") || group.isEmpty()) {
    return;
  }

  QMenu menu(this);
  menu.addAction(FluentIcons::glyph(RenameGlyph), tr("Rename group…"), this,
                 [this, group] {
                   FluentContentDialog dlg(
                       this, QStringLiteral("InstanceGroupRenameDialog"),
                       tr("Rename group"),
                       tr("Every instance in %1 moves to the new name. A name that "
                          "already exists joins the two groups.")
                           .arg(group));
                   auto* edit = new QLineEdit(group, &dlg);
                   edit->setAccessibleName(tr("Group name"));
                   edit->selectAll();
                   dlg.body()->addWidget(edit);
                   auto* ok     = dlg.addButton(tr("Rename"), true);
                   auto* cancel = dlg.addButton(tr("Cancel"));
                   connect(edit, &QLineEdit::textChanged, ok, [ok](const QString& t) {
                     ok->setEnabled(!t.trimmed().isEmpty());
                   });
                   connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
                   connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
                   dlg.resize(460, dlg.sizeHint().height());
                   if (dlg.exec() != QDialog::Accepted) {
                     return;
                   }
                   for (const auto& ii : m_instances) {
                     if (instanceGroup(ii->instanceIdentifier()) == group) {
                       setInstanceGroup(ii->instanceIdentifier(), edit->text());
                     }
                   }
                   updateList();
                 });
  menu.addAction(FluentIcons::glyph(DeleteGlyph), tr("Remove group"), this, [this, group] {
    // the instances stay; they only leave the group
    for (const auto& ii : m_instances) {
      if (instanceGroup(ii->instanceIdentifier()) == group) {
        setInstanceGroup(ii->instanceIdentifier(), {});
      }
    }
    updateList();
  });
  menu.actions().constLast()->setToolTip(tr("The instances stay; they move to No group"));

  FluentIcons::apply(&menu);
  menu.exec(globalPos);
}
