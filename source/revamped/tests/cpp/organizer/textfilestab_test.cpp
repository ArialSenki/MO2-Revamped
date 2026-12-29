// MO2 Revamped: tests for modinfodialogtextfiles.cpp (not shipped), the Text Files and INI Files
// tabs of the mod information window: which files they list, the file opened first, and the
// "save changes?" question that writes the user's file, keeps it or stays on it. Real files in
// the temp folder under the real text editor (texteditor.cpp); the settings are stand-ins
// (textfilestab_fakes.h) and the window's widgets come from fixtures\textfilestab.
// Build and run: coverage.ps1 -Only organizer -OnlyTests textfilestab_test
#include "modinfodialogtextfiles.h"

#include "texteditor.h"
#include <QPointer>
#include <QSortFilterProxyModel>

#include <Windows.h>
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "ui_modinfodialog.h"   // fixtures/textfilestab: only the widgets the tabs use

#include <QApplication>
#include <QDirIterator>
#include <QLineEdit>
#include <QListView>
#include <QSignalSpy>
#include <QSplitter>
#include <QVBoxLayout>

void setExceptionHandlers() {}

class ModInfo
{};
class OrganizerCore
{};
class PluginContainer
{};

// ---- the tab's base, as modinfodialogtab.cpp has it

ModInfoDialogTab::ModInfoDialogTab(ModInfoDialogTabContext cx)
    : ui(cx.ui), m_core(cx.core), m_plugin(cx.plugin), m_parent(cx.parent),
      m_origin(cx.origin), m_tabID(cx.id), m_hasData(false), m_firstActivation(true)
{}
void ModInfoDialogTab::activated() {}
void ModInfoDialogTab::update() {}
bool ModInfoDialogTab::feedFile(const QString&, const QString&)
{
  return false;
}
void ModInfoDialogTab::firstActivation() {}
void ModInfoDialogTab::setFocus() {}
void ModInfoDialogTab::selected() {}
bool ModInfoDialogTab::canClose()
{
  return true;
}
void ModInfoDialogTab::saveState(Settings&) {}
void ModInfoDialogTab::restoreState(const Settings&) {}
bool ModInfoDialogTab::deleteRequested()
{
  return false;
}
bool ModInfoDialogTab::canHandleSeparators() const
{
  return false;
}
bool ModInfoDialogTab::canHandleUnmanaged() const
{
  return false;
}
bool ModInfoDialogTab::usesOriginFiles() const
{
  return true;
}
void ModInfoDialogTab::setMod(ModInfoPtr mod, MOShared::FilesOrigin* origin)
{
  m_mod    = mod;
  m_origin = origin;
}
ModInfo& ModInfoDialogTab::mod() const
{
  return *m_mod;
}
MOShared::FilesOrigin* ModInfoDialogTab::origin() const
{
  return m_origin;
}
OrganizerCore& ModInfoDialogTab::core()
{
  return m_core;
}
PluginContainer& ModInfoDialogTab::plugin()
{
  return m_plugin;
}
QWidget* ModInfoDialogTab::parentWidget()
{
  return m_parent;
}
void ModInfoDialogTab::emitOriginModified()
{
  emit originModified(-1);
}
bool ModInfoDialogTab::hasData() const
{
  return m_hasData;
}
void ModInfoDialogTab::setHasData(bool b)
{
  if (m_hasData != b) {
    m_hasData = b;
    emit hasDataChanged();
  }
}

// the list model is the tab's own: asked directly for rows it hasn't got
#include "modinfodialogtextfiles.cpp"

namespace
{
QString g_root;

QString at(const QString& relative = {})
{
  return relative.isEmpty() ? g_root + "/mod" : g_root + "/mod/" + relative;
}

using N = QStringList;

struct Rig
{
  OrganizerCore core;
  PluginContainer plugins;
  std::unique_ptr<QWidget> window;
  Ui::ModInfoDialog ui;
  std::unique_ptr<TextFilesTab> text;
  std::unique_ptr<IniFilesTab> ini;

