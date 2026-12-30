// MO2 Revamped: tests for the Optional Plugins, Categories and Notes tabs of the mod
// information window (modinfodialogesps.cpp, modinfodialogcategories.cpp and
// modinfodialogtab.cpp) (not shipped): which plugins of a mod go in which list, moving them in
// and out of the mod's folder on real files, the names asked for, the categories checked and
// the primary one, and the comments, notes and color. The real categories and text editor; the
// settings are a stand-in (modinfotabs_fakes.h) and the mod is made here.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modinfotabs_test
#include "categories.h"
#include "modinfodialogcategories.h"
#include "modinfodialogtab.h"

// the tab's two lists are swapped, to reach what its buttons never ask of a row
#define private public
#include "modinfodialogesps.h"
#undef private
#include "modinfodialogtab.h"
#include "ui_modinfodialog.h"

#include "test_modinfo.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <QTranslator>
#include <QApplication>
#include <QColorDialog>

#include "colorseam.h"

#include <sddl.h>
#include <QFocusEvent>
#include <QLabel>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>
#include <QVBoxLayout>

#include <deque>

void setExceptionHandlers() {}

namespace
{
QString g_root;

class TabMod : public TestMod
{
public:
  using TestMod::TestMod;
  QStringList primaryCalls;
  QStringList notesCalls;

  void setColor(QColor color) override { m_color = color; }
  void setNotes(const QString& notes) override
  {
    notesCalls << notes;
    m_notes = notes;
  }
  void setPrimaryCategory(int id) override
  {
    primaryCalls << QString::number(id);
    m_PrimaryCategory = id;
  }
  int primaryCategory() const override { return m_PrimaryCategory; }
};

struct Rig
{
  Settings settings;
  std::unique_ptr<QWidget> window;
  Ui::ModInfoDialog ui;
  QSharedPointer<TabMod> mod;

  Rig()
  {
    window    = std::make_unique<QWidget>();
    auto* lay = new QVBoxLayout(window.get());
    const auto add = [&](auto*& w, const char* name) {
      using T = std::remove_pointer_t<std::remove_reference_t<decltype(w)>>;
      w       = new T(window.get());
      w->setObjectName(name);
      lay->addWidget(w);
    };
    add(ui.ESPsSplitter, "ESPsSplitter");
    add(ui.inactiveESPList, "inactiveESPList");
    add(ui.activeESPList, "activeESPList");
    add(ui.activateESP, "activateESP");
    add(ui.deactivateESP, "deactivateESP");
    add(ui.categories, "categories");
    add(ui.primaryCategories, "primaryCategories");
    add(ui.comments, "comments");
    add(ui.setColorButton, "setColorButton");
    add(ui.resetColorButton, "resetColorButton");
    add(ui.notes, "notes");
    window->resize(500, 900);
    window->show();
    mod = QSharedPointer<TabMod>(new TabMod("Shown"));
  }

  ModInfoDialogTabContext context(ModInfoTabIDs id)
  {
    // the tabs under test use neither the core nor the plugins
    alignas(16) static char none[64];
    return ModInfoDialogTabContext(TestMod::core(),
                                   reinterpret_cast<PluginContainer&>(none),
                                   window.get(), &ui, id, mod, nullptr);
  }
};

// answers the "a file with that name exists" question; "<cancel>" cancels it
class Names : public QObject
{
public:
  std::deque<QString> answers;
  QStringList proposed, errors;

  Names()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      QWidget* w = QApplication::activeModalWidget();
      if (auto* input = qobject_cast<QInputDialog*>(w)) {
        proposed << input->textValue();
        const QString answer = answers.empty() ? "<cancel>" : answers.front();
        if (!answers.empty()) {
          answers.pop_front();
        }
        if (answer == "<cancel>") {
          input->reject();
        } else {
          input->setTextValue(answer);
          input->accept();
        }
      } else if (auto* box = qobject_cast<QMessageBox*>(w)) {
        errors << box->text();
        box->accept();
      }
    });
    m_timer.start();
  }

private:
  QTimer m_timer;
};

QStringList rows(QListView* list)
{
  QStringList result;
  for (int i = 0; i < list->model()->rowCount(); ++i) {
    result << list->model()->index(i, 0).data().toString();
  }
  return result;
}

