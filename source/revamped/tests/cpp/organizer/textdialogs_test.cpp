// MO2 Revamped: tests for texteditor.cpp, savetextasdialog.cpp and queryoverwritedialog.cpp
// (not shipped): what saving a text file writes (encoding, byte order mark, line ends) and what
// a failed save leaves, the editor's toolbar, the notes' offline HTML, the "Save text" window's
// copy and save, and what each way of answering "already installed" chooses. Real files in the
// temp folder; texteditor.cpp and savetextasdialog.cpp are part of this source (Explorer and the
// file picker are stand-ins). Offscreen platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests textdialogs_test
#include "queryoverwritedialog.h"
#include "savetextasdialog.h"
#include "texteditor.h"
#include "reachprivate.h"

#include "fluenticons.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_savetextasdialog.h"

#include <report.h>
#include <utility.h>

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QSplitter>
#include <QStringEncoder>
#include <QTextDocument>
#include <QTextFrame>
#include <QTest>
#include <QToolButton>
#include <QVBoxLayout>

#include <Windows.h>

void setExceptionHandlers() {}

// ---- the stand-ins for Explorer and the file picker

namespace
{
QStringList g_explored;
QString g_picked;
QString g_pickedFilter;
}  // namespace

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

struct TestFileDialog
{
  static QString getSaveFileName(QWidget*, const QString&, const QString&,
                                 const QString& filter)
  {
    g_pickedFilter = filter;
    return g_picked;
  }
};

#define shell testshell
#include "texteditor.cpp"
#undef shell
#define QFileDialog TestFileDialog
#include "savetextasdialog.cpp"
#undef QFileDialog

namespace
{
QString g_root;

QString at(const QString& name)
{
  return g_root + "/" + name;
}

// a file held open the way a scanner or the game holds it: others may read it, nothing may
// write it or replace it
class Held
{
public:
  explicit Held(const QString& path)
      : m_handle(::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                               GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr))
  {}
  ~Held() { release(); }
  bool held() const { return m_handle != INVALID_HANDLE_VALUE; }
  void release()
  {
    if (held()) {
      ::CloseHandle(m_handle);
      m_handle = INVALID_HANDLE_VALUE;
    }
  }

private:
  HANDLE m_handle;
};

QByteArray encoded(QStringConverter::Encoding e, const QString& text, bool bom)
{
  QStringEncoder encoder(e, bom ? QStringConverter::Flag::WriteBom
                                : QStringConverter::Flag::Default);
  return encoder.encode(text);
}

// appends at the end the way typing does, so the document counts as modified
void type(QPlainTextEdit& edit, const QString& text)
{
  QTextCursor c = edit.textCursor();
  c.movePosition(QTextCursor::End);
  c.insertText(text);
  edit.setTextCursor(c);
}

int filesIn(const QString& dir)
{
  return int(QDir(dir).entryList(QDir::Files | QDir::Hidden | QDir::System).size());
}

// ---- the editor: what a save writes

