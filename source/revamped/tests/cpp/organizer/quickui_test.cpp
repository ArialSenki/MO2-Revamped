// MO2 Revamped: tests for the Qt Quick pieces (not shipped): quickui.cpp (the engine, the
// image providers, the theme the views read and createView()) and the three bridges,
// instancesquickbridge.cpp, summaryquickbridge.cpp and themechoicequick.cpp. quickui.cpp
// is part of this source; the QML files are stand-ins (fixtures/quickui), the Instances
// window, the summary tiles, the settings and FluentMotion are made here. Everything is
// drawn in software on Qt's offscreen platform, so nothing opens anywhere. What is read
// once per run (Qt Quick on or off, the backend, the end of the event loop) runs in
// children of this exe. Build and run: coverage.ps1 -Only organizer -OnlyTests quickui_test.
#include "testkit.h"
#include "testlog.h"

#include "quickui.cpp"

#include "fluentdashboard.h"
#include "fluentpanels.h"
#include "instancesquickbridge.h"
#include "summaryquickbridge.h"
#include "themechoicequick.h"

#include <QHBoxLayout>
#include <QHelpEvent>
#include <QMenu>
#include <QProcess>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QWhatsThis>

// ---- stand-ins ----------------------------------------------------------------------

namespace
{
QHash<QString, QVariant> g_settings;
bool g_animations = true;
}  // namespace

QVariant GlobalSettings::value(const QString& key, const QVariant& defaultValue)
{
  return g_settings.value(key, defaultValue);
}

void GlobalSettings::setValue(const QString& key, const QVariant& value)
{
  g_settings.insert(key, value);
}

namespace FluentMotion
{
bool enabled()
{
  return g_animations;
}
}  // namespace FluentMotion

namespace FluentPanels
{
void ElidedLabel::setFullText(const QString& text)
{
  m_full = text;
  setText(text);
}
QSize ElidedLabel::minimumSizeHint() const
{
  return QLabel::minimumSizeHint();
}
QSize ElidedLabel::sizeHint() const
{
  return QLabel::sizeHint();
}
void ElidedLabel::paintEvent(QPaintEvent* e)
{
  QLabel::paintEvent(e);
}
}  // namespace FluentPanels