void select(QListView* list, const QString& name)
{
  list->setCurrentIndex({});
  for (int i = 0; i < list->model()->rowCount(); ++i) {
    if (list->model()->index(i, 0).data().toString() == name) {
      list->setCurrentIndex(list->model()->index(i, 0));
    }
  }
}

QString current(QListView* list)
{
  return list->currentIndex().isValid() ? list->currentIndex().data().toString()
                                        : QString();
}

bool emptyShown(QListView* list)
{
  auto* label = list->viewport()->findChild<QLabel*>("modInfoEmptyListState");
  return label != nullptr && label->isVisible();
}

// ---- the Optional Plugins tab

struct Esps : Rig
{
  QString root;
  std::unique_ptr<ESPsTab> tab;
  std::unique_ptr<QSignalSpy> modified, data;

  explicit Esps(const QString& name, const QStringList& files)
  {
    root     = kit::scratch("modinfotabs-" + name);
    tab      = std::make_unique<ESPsTab>(context(ModInfoTabIDs::Esps));
    modified = std::make_unique<QSignalSpy>(tab.get(), &ModInfoDialogTab::originModified);
    data = std::make_unique<QSignalSpy>(tab.get(), &ModInfoDialogTab::hasDataChanged);
    QStringList fed;
    for (const QString& f : files) {
      kit::write(root + "/" + f, f.toUtf8());
      tab->feedFile(root, root + "/" + f);
    }
    tab->update();
  }
  bool exists(const QString& f) const { return QFile::exists(root + "/" + f); }
  QByteArray content(const QString& f) const { return kit::read(root + "/" + f); }
};

void espLists()
{
  Esps r("lists", {"b10.esp", "b9.ESM", "a.esl", "optional/z.esp", "optional/c.esm",
                   "other/deep/d.esp"});
  // only plugins are taken
  CHECK(!r.tab->feedFile(r.root, r.root + "/readme.txt"));
  CHECK(!r.tab->feedFile(r.root, r.root + "/x.esp.bak"));
  // at the mod's root: active; in a folder: optional; both in natural order
  CHECK(rows(r.ui.activeESPList) == (QStringList{"a.esl", "b9.ESM", "b10.esp"}));
  CHECK(rows(r.ui.inactiveESPList) == (QStringList{"c.esm", "d.esp", "z.esp"}));
  CHECK(r.tab->hasData());
  CHECK(r.data->count() == 1);
  CHECK(!emptyShown(r.ui.activeESPList) && !emptyShown(r.ui.inactiveESPList));
  // only the name has a value
  const QModelIndex first = r.ui.activeESPList->model()->index(0, 0);
  CHECK(!first.data(Qt::ToolTipRole).isValid());
  CHECK(!first.parent().isValid() && r.ui.activeESPList->model()->columnCount() == 1);
  // rows that aren't there can't be removed; too many removes to the end
  auto* model = r.ui.activeESPList->model();
  CHECK(!model->removeRows(-1, 1));
  CHECK(!model->removeRows(3, 1));
  CHECK(!model->removeRows(0, 0));
  CHECK(model->removeRows(1, 99));
  CHECK(rows(r.ui.activeESPList) == QStringList{"a.esl"});
  CHECK(!model->data(model->index(-1, 0), Qt::DisplayRole).isValid());
  CHECK(!model->data(model->index(7, 0), Qt::DisplayRole).isValid());

  r.tab->clear();
  CHECK(rows(r.ui.activeESPList).isEmpty() && rows(r.ui.inactiveESPList).isEmpty());
  CHECK(!r.tab->hasData());
  CHECK(emptyShown(r.ui.activeESPList) && emptyShown(r.ui.inactiveESPList));
  // the notice follows the list's size
  r.ui.activeESPList->resize(300, 123);
  QCoreApplication::processEvents();
  auto* label =
      r.ui.activeESPList->viewport()->findChild<QLabel*>("modInfoEmptyListState");
  CHECK(label->geometry() == r.ui.activeESPList->viewport()->rect());

  // the splitter's place is kept
  r.tab->saveState(r.settings);
  r.tab->restoreState(r.settings);
  CHECK(r.settings.m_geometry.saved == QStringList{"ESPsSplitter"});
  CHECK(r.settings.m_geometry.restored == QStringList{"ESPsSplitter"});
}