void testEncodings()
{
  const QString text = QString::fromUtf8("[General]\r\nname=caf\xC3\xA9\r\n");
  struct Case
  {
    const char* name;
    QStringConverter::Encoding encoding;
    bool bom;
  };
  const Case cases[] = {
      {"utf8.ini", QStringConverter::Utf8, false},
      {"utf8bom.ini", QStringConverter::Utf8, true},
      {"utf16le.txt", QStringConverter::Utf16LE, true},
      {"utf16be.txt", QStringConverter::Utf16BE, true},
      {"utf16nobom.txt", QStringConverter::Utf16LE, false},
  };
  for (const Case& c : cases) {
    const QString path      = at(c.name);
    const QByteArray before = encoded(c.encoding, text, c.bom);
    kit::write(path, before);

    TextEditor editor;
    CHECK(editor.load(path));
    CHECK(editor.filename() == path);
    CHECK(editor.toPlainText() == QString::fromUtf8("[General]\nname=caf\xC3\xA9\n"));
    CHECK(!editor.dirty());
    CHECK(kit::read(path) == before);  // loading writes nothing

    // saved untouched: the same bytes
    CHECK(editor.save());
    CHECK(kit::read(path) == before);

    type(editor, "x=1\n");
    CHECK(editor.dirty());
    CHECK(editor.save());
    CHECK(!editor.dirty());
    CHECK(kit::read(path) == encoded(c.encoding, text + "x=1\r\n", c.bom));
  }

  // an ini in the system's code page stays in it
  if (::GetACP() == 1252) {
    const QString path = at("ansi.ini");
    kit::write(path, "name=caf\xE9\r\n");
    TextEditor editor;
    editor.load(path);
    CHECK(editor.toPlainText() == QString::fromUtf8("name=caf\xC3\xA9\n"));
    type(editor, "discarded");
    editor.load(path);
    CHECK(!editor.dirty());  // loading again drops what wasn't saved
    type(editor, "b=2\n");
    CHECK(editor.save());
    CHECK(kit::read(path) == "name=caf\xE9\r\nb=2\r\n");
  }

  // Unix line ends become Windows ones on save
  const QString unix = at("unix.txt");
  kit::write(unix, "a\nb\n");
  TextEditor editor;
  editor.load(unix);
  type(editor, "c");
  CHECK(editor.save());
  CHECK(kit::read(unix) == "a\r\nb\r\nc");

  // characters the text box shows like others are written back as they were:
  // a no-break space stays one
  const QString nbsp = at("nbsp.ini");
  const QByteArray raw("title=10\xC2\xA0km\r\n");
  kit::write(nbsp, raw);
  editor.load(nbsp);
  type(editor, "y=1\r\n");
  CHECK(editor.save());
  CHECK(kit::read(nbsp) == raw + "y=1\r\n");
}

void testEmptyAndClear()
{
  const QString path = at("empty.txt");
  kit::write(path, "");
  TextEditor editor;
  QSignalSpy loaded(&editor, &TextEditor::loaded);
  QSignalSpy modified(&editor, &TextEditor::modified);

  CHECK(editor.load(path));
  CHECK(!editor.dirty());
  CHECK(!modified.isEmpty() && !modified.last().at(0).toBool());
  CHECK(!loaded.isEmpty() && loaded.last().at(0).toString() == path);
  type(editor, "new");
  CHECK(editor.dirty());
  CHECK(modified.last().at(0).toBool());
  CHECK(editor.save());
  CHECK(kit::read(path) == "new");

  // clear() forgets the file: nothing is saved over it afterwards
  editor.clear();
  CHECK(editor.filename().isEmpty());
  CHECK(editor.toPlainText().isEmpty());
  CHECK(!editor.dirty());
  CHECK(loaded.last().at(0).toString().isEmpty());
  type(editor, "stray");
  CHECK(!editor.save());
  CHECK(kit::read(path) == "new");
}

void testSaveFailures(kit::DialogCloser& boxes)
{
  // a file that can't be read when opened is never written
  const QString missing = at("gone/missing.ini");
  TextEditor editor;
  editor.load(missing);
  CHECK(editor.toPlainText().isEmpty());
  type(editor, "data");
  boxes.texts.clear();
  CHECK(!editor.save());
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("could not be read"));
  CHECK(!QFileInfo::exists(missing));
  CHECK(editor.dirty());

  // a file held by another program: told, the file and the edit are kept
  const QString dir = at("held");
  const QString path = dir + "/held.ini";
  kit::write(path, "keep=1\r\n");
  editor.load(path);
  type(editor, "keep=2\r\n");
  {
    Held held(path);
    CHECK(held.held());
    boxes.texts.clear();
    CHECK(!editor.save());
    CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("held.ini"));
    CHECK(kit::read(path) == "keep=1\r\n");
    CHECK(editor.dirty());
    CHECK(filesIn(dir) == 1);  // no temporary file left beside it
  }
  // released: the same edit saves
  CHECK(editor.save());
  CHECK(kit::read(path) == "keep=1\r\nkeep=2\r\n");
  CHECK(!editor.dirty());

  // a read-only file stays as it was
  type(editor, "keep=3\r\n");
  CHECK(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser));
  boxes.texts.clear();
  CHECK(!editor.save());
  CHECK(boxes.texts.size() == 1);
  CHECK(kit::read(path) == "keep=1\r\nkeep=2\r\n");
  CHECK(editor.dirty());
  QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                  QFileDevice::ReadUser | QFileDevice::WriteUser);

  // the file deleted meanwhile is written again from the editor
  CHECK(QFile::remove(path));
  CHECK(editor.save());
  CHECK(kit::read(path) == "keep=1\r\nkeep=2\r\nkeep=3\r\n");
}

