// Fluent v4 main window layer: the page header, the single "more" button of
// the mod list card, the Run button states, and the Fluent command bar
// defaults. The widgets themselves live in mainwindow.ui; this file only adds
// behavior that a stylesheet cannot express.

#include "createinstancedialog.h"
#include "env.h"
#include "fluentdashboard.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "revampedtheme.h"
#include "mainwindow.h"
#include "instancemanager.h"
#include "instancemanagerdialog.h"
#include "organizercore.h"
#include "shared/util.h"
#include "settings.h"
#include "uilocker.h"
#include "ui_mainwindow.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QEvent>
#include <QIcon>
#include <QMenu>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QPixmap>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <algorithm>
#include <map>

namespace
{
constexpr char16_t MoreGlyph = 0xE712;

// keeps a monochrome icon in the text color of its button, so the Run glyph
// is white on the light theme's accent and black on the dark theme's
class IconTint : public QObject
{
public:
  IconTint(QToolButton* button, QString path)
      : QObject(button), m_button(button), m_path(std::move(path))
  {
    button->installEventFilter(this);
    apply();
  }

protected:
  bool eventFilter(QObject* o, QEvent* e) override
  {
    if (o == m_button && (e->type() == QEvent::PaletteChange ||
                          e->type() == QEvent::StyleChange)) {
      apply();
    }
    return false;
  }

private:
  QToolButton* m_button;
  QString m_path;
  QColor m_applied;

  void apply()
  {
    const QColor color = m_button->palette().color(QPalette::ButtonText);
    if (color == m_applied) {
      return;
    }
    m_applied = color;

    const QIcon source = FluentIcons::icon(m_path);
    QIcon tinted;
    for (int size : {16, 20, 24, 32, 48}) {
      QPixmap pixmap = source.pixmap(size, size);
      QPainter p(&pixmap);
      p.setCompositionMode(QPainter::CompositionMode_SourceIn);
      p.fillRect(pixmap.rect(), color);
      p.end();
      tinted.addPixmap(pixmap);
    }

    // the run button's text keeps the same gap from its icon as every other
    // button; setIcon() triggers no palette change, so this does not recurse
    const QSize gap(FluentIcons::gapWidth(), 0);
    if (m_button->iconSize() != m_size + gap) {
      m_size = m_button->iconSize();
    }
    m_button->setIcon(FluentIcons::withGap(tinted));
    m_button->setIconSize(m_size + gap);
  }

  QSize m_size;
};

void repolish(QWidget* w)
{
  w->style()->unpolish(w);
  w->style()->polish(w);
  w->update();
}

}  // namespace

bool MainWindow::usesFluentMica()
{
  // Wine can report Windows 11 but has no Mica: the see-through window would
  // show whatever is behind it, or black
  static const bool mica =
      QOperatingSystemVersion::current() >=
          QOperatingSystemVersion(QOperatingSystemVersion::Windows, 10, 0, 22621) &&
      !env::runningUnderWine();
  return mica;
}

