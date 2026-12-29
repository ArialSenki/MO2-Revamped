#include "collectiondialog.h"

#include "collectionbrowser.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "nexusinterface.h"
#include "organizercore.h"
#include "profile.h"
#include "screenfitter.h"
#include "settings.h"

#include "revampedtheme.h"
#include <utility.h>

#include <QJsonObject>
#include <QMap>
#include <algorithm>
#include <QProgressBar>
#include <QRegularExpression>

#include <QScopedValueRollback>
#include <QScrollArea>
#include <QResizeEvent>
#include <QMoveEvent>
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QStandardItemModel>
#include <QGuiApplication>
#include <QRadioButton>
#include <QScreen>
#include <QWindow>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

using namespace MOBase;
using namespace Collections;
using Status = CollectionSession::Status;
using Stage  = CollectionSession::Stage;

namespace
{

constexpr char16_t ProfileGlyph   = 0xE77B;  // Contact
constexpr char16_t SeparatorGlyph = 0xE8FD;  // BulletedList
constexpr char16_t NextGlyph      = 0xE8A7;  // OpenInNewWindow
constexpr char16_t InstanceGlyph  = 0xE8B7;  // Folder
constexpr char16_t CurrentGlyph   = 0xE73E;  // CheckMark
constexpr char16_t DownloadGlyph  = 0xE896;  // Download

// the header's picture, as the Wabbajack list window's
const QSize ImageSize(256, 144);

// The window asks for the page separately from the session's install requests.
bool collectionPageOffline()
{
  const Settings* settings = Settings::maybeInstance();
  return settings && settings->network().offlineMode();
}

// what the window shows of the collection's page; the session asks Nexus for
// what the install needs
const char* InfoQuery = R"(query ($slug: String!) {
  collection(slug: $slug, viewAdultContent: true) {
    summary
    description
    adultContent
    endorsements
    totalDownloads
    category { name }
    game { domainName }
    tileImage { thumbnailUrl(size: med) }
    latestPublishedRevision { gameVersions { reference } }
  }
})";

enum Column
{
  ColName = 0,
  ColVersion,
  ColSize,
  ColSource,
  ColRequired,
  ColStatus,
  ColCount
};

constexpr int RowRole = Qt::UserRole + 1;

}  // namespace

namespace
{

// the curator's Markdown loads nothing: an image of a file:// or UNC path
// would make Windows sign in to that server with the user's account
class SafeTextBrowser : public QTextBrowser
{
public:
  using QTextBrowser::QTextBrowser;

  QVariant loadResource(int type, const QUrl& url) override
  {
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("data") || scheme == QLatin1String("qrc")) {
      return QTextBrowser::loadResource(type, url);
    }
    return {};
  }
};

// text from the collection, shown as it is: a tooltip with markup would load
// its images the same way
QString plainTip(const QString& text)
{
  return text.isEmpty() ? QString() : Qt::convertFromPlainText(text, Qt::WhiteSpaceNormal);
}

// Keep the full plain text in QLabel for accessibility. Elide only at
// paint time so a resize or font change uses the current column width.
class CollectionStepCaption final : public QLabel
{
public:
  using QLabel::QLabel;

protected:
  void paintEvent(QPaintEvent* event) override
  {
    const QRect area = contentsRect();
    const QString shown = fontMetrics().elidedText(text().simplified(),
                                                   Qt::ElideMiddle, area.width());
    if (shown == text()) {
      QLabel::paintEvent(event);
      return;
    }
    QPainter painter(this);
    painter.setPen(palette().color(foregroundRole()));
    painter.drawText(area, Qt::AlignLeading | Qt::AlignVCenter, shown);
  }
};

}  // namespace

CollectionDialog::CollectionDialog(OrganizerCore& core, const CollectionLink& link,
                                   QWidget* anchor)
    // a window of its own, with its own taskbar button: no parent, so Windows
    // doesn't keep it over the main window, which stays usable
    : QDialog(nullptr, Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                           Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint),
      m_core(core), m_session(new CollectionSession(core, link, this)), m_anchor(anchor)
{
  setAttribute(Qt::WA_DeleteOnClose);
  // DialogPlacement leaves it alone: no owner, its own place and size
  setProperty("mo2rOwnWindow", true);
  setProperty("mo2rOwnPosition", true);
  setupUi();
  m_fitter = new ScreenFitter(this, QSize(900, 640));
  // the wheel over the install choices scrolls the page rather than
  // changing them (see MOApplication::dispatch)
  setProperty("fluentWheelScrollsPage", true);
  placeWindow();

  // MO2 may still be starting (a collection link on its command line): the main
  // window is then shown and maximized after this; the window follows it for a
  // few seconds, unless the user has moved or resized it by then
  if (m_anchor != nullptr) {
    m_anchor->installEventFilter(this);
    m_placedAt.start();
  }

  // once MO2 has finished opening its own windows, this one comes to the front
  // (unless a dialog of MO2 is waiting for an answer)
  for (int delay : {700, 2000}) {
    QTimer::singleShot(delay, this, [this] {
      if (isVisible() && !isMinimized() && QApplication::activeModalWidget() == nullptr) {
        raise();
        activateWindow();
      }
    });
  }

  // many changes in a moment show once
  m_changeTimer.setSingleShot(true);
  m_changeTimer.setInterval(150);
  connect(&m_changeTimer, &QTimer::timeout, this, &CollectionDialog::onChanged);
  connect(m_session, &CollectionSession::changed, this, [this] {
    if (!m_changeTimer.isActive()) {
      m_changeTimer.start();
    }
  });
  connect(m_session, &CollectionSession::entryChanged, this,
          &CollectionDialog::onEntryChanged);
  connect(m_session, &CollectionSession::finished, this, [this] {
    onChanged();
    // MO2 Revamped: never takes the focus from what the user is doing (a game,
    // another program, another MO2 window): in front only when MO2 is, else
    // its taskbar button flashes
    if (QApplication::applicationState() == Qt::ApplicationActive &&
        QApplication::activeModalWidget() == nullptr) {
      raise();
    } else {
      QApplication::alert(this);
    }
  });

  auto& nexus = NexusInterface::instance();
  // the status line says when the requests go on, and goes back after it
  connect(&nexus, &NexusInterface::requestsPaused, this, [this](const QDateTime& until) {
    onChanged();
    const qint64 ms = QDateTime::currentDateTimeUtc().msecsTo(until) + 1500;
    QTimer::singleShot(static_cast<int>(std::clamp<qint64>(ms, 1000, qint64(3) * 3600 * 1000)), this,
                       [this] {
                         onChanged();
                       });
  });
  connect(&nexus, &NexusInterface::nxmApiV2Available, this, &CollectionDialog::onInfo);
  connect(&nexus, &NexusInterface::nxmRequestFailed, this, &CollectionDialog::onInfoFailed);

  onChanged();
  QTimer::singleShot(0, m_session, &CollectionSession::load);
  QTimer::singleShot(0, this, &CollectionDialog::requestInfo);
}

CollectionDialog::~CollectionDialog() = default;

void CollectionDialog::placeWindow()
{
  // maximized, it already fills the main window's screen; un-maximizing gives
  // back the size placed below
  if (isMaximized()) {
    return;
  }
  QWidget* anchor = m_anchor;
  QScreen* screen = anchor != nullptr ? anchor->screen() : QGuiApplication::primaryScreen();
  if (screen == nullptr) {
    // cov-exclude: Qt always has a screen for a widget (the primary one without a main window)
    return;
  }
  const QRect available = screen->availableGeometry();

  // sized by the screen, not by the main window, which may be small or not
  // shown yet; centred over the main window when it is shown
  const bool overWindow = anchor != nullptr && anchor->isVisible() &&
                          !anchor->isMinimized() &&
                          available.contains(anchor->frameGeometry().center());
  const QPoint middle = overWindow ? anchor->frameGeometry().center() : available.center();
  if (m_placedOnce) {
    m_fitter->place(screen, middle);
    return;
  }
  m_placedOnce = true;
  // where and as the user left it last time: then it doesn't follow the main
  // window
  if (m_fitter->restore(QStringLiteral("collection_dialog"), screen, middle)) {
    m_userPlaced = true;
  }
}