  explicit Rig(const QStringList& files)
  {
    QDir(at()).removeRecursively();
    QDir().mkpath(at());
    for (const QString& f : files) {
      kit::write(at(f), f.toUtf8());
    }

    window      = std::make_unique<QWidget>();
    auto* lay   = new QVBoxLayout(window.get());
    const auto make = [&](QListView*& list, QSplitter*& split, TextEditor*& editor,
                          QLineEdit*& filter) {
      filter = new QLineEdit(window.get());
      split  = new QSplitter(window.get());
      list   = new QListView(split);
      editor = new TextEditor(split);
      lay->addWidget(filter);
      lay->addWidget(split);
    };
    make(ui.textFileList, ui.tabTextSplitter, ui.textFileEditor, ui.textFileFilter);
    make(ui.iniFileList, ui.tabIniSplitter, ui.iniFileEditor, ui.iniFileFilter);
    window->resize(600, 500);

    text = std::make_unique<TextFilesTab>(ModInfoDialogTabContext(
        core, plugins, window.get(), &ui, ModInfoTabIDs::TextFiles, nullptr, nullptr));
    ini  = std::make_unique<IniFilesTab>(ModInfoDialogTabContext(
        core, plugins, window.get(), &ui, ModInfoTabIDs::IniFiles, nullptr, nullptr));
  }