void MainWindow::setupFluentLayout()
{
  FluentMotion::setLevel(
      FluentMotion::levelFromKey(m_OrganizerCore.settings().interface().animationLevel()));
  // Monitor: the rate of the screen this window is on
  FluentMotion::followScreenOf(this);

  // the Run button follows the process from the moment it is clicked; other
  // launches (shortcuts, plugins) leave it alone
  setRunState(RunState::Idle);
  m_aboutToRunConnection = m_OrganizerCore.onAboutToRun([this](auto&&...) {
    if (m_runState != RunState::Mounting) {
      return true;
    }

    setRunState(RunState::Starting);
    waitForRunningProcess();
    return true;
  });

  // Mica needs a translucent window surface, which Qt only honors before the
  // native window exists. MOApplication turns the backdrop on and off with
  // the theme.
  if (usesFluentMica()) {
    setAttribute(Qt::WA_TranslucentBackground);
  }

  // one edge for everything: the command bar, the cards, the log and the status
  // bar. The margin moves from the central widget, which only had the cards, to
  // the window
  if (auto* central = ui->centralWidget->layout()) {
    QMargins margins = central->contentsMargins();
    setContentsMargins(margins.left(), 0, margins.right(), 0);
    margins.setLeft(0);
    margins.setRight(0);
    central->setContentsMargins(margins);
  }

  // one "more" button replaces the list options gear and the folder button;
  // both stay in the .ui (hidden) because other code still sets their menus
  ui->listOptionsBtn->hide();
  ui->openFolderMenu->hide();

  m_moreActionsButton = new QToolButton(ui->layoutWidget);
  m_moreActionsButton->setObjectName(QStringLiteral("moreActionsBtn"));
  m_moreActionsButton->setFont(FluentIcons::font(15));
  m_moreActionsButton->setToolTip(tr("Mod list actions, backups, and folders"));
  m_moreActionsButton->setAccessibleName(tr("More actions"));
  m_moreActionsButton->setPopupMode(QToolButton::InstantPopup);
  m_moreActionsButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  // after the style: without the icon font it shows the glyph as its icon
  FluentIcons::setGlyph(m_moreActionsButton, MoreGlyph, 15);

  const int gearIndex = ui->horizontalLayout_6->indexOf(ui->listOptionsBtn);
  ui->horizontalLayout_6->insertWidget(gearIndex, m_moreActionsButton);
  updateMoreActionsMenu();

  m_fluentDashboard = new FluentDashboard(ui, m_OrganizerCore, this);
  setupFluentCommandBar();
  new IconTint(ui->startButton, QStringLiteral(":/MO/gui/mainwindow/run.svg"));
}

void MainWindow::waitForRunningProcess()
{
  // a plugin connected after this one can still cancel the launch, so only
  // show "Running" once MO2 has locked its interface for the started process
  QTimer::singleShot(150, this, [this] {
    if (m_runState != RunState::Starting) {
      return;
    }

    if (UILocker::instance().locked()) {
      setRunState(RunState::Running);
    } else {
      waitForRunningProcess();
    }
  });
}

void MainWindow::updateMoreActionsMenu()
{
  if (m_moreActionsButton == nullptr) {
    return;
  }

  QMenu* menu    = createModListOptionsMenu();
  QMenu* folders = openFolderMenu();
  folders->setParent(menu, folders->windowFlags());
  folders->setTitle(tr("Open folder"));
  folders->setIcon(FluentIcons::icon(QStringLiteral(":/MO/gui/contextmenu/explorer.svg")));

  // the list menu clears and repopulates itself in its own aboutToShow
  // handler, which was connected first; append the folders after it
  connect(menu, &QMenu::aboutToShow, folders, [menu, folders] {
    menu->addSeparator();
    menu->addMenu(folders);
  });

  QMenu* old = m_moreActionsButton->menu();
  m_moreActionsButton->setMenu(menu);
  if (old != nullptr) {
    old->deleteLater();
  }
}

void MainWindow::setRunState(RunState state)
{
  m_runState = state;

  QString text, property;
  switch (state) {
  case RunState::Idle:
    text     = tr("Run");
    property = QStringLiteral("idle");
    break;
  case RunState::Mounting:
    text     = tr("Mounting\xe2\x80\xa6");
    property = QStringLiteral("busy");
    break;
  case RunState::Starting:
    text     = tr("Starting\xe2\x80\xa6");
    property = QStringLiteral("busy");
    break;
  case RunState::Running:
    text     = tr("Running");
    property = QStringLiteral("running");
    break;
  }

  ui->startButton->setText(text);
  ui->startButton->setProperty("runState", property);
  repolish(ui->startButton);

  // the launch runs synchronously until MO2 starts waiting for the process, so
  // paint the new state right away
  ui->startButton->repaint();
}

void MainWindow::applyFluentToolbarDefaults(const QSize& iconSize)
{
  auto& geometry = m_OrganizerCore.settings().geometry();
  if (geometry.fluentToolbarApplied()) {
    return;
  }

  setToolbarSize(iconSize);
  setToolbarButtonStyle(Qt::ToolButtonTextBesideIcon);
  geometry.setFluentToolbarApplied(true);
}