bool CollectionDialog::eventFilter(QObject* watched, QEvent* event)
{
  if (watched == m_anchor.data() && m_placedAt.isValid() &&
      (event->type() == QEvent::Show || event->type() == QEvent::WindowStateChange ||
       event->type() == QEvent::Resize)) {
    if (m_placedAt.elapsed() > 5000 || m_userPlaced) {
      m_anchor->removeEventFilter(this);
      m_placedAt.invalidate();
    } else {
      // after the main window has applied its new state
      QTimer::singleShot(0, this, [this] {
        if (!m_userPlaced) {
          m_placing = true;
          placeWindow();
          m_placing = false;
        }
        // a window of its own: the main window, shown after it, would cover it
        if (isVisible() && !isMinimized()) {
          raise();
          activateWindow();
        }
      });
    }
  }
  return QDialog::eventFilter(watched, event);
}

void CollectionDialog::moveEvent(QMoveEvent* e)
{
  QDialog::moveEvent(e);
  // a move the window manager made because the user dragged it
  if (!m_placing && isVisible() && e->spontaneous()) {
    m_userPlaced = true;
  }
}

void CollectionDialog::resizeEvent(QResizeEvent* e)
{
  QDialog::resizeEvent(e);
  // the size by the screen is ScreenFitter's; this only stops the window
  // following the main window once the user has sized it
  if (!m_placing && isVisible() && e->spontaneous() && !isMaximized()) {
    m_userPlaced = true;
  }
}

bool CollectionDialog::claims(const QString& nxmUrl) const
{
  return m_session->claims(nxmUrl);
}

void CollectionDialog::setAutoStart(bool b)
{
  m_session->setAutoStart(b);
}

void CollectionDialog::setSwitchProfile(std::function<bool(const QString&)> f)
{
  m_session->setSwitchProfile(std::move(f));
}

void CollectionDialog::setOpenUpdate(std::function<void(const QString&, int)> f)
{
  m_openUpdate = std::move(f);
}

void CollectionDialog::setUpdateFrom(int revision)
{
  m_session->setUpdateFrom(revision);
}

void CollectionDialog::setRunLoot(std::function<void()> f)
{
  m_runLoot = std::move(f);
}

bool CollectionDialog::isRunning() const
{
  return m_session->stage() == Stage::Running;
}

bool CollectionDialog::askToPause(QWidget* parent, const QString& action)
{
  if (!isRunning()) {
    return true;
  }
  int mods = 0, installed = 0;
  for (const auto& e : m_session->entries()) {
    if (e.selected && e.status != Status::Skipped) {
      ++mods;
      installed += e.status == Status::Installed ? 1 : 0;
    }
  }
  FluentContentDialog dialog(
      parent, QStringLiteral("CollectionPauseDialog"), tr("A collection is installing"),
      tr("\"%1\" is being installed (%2 of %3 mods). %4 now would use the mods as "
         "they were before it started, or put its mods in the wrong profile. Pause "
         "the collection first? It continues from the same place when you press "
         "Continue in its window.")
          .arg(m_session->displayName())
          .arg(installed)
          .arg(mods)
          .arg(action));
  auto* pause = dialog.addButton(tr("Pause and go on"), true);
  auto* keep  = dialog.addButton(tr("Keep installing"));
  connect(pause, &QPushButton::clicked, &dialog, &QDialog::accept);
  connect(keep, &QPushButton::clicked, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted) {
    return false;
  }
  m_session->pause();
  return true;
}

std::optional<CollectionLink> CollectionDialog::askLink(QWidget* parent)
{
  FluentContentDialog dlg(
      parent, QStringLiteral("CollectionLinkDialog"), tr("Download a Nexus collection"),
      tr("Paste the address of the collection's page on Nexus Mods. Its latest "
         "revision is installed."));
  auto* caption = new QLabel(tr("Collection address"), &dlg);
  caption->setObjectName(QStringLiteral("instanceNameLabel"));
  auto* edit = new QLineEdit(&dlg);
  edit->setPlaceholderText(
      QStringLiteral("https://www.nexusmods.com/games/…/collections/…"));
  caption->setBuddy(edit);
  auto* error = new QLabel(&dlg);
  error->setObjectName(QStringLiteral("instanceNameValidation"));
  error->setWordWrap(true);
  error->hide();
  dlg.body()->addWidget(caption);
  dlg.body()->addWidget(edit);
  dlg.body()->addWidget(error);
  // a taller window keeps the label right above its field
  dlg.body()->addStretch(1);

  const QString clip = QApplication::clipboard()->text().trimmed();
  if (clip.contains(QStringLiteral("/collections/")) && parseCollectionLink(clip)) {
    edit->setText(clip);
    edit->selectAll();
  }

  auto* ok     = dlg.addButton(tr("Open"), true);
  auto* cancel = dlg.addButton(tr("Cancel"));
  connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
  connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);

  auto check = [&] {
    const QString t   = edit->text().trimmed();
    const bool valid  = parseCollectionLink(t).has_value();
    const bool show   = !t.isEmpty() && !valid;
    error->setText(show ? tr("This isn't the address of a collection.") : QString());
    error->setVisible(show);
    ok->setEnabled(valid);
  };
  connect(edit, &QLineEdit::textChanged, &dlg, check);
  check();

  dlg.resize(520, dlg.sizeHint().height());
  if (dlg.exec() != QDialog::Accepted) {
    return std::nullopt;
  }
  return parseCollectionLink(edit->text());
}

// ---------------------------------------------------------------------------
// building the window