QAction* actionNamed(QWidget& w, const QString& text)
{
  for (QAction* a : w.actions()) {
    if (QString(a->text()).remove('&') == text) {
      return a;
    }
  }
  for (QObject* o : w.children()) {
    if (auto* a = qobject_cast<QAction*>(o)) {
      if (QString(a->text()).remove('&') == text) {
        return a;
      }
    }
  }
  return nullptr;
}

void testToolbar()
{
  QWidget window;
  auto* layout = new QVBoxLayout(&window);
  auto* editor = new TextEditor(&window);
  layout->addWidget(editor);
  editor->setupToolbar();
  window.resize(500, 300);
  window.show();
  QCoreApplication::processEvents();
  CHECK(editor->parentWidget() != &window);  // wrapped with its toolbar
  CHECK(editor->parentWidget()->parentWidget() == &window);

  // changes thrown away by loading another file: nothing to save in that one
  {
    kit::write(at("first.txt"), "first");
    kit::write(at("second.txt"), "second\n");
    QAction* button = actionNamed(*editor, "Save");
    editor->load(at("first.txt"));
    type(*editor, " changed");
    CHECK(button && button->isEnabled());
    editor->load(at("second.txt"));
    CHECK(button && !button->isEnabled());
    CHECK(kit::read(at("first.txt")) == "first");
  }

  QAction* save    = actionNamed(*editor, "Save");
  QAction* wrap    = actionNamed(*editor, "Word wrap");
  QAction* explore = actionNamed(*editor, "Open in Explorer");
  auto* path       = editor->parentWidget()->findChild<QLineEdit*>();
  CHECK(save && wrap && explore && path);
  if (!(save && wrap && explore && path)) {
    return;
  }

  // nothing loaded: nothing to show in Explorer
  editor->clear();
  CHECK(!explore->isEnabled() && !wrap->isEnabled() && !path->isEnabled());
  editor->explore();
  CHECK(g_explored.isEmpty());

  const QString file = at("tool.txt");
  kit::write(file, "one\r\n");
  editor->load(file);
  CHECK(explore->isEnabled() && wrap->isEnabled() && path->isEnabled());
  CHECK(path->text() == QDir::toNativeSeparators(file));
  CHECK(!save->isEnabled());

  type(*editor, "two");
  CHECK(save->isEnabled());
  save->trigger();
  CHECK(kit::read(file) == "one\r\ntwo");
  CHECK(!save->isEnabled());

  // Ctrl+S saves too
  type(*editor, " three");
  window.activateWindow();
  editor->setFocus();
  QCoreApplication::processEvents();
  QTest::keyClick(editor, Qt::Key_S, Qt::ControlModifier);
  QCoreApplication::processEvents();
  CHECK(kit::read(file) == "one\r\ntwo three");

  CHECK(editor->wordWrap() && wrap->isChecked());
  wrap->trigger();
  CHECK(!editor->wordWrap() && !wrap->isChecked());
  CHECK(editor->lineWrapMode() == QPlainTextEdit::NoWrap);
  wrap->trigger();
  CHECK(editor->wordWrap() && wrap->isChecked());

  explore->trigger();
  CHECK(g_explored == QStringList{file});

  // line numbers, colours and scrolling
  QString many;
  for (int i = 0; i < 1200; ++i) {
    many += QString("line %1\n").arg(i);
  }
  type(*editor, many);
  auto* numbers = editor->findChild<TextEditorLineNumbers*>();
  CHECK(numbers != nullptr);
  if (numbers) {
    const int wide = numbers->areaWidth();
    CHECK(wide > 0 && numbers->sizeHint().width() == wide);
    numbers->setTextColor(Qt::red);
    numbers->setBackgroundColor(Qt::white);
    CHECK(numbers->textColor() == QColor(Qt::red));
    CHECK(numbers->backgroundColor() == QColor(Qt::white));
    editor->moveCursor(QTextCursor::Start);
    editor->moveCursor(QTextCursor::End);
    window.grab();
  }
  editor->setTextColor(Qt::blue);
  CHECK(editor->textColor() == QColor(Qt::blue));
  editor->setBackgroundColor(Qt::white);
  editor->setBackgroundColor(Qt::white);
  CHECK(editor->backgroundColor() == QColor(Qt::white));
  editor->setHighlightBackgroundColor(Qt::green);
  CHECK(editor->highlightBackgroundColor() == QColor(Qt::green));
  editor->setReadOnly(true);
  editor->moveCursor(QTextCursor::Start);
  CHECK(editor->extraSelections().isEmpty());
  CHECK(kit::read(file) == "one\r\ntwo three");  // nothing saved by itself

  // inside a splitter, as the Text Files tab has it
  QSplitter splitter;
  auto* left   = new QWidget;
  auto* second = new TextEditor;
  splitter.addWidget(left);
  splitter.addWidget(second);
  second->setupToolbar();
  CHECK(splitter.count() == 2);
  CHECK(splitter.indexOf(second->parentWidget()) == 1);

  // a parent with neither: no toolbar, the editor stays where it is
  QWidget bare;
  auto* third = new TextEditor(&bare);
  kit::logLines().clear();
  third->setupToolbar();
  CHECK(third->parentWidget() == &bare);
  CHECK(kit::logHas("cannot wrap edit widget"));
}

