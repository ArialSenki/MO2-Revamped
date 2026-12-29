#include "fluentdashboard.h"
#include "../../revamped/wine/qtstartup.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "quickui.h"
#include "summaryquickbridge.h"
#include <QElapsedTimer>
#include <QEvent>

#include <algorithm>

#include "categories.h"
#include "eldenringsavesettings.h"
#include "modinfo.h"
#include "modlist.h"
#include "modlistview.h"
#include "modlistviewactions.h"
#include "organizercore.h"
#include "profile.h"
#include "settings.h"
#include "runmenutoolbutton.h"
#include "ui_mainwindow.h"

#include <iplugingame.h>
#include <isavegame.h>
#include <log.h>

#include <QBoxLayout>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QFileInfo>
#include <QDateTime>
#include <QLabel>
#include <QLocale>
#include <QCoreApplication>
#include <QPushButton>
#include <QQuickWidget>
#include <QStyle>

namespace
{
constexpr char16_t ActiveGlyph    = 0xE73E;
constexpr char16_t ConflictGlyph  = 0xE7BA;
constexpr char16_t OverwriteGlyph = 0xE8B7;
constexpr char16_t UpdateGlyph    = 0xE896;

// Overwrite can hold a whole game's worth of files; the tile only needs to
// know there are some
constexpr int OverwriteCountLimit = 1000;

QFont iconFont(int pointSize)
{
  QFont f;
  f.setFamilies({QStringLiteral("Segoe Fluent Icons"),
                 QStringLiteral("Segoe MDL2 Assets")});
  f.setPointSize(pointSize);
  return f;
}

// the badge's glyph: the style sheet colors it by its tone property; without
// the icon font it is an image, drawn in that tone (13 pt, about 17 px)
void setBadgeGlyph(QLabel* badge, char16_t glyph)
{
  const QString tone = badge->property("tone").toString();
  const auto ink     = tone == QLatin1String("accent")     ? FluentIcons::Tone::Accent
                       : tone == QLatin1String("caution")  ? FluentIcons::Tone::Caution
                       : tone == QLatin1String("critical") ? FluentIcons::Tone::Critical
                                                           : FluentIcons::Tone::Muted;
  FluentIcons::setGlyph(badge, glyph, 17, ink);
}

void repolish(QWidget* w)
{
  w->style()->unpolish(w);
  w->style()->polish(w);
  w->update();
}

QString modCountText(int count)
{
  return count == 1 ? QObject::tr("1 mod") : QObject::tr("%1 mods").arg(count);
}
}  // namespace

FluentHeroBanner::FluentHeroBanner(QWidget* parent) : QFrame(parent)
{
  setObjectName(QStringLiteral("fluentHero"));
}

FluentStatTile::FluentStatTile(char16_t glyph, const QString& caption, QWidget* parent)
    : QFrame(parent), m_glyph(glyph)
{
  setObjectName(QStringLiteral("fluentStatTile"));
  setFixedHeight(60);

  m_layout = new QHBoxLayout(this);
  m_layout->setContentsMargins(14, 8, 14, 8);
  m_layout->setSpacing(14);

  m_badge = new QLabel(this);
  m_badge->setObjectName(QStringLiteral("fluentStatBadge"));
  m_badge->setFont(iconFont(15));
  setBadgeGlyph(m_badge, glyph);
  m_badge->setAlignment(Qt::AlignCenter);
  m_badge->setFixedSize(34, 34);
  m_layout->addWidget(m_badge);

  auto* text = new QVBoxLayout;
  text->setSpacing(0);
  m_caption = new QLabel(caption, this);
  m_caption->setObjectName(QStringLiteral("fluentStatCaption"));
  m_value = new QLabel(this);
  m_value->setObjectName(QStringLiteral("fluentStatValue"));
  text->addWidget(m_caption);
  text->addWidget(m_value);
  m_layout->addLayout(text, 1);
}

void FluentStatTile::setValue(const QString& value, const QString& tone)
{
  m_value->setText(value);
  if (m_badge->property("tone").toString() != tone) {
    m_badge->setProperty("tone", tone);
    if (!FluentIcons::hasGlyphFont()) {
      setBadgeGlyph(m_badge, m_glyph);
    }
    repolish(m_badge);
  }
}