void CollectionDialog::setupUi()
{
  setObjectName(QStringLiteral("CollectionDialog"));
  setWindowTitle(tr("Nexus collection"));

  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(16, 16, 16, 12);
  outer->setSpacing(8);
  // the content changes inside the window: text, rows, notices and the
  // summary never resize or move it
  outer->setSizeConstraint(QLayout::SetNoConstraint);

  // the cards keep their height: in a window too short for them they scroll
  // instead of being squeezed on top of each other
  auto* scroll = new QScrollArea(this);
  scroll->setObjectName(QStringLiteral("collectionScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* content = new QWidget(scroll);
  content->setObjectName(QStringLiteral("collectionContent"));
  content->setAutoFillBackground(false);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(8);

  // as the Wabbajack list window: what it is, what it needs, the author's
  // notes, then the steps of the install and the mods
  layout->addWidget(createHeader());
  layout->addWidget(createNeeds());
  layout->addWidget(createInstructions());
  layout->addWidget(createSteps());
  layout->addWidget(createMods(), 1);
  layout->addWidget(createOptions());
  layout->addWidget(createSummary());
  m_modsCard->setMinimumHeight(260);
  m_optionsCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
  scroll->setWidget(content);
  outer->addWidget(scroll, 1);
  layout = outer;

  auto* footer = new QHBoxLayout;
  footer->setSpacing(8);
  m_status = new QLabel(this);
  m_status->setObjectName(QStringLiteral("instanceDetailCaption"));
  // plain: it shows Nexus' error text
  m_status->setTextFormat(Qt::PlainText);
  m_status->setWordWrap(true);
  m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  footer->addWidget(m_status, 1);

  m_next = new QPushButton(FluentIcons::glyph(NextGlyph), tr("Open next on Nexus"), this);
  m_next->setObjectName(QStringLiteral("collectionNext"));
  m_next->setAutoDefault(false);
  m_next->setToolTip(tr("Opens the next file's page on Nexus. Press \"Slow download\" "
                        "there and the file comes to Mod Organizer."));
  m_start = new QPushButton(tr("Start"), this);
  m_start->setObjectName(QStringLiteral("collectionStart"));
  m_start->setProperty("fluentPrimary", true);
  m_start->setAutoDefault(false);
  m_start->setMinimumWidth(102);
  m_cancel = new QPushButton(tr("Cancel"), this);
  m_cancel->setObjectName(QStringLiteral("collectionCancel"));
  m_cancel->setAutoDefault(false);
  m_cancel->setMinimumWidth(102);
  // a newer revision of a collection installed before
  m_update = new QPushButton(this);
  m_update->setObjectName(QStringLiteral("collectionUpdate"));
  m_update->setAutoDefault(false);
  m_update->hide();
  footer->addWidget(m_update);
  connect(m_update, &QPushButton::clicked, this, [this] {
    const int latest = m_session->latestRevision();
    if (!m_openUpdate || latest <= m_session->revision()) {
      return;
    }
    const auto open   = m_openUpdate;
    const QString link = m_session->revisionLink(latest);
    const int from    = m_session->revision();
    close();
    open(link, from);
  });
  m_retryFailed = new QPushButton(tr("Retry failed"), this);
  m_retryFailed->setObjectName(QStringLiteral("collectionRetryFailed"));
  m_retryFailed->setAutoDefault(false);
  m_retryFailed->setToolTip(tr("Tries every file that failed again."));
  m_retryFailed->hide();
  footer->addWidget(m_retryFailed);
  connect(m_retryFailed, &QPushButton::clicked, this, [this] {
    m_session->retryFailed();
  });
  footer->addWidget(m_next);
  footer->addWidget(m_start);
  footer->addWidget(m_cancel);
  layout->addLayout(footer);

  connect(m_next, &QPushButton::clicked, this, [this] {
    if (!m_session->openNext()) {
      m_status->setText(tr("All files from Nexus have arrived."));
    }
  });
  connect(m_start, &QPushButton::clicked, this, [this] {
    if (m_session->stage() == Stage::Running) {
      m_session->pause();
    } else {
      m_session->start();
    }
  });
  connect(m_cancel, &QPushButton::clicked, this, &QDialog::close);
}

QFrame* CollectionDialog::createHeader()
{
  auto* card = new QFrame(this);
  card->setObjectName(QStringLiteral("collectionHeaderCard"));
  card->setProperty("fluentCard", true);
  // as tall as its text
  card->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  auto* layout = new QHBoxLayout(card);
  layout->setContentsMargins(18, 14, 18, 14);
  layout->setSpacing(14);

  // the collection's picture, once Nexus has sent it
  m_image = new QLabel(card);
  m_image->setObjectName(QStringLiteral("collectionImage"));
  m_image->setFixedSize(ImageSize);
  m_image->setAlignment(Qt::AlignCenter);
  m_image->hide();
  layout->addWidget(m_image, 0, Qt::AlignTop);

  auto* names = new QVBoxLayout;
  names->setSpacing(4);
  m_name = new QLabel(card);
  m_name->setObjectName(QStringLiteral("instanceDetailName"));
  m_name->setTextFormat(Qt::PlainText);
  m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  m_name->setWordWrap(true);
  m_name->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_caption = new QLabel(card);
  m_caption->setObjectName(QStringLiteral("instanceDetailCaption"));
  m_caption->setTextFormat(Qt::PlainText);
  m_caption->setWordWrap(true);
  m_about = new QLabel(card);
  m_about->setObjectName(QStringLiteral("collectionSummary"));
  m_about->setWordWrap(true);
  m_about->setTextFormat(Qt::PlainText);
  m_about->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_about->hide();

  // the collection's page: a button straight in the card's layout (a widget
  // around it is painted as a panel of its own)
  auto* links = new QHBoxLayout;
  links->setContentsMargins(0, 4, 0, 0);
  links->setSpacing(8);
  m_page = new QPushButton(FluentIcons::glyph(NextGlyph), tr("Collection page"), card);
  m_page->setObjectName(QStringLiteral("collectionPage"));
  m_page->setAutoDefault(false);
  m_page->hide();
  links->addWidget(m_page);
  links->addStretch(1);
  connect(m_page, &QPushButton::clicked, this, [this] {
    const QUrl url(m_page->property("mo2rUrl").toString());
    if (url.isValid() && url.scheme() == u"https") {
      shell::Open(url);
    }
  });

  names->addWidget(m_name);
  names->addWidget(m_caption);
  names->addWidget(m_about);
  names->addLayout(links);
  names->addStretch(1);
  layout->addLayout(names, 1);

  m_loading = new QLabel(card);
  m_loading->setObjectName(QStringLiteral("fluentStatCaption"));
  m_loading->setTextFormat(Qt::PlainText);
  m_loading->setWordWrap(true);
  layout->addWidget(m_loading, 0, Qt::AlignTop | Qt::AlignRight);
  return card;
}

QFrame* CollectionDialog::createNeeds()
{
  m_needsCard = new QFrame(this);
  m_needsCard->setObjectName(QStringLiteral("collectionNeedsCard"));
  m_needsCard->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(m_needsCard);
  layout->setContentsMargins(14, 10, 14, 10);
  layout->setSpacing(6);

  auto* title = new QLabel(tr("What it needs"), m_needsCard);
  title->setObjectName(QStringLiteral("fluentCardTitle"));
  layout->addWidget(title);

  m_needs = new QLabel(m_needsCard);
  m_needs->setWordWrap(true);
  m_needs->setTextFormat(Qt::RichText);
  m_needs->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(m_needs);

  m_needsNotes = new QLabel(m_needsCard);
  m_needsNotes->setObjectName(QStringLiteral("instanceDetailCaption"));
  m_needsNotes->setWordWrap(true);
  m_needsNotes->setTextFormat(Qt::PlainText);
  m_needsNotes->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_needsNotes->hide();
  layout->addWidget(m_needsNotes);

  m_needsCard->hide();
  return m_needsCard;
}

// the install in three steps, each with its own progress: the files come, the
// mods are installed, then the order, plugins and the rest of the collection
QFrame* CollectionDialog::createSteps()
{
  m_stepsCard = new QFrame(this);
  m_stepsCard->setObjectName(QStringLiteral("collectionStepsCard"));
  m_stepsCard->setProperty("fluentCard", true);
  m_stepsCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  auto* layout = new QHBoxLayout(m_stepsCard);
  layout->setContentsMargins(14, 10, 14, 12);
  layout->setSpacing(18);

  const QString titles[] = {tr("1. Download the files"), tr("2. Install the mods"),
                            tr("3. Order and finish")};
  for (int i = 0; i < 3; ++i) {
    auto* column = new QVBoxLayout;
    column->setSpacing(4);
    auto* title = new QLabel(titles[i], m_stepsCard);
    title->setObjectName(QStringLiteral("fluentCardTitle"));
    m_stepBar[i] = new QProgressBar(m_stepsCard);
    m_stepBar[i]->setObjectName(QStringLiteral("collectionStepBar"));
    m_stepBar[i]->setTextVisible(false);
    m_stepBar[i]->setRange(0, 1);
    m_stepBar[i]->setValue(0);
    m_stepBar[i]->setAccessibleName(titles[i]);
    m_stepText[i] = new CollectionStepCaption(m_stepsCard);
    m_stepText[i]->setObjectName(QStringLiteral("fluentStatCaption"));
    // plain: it names the mod being installed, as the collection's author
    // wrote it, and a rich-text guess would load an <img src> from a share
    m_stepText[i]->setTextFormat(Qt::PlainText);
    // one line, its height fixed: a longer text never moves the bars
    m_stepText[i]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    column->addWidget(title);
    column->addWidget(m_stepBar[i]);
    column->addWidget(m_stepText[i]);
    layout->addLayout(column, 1);
  }

  m_stepsCard->hide();
  return m_stepsCard;
}

QFrame* CollectionDialog::createInstructions()
{
  m_instructionsCard = new QFrame(this);
  m_instructionsCard->setObjectName(QStringLiteral("collectionInstructionsCard"));
  m_instructionsCard->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(m_instructionsCard);
  layout->setContentsMargins(14, 10, 8, 8);
  layout->setSpacing(4);

  auto* title = new QLabel(tr("Author's notes"), m_instructionsCard);
  title->setObjectName(QStringLiteral("fluentCardTitle"));
  layout->addWidget(title);

  m_instructions = new SafeTextBrowser(m_instructionsCard);
  m_instructions->setObjectName(QStringLiteral("collectionInstructions"));
  m_instructions->setFrameShape(QFrame::NoFrame);
  // the curator's links open in the browser, web addresses only
  m_instructions->setOpenLinks(false);
  m_instructions->setOpenExternalLinks(false);
  connect(m_instructions, &QTextBrowser::anchorClicked, this, [](const QUrl& url) {
    const QString scheme = url.scheme().toLower();
    if (url.isValid() && (scheme == "http" || scheme == "https")) {
      shell::Open(url);
    }
  });
  m_instructions->setMaximumHeight(160);
  layout->addWidget(m_instructions);

  m_instructionsCard->hide();
  return m_instructionsCard;
}

QFrame* CollectionDialog::createMods()
{
  m_modsCard = new QFrame(this);
  m_modsCard->setObjectName(QStringLiteral("collectionModsCard"));
  m_modsCard->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(m_modsCard);
  layout->setContentsMargins(8, 10, 8, 8);
  layout->setSpacing(6);

  auto* title = new QHBoxLayout;
  title->setContentsMargins(6, 0, 6, 2);
  auto* heading = new QLabel(tr("Mods"), m_modsCard);
  heading->setObjectName(QStringLiteral("fluentCardTitle"));
  m_count = new QLabel(m_modsCard);
  m_count->setObjectName(QStringLiteral("fluentStatCaption"));
  title->addWidget(heading);
  title->addStretch(1);
  title->addWidget(m_count);
  layout->addLayout(title);

  m_tree = new QTreeWidget(m_modsCard);
  m_tree->setObjectName(QStringLiteral("collectionModList"));
  m_tree->setColumnCount(ColCount);
  m_tree->setHeaderLabels({tr("Name"), tr("Version"), tr("Size"), tr("Source"),
                           tr("Required"), tr("Status")});
  m_tree->setRootIsDecorated(false);
  m_tree->setUniformRowHeights(true);
  m_tree->setAlternatingRowColors(false);
  m_tree->setFrameShape(QFrame::NoFrame);
  m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
  m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
  m_tree->setAccessibleName(tr("Mods"));
  m_tree->header()->setStretchLastSection(true);
  m_tree->header()->setSectionResizeMode(ColName, QHeaderView::Interactive);
  m_tree->setColumnWidth(ColName, 360);
  m_tree->setColumnWidth(ColVersion, 90);
  m_tree->setColumnWidth(ColSize, 90);
  m_tree->setColumnWidth(ColSource, 90);
  m_tree->setColumnWidth(ColRequired, 90);
  layout->addWidget(m_tree, 1);

  // a mod from outside Nexus: what to do, and the buttons for it
  m_external = new QFrame(m_modsCard);
  m_external->setObjectName(QStringLiteral("collectionExternal"));
  auto* ext = new QHBoxLayout(m_external);
  ext->setContentsMargins(6, 4, 6, 2);
  ext->setSpacing(8);
  m_externalText = new QLabel(m_external);
  m_externalText->setWordWrap(true);
  m_externalText->setTextInteractionFlags(Qt::TextBrowserInteraction);
  m_externalText->setOpenExternalLinks(false);
  ext->addWidget(m_externalText, 1);
  m_externalOpen   = new QPushButton(tr("Open"), m_external);
  m_externalChoose = new QPushButton(tr("Choose file…"), m_external);
  m_externalDone   = new QPushButton(tr("Mark as done"), m_external);
  for (auto* b : {m_externalOpen, m_externalChoose, m_externalDone}) {
    b->setAutoDefault(false);
    ext->addWidget(b, 0, Qt::AlignVCenter);
  }
  layout->addWidget(m_external);
  m_external->hide();

  m_notes = new QLabel(m_modsCard);
  m_notes->setObjectName(QStringLiteral("instanceDetailCaption"));
  m_notes->setWordWrap(true);
  m_notes->setContentsMargins(6, 0, 6, 0);
  m_notes->hide();
  layout->addWidget(m_notes);

  connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int col) {
    if (col == ColName && (item->flags() & Qt::ItemIsUserCheckable)) {
      m_session->setSelected(item->data(ColName, RowRole).toInt(),
                             item->checkState(ColName) == Qt::Checked);
    }
  });
  connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] {
    updateExternal();
  });
  connect(m_tree, &QTreeWidget::customContextMenuRequested, this,
          &CollectionDialog::showMenu);
  connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
    m_session->openPage(item->data(ColName, RowRole).toInt());
  });
  connect(m_externalOpen, &QPushButton::clicked, this, [this] {
    m_session->openPage(currentRow());
  });
  connect(m_externalChoose, &QPushButton::clicked, this, [this] {
    chooseFile(currentRow());
  });
  connect(m_externalDone, &QPushButton::clicked, this, [this] {
    m_session->markDone(currentRow());
  });

  return m_modsCard;
}

