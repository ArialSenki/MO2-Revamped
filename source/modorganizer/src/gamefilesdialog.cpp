#include "gamefilesdialog.h"

#include "fluenticons.h"
#include "../../revamped/wine/qtstartup.h"
#include "fluentpanels.h"

#include <log.h>
#include <utility.h>

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace MOBase;
using namespace GameFileCheck;

namespace
{

constexpr char16_t ExtraGlyph   = 0xE710;  // Add
constexpr char16_t ChangedGlyph = 0xE70F;  // Edit
constexpr char16_t MissingGlyph = 0xE738;  // Remove
constexpr char16_t FullGlyph    = 0xE9D9;  // Diagnostic
constexpr char16_t CopyGlyph    = 0xE8C8;
constexpr char16_t CheckGlyph   = 0xE73E;
constexpr char16_t InfoGlyph    = 0xE946;

constexpr int PathRole = Qt::UserRole + 10;

// a folder with mods put in by hand can have tens of thousands of files
constexpr int MaxRows = 2000;

QToolButton* footerButton(char16_t glyph, const QString& text, const QString& tip,
                          QWidget* parent)
{
  auto* button = new QToolButton(parent);
  button->setObjectName(QStringLiteral("instanceHelpButton"));
  button->setText(text);
  button->setToolTip(tip);
  button->setIcon(FluentIcons::glyph(glyph, FluentIcons::Tone::Muted));
  button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  button->setAutoRaise(true);
  button->setCursor(Qt::PointingHandCursor);
  return button;
}

}  // namespace

GameFilesDialog::GameFilesDialog(QWidget* parent, const QString& gameName,
                                 const Options& options, bool modsInPlace)
    : QDialog(parent), m_options(options), m_gameName(gameName), m_modsInPlace(modsInPlace)
{
  setObjectName(QStringLiteral("GameFilesDialog"));
  setWindowTitle(tr("The game's files"));
  setMinimumSize(640, 420);
  resize(820, 600);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(10);

  auto* head = new QFrame(this);
  head->setProperty("fluentCard", true);
  auto* headLayout = new QVBoxLayout(head);
  headLayout->setContentsMargins(16, 12, 16, 14);
  headLayout->setSpacing(4);
  m_title = new QLabel(head);
  m_title->setObjectName(QStringLiteral("instanceDetailName"));
  m_title->setWordWrap(true);
  m_text = new QLabel(head);
  m_text->setObjectName(QStringLiteral("fluentSettingDescription"));
  m_text->setWordWrap(true);
  m_bar = new QProgressBar(head);
  m_bar->setTextVisible(false);
  headLayout->addWidget(m_title);
  headLayout->addWidget(m_text);
  headLayout->addWidget(m_bar);
  layout->addWidget(head);

  auto* card = new QFrame(this);
  card->setProperty("fluentCard", true);
  auto* cardLayout = new QVBoxLayout(card);
  cardLayout->setContentsMargins(8, 8, 8, 8);
  m_list = new QListWidget(card);
  m_list->setObjectName(QStringLiteral("instanceList"));
  m_list->setItemDelegate(new FluentPanels::RowDelegate(m_list, 48, 20));
  m_list->setFrameShape(QFrame::NoFrame);
  m_list->setMouseTracking(true);
  m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_list->setUniformItemSizes(false);
  m_list->setAccessibleName(tr("Files that differ"));
  cardLayout->addWidget(m_list);
  // in the list's place while there is nothing in it
  m_empty = new QLabel(card);
  m_empty->setFont(FluentIcons::font(40));
  m_empty->setAlignment(Qt::AlignCenter);
  cardLayout->addWidget(m_empty);
  layout->addWidget(card, 1);

  auto* footer = new QHBoxLayout;
  footer->setSpacing(8);
  m_full = footerButton(FullGlyph, tr("Check everything"),
                        tr("Read every file of the game whole, the large archives too. It "
                           "can take a few minutes."),
                        this);
  m_copy = footerButton(CopyGlyph, tr("Copy the list"),
                        tr("Copy the files found, to paste them somewhere"), this);
  footer->addWidget(m_full);
  footer->addWidget(m_copy);
  footer->addStretch(1);
  m_repair = new QPushButton(tr("Repair with Steam"), this);
  m_repair->setObjectName(QStringLiteral("gameFilesRepair"));
  m_repair->setToolTip(tr("Steam verifies the game and downloads what was changed or is "
                          "missing. It doesn't remove the files that aren't the game's."));
  m_open = new QPushButton(tr("Open folder"), this);
  m_open->setObjectName(QStringLiteral("gameFilesOpen"));
  m_open->setToolTip(tr("Show the selected file in Explorer, or the game folder"));
  auto* close = new QPushButton(tr("Close"), this);
  close->setObjectName(QStringLiteral("close"));
  for (QPushButton* b : {m_repair, m_open, close}) {
    b->setAutoDefault(false);
    footer->addWidget(b);
  }
  layout->addLayout(footer);

  connect(m_full, &QToolButton::clicked, this, [this] {
    start(true);
  });
  connect(m_copy, &QToolButton::clicked, this, [this] {
    QGuiApplication::clipboard()->setText(asText(m_report));
  });
  connect(m_repair, &QPushButton::clicked, this, [this] {
    log::info("game files: asking Steam to verify {}", m_report.appId);
    QDesktopServices::openUrl(QUrl(QStringLiteral("steam://validate/") + m_report.appId));
  });
  connect(m_open, &QPushButton::clicked, this, &GameFilesDialog::openSelected);
  connect(m_list, &QListWidget::itemActivated, this, &GameFilesDialog::openSelected);
  connect(close, &QPushButton::clicked, this, &QDialog::close);

  start(false);
}