QIcon MainWindow::fluentToolIcon(const QString& name)
{
  // tool plugins without an icon get a Fluent glyph picked from the tool
  // name, so the same tool keeps the same mark
  struct Mark
  {
    const char* keyword;
    char16_t glyph;
  };

  static const Mark marks[] = {
      {"startup", 0xE768},  // Play
      {"save", 0xE74E},     // Save
      {"dll", 0xE943},      // Code
      {"native", 0xE943},   // Code
      {"ini", 0xE70F},      // Edit
  };

  for (const auto& mark : marks) {
    if (name.contains(QLatin1String(mark.keyword), Qt::CaseInsensitive)) {
      return FluentIcons::glyph(mark.glyph);
    }
  }

  return FluentIcons::glyph(0xE90F);  // Repair
}

void MainWindow::setupFluentCommandBar()
{
  QToolBar* bar = ui->toolBar;

  // the left group keeps MO2's original order (install, Nexus, profiles,
  // refresh, executables, tools, settings); links and help are one menu behind
  // the button at the far right, filled by createHelpMenu(). The actions stay
  // on the window so their shortcuts keep working.
  const QList<QAction*> overflow = {ui->actionEndorseMO, ui->actionUpdate,
                                    ui->actionHelp};
  for (QAction* action : overflow) {
    bar->removeAction(action);
    addAction(action);
  }

  m_fluentOverflowAction = new QAction(tr("More"), this);
  m_fluentOverflowAction->setObjectName(QStringLiteral("actionFluentMore"));
  m_fluentOverflowAction->setToolTip(tr("Links, updates and help"));
  m_fluentOverflowAction->setWhatsThis(
      tr("Open the guides and help, report a problem, and reach the project's links."));
  if (ui->actionHelp->menu() != nullptr) {
    m_fluentOverflowAction->setMenu(ui->actionHelp->menu());
  }
  // MO2 Revamped: endorsing was two menus deep; until the user endorses (or
  // declines) it is one button next to More, and it leaves the bar after that
  // (toggleRevampedEndorseState())
  m_endorseBarAction = new QAction(tr("Endorse"), this);
  m_endorseBarAction->setObjectName(QStringLiteral("actionEndorseBar"));
  m_endorseBarAction->setToolTip(tr("Endorse MO2 Revamped on Nexus Mods"));
  m_endorseBarAction->setWhatsThis(
      tr("Endorsing tells Nexus Mods that MO2 Revamped is worth trying. Choose "
         "\"Won't Endorse\" under More to hide this button without endorsing."));
  m_endorseBarAction->setVisible(false);
  connect(m_endorseBarAction, &QAction::triggered, this, &MainWindow::actionEndorseMO);
  bar->addAction(m_endorseBarAction);
  if (auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(m_endorseBarAction))) {
    button->setObjectName(QStringLiteral("actionEndorseBar"));
  }
  // the bar is built after the first endorsement check
  toggleRevampedEndorseState();

  bar->addAction(m_fluentOverflowAction);
  if (auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(m_fluentOverflowAction))) {
    button->setPopupMode(QToolButton::InstantPopup);
    button->setObjectName(QStringLiteral("actionFluentMore"));
    // its shortcut, Ctrl+H, opens the menu; not while a program runs, when
    // the bar is locked (the action lives on the window, which isn't)
    connect(ui->actionHelp, &QAction::triggered, button, [button] {
      if (!UILocker::instance().locked() && button->isEnabled()) {
        button->showMenu();
      }
    });
  }

  // Manage Instances opens the instances to switch to; the manager itself
  // is the menu's last entry
  auto* instances = new QMenu(this);
  instances->setObjectName(QStringLiteral("instanceSwitchMenu"));
  ui->actionChange_Game->setMenu(instances);
  if (auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(ui->actionChange_Game))) {
    button->setPopupMode(QToolButton::InstantPopup);
  }
  connect(instances, &QMenu::aboutToShow, this, [this, instances] {
    fillInstanceSwitchMenu(instances);
  });

  // low priority actions show their icon only next to labeled ones
  for (QAction* action : {ui->actionNotifications, m_fluentOverflowAction}) {
    action->setPriority(QAction::LowPriority);
  }
  applyFluentActionIcons();

  // the menus of the command bar (Tools, Nexus...) open with a turning chevron
    for (QAction* action : bar->actions()) {
    auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
    if (button != nullptr && action != m_fluentOverflowAction) {
      // the command bar's labels have no descenders, so the chevron sits
      // a little higher than in the instance manager
      FluentMotion::animateMenuChevron(button, 10.0, 0.5);
    }
  }

}