// ---- the notes

void testNotes()
{
  CHECK(htmlToPlainText("Ash &amp; <b>Bone</b><img src=\"file:///c:/x.png\">")
            .startsWith("Ash & Bone"));
  CHECK(offlineNotesHtml("a < b") == "a &lt; b");

  const QString html = offlineNotesHtml(
      "<html><body background=\"file:///c:/bg.png\"><p style=\"background-image: "
      "url(file:///c:/p.png)\"><span style=\"background-image: "
      "url(\\\\server\\x.png)\">text</span> "
      "<img src=\"\\\\server\\share\\a.png\"><img src=\"http://example.invalid/b.png\">"
      "<img src=\"data:image/png;base64,iVBORw0KGgo=\"></p>"
      "<table background=\"file:///c:/t.png\"><tr><td background=\"file:///c:/c.png\">"
      "cell</td></tr></table></body></html>");
  CHECK(html.contains("text") && html.contains("cell"));
  CHECK(html.contains("data:image/png"));
  CHECK(!html.contains("server") && !html.contains("example.invalid"));
  CHECK(!html.contains("file:///c:"));

  QWidget window;
  auto* layout = new QVBoxLayout(&window);
  auto* notes  = new HTMLEditor(&window);
  auto* other  = new QLineEdit(&window);
  layout->addWidget(notes);
  layout->addWidget(other);
  window.show();
  window.activateWindow();
  QSignalSpy finished(notes, &HTMLEditor::editingFinished);

  notes->setHtml("<p>saved</p>");
  notes->document()->setModified(false);
  notes->setFocus();
  QCoreApplication::processEvents();
  other->setFocus();
  QCoreApplication::processEvents();
  CHECK(finished.isEmpty());  // nothing changed: nothing to save

  notes->setFocus();
  notes->insertPlainText("more");
  QCoreApplication::processEvents();
  other->setFocus();
  QCoreApplication::processEvents();
  CHECK(finished.size() == 1);

  // only data: and qrc: resources load
  const QString image = at("secret.txt");
  kit::write(image, "secret");
  const QVariant file = notes->document()->resource(QTextDocument::ImageResource,
                                                    QUrl::fromLocalFile(image));
  CHECK(file.toByteArray().isEmpty());
  const QVariant data = notes->document()->resource(
      QTextDocument::ImageResource, QUrl("data:text/plain;base64,aGk="));
  CHECK(data.toByteArray() == "hi");
}