void FluentStatTile::setCaption(const QString& caption)
{
  m_caption->setText(caption);
}

QPushButton* FluentStatTile::addAction(const QString& text)
{
  auto* button = new QPushButton(text, this);
  button->setObjectName(QStringLiteral("fluentStatAction"));
  button->setCursor(Qt::PointingHandCursor);
  m_layout->addWidget(button, 0, Qt::AlignVCenter);
  m_action = button;
  return button;
}

void FluentStatTile::setCompact(bool compact)
{
  m_badge->setVisible(!compact);
}

bool FluentStatTile::isCompact() const
{
  return m_badge->isHidden();
}

QString FluentStatTile::caption() const
{
  return m_caption->text();
}

QString FluentStatTile::value() const
{
  return m_value->text();
}

QString FluentStatTile::tone() const
{
  return m_badge->property("tone").toString();
}

FluentDashboard::FluentDashboard(Ui::MainWindow* mainUi, OrganizerCore& core,
                                 QWidget* window)
    : QObject(window), ui(mainUi), m_core(core)
{
  QWidget* central = ui->centralWidget;
  setupBanner(central);
  setupStats(central);
  setupModsHeader();

  m_refreshTimer.setSingleShot(true);
  m_refreshTimer.setInterval(150);
  connect(&m_refreshTimer, &QTimer::timeout, this, &FluentDashboard::refreshStats);
  m_countSlice.setSingleShot(true);
  m_countSlice.setInterval(0);
  connect(&m_countSlice, &QTimer::timeout, this, &FluentDashboard::countMods);
  connect(ui->modList, &ModListView::modCountChanged, this,
          &FluentDashboard::scheduleRefresh);
  connect(ui->modList, &ModListView::quickFilterChanged, this,
          &FluentDashboard::onQuickFilterChanged);

  // Overwrite and the saves folder are read from disk; that only changes on a
  // directory refresh or a profile switch, not on every enable/disable
  connect(&m_core, &OrganizerCore::directoryStructureReady, this,
          &FluentDashboard::refreshDisk);

  // conflicts are known only once the directory refresh is done, and update
  // checks change mod data without changing the count
  connect(&m_core, &OrganizerCore::directoryStructureReady, this,
          &FluentDashboard::scheduleRefresh);
  connect(m_core.modList(), &QAbstractItemModel::dataChanged, this,
          &FluentDashboard::scheduleRefresh);
  connect(&m_core, &OrganizerCore::profileChanged, this, &FluentDashboard::refreshDisk);

  refreshGame();
  scheduleRefresh();
  refreshDisk();
}