void espActivate()
{
  Esps r("activate", {"optional/b.esp", "optional/c.esp"});
  CHECK(r.tab->hasData());
  CHECK(emptyShown(r.ui.activeESPList));
  // nothing selected: nothing happens
  r.ui.activateESP->click();
  r.ui.deactivateESP->click();
  CHECK(r.modified->count() == 0 && r.exists("optional/b.esp"));

  select(r.ui.inactiveESPList, "b.esp");
  r.ui.activateESP->click();
  CHECK(r.exists("b.esp") && !r.exists("optional/b.esp"));
  CHECK(r.content("b.esp") == "optional/b.esp");
  CHECK(rows(r.ui.activeESPList) == QStringList{"b.esp"});
  CHECK(rows(r.ui.inactiveESPList) == QStringList{"c.esp"});
  CHECK(!emptyShown(r.ui.activeESPList));
  // the next one is selected, and the conflicts and plugin list are told
  CHECK(current(r.ui.inactiveESPList) == "c.esp");
  CHECK(r.modified->count() == 1 && r.modified->last()[0].toInt() == -1);

  // and back where it came from
  select(r.ui.activeESPList, "b.esp");
  r.ui.deactivateESP->click();
  CHECK(r.exists("optional/b.esp") && !r.exists("b.esp"));
  CHECK(rows(r.ui.activeESPList).isEmpty());
  CHECK(rows(r.ui.inactiveESPList) == (QStringList{"c.esp", "b.esp"}));
  CHECK(emptyShown(r.ui.activeESPList));
  CHECK(r.modified->count() == 2);

  // the last row selected stays on the last one
  select(r.ui.inactiveESPList, "b.esp");
  r.ui.activateESP->click();
  CHECK(current(r.ui.inactiveESPList) == "c.esp");
  select(r.ui.inactiveESPList, "c.esp");
  r.ui.activateESP->click();
  CHECK(current(r.ui.inactiveESPList).isEmpty());
  CHECK(emptyShown(r.ui.inactiveESPList));
}

// the dialog fills the tab again after each move: the folder is still known
void espBackToItsFolder()
{
  Esps r("itsfolder", {"extras/x.esp"});
  const auto refill = [&](const QString& file) {
    r.tab->clear();
    r.tab->feedFile(r.root, r.root + "/" + file);
    r.tab->update();
  };
  const auto thereAndBack = [&](const QString& from, const std::function<void()>& meanwhile) {
    select(r.ui.inactiveESPList, "x.esp");
    r.ui.activateESP->click();
    CHECK(r.exists("x.esp") && !r.exists(from));
    refill("x.esp");
    meanwhile();
    select(r.ui.activeESPList, "x.esp");
    r.ui.deactivateESP->click();
    CHECK(!r.exists("x.esp"));
  };
  thereAndBack("extras/x.esp", [] {});
  CHECK(r.content("extras/x.esp") == "extras/x.esp" && !r.exists("optional/x.esp"));
  // another one took its place there: to "optional"
  refill("extras/x.esp");
  thereAndBack("extras/x.esp", [&] {
    kit::write(r.root + "/extras/x.esp", "other");
  });
  CHECK(r.content("extras/x.esp") == "other");
  CHECK(r.content("optional/x.esp") == "extras/x.esp");
  // its folder is gone: to "optional" too
  QFile::remove(r.root + "/optional/x.esp");
  refill("extras/x.esp");
  thereAndBack("extras/x.esp", [&] {
    QDir(r.root).rmdir("extras");
  });
  CHECK(r.content("optional/x.esp") == "other" && !r.exists("extras"));
}

void espNameTaken()
{
  Esps r("taken", {"a.esp", "optional/a.esp"});
  Names names;
  // cancelled: both stay
  select(r.ui.inactiveESPList, "a.esp");
  names.answers = {"<cancel>"};
  r.ui.activateESP->click();
  CHECK(names.proposed == QStringList{"a.esp"});
  CHECK(r.content("a.esp") == "a.esp" && r.content("optional/a.esp") == "optional/a.esp");
  CHECK(r.modified->count() == 0);
  // a path, "..", "." and nothing are no names: asked again, nothing leaves the mod
  names.proposed.clear();
  names.answers = {"../out.esp", "sub\\x.esp", "sub/x.esp", "..", ".", "   ",
                   "<cancel>"};
  r.ui.activateESP->click();
  CHECK(names.proposed.size() == 7);
  CHECK(names.proposed.count("a.esp") == 7);
  CHECK(r.exists("optional/a.esp") && !r.exists("../out.esp"));
  // a new name: renamed on the way
  names.answers = {"  a2.esp "};
  r.ui.activateESP->click();
  CHECK(r.content("a2.esp") == "optional/a.esp" && !r.exists("optional/a.esp"));
  CHECK(r.content("a.esp") == "a.esp");
  CHECK(rows(r.ui.activeESPList) == (QStringList{"a.esp", "a2.esp"}));
  CHECK(r.modified->count() == 1);
  // and back to its folder under its new name
  select(r.ui.activeESPList, "a2.esp");
  r.ui.deactivateESP->click();
  CHECK(r.content("optional/a2.esp") == "optional/a.esp" && !r.exists("a2.esp"));
  CHECK(names.errors.isEmpty());
}