void MainWindow::fillInstanceSwitchMenu(QMenu* menu)
{
  menu->clear();

  struct Entry
  {
    QString path;
    bool portable;
    QString name;
    QString group;
    bool active;
    bool hasPlugin;
  };

  // the instances by game, the games and the names in alphabetical order
  std::map<QString, std::pair<QString, std::vector<Entry>>> games;
  const auto& manager = InstanceManager::singleton();
  auto add            = [&](const QString& path, bool portable) {
    Instance instance(path, portable);
    instance.readFromIni();
    QString game = instance.gameName();
    if (game.isEmpty()) {
      game = tr("Unknown game");
    }
    auto& [title, entries] = games[game.toCaseFolded()];
    title                  = game;
    entries.push_back({path, portable, instance.displayName(),
                       GlobalSettings::instanceValue(QStringLiteral("InstanceGroups"),
                                                     instance.instanceIdentifier()),
                       instance.isActive(),
                       manager.gamePluginForDirectory(path, m_PluginContainer) != nullptr});
  };
  for (auto&& d : manager.globalInstancePaths()) {
    add(d, false);
  }
  for (auto&& d : manager.portableInstancePaths()) {
    add(d, true);
  }

  for (auto& [key, game] : games) {
    auto& [title, entries] = game;
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
      return QString::localeAwareCompare(a.name, b.name) < 0;
    });

    // the theme hides section titles, so the game is a dimmed entry
    if (!menu->isEmpty()) {
      menu->addSeparator();
    }
    menu->addAction(QString(title).replace('&', QStringLiteral("&&")))->setEnabled(false);

    for (const auto& entry : entries) {
      // the group shows where a shortcut would, at the menu's right edge
      QString text = QString(entry.name).replace('&', QStringLiteral("&&"));
      // a game mode's instance is named after its group's instance already
      if (!entry.group.isEmpty() &&
          !entry.name.startsWith(entry.group + QStringLiteral(" ("))) {
        text += QLatin1Char('\t') +
                QString(entry.group).replace('&', QStringLiteral("&&"));
      }
      // the same block as the instance manager's button: it couldn't open
      if (!entry.hasPlugin) {
        text = QString(entry.name).replace('&', QStringLiteral("&&")) + QLatin1Char('\t') +
               tr("No game plugin");
      }
      auto* action = menu->addAction(text);
      // the same thin check as the rest of the menus
      if (entry.active) {
        action->setIcon(FluentIcons::glyph(0xE73E));
      }
      action->setEnabled(entry.active || entry.hasPlugin);
      connect(action, &QAction::triggered, this, [this, entry] {
        if (entry.active) {
          return;
        }
        const Instance to(entry.path, entry.portable);
        if (!InstanceManagerDialog::confirmSwitch(this, to)) {
          return;
        }
        // only once closing is certain; otherwise the next start would open
        // the other instance unasked
        if (!ExitModOrganizer(Exit::Restart)) {
          return;
        }
        InstanceManager::singleton().setCurrentInstance(to);
      });
    }
  }

  menu->addSeparator();
  menu->addAction(FluentIcons::glyph(0xE710), tr("New instance\u2026"), this, [this] {
    CreateInstanceDialog dlg(m_PluginContainer, Settings::maybeInstance(), this);
    dlg.exec();
  });
  menu->addAction(FluentIcons::glyph(0xE8AB), tr("Manage instances\u2026"), this,
                  &MainWindow::on_actionChange_Game_triggered);
  FluentIcons::apply(menu);
}