// notes written as Qt writes them, with background images on paragraphs and frames
void testNotesFrames()
{
  QTextDocument made;
  QTextCursor cursor(&made);
  QTextBlockFormat paragraph;
  paragraph.setProperty(QTextFormat::BackgroundImageUrl, "file:///c:/block.png");
  cursor.setBlockFormat(paragraph);
  cursor.insertText("first paragraph");
  QTextFrameFormat framed;
  framed.setProperty(QTextFormat::BackgroundImageUrl, "file:///c:/frame.png");
  cursor.insertFrame(framed);
  cursor.insertText("inside a frame");
  QTextFrameFormat root = made.rootFrame()->frameFormat();
  root.setProperty(QTextFormat::BackgroundImageUrl, "file:///c:/root.png");
  made.rootFrame()->setFrameFormat(root);

  const QString offline = offlineNotesHtml(made.toHtml());
  CHECK(offline.contains("first paragraph") && offline.contains("inside a frame"));
  CHECK(!offline.contains("file:///c:"));

  // the frames' own images, which Qt doesn't read back from HTML, go too
  const auto has = [](QTextFrame* f) {
    return f->frameFormat().hasProperty(QTextFormat::BackgroundImageUrl);
  };
  const auto children = made.rootFrame()->childFrames();
  CHECK(has(made.rootFrame()) && children.size() == 1 && has(children.first()));
  dropFrameImages(made.rootFrame());
  CHECK(!has(made.rootFrame()) && !has(children.first()));

  // which markup gives a paragraph a background image, if any does
  for (const char* markup :
       {"<div style=\"background-image: url(file:///c:/a.png)\">d</div>",
        "<pre style=\"background-image: url(file:///c:/a.png)\">d</pre>",
        "<ul><li style=\"background: url(file:///c:/a.png)\">d</li></ul>",
        "<h1 style=\"background: url(file:///c:/a.png)\">d</h1>",
        "<blockquote style=\"background-image: url(file:///c:/a.png)\">d</blockquote>",
        "<p background=\"file:///c:/a.png\">d</p>",
        "<style>p { background-image: url(file:///c:/a.png) }</style><p>d</p>",
        "<body style=\"background-image: url(file:///c:/a.png)\"><p>d</p></body>"}) {
    QTextDocument read;
    read.setHtml(markup);
    for (QTextBlock b = read.begin(); b.isValid(); b = b.next()) {
      if (b.blockFormat().hasProperty(QTextFormat::BackgroundImageUrl)) {
        std::printf("a paragraph's image from: %s\n", markup);
      }
    }
    CHECK(!offlineNotesHtml(markup).contains("file:///c:"));
  }

  // the document the conversions read loads data: resources itself
  OfflineTextDocument document;
  CHECK(document.resource(QTextDocument::ImageResource, QUrl("data:text/plain;base64,aGk="))
            .toByteArray() == "hi");
}

// a text editor under a splitter that doesn't list it (a window of its own) gets no
// toolbar, said in the log, and stays where it was
void testToolbarAstray()
{
  QSplitter splitter;
  auto* editor = new TextEditor;
  editor->setParent(&splitter, Qt::Window);
  CHECK(splitter.indexOf(editor) == -1);
  kit::logLines().clear();
  editor->setupToolbar();
  CHECK(kit::logHas("widget isn't in it"));
  CHECK(editor->parentWidget() == &splitter && splitter.count() == 0);
}

// a text a program locks while it is written: told, and not said to be saved
void testSaveTextHalf(kit::DialogCloser& boxes)
{
  SaveTextAsDialog dialog;
  auto* save = dialog.findChild<QPushButton*>("saveAsBtn");
  dialog.setText(QString(100000, 'x'));
  g_picked = at("half.csv");
  kit::write(g_picked, "old");
  const HANDLE h = ::CreateFileW(
      QDir::toNativeSeparators(g_picked).toStdWString().c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
      nullptr);
  OVERLAPPED range{};
  CHECK(::LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, 1 << 20, 0, &range));
  boxes.texts.clear();
  const QString idle = save->text();
  save->click();
  ::UnlockFileEx(h, 0, 1 << 20, 0, &range);
  ::CloseHandle(h);
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("could not be written"));
  CHECK(save->text() == idle);
}

}  // namespace