void FluentDashboard::setupBanner(QWidget* central)
{
  // one compact bar: the game, the profile and program pickers, when it was
  // last played, and Run
  m_banner = new FluentHeroBanner(central);
  m_banner->setFixedHeight(56);
  m_banner->setWhatsThis(
      tr("The game this instance manages, the active profile, the program to start "
         "and when the game last saved. Run starts the program with the profile."));

  auto* row = new QHBoxLayout(m_banner);
  row->setContentsMargins(16, 0, 10, 0);
  row->setSpacing(10);

  m_logo = new QLabel(m_banner);
  m_logo->setObjectName(QStringLiteral("fluentHeroLogo"));
  m_logo->setFixedSize(22, 22);
  m_title = new QLabel(m_banner);
  m_title->setObjectName(QStringLiteral("fluentHeroTitle"));
  row->addWidget(m_logo);
  row->addWidget(m_title);
  row->addSpacing(18);

  auto* profileLabel = new QLabel(tr("Profile"), m_banner);
  profileLabel->setObjectName(QStringLiteral("fluentHeroLabel"));
  m_profileLabel = profileLabel;
  row->addWidget(profileLabel);
  row->addWidget(ui->profileBox);
  ui->profileBox->setMinimumWidth(150);
  row->addSpacing(12);
  auto* programLabel = new QLabel(tr("Program"), m_banner);
  programLabel->setObjectName(QStringLiteral("fluentHeroLabel"));
  m_programLabel = programLabel;
  if (mo2r::wine::nativeWine() && !qEnvironmentVariableIsEmpty("AETHERIS_SESSION")) {
    // Permit the initial resize before fitBanner() hides these labels.
    // QLabel otherwise clamps the first compositor request to its text.
    m_profileLabel->setMinimumWidth(1);
    m_programLabel->setMinimumWidth(1);
  }
  row->addWidget(programLabel);
  row->addWidget(ui->executablesListBox);
  ui->executablesListBox->setMinimumWidth(200);
  row->addSpacing(12);
  // it can shrink with an ellipsis when the window narrows, so the banner fits
  // a 1920 px screen at 175 %
  m_lastPlayed = new FluentPanels::ElidedLabel(m_banner);
  m_lastPlayed->setElideMode(Qt::ElideRight);
  m_lastPlayed->setObjectName(QStringLiteral("fluentHeroLabel"));
  row->addWidget(m_lastPlayed);
  row->addStretch(1);

  m_deployed = new QPushButton(m_banner);
  m_deployed->setObjectName(QStringLiteral("fluentStatAction"));
  m_deployed->setIcon(FluentIcons::glyph(0xE71B));  // Link
  m_deployed->setCursor(Qt::PointingHandCursor);
  m_deployed->hide();
  applyDeployedTexts();
  row->addWidget(m_deployed, 0, Qt::AlignVCenter);

  // the button carries its own style sheet (see MainWindow), which wins over
  // the theme for its size
  ui->startButton->setProperty("fluentKeepIcon", true);
  ui->startButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  ui->startButton->setMinimumWidth(170);
  ui->startButton->setStyleSheet(
      QStringLiteral(
          "QToolButton#startButton { padding: 0px 0px 0px %2px; min-height: 34px; "
          "max-height: 34px; border-radius: 4px; }"
          "QToolButton#startButton::menu-button { width: %1px; "
          "border-top-right-radius: 4px; border-bottom-right-radius: 4px; }"
          "QToolButton#startButton[menuButtonActive=\"true\"]::menu-button { "
          "background-color: rgba(0, 0, 0, 38); }")
          .arg(RunMenuToolButton::menuButtonWidth())
          .arg(RunMenuToolButton::menuButtonWidth() + 13));
  row->addWidget(ui->startButton, 0, Qt::AlignVCenter);

  // the old homes of the pickers and Run stay in the .ui, empty
  ui->startGroup->hide();

  auto* layout = qobject_cast<QBoxLayout*>(central->layout());
  layout->insertWidget(0, m_banner);
  m_banner->installEventFilter(this);
  m_lastPlayed->installEventFilter(this);
}

bool FluentDashboard::eventFilter(QObject* watched, QEvent* event)
{
  if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) {
    if (watched == m_banner || watched == m_lastPlayed) {
      fitBanner();
    } else if (watched == m_stats) {
      fitStats();
    }
  }
  return QObject::eventFilter(watched, event);
}

// a narrow window (about 1024 px, or 150 %) first drops the "Profile" and
// "Program" words before the pickers, which explain themselves, so "Last
// saved" keeps its words. It goes by what the layout did: "Last saved" drawn
// narrower than its text hides the words, and they come back once the banner
// has room for everything with them
void FluentDashboard::fitBanner()
{
  auto* row = m_banner->layout();
  // no "Last saved" drawn (none, or a profile without saves: hidden with its
  // old text and width), so nothing is cut: the words stay. Judged by its old
  // width, the words were hidden, shown back, hidden again in a loop
  if (m_lastPlayed->isHidden() || m_lastPlayed->fullText().isEmpty()) {
    // A profile without saves must still fit a laptop half. Use the
    // pickers' labels only when the full row has room for both of them.
    const bool managed = mo2r::wine::nativeWine() &&
                         !qEnvironmentVariableIsEmpty("AETHERIS_SESSION");
    const bool labels = !managed || m_banner->width() >= 960;
    m_profileLabel->setVisible(labels);
    m_programLabel->setVisible(labels);
    return;
  }
  if (!m_profileLabel->isHidden()) {
    if (m_lastPlayed->width() < m_lastPlayed->sizeHint().width()) {
      m_profileLabel->hide();
      m_programLabel->hide();
    }
    return;
  }
  const int need = row->sizeHint().width() + m_profileLabel->sizeHint().width() +
                   m_programLabel->sizeHint().width() + 2 * row->spacing();
  if (m_banner->width() >= need) {
    m_profileLabel->show();
    m_programLabel->show();
  }
}

