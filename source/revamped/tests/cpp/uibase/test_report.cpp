// MO2 Revamped: tests for uibase's report.cpp (reportError, criticalOnTop, TaskDialog) and
// questionboxmemory.cpp (not shipped), on the private desktop: the modal dialogs are
// driven from a timer (test_dialogs.h), their parts looked at and their buttons clicked.
// Build and run: powershell -File run.ps1 -Only report   (from this folder)
#include "test_dialogs.h"

#include <QCheckBox>
#include <QCommandLinkButton>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProxyStyle>
#include <QPushButton>

#include <map>

#include <report.h>
#include <questionboxmemory.h>

using namespace MOBase;
using namespace uitest;

static bool isMessageBox(QWidget* w)
{
  return qobject_cast<QMessageBox*>(w) != nullptr;
}

static QString qtText(QDialogButtonBox::StandardButton b)
{
  QDialogButtonBox names;
  return names.addButton(b)->text();
}

static void messageBoxes()
{
  std::printf("== messageBoxes\n");
  // no main window: a critical box (criticalOnTop)
  QString title, text;
  QMessageBox::Icon icon = QMessageBox::NoIcon;
  auto p                 = whenShown(isMessageBox, [&](QWidget* w) {
    auto* mb = static_cast<QMessageBox*>(w);
    title    = mb->windowTitle();
    text     = mb->text();
    icon     = mb->icon();
    mb->button(QMessageBox::Ok)->click();
  });
  reportError("something broke");
  CHECK(p->fired);
  CHECK(icon == QMessageBox::Critical);
  CHECK_STR(text, "something broke");
  CHECK_STR(title, "Mod Organizer");

  // criticalOnTop on its own
  p = whenShown(isMessageBox, [&](QWidget* w) {
    text = static_cast<QMessageBox*>(w)->text();
    static_cast<QMessageBox*>(w)->button(QMessageBox::Ok)->click();
  });
  criticalOnTop("before any window");
  CHECK(p->fired);
  CHECK_STR(text, "before any window");

  // with a main window: a warning on top of it
  QMainWindow window;
  window.show();
  QWidget* parent = nullptr;
  p               = whenShown(isMessageBox, [&](QWidget* w) {
    auto* mb = static_cast<QMessageBox*>(w);
    parent   = mb->parentWidget();
    icon     = mb->icon();
    text     = mb->text();
    mb->button(QMessageBox::Ok)->click();
  });
  reportError("with a window");
  CHECK(p->fired);
  CHECK(parent == &window);
  CHECK(icon == QMessageBox::Warning);
  CHECK_STR(text, "with a window");
}

namespace
{
struct Memory
{
  std::map<std::pair<QString, QString>, QuestionBoxMemory::Button> map;
  std::vector<QString> log;
};
Memory g_mem;

void installMemory()
{
  QuestionBoxMemory::setCallbacks(
      [](const QString& w, const QString& f) {
        auto it = g_mem.map.find({w, f});
        return it == g_mem.map.end() ? QuestionBoxMemory::NoButton : it->second;
      },
      [](const QString& w, QuestionBoxMemory::Button b) {
        g_mem.map[{w, ""}] = b;
        g_mem.log.push_back("window:" + w);
      },
      [](const QString& w, const QString& f, QuestionBoxMemory::Button b) {
        g_mem.map[{w, f}] = b;
        g_mem.log.push_back("file:" + w + "/" + f);
      });
}
}  // namespace

static QPushButton* footerButton(QWidget* d, int i)
{
  auto* footer = d->findChild<QFrame*>("fluentDialogFooter");
  if (footer == nullptr) {
    return nullptr;
  }
  const auto buttons = footer->findChildren<QPushButton*>(QString(), Qt::FindDirectChildrenOnly);
  return i < buttons.size() ? buttons[i] : nullptr;
}