void espDeactivate()
{
  Esps r("deactivate", {"m.esp", "n.esp"});
  Names names;
  // an active plugin goes to "optional", made if need be
  select(r.ui.activeESPList, "m.esp");
  r.ui.deactivateESP->click();
  CHECK(r.content("optional/m.esp") == "m.esp" && !r.exists("m.esp"));
  CHECK(rows(r.ui.inactiveESPList) == QStringList{"m.esp"});
  CHECK(current(r.ui.activeESPList) == "n.esp");
  CHECK(r.modified->count() == 1);
  // a file that is gone can't be moved: said, and the lists stay
  QFile::remove(r.root + "/n.esp");
  r.ui.deactivateESP->click();
  CHECK(names.errors == QStringList{"Failed to move file"});
  CHECK(rows(r.ui.activeESPList) == QStringList{"n.esp"});
  CHECK(r.modified->count() == 1);
  QFile::remove(r.root + "/optional/m.esp");
  select(r.ui.inactiveESPList, "m.esp");
  r.ui.activateESP->click();
  CHECK(names.errors.size() == 2);
  CHECK(rows(r.ui.inactiveESPList) == QStringList{"m.esp"});
  CHECK(r.modified->count() == 1);

  // a file called "optional" is in the folder's place
  Esps q("nofolder", {"m.esp", "optional"});
  select(q.ui.activeESPList, "m.esp");
  q.ui.deactivateESP->click();
  // it exists, so the move into it fails
  CHECK(names.errors.size() == 3 && names.errors.last() == "Failed to move file");
  CHECK(q.exists("m.esp") && rows(q.ui.activeESPList) == QStringList{"m.esp"});
}

// ---- the Categories tab

QTreeWidgetItem* item(QTreeWidget* tree, const QString& name)
{
  const auto found = tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
  return found.isEmpty() ? nullptr : found.first();
}

QStringList combo(QComboBox* box)
{
  QStringList result;
  for (int i = 0; i < box->count(); ++i) {
    result << box->itemText(i);
  }
  return result;
}

// answers one message, as a loaded translation does
class OneWord : public QTranslator
{
public:
  OneWord(const char* context, const char* source, const QString& word)
      : m_context(context), m_source(source), m_word(word)
  {
    QCoreApplication::installTranslator(this);
  }
  ~OneWord() override { QCoreApplication::removeTranslator(this); }
  bool isEmpty() const override { return false; }
  QString translate(const char* context, const char* source, const char*,
                    int) const override
  {
    return qstrcmp(context, m_context) == 0 && qstrcmp(source, m_source) == 0
               ? m_word
               : QString();
  }

private:
  const char* m_context;
  const char* m_source;
  QString m_word;
};