// the same for the summary tiles: their badges go before their words do
void FluentDashboard::fitStats()
{
  auto* row = m_stats->layout();
  const FluentStatTile* tiles[] = {m_active, m_conflicts, m_overwrite, m_updates};
  int need = row->contentsMargins().left() + row->contentsMargins().right() +
             3 * row->spacing();
  // the tiles share the row equally, so each needs the widest one's room
  int widest = 0;
  for (const FluentStatTile* tile : tiles) {
    // with its badge and the badge's gap
    widest = std::max(widest, tile->sizeHint().width() + (tile->isCompact() ? 34 + 14 : 0));
  }
  need += 4 * widest;
  const bool compact = m_stats->width() < need;
  for (FluentStatTile* tile : {m_active, m_conflicts, m_overwrite, m_updates}) {
    if (tile->isCompact() != compact) {
      tile->setCompact(compact);
    }
  }
}

void FluentDashboard::setupStats(QWidget* central)
{
  auto* stats = new QWidget(central);
  m_stats     = stats;
  stats->setObjectName(QStringLiteral("fluentStats"));
  stats->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  auto* row = new QHBoxLayout(stats);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(12);

  m_active    = new FluentStatTile(ActiveGlyph, tr("Active mods"), stats);
  m_conflicts = new FluentStatTile(ConflictGlyph, tr("With conflicts"), stats);
  m_overwrite = new FluentStatTile(OverwriteGlyph, tr("Overwrite"), stats);
  m_updates   = new FluentStatTile(UpdateGlyph, tr("Updates"), stats);
  for (auto* tile : {m_active, m_conflicts, m_overwrite, m_updates}) {
    row->addWidget(tile, 1);
  }
  stats->installEventFilter(this);
  m_active->setWhatsThis(tr("How many mods of the profile are on, of all it has."));
  m_conflicts->setWhatsThis(
      tr("Mods that share files with others. The mod lower in the list wins; Show "
         "filters the list to them."));
  m_overwrite->setWhatsThis(
      tr("Files programs created while running through MO2. Manage opens them, to move "
         "them into a mod or delete them."));
  m_updates->setWhatsThis(
      tr("Mods with a newer version on Nexus. Show filters the list to them."));

  m_conflictsAction = m_conflicts->addAction(tr("Show"));
  // two buttons say "Show": screen readers hear what each one shows
  m_conflictsAction->setAccessibleName(tr("Show mods with conflicts"));
  connect(m_conflictsAction, &QPushButton::clicked, this, [this] {
    ui->modList->setQuickFilter(CategoryFactory::Conflict);
  });

  m_overwriteAction = m_overwrite->addAction(tr("Manage"));
  connect(m_overwriteAction, &QPushButton::clicked, this, [this] {
    ModInfo::Ptr overwrite = ModInfo::getOverwrite();
    if (overwrite) {
      ui->modList->actions().displayModInformation(ModInfo::getIndex(overwrite->name()));
    }
  });

  m_updatesAction = m_updates->addAction(tr("Show"));
  m_updatesAction->setAccessibleName(tr("Show mods with updates"));
  connect(m_updatesAction, &QPushButton::clicked, this, [this] {
    ui->modList->setQuickFilter(CategoryFactory::UpdateAvailable);
  });

  auto* layout = qobject_cast<QBoxLayout*>(central->layout());
  if (QuickUi::enabled()) {
    // the tiles go on working out of sight; the view draws them and clicks
    // their buttons
    auto* bridge = new SummaryQuickBridge({m_active, m_conflicts, m_overwrite, m_updates},
                                          this);
    if (QWidget* view = bridge->createView(central)) {
      m_quick = bridge;
      stats->hide();
      layout->insertWidget(1, view);
      return;
    }
    delete bridge;
  }
  layout->insertWidget(1, stats);
}