QFrame* CollectionDialog::createOptions()
{
  m_optionsCard = new QFrame(this);
  m_optionsCard->setObjectName(QStringLiteral("collectionOptionsCard"));
  m_optionsCard->setProperty("fluentCard", true);
  auto* rows = new QVBoxLayout(m_optionsCard);
  rows->setContentsMargins(0, 2, 0, 2);
  rows->setSpacing(0);

  auto description = [](QFrame* row) {
    return row->findChild<QLabel*>(QStringLiteral("fluentSettingDescription"));
  };

  // where: a choice, its name beside it, and a line that follows the choice
  m_targetCombo = new QComboBox(m_optionsCard);
  m_targetCombo->setObjectName(QStringLiteral("collectionTarget"));
  m_targetCombo->addItem(tr("New instance"),
                         static_cast<int>(CollectionSession::Target::NewInstance));
  m_targetCombo->addItem(tr("New profile"),
                         static_cast<int>(CollectionSession::Target::NewProfile));
  m_targetCombo->addItem(tr("Current profile"),
                         static_cast<int>(CollectionSession::Target::CurrentProfile));
  m_targetName = new QLineEdit(m_optionsCard);
  m_targetName->setObjectName(QStringLiteral("collectionTargetName"));
  auto* targetRow = FluentPanels::addEditRow(m_optionsCard, InstanceGlyph,
                                             tr("Install into"), QStringLiteral(" "),
                                             {m_targetCombo, m_targetName});
  m_targetText = description(targetRow);
  m_targetCombo->setMinimumWidth(170);
  m_targetName->setMinimumWidth(220);

  // the separator, and whether categories get their own
  m_separator = new QLineEdit(m_optionsCard);
  m_separator->setObjectName(QStringLiteral("collectionSeparator"));
  m_byCategory = new QCheckBox(tr("Separators by category"), m_optionsCard);
  m_byCategory->setObjectName(QStringLiteral("collectionByCategory"));
  m_byCategory->setToolTip(tr("The mods go under a separator for each category, when "
                              "the collection's order allows it."));
  FluentPanels::addEditRow(m_optionsCard, SeparatorGlyph, tr("Separator"),
                           tr("The collection's mods go under a separator with this "
                              "name."),
                           {m_separator, m_byCategory});
  m_separator->setMinimumWidth(220);

  // how the files come: for Premium a choice, page by page the next page
  m_modeCombo = new QComboBox(m_optionsCard);
  m_modeCombo->setObjectName(QStringLiteral("collectionDownloadMode"));
  m_modeCombo->addItem(tr("Automatic (Premium)"), 1);
  m_modeCombo->addItem(tr("Page by page on Nexus"), 0);
  m_autoOpen = new QCheckBox(tr("Open the next page automatically"), m_optionsCard);
  m_autoOpen->setObjectName(QStringLiteral("collectionAutoOpen"));
  auto* downloadRow = FluentPanels::addEditRow(m_optionsCard, DownloadGlyph,
                                               tr("Downloads"), QStringLiteral(" "),
                                               {m_modeCombo, m_autoOpen});
  m_downloadText = description(downloadRow);
  m_modeCombo->setMinimumWidth(220);

  connect(m_targetCombo, &QComboBox::activated, this, [this] {
    m_session->setTarget(
        static_cast<CollectionSession::Target>(m_targetCombo->currentData().toInt()));
    onChanged();
  });
  connect(m_targetName, &QLineEdit::textEdited, this, [this](const QString& text) {
    if (m_session->target() == CollectionSession::Target::NewInstance) {
      m_session->setInstanceName(text.trimmed());
    } else {
      m_session->setProfileName(text.trimmed());
    }
    updateButtons();
  });
  connect(m_separator, &QLineEdit::editingFinished, this, [this] {
    m_session->setSeparatorName(m_separator->text().trimmed());
  });
  connect(m_byCategory, &QCheckBox::toggled, this, [this](bool on) {
    m_session->setCategorySeparators(on);
  });
  connect(m_modeCombo, &QComboBox::activated, this, [this] {
    m_session->setAutoDownload(m_modeCombo->currentData().toInt() == 1);
    updateButtons();
  });
  connect(m_autoOpen, &QCheckBox::toggled, this, [this](bool on) {
    m_session->setAutoOpenNext(on);
  });

  return m_optionsCard;
}

QFrame* CollectionDialog::createSummary()
{
  m_summaryCard = new QFrame(this);
  m_summaryCard->setObjectName(QStringLiteral("collectionSummaryCard"));
  m_summaryCard->setProperty("fluentCard", true);
  auto* layout = new QVBoxLayout(m_summaryCard);
  layout->setContentsMargins(14, 10, 8, 8);
  layout->setSpacing(6);

  auto* title = new QHBoxLayout;
  auto* heading = new QLabel(tr("Summary"), m_summaryCard);
  heading->setObjectName(QStringLiteral("fluentCardTitle"));
  title->addWidget(heading);
  title->addStretch(1);
  m_loot = new QPushButton(tr("Sort plugins with LOOT"), m_summaryCard);
  m_loot->setAutoDefault(false);
  m_loot->setToolTip(tr("The collection doesn't set a plugin order."));
  title->addWidget(m_loot);
  layout->addLayout(title);

  m_summary = new QPlainTextEdit(m_summaryCard);
  m_summary->setReadOnly(true);
  m_summary->setFrameShape(QFrame::NoFrame);
  m_summary->setMaximumHeight(170);
  layout->addWidget(m_summary);

  connect(m_loot, &QPushButton::clicked, this, [this] {
    if (m_runLoot) {
      m_runLoot();
    }
  });

  m_summaryCard->hide();
  return m_summaryCard;
}