// rows that aren't there, rows already where they should go, and a mod that can't take
// the "optional" folder
void espOdd()
{
  Esps r("odd", {"m.esp", "optional/o.esp"});
  Names names;
  auto* active   = r.ui.activeESPList;
  auto* inactive = r.ui.inactiveESPList;
  // a row past the end
  active->setCurrentIndex(active->model()->index(99, 0));
  inactive->setCurrentIndex(inactive->model()->index(99, 0));
  r.ui.activateESP->click();
  r.ui.deactivateESP->click();
  CHECK(r.exists("m.esp") && r.exists("optional/o.esp"));
  CHECK(r.modified->count() == 0);

  // asked to activate an active plugin, or to deactivate an optional one: logged
  select(active, "m.esp");
  select(inactive, "o.esp");
  std::swap(r.tab->m_activeModel, r.tab->m_inactiveModel);
  // the buttons now look the row up in the other list's model
  kit::logLines().clear();
  r.ui.activateESP->click();
  CHECK(kit::logHas("item is already active"));
  r.ui.deactivateESP->click();
  CHECK(kit::logHas("item is already inactive"));
  std::swap(r.tab->m_activeModel, r.tab->m_inactiveModel);
  CHECK(r.exists("m.esp") && r.exists("optional/o.esp"));
  CHECK(r.modified->count() == 0);

  // no right to make folders in the mod: told, the plugin stays
  Esps q("nomkdir", {"m.esp"});
  const std::wstring folder = QDir::toNativeSeparators(q.root).toStdWString();
  const auto rights         = [&](const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    CHECK(::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1,
                                                                &sd, nullptr));
    CHECK(::SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, sd));
    ::LocalFree(sd);
  };
  rights(L"D:P(D;;0x4;;;WD)(A;OICI;FA;;;WD)");
  select(q.ui.activeESPList, "m.esp");
  q.ui.deactivateESP->click();
  rights(L"D:P(A;OICI;FA;;;WD)");
  CHECK(!names.errors.isEmpty() &&
        names.errors.last() == "Failed to create directory \"optional\"");
  CHECK(q.exists("m.esp") && !q.exists("optional"));
  CHECK(q.modified->count() == 0);
}