void FluentDashboard::quickChanged()
{
  if (m_quick != nullptr) {
    m_quick->scheduleSync();
  }
}

void FluentDashboard::setupModsHeader()
{
  QBoxLayout* header = ui->horizontalLayout_6;

  auto* title = new QLabel(tr("Mods"), ui->layoutWidget);
  title->setObjectName(QStringLiteral("fluentCardTitle"));
  m_modsTitle = title;
  header->insertWidget(0, title);
  header->insertSpacing(1, 8);

  const std::pair<QString, int> filters[] = {
      {tr("All"), -1},
      {tr("Active"), CategoryFactory::Checked},
      {tr("Conflicts"), CategoryFactory::Conflict},
  };
  int index = 2;
  for (const auto& [text, id] : filters) {
    auto* chip = new QPushButton(text, ui->layoutWidget);
    chip->setObjectName(QStringLiteral("fluentFilterChip"));
    chip->setCheckable(true);
    chip->setChecked(id == -1);
    chip->setCursor(Qt::PointingHandCursor);
    chip->setProperty("specialCategory", id);
    chip->setWhatsThis(tr("Shows all mods, only the active ones, or only those with "
                          "conflicts."));
    connect(chip, &QPushButton::clicked, this, [this, chip, id] {
      // a chip is a choice, not a toggle; the filter change sets the states
      chip->setChecked(!chip->isChecked());
      ui->modList->setQuickFilter(id);
    });
    header->insertWidget(index++, chip);
    m_chips << chip;
  }
  header->insertStretch(index++, 1);

  // the search box moves up next to the "more" button
  const int moreIndex = header->indexOf(ui->layoutWidget->findChild<QWidget*>(
      QStringLiteral("moreActionsBtn")));
  header->insertWidget(moreIndex < 0 ? index : moreIndex, ui->modFilterEdit);
  ui->modFilterEdit->setMinimumWidth(160);
  ui->modFilterEdit->setMaximumWidth(320);

  // the active count lives in the summary row now
  ui->activeModsCounter->hide();

  // the Data tab searches at the top, like the Downloads tab, with refresh
  // beside the field; the switches stay below the tree, where they no longer
  // squeeze the field in a narrow panel
  ui->horizontalLayout_13->removeWidget(ui->dataTabFilter);
  ui->horizontalLayout_13->addStretch(1);
  ui->horizontalLayout_12->removeWidget(ui->dataTabRefresh);
  ui->horizontalSpacer_4->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Ignored);
  ui->horizontalLayout_12->addWidget(ui->dataTabFilter, 1);
  ui->horizontalLayout_12->addWidget(ui->dataTabRefresh);
  ui->dataTabRefresh->setFixedWidth(32);
  ui->horizontalLayout_12->setSpacing(8);  // the same gap as in Downloads
  ui->horizontalLayout_12->invalidate();

  // the same for the Downloads tab: search and refresh on top, the hidden
  // downloads switch below the list
  ui->horizontalLayout_16->removeWidget(ui->downloadFilterEdit);
  ui->horizontalLayout->removeWidget(ui->btnRefreshDownloads);
  ui->horizontalSpacer_7->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Ignored);
  ui->horizontalLayout->addWidget(ui->downloadFilterEdit, 1);
  ui->horizontalLayout->addWidget(ui->btnRefreshDownloads);
  ui->btnRefreshDownloads->setFixedWidth(32);
  ui->horizontalLayout->invalidate();

  // Plugins: the search on top as in the other tabs, Sort beside it, and the
  // count below the list like the Saves tab's caption
  ui->horizontalLayout_10->removeWidget(ui->espFilterEdit);
  ui->horizontalLayout_7->removeWidget(ui->activePluginsLabel);
  ui->horizontalLayout_7->removeWidget(ui->activePluginsCounter);
  ui->horizontalSpacer_3->changeSize(0, 0, QSizePolicy::Ignored, QSizePolicy::Ignored);
  ui->horizontalLayout_7->insertWidget(0, ui->espFilterEdit, 1);
  ui->horizontalLayout_7->setSpacing(8);
  ui->horizontalLayout_7->invalidate();
  ui->horizontalLayout_10->insertWidget(0, ui->activePluginsLabel);
  ui->horizontalLayout_10->insertWidget(1, ui->activePluginsCounter);
  ui->activePluginsCounter->setFrameShape(QFrame::NoFrame);
  ui->horizontalLayout_10->invalidate();

  // Archives: what the list is about goes below it, under the column title
  ui->verticalLayout_9->removeItem(ui->horizontalLayout_9);
  ui->verticalLayout_9->addItem(ui->horizontalLayout_9);

  applyTabTexts();
}