// ---------------------------------------------------------------------------
// showing the session

void CollectionDialog::onChanged()
{
  const Stage stage = m_session->stage();

  m_name->setText(m_session->displayName());
  m_name->setToolTip(plainTip(m_name->text()));
  QStringList caption;
  if (!m_session->author().isEmpty()) {
    caption.append(tr("by %1").arg(m_session->author()));
  }
  if (m_session->revision() > 0) {
    caption.append(tr("revision %1").arg(m_session->revision()));
  }
  if (!m_session->gameName().isEmpty()) {
    caption.append(m_session->gameName());
  }
  if (m_info.known) {
    if (!m_info.category.isEmpty()) {
      caption.append(m_info.category);
    }
    caption.append(tr("%n endorsement(s)", "", m_info.endorsements));
    caption.append(tr("%n download(s)", "", m_info.downloads));
    if (m_info.adult) {
      caption.append(tr("adult content (NSFW)"));
    }
  }
  m_caption->setText(caption.join(QStringLiteral(" · ")));
  setWindowTitle(tr("Nexus collection: %1").arg(m_session->displayName()));

  if (stage == Stage::Error) {
    m_loading->setText(QString());
    m_status->setText(m_session->errorText());
    QPalette p = m_status->palette();
    p.setColor(QPalette::WindowText, RevampedTheme::criticalText());
    m_status->setPalette(p);
  } else {
    m_loading->setText(m_session->loadingText());
  }

  const bool haveRows = !m_session->entries().empty();
  if (haveRows && !m_built) {
    buildRows();
  }

  updateNotes();
  updateNeeds();
  updateSteps();

  if (haveRows) {
    QString count = tr("%n mod(s)", "", static_cast<int>(m_session->entries().size()));
    count += QStringLiteral(" · ") +
             tr("%1 in total").arg(localizedByteSize(m_session->totalSize()));
    if (m_session->started()) {
      count += QStringLiteral(" · ") +
               tr("%1 installed").arg(m_session->count(Status::Installed));
      if (m_session->remainingSize() > 0) {
        count += QStringLiteral(" · ") +
                 tr("%1 left").arg(localizedByteSize(m_session->remainingSize()));
      }
    }
    m_count->setText(count);

    // the profile and separator fields as the session has them
    QSignalBlocker b1(m_targetCombo), b2(m_autoOpen), b3(m_targetName), b4(m_modeCombo),
        b5(m_byCategory);
    m_byCategory->setChecked(m_session->categorySeparators());
    m_modeCombo->setCurrentIndex(m_modeCombo->findData(m_session->autoDownloadChosen() ? 1 : 0));
    m_targetCombo->setCurrentIndex(
        m_targetCombo->findData(static_cast<int>(m_session->target())));
    if (!m_targetName->hasFocus()) {
      m_targetName->setText(m_session->target() == CollectionSession::Target::NewInstance
                                ? m_session->instanceName()
                                : m_session->profileName());
    }
    if (!m_separator->hasFocus()) {
      m_separator->setText(m_session->separatorName());
    }
    m_autoOpen->setChecked(m_session->autoOpenNext());
  }

  // while it doesn't run: what still applies can change when it is paused; the
  // mod list has the room while it downloads
  m_optionsCard->setVisible(stage == Stage::Loading || stage == Stage::Ready ||
                            stage == Stage::Paused);
  m_optionsCard->setEnabled(haveRows);
  m_summaryCard->setVisible(stage == Stage::Done);
  if (stage == Stage::Done) {
    m_summary->setPlainText(m_session->summary());
    m_loot->setVisible(m_session->shouldOfferLoot());
  }

  updateExternal();
  updateButtons();
}

// ---------------------------------------------------------------------------
// the collection's page on Nexus: picture, summary, notes

void CollectionDialog::requestInfo()
{
  const QString slug = m_session->link().slug;
  if (slug.isEmpty() || m_infoRequest >= 0 || m_info.known || collectionPageOffline()) {
    return;
  }
  QJsonObject vars;
  vars.insert("slug", slug);
  m_infoRequest = NexusInterface::instance().requestGraphQL(
      QString::fromUtf8(InfoQuery), vars, QVariant(), QStringLiteral("collections"));
}

void CollectionDialog::onInfo(QVariant, QVariant result, int id)
{
  if (id < 0 || id != m_infoRequest) {
    return;
  }
  m_infoRequest = -1;
  const QVariantMap c = result.toMap().value("data").toMap().value("collection").toMap();
  if (c.isEmpty()) {
    return;  // the session says why, when the collection isn't there
  }
  m_info.known        = true;
  m_info.domain       = c.value("game").toMap().value("domainName").toString();
  m_info.summary      = c.value("summary").toString().trimmed();
  m_info.description  = c.value("description").toString().trimmed();
  m_info.category     = c.value("category").toMap().value("name").toString();
  m_info.image        = c.value("tileImage").toMap().value("thumbnailUrl").toString();
  m_info.endorsements = c.value("endorsements").toInt();
  m_info.downloads    = c.value("totalDownloads").toInt();
  m_info.adult        = c.value("adultContent").toBool();
  for (const QVariant& g :
       c.value("latestPublishedRevision").toMap().value("gameVersions").toList()) {
    const QString v = g.toMap().value("reference").toString().trimmed();
    if (!v.isEmpty()) {
      m_info.gameVersions.append(v);
    }
  }

  m_about->setText(m_info.summary);
  m_about->setVisible(!m_info.summary.isEmpty());
  if (Collections::isValidSlug(m_session->link().slug) && !m_info.domain.isEmpty()) {
    const QString url = QStringLiteral("https://www.nexusmods.com/games/%1/collections/%2")
                            .arg(m_info.domain, m_session->link().slug);
    m_page->setProperty("mo2rUrl", url);
    m_page->setToolTip(url);
    m_page->show();
  }

  // Offline mode may have changed while the page request was in flight.
  if (!m_info.image.isEmpty() && !collectionPageOffline()) {
    CollectionImages::fetch(m_network, m_info.image, this, [this](const QImage& image) {
      if (image.isNull()) {
        return;
      }
      const qreal dpr = devicePixelRatioF();
      QPixmap pixmap  = QPixmap::fromImage(
          image.scaled(ImageSize * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation));
      pixmap.setDevicePixelRatio(dpr);
      // as wide as the picture: a tall one leaves no gap before the name
      m_image->setFixedSize(pixmap.deviceIndependentSize().toSize().expandedTo(QSize(1, 1)));
      m_image->setPixmap(pixmap);
      m_image->show();
    });
  }
  onChanged();
}

void CollectionDialog::onInfoFailed(QString, int, int, QVariant, int id, int, const QString&)
{
  if (id >= 0 && id == m_infoRequest) {
    // the header stays as the session fills it
    m_infoRequest = -1;
  }
}

void CollectionDialog::updateNotes()
{
  // the author's notes: the install instructions first (what to do), then the
  // collection's description from its page. Images in it aren't loaded
  QStringList parts;
  const QString instructions = m_session->manifest().installInstructions.trimmed();
  if (!instructions.isEmpty()) {
    parts.append(instructions);
  }
  if (!m_info.description.isEmpty()) {
    static const QRegularExpression image(QStringLiteral(R"(!\[[^\]]*\]\([^)]*\))"));
    QString description = m_info.description;
    description.remove(image);
    description = description.trimmed();
    if (!description.isEmpty()) {
      if (!parts.isEmpty()) {
        parts.append(QStringLiteral("---"));
      }
      parts.append(description);
    }
  }
  // headings as bold lines: a page's title in the size of a heading 1 fills
  // the card
  static const QRegularExpression heading(QStringLiteral(R"(^[ \t]{0,3}#{1,6}[ \t]+(.+?)[ \t#]*$)"),
                                          QRegularExpression::MultilineOption);
  QString text = parts.join(QStringLiteral("\n\n"));
  text.replace(heading, QStringLiteral("**\\1**"));
  // set once per change: the reader's place in it stays
  if (text != m_notesShown) {
    m_notesShown = text;
    m_instructions->setMarkdown(text);
  }
  m_instructionsCard->setVisible(!text.isEmpty() && m_session->stage() != Stage::Done &&
                                 m_session->stage() != Stage::Error);
}