// the question's own layout step, run again on a form without a layout
struct QuestionLayout
{
  using type = void (QueryOverwriteDialog::*)();
  friend type reach(QuestionLayout);
};
template struct Reach<QuestionLayout, &QueryOverwriteDialog::buildFluentLayout>;
namespace
{

// the question about a mod that is there already, without a layout to rearrange: the
// form is left as it is
void testOverwriteNoLayout()
{
  QueryOverwriteDialog dialog(nullptr, QueryOverwriteDialog::BACKUP_YES);
  auto* card = dialog.findChild<QWidget*>("backupCard");
  CHECK(card != nullptr);
  delete dialog.layout();
  if (card) {
    card->show();
    (dialog.*reach(QuestionLayout{}))();
    CHECK(!card->isHidden());
  }
}

// ---- "Save text"

void testSaveTextAs(kit::DialogCloser& boxes)
{
  SaveTextAsDialog dialog;
  auto* box   = dialog.findChild<QWidget*>("textEdit");
  auto* copy  = dialog.findChild<QPushButton*>("clipboardBtn");
  auto* save  = dialog.findChild<QPushButton*>("saveAsBtn");
  auto* close = dialog.findChild<QPushButton*>("closeBtn");
  CHECK(box && copy && save && close);
  if (!(box && copy && save && close)) {
    return;
  }
  const QString text = QString::fromUtf8("mod;priority\ncaf\xC3\xA9;1\n");
  dialog.setText(text);
  dialog.show();
  QApplication::clipboard()->setText("before");

  // cancelling the picker writes nothing
  g_picked.clear();
  const int before = filesIn(g_root);
  const QString idle = save->text();
  save->click();
  CHECK(g_pickedFilter.contains("*.csv"));
  CHECK(filesIn(g_root) == before);
  CHECK(save->text() == idle);
  CHECK(QApplication::clipboard()->text() == "before");

  // the whole text, as UTF-8, over what the file had
  g_picked = at("out.csv");
  kit::write(g_picked, QByteArray(200, 'o'));
  save->click();
  CHECK(kit::read(g_picked) == text.toUtf8());
  CHECK(save->text() == "Saved");

  // a file another program holds: told, left alone
  kit::write(at("busy.csv"), "busy");
  g_picked = at("busy.csv");
  {
    Held held(g_picked);
    boxes.texts.clear();
    save->click();
    CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("busy.csv"));
    CHECK(kit::read(g_picked) == "busy");
  }

  // a folder where the file would go
  QDir().mkpath(at("folder.csv"));
  g_picked = at("folder.csv");
  boxes.texts.clear();
  save->click();
  CHECK(boxes.texts.size() == 1 && boxes.texts[0].contains("failed to open"));
  CHECK(QFileInfo(g_picked).isDir());

  // the button says what it did, then what it does again
  QTest::qWait(2300);
  CHECK(save->text() == idle);

  const QString idleCopy = copy->text();
  copy->click();
  CHECK(QApplication::clipboard()->text() == text);
  CHECK(copy->text() == "Copied");
  // pressed again while it says so: the idle text is still the one that returns
  QTest::qWait(500);
  copy->click();
  QTest::qWait(2300);
  CHECK(copy->text() == idleCopy);

  close->click();
  CHECK(!dialog.isVisible());
}

// ---- "already installed"

QWidget* choiceRow(QDialog& dialog, const QString& name)
{
  for (QWidget* w : dialog.findChildren<QWidget*>()) {
    if (w->property("choiceRow").toBool() && w->accessibleName() == name) {
      return w;
    }
  }
  return nullptr;
}