void categories()
{
  kit::write(g_root + "/categories.dat", "4|Weapons||0\n1|Armour||0\n2|Heavy||1\n"
                                         "3|Plate||2\n");
  // without this file the default categories are added on top
  kit::write(g_root + "/nexuscatmap.dat", "");
  CategoryFactory::instance().reset();
  CategoryFactory::instance().loadCategories();
  Rig r;
  CategoriesTab tab(r.context(ModInfoTabIDs::Categories));
  tab.setMod(r.mod, nullptr);
  CHECK(tab.canHandleSeparators() && !tab.usesOriginFiles());
  CHECK(tab.tabID() == ModInfoTabIDs::Categories);
  QSignalSpy data(&tab, &ModInfoDialogTab::hasDataChanged);

  // Only the "None" indicator is checked. It is never assigned to the mod.
  tab.update();
  QTreeWidget* tree = r.ui.categories;
  // from A to Z after "None", whatever the order of the file
  CHECK(tree->topLevelItemCount() == 3);
  CHECK(tree->topLevelItem(0)->text(0) == "None" && tree->topLevelItem(1)->text(0) == "Armour" &&
        tree->topLevelItem(2)->text(0) == "Weapons");
  CHECK(item(tree, "Armour") && item(tree, "Heavy") && item(tree, "Plate"));
  CHECK(item(tree, "Heavy")->parent() == item(tree, "Armour"));
  CHECK(item(tree, "Plate")->parent() == item(tree, "Heavy"));
  CHECK(item(tree, "Weapons")->parent() == nullptr);
  CHECK(item(tree, "Armour")->checkState(0) == Qt::Unchecked);
  CHECK(item(tree, "None")->checkState(0) == Qt::Checked);
  item(tree, "None")->setCheckState(0, Qt::Unchecked);
  CHECK(item(tree, "None")->checkState(0) == Qt::Checked);
  CHECK(r.mod->cats().empty() && r.mod->primaryCategory() == -1);
  CHECK(r.ui.primaryCategories->count() == 0 && !tab.hasData());
  CHECK(r.mod->primaryCalls.isEmpty() && r.mod->m_categoryCalls.empty());

  // checking a child checks its parents, saves all and picks a primary
  item(tree, "Plate")->setCheckState(0, Qt::Checked);
  CHECK(item(tree, "None")->checkState(0) == Qt::Unchecked);
  CHECK(item(tree, "Heavy")->checkState(0) == Qt::Checked);
  CHECK(item(tree, "Armour")->checkState(0) == Qt::Checked);
  CHECK(r.mod->cats() == (std::set<int>{1, 2, 3}));
  CHECK(combo(r.ui.primaryCategories) == (QStringList{"Armour", "Heavy", "Plate"}));
  CHECK(r.mod->primaryCategory() == 1 && tab.hasData() && data.count() == 1);
  item(tree, "Weapons")->setCheckState(0, Qt::Checked);
  CHECK(r.mod->cats() == (std::set<int>{1, 2, 3, 4}));
  // the primary stays
  CHECK(r.mod->primaryCategory() == 1);
  r.ui.primaryCategories->setCurrentIndex(3);
  CHECK(r.mod->primaryCategory() == 4);
  // unchecking the primary: the first shown takes its place
  item(tree, "Weapons")->setCheckState(0, Qt::Unchecked);
  CHECK(r.mod->primaryCategory() == 1);
  CHECK(r.mod->cats() == (std::set<int>{1, 2, 3}));

  // only looking at a mod with a primary changes nothing
  r.mod->setPrimaryCategory(3);
  r.mod->primaryCalls.clear();
  r.mod->m_categoryCalls.clear();
  tab.update();
  CHECK(r.ui.primaryCategories->currentText() == "Plate");
  CHECK(r.mod->primaryCalls.isEmpty() && r.mod->m_categoryCalls.empty());
  CHECK(item(r.ui.categories, "Plate")->checkState(0) == Qt::Checked);
  CHECK(item(r.ui.categories, "Weapons")->checkState(0) == Qt::Unchecked);

  // Nexus can assign Plate on its own, without its two ancestors.
  r.mod->cats() = {3};
  tab.update();
  CHECK(item(tree, "Armour")->isExpanded() && item(tree, "Heavy")->isExpanded());
  CHECK(item(tree, "Armour")->checkState(0) == Qt::Unchecked);
  CHECK(item(tree, "Heavy")->checkState(0) == Qt::Unchecked);
  CHECK(r.ui.primaryCategories->currentData().toInt() == 3 && tab.hasData());
  CHECK(r.mod->primaryCalls.isEmpty() && r.mod->m_categoryCalls.empty());

  // A second, top-level category must not replace the nested primary on open.
  r.mod->cats().insert(4);
  tab.update();
  CHECK(combo(r.ui.primaryCategories) == (QStringList{"Plate", "Weapons"}));
  CHECK(r.ui.primaryCategories->currentData().toInt() == 3);
  CHECK(r.mod->primaryCategory() == 3);
  CHECK(r.mod->primaryCalls.isEmpty() && r.mod->m_categoryCalls.empty());
  item(tree, "Plate")->setCheckState(0, Qt::Unchecked);
  CHECK(r.mod->cats() == std::set<int>{4} && r.mod->primaryCategory() == 4);

  // An imported middle category might be assigned without its own parent.
  // A subsequent manual check still selects every ancestor and keeps the primary.
  r.mod->cats() = {2};
  r.mod->setPrimaryCategory(2);
  tab.update();
  CHECK(item(tree, "Heavy")->checkState(0) == Qt::Checked);
  CHECK(item(tree, "Armour")->checkState(0) == Qt::Unchecked);
  r.mod->m_categoryCalls.clear();
  item(tree, "Plate")->setCheckState(0, Qt::Checked);
  CHECK(item(tree, "Armour")->checkState(0) == Qt::Checked);
  CHECK(r.mod->cats() == (std::set<int>{1, 2, 3}));
  CHECK(r.mod->primaryCategory() == 2 && r.ui.primaryCategories->currentData().toInt() == 2);
  CHECK(r.mod->m_categoryCalls.size() == 2);

  // "None" clears all levels, never persists ID 0, and stays empty on reopen.
  r.mod->m_categoryCalls.clear();
  item(tree, "None")->setCheckState(0, Qt::Checked);
  CHECK(r.mod->cats().empty() && r.mod->primaryCategory() == -1);
  CHECK(r.ui.primaryCategories->count() == 0 && !tab.hasData());
  CHECK(r.mod->m_categoryCalls.size() == 3);
  for (const auto& [id, active] : r.mod->m_categoryCalls) {
    CHECK(id > 0 && !active);
  }
  r.mod->primaryCalls.clear();
  r.mod->m_categoryCalls.clear();
  tab.update();
  CHECK(item(tree, "None")->checkState(0) == Qt::Checked);
  CHECK(r.mod->primaryCalls.isEmpty() && r.mod->m_categoryCalls.empty());
  item(tree, "Weapons")->setCheckState(0, Qt::Checked);
  CHECK(r.ui.primaryCategories->count() == 1 && r.mod->primaryCategory() == 4);
  item(tree, "Weapons")->setCheckState(0, Qt::Unchecked);
  CHECK(r.mod->cats().empty() && r.mod->primaryCategory() == -1);
  CHECK(item(tree, "None")->checkState(0) == Qt::Checked && !tab.hasData());
  item(tree, "Weapons")->setCheckState(0, Qt::Checked);

  // The categories list can still contain a reference to a removed parent.
  kit::write(g_root + "/categories.dat", "4|Weapons||99\n");
  CategoryFactory::instance().loadCategories();
  tab.update();
  CHECK(item(tree, "Weapons") && !item(tree, "Weapons")->parent());
  CHECK(r.ui.primaryCategories->currentData().toInt() == 4 && tab.hasData());

  tab.clear();
  CHECK(r.ui.categories->topLevelItemCount() == 0 &&
        r.ui.primaryCategories->count() == 0 && !tab.hasData());

  // "None" is shown in the interface's language, with the id the mod keeps
  {
    OneWord spanish("CategoryFactory", "None", "Ninguna");
    tab.update();
    CHECK(item(tree, "Ninguna") && !item(tree, "None"));
    CHECK(item(tree, "Ninguna") && item(tree, "Ninguna")->data(0, Qt::UserRole) == 0);
    tab.clear();
  }
}