static void questions()
{
  std::printf("== questions\n");
  using BB = QDialogButtonBox;
  QWidget parent;
  parent.show();

  // no callbacks yet: nothing remembered, and remembering does nothing
  CHECK(QuestionBoxMemory::getMemory("w", "f") == QuestionBoxMemory::NoButton);
  QuestionBoxMemory::setWindowMemory("w", BB::Yes);
  QuestionBoxMemory::setFileMemory("w", "f", BB::Yes);
  installMemory();
  g_mem.log.clear();
  g_mem.map.clear();

  // Yes/No, no default: Yes is the primary button; clicking No answers No
  QString title, text, rich;
  QStringList texts;
  bool yesPrimary = false, noPrimary = false;
  auto p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    title = w->windowTitle();
    text  = w->findChild<QLabel*>("fluentDialogText")->text();
    for (auto* b : w->findChild<QFrame*>("fluentDialogFooter")->findChildren<QPushButton*>()) {
      texts << b->text();
    }
    yesPrimary = footerButton(w, 0)->property("fluentPrimary").toBool();
    noPrimary  = footerButton(w, 1)->property("fluentPrimary").toBool();
    CHECK(w->findChild<QCheckBox*>("rememberCheckBox") != nullptr);
    CHECK(w->findChild<QCheckBox*>("rememberForCheckBox") == nullptr);
    CHECK(!w->findChild<QCheckBox*>("rememberCheckBox")->toolTip().isEmpty());
    footerButton(w, 1)->click();
  });
  auto a = QuestionBoxMemory::query(&parent, "win1", "Title one", "Text <b>one</b>");
  CHECK(p->fired);
  CHECK(a == BB::No);
  CHECK_STR(title, "Title one");
  CHECK_STR(text, "Text <b>one</b>");
  CHECK_STR(texts.join("|"), qtText(BB::Yes) + "|" + qtText(BB::No));
  CHECK(yesPrimary && !noPrimary);
  CHECK(g_mem.log.empty());

  // remember my choice: stored, and the next question isn't asked
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    w->findChild<QCheckBox*>("rememberCheckBox")->setChecked(true);
    footerButton(w, 0)->click();
  });
  a = QuestionBoxMemory::query(&parent, "win2", "T", "t");
  CHECK(a == BB::Yes);
  CHECK(g_mem.log == std::vector<QString>({"window:win2"}));
  g_mem.log.clear();
  a = QuestionBoxMemory::query(&parent, "win2", "T", "t");  // not asked
  CHECK(a == BB::Yes);

  // with a file name: both boxes; remembering for the file only
  QString rememberFor;
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    auto* box = w->findChild<QCheckBox*>("rememberForCheckBox");
    CHECK(box != nullptr);
    rememberFor = box->text();
    box->setChecked(true);
    footerButton(w, 1)->click();
  });
  a = QuestionBoxMemory::query(&parent, "win3", "a.txt", "T", "t");
  CHECK(a == BB::No);
  CHECK(rememberFor.contains("a.txt"));
  CHECK(g_mem.log == std::vector<QString>({"file:win3/a.txt"}));
  g_mem.log.clear();
  a = QuestionBoxMemory::query(&parent, "win3", "a.txt", "T", "t");  // remembered
  CHECK(a == BB::No);
  // another file asks again
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    // both boxes ticked: the window one and the file one are stored
    w->findChild<QCheckBox*>("rememberCheckBox")->setChecked(true);
    w->findChild<QCheckBox*>("rememberForCheckBox")->setChecked(true);
    footerButton(w, 0)->click();
  });
  a = QuestionBoxMemory::query(&parent, "win3", "b.txt", "T", "t");
  CHECK(p->fired);
  CHECK(a == BB::Yes);
  CHECK(g_mem.log == std::vector<QString>({"window:win3", "file:win3/b.txt"}));
  g_mem.log.clear();

  // closed with Escape: Cancel, nothing stored even if ticked
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    w->findChild<QCheckBox*>("rememberCheckBox")->setChecked(true);
    QMetaObject::invokeMethod(w, "buttonClicked", Q_ARG(QAbstractButton*, nullptr));
    static_cast<QDialog*>(w)->reject();
  });
  a = QuestionBoxMemory::query(&parent, "win4", "T", "t");
  CHECK(a == BB::Cancel);
  CHECK(g_mem.log.empty());

  // every button, in Windows' order; a default button gets the accent
  const BB::StandardButtons all =
      BB::Yes | BB::YesToAll | BB::Ok | BB::Save | BB::SaveAll | BB::Open | BB::Retry |
      BB::Ignore | BB::Apply | BB::Reset | BB::RestoreDefaults | BB::Help | BB::No |
      BB::NoToAll | BB::Abort | BB::Discard | BB::Close | BB::Cancel;
  QStringList order;
  int primaries = 0, primaryAt = -1;
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    int i = 0;
    for (auto* b : w->findChild<QFrame*>("fluentDialogFooter")->findChildren<QPushButton*>()) {
      order << b->text();
      if (b->property("fluentPrimary").toBool()) {
        ++primaries;
        primaryAt = i;
      }
      ++i;
    }
    footerButton(w, 17)->click();
  });
  a = QuestionBoxMemory::query(&parent, "win5", "T", "t", all, BB::Save);
  CHECK(a == BB::Cancel);
  CHECK(order.size() == 18);
  CHECK(order.first() == qtText(BB::Yes));
  CHECK(order.last() == qtText(BB::Cancel));
  CHECK(primaries == 1);
  CHECK(primaryAt == 3);  // Save

  // a default that isn't among the buttons: the first action instead
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    primaries = 0;
    primaryAt = -1;
    int i     = 0;
    for (auto* b : w->findChild<QFrame*>("fluentDialogFooter")->findChildren<QPushButton*>()) {
      if (b->property("fluentPrimary").toBool()) {
        ++primaries;
        primaryAt = i;
      }
      ++i;
    }
    footerButton(w, 0)->click();
  });
  a = QuestionBoxMemory::query(&parent, "win6", "T", "t", BB::Cancel | BB::Retry | BB::Discard,
                               BB::Yes);
  CHECK(a == BB::Retry);
  CHECK(primaries == 1 && primaryAt == 0);

  // no action button at all: no accent
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    primaries = 0;
    for (auto* b : w->findChild<QFrame*>("fluentDialogFooter")->findChildren<QPushButton*>()) {
      primaries += b->property("fluentPrimary").toBool() ? 1 : 0;
    }
    footerButton(w, 1)->click();
  });
  a = QuestionBoxMemory::query(&parent, "win7", "T", "t", BB::Close | BB::Cancel);
  CHECK(a == BB::Cancel);
  CHECK(primaries == 0);

  // the plain names
  CHECK_STR(QuestionBoxMemory::buttonToString(BB::Yes), "'yes' (0x4000)");
  CHECK_STR(QuestionBoxMemory::buttonToString(BB::NoButton), "'none' (0x0)");
  CHECK_STR(QuestionBoxMemory::buttonToString(BB::RestoreDefaults), "'restoredefaults' (0x8000000)");
  CHECK_STR(QuestionBoxMemory::buttonToString(BB::Cancel), "'cancel' (0x400000)");
  for (auto b : {BB::Ok, BB::Save, BB::SaveAll, BB::Open, BB::YesToAll, BB::No, BB::NoToAll,
                 BB::Abort, BB::Retry, BB::Ignore, BB::Close, BB::Discard, BB::Help,
                 BB::Apply, BB::Reset}) {
    CHECK(QuestionBoxMemory::buttonToString(b).startsWith("'"));
  }
  CHECK_STR(QuestionBoxMemory::buttonToString(QuestionBoxMemory::Button(0x7)), "0x7");

  // callbacks gone again (as when the settings are destroyed while a question is open)
  QuestionBoxMemory::setCallbacks({}, {}, {});
  CHECK(QuestionBoxMemory::getMemory("win2", "") == QuestionBoxMemory::NoButton);
  p = whenNamed("RevampedQuestionMemory", [&](QWidget* w) {
    w->findChild<QCheckBox*>("rememberCheckBox")->setChecked(true);
    footerButton(w, 0)->click();
  });
  g_mem.log.clear();
  a = QuestionBoxMemory::query(&parent, "win2", "T", "t");
  CHECK(a == BB::Yes);
  CHECK(g_mem.log.empty());
  installMemory();
}

