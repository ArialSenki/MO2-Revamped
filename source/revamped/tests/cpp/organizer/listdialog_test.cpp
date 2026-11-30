// MO2 Revamped: tests for the list a thing is chosen from (listdialog.cpp: the separator or the
// mod a selection moves to) (not shipped): the choices, the filter, the one choice left, OK and
// double clicking, and the window's title and saved size. listdialog.cpp is part of this source
// with a stand-in for the settings. Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests listdialog_test
#include "listdialog.h"

#include "testkit.h"
#include "ui_listdialog.h"

#include <QApplication>
#include <QLabel>
#include <QPushButton>
#include <QTest>
#include <QTimer>

// ---- the stand-in for the settings

#define SETTINGS_H

namespace
{
QStringList g_calls;
}

class Settings
{
public:
  static Settings& instance()
  {
    static Settings settings;
    return settings;
  }
};

class GeometrySaver
{
public:
  GeometrySaver(Settings&, QDialog* d) : m_name(d->objectName())
  {
    g_calls << "restore " + m_name;
  }
  ~GeometrySaver() { g_calls << "save " + m_name; }

private:
  QString m_name;
};

#include "listdialog.cpp"

namespace
{
const QStringList Choices{"Armour", "Weapons", "Weather", "NPCs"};

struct Rig
{
  ListDialog dialog;
  QLineEdit* filter = dialog.findChild<QLineEdit*>("filterEdit");
  QListWidget* list = dialog.findChild<QListWidget*>("choiceList");
  QDialogButtonBox* box = dialog.findChild<QDialogButtonBox*>("buttonBox");
  QPushButton* ok       = box->button(QDialogButtonBox::Ok);
  QPushButton* cancel   = box->button(QDialogButtonBox::Cancel);

  QStringList shown() const
  {
    QStringList out;
    for (int i = 0; i < list->count(); ++i) {
      out << list->item(i)->text();
    }
    return out;
  }
};

void testChoosing()
{
  Rig r;
  CHECK(r.dialog.size() == QSize(420, 540));
  CHECK(r.filter->isClearButtonEnabled());
  CHECK(r.list->frameShape() == QFrame::NoFrame);
  CHECK(!r.ok->isEnabled());

  r.dialog.setChoices(Choices);
  CHECK(r.shown() == Choices);
  CHECK(!r.ok->isEnabled() && r.dialog.getChoice().isEmpty());

  r.list->setCurrentRow(2);
  CHECK(r.ok->isEnabled() && r.dialog.getChoice() == "Weather");

  // nothing selected, nothing chosen
  r.list->clearSelection();
  CHECK(!r.ok->isEnabled() && r.dialog.getChoice().isEmpty());

  // other choices: the old selection is gone
  r.list->setCurrentRow(1);
  r.dialog.setChoices({"A", "B"});
  CHECK(!r.ok->isEnabled() && r.dialog.getChoice().isEmpty());
}

void testFilter()
{
  Rig r;
  r.dialog.setChoices(Choices);
  r.list->setCurrentRow(0);

  // any case, anywhere in the name
  r.filter->setText("WEA");
  CHECK(r.shown() == QStringList({"Weapons", "Weather"}));
  CHECK(!r.ok->isEnabled() && r.dialog.getChoice().isEmpty());

  // one left: it is the choice
  r.filter->setText("pons");
  CHECK(r.shown() == QStringList{"Weapons"});
  CHECK(r.ok->isEnabled() && r.dialog.getChoice() == "Weapons");

  r.filter->setText("nothing like it");
  CHECK(r.shown().isEmpty() && !r.ok->isEnabled() && r.dialog.getChoice().isEmpty());

  r.filter->clear();
  CHECK(r.shown() == Choices && !r.ok->isEnabled());
}

// runs the dialog and does something in it
int run(Rig& r, const std::function<void()>& act)
{
  QTimer::singleShot(0, &r.dialog, act);
  // closes it if the action didn't
  QTimer guard;
  guard.setSingleShot(true);
  QObject::connect(&guard, &QTimer::timeout, &r.dialog, [&] {
    r.dialog.done(99);
  });
  guard.start(5000);
  return r.dialog.exec();
}

void testWindow()
{
  Rig r;
  r.dialog.setWindowTitle("Choose a separator");
  r.dialog.setChoices(Choices);
  g_calls.clear();
  bool focused  = false;
  const int got = run(r, [&] {
    CHECK(g_calls == QStringList{"restore ListDialog"});
    CHECK(r.dialog.findChild<QLabel*>("titleLabel")->text() == "Choose a separator");
    focused = r.dialog.focusWidget() == r.filter;
    QTest::keyClicks(r.filter, "npc");
    QTest::keyClick(r.filter, Qt::Key_Return);
  });
  CHECK(focused);
  CHECK(got == QDialog::Accepted && r.dialog.getChoice() == "NPCs");
  CHECK(g_calls == QStringList({"restore ListDialog", "save ListDialog"}));

  // Enter with nothing chosen doesn't accept
  r.filter->clear();
  CHECK(run(r, [&] {
          QTest::keyClick(r.filter, Qt::Key_Return);
          CHECK(r.dialog.isVisible());
          r.cancel->click();
        }) == QDialog::Rejected);

  // a double click chooses
  CHECK(run(r, [&] {
          const QPoint at = r.list->visualItemRect(r.list->item(1)).center();
          QTest::mouseClick(r.list->viewport(), Qt::LeftButton, {}, at);
          QTest::mouseDClick(r.list->viewport(), Qt::LeftButton, {}, at);
        }) == QDialog::Accepted);
  CHECK(r.dialog.getChoice() == "Weapons");

  CHECK(run(r, [&] {
          r.list->setCurrentRow(3);
          r.ok->click();
        }) == QDialog::Accepted);

  // without a title of its own the page keeps its own
  Rig plain;
  plain.dialog.setWindowTitle({});
  run(plain, [&] {
    CHECK(plain.dialog.findChild<QLabel*>("titleLabel")->text() == "Choose an item");
    plain.dialog.reject();
  });
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);

  testChoosing();
  testFilter();
  testWindow();

  return kit::finish("listdialog_test");
}
