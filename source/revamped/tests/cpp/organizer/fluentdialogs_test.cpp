// MO2 Revamped: tests for the Fluent dialogs (not shipped): the content dialog's buttons and
// what Enter presses, the choice cards and the theme question (fluentchoices.cpp), the pass
// over the windows Qt and uibase build themselves and over message boxes (fluentdialogs.cpp:
// every button keeps what it did), the one-time growth of a window that scrolls a little, and
// the theme editor (themeeditordialog.cpp) on a stylesheets folder in the temp folder: what
// it writes, what it puts back on Cancel and what it removes. The global settings are kept in
// memory (fluentdialogs_fakes.h) and the Qt Quick theme question is a stand-in. It uses
// Windows' own platform on the private desktop: Qt's offscreen one hands a shown window's
// focus out differently, so which button Enter presses would not be Windows'. The previews'
// removal waits 3 s.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluentdialogs_test
#include "fluentchoices.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "quickui.h"
#include "testkit.h"
#include "testlog.h"
#include "themechoicequick.h"
#include "themeeditordialog.h"
#include "usertheme.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QCommandLinkButton>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHoverEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <windows.h>

// ---- the Qt Quick theme question

namespace
{
bool g_quick      = false;
bool g_quickWorks = true;
std::optional<int> g_quickAnswer;
QVariantList g_quickThemes;
int g_quickCurrent = -1;
}  // namespace

namespace QuickUi
{
bool enabled()
{
  return g_quick;
}
bool chooseTheme(QWidget*, const QString&, const QString&, const QString&, const QString&,
                 const QVariantList& themes, int current, std::optional<int>& result)
{
  g_quickThemes  = themes;
  g_quickCurrent = current;
  result         = g_quickAnswer;
  return g_quickWorks;
}
}  // namespace QuickUi

