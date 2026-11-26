// MO2 Revamped: tests for uibase's TextViewer and FindDialog (not shipped), on the private
// desktop: files opened in tabs, find / find next / wrap around, the shortcuts, the whitespace
// toggle, the "save changes?" question on close, Save and the read-only question.
// Build and run: powershell -File run.ps1 -Only textviewer   (from this folder)
#include "test_dialogs.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTextEdit>

#include <exceptions.h>
#include <textviewer.h>

using namespace MOBase;
using namespace uitest;

static bool write(const QString& path, const QByteArray& data)
{
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static QByteArray read(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<unreadable>");
}

static QTextEdit* editorOf(QTabWidget* tabs, int i)
{
  return tabs->widget(i)->findChild<QTextEdit*>("editorView");
}

static bool isMessageBox(QWidget* w)
{
  return qobject_cast<QMessageBox*>(w) != nullptr;
}

static QString okText()
{
  QDialogButtonBox b;
  return b.addButton(QDialogButtonBox::Ok)->text();
}

static void viewer()
{
  std::printf("== viewer\n");
  const QString dir = uitest::scratchDir("textviewer");
  const QString a   = dir + "/a.txt";
  const QString b   = dir + "/b.txt";
  CHECK(write(a, "alpha beta\ngamma alpha\n\tdelta"));
  CHECK(write(b, "only read"));

  TextViewer tv("The title");
  tv.show();
  CHECK_STR(tv.windowTitle(), "The title");
  CHECK(tv.objectName() == "TextViewer");
  auto* tabs  = tv.findChild<QTabWidget*>("editorTabs");
  auto* desc  = tv.findChild<QLabel*>("descriptionLabel");
  auto* white = tv.findChild<QCheckBox*>("showWhitespace");
  auto* findBtn = tv.findChild<QPushButton*>("findBtn");
  auto* closeBtn = tv.findChild<QPushButton*>("closeBtn");
  CHECK(tabs && desc && white && findBtn && closeBtn);
  if (!tabs || !desc || !white || !findBtn || !closeBtn) {
    return;
  }
  CHECK(white->isChecked());

  // description
  CHECK(!desc->isVisible());
  tv.setDescription("what you are editing");
  CHECK(desc->isVisible());
  CHECK_STR(desc->text(), "what you are editing");
  tv.setDescription("");
  CHECK(!desc->isVisible());

  // find next with no file open is a no-op (empty pattern, then no editor)
  {
    QMetaObject::invokeMethod(&tv, "findNext");
    QMetaObject::invokeMethod(&tv, "patternChanged", Q_ARG(QString, "alpha"));
    QMetaObject::invokeMethod(&tv, "findNext");
    QMetaObject::invokeMethod(&tv, "patternChanged", Q_ARG(QString, ""));
  }

  // a file that isn't there
  bool thrown = false;
  try {
    tv.addFile(dir + "/missing.txt", false);
  } catch (const MOBase::Exception& e) {
    thrown = QString(e.what()).contains("missing.txt");
  }
  CHECK(thrown);
  CHECK(tabs->count() == 0);

  tv.addFile(a, true);
  tv.addFile(b, false);
  CHECK(tabs->count() == 2);
  CHECK_STR(tabs->tabText(0), "a.txt");
  QTextEdit* ea = editorOf(tabs, 0);
  QTextEdit* eb = editorOf(tabs, 1);
  CHECK(ea && eb);
  if (!ea || !eb) {
    return;
  }
  CHECK(!ea->isReadOnly());
  CHECK(eb->isReadOnly());
  CHECK_STR(ea->documentTitle(), a);
  CHECK(ea->toPlainText().startsWith("alpha beta"));
  CHECK(ea->document()->defaultTextOption().flags() & QTextOption::ShowTabsAndSpaces);
  CHECK_STR(ea->accessibleName(), "a.txt");
  // a writable page has a Save button, a read-only one hasn't
  CHECK(tabs->widget(0)->findChildren<QPushButton*>().size() == 1);
  CHECK(tabs->widget(1)->findChildren<QPushButton*>().size() == 0);

  // whitespace toggle
  white->setChecked(false);
  CHECK(!(ea->document()->defaultTextOption().flags() & QTextOption::ShowTabsAndSpaces));
  CHECK(!(eb->document()->defaultTextOption().flags() & QTextOption::ShowTabsAndSpaces));
  white->setChecked(true);
  CHECK(ea->document()->defaultTextOption().flags() & QTextOption::ShowTabsAndSpaces);
  // a file opened with it off
  white->setChecked(false);
  tv.addFile(b, false);
  CHECK(!(editorOf(tabs, 2)->document()->defaultTextOption().flags() &
          QTextOption::ShowTabsAndSpaces));
  tabs->removeTab(2);
  white->setChecked(true);

  // find: opens the dialog, forwards the pattern, finds next with wrap around
  tabs->setCurrentIndex(0);
  findBtn->click();
  auto* fd = tv.findChild<QDialog*>("FindDialog");
  CHECK(fd != nullptr);
  if (!fd) {
    return;
  }
  CHECK(fd->isVisible());
  findBtn->click();  // second time: the same dialog
  CHECK(tv.findChildren<QDialog*>("FindDialog").size() == 1);
  auto* pattern = fd->findChild<QLineEdit*>("patternEdit");
  auto* next    = fd->findChild<QPushButton*>("nextBtn");
  CHECK(next->isDefault() && next->property("fluentPrimary").toBool() && !next->shortcut().isEmpty());
  CHECK(fd->windowTitle() == "Find" && fd->minimumWidth() == 420);
  pattern->setText("alpha");
  next->click();
  CHECK_STR(ea->textCursor().selectedText(), "alpha");
  CHECK(ea->textCursor().selectionStart() == 0);
  next->click();
  CHECK(ea->textCursor().selectionStart() == 17);
  next->click();  // wraps to the top
  CHECK(ea->textCursor().selectionStart() == 0);
  // Enter on the focused button presses it; other keys and a disabled button do nothing
  ea->moveCursor(QTextCursor::Start);
  keyClick(next, Qt::Key_Return);
  CHECK(ea->textCursor().selectionStart() == 0 && ea->textCursor().hasSelection());
  keyClick(next, Qt::Key_Enter);
  CHECK(ea->textCursor().selectionStart() == 17);
  keyClick(next, Qt::Key_A);
  CHECK(ea->textCursor().selectionStart() == 17);
  next->setEnabled(false);
  keyClick(next, Qt::Key_Return);
  CHECK(ea->textCursor().selectionStart() == 17);
  next->setEnabled(true);
  // no match anywhere: the cursor stays
  ea->moveCursor(QTextCursor::End);
  const int pos = ea->textCursor().position();
  pattern->setText("zzz");
  next->click();
  CHECK(ea->textCursor().position() == pos);
  // an empty pattern does nothing
  pattern->setText("");
  next->click();
  CHECK(ea->textCursor().position() == pos);

  // the shortcuts, as the editor sees them while the shortcut is being resolved
  fd->findChild<QPushButton*>("closeBtn")->click();
  CHECK(!fd->isVisible());
  {
    QKeyEvent ctrlF(QEvent::ShortcutOverride, Qt::Key_F, Qt::ControlModifier);
    QCoreApplication::sendEvent(ea, &ctrlF);
    CHECK(fd->isVisible());
    pattern->setText("delta");
    ea->moveCursor(QTextCursor::Start);
    const auto keys = QKeySequence::keyBindings(QKeySequence::FindNext);
    CHECK(!keys.isEmpty());
    const QKeyCombination kc = keys.first()[0];
    QKeyEvent f3(QEvent::ShortcutOverride, kc.key(), kc.keyboardModifiers());
    QCoreApplication::sendEvent(ea, &f3);
    CHECK_STR(ea->textCursor().selectedText(), "delta");
    // another shortcut override is none of its business
    QKeyEvent other(QEvent::ShortcutOverride, Qt::Key_Q, Qt::ControlModifier);
    QCoreApplication::sendEvent(ea, &other);
  }
  fd->hide();
  // Enter in the viewer's buttons
  keyClick(findBtn, Qt::Key_Return);
  CHECK(fd->isVisible());
  fd->close();

  // close with no change: closes
  tv.close();
  CHECK(!tv.isVisible());
  tv.show();
  keyClick(closeBtn, Qt::Key_Return);
  CHECK(!tv.isVisible());
}

static void saving()
{
  std::printf("== saving\n");
  const QString dir = uitest::scratchDir("textviewer2");
  using QB          = QMessageBox;

  // closing with changes: Yes saves, No leaves the file, Cancel keeps the window open
  {
    const QString f = dir + "/one.txt";
    CHECK(write(f, "first\nline"));
    TextViewer tv("T");
    tv.show();
    tv.addFile(f, true);
    auto* tabs = tv.findChild<QTabWidget*>("editorTabs");
    auto* ed   = editorOf(tabs, 0);
    ed->insertPlainText("changed\n");  // textChanged: marked modified (not setPlainText: it drops the document title)
    QString asked;
    auto p = whenShown(isMessageBox, [&](QWidget* w) {
      asked = static_cast<QB*>(w)->text();
      static_cast<QB*>(w)->button(QB::Cancel)->click();
    });
    tv.close();
    CHECK(p->fired);
    CHECK(tv.isVisible());
    CHECK(asked.contains("one.txt"));
    if (!asked.contains("one.txt")) {
      std::printf("asked: [%s]\n", asked.toUtf8().constData());
    }
    CHECK_STR(read(f), "first\nline");

    p = whenShown(isMessageBox, [&](QWidget* w) {
      static_cast<QB*>(w)->button(QB::No)->click();
    });
    tv.close();
    CHECK(!tv.isVisible());
    tv.show();
    CHECK(p->fired);
    CHECK_STR(read(f), "first\nline");
    tv.show();

    p = whenShown(isMessageBox, [&](QWidget* w) {
      static_cast<QB*>(w)->button(QB::Yes)->click();
    });
    tv.close();
    CHECK(p->fired);
    CHECK_STR(read(f), "changed\r\nfirst\r\nline");
    tv.hide();
  }

  // the Save button of the page: saves and forgets the change
  {
    const QString f = dir + "/two.txt";
    CHECK(write(f, "x"));
    TextViewer tv("T");
    tv.show();
    tv.addFile(f, true);
    auto* tabs = tv.findChild<QTabWidget*>("editorTabs");
    editorOf(tabs, 0)->insertPlainText("saved ");
    auto* save = tabs->widget(0)->findChild<QPushButton*>();
    save->click();
    CHECK_STR(read(f), "saved x");
    tv.close();  // not modified any more: no question
    CHECK(!tv.isVisible());
  }

  // a read-only file: the question, with each answer
  const QString ro = dir + "/ro.txt";
  auto makeRo      = [&] {
    QFile::setPermissions(ro, QFile::ReadOwner | QFile::ReadUser);
  };
  auto attempt = [&](const QString& answer, const QString& content, bool expectError) {
    CHECK(write(dir + "/tmp.txt", "x"));
    QFile::setPermissions(ro, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);
    CHECK(write(ro, "original"));
    makeRo();
    TextViewer tv("T");
    tv.show();
    tv.addFile(ro, true);
    auto* tabs = tv.findChild<QTabWidget*>("editorTabs");
    editorOf(tabs, 0)->insertPlainText(content);
    auto* save = tabs->widget(0)->findChild<QPushButton*>();
    bool asked = false;
    auto p     = whenNamed("RevampedTaskDialog", [&](QWidget* w) {
      asked = true;
      if (!answer.isEmpty()) {
        auto* b = buttonText(w, answer);
        CHECK(b != nullptr);
        if (b) {
          b->click();
        }
      }
    });
    // the error that follows when it still can't write
    std::shared_ptr<Pending> q;
    if (expectError) {
      q = whenShown(isMessageBox, [&](QWidget* w) {
        static_cast<QB*>(w)->button(QB::Ok)->click();
      });
    }
    save->click();
    CHECK(asked);
    return std::make_pair(p, q);
  };
  auto attrsRo = [&] {
    return !(QFile::permissions(ro) & QFile::WriteUser);
  };

  {
    auto [p, q] = attempt("Clear the read-only flag", "cleared", false);
    CHECK_STR(read(ro), "clearedoriginal");
    CHECK(!attrsRo());
  }
  {
    auto [p, q] = attempt("Allow the write once", "once", false);
    CHECK_STR(read(ro), "onceoriginal");
    CHECK(attrsRo());  // set to read-only again
  }
  {
    auto [p, q] = attempt("Skip this file", "skipped", true);
    CHECK_STR(read(ro), "original");
    CHECK(q->fired);  // "failed to write"
  }
  {
    auto [p, q] = attempt("", "closed", true);  // the question rejected
    CHECK_STR(read(ro), "original");
    CHECK(q->fired);
  }
  QFile::setPermissions(ro, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  viewer();
  saving();
  return uitest::finish("test_textviewer");
}