void FluentDashboard::applyTabTexts()
{
  // the Data and Downloads tabs: icon-only refresh buttons and search fields
  ui->dataTabFilter->setPlaceholderText(tr("Search files"));
  ui->dataTabFilter->setAccessibleName(tr("Search files"));
  ui->dataTabRefresh->setText(QString());
  ui->dataTabRefresh->setAccessibleName(tr("Refresh"));
  ui->downloadFilterEdit->setPlaceholderText(tr("Search downloads"));
  ui->downloadFilterEdit->setAccessibleName(tr("Search downloads"));
  ui->btnRefreshDownloads->setText(QString());
  ui->btnRefreshDownloads->setAccessibleName(tr("Refresh"));
  ui->espFilterEdit->setPlaceholderText(tr("Search plugins"));
  ui->espFilterEdit->setAccessibleName(tr("Search plugins"));

  // the Mods panel: its lists and controls have no visible label of their own
  // (a placeholder or an icon), so screen readers get one here
  ui->modFilterEdit->setAccessibleName(tr("Search mods"));
  ui->groupCombo->setAccessibleName(tr("Group mods by"));
  // a narrow window keeps the whole choice readable
  ui->groupCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  ui->displayCategoriesBtn->setAccessibleName(tr("Filter options"));
  ui->displayCategoriesBtn->setWhatsThis(
      tr("Opens the filters by category and state, combined with And or Or."));
  ui->modList->setAccessibleName(tr("Mods"));
  ui->espList->setAccessibleName(tr("Plugins"));
  ui->dataTree->setAccessibleName(tr("Files"));
  ui->savegameList->setAccessibleName(tr("Saves"));
  ui->downloadView->setAccessibleName(tr("Downloads"));
}

void FluentDashboard::setDeployed(bool inPlace)
{
  if (m_deployed != nullptr) {
    m_deployed->setVisible(inPlace);
  }
}

// the status bar's texts, which were there first and are translated
void FluentDashboard::applyDeployedTexts()
{
  if (m_deployed == nullptr) {
    return;  // cov-exclude: the pill is made with the banner, before any text
  }
  m_deployed->setText(QCoreApplication::translate("StatusBar", "Deployed"));
  m_deployed->setToolTip(QCoreApplication::translate(
      "StatusBar",
      "The profile's files are in the game's folders (real deployment). They go "
      "back by themselves when the game closes; click to give them back now."));
}

void FluentDashboard::retranslate()
{
  applyDeployedTexts();
  m_profileLabel->setText(tr("Profile"));
  m_programLabel->setText(tr("Program"));
  m_modsTitle->setText(tr("Mods"));
  m_active->setCaption(tr("Active mods"));
  m_conflicts->setCaption(tr("With conflicts"));
  m_overwrite->setCaption(tr("Overwrite"));
  m_updates->setCaption(tr("Updates"));
  m_conflictsAction->setText(tr("Show"));
  m_conflictsAction->setAccessibleName(tr("Show mods with conflicts"));
  m_overwriteAction->setText(tr("Manage"));
  m_updatesAction->setText(tr("Show"));
  m_updatesAction->setAccessibleName(tr("Show mods with updates"));
  for (QPushButton* chip : m_chips) {
    const int id = chip->property("specialCategory").toInt();
    chip->setText(id == CategoryFactory::Checked    ? tr("Active")
                  : id == CategoryFactory::Conflict ? tr("Conflicts")
                                                    : tr("All"));
  }
  applyTabTexts();
  quickChanged();

  refreshStats();
  refreshDisk();
}