static void taskDialogs()
{
  std::printf("== taskDialogs\n");
  using QB = QMessageBox;
  QWidget parent;
  parent.show();
  g_mem.map.clear();
  g_mem.log.clear();

  // plain: OK button, no icon, title as heading, no content hidden
  {
    TaskDialog d(&parent, "first");
    d.title("The title");
    QString heading;
    bool textShown = true;
    bool icon      = true;
    auto p         = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      heading   = w->findChild<QLabel*>("fluentDialogTitle")->text();
      textShown = w->findChild<QLabel*>("fluentDialogText")->isVisible();
      icon      = w->findChild<QLabel*>("taskIcon") != nullptr;
      CHECK(w->windowTitle() == "The title");
      CHECK(w->minimumWidth() >= 440);
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK_STR(heading, "The title");
    CHECK(!textShown);
    CHECK(!icon);
    // the dialog can be run again: nothing built twice
    int cards = 0;
    p         = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      cards = int(w->findChildren<QPushButton*>().size());
      static_cast<QDialog*>(w)->reject();
    });
    CHECK(d.exec() == QB::Cancel);
    CHECK(cards == 1);
  }

  // main text, content, icon, details, extra content, width
  {
    TaskDialog d(&parent, "T");
    auto* extra = new QLabel("extra widget");
    d.main("Main <b>text</b>")
        .content("Some content")
        .details("line 1\nline 2")
        .icon(QB::Warning)
        .addContent(extra);
    d.setWidth(600);
    QString heading, content;
    bool hasIcon = false, extraShown = false, detailsHiddenAtFirst = false, detailsShown = false;
    int minWidth = 0;
    auto p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      heading  = w->findChild<QLabel*>("fluentDialogTitle")->text();
      content  = w->findChild<QLabel*>("fluentDialogText")->text();
      hasIcon  = w->findChild<QLabel*>("taskIcon") != nullptr;
      extraShown = extra->isVisible();
      minWidth = w->minimumWidth();
      auto* details = w->findChild<QPlainTextEdit*>("taskDetails");
      detailsHiddenAtFirst = details != nullptr && details->isHidden();
      auto* toggle = w->findChild<QPushButton*>("taskDetailsToggle");
      toggle->click();
      detailsShown = details->isVisible();
      CHECK_STR(details->toPlainText(), "line 1\nline 2");
      CHECK(details->isReadOnly());
      toggle->click();
      CHECK(details->isHidden());
      CHECK_STR(w->accessibleDescription(), "Some content");
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK_STR(heading, "Main <b>text</b>");
    CHECK_STR(content, "Some content");
    CHECK(hasIcon);
    CHECK(extraShown);
    CHECK(minWidth == 600);
    CHECK(detailsHiddenAtFirst);
    CHECK(detailsShown);
  }

  // every icon kind: sign for Information/Warning/Critical, none for Question/NoIcon
  for (auto kind : {QB::Information, QB::Critical, QB::Question, QB::NoIcon}) {
    TaskDialog d(&parent, "T");
    d.icon(kind).content("c");
    bool hasIcon = false;
    auto p       = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      hasIcon = w->findChild<QLabel*>("taskIcon") != nullptr;
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK(hasIcon == (kind == QB::Information || kind == QB::Critical));
  }

  // a style with no pictures for the signs: nothing is drawn next to the title
  {
    struct NoIcons : QProxyStyle
    {
      QIcon standardIcon(StandardPixmap, const QStyleOption*, const QWidget*) const override
      {
        return QIcon();
      }
    };
    const QString saved = qApp->style()->name();
    qApp->setStyle(new NoIcons);
    TaskDialog d(&parent, "T");
    d.icon(QB::Critical).content("c");
    bool hasIcon = true;
    auto p       = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      hasIcon = w->findChild<QLabel*>("taskIcon") != nullptr;
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK(!hasIcon);
    qApp->setStyle(saved);
  }

  // a font given in pixels (no point size): the details text is scaled in pixels
  {
    const QFont saved = QApplication::font();
    QFont f           = saved;
    f.setPixelSize(15);
    QApplication::setFont(f);
    TaskDialog d(&parent, "T");
    d.details("some details");
    int pixels = 0;
    auto p     = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      pixels = w->findChild<QPlainTextEdit*>("taskDetails")->font().pixelSize();
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK(pixels == 14 || pixels == 13);  // 15 * 0.9, rounded
    QApplication::setFont(saved);
  }

  // choices with descriptions are option cards; the answer is the card's button
  {
    TaskDialog d(&parent, "T");
    d.content("pick one")
        .button({"Replace", "Overwrites the files", QB::Yes})
        .button({"Rename", "Keeps both", QB::No})
        .button({"Skip", QB::Ignore});
    int cards = 0, bandButtons = 0;
    bool bandVisible = false;
    auto p           = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      cards       = int(w->findChildren<QCommandLinkButton*>().size());
      bandButtons = int(w->findChild<QFrame*>("fluentDialogFooter")->findChildren<QPushButton*>().size());
      bandVisible = w->findChild<QFrame*>("fluentDialogFooter")->isVisible();
      auto* card  = buttonText<QCommandLinkButton>(w, "Rename");
      CHECK(card != nullptr && card->property("revampedOptionCard").toBool());
      CHECK_STR(card->description(), "Keeps both");
      card->click();
    });
    CHECK(d.exec() == QB::No);
    CHECK(cards == 2);
    CHECK(bandButtons == 1);
    CHECK(bandVisible);
    // the band button
    p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      buttonText<QPushButton>(w, "Skip")->click();
    });
    CHECK(d.exec() == QB::Ignore);
  }

  // only cards: no band
  {
    TaskDialog d(&parent, "T");
    d.button({"One", "first", QB::Yes}).button({"Two", "second", QB::No});
    bool bandVisible = true;
    auto p           = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      bandVisible = w->findChild<QFrame*>("fluentDialogFooter")->isVisible();
      buttonText<QCommandLinkButton>(w, "One")->click();
    });
    CHECK(d.exec() == QB::Yes);
    CHECK(!bandVisible);
  }

  // only band buttons: the first one is the default
  {
    TaskDialog d(&parent, "T");
    d.button({"First", QB::Save}).button({"Second", QB::Discard});
    bool firstDefault = false, secondDefault = true;
    auto p            = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      firstDefault  = buttonText<QPushButton>(w, "First")->isDefault();
      secondDefault = buttonText<QPushButton>(w, "Second")->isDefault();
      buttonText<QPushButton>(w, "Second")->click();
    });
    CHECK(d.exec() == QB::Discard);
    CHECK(firstDefault && !secondDefault);
  }

  installMemory();

  // remember: an action only is a check box
  {
    TaskDialog d(&parent, "T");
    d.remember("task1");
    bool box = false, combo = true;
    auto p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      box   = w->findChild<QCheckBox*>() != nullptr;
      combo = w->findChild<QComboBox*>() != nullptr;
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK(box && !combo);
    CHECK(g_mem.log.empty());  // not ticked

    p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      w->findChild<QCheckBox*>()->setChecked(true);
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK(g_mem.log == std::vector<QString>({"window:task1"}));
    g_mem.log.clear();
    // remembered: no dialog
    TaskDialog again(&parent, "T");
    again.remember("task1");
    CHECK(again.exec() == QB::Ok);
  }

  // remember: action and file is a combo (always ask / action / file)
  {
    TaskDialog d(&parent, "T");
    d.remember("task2", "x.esp");
    int items = 0;
    auto p    = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      auto* combo = w->findChild<QComboBox*>();
      items       = combo->count();
      CHECK(combo->itemText(2).contains("x.esp"));
      combo->setCurrentIndex(1);
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(d.exec() == QB::Ok);
    CHECK(items == 3);
    CHECK(g_mem.log == std::vector<QString>({"window:task2"}));
    g_mem.log.clear();

    TaskDialog f(&parent, "T");
    f.remember("task3", "y.esp");
    p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      w->findChild<QComboBox*>()->setCurrentIndex(2);
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(f.exec() == QB::Ok);
    CHECK(g_mem.log == std::vector<QString>({"file:task3/y.esp"}));
    g_mem.log.clear();
    // asked again with "always ask" left alone: nothing stored
    TaskDialog g(&parent, "T");
    g.remember("task4", "z.esp");
    p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(g.exec() == QB::Ok);
    CHECK(g_mem.log.empty());
    // the file's answer is remembered
    TaskDialog h(&parent, "T");
    h.remember("task3", "y.esp");
    CHECK(h.exec() == QB::Ok);
    // a file only
    TaskDialog i(&parent, "T");
    i.remember({}, "only.esp");
    p = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      CHECK(w->findChild<QCheckBox*>() != nullptr);
      w->findChild<QCheckBox*>()->setChecked(false);
      buttonText<QPushButton>(w, qtText(QDialogButtonBox::Ok))->click();
    });
    CHECK(i.exec() == QB::Ok);
  }
  QuestionBoxMemory::setCallbacks({}, {}, {});
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  messageBoxes();
  questions();
  taskDialogs();
  return uitest::finish("test_report");
}