GameFilesDialog::~GameFilesDialog()
{
  stop();
}

bool GameFilesDialog::availableFor(const QString& gameDir)
{
  return QFileInfo(QFileInfo(QDir::cleanPath(gameDir)).absolutePath())
             .fileName()
             .compare(QLatin1String("common"), Qt::CaseInsensitive) == 0;
}

void GameFilesDialog::done(int result)
{
  stop();
  QDialog::done(result);
}

void GameFilesDialog::stop()
{
  if (m_worker) {
    m_cancel = true;
    m_worker->wait();
    m_worker.reset();
  }
}

void GameFilesDialog::start(bool everything)
{
  stop();
  m_cancel             = false;
  m_options.everything = everything;
  m_title->setText(tr("Checking %1…").arg(m_gameName));
  m_text->setText(tr("The game folder is compared with Steam's own list of the game's files. "
                     "Nothing is changed."));
  m_bar->setRange(0, everything ? 1000 : 0);
  m_bar->setValue(0);
  m_bar->show();
  m_list->clear();
  showEmpty(FullGlyph, FluentIcons::Tone::Muted);
  m_full->setEnabled(false);
  m_copy->setEnabled(false);
  m_repair->setEnabled(false);

  // the worker only touches its own copies; what it finds comes back through
  // the window's event loop, and stop() waits for it before the window goes
  const Options options = m_options;
  m_worker.reset(QThread::create([this, options] {
    int shown         = -1;
    const auto report = GameFileCheck::check(
        options, m_cancel, [this, &shown, &options](qint64 done, qint64 total) {
          const int now = total > 0 ? static_cast<int>(done * 1000 / total) : 0;
          if (options.everything && now != shown) {
            shown = now;
            QMetaObject::invokeMethod(
                this,
                [this, now] {
                  m_bar->setValue(now);
                },
                Qt::QueuedConnection);
          }
        });
    QMetaObject::invokeMethod(
        this,
        [this, report] {
          showReport(report);
        },
        Qt::QueuedConnection);
  }));
  m_worker->start(QThread::LowPriority);
}

QString GameFilesDialog::guessText(Guess guess)
{
  switch (guess) {
  case Guess::Extender:
    return tr("script extender");
  case Guess::Graphics:
    return tr("ENB, ReShade or DXVK");
  case Guess::Mod:
    return tr("looks like a mod");
  case Guess::CreationClub:
    return tr("Creation Club, downloaded by the game");
  case Guess::Mo2:
    return tr("made by MO2, harmless");
  case Guess::Log:
    return tr("log file, harmless");
  case Guess::Program:
    return tr("patched or replaced program");
  case Guess::Plugin:
    return tr("changed by a tool, such as xEdit's cleaning");
  case Guess::None:
    break;
  }
  return {};
}