// ---- the Notes tab, and what every tab shares

class Probe : public ModInfoDialogTab
{
public:
  int firsts = 0, selections = 0;
  explicit Probe(ModInfoDialogTabContext cx) : ModInfoDialogTab(std::move(cx)) {}
  void clear() override {}
  void firstActivation() override { ++firsts; }
  void selected() override { ++selections; }
  void say()
  {
    setFocus();
    emitModOpen("Other");
    emitOriginModified();
  }
  QWidget* shownIn() { return parentWidget(); }
};

class Plain : public ModInfoDialogTab
{
public:
  explicit Plain(ModInfoDialogTabContext cx) : ModInfoDialogTab(std::move(cx)) {}
  void clear() override {}
};

void common()
{
  Rig r;
  Probe probe(r.context(ModInfoTabIDs::Notes));
  probe.setMod(r.mod, nullptr);
  probe.activated();
  probe.activated();
  CHECK(probe.firsts == 1 && probe.selections == 2);
  probe.resetFirstActivation();
  probe.activated();
  CHECK(probe.firsts == 2 && probe.selections == 3);
  QSignalSpy focus(&probe, &ModInfoDialogTab::wantsFocus);
  QSignalSpy open(&probe, &ModInfoDialogTab::modOpen);
  QSignalSpy origin(&probe, &ModInfoDialogTab::originModified);
  probe.say();
  CHECK(focus.count() == 1 && open.count() == 1 && open[0][0].toString() == "Other");
  CHECK(origin.count() == 1 && origin[0][0].toInt() == -1);
  CHECK(probe.shownIn() == r.window.get() && probe.origin() == nullptr);
  CHECK(probe.modPtr() == ModInfoPtr(r.mod));

  // what a tab does when it says nothing else
  Plain plain(r.context(ModInfoTabIDs::Filetree));
  plain.update();
  plain.activated();
  CHECK(!plain.feedFile("a", "b"));
  CHECK(plain.canClose() && !plain.deleteRequested());
  CHECK(!plain.canHandleSeparators() && !plain.canHandleUnmanaged());
  CHECK(plain.usesOriginFiles() && !plain.hasData());
  plain.saveState(r.settings);
  plain.restoreState(r.settings);
  CHECK(r.settings.m_geometry.saved.isEmpty() &&
        r.settings.m_geometry.restored.isEmpty());
}