  // what the window does for a mod: every file of the mod to each tab, then update()
  void feed()
  {
    text->clear();
    ini->clear();
    QDirIterator it(at(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const QString path = it.next();
      text->feedFile(at(), path);
      ini->feedFile(at(), path);
    }
    text->update();
    ini->update();
  }

  static QStringList rows(QListView* list)
  {
    QStringList result;
    for (int row = 0; row < list->model()->rowCount(); ++row) {
      result << list->model()->index(row, 0).data().toString();
    }
    return result;
  }

  QString opened(TextEditor* e) { return QFileInfo(e->filename()).fileName(); }

  void type(TextEditor* e, const QString& s)
  {
    e->moveCursor(QTextCursor::End);
    e->insertPlainText(s);
  }

  void pick(QListView* list, const QString& name)
  {
    for (int row = 0; row < list->model()->rowCount(); ++row) {
      const QModelIndex i = list->model()->index(row, 0);
      if (i.data().toString() == name) {
        list->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect);
        return;
      }
    }
    CHECK(false);
  }
};

void fresh()
{
  g_root = kit::scratch("textfilestab");
}

void testLists()
{
  fresh();
  Rig r({"b.txt", "a10.json", "a9.CFG", "log.log", "x.toml", "plugin.esp", "docs/ReadMe.txt",
         "Settings.ini", "meta.ini", "Skymeta.ini", "sub/meta.ini", "sub/other.INI"});
  QSignalSpy textData(r.text.get(), &ModInfoDialogTab::hasDataChanged);
  r.feed();

  // in natural order, numbers by value; the readme is opened first
  CHECK(Rig::rows(r.ui.textFileList) ==
        N({"a9.CFG", "a10.json", "b.txt", "docs/ReadMe.txt", "log.log", "x.toml"}));
  CHECK(r.opened(r.ui.textFileEditor) == "ReadMe.txt");
  CHECK(r.ui.textFileEditor->toPlainText() == "docs/ReadMe.txt");
  CHECK(r.text->hasData());
  CHECK(textData.size() == 1);

  // MO2's own meta.ini only, not one in a subfolder or a name that ends the same way
  CHECK(Rig::rows(r.ui.iniFileList) ==
        N({"Settings.ini", "Skymeta.ini", "sub/meta.ini", "sub/other.INI"}));
  CHECK(r.opened(r.ui.iniFileEditor) == "Settings.ini");

  // MO2's meta.ini whatever its case
  fresh();
  Rig upper({"Meta.ini", "a.ini"});
  upper.feed();
  CHECK(Rig::rows(upper.ui.iniFileList) == N{"a.ini"});

  // no files: nothing to show, the editor is off
  fresh();
  Rig none({"plugin.esp"});
  none.feed();
  CHECK(Rig::rows(none.ui.textFileList).isEmpty());
  CHECK(!none.text->hasData());
  CHECK(!none.ui.textFileEditor->isEnabled());

  // a huge log is listed but waits until it is picked
  fresh();
  Rig big(N{});
  kit::write(at("huge.log"), QByteArray(2 * 1024 * 1024 + 1, 'x'));
  kit::write(at("small.txt"), "small");
  big.feed();
  CHECK(big.opened(big.ui.textFileEditor) == "small.txt");
  fresh();
  Rig onlyBig(N{});
  kit::write(at("huge.log"), QByteArray(2 * 1024 * 1024 + 1, 'x'));
  onlyBig.feed();
  CHECK(Rig::rows(onlyBig.ui.textFileList) == N{"huge.log"});
  CHECK(onlyBig.ui.textFileEditor->filename().isEmpty());

  // the splitter's state goes to the settings
  Settings s;
  r.text->saveState(s);
  r.text->restoreState(s);
  CHECK(s.m_geometry.saved == N{"splitter"});
  CHECK(s.m_geometry.restored == N{"splitter"});
}

// unsaved changes: the user's file is only written on Yes
void testSaveQuestion()
{
  fresh();
  Rig r({"a.txt", "b.txt"});
  r.feed();
  CHECK(r.opened(r.ui.textFileEditor) == "a.txt");

  // nothing changed: no question
  {
    kit::DialogCloser boxes;
    CHECK(r.text->canClose());
    CHECK(boxes.texts.empty());
  }

  r.type(r.ui.textFileEditor, " changed");
  CHECK(r.ui.textFileEditor->dirty());
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Cancel};
    CHECK(!r.text->canClose());
    CHECK(boxes.texts.size() == 1);
    CHECK(!boxes.texts.empty() && boxes.texts[0].contains("Save changes to"));
    CHECK(kit::read(at("a.txt")) == "a.txt");
  }

  // Cancel while another file is picked: the old one stays the current one
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Cancel};
    r.pick(r.ui.textFileList, "b.txt");
    QApplication::processEvents();
    QApplication::processEvents();
    CHECK(boxes.texts.size() == 1);
    CHECK(r.opened(r.ui.textFileEditor) == "a.txt");
    CHECK(r.ui.textFileList->currentIndex().data().toString() == "a.txt");
    CHECK(r.ui.textFileEditor->dirty());
  }

  // No: the file is left as it was and the other one opens
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::No};
    r.pick(r.ui.textFileList, "b.txt");
    CHECK(boxes.texts.size() == 1);
    CHECK(kit::read(at("a.txt")) == "a.txt");
    CHECK(r.opened(r.ui.textFileEditor) == "b.txt");
  }

  // Yes: written
  r.type(r.ui.textFileEditor, " saved");
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    CHECK(r.text->canClose());
    CHECK(kit::read(at("b.txt")) == "b.txt saved");
    CHECK(!r.ui.textFileEditor->dirty());
  }

  // the file was removed meanwhile: the question says so, Yes makes it again
  r.type(r.ui.textFileEditor, " again");
  QFile::remove(at("b.txt"));
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    CHECK(r.text->canClose());
    CHECK(!boxes.texts.empty() && boxes.texts[0].contains("no longer exists"));
    CHECK(kit::read(at("b.txt")) == "b.txt saved again");
  }

  // clearing empties the list and turns the editor off
  r.text->clear();
  CHECK(Rig::rows(r.ui.textFileList).isEmpty());
  CHECK(!r.ui.textFileEditor->isEnabled());
  CHECK(!r.text->hasData());
}