void testOverwrite()
{
  using D = QueryOverwriteDialog;
  {
    D dialog(nullptr, D::BACKUP_NO);
    CHECK(dialog.action() == D::ACT_NONE);
    CHECK(!dialog.backup());
    auto* title = dialog.findChild<QLabel*>("overwritePageTitle");
    CHECK(title != nullptr);
    const QString plain = title ? title->text() : QString();
    dialog.setModName({});
    CHECK(title && title->text() == plain);
    dialog.setModName("SkyUI");
    CHECK(title && title->text().contains("\"SkyUI\""));
  }
  {
    D dialog(nullptr, D::BACKUP_YES);
    CHECK(dialog.backup());
    auto* box = dialog.findChild<QCheckBox*>("backupBox");
    CHECK(box != nullptr);
    if (box) {
      box->setChecked(false);
      CHECK(!dialog.backup());
    }
  }

  struct Choice
  {
    const char* row;
    const char* button;
    D::Action action;
  };
  const Choice choices[] = {
      {"Install as a new mod", "renameBtn", D::ACT_RENAME},
      {"Merge", "mergeBtn", D::ACT_MERGE},
      {"Replace", "replaceBtn", D::ACT_REPLACE},
  };
  for (const Choice& c : choices) {
    QString name = c.row;
    // the row is named after its button's text
    {
      D probe(nullptr, D::BACKUP_NO);
      auto* b = probe.findChild<QPushButton*>(c.button);
      CHECK(b != nullptr);
      if (b) {
        name = b->text().remove('&');
      }
    }
    // a left click on the row
    {
      D dialog(nullptr, D::BACKUP_NO);
      dialog.show();
      QCoreApplication::processEvents();
      QWidget* row = choiceRow(dialog, name);
      CHECK(row != nullptr);
      if (!row) {
        continue;
      }
      // a right click, and letting go outside the row, choose nothing
      QTest::mouseClick(row, Qt::RightButton);
      CHECK(dialog.action() == D::ACT_NONE && dialog.isVisible());
      QTest::mouseRelease(row, Qt::LeftButton, {}, QPoint(row->width() + 40, 5));
      CHECK(dialog.action() == D::ACT_NONE && dialog.isVisible());
      QTest::keyClick(row, Qt::Key_A);
      CHECK(dialog.action() == D::ACT_NONE && dialog.isVisible());
      QTest::mouseClick(row, Qt::LeftButton);
      CHECK(dialog.action() == c.action);
      CHECK(dialog.result() == QDialog::Accepted);
    }
    for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_Space}) {
      D dialog(nullptr, D::BACKUP_YES);
      dialog.show();
      QCoreApplication::processEvents();
      QWidget* row = choiceRow(dialog, name);
      if (row) {
        QTest::keyClick(row, key);
      }
      CHECK(dialog.action() == c.action);
      CHECK(dialog.result() == QDialog::Accepted);
      CHECK(dialog.backup());
    }
    // its button
    {
      D dialog(nullptr, D::BACKUP_NO);
      auto* b = dialog.findChild<QPushButton*>(c.button);
      if (b) {
        b->click();
      }
      CHECK(dialog.action() == c.action && dialog.result() == QDialog::Accepted);
    }
  }

  // Enter as the window opens takes the choice that replaces nothing
  {
    D dialog(nullptr, D::BACKUP_NO);
    dialog.show();
    dialog.activateWindow();
    QCoreApplication::processEvents();
    QWidget* focus = QApplication::focusWidget();
    CHECK(focus != nullptr && focus->property("choiceRow").toBool());
    if (focus) {
      QTest::keyClick(focus, Qt::Key_Return);
    }
    CHECK(dialog.action() == D::ACT_RENAME);
  }
  // Cancel and Escape choose nothing
  {
    D dialog(nullptr, D::BACKUP_YES);
    dialog.show();
    auto* cancel = dialog.findChild<QPushButton*>("cancelBtn");
    CHECK(cancel != nullptr);
    if (cancel) {
      cancel->click();
    }
    CHECK(dialog.action() == D::ACT_NONE && dialog.result() == QDialog::Rejected);
    CHECK(!dialog.isVisible());
  }
  {
    D dialog(nullptr, D::BACKUP_NO);
    dialog.show();
    QTest::keyClick(&dialog, Qt::Key_Escape);
    CHECK(dialog.action() == D::ACT_NONE && !dialog.isVisible());
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("textdialogs_test");
  g_root = kit::scratch("textdialogs");

  {
    kit::DialogCloser boxes;
    testEncodings();
    testEmptyAndClear();
    testSaveFailures(boxes);
    testToolbar();
    testNotes();
    testNotesFrames();
    testToolbarAstray();
    testSaveTextAs(boxes);
    testSaveTextHalf(boxes);
    testOverwrite();
    testOverwriteNoLayout();
  }

  QDir(g_root).removeRecursively();
  return kit::finish("textdialogs_test");
}