void FluentDashboard::refreshGame()
{
  const MOBase::IPluginGame* game = m_core.managedGame();
  if (game == nullptr) {
    return;
  }

  m_title->setText(game->gameName());

  const QIcon icon = game->gameIcon();
  m_logo->setPixmap(icon.pixmap(QSize(22, 22)));
  m_logo->setVisible(!icon.isNull());
}

void FluentDashboard::scheduleRefresh()
{
  // refreshStats() starts the count over; one in progress goes on until then
  m_refreshTimer.start();
}

void FluentDashboard::refreshStats()
{
  // the old counter may have been wrapped in a frame (LCDNumber::useFrame)
  // after the header was set up; keep that frame out of the header too
  if (QWidget* frame = ui->activeModsCounter->parentWidget();
      frame != nullptr && frame->property("lcdFrame").toBool()) {
    frame->hide();
  }

  m_countSlice.stop();
  m_counts = {};
  countMods();
}

void FluentDashboard::countMods()
{
  const Profile* profile = m_core.currentProfile();
  if (profile == nullptr) {
    return;
  }

  // a frame's worth of work at a time
  constexpr qint64 SliceMs = 8;
  QElapsedTimer slice;
  slice.start();

  auto& [next, total, active, conflicts, updates] = m_counts;
  const unsigned int count = qMin<unsigned int>(ModInfo::getNumMods(), profile->numMods());
  while (next < count) {
    const unsigned int i = next++;
    ModInfo::Ptr mod     = ModInfo::getByIndex(i);
    if (!(mod->isSeparator() || mod->isForeign() || mod->isBackup() || mod->isOverwrite())) {
      ++total;
      if (profile->modEnabled(i)) {
        ++active;
        if (!mod->getConflictFlags().empty()) {
          ++conflicts;
        }
      }
      // the same as the filter behind Show
      if (mod->updateAvailable() || mod->downgradeAvailable()) {
        ++updates;
      }
    }

    if (slice.elapsed() >= SliceMs && next < count) {
      m_countSlice.start();
      return;
    }
  }

  m_active->setValue(tr("%1 of %2").arg(active).arg(total), QStringLiteral("accent"));
  m_conflicts->setValue(conflicts > 0 ? modCountText(conflicts) : tr("None"),
                        conflicts > 0 ? QStringLiteral("caution")
                                      : QStringLiteral("neutral"));
  m_conflictsAction->setVisible(conflicts > 0);


  m_updates->setValue(updates > 0 ? tr("%n available", nullptr, updates) : tr("None found"),
                      updates > 0 ? QStringLiteral("accent") : QStringLiteral("neutral"));
  m_updatesAction->setVisible(updates > 0);
  quickChanged();
}

void FluentDashboard::refreshDisk()
{
  struct Overwrite
  {
    int files    = 0;
    bool folders = false;
  };
  // counting Overwrite's files walks the disk: off the UI thread
  const QString path = m_core.overwritePath();
  const int scan     = ++m_diskScan;
  auto* watcher      = new QFutureWatcher<Overwrite>(this);
  connect(watcher, &QFutureWatcher<Overwrite>::finished, this, [this, watcher, scan] {
    watcher->deleteLater();
    if (scan != m_diskScan) {
      return;
    }
    const Overwrite result = watcher->result();

    QString overwriteText = result.folders ? tr("Empty folders") : tr("Empty");
    if (result.files >= OverwriteCountLimit) {
      overwriteText = tr("%1+ files").arg(OverwriteCountLimit);
    } else if (result.files > 0) {
      overwriteText =
          result.files == 1 ? tr("1 file") : tr("%1 files").arg(result.files);
    }
    m_overwrite->setValue(overwriteText, result.files > 0 ? QStringLiteral("caution")
                                                          : QStringLiteral("neutral"));
    m_overwriteAction->setVisible(result.files > 0 || result.folders);
    quickChanged();
  });
  watcher->setFuture(QtConcurrent::run([path] {
    Overwrite result;
    QDirIterator files(path, QDir::Files | QDir::Hidden | QDir::System,
                       QDirIterator::Subdirectories);
    while (files.hasNext() && result.files < OverwriteCountLimit) {
      files.next();
      ++result.files;
    }
    // the list marks Overwrite as soon as it holds anything, folders included
    result.folders =
        result.files == 0 &&
        !QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty();
    return result;
  }));

  refreshLastPlayed();
}