void testFilterWhileEditing()
{
  fresh();
  Rig r({"a.ini", "b.ini", "a.txt", "b.txt"});
  r.feed();

  const auto exercise = [&](TextEditor* editor, QLineEdit* filter, QListView* list,
                            QString from, QString to) {
    CHECK(r.opened(editor) == from);
    r.type(editor, " pending");
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Cancel, QMessageBox::Cancel};

    // Hiding the open row must not prompt to replace the buffer.
    filter->setText(to);
    QApplication::processEvents();
    CHECK(boxes.texts.empty());
    CHECK(list->model()->rowCount() == 1);
    CHECK(!list->currentIndex().isValid());
    CHECK(list->selectionModel()->selectedIndexes().isEmpty());
    CHECK(r.opened(editor) == from);
    CHECK(editor->dirty());

    // The remaining search result must be selectable. Cancel leaves it
    // unselected so the user can click the same result again.
    r.pick(list, to);
    QApplication::processEvents();
    CHECK(boxes.texts.size() == 1);
    CHECK(!list->currentIndex().isValid());
    CHECK(list->selectionModel()->selectedIndexes().isEmpty());
    CHECK(editor->dirty());
    CHECK(kit::read(at(from)) == from.toUtf8());

    filter->clear();
    QApplication::processEvents();
    CHECK(list->currentIndex().data().toString() == from);
    CHECK(editor->toPlainText() == from + " pending");
    editor->undo();
    CHECK(editor->toPlainText() == from);
    CHECK(!editor->dirty());
  };
  exercise(r.ui.iniFileEditor, r.ui.iniFileFilter, r.ui.iniFileList, "a.ini", "b.ini");
  exercise(r.ui.textFileEditor, r.ui.textFileFilter, r.ui.textFileList, "a.txt", "b.txt");

  QPointer<QAbstractItemModel> proxy = r.ui.textFileList->model();
  auto* filter = qobject_cast<QSortFilterProxyModel*>(proxy.data());
  CHECK(filter != nullptr);
  if (filter) {
    QPointer<QAbstractItemModel> files = filter->sourceModel();
    r.text.reset();
    CHECK(proxy.isNull());
    CHECK(files.isNull());
  }
}

// the list answers for rows it hasn't got, and a save that fails keeps the window open
void testOddRows()
{
  fresh();
  Rig r({"a.txt"});
  r.feed();
  auto* proxy = qobject_cast<QSortFilterProxyModel*>(r.ui.textFileList->model());
  auto* files = proxy ? dynamic_cast<FileListModel*>(proxy->sourceModel()) : nullptr;
  CHECK(files != nullptr);
  if (files != nullptr) {
    const QModelIndex first = files->index(0, 0);
    CHECK(!files->parent(first).isValid());
    CHECK(files->rowCount(first) == 0 && files->rowCount() == 1);
    for (const int row : {-1, 99}) {
      const QModelIndex none = files->index(row, 0);
      CHECK(!files->data(none, Qt::DisplayRole).isValid());
      CHECK(files->fullPath(none).isEmpty());
    }
    CHECK(files->fullPath(first).endsWith("a.txt"));
  }

  r.type(r.ui.textFileEditor, " changed");
  const HANDLE h = ::CreateFileW(
      QDir::toNativeSeparators(at("a.txt")).toStdWString().c_str(), GENERIC_READ,
      FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes, QMessageBox::Ok};
    CHECK(!r.text->canClose());
    CHECK(boxes.texts.size() == 2);
  }
  ::CloseHandle(h);
  CHECK(kit::read(at("a.txt")) == "a.txt");
  CHECK(r.ui.textFileEditor->dirty());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("textfilestab_test");

  testLists();
  testSaveQuestion();
  testFilterWhileEditing();
  testOddRows();

  return kit::finish("textfilestab_test");
}