// the Widgets tile: what SummaryQuickBridge reads of it
FluentStatTile::FluentStatTile(char16_t glyph, const QString& caption, QWidget* parent)
    : QFrame(parent), m_glyph(glyph)
{
  m_layout  = new QHBoxLayout(this);
  m_badge   = new QLabel(this);
  m_caption = new QLabel(caption, this);
  m_value   = new QLabel(this);
}
void FluentStatTile::setValue(const QString& value, const QString& tone)
{
  m_value->setText(value);
  m_badge->setProperty("tone", tone);
}
QPushButton* FluentStatTile::addAction(const QString& text)
{
  m_action = new QPushButton(text, this);
  return m_action;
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

namespace
{
// sends a view that is asked for to the broken stand-in
class Redirect : public QQmlAbstractUrlInterceptor
{
public:
  QString broken;
  QUrl intercept(const QUrl& url, DataType) override
  {
    if (!broken.isEmpty() && url.path().endsWith("/" + broken + ".qml")) {
      return QUrl("qrc:/qt/qml/MO2Revamped/qml/Broken.qml");
    }
    return url;
  }
} g_redirect;

void deletions()
{
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  QApplication::processEvents();
}

bool waitFor(const std::function<bool()>& what, int ms = 3000)
{
  QElapsedTimer t;
  t.start();
  while (!what()) {
    if (t.elapsed() > ms) {
      return false;
    }
    QTest::qWait(10);
  }
  return true;
}

QIcon square(const QColor& color)
{
  QPixmap p(16, 16);
  p.fill(color);
  return QIcon(p);
}

// ---- quickui.cpp --------------------------------------------------------------------

void names()
{
  using Api = QSGRendererInterface;
  CHECK(QuickUi::apiName(Api::Software) == "software");
  CHECK(QuickUi::apiName(Api::Direct3D11) == "d3d11");
  CHECK(QuickUi::apiName(Api::Direct3D12) == "d3d12");
  CHECK(QuickUi::apiName(Api::OpenGL) == "opengl");
  CHECK(QuickUi::apiName(Api::Vulkan) == "vulkan");
  CHECK(QuickUi::apiName(Api::Unknown) == "default");
  CHECK(QuickUi::apiName(Api::Metal) == QString::number(int(Api::Metal)));
  CHECK(QuickUi::faint(QColor(1, 2, 3), 15) == QColor(1, 2, 3, 15));
}

void providers()
{
  CHECK(QuickUi::iconUrl(QIcon(), "none").isEmpty());
  const QIcon red = square(Qt::red);
  const QString url = QuickUi::iconUrl(red, "test/red");
  CHECK(url == QString("image://mo2/test/red?%1").arg(red.cacheKey()));

  QuickUi::IconProvider icons;
  QSize size;
  QPixmap p = icons.requestPixmap("test/red?123", &size, QSize(8, 8));
  CHECK(size == QSize(8, 8));
  CHECK(p.toImage().pixelColor(4, 4) == QColor(Qt::red));
  p = icons.requestPixmap("test/red", nullptr, QSize());
  CHECK(p.width() == 16);   // no larger than what the icon has
  p = icons.requestPixmap("test/unknown", &size, QSize());
  CHECK(size == QSize(1, 1));
  CHECK(p.toImage().pixelColor(0, 0).alpha() == 0);

  QuickUi::GlyphProvider glyphs;
  // the glyph's SVG (compiled into the program, not into this test), at the size asked
  QImage image = glyphs.requestImage("e710/00ff00", &size, QSize(20, 12));
  CHECK(size == QSize(20, 20) && image.size() == size);
  image = glyphs.requestImage("e710/nothex", nullptr, QSize());
  CHECK(image.width() == 16);
  image = glyphs.requestImage("zzz/000000", &size, QSize(20, 20));
  CHECK(size == QSize(1, 1));
  CHECK(glyphs.requestImage("0/000000", &size, QSize()).width() == 1);
  CHECK(glyphs.requestImage("10000/000000", &size, QSize()).width() == 1);
}

void theme()
{
  auto* fluent = QuickUi::Fluent::instance();
  CHECK(QuickUi::Fluent::create(nullptr, nullptr) == fluent);
  CHECK(QJSEngine::objectOwnership(fluent) == QJSEngine::CppOwnership);
  QSignalSpy changed(fluent, &QuickUi::Fluent::changed);

  qApp->setProperty("revampedDark", false);
  qApp->setProperty("revampedOled", false);
  fluent->refresh();
  CHECK(!fluent->dark() && !fluent->oled());
  CHECK(fluent->window() == QColor("#F5F5F5"));
  CHECK(fluent->onAccent() == QColor("#FFFFFF"));
  CHECK(fluent->primaryBorder() == fluent->accentFill());

  qApp->setProperty("revampedDark", true);
  // every theme MOApplication applies
  changed.clear();
  UserTheme::notifyApplied();
  CHECK(changed.count() == 1);
  CHECK(fluent->dark());
  CHECK(fluent->window() == QColor("#242424"));
  CHECK(fluent->onAccent() == QColor("#000000"));

  qApp->setProperty("revampedOled", true);
  fluent->refresh();
  CHECK(fluent->oled());
  CHECK(fluent->accentFill() == QColor("#0A1A24"));
  CHECK(fluent->primaryText() == QColor("#9CCDE8"));
  CHECK(fluent->subtleHover().alpha() == 15);

  // a user theme's colors, as every code-painted widget has them
  UserTheme::Theme ember;
  ember.colors = {{"window", QColor("#101010")}};
  UserTheme::publishColors(&ember);
  fluent->refresh();
  CHECK(fluent->window() != QColor("#242424"));
  UserTheme::publishColors(nullptr);

  qApp->setProperty("revampedOled", false);
  qApp->setProperty("revampedDark", false);

  g_animations = false;
  fluent->refresh();
  CHECK(!fluent->animated() && fluent->fast() == 0 && fluent->normal() == 0 &&
        fluent->slow() == 0);
  g_animations = true;
  fluent->refresh();
  CHECK(fluent->animated() && fluent->fast() == 167 && fluent->normal() == 250 &&
        fluent->slow() == 333);
  CHECK(!fluent->fontFamily().isEmpty());
  CHECK(!fluent->iconFamily().isEmpty());
  CHECK(fluent->fontSize() == 9);
  CHECK(fluent->glyphFont() == FluentIcons::hasGlyphFont());
  // every property QML can read
  const QMetaObject* meta = fluent->metaObject();
  for (int i = meta->propertyOffset(); i < meta->propertyCount(); ++i) {
    CHECK(meta->property(i).read(fluent).isValid());
  }

  CHECK(fluent->glyph(0xE710) == QString(QChar(0xE710)));
  fluent->showToolTip("<img src=\"x\"> a note", 20, 20);
  CHECK(QToolTip::text().contains("&lt;img"));
  fluent->showToolTip(QString(), 20, 20);
  fluent->hideToolTip();
  CHECK(waitFor([] {
    return !QToolTip::isVisible();
  }));
}

void settings()
{
  g_settings.clear();
  CHECK(!QuickUi::stored());
  QuickUi::setStored(true);
  CHECK(QuickUi::stored());
  CHECK(g_settings.value("use_quick_interface").toBool());
}

void views()
{
  CHECK(QuickUi::enabled());
  QuickUi::initialize();
  // (QQuickWindow::graphicsApi() still names the GPU API after this)
  CHECK(QQuickWindow::sceneGraphBackend() == "software");
  CHECK(kit::logHas("qt quick: on, drawing with software"));
  CHECK(QuickUi::openViews() == 0);

  auto* host = new QWidget;
  const QString icon = QuickUi::iconUrl(square(Qt::blue), "test/blue");
  QQuickWidget* view =
      QuickUi::createView(host, "Plain", {{"iconSource", icon}});
  CHECK(view != nullptr);
  if (view == nullptr) {
    delete host;
    return;
  }
  CHECK(view->objectName() == "PlainQuickView");
  CHECK(view->parentWidget() == host);
  CHECK(view->rootObject() != nullptr);
  CHECK(QuickUi::openViews() == 1);
  QQmlEngine* engine = view->engine();
  QQuickWidget* second = QuickUi::createView(host, "Plain", {{"iconSource", icon}});
  CHECK(second != nullptr && second->engine() == engine);

  // what it draws with, once
  host->resize(100, 60);
  view->resize(80, 40);
  host->show();
  CHECK(waitFor([] {
    return kit::logHas("Plain draws with software", false);
  }));
  kit::logLines().clear();
  view->update();
  QTest::qWait(50);
  CHECK(!kit::logHas("Plain draws with"));

  // a theme change repaints the clear color, unless the view shows what is behind it
  qApp->setProperty("revampedDark", true);
  second->setProperty("quickSeeThrough", true);
  second->setClearColor(Qt::transparent);
  QSignalSpy changed(QuickUi::Fluent::instance(), &QuickUi::Fluent::changed);
  UserTheme::notifyApplied();
  CHECK(view->quickWindow()->color() == QColor("#242424"));
  CHECK(second->quickWindow()->color().alpha() == 0);
  qApp->setProperty("revampedDark", false);
  // and so does a style or palette change of the view itself
  changed.clear();
  QEvent style(QEvent::StyleChange);
  QApplication::sendEvent(view, &style);
  CHECK(changed.count() >= 1);
  changed.clear();
  QEvent palette(QEvent::PaletteChange);
  QApplication::sendEvent(view, &palette);
  CHECK(changed.count() >= 1);
  CHECK(view->quickWindow()->color() == QColor("#F5F5F5"));

  // the engine goes with the last view, and a new one is made for the next
  QPointer<QQmlEngine> held(engine);
  delete second;
  CHECK(QuickUi::openViews() == 1 && !QuickUi::icons().isEmpty());
  delete host;
  CHECK(QuickUi::openViews() == 0 && QuickUi::icons().isEmpty());
  CHECK(QuickUi::engineHolder().isNull());
  deletions();
  CHECK(held.isNull());

  // a view that doesn't load
  kit::logLines().clear();
  CHECK(QuickUi::createView(nullptr, "Broken", {}) == nullptr);
  CHECK(kit::logHas("qt quick: Broken:", false));
  CHECK(kit::logHas("Broken didn't load, the Widgets version is used"));
  CHECK(QuickUi::openViews() == 0);
  deletions();
}

// ---- themechoicequick.cpp -----------------------------------------------------------

// runs what with the theme question once it is open
void answer(const std::function<void(QDialog*, ThemeChoiceBridge*)>& what)
{
  QTimer::singleShot(0, qApp, [what] {
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    CHECK(dialog != nullptr);
    if (dialog == nullptr) {
      return;
    }
    auto* bridge = dialog->findChild<ThemeChoiceBridge*>();
    CHECK(bridge != nullptr);
    if (bridge == nullptr) {
      dialog->reject();
      return;
    }
    what(dialog, bridge);
  });
}

// QML errors about a bridge that is gone, seen while a handler is installed
int g_nullReads = 0;

void countNullReads(QtMsgType, const QMessageLogContext&, const QString& message)
{
  if (message.contains("of null")) {
    ++g_nullReads;
  }
}

void themeQuestion()
{
  const QVariantList themes{QVariantMap{{"name", "Light"}},
                            QVariantMap{{"name", "Dark"}}};
  std::optional<int> result = 7;

  answer([](QDialog* dialog, ThemeChoiceBridge* bridge) {
    CHECK(dialog->objectName() == "ThemeChoiceDialog");
    CHECK(dialog->windowTitle() == "Theme");
    CHECK(dialog->size() == QSize(300, 200));
    CHECK(dialog->minimumSize() == dialog->size());
    CHECK(bridge->property("heading").toString() == "Pick one");
    CHECK(bridge->property("description").toString() == "Any time");
    CHECK(bridge->property("acceptLabel").toString() == "Use it");
    CHECK(bridge->property("themes").toList().size() == 2);
    QSignalSpy chosen(bridge, &ThemeChoiceBridge::chosenChanged);
    CHECK(bridge->chosen() == 0);
    bridge->choose(0);
    bridge->choose(-1);
    bridge->choose(2);
    CHECK(chosen.count() == 0 && bridge->chosen() == 0);
    bridge->setProperty("chosen", 1);
    CHECK(chosen.count() == 1 && bridge->chosen() == 1);
    bridge->accept();
  });
  QtMessageHandler before = qInstallMessageHandler(countNullReads);
  CHECK(QuickUi::chooseTheme(nullptr, "Theme", "Pick one", "Any time", "Use it", themes, 0,
                             result));
  CHECK(result == std::optional<int>(1));
  deletions();
  // closing the question leaves no binding reading a bridge that went first
  qInstallMessageHandler(before);
  CHECK(g_nullReads == 0);

  answer([](QDialog*, ThemeChoiceBridge* bridge) {
    bridge->reject();
  });
  CHECK(QuickUi::chooseTheme(nullptr, "Theme", "h", "d", "a", themes, 1, result));
  CHECK(!result.has_value());
  deletions();

  // a view that asks for no size
  answer([](QDialog* dialog, ThemeChoiceBridge* bridge) {
    CHECK(dialog->size() == QSize(560, 400));
    bridge->reject();
  });
  CHECK(QuickUi::chooseTheme(nullptr, "Theme", "h", "d", "a", {}, 0, result));
  deletions();

  // no view: the caller asks with its Widgets tiles
  QuickUi::sharedEngine()->addUrlInterceptor(&g_redirect);
  g_redirect.broken = "ThemeChoice";
  result            = 5;
  CHECK(!QuickUi::chooseTheme(nullptr, "Theme", "h", "d", "a", themes, 0, result));
  CHECK(result == std::optional<int>(5));
  g_redirect.broken.clear();
  deletions();
}

// ---- summaryquickbridge.cpp ---------------------------------------------------------

void summary()
{
  QWidget row;
  auto* active    = new FluentStatTile(u'\xE710', "Active mods", &row);
  auto* conflicts = new FluentStatTile(u'\xE711', "Conflicts", &row);
  auto* updates   = new FluentStatTile(u'\xE712', "Updates", &row);
  active->setValue("12", "accent");
  active->setWhatsThis("The active mods");
  QPushButton* show = conflicts->addAction("Show");
  show->setAccessibleName("Show conflicts");
  updates->addAction("Manage")->hide();

  auto* bridge = new SummaryQuickBridge({active, conflicts, updates}, &row);
  QSignalSpy changed(bridge, &SummaryQuickBridge::tilesChanged);
  QVariantList tiles = bridge->tiles();
  CHECK(tiles.size() == 3);
  auto field = [&](int i, const char* key) {
    return bridge->tiles()[i].toMap().value(key);
  };
  CHECK(field(0, "glyph").toString() == QString(QChar(0xE710)));
  CHECK(field(0, "caption").toString() == "Active mods");
  CHECK(field(0, "value").toString() == "12");
  CHECK(field(0, "tone").toString() == "accent");
  CHECK(field(0, "help").toString() == "The active mods");
  CHECK(field(0, "action").toString().isEmpty());
  CHECK(field(0, "actionName").toString().isEmpty());
  CHECK(!field(0, "actionVisible").toBool());
  CHECK(field(1, "action").toString() == "Show");
  CHECK(field(1, "actionName").toString() == "Show conflicts");
  CHECK(field(1, "actionVisible").toBool());
  CHECK(field(2, "actionName").toString() == "Manage");
  CHECK(!field(2, "actionVisible").toBool());

  auto* host = new QWidget;
  QQuickWidget* view = bridge->createView(host);
  CHECK(view != nullptr);
  if (view == nullptr) {
    delete host;
    return;
  }
  CHECK(bridge->parent() == view);
  CHECK(view->property("quickSeeThrough").toBool());
  CHECK(view->quickWindow()->color().alpha() == 0);
  // drawn in software the view is painted like any widget: not asked to stay on top
  // (QQuickWindow::graphicsApi() names the GPU API here too, so it isn't what decides)
  CHECK(view->quickWindow()->rendererInterface()->graphicsApi() ==
        QSGRendererInterface::Software);
  CHECK(!view->testAttribute(Qt::WA_AlwaysStackOnTop));
  // and what is behind the row still shows between its tiles
  {
    QPalette green = host->palette();
    green.setColor(QPalette::Window, Qt::green);
    host->setPalette(green);
    host->setAutoFillBackground(true);
    host->resize(400, 60);
    view->setGeometry(0, 0, 400, 60);
    host->show();
    CHECK(waitFor([&] {
      return host->grab().toImage().pixelColor(5, 5) == QColor("gray");
    }));
    CHECK(host->grab().toImage().pixelColor(300, 40) == QColor(Qt::green));
    host->hide();
  }
  CHECK(view->height() == 60 || view->maximumHeight() == 60);
  CHECK(view->focusPolicy() == Qt::TabFocus);

  // calls are coalesced, and only a change is told
  bridge->scheduleSync();
  bridge->scheduleSync();
  QApplication::processEvents();
  CHECK(changed.count() == 0);
  active->setValue("13", "accent");
  bridge->scheduleSync();
  bridge->scheduleSync();
  CHECK(waitFor([&] {
    return changed.count() == 1;
  }));
  CHECK(field(0, "value").toString() == "13");
  // no button left to reach: no Tab stop
  show->hide();
  bridge->scheduleSync();
  CHECK(waitFor([&] {
    return changed.count() == 2;
  }));
  CHECK(view->focusPolicy() == Qt::NoFocus);
  show->show();

  // the buttons are clicked once the QML handler has returned
  int clicks = 0;
  QObject::connect(show, &QPushButton::clicked, [&] {
    ++clicks;
  });
  bridge->act(1);
  CHECK(clicks == 0);
  QApplication::processEvents();
  CHECK(clicks == 1);
  show->setEnabled(false);
  bridge->act(1);
  bridge->act(0);    // no button
  bridge->act(2);    // hidden
  bridge->act(-1);
  bridge->act(3);
  QApplication::processEvents();
  CHECK(clicks == 1);
  show->setEnabled(true);

  // What's This tells what the tile under the pointer tells
  view->resize(300, 60);
  auto help = [&](QEvent::Type type, int x) {
    QHelpEvent e(type, QPoint(x, 5), QPoint(40, 40));
    e.ignore();
    QApplication::sendEvent(view, &e);
    return e.isAccepted();
  };
  CHECK(help(QEvent::QueryWhatsThis, 10));
  CHECK(!help(QEvent::QueryWhatsThis, 290));   // no help on the last tile
  CHECK(help(QEvent::WhatsThis, 10));
  CHECK(waitFor([] {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      if (w->inherits("QWhatsThat") && w->isVisible()) {
        return true;
      }
    }
    return false;
  }));
  QWhatsThis::hideText();
  QWhatsThis::leaveWhatsThisMode();

  // a tile that is gone leaves a blank one in its place
  delete updates;
  bridge->scheduleSync();
  CHECK(waitFor([&] {
    return field(2, "caption").toString().isEmpty();
  }));
  CHECK(bridge->tiles().size() == 3);
  CHECK(!field(2, "actionVisible").toBool());
  bridge->act(2);
  QApplication::processEvents();

  QPointer<SummaryQuickBridge> gone(bridge);
  delete host;
  CHECK(gone.isNull());
  deletions();

  // a row of no tiles tells nothing
  auto* none          = new SummaryQuickBridge({}, nullptr);
  auto* second        = new QWidget;
  QQuickWidget* empty = none->createView(second);
  CHECK(empty != nullptr);
  if (empty != nullptr) {
    QHelpEvent e(QEvent::QueryWhatsThis, QPoint(1, 1), QPoint(1, 1));
    e.ignore();
    QApplication::sendEvent(empty, &e);
    CHECK(!e.isAccepted());
  }
  delete second;
  deletions();

  // no view: the Widgets tiles are shown
  auto* kept = new SummaryQuickBridge({active}, &row);
  QuickUi::sharedEngine()->addUrlInterceptor(&g_redirect);
  g_redirect.broken = "SummaryTiles";
  CHECK(kept->createView(&row) == nullptr);
  CHECK(kept->parent() == &row);
  g_redirect.broken.clear();
  deletions();
}

// ---- instancesquickbridge.cpp -------------------------------------------------------

struct Window
{
  InstanceManagerDialog d;
  QPushButton* close;
  QToolButton* help;
  QPushButton* nolvusButton;
  QLabel* nolvusLabel;

  QStandardItem* add(const QString& text, bool header, int index)
  {
    auto* item = new QStandardItem(text);
    item->setData(header, FluentPanels::HeaderRole);
    if (!header) {
      item->setData(index, Qt::UserRole + 2);
      item->setData("group " + text, Qt::UserRole + 4);
      item->setData(text + " caption", FluentPanels::CaptionRole);
      item->setToolTip(text + " tip");
      item->setIcon(square(Qt::green));
    }
    d.m_model->appendRow(item);
    return item;
  }

  InstanceManagerDialog::DetailRow row(const QString& title, const QString& value,
                                       bool action)
  {
    InstanceManagerDialog::DetailRow r;
    auto* label = new FluentPanels::ElidedLabel(&d);
    label->setFullText(value);
    label->setToolTip(value + " tip");
    r.value = label;
    r.title = title;
    r.glyph = u'\xE8B7';
    if (action) {
      r.action = new QToolButton(&d);
      r.action->setToolTip("open " + title);
      r.actionGlyph = u'\xE838';
    }
    return r;
  }

  Window()
  {
    d.m_model = new QStandardItemModel(&d);
    d.m_list  = new QListView(&d);
    d.m_list->setModel(d.m_model);
    d.m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    add("Games", true, 0);
    add("Skyrim", false, 0);
    add("Fallout", false, 1);
    add("Hidden", false, 2);
    d.m_list->setRowHidden(3, true);

    d.m_listCount = new QLabel("3 instances", &d);
    d.m_view      = new QToolButton(&d);
    d.m_view->setText("By game");
    d.m_view->setToolTip("How the list is grouped");
    d.m_view->setAccessibleName("Grouping");
    d.m_filter = new QLineEdit(&d);
    d.m_filter->setPlaceholderText("Search");
    d.m_filter->hide();
    d.m_detailsStack = new QStackedWidget(&d);
    d.m_detailsStack->addWidget(new QWidget);
    d.m_detailsStack->addWidget(new QWidget);
    d.m_emptyText = new QLabel("Nothing selected", &d);
    d.m_name      = new QLabel("Skyrim", &d);
    d.m_caption   = new QLabel("Portable", &d);
    d.m_rename    = new QToolButton(&d);
    d.m_rename->setText("Rename");
    d.m_new       = new QPushButton("New", &d);
    d.m_duplicate = new QPushButton("Duplicate", &d);
    d.m_shortcut  = new QPushButton("Shortcut", &d);
    d.m_delete    = new QPushButton("Delete", &d);
    d.m_switch    = new QPushButton("Open", &d);
    d.m_delete->hide();
    d.m_switch->setEnabled(false);

    d.m_locationRow = row("Location", "C:/instances/Skyrim", true);
    d.m_baseRow     = row("Base", "C:/base", true);
    d.m_gameRow     = row("Game", "C:/game", true);
    d.m_iniRow      = row("INI", "ModOrganizer.ini", true);
    d.m_profilesRow = row("Profiles", "2", true);
    d.m_sizeRow     = row("Size", "1 GB", false);
    d.m_storageRow  = row("Storage", "Global", false);
    d.m_groupRow    = row("Group", "None", true);
    d.m_notesRow    = row("Notes", "none", true);
    d.m_sizeRow.value->setProperty("tone", "critical");
    d.m_notesRow.action->setEnabled(false);

    close = new QPushButton("Close", &d);
    close->setObjectName("close");
    help = new QToolButton(&d);
    help->setObjectName("instanceHelpButton");
    help->setText("Help");

    d.m_nolvusCard = new QWidget(&d);
    d.m_nolvusRows = new QVBoxLayout(d.m_nolvusCard);
    nolvusLabel    = new QLabel("Nolvus 6", d.m_nolvusCard);
    nolvusLabel->setToolTip("where it is");
    nolvusButton = new QPushButton("Link", d.m_nolvusCard);
    d.m_nolvusRows->addWidget(nolvusLabel);
    d.m_nolvusRows->addWidget(nolvusButton);
    d.m_nolvusRows->addStretch();                    // no widget
    d.m_nolvusRows->addWidget(new QWidget);          // neither a label nor a button
  }
};

void instances()
{
  Window w;
  InstanceManagerDialog& d = w.d;
  auto* bridge             = new InstancesQuickBridge(&d);
  QSignalSpy rowsChanged(bridge, &InstancesQuickBridge::rowsChanged);
  QSignalSpy stateChanged(bridge, &InstancesQuickBridge::stateChanged);
  auto state = [&](const char* key) {
    return bridge->state().value(key);
  };
  auto button = [&](const char* key) {
    return state(key).toMap();
  };
  auto row = [&](int i) {
    return bridge->rows()[i].toMap();
  };
  auto run = [] {
    QApplication::processEvents();
    QApplication::processEvents();
  };

  CHECK(bridge->rows().size() == 3);   // the hidden one is left out
  CHECK(row(0).value("header").toBool());
  CHECK(row(0).value("icon").toString().isEmpty());
  CHECK(row(1).value("text").toString() == "Skyrim");
  CHECK(row(1).value("caption").toString() == "Skyrim caption");
  CHECK(row(1).value("tip").toString() == "Skyrim tip");
  CHECK(row(1).value("group").toString() == "group Skyrim");
  CHECK(row(2).value("index").toInt() == 1);
  CHECK(row(1).value("icon").toString().startsWith("image://mo2/instance/0?"));
  CHECK(bridge->currentRow() == -1);
  CHECK(state("selection").toInt() == -1);
  CHECK(!state("hasSelection").toBool());
  CHECK(state("title").toString() == "Instances");
  CHECK(state("count").toString() == "3 instances");
  CHECK(state("grouping").toString() == "By game");
  CHECK(state("groupingTip").toString() == "How the list is grouped");
  CHECK(state("groupingName").toString() == "Grouping");
  CHECK(!state("filterVisible").toBool());
  CHECK(state("filterPlaceholder").toString() == "Search");
  CHECK(state("emptyText").toString() == "Nothing selected");
  CHECK(state("name").toString() == "Skyrim");
  CHECK(state("caption").toString() == "Portable");
  CHECK(state("nolvusVisible").toBool());
  CHECK(state("nolvusTitle").toString() == "Found in Nolvus");

  const QVariantList details = state("details").toList();
  CHECK(details.size() == 9);
  CHECK(details[0].toMap().value("key").toString() == "location");
  CHECK(details[0].toMap().value("title").toString() == "Location");
  CHECK(details[0].toMap().value("value").toString() == "C:/instances/Skyrim");
  CHECK(details[0].toMap().value("tip").toString() == "C:/instances/Skyrim tip");
  CHECK(details[0].toMap().value("glyph").toString() == QString(QChar(0xE8B7)));
  CHECK(details[0].toMap().value("action").toBool());
  CHECK(details[0].toMap().value("actionTip").toString() == "open Location");
  CHECK(details[0].toMap().value("actionEnabled").toBool());
  CHECK(details[4].toMap().value("critical").toBool());
  CHECK(!details[4].toMap().value("action").toBool());
  CHECK(details[4].toMap().value("actionGlyph").toString().isEmpty());
  CHECK(details[4].toMap().value("actionTip").toString().isEmpty());
  CHECK(!details[8].toMap().value("actionEnabled").toBool());

  CHECK(button("rename").value("text").toString() == "Rename");
  CHECK(button("rename").value("visible").toBool());
  CHECK(!button("delete").value("visible").toBool());
  CHECK(!button("open").value("enabled").toBool());
  CHECK(button("help").value("visible").toBool());
  CHECK(button("close").value("text").toString() == "Close");

  const QVariantList nolvus = state("nolvus").toList();
  CHECK(nolvus.size() == 2);
  CHECK(nolvus[0].toMap().value("kind").toString() == "label");
  CHECK(nolvus[0].toMap().value("text").toString() == "Nolvus 6");
  CHECK(nolvus[1].toMap().value("kind").toString() == "button");
  CHECK(nolvus[1].toMap().value("id").toInt() == 0);

  // selecting: invalid rows and headings are left alone
  bridge->selectRow(-1);
  bridge->selectRow(10);
  bridge->selectRow(0);
  run();
  CHECK(bridge->currentRow() == -1);
  rowsChanged.clear();
  stateChanged.clear();
  d.m_detailsStack->setCurrentIndex(1);
  bridge->selectRow(2);
  run();
  CHECK(stateChanged.count() == 1);   // coalesced
  CHECK(rowsChanged.count() == 0);
  CHECK(bridge->currentRow() == 2);
  CHECK(state("selection").toInt() == 1);
  CHECK(state("hasSelection").toBool());
  CHECK(state("icon").toString().startsWith("image://mo2/instance/1?"));
  // several selected: none is the current one
  d.m_list->selectionModel()->select(d.m_model->index(1, 0), QItemSelectionModel::Select);
  run();
  CHECK(bridge->currentRow() == -1);

  // the model's changes reach the view
  rowsChanged.clear();
  d.m_model->item(1)->setText("Skyrim SE");
  run();
  CHECK(rowsChanged.count() == 1 && row(1).value("text").toString() == "Skyrim SE");
  w.add("Morrowind", false, 3);
  run();
  CHECK(bridge->rows().size() == 4);
  d.m_model->removeRow(4);
  run();
  CHECK(bridge->rows().size() == 3);
  // nothing changed: nothing told
  rowsChanged.clear();
  stateChanged.clear();
  bridge->scheduleSync();
  run();
  CHECK(rowsChanged.count() == 0 && stateChanged.count() == 0);
  d.m_list->selectionModel()->clearSelection();
  run();
  CHECK(bridge->currentRow() == -1 && state("selection").toInt() == -1);

  // activating opens the window's selected instance, later
  bridge->activateRow(1);
  CHECK(d.opened == 0);
  run();
  CHECK(d.opened == 1);
  CHECK(bridge->currentRow() == 1);

  bridge->rowMenu(-1, 0, 0);
  bridge->rowMenu(99, 0, 0);
  bridge->rowMenu(2, 10.4, 20.6);
  CHECK(d.rowMenus.empty());
  run();
  CHECK(d.rowMenus.size() == 1);
  CHECK(!d.rowMenus.empty() && d.rowMenus[0].first == 2 &&
        d.rowMenus[0].second == QPoint(10, 21));
  // a row that is gone before its menu opens
  w.add("Short lived", false, 4);
  const int last = d.m_model->rowCount() - 1;
  bridge->rowMenu(last, 0, 0);
  d.m_model->removeRow(last);
  run();
  CHECK(d.rowMenus.size() == 1);

  // the grouping menu, if the button has one
  bridge->viewMenu(5, 5);
  run();
  auto* menu = new QMenu(&d);
  menu->addAction("By game");
  d.m_view->setMenu(menu);
  int shown = 0;
  QObject::connect(menu, &QMenu::aboutToShow, menu, [&] {
    ++shown;
    QTimer::singleShot(0, menu, &QMenu::close);
  });
  bridge->viewMenu(30, 40);
  CHECK(shown == 0);
  CHECK(waitFor([&] {
    return shown == 1 && !menu->isVisible();
  }));

  // the details rows' buttons
  QHash<QString, int> clicks;
  const std::vector<std::pair<QString, QToolButton*>> actions{
      {"location", d.m_locationRow.action}, {"base", d.m_baseRow.action},
      {"game", d.m_gameRow.action},         {"profiles", d.m_profilesRow.action},
      {"ini", d.m_iniRow.action},           {"group", d.m_groupRow.action},
      {"notes", d.m_notesRow.action}};
  for (const auto& [key, action] : actions) {
    QObject::connect(action, &QToolButton::clicked, &d, [&clicks, key = key] {
      ++clicks[key];
    });
    bridge->detailAction(key);
  }
  bridge->detailAction("size");
  bridge->detailAction("nothing");
  CHECK(clicks.isEmpty());
  run();
  CHECK(clicks.size() == 6);   // notes' button is disabled
  CHECK(clicks.value("location") == 1 && clicks.value("group") == 1);
  d.m_gameRow.action = nullptr;
  bridge->detailAction("game");
  // a button gone before the click runs
  bridge->detailAction("base");
  delete d.m_baseRow.action;
  d.m_baseRow.action = nullptr;
  run();
  CHECK(clicks.value("base") == 1 && clicks.value("game") == 1);

  // the window's buttons
  QStringList pressed;
  auto track = [&](QAbstractButton* b, const QString& name) {
    QObject::connect(b, &QAbstractButton::clicked, &d, [&pressed, name] {
      pressed << name;
    });
  };
  track(d.m_rename, "rename");
  track(d.m_duplicate, "duplicate");
  track(d.m_shortcut, "shortcut");
  track(d.m_delete, "delete");
  track(d.m_switch, "open");
  track(d.m_new, "new");
  track(w.help, "help");
  track(w.close, "close");
  for (const char* name : {"rename", "duplicate", "shortcut", "delete", "open", "new",
                           "help", "close", "unknown"}) {
    bridge->press(name);
  }
  CHECK(pressed.isEmpty());
  run();
  // delete is hidden and open is disabled
  CHECK(pressed == QStringList({"rename", "duplicate", "shortcut", "new", "help", "close"}));
  auto* extra = new QPushButton("New", &d);
  d.m_new     = extra;
  bridge->press("new");
  delete extra;
  d.m_new = nullptr;
  run();
  bridge->press("new");
  run();
  CHECK(button("rename").value("visible").toBool());
  bridge->scheduleSync();
  run();
  CHECK(button("new").value("visible") == QVariant(false));
  CHECK(!button("new").contains("text"));

  // the Nolvus buttons, by their place in the card
  int linked = 0;
  QObject::connect(w.nolvusButton, &QPushButton::clicked, &d, [&] {
    ++linked;
  });
  bridge->nolvusPress(-1);
  bridge->nolvusPress(1);
  bridge->nolvusPress(0);
  CHECK(linked == 0);
  run();
  CHECK(linked == 1);
  bridge->nolvusPress(0);
  delete w.nolvusButton;
  run();
  CHECK(linked == 1);
  bridge->nolvusPress(0);   // already gone

  // the search: open while it has text or the focus
  QSignalSpy search(bridge, &InstancesQuickBridge::searchRequested);
  bridge->openSearch();
  CHECK(search.count() == 1);
  CHECK(state("filterVisible").toBool());
  bridge->listRefilled();
  run();
  CHECK(!state("filterVisible").toBool());
  bridge->setSearchFocus(true);
  run();
  CHECK(state("filterVisible").toBool());
  bridge->listRefilled();
  run();
  CHECK(state("filterVisible").toBool());
  bridge->setSearchFocus(false);
  bridge->listRefilled();
  run();
  CHECK(!state("filterVisible").toBool());
  bridge->setFilter("sky");
  CHECK(d.m_filter->text() == "sky");
  bridge->setFilter("sky");
  bridge->scheduleSync();
  run();
  CHECK(state("filterText").toString() == "sky");
  CHECK(state("filterVisible").toBool());
  bridge->listRefilled();
  run();
  CHECK(state("filterVisible").toBool());
  bridge->setFilter("");
  CHECK(d.m_filter->text().isEmpty());
  run();
  CHECK(state("filterText").toString().isEmpty());
  bridge->listRefilled();
  run();
  CHECK(!state("filterVisible").toBool());
  d.m_filter->show();
  bridge->scheduleSync();
  run();
  CHECK(state("filterVisible").toBool());

  // a window without the Nolvus card
  d.m_nolvusRows = nullptr;
  d.m_nolvusCard = nullptr;
  bridge->scheduleSync();
  run();
  CHECK(!state("nolvusVisible").toBool());
  CHECK(state("nolvus").toList().isEmpty());
  delete bridge;
  QuickUi::icons().clear();
}

// ---- the parts read once per run, in children ---------------------------------------

int child(QApplication* app, const QString& mode)
{
  if (mode == "off") {
    CHECK(!QuickUi::enabled());
    const auto api = QQuickWindow::graphicsApi();
    QuickUi::initialize();
    CHECK(QQuickWindow::graphicsApi() == api);
    CHECK(!kit::logHas("qt quick"));
    CHECK(QuickUi::createView(nullptr, "Plain", {}) == nullptr);
    std::optional<int> result = 3;
    CHECK(!QuickUi::chooseTheme(nullptr, "t", "h", "d", "a", {}, 0, result));
    CHECK(result == std::optional<int>(3));
  } else if (mode == "stored") {
    // no override: the setting as it is
    g_settings.insert("use_quick_interface", true);
    CHECK(QuickUi::enabled());
    g_settings.insert("use_quick_interface", false);
    CHECK(QuickUi::enabled());   // read once
  } else if (mode == "d3d11" || mode == "opengl") {
    QuickUi::initialize();
    CHECK(QQuickWindow::graphicsApi() == (mode == "d3d11"
                                              ? QSGRendererInterface::Direct3D11
                                              : QSGRendererInterface::OpenGL));
    CHECK(kit::logHas("drawing with " + mode.toStdString()));
  } else if (mode == "default") {
    QuickUi::initialize();
    CHECK(QuickUi::viewApi() == QSGRendererInterface::Unknown);
    CHECK(kit::logHas("drawing with default"));
  } else if (mode == "gpu") {
    // not drawn in software: the summary row has to be composed on top. The offscreen
    // platform would draw in software unless a backend is named
    QQuickWindow::setSceneGraphBackend(QStringLiteral("rhi"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Null);
    QWidget host;
    auto* bridge       = new SummaryQuickBridge({}, nullptr);
    QQuickWidget* view = bridge->createView(&host);
    CHECK(view != nullptr);
    CHECK(view != nullptr && view->quickWindow()->rendererInterface()->graphicsApi() ==
                                 QSGRendererInterface::Null);
    CHECK(view != nullptr && view->testAttribute(Qt::WA_AlwaysStackOnTop));
    delete view;
  } else if (mode == "quit") {
    // the event loop ends with views still open: the engine goes with the last one
    QuickUi::initialize();
    auto* host = new QWidget;
    CHECK(QuickUi::createView(host, "Plain", {{"iconSource", ""}}) != nullptr);
    QPointer<QQmlEngine> engine = QuickUi::engineHolder();
    QTimer::singleShot(0, app, &QCoreApplication::quit);
    app->exec();
    CHECK(QuickUi::quitting());
    CHECK(engine != nullptr);
    QuickUi::iconUrl(square(Qt::red), "left");
    delete host;
    CHECK(QuickUi::engineHolder().isNull());
    CHECK(QuickUi::icons().isEmpty());
    // the engine is left to the ending process
    CHECK(engine != nullptr);
  } else if (mode == "idle") {
    // the event loop ends with no view open
    QuickUi::initialize();
    delete QuickUi::createView(nullptr, "Plain", {{"iconSource", ""}});
    deletions();
    QPointer<QQmlEngine> engine = QuickUi::sharedEngine();
    QuickUi::iconUrl(square(Qt::red), "left");
    QTimer::singleShot(0, app, &QCoreApplication::quit);
    app->exec();
    CHECK(engine.isNull());
    CHECK(QuickUi::icons().isEmpty());
    delete app;
    CHECK(QuickUi::sharedEngine() == nullptr);
    return kit::finish("child");
  }
  delete app;
  return kit::finish("child");
}

// the Instances window closing: its view's QML goes before the bridge it reads
void instancesClosing()
{
  const auto nulls = [](const QSignalSpy& spy) {
    int count = 0;
    for (const auto& call : spy) {
      for (const QQmlError& e : call.at(0).value<QList<QQmlError>>()) {
        count += e.toString().contains("of null") ? 1 : 0;
      }
    }
    return count;
  };

  // a bridge that goes while its view is there is what the test can see
  {
    Window w;
    auto* bridge = new InstancesQuickBridge(&w.d);
    QWidget host;
    QQuickWidget* view = QuickUi::createView(
        &host, "InstancePicker", {{"bridge", QVariant::fromValue(bridge)}});
    CHECK(view != nullptr);
    if (view == nullptr) {
      return;
    }
    QSignalSpy warnings(view->engine(), &QQmlEngine::warnings);
    delete bridge;
    delete view;
    CHECK(nulls(warnings) > 0);
  }

  // made by the bridge, in the order of the window: the bridge, then its view
  {
    Window w;
    auto* host                           = new QWidget;
    QPointer<InstancesQuickBridge> bridge = new InstancesQuickBridge(&w.d);
    bridge->setParent(host);
    QQuickWidget* view = bridge->createView(host);
    CHECK(view != nullptr);
    if (view == nullptr) {
      delete host;
      return;
    }
    CHECK(bridge->parent() == view);
    QSignalSpy warnings(view->engine(), &QQmlEngine::warnings);
    delete host;
    QCoreApplication::processEvents();
    CHECK(bridge.isNull());
    CHECK(nulls(warnings) == 0);
  }
}

void children(const QString& dir)
{
  wchar_t exe[MAX_PATH * 2] = {};
  ::GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
  struct Mode
  {
    const char* name;
    const char* quick;     // MO2R_QUICK, or null to leave it unset
    const char* backend;   // MO2R_QUICK_BACKEND
  };
  for (const Mode& mode : {Mode{"off", "0", ""}, Mode{"stored", nullptr, ""},
                           Mode{"d3d11", "1", "D3D11"}, Mode{"opengl", "1", "opengl"},
                           Mode{"default", "1", "default"}, Mode{"gpu", "1", ""},
                           Mode{"quit", "1", ""}, Mode{"idle", "1", ""}}) {
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("MO2R_QUICK");
    if (mode.quick != nullptr) {
      env.insert("MO2R_QUICK", mode.quick);
    }
    env.insert("MO2R_QUICK_BACKEND", mode.backend);
    p.setProcessEnvironment(env);
    const QString log = dir + "/child-" + mode.name + ".log";
    p.start(QString::fromWCharArray(exe), {"--out", log, "--child", mode.name});
    const bool done = p.waitForFinished(60000);
    CHECK(done && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0);
    if (!done) {
      p.kill();
      p.waitForFinished();
    }
    if (!done || p.exitCode() != 0) {
      std::printf("child %s (%d):\n%s\n", mode.name, p.exitCode(),
                  kit::read(log).constData());
    }
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QString mode;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--child") == 0) {
      mode = QString::fromLatin1(argv[i + 1]);
    }
  }
  // nothing on any screen, nothing cached in the user's folders
  qputenv("QT_QPA_PLATFORM", "offscreen");
  qputenv("QML_DISABLE_DISK_CACHE", "1");
  if (mode.isEmpty()) {
    qputenv("MO2R_QUICK", "1");
    qputenv("MO2R_QUICK_BACKEND", "");
  }
  QStandardPaths::setTestModeEnabled(true);
  auto* app = new QApplication(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("quickui_test");

  if (!mode.isEmpty()) {
    return child(app, mode);
  }

  names();
  providers();
  settings();
  views();
  theme();
  themeQuestion();
  summary();
  instances();
  instancesClosing();
  children(kit::scratch("quickui"));

  delete app;
  return kit::finish("quickui_test");
}