void CollectionDialog::updateNeeds()
{
  const auto& entries = m_session->entries();
  const Stage stage   = m_session->stage();
  // before the start: once it runs, the steps and the mod list have the room
  if (entries.empty() || stage == Stage::Error || stage == Stage::Done ||
      m_session->started()) {
    m_needsCard->setVisible(false);
    return;
  }

  int nexus = 0, bundled = 0, external = 0, byHand = 0, optional = 0;
  int toInstall = 0;
  qint64 nexusSize = 0;
  QMap<QString, int> categories;
  for (const auto& e : entries) {
    const auto& mod = m_session->modOf(e);
    if (mod.optional) {
      ++optional;
    }
    if (e.byHand) {
      ++byHand;
    } else if (mod.type == SourceType::Nexus) {
      ++nexus;
      nexusSize += e.size;
    } else if (mod.type == SourceType::Bundle) {
      ++bundled;
    } else {
      ++external;
    }
    if (e.selected && e.status != Status::Skipped && e.status != Status::Installed) {
      ++toInstall;
    }
    const QString category = !mod.category.trimmed().isEmpty() ? mod.category.trimmed()
                                                                : e.category.trimmed();
    if (!category.isEmpty()) {
      ++categories[category];
    }
  }

  QStringList lines;
  lines << tr("<b>%1</b> to download, %n mod(s) to install", "", toInstall)
               .arg(localizedByteSize(m_session->remainingSize()));
  auto line = [&](int count, const QString& what) {
    if (count > 0) {
      lines << QStringLiteral("• %1").arg(what);
    }
  };
  line(nexus, tr("%n mod(s) from Nexus Mods (%1)", "", nexus).arg(localizedByteSize(nexusSize)));
  line(bundled, tr("%n mod(s) bundled in the collection", "", bundled));
  line(external, tr("%n mod(s) from other sites, to get by hand", "", external));
  line(byHand, tr("%n file(s) of another game's page, to install by hand", "", byHand));
  line(optional, tr("%n optional mod(s): tick the ones you want in the list below", "",
                    optional));

  // the categories, the largest first
  if (!categories.isEmpty()) {
    std::vector<std::pair<QString, int>> sorted;
    for (auto it = categories.cbegin(); it != categories.cend(); ++it) {
      sorted.emplace_back(it.key(), it.value());
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
      return a.second > b.second;
    });
    QStringList names;
    constexpr std::size_t Shown = 8;
    for (std::size_t i = 0; i < sorted.size() && i < Shown; ++i) {
      names << QStringLiteral("%1 (%2)").arg(sorted[i].first.toHtmlEscaped()).arg(sorted[i].second);
    }
    if (sorted.size() > Shown) {
      names << tr("%n more", "", static_cast<int>(sorted.size() - Shown));
    }
    lines << tr("Categories: %1").arg(names.join(QStringLiteral(", ")));
  }
  m_needs->setText(lines.join(QStringLiteral("<br>")));

  // the game version it was made for, as Nexus names it (not compared with
  // the exe's file version: Cyberpunk's 3.0.88 is Nexus' 2.5)
  QString note;
  if (!m_info.gameVersions.isEmpty()) {
    note = tr("Made for game version %1.").arg(m_info.gameVersions.join(", "));
  }
  m_needsNotes->setText(note);
  m_needsNotes->setVisible(!note.isEmpty());
  m_needsCard->setVisible(true);
}

void CollectionDialog::updateSteps()
{
  const auto& entries = m_session->entries();
  const Stage stage   = m_session->stage();
  if (entries.empty() || stage == Stage::Loading || stage == Stage::Error) {
    m_stepsCard->setVisible(false);
    return;
  }

  int downloads = 0, downloaded = 0, mods = 0, installed = 0, failed = 0;
  // files only the user can bring (another site, another game's page), and
  // the first of them
  int handLeft = 0, firstHandRow = -1;
  // MO2 Revamped: the files' sizes move the download bar while they arrive,
  // not only when one is complete (a list of hundreds sat still for minutes)
  qint64 totalBytes = 0, doneBytes = 0;
  for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
    const auto& e = entries[i];
    if (!e.selected || e.status == Status::Skipped) {
      continue;
    }
    const auto& mod = m_session->modOf(e);
    ++mods;
    if (needsHand(e) && (e.status == Status::Pending || e.status == Status::WaitingForClick)) {
      ++handLeft;
      if (firstHandRow < 0) {
        firstHandRow = i;
      }
    }
    if (e.status == Status::Installed) {
      ++installed;
    } else if (e.status == Status::Failed) {
      ++failed;
    }
    if (mod.type != SourceType::Bundle) {
      ++downloads;
      totalBytes += qMax<qint64>(0, e.size);
      if (e.status == Status::Downloaded || e.status == Status::Installed) {
        ++downloaded;
        doneBytes += qMax<qint64>(0, e.size);
      } else if (e.status == Status::Downloading && e.progress > 0) {
        doneBytes += qMax<qint64>(0, e.size) * qMin(e.progress, 100) / 100;
      }
    }
  }

  auto show = [this](int step, int done, int total, const QString& text) {
    QProgressBar* bar = m_stepBar[step];
    if (bar->maximum() != qMax(1, total)) {
      bar->setRange(0, qMax(1, total));
    }
    if (bar->value() != done) {
      bar->setValue(done);
    }
    if (m_stepText[step]->text() != text) {
      m_stepText[step]->setText(text);
      m_stepText[step]->setToolTip(plainTip(text));
    }
  };

  const bool running = stage == Stage::Running;
  QString text       = downloads == 0 ? tr("Nothing to download")
                                      : tr("%1 of %2 files").arg(downloaded).arg(downloads);
  // MO2 Revamped: when nothing is left but files the user gets by hand, the
  // install waits for them: say so, and show the first one's instructions
  // (a window that said "in progress" waited with no word of why)
  const bool onlyHandLeft = running && handLeft > 0 && downloaded + handLeft >= downloads;
  if (onlyHandLeft) {
    text += QStringLiteral(" · ") +
            tr("waiting for you: %n file(s) to get by hand", "", handLeft);
    if (!m_pointedAtHand) {
      m_pointedAtHand = true;
      const int current = currentRow();
      const bool onHand = current >= 0 && current < static_cast<int>(entries.size()) &&
                          needsHand(entries[current]) &&
                          (entries[current].status == Status::Pending ||
                           entries[current].status == Status::WaitingForClick);
      if (!onHand && firstHandRow < m_tree->topLevelItemCount()) {
        QTreeWidgetItem* item = m_tree->topLevelItem(firstHandRow);
        m_tree->setCurrentItem(item);
        m_tree->scrollToItem(item);
      }
    }
  } else if (running && downloaded < downloads) {
    text += QStringLiteral(" · ") + tr("in progress");
  }
  if (!onlyHandLeft) {
    m_pointedAtHand = false;
  }
  if (totalBytes > 0 && downloaded < downloads) {
    // A transfer can report 100% while the manager is still fetching metadata.
    // Unknown-size files contribute no bytes but also have to arrive.
    show(0, qMin(999, static_cast<int>(1000.0 * doneBytes / totalBytes)), 1000, text);
  } else {
    show(0, downloaded, downloads, text);
  }

  text = tr("%1 of %2 mods").arg(installed).arg(mods);
  if (failed > 0) {
    text += QStringLiteral(" · ") + tr("%n failed", "", failed);
  }
  // MO2 Revamped: the mod being installed moves the bar too (a large one
  // takes minutes), in hundredths of a mod
  const int row = m_session->installingRow();
  if (row >= 0 && row < static_cast<int>(entries.size())) {
    text += QStringLiteral(" · ") +
            tr("installing %1").arg(m_session->modOf(entries[row]).name);
  }
  const int part = row >= 0 ? qBound(0, m_session->installPercent(), 99) : 0;
  show(1, installed * 100 + part, mods * 100, text);

  // the last step has no count: busy while it runs, full when done
  if (stage == Stage::Done) {
    show(2, 1, 1, tr("Done"));
  } else if (m_session->finalizing()) {
    if (m_stepBar[2]->maximum() != 0) {
      m_stepBar[2]->setRange(0, 0);
    }
    m_stepText[2]->setText(tr("Mod order, plugins and settings…"));
    m_stepText[2]->setToolTip(plainTip(m_stepText[2]->text()));
  } else {
    show(2, 0, 1, m_session->started() ? tr("After the mods") : tr("Not started"));
  }
  m_stepsCard->setVisible(true);
}