void notes()
{
  Rig r;
  r.mod->m_comments = "first comment";
  r.mod->m_notes    = "<b>bold</b> note";
  r.mod->m_color    = QColor(250, 250, 210);
  NotesTab tab(r.context(ModInfoTabIDs::Notes));
  tab.setMod(r.mod, nullptr);
  CHECK(tab.canHandleSeparators() && !tab.usesOriginFiles());
  tab.update();
  CHECK(r.ui.comments->text() == "first comment");
  CHECK(r.ui.notes->toPlainText() == "bold note");
  CHECK(r.ui.comments->palette().color(QPalette::Base) == QColor(250, 250, 210));
  CHECK(r.ui.comments->palette().color(QPalette::Text) == QColor(Qt::black));
  CHECK(tab.hasData());

  // the color goes, the comments' box is the theme's again
  r.ui.resetColorButton->click();
  CHECK(!r.mod->color().isValid());
  CHECK(r.ui.comments->palette().color(QPalette::Base) ==
        QPalette().color(QPalette::Base));
  CHECK(tab.hasData());

  r.ui.comments->setText("changed");
  emit r.ui.comments->editingFinished();
  CHECK(r.mod->comments() == "changed");
  // leaving the notes untouched saves nothing
  const int saved = r.mod->notesCalls.size();
  QFocusEvent out(QEvent::FocusOut);
  QApplication::sendEvent(r.ui.notes, &out);
  CHECK(r.mod->notesCalls.size() == saved);
  r.ui.notes->selectAll();
  r.ui.notes->insertPlainText("typed");
  QApplication::sendEvent(r.ui.notes, &out);
  CHECK(!r.mod->notesCalls.isEmpty() && r.mod->notes().contains("typed") &&
        r.mod->notes().contains("<html"));
  // Leaving the editor twice saves only once. Undo after switching tabs
  // restores the note in the mod, and redo also survives the next switch.
  QApplication::sendEvent(r.ui.notes, &out);
  CHECK(r.mod->notesCalls.size() == saved + 1);
  r.ui.notes->undo();
  CHECK(r.ui.notes->toPlainText() == "bold note");
  QApplication::sendEvent(r.ui.notes, &out);
  CHECK(r.mod->notes() == r.ui.notes->toHtml());
  CHECK(r.mod->notesCalls.size() == saved + 2);
  r.ui.notes->redo();
  QApplication::sendEvent(r.ui.notes, &out);
  CHECK(r.mod->notes().contains("typed"));
  CHECK(r.mod->notesCalls.size() == saved + 3);
  // emptied notes are saved as nothing, not as an empty page
  r.ui.notes->clear();
  emit r.ui.notes->editingFinished();
  CHECK(r.mod->notes().isEmpty() && r.mod->notesCalls.last().isEmpty());
  CHECK(tab.hasData());
  r.ui.comments->clear();
  emit r.ui.comments->editingFinished();
  CHECK(!tab.hasData());

  // the color window: cancelled, nothing; accepted, that color
  QColor offered;
  bool accept = false;
  bool alpha  = false;
  QTimer answer;
  answer.setInterval(10);
  QObject::connect(&answer, &QTimer::timeout, [&] {
    if (auto* d = qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
      offered = d->currentColor();
      alpha   = d->testOption(QColorDialog::ShowAlphaChannel);
      if (accept) {
        d->setCurrentColor(QColor(10, 20, 30, 40));
        d->accept();
      } else {
        d->reject();
      }
    }
  });
  answer.start();
  r.ui.setColorButton->click();
  CHECK(alpha && !r.mod->color().isValid() && !tab.hasData());
  accept = true;
  r.ui.setColorButton->click();
  CHECK(r.mod->color() == QColor(10, 20, 30, 40));
  CHECK(r.ui.comments->palette().color(QPalette::Base) == QColor(10, 20, 30, 40));
  CHECK(r.ui.comments->palette().color(QPalette::Text) == QColor(Qt::white));
  CHECK(tab.hasData());
  accept = false;
  r.ui.setColorButton->click();
  CHECK(offered == QColor(10, 20, 30, 40));
  // accepted with no color: the note keeps the one it has
  {
    colorseam::NoColor none;
    accept = true;
    r.ui.setColorButton->click();
  }
  CHECK(r.mod->color() == QColor(10, 20, 30, 40));

  tab.clear();
  CHECK(r.ui.comments->text().isEmpty() && r.ui.notes->toPlainText().isEmpty());
  CHECK(r.ui.comments->palette().color(QPalette::Base) ==
        QPalette().color(QPalette::Base));
  CHECK(!tab.hasData());
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  // Qt's own color window: the system's can't be answered
  QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("modinfotabs_test");
  g_root = kit::scratch("modinfotabs");
  app.setProperty("dataPath", g_root);

  const std::pair<const char*, void (*)()> parts[] = {
      {"espLists", espLists},         {"espActivate", espActivate}, {"espBackToItsFolder", espBackToItsFolder},
      {"espNameTaken", espNameTaken}, {"espDeactivate", espDeactivate},
      {"espOdd", espOdd},
      {"categories", categories},     {"common", common},
      {"notes", notes}};
  const QByteArray only = qgetenv("MO2R_MIT_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("modinfotabs_test");
}