void MainWindow::applyFluentActionIcons()
{
  // Fluent glyphs in the theme's ink replace the style sheet's colored
  // icons, so the command bar reads as one set with the rest of the window

  const std::pair<QAction*, char16_t> glyphs[] = {
      {ui->actionChange_Game, 0xE8AB},         // Switch
      {ui->actionInstallMod, 0xE896},          // Download
      {ui->toolBar->findChild<QAction*>(QStringLiteral("actionAllModsMenu")), 0xEA37},
      {ui->toolBar->findChild<QAction*>(QStringLiteral("actionAddToListMenu")), 0xE710},
      {ui->actionNexus, 0xE774},               // Globe
      {ui->actionModPage, 0xE774},             // Globe
      {ui->actionAdd_Profile, 0xE716},         // People
      {ui->action_Refresh, 0xE72C},            // Refresh
      {ui->actionModify_Executables, 0xE71D},  // AllApps
      {ui->actionTool, 0xE90F},                // Repair
      {ui->actionSettings, 0xE713},            // Settings
      {ui->actionEndorseMO, 0xE8E1},           // Like
      {ui->actionNotifications, 0xEA8F},       // Ringer
      {ui->actionUpdate, 0xE8A7},              // OpenInNewWindow: the repository
      {ui->actionHelp, 0xE897},                // Help
      {m_fluentOverflowAction, MoreGlyph},
  };

  for (const auto& [action, glyph] : glyphs) {
    if (action == nullptr) {
      continue;
    }
    const QIcon icon = FluentIcons::glyph(glyph);
    action->setIcon(icon);
    if (auto* button =
            qobject_cast<QAbstractButton*>(ui->toolBar->widgetForAction(action))) {
      button->setIcon(icon);

    }

    // Qt leaves only 4px between a tool button's icon and its text; the
    // command bars of Windows 11 leave 8px, so labeled buttons get a space.
    // The icon text is only shown on the toolbar; menus use the plain text.
    // (retranslateUi() sets the short labels again, then this runs again)
    if (action->priority() != QAction::LowPriority &&
        !action->iconText().startsWith(QLatin1Char(' '))) {
      action->setIconText(QLatin1Char(' ') + action->iconText());
    }
  }

  // the Endorse button's heart-like thumb in the accent, so it is noticed
  // without being loud
  if (m_endorseBarAction != nullptr) {
    m_endorseBarAction->setIcon(FluentIcons::glyph(0xE8E1, FluentIcons::Tone::Accent));
    if (!m_endorseBarAction->iconText().startsWith(QLatin1Char(' '))) {
      m_endorseBarAction->setIconText(QLatin1Char(' ') + m_endorseBarAction->iconText());
    }
  }
}

QIcon MainWindow::fluentNotificationIcon(std::size_t count) const
{
  // Keep the bell readable at small toolbar sizes.
  const QSize canvas = ui->toolBar->iconSize();
  const qreal dpr    = devicePixelRatioF();
  const int extent   = qMin(canvas.width(), canvas.height());

  QPixmap pixmap(canvas * dpr);
  pixmap.setDevicePixelRatio(dpr);
  pixmap.fill(Qt::transparent);

  QPainter p(&pixmap);
  p.setRenderHint(QPainter::Antialiasing);
  p.setRenderHint(QPainter::TextAntialiasing);
  const QRect bell((canvas.width() - extent) / 2, (canvas.height() - extent) / 2,
                   extent, extent);
  FluentIcons::glyph(0xEA8F).paint(&p, bell);

  if (count > 0) {
    const QString text = count > 99 ? QStringLiteral("99+")
                                    : QString::number(static_cast<qulonglong>(count));
    const qreal h = qMax(9.0, extent * 0.57);
    const qreal w = qMin(qreal(extent), h * (count > 99 ? 1.65 : count > 9 ? 1.3 : 1.0));
    const QRectF badge(bell.right() + 1 - w, bell.top(), w, h);
    QFont font = p.font();
    font.setBold(true);
    int px = qMax(7, qRound(h * 0.78));
    font.setPixelSize(px);
    while (px > 6 && QFontMetricsF(font).horizontalAdvance(text) > w - 1) {
      font.setPixelSize(--px);
    }
    p.setFont(font);
    const QColor fill = FluentIcons::color(FluentIcons::Tone::Accent);
    p.setPen(Qt::NoPen);
    p.setCompositionMode(QPainter::CompositionMode_Clear);
    p.drawRoundedRect(badge.adjusted(-1, -1, 1, 1), h / 2, h / 2);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setBrush(fill);
    p.drawRoundedRect(badge, h / 2, h / 2);
    p.setPen(qGray(fill.rgb()) > 145 ? Qt::black : Qt::white);
    p.drawText(badge, Qt::AlignCenter, text);
  }
  p.end();

  return QIcon(pixmap);
}