void CollectionDialog::buildRows()
{
  m_built = true;
  QSignalBlocker block(m_tree);
  m_tree->clear();
  const auto& entries = m_session->entries();
  for (int row = 0; row < static_cast<int>(entries.size()); ++row) {
    auto* item = new QTreeWidgetItem(m_tree);
    item->setData(ColName, RowRole, row);
    updateRow(item, row);
  }
}

void CollectionDialog::onEntryChanged(int row)
{
  if (!m_built || row < 0 || row >= m_tree->topLevelItemCount()) {
    return;
  }
  QSignalBlocker block(m_tree);
  updateRow(m_tree->topLevelItem(row), row);
  if (row == currentRow()) {
    updateExternal();
  }
  updateSteps();
}

void CollectionDialog::updateRow(QTreeWidgetItem* item, int row)
{
  const auto& e   = m_session->entries()[row];
  const auto& mod = m_session->modOf(e);

  item->setText(ColName, mod.name);
  QStringList tip;
  if (e.modName != mod.name) {
    tip.append(tr("Installed as \"%1\"").arg(e.modName));
  }
  if (!mod.instructions.isEmpty()) {
    tip.append(mod.instructions);
  }
  item->setToolTip(ColName, plainTip(tip.join(QStringLiteral("\n"))));
  item->setText(ColVersion, e.fileVersion);
  item->setText(ColSize, e.size > 0 ? localizedByteSize(e.size) : QString());
  item->setTextAlignment(ColSize, Qt::AlignRight | Qt::AlignVCenter);
  item->setText(ColSource, sourceText(mod.type));
  item->setText(ColRequired, mod.optional ? tr("Optional") : tr("Required"));

  const bool locked = m_session->stage() == Stage::Running || e.status == Status::Installed;
  // an optional mod has a box, which can't change while the collection runs
  if (mod.optional) {
    Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (!locked) {
      flags |= Qt::ItemIsUserCheckable;
    }
    item->setFlags(flags);
    item->setData(ColName, Qt::CheckStateRole, e.selected ? Qt::Checked : Qt::Unchecked);
  }

  // the one being installed: its own status, with how far its files are
  const bool installing = row == m_session->installingRow();
  if (installing) {
    const int percent = m_session->installPercent();
    item->setText(ColStatus, percent >= 0 ? tr("Installing %1%").arg(percent)
                                          : tr("Installing…"));
  } else {
    item->setText(ColStatus, statusText(e));
  }
  item->setToolTip(ColStatus, plainTip(e.reason));

  QColor color;
  switch (installing ? Status::Downloading : e.status) {
  case Status::Installed:
    color = RevampedTheme::successText();
    break;
  case Status::Failed:
    color = RevampedTheme::criticalText();
    break;
  case Status::WaitingForClick:
    color = RevampedTheme::cautionText();
    break;
  case Status::Downloading:
    color = RevampedTheme::infoText();
    break;
  case Status::Skipped:
    color = RevampedTheme::dimmedText();
    break;
  default:
    break;
  }
  item->setForeground(ColStatus, color.isValid() ? QBrush(color) : QBrush());
}

QString CollectionDialog::statusText(const CollectionSession::Entry& e) const
{
  // MO2 Revamped: the user deleted it since it was installed; the next start asks
  // (its button says Start or Continue)
  if (e.deletedByUser && (e.status == Status::Pending || e.status == Status::Downloaded)) {
    return tr("You deleted it: you'll be asked at the next start");
  }
  switch (e.status) {
  case Status::Pending:
    if (e.byHand) {
      return tr("Install by hand: another game's file");
    }
    return needsHand(e) ? tr("Get by hand: from another site") : tr("Pending");
  case Status::WaitingForClick:
    return tr("Waiting for your click");
  case Status::Downloading:
    return e.progress >= 0 ? tr("Downloading %1%").arg(e.progress) : tr("Downloading");
  case Status::Downloaded:
    return tr("Downloaded");
  case Status::Installed:
    return e.reason.isEmpty() ? tr("Installed") : e.reason;
  case Status::Skipped:
    // MO2 Revamped: the user deleted it and chose to leave it out
    return e.leftOut ? tr("Left out: you deleted it") : tr("Skipped");
  case Status::Failed:
    return e.reason.isEmpty() ? tr("Failed")
                              : tr("Failed: %1", "status with the reason").arg(e.reason);
  }
  return {};  // cov-exclude: the switch above returns for every status
}

QString CollectionDialog::sourceText(SourceType t) const
{
  switch (t) {
  case SourceType::Nexus:
    return tr("Nexus");
  case SourceType::Bundle:
    return tr("Bundled");
  case SourceType::Direct:
  case SourceType::Browse:
  case SourceType::Manual:
  case SourceType::Unknown:
    break;
  }
  return tr("External");
}

int CollectionDialog::currentRow() const
{
  const auto* item = m_tree->currentItem();
  return item != nullptr ? item->data(ColName, RowRole).toInt() : -1;
}

bool CollectionDialog::needsHand(const CollectionSession::Entry& e) const
{
  const auto& mod = m_session->modOf(e);
  return e.byHand || (mod.type != SourceType::Nexus && mod.type != SourceType::Bundle);
}

void CollectionDialog::updateExternal()
{
  const int row = currentRow();
  if (row < 0 || row >= static_cast<int>(m_session->entries().size())) {
    m_external->hide();
    return;
  }
  const auto& e   = m_session->entries()[row];
  const auto& mod = m_session->modOf(e);
  // a mod from outside Nexus, or a Nexus file of another game
  const bool external =
      e.byHand || (mod.type != SourceType::Nexus && mod.type != SourceType::Bundle);
  if (!external || e.status == Status::Installed || e.status == Status::Skipped) {
    m_external->hide();
    return;
  }

  QStringList text;
  text.append(QStringLiteral("<b>%1</b>").arg(mod.name.toHtmlEscaped()));
  const QString instructions =
      !mod.sourceInstructions.isEmpty() ? mod.sourceInstructions : mod.instructions;
  if (e.byHand) {
    text.append(tr("This file is for another game on Nexus (%1), so Mod Organizer can't "
                   "download it here. Get it from its page, then choose it here, or "
                   "install it yourself and mark it as done.")
                    .arg(mod.domainName)
                    .toHtmlEscaped());
  } else if (!instructions.isEmpty()) {
    text.append(instructions.toHtmlEscaped());
  } else {
    text.append(tr("This mod doesn't come from Nexus. Get its file, then choose it "
                   "here, or install it yourself and mark it as done.")
                    .toHtmlEscaped());
  }
  if (!e.byHand && !mod.url.isEmpty()) {
    text.append(mod.url.toHtmlEscaped());
  }
  m_externalText->setText(text.join(QStringLiteral("<br>")));
  m_externalOpen->setEnabled(e.byHand || !mod.url.isEmpty());
  m_external->show();
}