namespace
{
using Theme = FluentChoices::Theme;

void pump(int ms = 20)
{
  QTest::qWait(ms);
}

// runs `body` inside the next modal window
void onModal(std::function<void(QDialog*)> body)
{
  auto* timer = new QTimer(qApp);
  auto* left  = new int(500);
  QObject::connect(timer, &QTimer::timeout, qApp, [timer, body, left] {
    auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (d != nullptr) {
      timer->stop();
      timer->deleteLater();
      delete left;
      body(d);
    } else if (--*left <= 0) {
      timer->stop();
      timer->deleteLater();
      delete left;
      kit::check(false, "no window opened", __LINE__);
    }
  });
  timer->start(10);
}

template <class T>
T* byText(QWidget* w, const QString& text)
{
  for (T* b : w->findChildren<T*>()) {
    if (b->text() == text) {
      return b;
    }
  }
  return nullptr;
}

// ---- the content dialog

void contentDialog()
{
  FluentContentDialog d(nullptr, "TestDialog", "A <b>title</b>", "Some <img src=x> text");
  CHECK(d.objectName() == "TestDialog" && d.windowTitle() == "A <b>title</b>");
  // names from lists and archives are never read as markup
  for (auto* l : d.findChildren<QLabel*>()) {
    CHECK(l->textFormat() == Qt::PlainText);
  }
  auto* first  = d.addButton("First", true);
  auto* second = d.addButton("Second", true);
  auto* cancel = d.addButton("Cancel");
  CHECK(first->isDefault() && !second->isDefault() && !cancel->isDefault());
  CHECK(first->property("fluentPrimary").toBool() &&
        !cancel->property("fluentPrimary").toBool());
  CHECK(d.sizeHint().width() >= d.minimumWidth() && d.minimumWidth() == 440);
  int firsts = 0, cancels = 0;
  QObject::connect(first, &QPushButton::clicked, [&] {
    ++firsts;
  });
  QObject::connect(cancel, &QPushButton::clicked, [&] {
    ++cancels;
  });
  d.show();
  pump();
  // Enter on a button presses that button, not the default one
  cancel->setFocus();
  QTest::keyClick(cancel, Qt::Key_Return);
  CHECK(cancels == 1 && firsts == 0);
  QTest::keyClick(cancel, Qt::Key_Enter);
  CHECK(cancels == 2);
  cancel->setEnabled(false);
  QTest::keyClick(cancel, Qt::Key_Return);
  CHECK(cancels == 2);
  cancel->setEnabled(true);
  firsts = 0;  // a disabled button's Enter goes on to the window
  QTest::keyClick(&d, Qt::Key_Return);
  CHECK(firsts == 1);
  // a question: Enter does nothing until a button is chosen
  FluentContentDialog q(nullptr, "Question", "Sure?");
  auto* yes = q.addButton("Delete", true);
  auto* no  = q.addButton("Keep");
  int deleted = 0, kept = 0;
  QObject::connect(yes, &QPushButton::clicked, [&] {
    ++deleted;
  });
  QObject::connect(no, &QPushButton::clicked, [&] {
    ++kept;
  });
  q.show();
  q.askFirst(no);
  pump();
  CHECK(!yes->isDefault() && !no->isDefault() && no->hasFocus());
  QTest::keyClick(&q, Qt::Key_Return);
  CHECK(deleted == 0 && kept == 0 && q.isVisible());
  QTest::keyClick(no, Qt::Key_Return);
  CHECK(deleted == 0 && kept == 1);
  CHECK(yes->property("fluentPrimary").toBool());
}

// ---- the choices

void optionCards()
{
  FluentContentDialog d(nullptr, "Options", "Pick");
  auto* a = FluentChoices::addOption(d, 0xE8B7, "&Import", "From elsewhere", 7);
  auto* b = FluentChoices::addOption(d, 0, "Start empty", "", 8);
  CHECK(d.findChildren<QVBoxLayout*>("fluentOptionList").size() == 1);
  CHECK(a->accessibleDescription() == "From elsewhere");
  CHECK(a->hasHeightForWidth() && a->heightForWidth(300) >= 64 &&
        a->heightForWidth(200) >= a->heightForWidth(600));
  CHECK(a->sizeHint().width() == 420 && a->minimumSizeHint().width() == 260);
  CHECK(b->heightForWidth(420) == 70);
  a->setRecommended(true);
  d.show();
  pump();
  d.grab();
  a->setEnabled(false);
  d.grab();
  a->setEnabled(true);
  QTest::mousePress(a, Qt::LeftButton);
  d.grab();
  QTest::mouseRelease(a, Qt::LeftButton);
  CHECK(d.result() == 7 && !d.isVisible());
  // from the keyboard
  d.show();
  pump();
  b->setFocus(Qt::TabFocusReason);
  d.grab();
  QTest::keyClick(b, Qt::Key_Return);
  CHECK(QTest::qWaitFor(
      [&] {
        return !d.isVisible();
      },
      2000));
  CHECK(d.result() == 8);
}

std::optional<Theme> askTheme(Theme current)
{
  return FluentChoices::chooseTheme(nullptr, "Theme", "Pick a theme", "Later in Settings",
                                    "Light", "Dark", "OLED", "Use this theme", current);
}

void themeQuestion()
{
  g_quick = false;
  for (Theme current : {Theme::Light, Theme::Dark, Theme::OledBlack}) {
    onModal([](QDialog* d) {
      d->grab();
      byText<QPushButton>(d, "Use this theme")->click();
    });
    CHECK(askTheme(current) == current);
  }
  // another tile, then the button; the arrows and Enter too
  onModal([](QDialog* d) {
    auto* light = byText<QAbstractButton>(d, "Light");
    auto* dark  = byText<QAbstractButton>(d, "Dark");
    CHECK(dark->isChecked());
    light->click();
    CHECK(light->isChecked() && !dark->isChecked());
    d->grab();
    QTest::keyClick(light, Qt::Key_Return);  // the default button
  });
  CHECK(askTheme(Theme::Dark) == Theme::Light);
  // a double click chooses and closes
  onModal([](QDialog* d) {
    auto* oled = byText<QAbstractButton>(d, "OLED");
    QTest::mouseDClick(oled, Qt::RightButton);
    CHECK(d->isVisible());
    QTest::mouseDClick(oled, Qt::LeftButton);
  });
  CHECK(askTheme(Theme::Light) == Theme::OledBlack);
  // closed: nothing chosen, whatever tile was clicked
  onModal([](QDialog* d) {
    byText<QAbstractButton>(d, "OLED")->click();
    QTest::keyClick(d, Qt::Key_Escape);
  });
  CHECK(!askTheme(Theme::Light).has_value());

  // the Qt Quick question when it is on
  g_quick       = true;
  g_quickAnswer = 2;
  CHECK(askTheme(Theme::Dark) == Theme::OledBlack);
  CHECK(g_quickThemes.size() == 3 && g_quickCurrent == 1);
  CHECK(g_quickThemes[0].toMap().value("name").toString() == "Light");
  for (const std::optional<int> bad : {std::optional<int>(), std::optional<int>(-1),
                                       std::optional<int>(3)}) {
    g_quickAnswer = bad;
    CHECK(!askTheme(Theme::Dark).has_value());
  }
  // when its view can't be made, the tiles ask
  g_quickWorks = false;
  onModal([](QDialog* d) {
    byText<QPushButton>(d, "Use this theme")->click();
  });
  CHECK(askTheme(Theme::Light) == Theme::Light);
  g_quick      = false;
  g_quickWorks = true;
}

// ---- the pass over other dialogs

void inputAndProgress()
{
  {
    QInputDialog d;
    d.setWindowTitle("Rename");
    d.setLabelText("New name");
    d.setTextValue("old");
    d.show();  // Qt makes its widgets when it is first shown, then MO2 polishes it
    pump();
    FluentDialogs::polish(&d);
    CHECK(FluentDialogs::polished(&d));
    auto* title = d.findChild<QLabel*>("fluentDialogTitle");
    CHECK(title != nullptr && title->text() == "Rename");
    auto* edit = d.findChild<QLineEdit*>();
    CHECK(edit->isVisibleTo(&d) && edit->text() == "old");
    edit->setText("new");
    d.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK(d.result() == QDialog::Accepted && d.textValue() == "new");
    // once
    const int titles = d.findChildren<QLabel*>("fluentDialogTitle").size();
    FluentDialogs::polish(&d);
    CHECK(d.findChildren<QLabel*>("fluentDialogTitle").size() == titles);
  }
  {
    // polished on its first show, as MO2 does it: the field keeps the keyboard and
    // Enter accepts, Esc doesn't
    struct OnShow : QObject
    {
      bool eventFilter(QObject* watched, QEvent* event) override
      {
        if (event->type() == QEvent::Show) {
          if (auto* dialog = qobject_cast<QInputDialog*>(watched)) {
            FluentDialogs::polish(dialog);
          }
        }
        return false;
      }
    } onShow;
    qApp->installEventFilter(&onShow);
    for (const auto key : {Qt::Key_Return, Qt::Key_Escape}) {
      onModal([key](QDialog* d) {
        QWidget* focus = d->focusWidget();
        CHECK(qobject_cast<QLineEdit*>(focus) != nullptr);
        if (focus != nullptr) {
          QTest::keyClicks(focus, "typed");
          QTest::keyClick(focus, key);
        }
        if (d->isVisible()) {
          d->reject();
        }
      });
      bool ok            = false;
      const QString text = QInputDialog::getText(nullptr, "Name", "Name:",
                                                 QLineEdit::Normal, "", &ok);
      CHECK(ok == (key == Qt::Key_Return));
      CHECK(text == (ok ? "typed" : ""));
    }
    qApp->removeEventFilter(&onShow);
  }
  {
    QProgressDialog d("Working", "Stop", 0, 10);
    FluentDialogs::polish(&d);
    CHECK(d.minimumWidth() == 440);
  }
  FluentDialogs::polish(nullptr);
  QMessageBox box;
  FluentDialogs::polish(&box);
  CHECK(!FluentDialogs::polished(&box));
}

void choiceDialogs()
{
  {
    QDialog d;
    d.setObjectName("SelectionDialog");
    auto* layout = new QVBoxLayout(&d);
    auto* box    = new QDialogButtonBox(&d);
    box->setObjectName("buttonBox");
    auto* one = new QCommandLinkButton("One", "the first", box);
    auto* two = new QCommandLinkButton("Two", "the second", box);
    box->addButton(one, QDialogButtonBox::AcceptRole);
    box->addButton(two, QDialogButtonBox::AcceptRole);
    two->setEnabled(false);
    layout->addWidget(box);
    int pressed = 0;
    QObject::connect(one, &QAbstractButton::clicked, [&] {
      ++pressed;
    });
    FluentDialogs::polish(&d);
    d.show();
    pump();
    CHECK(box->isHidden());
    QList<FluentOptionCard*> cards;
    for (auto* c : d.findChildren<QAbstractButton*>("fluentOptionCard")) {
      cards << static_cast<FluentOptionCard*>(c);
    }
    CHECK(cards.size() == 2);
    for (auto* c : cards) {
      CHECK(c->isEnabled() == (c->text() == "One"));
      c->click();
    }
    CHECK(pressed == 1);
  }
  {
    // uibase's task dialog: its marked command links become cards that press them
    QDialog d;
    auto* layout = new QVBoxLayout(&d);
    auto* inner  = new QVBoxLayout;
    layout->addLayout(inner);
    auto* link = new QCommandLinkButton("Keep both", "", &d);
    link->setProperty("revampedOptionCard", true);
    inner->addWidget(link);
    auto* plain = new QCommandLinkButton("Plain", "", &d);
    layout->addWidget(plain);
    int pressed = 0;
    QObject::connect(link, &QAbstractButton::clicked, [&] {
      ++pressed;
    });
    FluentDialogs::polish(&d);
    d.show();
    pump();
    CHECK(link->isHidden() && !plain->isHidden());
    const auto cards = d.findChildren<QAbstractButton*>("fluentOptionCard");
    CHECK(cards.size() == 1);
    cards.value(0)->click();
    CHECK(pressed == 1);
    CHECK(!plain->property("fluentPrimary").toBool());
  }
}

void rolesAndHeaders()
{
  QDialog d;
  d.setObjectName("EldenRingThing");
  auto* layout = new QVBoxLayout(&d);
  auto* header = new QFrame(&d);
  header->setObjectName("pageHeaderCard");
  auto* inside = new QVBoxLayout(header);
  inside->setContentsMargins(20, 10, 20, 10);
  auto* badge = new QLabel(header);
  QPixmap picture(20, 20);
  picture.fill(Qt::red);
  badge->setPixmap(picture);
  auto* logo = new QLabel(header);
  logo->setObjectName("programLogo");
  logo->setPixmap(picture);
  inside->addWidget(badge);
  inside->addWidget(logo);
  layout->addWidget(header);
  auto* heading = new QLabel(&d);
  heading->setObjectName("cardIcon");
  heading->setFixedSize(30, 30);
  layout->addWidget(heading);
  auto* check = new QCheckBox("Option", &d);
  layout->addWidget(check);
  auto* note = new QLabel("A note", &d);
  note->setObjectName("someNote");
  note->setContentsMargins(30, 0, 0, 0);
  layout->addWidget(note);
  auto* good = new QLabel("looks good", &d);
  good->setStyleSheet("color: green;");
  auto* bad = new QLabel("no", &d);
  bad->setStyleSheet("QLabel { color: red; font-weight: bold; }");
  layout->addWidget(good);
  layout->addWidget(bad);
  auto* tool = new QToolButton(&d);
  tool->setText("Browse");
  layout->addWidget(tool);
  auto* table = new QTreeWidget(&d);
  table->setHeaderLabels({"A"});
  layout->addWidget(table);
  auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
  layout->addWidget(box);
  box->button(QDialogButtonBox::Cancel)->setDefault(true);
  d.show();
  FluentDialogs::polish(&d);
  pump();
  CHECK(badge->isHidden() && !logo->isHidden() && heading->isHidden());
  CHECK(inside->contentsMargins().left() == 4);
  CHECK(note->contentsMargins().left() == 8);
  CHECK(box->button(QDialogButtonBox::Ok)->property("fluentPrimary").toBool());
  CHECK(!box->button(QDialogButtonBox::Cancel)->property("fluentPrimary").toBool());
  CHECK(tool->property("fluentButton").toBool());
  CHECK(table->header()->defaultAlignment().testFlag(Qt::AlignLeft));
  CHECK(good->styleSheet().contains(
      FluentIcons::color(FluentIcons::Tone::Success).name()));
  CHECK(bad->styleSheet().contains(
            FluentIcons::color(FluentIcons::Tone::Critical).name()) &&
        bad->styleSheet().contains("font-weight: bold"));
  // set again by the plugin, the colour follows
  good->setStyleSheet("color: darkred;");
  CHECK(good->styleSheet().contains(
      FluentIcons::color(FluentIcons::Tone::Critical).name()));
  // an options window gets switch rows
  QDialog loot;
  loot.setObjectName("LootDialog");
  new QVBoxLayout(&loot);
  auto* option = new QCheckBox("Update the list", &loot);
  loot.layout()->addWidget(option);
  FluentDialogs::polish(&loot);
  CHECK(option->parentWidget() != nullptr);
}

// what Enter answers in a message box, pressed where the focus is; polished as MO2 does it
// when `polish`: on the Show event, before the box handles it (MOApplication)
int pressEnter(QMessageBox::StandardButton fallback, bool check, bool details, bool polish)
{
  struct OnShow : QObject
  {
    bool eventFilter(QObject* watched, QEvent* event) override
    {
      if (event->type() == QEvent::Show) {
        if (auto* box = qobject_cast<QMessageBox*>(watched)) {
          FluentDialogs::polishMessageBox(box);
        }
      }
      return false;
    }
  } onShow;
  if (polish) {
    qApp->installEventFilter(&onShow);
  }
  QMessageBox ask(QMessageBox::Question, "Delete mods", "Delete 3 mods?",
                  QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
  if (fallback != QMessageBox::NoButton) {
    ask.setDefaultButton(fallback);
  }
  if (check) {
    ask.setCheckBox(new QCheckBox("Remember my choice", &ask));
  }
  if (details) {
    ask.setDetailedText("mod one, mod two");
  }
  onModal([&](QDialog* d) {
    QWidget* focus = d->focusWidget();
    QTest::keyClick(focus != nullptr ? focus : static_cast<QWidget*>(d), Qt::Key_Return);
    if (d->isVisible()) {
      d->done(-1);
    }
  });
  return ask.exec();
}

void enterAnswers()
{
  for (const bool check : {false, true}) {
    for (const bool details : {false, true}) {
      // the default button answers, whatever it is
      for (const auto fallback :
           {QMessageBox::No, QMessageBox::Yes, QMessageBox::Cancel}) {
        CHECK(pressEnter(fallback, check, details, false) == fallback);
        const int got = pressEnter(fallback, check, details, true);
        CHECK(got == fallback);
      }
      // without one, the same as Qt's own box
      const int plain = pressEnter(QMessageBox::NoButton, check, details, false);
      const int got   = pressEnter(QMessageBox::NoButton, check, details, true);
      CHECK(got == plain);
    }
  }
}

void messageBoxes()
{
  for (const auto icon : {QMessageBox::Question, QMessageBox::Information,
                          QMessageBox::Warning, QMessageBox::Critical,
                          QMessageBox::NoIcon}) {
    QMessageBox box(icon, "Delete mods", "Delete 3 mods?",
                    QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::No);
    box.setInformativeText("They go to the Recycle Bin.");
    auto* again = new QCheckBox("Remember my choice", &box);
    box.setCheckBox(again);
    FluentDialogs::polishMessageBox(&box);
    FluentDialogs::polishMessageBox(&box);
    CHECK(box.findChildren<QLabel*>("fluentDialogTitle").size() == 1);
    if (icon == QMessageBox::Question) {
      CHECK(box.icon() == QMessageBox::NoIcon);
    }
    onModal([&](QDialog* d) {
      CHECK(again->isVisibleTo(d));
      CHECK(box.button(QMessageBox::Yes)->isVisible());
      again->setChecked(true);
      box.button(QMessageBox::Yes)->click();
    });
    CHECK(box.exec() == QMessageBox::Yes && again->isChecked());
    // Esc still answers No
    onModal([&](QDialog* d) {
      QTest::keyClick(d, Qt::Key_Escape);
    });
    CHECK(box.exec() == QMessageBox::No);
  }
  enterAnswers();
  // a long text wraps, a given width is kept
  QMessageBox help(QMessageBox::NoIcon, "Help", QString("word ").repeated(200),
                   QMessageBox::Ok);
  help.setProperty("fluentTextWidth", 520);
  FluentDialogs::polishMessageBox(&help);
  CHECK(help.findChild<QLabel*>("qt_msgbox_label")->width() == 520 ||
        help.findChild<QLabel*>("qt_msgbox_label")->maximumWidth() == 520);
  FluentDialogs::polishMessageBox(nullptr);
}

QDialog* scrolling(const QString& name, int content, int height)
{
  auto* d = new QDialog;
  d->setObjectName(name);
  auto* layout = new QVBoxLayout(d);
  layout->setContentsMargins(0, 0, 0, 0);
  auto* area = new QScrollArea(d);
  area->setWidgetResizable(true);
  area->setFrameShape(QFrame::NoFrame);
  auto* page = new QWidget;
  page->setMinimumHeight(content);
  auto* inner = new QVBoxLayout(page);
  auto* space = new QWidget(page);
  space->setFixedHeight(content);
  inner->setContentsMargins(0, 0, 0, 0);
  inner->addWidget(space);
  area->setWidget(page);
  layout->addWidget(area);
  d->resize(300, height);
  d->move(10, 40);
  d->show();
  pump();
  return d;
}

void growth()
{
  GlobalSettings::values().clear();
  const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
  CHECK(FluentDialogs::maxSize(QRect(0, 0, 4000, 3000)) == QSize(1240, 860));
  CHECK(FluentDialogs::maxSize(QRect(0, 0, 1000, 500)) == QSize(820, 410));
  const int most = FluentDialogs::maxSize(screen).height();
  const int base = most / 2;
  std::unique_ptr<QDialog> d(scrolling("Short", base + 60, base));
  FluentDialogs::growForShortScroll(d.get());
  CHECK(d->height() > base && d->height() <= most);
  CHECK(GlobalSettings::value("FluentDialogs/grown/Short").toBool());
  // once: a window the user made smaller stays smaller
  d->resize(300, base);
  pump();
  FluentDialogs::growForShortScroll(d.get());
  CHECK(d->height() == base);
  // a long page keeps its scroll bar; so does a window without a name, or one that
  // isn't shown
  d.reset(scrolling("Long", base + 600, base));
  FluentDialogs::growForShortScroll(d.get());
  CHECK(d->height() == base);
  CHECK(!GlobalSettings::value("FluentDialogs/grown/Long").toBool());
  d.reset(scrolling("", base + 60, base));
  FluentDialogs::growForShortScroll(d.get());
  CHECK(d->height() == base);
  d.reset(scrolling("Hidden", base + 60, base));
  d->hide();
  FluentDialogs::growForShortScroll(d.get());
  CHECK(!GlobalSettings::value("FluentDialogs/grown/Hidden").toBool());
  // never past the size dialogs open at
  d.reset(scrolling("Tall", most + 60, most));
  FluentDialogs::growForShortScroll(d.get());
  CHECK(d->height() == most);
  FluentDialogs::growForShortScroll(nullptr);
}

// ---- the theme editor

struct Editor
{
  QString dir;
  QStringList applied;
  std::unique_ptr<ThemeEditorDialog> d;

  explicit Editor(const QString& name) : dir(kit::scratch("themes-" + name))
  {
    kit::write(dir + "/Light.qss", "/* light */");
    kit::write(dir + "/dark.qss", "/* dark */");
  }
  void open(const QString& inUse, const QString& existing = {})
  {
    std::optional<UserTheme::Theme> theme;
    if (!existing.isEmpty()) {
      theme = UserTheme::load(dir, existing);
      CHECK(theme.has_value());
    }
    d = std::make_unique<ThemeEditorDialog>(
        nullptr, dir, inUse, theme ? &*theme : nullptr, [this](const QString& file) {
          applied << file;
        });
    d->show();
    pump();
  }
  QLineEdit* field(const QString& label)
  {
    for (auto* e : d->findChildren<QLineEdit*>()) {
      if (e->accessibleName() == label) {
        return e;
      }
    }
    return nullptr;
  }
  QComboBox* base() { return d->findChild<QComboBox*>(); }
  QStringList files() const
  {
    return QDir(dir).entryList(QDir::Files | QDir::Hidden, QDir::Name);
  }
};

void themeEditor()
{
  Editor e("new");
  const auto dark  = UserTheme::builtInColors(true);
  const auto light = UserTheme::builtInColors(false);
  // a new theme starts from the theme in use
  e.open("Light.qss");
  CHECK(e.base()->currentData().toBool() == false);
  CHECK(QColor(e.field("Accent")->text()) == light.value("accent"));
  e.d->reject();
  CHECK(e.applied.isEmpty() && e.files().size() == 2);

  // a color typed shows on MO2; Cancel puts the theme in use back and removes the
  // previews
  e.open("dark.qss");
  CHECK(e.base()->currentData().toBool() == true);
  e.field("Accent")->setText("#12AB34");
  CHECK(QTest::qWaitFor(
      [&] {
        return !e.applied.isEmpty();
      },
      3000));
  CHECK(e.applied.last().startsWith(".mo2r-preview-"));
  CHECK(kit::read(e.dir + "/" + e.applied.last()).toUpper().contains("#12AB34"));
  byText<QPushButton>(e.d.get(), "Cancel")->click();
  CHECK(e.applied.last() == "dark.qss" && !e.d->isVisible());
  CHECK(QTest::qWaitFor(
      [&] {
        return e.files().size() == 2;
      },
      5000));

  // what isn't a color goes back to the last good one
  e.open("dark.qss");
  auto* text = e.field("Text");
  const QString before = text->text();
  text->setText("12");
  emit text->editingFinished();
  CHECK(text->text() == before);
  text->setText("336699");
  emit text->editingFinished();
  CHECK(text->text().toUpper().endsWith("336699"));
  // the base changes the colors still at it, not the picked ones
  e.base()->setCurrentIndex(1);
  CHECK(QColor("#" + text->text().remove('#')) == QColor("#336699"));
  CHECK(QColor(e.field("Accent")->text()) == light.value("accent"));
  // the color window: shown as it is picked, kept on OK, put back on Cancel
  const auto swatches = [&] {
    QList<QPushButton*> out;
    for (auto* b : e.d->findChildren<QPushButton*>()) {
      if (b->accessibleName() == "Pick a color") {
        out << b;
      }
    }
    return out;
  };
  CHECK(swatches().size() == UserTheme::colorKeys().size());
  const QString accent = e.field("Accent")->text();
  onModal([&](QDialog* d) {
    auto* picker = qobject_cast<QColorDialog*>(d);
    CHECK(picker != nullptr);
    picker->setCurrentColor(QColor("#FF0000"));
    CHECK(e.field("Accent")->text().toUpper().endsWith("FF0000"));
    picker->reject();
  });
  swatches().first()->click();
  CHECK(e.field("Accent")->text() == accent);
  onModal([&](QDialog* d) {
    auto* picker = qobject_cast<QColorDialog*>(d);
    picker->setCurrentColor(QColor("#00FF00"));
    picker->accept();
  });
  swatches().first()->click();
  CHECK(e.field("Accent")->text().toUpper().endsWith("00FF00"));

  // Save: a file of the theme's own, with only the colors that differ from its base
  e.field("Name")->setText("  ");
  e.field("Name")->setText("Forest/2");
  e.applied.clear();
  byText<QPushButton>(e.d.get(), "Save")->click();
  CHECK(!e.d->isVisible() && e.d->savedFileName() == "Forest_2.qss");
  CHECK((e.applied == QStringList{"Forest_2.qss"}));
  auto saved = UserTheme::load(e.dir, "Forest_2.qss");
  CHECK(saved && saved->name == "Forest/2" && !saved->dark);
  CHECK(saved && saved->colors.size() == 2 &&
        saved->colors.value("accent") == QColor("#00FF00") &&
        saved->colors.value("text") == QColor("#336699"));
  e.d.reset();

  // another of the same name never replaces it
  e.open("dark.qss");
  e.field("Name")->setText("Forest/2");
  byText<QPushButton>(e.d.get(), "Save")->click();
  CHECK(e.d->savedFileName() == "Forest_2 2.qss");
  CHECK(UserTheme::load(e.dir, "Forest_2.qss")->colors.size() == 2);
  e.d.reset();
}

void themeEdited()
{
  Editor e("edit");
  const QByteArray rules = "QToolTip { color: red; }\n";
  kit::write(e.dir + "/Own.qss",
             "/* mo2r-theme\n   name: Mine\n   base: dark\n   accent: #AA0000\n*/\n\n" +
                 rules);
  e.open("Other.qss", "Own.qss");
  CHECK(e.field("Name")->text() == "Mine");
  CHECK(byText<QLabel>(e.d.get(), "This theme also has rules of its own. They are kept "
                                  "as they are.") != nullptr);
  // an edited theme shows at once
  CHECK(QTest::qWaitFor(
      [&] {
        return !e.applied.isEmpty();
      },
      3000));
  e.field("Borders")->setText("#010203");
  byText<QPushButton>(e.d.get(), "Save")->click();
  CHECK(e.d->savedFileName() == "Own.qss" && e.applied.last() == "Own.qss");
  const QByteArray now = kit::read(e.dir + "/Own.qss");
  CHECK(now.contains("QToolTip { color: red; }"));
  CHECK(now.count("mo2r-theme") == 1);
  const auto saved = UserTheme::load(e.dir, "Own.qss");
  CHECK(saved && saved->colors.value("accent") == QColor("#AA0000") &&
        saved->colors.value("border") == QColor("#010203"));
  e.d.reset();

  // a theme that can't be written: said, the window stays and the file is as it was
  HANDLE held = ::CreateFileW((e.dir + "/Own.qss").toStdWString().c_str(), GENERIC_READ,
                              FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  e.open("dark.qss", "Own.qss");
  e.field("Borders")->setText("#FFFFFF");
  e.applied.clear();
  CHECK(QTest::qWaitFor(
      [&] {
        return !e.applied.isEmpty();
      },
      3000));
  QString said;
  onModal([&](QDialog* d) {
    said = qobject_cast<QMessageBox*>(d)->text();
    d->accept();
  });
  byText<QPushButton>(e.d.get(), "Save")->click();
  CHECK(said.startsWith("MO2 couldn't write the theme to "));
  CHECK(e.d->isVisible() && e.d->savedFileName().isEmpty());
  CHECK(kit::read(e.dir + "/Own.qss") == now);
  ::CloseHandle(held);
  e.d->reject();
  CHECK(e.applied.last() == "dark.qss");
  e.d.reset();

  // opened again before the previews of the last one went: they stay for this one
  e.open("dark.qss", "Own.qss");
  CHECK(QTest::qWaitFor(
      [&] {
        return e.files().filter(".mo2r-preview").size() > 0;
      },
      3000));
  e.d->reject();
  e.d.reset();
  e.open("dark.qss", "Own.qss");
  pump(3400);
  CHECK(!e.files().filter(".mo2r-preview").isEmpty());
  e.d->reject();
  CHECK(QTest::qWaitFor(
      [&] {
        return e.files().filter(".mo2r-preview").isEmpty();
      },
      5000));
  e.d.reset();

  // a preview that can't be written is only logged
  Editor broken("broken");
  broken.dir += "/missing/folder";
  broken.open("dark.qss");
  kit::logLines().clear();
  broken.field("Accent")->setText("#123456");
  pump(500);
  CHECK(kit::logHas("can't write the theme preview") && broken.applied.isEmpty());
  broken.d->reject();
}

#include "fluentdialogs_more.inc"
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("fluentdialogs_test");

  contentDialog();
  optionCards();
  themeQuestion();
  inputAndProgress();
  choiceDialogs();
  rolesAndHeaders();
  messageBoxes();
  growth();
  themeEditor();
  themeEdited();
  oddDialogs();
  cardsDrawn();
  growthElsewhere();
  nativeInside();

  return kit::finish("fluentdialogs_test");
}