void GameFilesDialog::showReport(const Report& report)
{
  if (report.status == Status::Cancelled) {
    return;
  }
  m_report = report;
  m_bar->hide();
  m_list->clear();
  showEmpty(InfoGlyph, FluentIcons::Tone::Muted);
  m_full->setEnabled(report.status == Status::Done && !report.everything);
  m_copy->setEnabled(!report.findings.isEmpty());

  const int extra   = report.count(Kind::Extra);
  const int changed = report.count(Kind::Changed);
  const int missing = report.count(Kind::Missing);
  m_repair->setEnabled(!report.appId.isEmpty() &&
                       (changed + missing > 0 || report.status == Status::NoFileList));

  switch (report.status) {
  case Status::NotSteam:
    m_title->setText(tr("This game can't be checked"));
    m_text->setText(tr("MO2 can only check games installed with Steam, and Steam doesn't "
                       "have this folder as one of its games."));
    return;
  case Status::NotReady:
    m_title->setText(tr("Steam is updating the game"));
    m_text->setText(tr("Check it again once Steam has finished installing or updating it."));
    return;
  case Status::NoFileList:
    m_title->setText(tr("This game can't be checked yet"));
    m_text->setText(tr("Steam doesn't keep the list of this game's files on this PC. "
                       "\"Repair with Steam\" makes it verify the game, and after that MO2 "
                       "can usually check it."));
    return;
  default:
    break;
  }

  QString text;
  if (report.findings.isEmpty()) {
    showEmpty(CheckGlyph, FluentIcons::Tone::Success);
    m_title->setText(tr("The game folder is clean"));
    text = report.everything
               ? tr("All of its %1 files are as Steam installed them, and there are no others.")
                     .arg(report.checked)
               : tr("Its %1 files are the ones Steam installed, and there are no others. The "
                    "large archives were only compared by size; \"Check everything\" reads "
                    "them too.")
                     .arg(report.checked);
  } else {
    m_empty->hide();
    m_list->show();
    m_title->setText(tr("%1 added, %2 changed, %3 missing").arg(extra).arg(changed).arg(missing));
    text = tr("Not everything here is a problem: a 4 GB patch, a cleaned plugin or the "
              "Creation Club's files are normal. Files added by hand are always on, "
              "whatever the profile.");
  }
  if (m_modsInPlace) {
    text += QStringLiteral("\n") +
            tr("Some files of your mods are in the game folder right now because a program "
               "is running; they are listed too, and MO2 takes them out when it closes.");
  }
  m_text->setText(text);

  const QDir gameDir(m_options.gameDir);
  const auto group = [&](Kind kind, const QString& name, char16_t glyph,
                         FluentIcons::Tone tone) {
    const int count = report.count(kind);
    if (count == 0) {
      return;
    }
    auto* header = new QListWidgetItem(tr("%1 (%2)").arg(name).arg(count), m_list);
    header->setData(FluentPanels::HeaderRole, true);
    header->setFlags(Qt::NoItemFlags);
    const QIcon icon = FluentIcons::glyph(glyph, tone);
    int rows         = 0;
    for (const Finding& f : report.findings) {
      if (f.kind != kind) {
        continue;
      }
      if (++rows > MaxRows) {
        auto* more = new QListWidgetItem(
            tr("…and %1 more: \"Copy the list\" has them all").arg(count - MaxRows), m_list);
        more->setData(FluentPanels::HeaderRole, true);
        more->setFlags(Qt::NoItemFlags);
        break;
      }
      QStringList caption;
      const QString folder = f.path.section(QLatin1Char('/'), 0, -2);
      if (!folder.isEmpty()) {
        caption << QDir::toNativeSeparators(folder);
      }
      caption << localizedByteSize(f.size);
      if (const QString guess = guessText(f.guess); !guess.isEmpty()) {
        caption << guess;
      }
      auto* item = new QListWidgetItem(icon, f.path.section(QLatin1Char('/'), -1), m_list);
      item->setData(FluentPanels::CaptionRole, caption.join(QStringLiteral(" · ")));
      item->setData(PathRole, gameDir.filePath(f.path));
      item->setToolTip(QDir::toNativeSeparators(f.path));
    }
  };
  group(Kind::Changed, tr("Changed"), ChangedGlyph, FluentIcons::Tone::Caution);
  // E738 has no bundled SVG. Wine without Segoe uses the boxed minus.
  const char16_t missingIcon = mo2r::wine::nativeWine() && !FluentIcons::hasGlyphFont()
                               ? 0xF166 : MissingGlyph;
  group(Kind::Missing, tr("Missing"), missingIcon, FluentIcons::Tone::Critical);
  group(Kind::Extra, tr("Not the game's"), ExtraGlyph, FluentIcons::Tone::Accent);
}

void GameFilesDialog::showEmpty(char16_t glyph, FluentIcons::Tone tone)
{
  FluentIcons::setGlyph(m_empty, glyph, 40, tone);
  QPalette palette = m_empty->palette();
  palette.setColor(QPalette::WindowText, FluentIcons::color(tone));
  m_empty->setPalette(palette);
  m_list->hide();
  m_empty->show();
}

void GameFilesDialog::openSelected()
{
  const auto* item = m_list->currentItem();
  const QString path = item != nullptr ? item->data(PathRole).toString() : QString();
  // a missing file has nothing to show: the game folder
  shell::Explore(!path.isEmpty() && QFileInfo::exists(path) ? path : m_options.gameDir);
}

QString GameFilesDialog::asText(const Report& report)
{
  QStringList lines;
  const auto group = [&](Kind kind, const QString& name) {
    if (report.count(kind) == 0) {
      return;
    }
    lines << name + QLatin1Char(':');
    for (const Finding& f : report.findings) {
      if (f.kind == kind) {
        lines << QStringLiteral("  ") + QDir::toNativeSeparators(f.path);
      }
    }
  };
  group(Kind::Changed, tr("Changed"));
  group(Kind::Missing, tr("Missing"));
  group(Kind::Extra, tr("Not the game's"));
  return lines.join(QLatin1Char('\n'));
}