void CollectionDialog::updateButtons()
{
  const Stage stage    = m_session->stage();
  const bool premium   = m_session->isPremium();
  // what the buttons and texts follow: no clicks, or page by page
  const bool automatic = m_session->downloadsAutomatically();
  const bool loaded    = stage != Stage::Loading && stage != Stage::Error;
  const bool locked    = m_session->placeFixed();

  m_start->setVisible(loaded);
  switch (stage) {
  case Stage::Ready:
    m_start->setText(tr("Start"));
    break;
  case Stage::Running:
    m_start->setText(tr("Pause"));
    break;
  case Stage::Paused:
  case Stage::Done:
    m_start->setText(tr("Continue"));
    break;
  default:
    break;
  }
  // a finished collection continues only when something was put back
  m_start->setEnabled(stage != Stage::Done);
  m_start->setVisible(loaded && stage != Stage::Done);
  m_cancel->setText(stage == Stage::Done || stage == Stage::Error ? tr("Close")
                                                                  : tr("Cancel"));

  m_next->setVisible(loaded && !automatic && stage != Stage::Done);
  m_next->setEnabled(stage == Stage::Running);
  // downloads: the mode choice only for Premium; the switch only page by page
  m_modeCombo->setVisible(premium);
  m_autoOpen->setVisible(!automatic);
  m_downloadText->setText(
      automatic ? tr("After Start, every file downloads and installs with no more clicks.")
      : premium ? tr("Each file's page opens on Nexus, and you start its download there.")
                : tr("Nexus asks free accounts to click once for each file on its "
                     "website. Mod Organizer opens each page for you."));

  // the place is chosen once: then only said
  const auto target = m_session->target();
  {
    auto* model = qobject_cast<QStandardItemModel*>(m_targetCombo->model());
    const int instanceIndex =
        m_targetCombo->findData(static_cast<int>(CollectionSession::Target::NewInstance));
    if (model != nullptr && instanceIndex >= 0) {
      if (auto* item = model->item(instanceIndex)) {
        item->setEnabled(m_session->canMakeInstance());
      }
    }
  }
  m_targetCombo->setVisible(!locked);
  m_targetName->setVisible(!locked && target != CollectionSession::Target::CurrentProfile);
  QString problem;
  QString targetLine;
  if (locked) {
    QString profile = m_session->profileName();
    if (profile.isEmpty() && m_core.currentProfile() != nullptr) {
      profile = m_core.currentProfile()->name();
    }
    targetLine = tr("Installing into the profile \"%1\".").arg(profile);
  } else if (target == CollectionSession::Target::NewInstance) {
    problem    = m_session->instanceNameProblem(m_targetName->text());
    targetLine = !problem.isEmpty() ? problem
                                    : tr("Its own instance, apart from your other mods. "
                                         "Mod Organizer restarts in it.");
  } else if (target == CollectionSession::Target::NewProfile) {
    targetLine = tr("A new profile in this instance. Its mods are shared with your other "
                    "profiles.");
  } else {
    targetLine = tr("The mods are added to the profile you are using now.");
  }
  m_targetText->setText(targetLine);
  {
    QPalette p = m_targetText->palette();
    p.setColor(QPalette::WindowText, problem.isEmpty()
                                         ? QPalette().color(QPalette::WindowText)
                                         : RevampedTheme::criticalText());
    m_targetText->setPalette(problem.isEmpty() ? QPalette() : p);
  }
  if (!problem.isEmpty()) {
    m_start->setEnabled(false);
  }

  const int failed = loaded ? m_session->count(Status::Failed) : 0;
  if (stage != Stage::Error) {
    m_status->setPalette(QPalette());
    const QDateTime nexusWait = NexusInterface::instance().pausedUntil();
    if (stage == Stage::Running && nexusWait.isValid()) {
      // MO2 Revamped: one calm line, not an error for each mod
      m_status->setText(
          tr("Nexus request limit reached: continuing by itself at %1. Nothing has "
             "failed.")
              .arg((QDateTime::currentDateTimeUtc().secsTo(nexusWait) < 120
                         ? QLocale().toString(nexusWait.toLocalTime().time(),
                                              QStringLiteral("HH:mm:ss"))
                         : QLocale().toString(nexusWait.toLocalTime().time(),
                                              QLocale::ShortFormat))));
    } else if (stage == Stage::Running) {
      m_status->setText(
          automatic ? tr("Premium: up to three files download at a time.")
                  : tr("Free account: press \"Open next on Nexus\", then \"Slow download\" "
                       "on the page. Each file is installed when it arrives."));
    } else if (stage == Stage::Paused) {
      m_status->setText(tr("Paused. Downloads already started go on in the Downloads "
                           "tab."));
    } else if (stage == Stage::Ready) {
      m_status->setText(automatic ? tr("The files are downloaded and installed in order.")
                                : tr("Nexus asks free accounts to click once for each "
                                     "file on its website. Mod Organizer opens each "
                                     "page for you."));
    } else if (stage == Stage::Done) {
      if (failed > 0) {
        m_status->setText(tr("%n failed", "", failed));
        QPalette p = m_status->palette();
        p.setColor(QPalette::WindowText, RevampedTheme::cautionText());
        m_status->setPalette(p);
      } else {
        m_status->setText(tr("The collection is installed."));
      }
    } else {
      m_status->clear();
    }
  }

  // not while the mods are being ordered
  m_retryFailed->setVisible(failed > 0 && !m_session->finalizing());

  // an update when Nexus has a newer revision and this one was installed
  {
    const int latest = m_session->latestRevision();
    const bool offer = m_openUpdate && latest > m_session->revision() &&
                       m_session->started() &&
                       (stage == Stage::Ready || stage == Stage::Paused ||
                        stage == Stage::Done);
    m_update->setText(tr("Update to revision %1").arg(latest));
    m_update->setVisible(offer);
  }

  // what the window says above the table
  if (!m_session->entries().empty()) {
    QStringList notes;
    if (!m_session->updateNote().isEmpty() && stage != Stage::Done) {
      notes.append(m_session->updateNote());
    }
    if (m_session->isReduced()) {
      notes.append(tr("The collection's archive couldn't be read, so this is a reduced "
                      "install: the mod list from Nexus, without installer choices, mod "
                      "order or bundled mods."));
    }
    m_notes->setText(notes.join(QStringLiteral("\n")));
    m_notes->setVisible(!notes.isEmpty() && (stage != Stage::Done || m_session->isReduced()));
    QPalette p = m_notes->palette();
    if (m_session->isReduced()) {
      p.setColor(QPalette::WindowText, RevampedTheme::cautionText());
      m_notes->setPalette(p);
    } else {
      m_notes->setPalette(QPalette());
    }
  }

  // the rows' boxes lock while it runs: every row only when that changes;
  // a row's own changes come through entryChanged()
  const bool rowsLocked = stage == Stage::Running;
  if (m_built && (rowsLocked != m_rowsLocked || !m_rowsDrawn)) {
    m_rowsLocked = rowsLocked;
    m_rowsDrawn  = true;
    QSignalBlocker block(m_tree);
    for (int row = 0; row < m_tree->topLevelItemCount(); ++row) {
      updateRow(m_tree->topLevelItem(row), row);
    }
  }
}

void CollectionDialog::showMenu(const QPoint& pos)
{
  auto* item = m_tree->itemAt(pos);
  if (item == nullptr) {
    return;
  }
  const int row   = item->data(ColName, RowRole).toInt();
  const auto& e   = m_session->entries()[row];
  const auto& mod = m_session->modOf(e);

  QMenu menu(this);
  if (mod.type == SourceType::Nexus) {
    menu.addAction(tr("Open on Nexus"), this, [this, row] {
      m_session->openPage(row);
    });
  } else if (!mod.url.isEmpty()) {
    menu.addAction(tr("Open"), this, [this, row] {
      m_session->openPage(row);
    });
  }
  if (mod.type != SourceType::Bundle && e.status != Status::Installed) {
    menu.addAction(tr("Choose file…"), this, [this, row] {
      chooseFile(row);
    });
  }
  if (e.status != Status::Installed) {
    menu.addAction(tr("Mark as done"), this, [this, row] {
      m_session->markDone(row);
    });
  }
  if (e.status == Status::Failed || e.status == Status::Skipped) {
    menu.addAction(tr("Try again"), this, [this, row] {
      m_session->retry(row);
    });
  } else if (e.status != Status::Installed) {
    menu.addAction(tr("Skip"), this, [this, row] {
      m_session->skip(row);
    });
  }
  menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void CollectionDialog::chooseFile(int row)
{
  if (row < 0) {
    return;
  }
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Choose the mod's file"), QString(),
      tr("Archives (*.7z *.zip *.rar *.fomod *.001);;All files (*)"));
  if (!path.isEmpty()) {
    m_session->chooseFile(row, path);
  }
}

void CollectionDialog::closeEvent(QCloseEvent* e)
{
  if (m_session->stage() == Stage::Running) {
    // nothing is lost: it continues from the same place next time
    m_session->pause();
  }
  // MO2 Revamped: closing deletes the window and its session; in the middle
  // of a wait (CollectionSession::waiting) that would free it under its own
  // feet, so the window closes once the wait is over
  // nor under one of its own questions or file dialogs: they are its children
  // (windows of their own, which isAncestorOf() doesn't look past)
  bool ownQuestion = false;
  const QWidget* modal = QApplication::activeModalWidget();
  for (const QWidget* w = modal != nullptr ? modal->parentWidget() : nullptr;
       w != nullptr; w = w->parentWidget()) {
    ownQuestion = ownQuestion || w == this;
  }
  if (m_session->waiting() || ownQuestion) {
    e->ignore();
    QTimer::singleShot(200, this, [this] {
      close();
    });
    return;
  }
  // it calls reject(), which then only sets the result and hides
  const QScopedValueRollback inClose(m_inCloseEvent, true);
  QDialog::closeEvent(e);
}

void CollectionDialog::reject()
{
  if (m_inCloseEvent) {
    QDialog::reject();
    return;
  }
  close();
}