void FluentDashboard::setSavesDirectory(std::function<QDir()> provider)
{
  m_savesDirectory = std::move(provider);
  refreshLastPlayed();
}

void FluentDashboard::refreshLastPlayed()
{
  const int scan = ++m_savesScan;
  const MOBase::IPluginGame* game = m_core.managedGame();
  if (m_savesDirectory && EldenRingSaveSettings::supports(game)) {
    // the route also holds settings and named save profiles: only the saves
    // the game reads say when it was last saved. listSaves() is the Python
    // game plugin's, so it stays on this thread
    QDateTime newest;
    try {
      for (const auto& save : game->listSaves(m_savesDirectory())) {
        const QDateTime modified = QFileInfo(save->getFilepath()).lastModified();
        if (!newest.isValid() || modified > newest) {
          newest = modified;
        }
      }
    } catch (const std::exception& e) {
      // listSaves() can throw
      MOBase::log::error("{}", e.what());
    }
    showLastPlayed(newest);
    return;
  }
  if (!m_savesDirectory) {
    showLastPlayed(QDateTime());
    return;
  }

  // saves sit at most a couple of folders deep (per account or slot); stop
  // early on folders that hold far more than saves. The walk runs off the UI
  // thread
  // a game without a saves folder gives an empty path, which QDir reads as
  // the working directory (MO2's own folder)
  const QDir savesDir = m_savesDirectory();
  if (savesDir.path().isEmpty() || savesDir.path() == QLatin1String(".")) {
    showLastPlayed(QDateTime());
    return;
  }
  const QString path = savesDir.absolutePath();
  auto* watcher      = new QFutureWatcher<QDateTime>(this);
  connect(watcher, &QFutureWatcher<QDateTime>::finished, this, [this, watcher, scan] {
    watcher->deleteLater();
    if (scan == m_savesScan) {
      showLastPlayed(watcher->result());
    }
  });
  watcher->setFuture(QtConcurrent::run([path] {
    QDateTime newest;
    int seen = 0;
    // Steam, script extenders and the games leave logs and sync files next to
    // the saves; those change without the player saving
    static const QStringList notSaves = {"vdf", "log", "txt", "ini", "json",
                                         "xml", "tmp", "bak", "dll", "exe"};
    QDirIterator saves(path, QDir::Files, QDirIterator::Subdirectories);
    while (saves.hasNext() && seen++ < 2000) {
      saves.next();
      if (notSaves.contains(saves.fileInfo().suffix(), Qt::CaseInsensitive)) {
        continue;
      }
      const QDateTime modified = saves.fileInfo().lastModified();
      if (!newest.isValid() || modified > newest) {
        newest = modified;
      }
    }
    return newest;
  }));
}

void FluentDashboard::showLastPlayed(const QDateTime& newest)
{
  if (!newest.isValid()) {
    m_lastPlayed->hide();
    return;
  }

  const qint64 days = newest.date().daysTo(QDate::currentDate());
  QString when;
  if (days == 0) {
    when = tr("today at %1").arg(QLocale().toString(newest.time(), QLocale::ShortFormat));
  } else if (days == 1) {
    when = tr("yesterday");
  } else if (days < 7) {
    when = tr("%1 days ago").arg(days);
  } else {
    when = QLocale().toString(newest.date(), QLocale::ShortFormat);
  }
  m_lastPlayed->setFullText(tr("Last saved %1").arg(when));
  m_lastPlayed->show();
}

void FluentDashboard::onQuickFilterChanged(int specialCategory)
{
  for (QPushButton* chip : m_chips) {
    chip->setChecked(chip->property("specialCategory").toInt() == specialCategory);
  }
}
