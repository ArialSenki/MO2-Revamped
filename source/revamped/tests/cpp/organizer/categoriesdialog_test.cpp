// MO2 Revamped: tests for categoriesdialog.cpp and categoryimportdialog.cpp (not shipped), the
// categories window: what it shows of the saved categories, what OK writes to categories.dat,
// nexuscatmap.dat and the mods (and that nothing changes without it), editing, ordering and
// removing categories, the Nexus mappings, a Nexus answer and importing it. The real categories
// and Settings on files in the temp folder; the mods are made here and the notice at the bottom of
// the window is a stand-in. categoriesdialog.cpp is part of this source.
// Build and run: coverage.ps1 -Only organizer -OnlyTests categoriesdialog_test
#include "categories.h"
#include "categoriesdialog.h"
#include "categoryimportdialog.h"
#include "downloadtest_net.h"
#include "fluentdialogs.h"
#include "fluenticons.h"
#include "fluentpanels.h"
#include "instancemanager.h"
#include "messagedialog.h"
#include "menuutils.h"
#include "selfupdater.h"
#include "settings.h"
#include "test_modinfo.h"
#include "testkit.h"
#include "testlog.h"

#include <tutorialmanager.h>

#include <QTranslator>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <Windows.h>

#include <deque>

using namespace MOBase;

void setExceptionHandlers() {}

// ---- what settings.cpp and the windows ask of the rest of the program

InstanceManager::InstanceManager() {}

InstanceManager& InstanceManager::singleton()
{
  static InstanceManager manager;
  return manager;
}

QString InstanceManager::globalInstancesRootPath() const
{
  return {};
}

#include "no_current_instance.inc"

UpdateChannel SelfUpdater::buildChannel()
{
  return UpdateChannel::Stable;
}

namespace
{
QStringList g_notices;
}

void MessageDialog::showMessage(const QString& text, QWidget*, bool)
{
  g_notices << text;
}

FluentContentDialog::FluentContentDialog(QWidget* parent, const QString& objectName,
                                         const QString& title, const QString&)
    : QDialog(parent), m_body(new QVBoxLayout(this)), m_text(nullptr), m_buttons(nullptr)
{
  setObjectName(objectName);
  setWindowTitle(title);
}

QPushButton* FluentContentDialog::addButton(const QString& text, bool)
{
  auto* b = new QPushButton(text, this);
  m_body->addWidget(b);
  return b;
}

QSize FluentContentDialog::sizeHint() const
{
  return QDialog::sizeHint();
}

#include "categoriesdialog.cpp"

namespace
{
QString g_root;
using Nexus = CategoryFactory::NexusCategory;

// answers the windows: the question by a button, the import window by what to choose in it,
// menus by an entry's text
class Driver : public QObject
{
public:
  std::deque<QMessageBox::StandardButton> answers;
  std::function<void()> beforeAnswer;
  // the import window: "merge" or "replace", then "noassign", "remap"; "cancel"
  std::deque<QString> imports;
  std::deque<QString> menu;
  QStringList texts;
  QStringList menuEntries;
  QStringList disabled;
  QStringList titles;
  bool remapWasEnabled = false;

  Driver()
  {
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, [this] {
      m_timer.start();
      tick();
    });
    m_timer.start();
  }

  void clear()
  {
    answers.clear();
    beforeAnswer = {};
    imports.clear();
    menu.clear();
    texts.clear();
    menuEntries.clear();
    disabled.clear();
    titles.clear();
    g_notices.clear();
  }

private:
  void tick()
  {
    if (auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
      menuEntries.clear();
      disabled.clear();
      const QString wanted = menu.empty() ? QString() : menu.front();
      if (!menu.empty()) {
        menu.pop_front();
      }
      QAction* target = nullptr;
      const std::function<void(QMenu*, const QString&)> walk = [&](QMenu* m,
                                                                   const QString& prefix) {
        for (QAction* a : m->actions()) {
          if (a->isSeparator()) {
            continue;
          }
          const QString path = prefix + a->text().section('\t', 0, 0);
          menuEntries << path;
          if (!a->isEnabled()) {
            disabled << path;
          }
          if (path == wanted) {
            target = a;
          }
          if (a->menu()) {
            walk(a->menu(), path + "/");
          }
        }
      };
      walk(popup, {});
      popup->close();
      if (target) {
        target->trigger();
      }
      return;
    }
    QWidget* w = QApplication::activeModalWidget();
    if (auto* box = qobject_cast<QMessageBox*>(w)) {
      texts << box->text();
      if (beforeAnswer) {
        beforeAnswer();
      }
      QAbstractButton* target = nullptr;
      if (!answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (!target) {
        target = box->defaultButton();
      }
      if (target) {
        target->click();
      } else {
        box->reject();
      }
    } else if (auto* import = qobject_cast<CategoryImportDialog*>(w)) {
      const QString wanted = imports.empty() ? "cancel" : imports.front();
      if (!imports.empty()) {
        imports.pop_front();
      }
      if (wanted == "cancel") {
        import->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
        return;
      }
      auto* assign = import->findChild<QCheckBox*>("assignOption");
      auto* remap  = import->findChild<QCheckBox*>("remapOption");
      if (wanted.contains("replace")) {
        import->findChild<QRadioButton*>("replaceOption")->click();
      } else {
        import->findChild<QRadioButton*>("replaceOption")->click();
        import->findChild<QRadioButton*>("mergeOption")->click();
      }
      if (wanted.contains("noassign")) {
        assign->click();
      }
      remapWasEnabled = remap->isEnabled();
      if (wanted.contains("remap")) {
        remap->click();
      }
      import->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    } else if (auto* help = dynamic_cast<FluentContentDialog*>(w)) {
      titles << help->windowTitle();
      help->accept();
    }
  }

  QTimer m_timer;
};

Driver* g_driver = nullptr;

QString datPath()
{
  return g_root + "/categories.dat";
}

QString mapPath()
{
  return g_root + "/nexuscatmap.dat";
}

// the lines of a saved file
QStringList lines(const QString& path)
{
  return QString::fromUtf8(kit::read(path)).split('\n', Qt::SkipEmptyParts);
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

struct Rig
{
  CategoryFactory& factory = CategoryFactory::instance();
  std::unique_ptr<CategoriesDialog> dialog;
  Driver& driver;
  QByteArray savedCategories;
  QByteArray savedMap;

  // Armour (1) with Boots (2) inside, Weapons (3), Mine (4); Nexus "Armour" mapped to 1 and
  // "Swords" to 3; mods using them
  explicit Rig(bool withMap = true) : driver(*g_driver)
  {
    driver.clear();
    Settings::instance().nexus().setCategoryMappings(true);
    kit::write(datPath(), "1|Armour|0\n2|Boots|1\n3|Weapons|0\n4|Mine|0\n");
    kit::write(mapPath(), withMap ? "1|Armour|54\n3|Swords|36\n" : "");
    factory.loadCategories();
    savedCategories = kit::read(datPath());
    savedMap        = kit::read(mapPath());

    TestMod::collection().clear();
    TestMod::reindex();
    auto a = TestMod::add("A");
    a->setCategory(1, true);
    a->setCategory(2, true);
    TestMod::add("B")->setCategory(2, true);
    TestMod::add("C")->setCategory(3, true);
    TestMod::reindex();
  }

  void open()
  {
    dialog = std::make_unique<CategoriesDialog>();
    dialog->show();
    dialog->activateWindow();
    settle();
  }

  void settle() { QTest::qWait(20); }

  std::set<int> categoriesOf(const QString& mod)
  {
    return ModInfo::getByIndex(ModInfo::getIndex(mod))->getCategories();
  }

  QTreeWidget* tree() { return dialog->findChild<QTreeWidget*>("categoryTree"); }

  // "Armour(Boots) Weapons Mine"
  QString shape(QTreeWidgetItem* parent = nullptr)
  {
    QStringList parts;
    const int count = parent ? parent->childCount() : tree()->topLevelItemCount();
    for (int i = 0; i < count; ++i) {
      QTreeWidgetItem* item = parent ? parent->child(i) : tree()->topLevelItem(i);
      if (item->isHidden()) {
        continue;
      }
      const QString inside = shape(item);
      parts << item->text(0) + (inside.isEmpty() ? QString() : "(" + inside + ")");
    }
    return parts.join(' ');
  }

  QTreeWidgetItem* item(const QString& name)
  {
    const auto found =
        tree()->findItems(name, Qt::MatchExactly | Qt::MatchRecursive, 0);
    return found.value(0);
  }

  void choose(const QString& name)
  {
    tree()->setCurrentItem(item(name));
    settle();
  }

  QString current()
  {
    return tree()->currentItem() ? tree()->currentItem()->text(0) : QString();
  }

  QString caption(const QString& name)
  {
    return item(name)->data(0, FluentPanels::CaptionRole).toString();
  }

  QLineEdit* nameEdit() { return dialog->findChild<QLineEdit*>("categoryNameEdit"); }
  QComboBox* parentBox() { return dialog->findChild<QComboBox*>("categoryParentBox"); }
  QComboBox* picker() { return dialog->findChild<QComboBox*>("categoryNexusPicker"); }

  QStringList entries(QComboBox* box)
  {
    QStringList result;
    for (int i = 0; i < box->count(); ++i) {
      result << box->itemText(i);
    }
    return result;
  }

  // types into the name field, as the user does
  void type(const QString& text)
  {
    nameEdit()->setFocus();
    nameEdit()->selectAll();
    QTest::keyClick(nameEdit(), Qt::Key_Delete);
    QTest::keyClicks(nameEdit(), text);
    settle();
  }

  void pick(QComboBox* box, const QString& entry)
  {
    const int index = box->findText(entry);
    box->setCurrentIndex(index);
    emit box->activated(index);
    settle();
  }

  QStringList values()
  {
    QStringList result;
    for (QLabel* l : dialog->findChildren<QLabel*>()) {
      auto* e = dynamic_cast<FluentPanels::ElidedLabel*>(l);
      // rows being replaced are hidden until deleted
      if (e && !e->parentWidget()->isHidden()) {
        result << e->fullText();
      }
    }
    return result;
  }

  // the cards' button (the hidden table's card has some of the same names)
  QPushButton* button(const QString& text)
  {
    for (auto* b : dialog->findChildren<QPushButton*>()) {
      if (b->text() == text && b->isVisible()) {
        return b;
      }
    }
    return nullptr;
  }

  void press(const QString& text)
  {
    button(text)->click();
    settle();
  }

  QStringList mappingsOf(const QString& name)
  {
    choose(name);
    QStringList result;
    for (const QString& v : values()) {
      if (v.startsWith("Nexus ID ")) {
        result << v.mid(9);
      }
    }
    return result;
  }

  void menuAt(const QString& name, const QString& choose = {})
  {
    driver.menu = {choose};
    QPoint pos(5, tree()->viewport()->height() - 3);
    if (!name.isEmpty()) {
      tree()->scrollToItem(item(name));
      pos = tree()->visualItemRect(item(name)).center();
    }
    emit tree()->customContextMenuRequested(pos);
    settle();
  }

  void clickOK()
  {
    dialog->findChild<QDialogButtonBox*>("buttonBox")->button(QDialogButtonBox::Ok)->click();
  }

  void ok()
  {
    clickOK();
    CHECK(dialog->result() == QDialog::Accepted);
    CHECK(dialog->commitChanges());
  }

  bool filesUnchanged()
  {
    return kit::read(datPath()) == savedCategories && kit::read(mapPath()) == savedMap;
  }
};

// ---- what is shown, and closing without saving

void showing()
{
  Rig r;
  r.open();
  CHECK(r.shape() == "Armour(Boots) Mine Weapons");
  CHECK(r.current() == "Armour");
  CHECK(r.caption("Armour") == "1 mod · 1 Nexus category");
  CHECK(r.caption("Boots") == "2 mods");
  CHECK(r.caption("Mine") == "0 mods");
  CHECK(r.nameEdit()->text() == "Armour");
  CHECK(r.values().contains("1 mod uses this category"));
  CHECK(r.values().contains("1"));
  CHECK(r.mappingsOf("Armour") == QStringList({"54"}));
  // a category can go inside any but itself and those inside it
  r.choose("Armour");
  CHECK(r.entries(r.parentBox()) ==
        QStringList({"Nothing (top level)", "Mine", "Weapons"}));
  r.choose("Boots");
  CHECK(r.parentBox()->currentText() == "Armour");
  CHECK(r.values().contains("2 mods use this category"));
  CHECK(r.values().contains("Mods from Nexus do not get this category by themselves"));
  r.choose("Mine");
  CHECK(r.values().contains("No mod uses this category"));
  // the Nexus ones to add say where they are now
  CHECK(r.entries(r.picker()).contains("Armour (now in Armour)"));
  CHECK(r.entries(r.picker()).contains("Swords (now in Weapons)"));
  // the ID can be copied
  for (auto* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Copy the ID") {
      b->click();
    }
  }
  CHECK(QGuiApplication::clipboard()->text() == "4");

  // searching shows the matches and what they are inside
  auto* search = r.dialog->findChild<QLineEdit*>("instanceFilter");
  search->setText("boot");
  r.settle();
  CHECK(r.shape() == "Armour(Boots)");
  CHECK(r.current().isEmpty() && !r.button("Remove")->isEnabled());
  CHECK(!r.button("New subcategory")->isEnabled());
  r.button("Remove")->click();
  r.settle();
  search->clear();
  CHECK(r.shape() == "Armour(Boots) Mine Weapons");

  // help
  for (auto* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->text() == "What are categories for?") {
      b->click();
    }
  }
  CHECK(r.driver.titles == QStringList({"What are categories for?"}));
  // the window keeps its size across uses
  QTimer::singleShot(50, r.dialog.get(), [&] { r.dialog->reject(); });
  CHECK(r.dialog->exec() == QDialog::Rejected);

  // changes without OK: nothing is written, no mod changes
  r.open();
  r.choose("Boots");
  r.type("Shoes");
  r.press("Remove");
  r.press("New category");
  r.dialog->reject();
  CHECK(r.filesUnchanged());
  CHECK(r.categoriesOf("B") == std::set<int>({2}));
  CHECK(r.factory.getCategoryNameByID(2) == "Boots");

  // OK with nothing touched keeps everything as it was
  r.open();
  r.ok();
  CHECK(lines(datPath()) ==
        QStringList({"1|Armour|0", "2|Boots|1", "3|Weapons|0", "4|Mine|0"}));
  QStringList map = lines(mapPath());
  map.sort();
  CHECK(map == QStringList({"1|Armour|54", "3|Swords|36"}));
  CHECK(r.categoriesOf("A") == std::set<int>({1, 2}));
}

// ---- editing

void editing()
{
  Rig r;
  r.open();
  r.choose("Boots");
  r.type("Foot|wear");
  CHECK(r.nameEdit()->text() == "Footwear");
  CHECK(r.current() == "Footwear");
  // pasted: the cursor stays where it was
  r.nameEdit()->setCursorPosition(4);
  r.nameEdit()->insert("|||");
  CHECK(r.nameEdit()->text() == "Footwear" && r.nameEdit()->cursorPosition() == 4);

  // a new one, then one inside it
  r.press("New category");
  CHECK(r.current() == "New category" && r.nameEdit()->hasFocus());
  r.type("Hats");
  r.press("New subcategory");
  r.type("Helmets");
  CHECK(r.shape() == "Armour(Footwear) Hats(Helmets) Mine Weapons");
  r.choose("Mine");
  r.pick(r.parentBox(), "Weapons");
  CHECK(r.shape() == "Armour(Footwear) Hats(Helmets) Weapons(Mine)");
  r.pick(r.parentBox(), "Nothing (top level)");
  CHECK(r.shape() == "Armour(Footwear) Hats(Helmets) Mine Weapons");

  // a name left empty is not saved empty
  r.choose("Mine");
  r.type("");
  CHECK(r.current() == "(no name)");

  r.ok();
  CHECK(lines(datPath()) == QStringList({"1|Armour|0", "2|Footwear|1", "3|Weapons|0",
                                         "4|New category|0", "5|Hats|0", "6|Helmets|5"}));
  CHECK(r.factory.getCategoryNameByID(6) == "Helmets");
  CHECK(r.categoriesOf("A") == std::set<int>({1, 2}));

  // Renaming a filtered row can temporarily remove its match. Keep the edits
  // on the same row until the user changes the search.
  Rig filtered;
  filtered.open();
  auto* search = filtered.dialog->findChild<QLineEdit*>("instanceFilter");
  search->setText("boot");
  filtered.choose("Boots");
  filtered.type("Shoes");
  CHECK(filtered.current() == "Shoes" && filtered.shape() == "Armour(Shoes)");
  search->setFocus();
  search->setText("missing");
  CHECK(filtered.current().isEmpty() && !filtered.button("Remove")->isEnabled());
  search->clear();
  CHECK(filtered.shape() == "Armour(Shoes) Mine Weapons");
}

void removing()
{
  Rig r;
  r.open();
  // what was inside moves up; the mods lose only the removed one, at OK
  r.choose("Armour");
  r.press("Remove");
  CHECK(r.shape() == "Boots Mine Weapons");
  CHECK(r.categoriesOf("A") == std::set<int>({1, 2}));
  // the Delete key
  r.choose("Weapons");
  r.tree()->setFocus();
  QTest::keyClick(r.tree(), Qt::Key_Delete);
  r.settle();
  CHECK(r.shape() == "Boots Mine");
  // a new category never takes the number of a removed one
  r.press("New category");
  r.type("Fresh");
  r.ok();
  CHECK(lines(datPath()) == QStringList({"2|Boots|0", "4|Mine|0", "5|Fresh|0"}));
  CHECK(r.categoriesOf("A") == std::set<int>({2}));
  CHECK(r.categoriesOf("B") == std::set<int>({2}));
  CHECK(r.categoriesOf("C").empty());

  // all removed
  Rig all;
  all.open();
  for (const char* name : {"Boots", "Armour", "Weapons", "Mine"}) {
    all.choose(name);
    all.press("Remove");
  }
  CHECK(all.shape().isEmpty());
  CHECK(!all.button("Remove")->isEnabled() && !all.button("New subcategory")->isEnabled());
  all.ok();
  CHECK(lines(datPath()).isEmpty());
  CHECK(all.categoriesOf("A").empty());
}

void menus()
{
  Rig r;
  r.open();
  r.menuAt("");
  CHECK(r.driver.menuEntries == QStringList({"New category"}));
  r.menuAt("Mine");
  CHECK(r.driver.disabled.contains("Remove Nexus mappings"));
  CHECK(!r.driver.menuEntries.contains("Move up"));
  r.menuAt("Mine", "New subcategory");
  r.type("Inside mine");
  CHECK(r.shape() == "Armour(Boots) Mine(Inside mine) Weapons");
  r.menuAt("Boots", "Rename");
  CHECK(r.nameEdit()->selectedText() == "Boots");
  r.menuAt("Weapons", "Copy/Name");
  CHECK(QGuiApplication::clipboard()->text() == "Weapons");
  r.menuAt("Weapons", "Remove Nexus mappings");
  CHECK(r.mappingsOf("Weapons").isEmpty());
  r.menuAt("Boots", "Remove");
  CHECK(r.shape() == "Armour Mine(Inside mine) Weapons");
  r.menuAt("", "New category");
  CHECK(r.current() == "New category");

  // the file keeps its own order, the new ones last
  r.ok();
  CHECK(lines(datPath()) == QStringList({"1|Armour|0", "3|Weapons|0", "4|Mine|0",
                                         "5|Inside mine|4", "6|New category|0"}));
  // an unmapped Nexus category stays in the list, with no category
  QStringList map = lines(mapPath());
  map.sort();
  CHECK(map == QStringList({"-1|Swords|36", "1|Armour|54"}));

  // keys
  Rig k;
  k.open();
  auto* search = k.dialog->findChild<QLineEdit*>("instanceFilter");
  QTest::keyClick(k.dialog.get(), Qt::Key_F, Qt::ControlModifier);
  CHECK(search->hasFocus());
  k.choose("Weapons");
  QTest::keyClick(k.tree(), Qt::Key_F2);
  CHECK(k.nameEdit()->hasFocus() && k.nameEdit()->selectedText() == "Weapons");
  QTest::keyClick(k.dialog.get(), Qt::Key_N, Qt::ControlModifier);
  k.settle();
  CHECK(k.current() == "New category");
}

// the old table's own menu and buttons still work on the data
void tableCommands()
{
  Rig r;
  r.open();
  auto* table = r.dialog->findChild<QTableWidget*>("categoriesTable");
  table->parentWidget()->show();
  QApplication::processEvents();
  const auto menuOn = [&](int row, const QString& entry) {
    r.driver.menu = {entry};
    const QPoint pos = row < 0 ? QPoint(5, table->height() - 3)
                               : QPoint(5, table->rowViewportPosition(row) + 3);
    emit table->customContextMenuRequested(pos);
    r.settle();
  };
  menuOn(0, "Remove Nexus mappings");
  CHECK(r.mappingsOf("Armour").isEmpty());
  menuOn(2, "Remove category");
  CHECK(r.shape() == "Armour(Boots) Mine");
  menuOn(0, "Add category");
  CHECK(r.shape() == "Armour(Boots) Mine new");
  auto* add    = r.dialog->findChild<QPushButton*>("addCategoryButton");
  auto* remove = r.dialog->findChild<QPushButton*>("removeCategoryButton");
  add->click();
  r.settle();
  CHECK(r.shape().endsWith("new"));
  table->setCurrentCell(0, 1);
  CHECK(remove->isEnabled());
  remove->click();
  r.settle();
  CHECK(r.shape() == "Armour(Boots) Mine new");
}

// ---- Nexus mappings

void mappings()
{
  Rig r;
  r.open();
  // a Nexus category belongs to one category: choosing it moves it
  r.choose("Mine");
  r.pick(r.picker(), "Swords (now in Weapons)");
  CHECK(r.mappingsOf("Mine") == QStringList({"36"}));
  CHECK(r.mappingsOf("Weapons").isEmpty());
  CHECK(r.caption("Mine").contains("1 Nexus category"));
  // taken off with its row's button
  r.choose("Armour");
  for (auto* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Take this Nexus category off" && b->isVisible()) {
      b->click();
      break;
    }
  }
  r.settle();
  CHECK(r.mappingsOf("Armour").isEmpty());
  // the placeholder does nothing
  r.pick(r.picker(), "Choose a Nexus category");
  CHECK(r.mappingsOf("Armour").isEmpty());
  r.ok();
  CHECK(lines(mapPath()).filter("|36") == QStringList({"4|Swords|36"}));

  // mapping switched off in Settings: shown, not changed
  Rig off;
  Settings::instance().nexus().setCategoryMappings(false);
  off.open();
  off.choose("Armour");
  CHECK(!off.picker()->isEnabled());
  for (auto* b : off.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip() == "Take this Nexus category off") {
      CHECK(!b->isEnabled());
    }
  }
  off.choose("Mine");
  CHECK(off.values().contains("Nexus category mapping is disabled in Settings."));
  CHECK(!off.dialog->findChild<QPushButton*>("nexusRefresh")->isEnabled());
  off.menuAt("Armour");
  CHECK(!off.driver.menuEntries.contains("Remove Nexus mappings"));
  off.ok();
  QStringList map = lines(mapPath());
  map.sort();
  CHECK(map == QStringList({"1|Armour|54", "3|Swords|36"}));
  Settings::instance().nexus().setCategoryMappings(true);

  // a Nexus category kept from before 2.5 has no name: "Unknown" is shown in the
  // interface's language, and saved as it was
  {
    OneWord spanish("CategoriesDialog", "Unknown", "Desconocida");
    Rig old;
    kit::write(mapPath(), "1|Unknown|51\n3|Unknown|52\n");
    old.factory.loadCategories();
    old.open();
    old.choose("Armour");
    QStringList titles;
    for (QLabel* l : old.dialog->findChildren<QLabel*>()) {
      if (!l->parentWidget()->isHidden()) {
        titles << l->text();
      }
    }
    CHECK(titles.contains("Desconocida") && !titles.contains("Unknown"));
    CHECK(old.entries(old.picker()).contains("Desconocida · Nexus ID 52 (now in Weapons)"));
    old.choose("Mine");
    old.pick(old.picker(), "Desconocida · Nexus ID 52 (now in Weapons)");
    old.ok();
    CHECK(lines(mapPath()).contains("4|Unknown|52"));
    CHECK(lines(mapPath()).contains("1|Unknown|51"));
  }

  // nothing loaded from Nexus
  Rig none(false);
  none.open();
  CHECK(!none.picker()->isEnabled());
  CHECK(none.picker()->currentText() == "Load the list from Nexus first");
  none.driver.clear();
  none.press("Import…");
  CHECK(g_notices.size() == 1 && g_notices.value(0).contains("The Nexus list is empty"));
}

QVariant answer(const QList<std::pair<QString, int>>& categories)
{
  QVariantList list;
  for (const auto& [name, id] : categories) {
    QVariantMap category;
    category["name"]        = name;
    category["category_id"] = id;
    list.append(category);
  }
  QVariantMap result;
  result["categories"] = list;
  return result;
}

void nexusAnswer()
{
  Rig r;
  r.open();
  int asked = 0;
  QObject::connect(&r.factory, &CategoryFactory::nexusCategoryRefresh,
                   r.dialog.get(), [&](CategoriesDialog* d) {
                     ++asked;
                     d->setNexusRequest(7);
                   });
  r.press("Load from Nexus");
  CHECK(asked == 1);
  CHECK(!r.button("Import…")->isEnabled());
  const auto statusSays = [&](const QString& part) {
    for (auto* l : r.dialog->findChildren<QLabel*>()) {
      if (l->text().contains(part)) {
        return true;
      }
    }
    return false;
  };
  CHECK(statusSays("Loading"));
  // another request's answer isn't this window's
  r.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"Potions", 90}}), 8);
  CHECK(!r.entries(r.picker()).join(' ').contains("Potions"));
  r.dialog->nxmRequestFailed({}, 0, 0, {}, 8, 500, "no");
  CHECK(g_notices.isEmpty());
  CHECK(!r.button("Import…")->isEnabled());
  // an empty one keeps what there was
  r.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"", 90}, {"skyrimse", 91}}), 7);
  CHECK(statusSays("no valid categories"));
  CHECK(r.button("Import…")->isEnabled());
  CHECK(r.mappingsOf("Armour") == QStringList({"54"}));

  // a real one: names that match are mapped, the others kept
  r.press("Load from Nexus");
  r.dialog->nxmGameInfoAvailable(
      "skyrimse", {},
      answer({{"Armour", 54}, {"Boots", 55}, {"Potions", 90}, {"Potions", 90}}), 7);
  r.settle();
  CHECK(statusSays("Loaded 3 Nexus categories"));
  CHECK(r.button("Import…")->isEnabled());
  CHECK(r.mappingsOf("Armour") == QStringList({"54"}));
  CHECK(r.mappingsOf("Boots") == QStringList({"55"}));
  CHECK(r.mappingsOf("Weapons") == QStringList({"36"}));
  r.choose("Mine");
  CHECK(r.entries(r.picker()).contains("Potions"));
  CHECK(!r.entries(r.picker()).join(' ').contains("Swords"));
  r.pick(r.picker(), "Potions");
  r.ok();
  QStringList map = lines(mapPath());
  map.sort();
  CHECK(map.contains("4|Potions|90") && map.contains("2|Boots|55") &&
        map.contains("1|Armour|54") && map.contains("3|Swords|36"));

  // failed, or never sent
  Rig f;
  f.open();
  f.dialog->setNexusRequest(3);
  f.dialog->nxmRequestFailed({}, 0, 0, {}, 3, 500, "server down");
  CHECK(g_notices.size() == 1 && g_notices.value(0).contains("server down"));
  CHECK(f.button("Import…")->isEnabled());
  f.dialog->setNexusRequest(-1);
  bool said = false;
  for (auto* l : f.dialog->findChildren<QLabel*>()) {
    said = said || l->text().contains("Could not refresh");
  }
  CHECK(said);
  f.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"Potions", 90}}), -1);
  CHECK(!f.entries(f.picker()).join(' ').contains("Potions"));

  // A rename keeps its ID. Reusing the old name for another Nexus ID must
  // not move that new category to the old manual destination too.
  Rig renamed;
  kit::write(mapPath(), "4|Armour|54\n");
  renamed.factory.loadCategories();
  renamed.open();
  renamed.dialog->setNexusRequest(11);
  renamed.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, answer({{"Clothing", 54}, {"Armour", 55}}), 11);
  renamed.settle();
  CHECK(renamed.mappingsOf("Mine") == QStringList({"54"}));
  CHECK(renamed.mappingsOf("Armour") == QStringList({"55"}));
  renamed.ok();
  CHECK(lines(mapPath()).contains("4|Clothing|54"));
  CHECK(lines(mapPath()).contains("1|Armour|55"));

  // Two different names for one ID give no reliable new assignment.
  Rig conflicting;
  conflicting.open();
  conflicting.dialog->setNexusRequest(8);
  conflicting.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, answer({{"Boots", 80}, {"Mine", 80}}), 8);
  conflicting.settle();
  CHECK(conflicting.mappingsOf("Boots").isEmpty());
  CHECK(conflicting.mappingsOf("Mine").isEmpty());
  CHECK(conflicting.entries(conflicting.picker()).contains("Swords (now in Weapons)"));
  conflicting.dialog->setNexusRequest(9);
  const QVariantList malformed{
      QVariantMap{{"name", "Mine"}, {"category_id", true}},
      QVariantMap{{"name", "Boots"}, {"category_id", 1.8}},
      QVariantMap{{"name", 34}, {"category_id", 81}}};
  conflicting.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, QVariantMap{{"categories", malformed}}, 9);
  conflicting.settle();
  CHECK(conflicting.mappingsOf("Mine").isEmpty());
  CHECK(conflicting.mappingsOf("Boots").isEmpty());
  CHECK(conflicting.entries(conflicting.picker()).contains("Swords (now in Weapons)"));

  // A partial reply can't turn two existing links to namesakes into one.
  Rig partial;
  kit::write(mapPath(), "1|Twin|70\n2|Twin|71\n");
  partial.factory.loadCategories();
  partial.open();
  partial.dialog->setNexusRequest(4);
  partial.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"Twin", 70}}), 4);
  partial.settle();
  CHECK(partial.mappingsOf("Armour") == QStringList({"70"}));
  CHECK(partial.mappingsOf("Boots") == QStringList({"71"}));
  partial.ok();
  CHECK(lines(mapPath()).contains("1|Twin|70") && lines(mapPath()).contains("2|Twin|71"));
}

// ---- importing the Nexus list

void importing()
{
  const auto reply = [](Rig& r) {
    r.dialog->setNexusRequest(1);
    r.dialog->nxmGameInfoAvailable(
        "skyrimse", {},
        answer({{"Armour", 54}, {"Weapons", 40}, {"Potions", 90}, {"Swords", 36}}), 1);
    r.settle();
  };

  Rig r;
  r.open();
  reply(r);
  r.driver.imports = {"cancel"};
  r.press("Import…");
  CHECK(r.shape() == "Armour(Boots) Mine Weapons");

  // add what is missing: "Swords" is already mapped to Weapons, so it isn't made again
  r.driver.imports = {"merge"};
  r.press("Import…");
  CHECK(r.driver.remapWasEnabled);
  CHECK(r.shape() == "Armour(Boots) Mine Potions Weapons");
  CHECK(r.mappingsOf("Potions") == QStringList({"90"}));
  CHECK(r.mappingsOf("Armour") == QStringList({"54"}));
  QStringList weapons = r.mappingsOf("Weapons");
  weapons.sort();
  CHECK(weapons == QStringList({"36", "40"}));
  r.ok();
  CHECK(lines(datPath()).size() == 5 && lines(datPath()).contains("5|Potions|0"));
  CHECK(r.categoriesOf("A") == std::set<int>({1, 2}));

  // replacing the mappings: each matching category gets the Nexus one, and "Swords" is made
  Rig m;
  m.open();
  reply(m);
  m.driver.imports = {"merge remap"};
  m.press("Import…");
  CHECK(m.mappingsOf("Weapons") == QStringList({"40"}));
  CHECK(m.shape() == "Armour(Boots) Mine Potions Swords Weapons");
  CHECK(m.mappingsOf("Swords") == QStringList({"36"}));

  // Reassigning an ID returned by Nexus preserves another ID on the same row
  // that wasn't included in the partial response.
  Rig partial;
  partial.open();
  partial.dialog->setNexusRequest(3);
  partial.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"Weapons", 40}}), 3);
  partial.settle();
  partial.driver.imports = {"merge remap"};
  partial.press("Import…");
  partial.ok();
  CHECK(lines(mapPath()).contains("3|Weapons|40"));
  CHECK(lines(mapPath()).contains("3|Swords|36"));

  // without linking: only the categories
  Rig n(false);
  n.open();
  reply(n);
  n.driver.imports = {"merge noassign"};
  n.press("Import…");
  CHECK(!n.driver.remapWasEnabled);
  CHECK(n.shape() == "Armour(Boots) Mine Potions Swords Weapons");
  CHECK(n.mappingsOf("Potions").isEmpty());

  // replacing the list asks when mods use it
  Rig x;
  x.open();
  reply(x);
  x.driver.imports = {"replace"};
  x.driver.answers = {QMessageBox::No};
  x.press("Import…");
  CHECK(x.driver.texts.size() == 1 &&
        x.driver.texts.value(0).contains("Mods using a category from the current list: 3"));
  CHECK(x.shape() == "Armour(Boots) Mine Weapons");
  x.driver.imports = {"replace"};
  x.driver.answers = {QMessageBox::Yes};
  x.press("Import…");
  CHECK(x.shape() == "Armour Potions Swords Weapons");
  x.ok();
  // new numbers, so no mod gets another category by accident
  CHECK(lines(datPath()) == QStringList({"5|Armour|0", "6|Weapons|0", "7|Potions|0",
                                         "8|Swords|0"}));
  CHECK(x.categoriesOf("A").empty() && x.categoriesOf("B").empty() &&
        x.categoriesOf("C").empty());
  // none used: no question
  Rig q;
  TestMod::collection().clear();
  TestMod::reindex();
  q.open();
  reply(q);
  q.driver.imports = {"replace"};
  q.press("Import…");
  CHECK(q.driver.texts.isEmpty() && q.shape() == "Armour Potions Swords Weapons");

  // An all-ambiguous reply has no importable names. Even an affirmative
  // answer must not replace the list with nothing. IDs still work by hand.
  Rig twins;
  twins.open();
  twins.dialog->setNexusRequest(5);
  twins.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, answer({{"Twin", 70}, {"Twin", 71}}), 5);
  twins.settle();
  twins.driver.imports = {"replace"};
  twins.driver.answers = {QMessageBox::Yes};
  twins.press("Import…");
  CHECK(twins.shape() == "Armour(Boots) Mine Weapons");
  CHECK(twins.driver.texts.isEmpty() && g_notices.size() == 1);
  twins.choose("Mine");
  CHECK(twins.entries(twins.picker()).contains("Twin · Nexus ID 70"));
  CHECK(twins.entries(twins.picker()).contains("Twin · Nexus ID 71"));
  twins.pick(twins.picker(), "Twin · Nexus ID 71");
  CHECK(twins.mappingsOf("Mine") == QStringList({"71"}));
  twins.ok();
  CHECK(lines(mapPath()).contains("4|Twin|71"));
  CHECK(twins.categoriesOf("A") == std::set<int>({1, 2}));

  // Replacement only becomes final on OK in the outer dialog.
  Rig cancel;
  cancel.open();
  reply(cancel);
  cancel.driver.imports = {"replace"};
  cancel.driver.answers = {QMessageBox::Yes};
  cancel.press("Import…");
  cancel.dialog->reject();
  CHECK(cancel.filesUnchanged());
  CHECK(cancel.categoriesOf("A") == std::set<int>({1, 2}));
  CHECK(cancel.factory.getCategoryNameByID(2) == "Boots");
}

void interfaceMappings()
{
  const auto refresh = [](Rig& r) {
    r.dialog->setNexusRequest(3);
    r.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"User Interface", 42}}), 3);
    r.settle();
  };

  Rig r;
  kit::write(datPath(), "17|UI|0\n18|HUD|0\n");
  kit::write(mapPath(), "-1|User Interface|42\n");
  r.factory.loadCategories();
  ModInfo::getByIndex(ModInfo::getIndex("A"))->setCategory(17, true);
  r.open();
  CHECK(r.mappingsOf("UI").isEmpty());
  refresh(r);
  CHECK(!r.item("UI") && r.mappingsOf("User Interface") == QStringList({"42"}));
  r.driver.imports = {"merge"};
  r.press("Import…");
  CHECK(r.shape() == "HUD User Interface");
  r.ok();
  CHECK(lines(datPath()) == QStringList({"17|User Interface|0", "18|HUD|0"}));
  CHECK(lines(mapPath()) == QStringList({"17|User Interface|42"}));
  CHECK(r.categoriesOf("A") == std::set<int>({17}));

  // Import from an older saved list, even without a fresh Nexus reply.
  Rig old;
  kit::write(datPath(), "71|UI|0\n");
  kit::write(mapPath(), "-1|User Interface|42\n");
  old.factory.loadCategories();
  old.open();
  old.driver.imports = {"merge"};
  old.press("Import…");
  CHECK(!old.item("User Interface") && old.mappingsOf("UI") == QStringList({"42"}));
  old.menuAt("UI", "Remove Nexus mappings");
  old.ok();
  CHECK(lines(mapPath()) == QStringList({"-1|User Interface|42"}));

  Rig custom;
  kit::write(datPath(), "17|UI|0\n18|HUD|0\n19|User Interface|0\n");
  kit::write(mapPath(), "18|User Interface|42\n");
  custom.factory.loadCategories();
  custom.open();
  CHECK(custom.mappingsOf("HUD") == QStringList({"42"}));
  refresh(custom);
  CHECK(custom.mappingsOf("HUD") == QStringList({"42"}));
  CHECK(custom.mappingsOf("UI").isEmpty() && custom.mappingsOf("User Interface").isEmpty());
  custom.ok();
  CHECK(lines(mapPath()) == QStringList({"18|User Interface|42"}));

  Rig ambiguous;
  kit::write(datPath(), "17|UI|0\n71|UI|0\n");
  kit::write(mapPath(), "-1|User Interface|42\n");
  ambiguous.factory.loadCategories();
  ambiguous.open();
  refresh(ambiguous);
  ambiguous.driver.imports = {"merge"};
  ambiguous.press("Import…");
  CHECK(ambiguous.shape() == "UI UI");
  ambiguous.ok();
  CHECK(lines(mapPath()) == QStringList({"-1|User Interface|42"}));
}

void bugfixMappings()
{
  Rig both;
  kit::write(datPath(), "17|UI|0\n24|Bugfixes|0\n14|Patches|24\n");
  kit::write(mapPath(), "");
  both.factory.loadCategories();
  both.open();
  both.dialog->setNexusRequest(3);
  both.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, answer({{"User Interface", 42}, {"Bug Fixes", 815}}), 3);
  both.settle();
  CHECK(both.mappingsOf("Bug Fixes") == QStringList({"815"}));
  CHECK(both.mappingsOf("User Interface") == QStringList({"42"}));
  bool exactNames = false;
  for (const auto* label : both.dialog->findChildren<QLabel*>()) {
    if (label->text().contains("added 2 exact-name mappings.") &&
        !label->text().contains("→")) {
      exactNames = true;
      break;
    }
  }
  CHECK(exactNames);
  both.driver.imports = {"merge"};
  both.press("Import…");
  CHECK(both.shape() == "Bug Fixes(Patches) User Interface");
  both.ok();
  CHECK(lines(datPath()) ==
        QStringList({"17|User Interface|0", "24|Bug Fixes|0", "14|Patches|24"}));
  CHECK(lines(mapPath()).contains("24|Bug Fixes|815"));
  CHECK(both.factory.isDescendantOf(14, 24));

  // Import directly from the saved list with a custom local ID.
  Rig old;
  kit::write(datPath(), "92|Bugfixes|0\n");
  kit::write(mapPath(), "-1|Bug Fixes|803\n");
  old.factory.loadCategories();
  old.open();
  old.driver.imports = {"merge"};
  old.press("Import…");
  CHECK(!old.item("Bug Fixes") && old.mappingsOf("Bugfixes") == QStringList({"803"}));
  old.ok();
  CHECK(lines(mapPath()) == QStringList({"92|Bug Fixes|803"}));

  Rig custom;
  kit::write(datPath(), "24|Bugfixes|0\n65|Bug Fixes|0\n86|Custom|0\n");
  kit::write(mapPath(), "86|Bug Fixes|815\n");
  custom.factory.loadCategories();
  custom.open();
  custom.dialog->setNexusRequest(4);
  custom.dialog->nxmGameInfoAvailable("skyrimse", {}, answer({{"Bug Fixes", 815}}), 4);
  custom.settle();
  custom.driver.imports = {"merge"};
  custom.press("Import…");
  CHECK(custom.mappingsOf("Custom") == QStringList({"815"}));
  custom.ok();
  CHECK(lines(mapPath()) == QStringList({"86|Bug Fixes|815"}));

  Rig ambiguous;
  kit::write(datPath(), "24|Bugfixes|0\n25|Bugfixes|0\n");
  kit::write(mapPath(), "-1|Bug Fixes|815\n");
  ambiguous.factory.loadCategories();
  ambiguous.open();
  ambiguous.driver.imports = {"merge"};
  ambiguous.press("Import…");
  CHECK(ambiguous.shape() == "Bugfixes Bugfixes");
  ambiguous.ok();
  CHECK(lines(mapPath()) == QStringList({"-1|Bug Fixes|815"}));
}

void nexusNames()
{
  const auto refresh = [](Rig& r) {
    r.dialog->setNexusRequest(3);
    r.dialog->nxmGameInfoAvailable(
        "skyrimse", {}, answer({{"User Interface", 42}, {"Bug Fixes", 815}}), 3);
    r.settle();
  };
  const auto merge = [](Rig& r) {
    r.driver.imports = {"merge"};
    r.press("Import…");
  };

  // Upgrading already linked defaults is reversible on both paths. A repeat
  // import must use the same local IDs instead of creating duplicate rows.
  Rig linked;
  kit::write(datPath(), "17|UI|0\n24|Bugfixes|0\n14|Patches|24\n");
  kit::write(mapPath(), "17|User Interface|42\n24|Bug Fixes|815\n");
  linked.savedCategories = kit::read(datPath());
  linked.savedMap        = kit::read(mapPath());
  linked.factory.loadCategories();
  for (const bool fromCache : {false, true}) {
    linked.open();
    if (fromCache) {
      merge(linked);
    } else {
      refresh(linked);
    }
    CHECK(linked.shape() == "Bug Fixes(Patches) User Interface");
    linked.dialog->reject();
    CHECK(linked.filesUnchanged());
    CHECK(linked.factory.getCategoryNameByID(17) == "UI");
    CHECK(linked.factory.getCategoryNameByID(24) == "Bugfixes");
  }
  linked.open();
  merge(linked);
  merge(linked);
  linked.ok();
  CHECK(lines(datPath()) ==
        QStringList({"17|User Interface|0", "24|Bug Fixes|0", "14|Patches|24"}));
  CHECK(kit::read(mapPath()) == linked.savedMap);

  // The same names on custom IDs stay local. The status still explains
  // where newly matched aliases went when their spelling was not adopted.
  Rig otherIDs;
  kit::write(datPath(), "71|UI|0\n92|Bugfixes|0\n");
  kit::write(mapPath(), "");
  otherIDs.factory.loadCategories();
  otherIDs.open();
  refresh(otherIDs);
  CHECK(otherIDs.shape() == "Bugfixes UI");
  CHECK(otherIDs.mappingsOf("UI") == QStringList({"42"}));
  CHECK(otherIDs.mappingsOf("Bugfixes") == QStringList({"815"}));
  const auto labels = otherIDs.dialog->findChildren<QLabel*>();
  CHECK(std::any_of(labels.cbegin(), labels.cend(), [](const auto* label) {
    return label->text().contains("Bug Fixes → Bugfixes") &&
           label->text().contains("User Interface → UI");
  }));

  // A custom parent or additional mapping makes a factory ID insufficient
  // evidence. A partial response must not discard the other link either.
  Rig edited;
  kit::write(datPath(), "17|UI|18\n18|HUD|0\n24|Bugfixes|0\n");
  kit::write(mapPath(), "17|User Interface|42\n24|Bug Fixes|815\n24|Tools|955\n");
  edited.factory.loadCategories();
  edited.open();
  refresh(edited);
  merge(edited);
  CHECK(edited.shape() == "Bugfixes HUD(UI)");
  edited.ok();
  CHECK(lines(datPath()).contains("17|UI|18"));
  CHECK(lines(mapPath()).contains("24|Tools|955"));
  CHECK(lines(mapPath()).contains("24|Bug Fixes|815"));

  // An ID assigned to another local category must not rename its default
  // namesake. A rename made in this session also survives a refresh.
  Rig manual;
  kit::write(datPath(), "17|UI|0\n18|HUD|0\n24|Bugfixes|0\n");
  kit::write(mapPath(), "18|User Interface|42\n24|Bug Fixes|815\n");
  manual.factory.loadCategories();
  manual.open();
  manual.choose("Bugfixes");
  manual.type("My fixes");
  refresh(manual);
  merge(manual);
  CHECK(manual.shape() == "HUD My fixes UI");
  CHECK(manual.mappingsOf("HUD") == QStringList({"42"}));
  CHECK(manual.mappingsOf("My fixes") == QStringList({"815"}));
  manual.ok();
  CHECK(lines(datPath()).contains("24|My fixes|0"));

  // Nexus itself can supply both spellings or several IDs with the same
  // name. Neither case authorizes adopting a new name for a linked default.
  Rig clash;
  kit::write(datPath(), "17|UI|0\n24|Bugfixes|0\n");
  kit::write(mapPath(), "17|User Interface|42\n24|Bug Fixes|815\n");
  clash.factory.loadCategories();
  clash.open();
  clash.dialog->setNexusRequest(9);
  clash.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, answer({{"User Interface", 42}, {"UI", 43},
                              {"Bug Fixes", 815}, {"Bug Fixes", 816}}), 9);
  clash.settle();
  merge(clash);
  CHECK(clash.shape() == "Bugfixes UI");
  clash.ok();
  CHECK(lines(mapPath()).contains("17|User Interface|42"));
  CHECK(lines(mapPath()).contains("24|Bug Fixes|815"));
}

// ---- saved data and a table that aren't as the window writes them

// a game whose name the Nexus list may carry as its root category
dltest::FakeGame& skyrim()
{
  static dltest::FakeGame game{"SkyrimSE", "skyrimspecialedition",
                               "Skyrim Special Edition"};
  return game;
}

void oddFiles()
{
  Settings::instance().game().setPlugin(&skyrim());
  Rig r;
  // two categories of one name; a Nexus entry cut to its first letter by an old drag and
  // drop (loading can't repair it: the full name is mapped elsewhere); one whose "second
  // letter" isn't one; the game's root entry; and one of a category that is gone
  kit::write(datPath(), "1|Armour|0\n3|Weapons|0\n4|Mine|0\n5|Mine|0\n");
  kit::write(mapPath(), "1|A|114\n3|Armour|54\n1|B|32\n-1|SkyrimSE|7\n-1|Swords|36\n"
                        "9|Gone|40\n-1|Mine|60\n");
  r.factory.loadCategories();
  r.open();
  CHECK(r.dialog->windowTitle() == "Manage categories - Skyrim Special Edition (game)");
  auto* list = r.dialog->findChild<QListWidget*>("nexusCategoryList");
  QStringList names;
  for (int i = 0; i < list->count(); ++i) {
    names << list->item(i)->text();
  }
  names.sort();
  CHECK(names == QStringList({"Armour", "B", "Gone", "Mine", "Swords"}));
  // Discard the stale single letter without stealing the full entry from its owner.
  QStringList armour = r.mappingsOf("Armour");
  armour.sort();
  CHECK(armour == QStringList({"32"}));
  CHECK(r.mappingsOf("Weapons") == QStringList({"54"}) && r.mappingsOf("Mine").isEmpty());
  r.dialog->setNexusRequest(3);
  r.dialog->nxmGameInfoAvailable("fallout4", {}, answer({{"Other game", 54}}), 3);
  r.settle();
  CHECK(!r.entries(r.picker()).join(' ').contains("Other game"));
  CHECK(r.entries(r.picker()).contains("Armour (now in Weapons)"));
  // an answer from Nexus names the game, and leaves its root category out
  r.dialog->setNexusRequest(4);
  r.dialog->nxmGameInfoAvailable("skyrimse", {},
                                 answer({{"Armour", 54}, {"SkyrimSE", 7}}), 4);
  bool said = false;
  for (auto* l : r.dialog->findChildren<QLabel*>()) {
    said = said || l->text().startsWith(
                       "Loaded 1 Nexus categories for Skyrim Special Edition (game).");
  }
  CHECK(said);
  r.ok();
  CHECK(lines(mapPath()).contains("3|Armour|54"));
  CHECK(!lines(mapPath()).contains("1|A|114"));
  Settings::instance().game().setPlugin(nullptr);
}

QTableWidget* tableOf(Rig& r)
{
  return r.dialog->findChild<QTableWidget*>("categoriesTable");
}

int rowOf(QTableWidget* table, const QString& name)
{
  for (int row = 0; row < table->rowCount(); ++row) {
    if (table->item(row, 1) != nullptr && table->item(row, 1)->text() == name) {
      return row;
    }
  }
  return -1;
}

QVariant mapping(const QVariantList& entry)
{
  return QVariant::fromValue(entry);
}

void setMappings(QTableWidget* table, int row, const QVariantList& mappings)
{
  table->item(row, 3)->setData(Qt::UserRole, mappings);
}

// the table's parent column takes 0 or the number of a category there is
void parentColumn()
{
  Rig r;
  r.open();
  QTableWidget* table             = tableOf(r);
  QAbstractItemDelegate* delegate = table->itemDelegateForColumn(2);
  const QModelIndex boots = table->model()->index(rowOf(table, "Boots"), 2);
  std::unique_ptr<QWidget> editor(
      delegate->createEditor(table->viewport(), QStyleOptionViewItem(), boots));
  auto* line = qobject_cast<QLineEdit*>(editor.get());
  CHECK(line != nullptr && line->validator() != nullptr);
  if (line == nullptr) {
    return;
  }
  const auto state = [line](QString text) {
    int pos = 0;
    return line->validator()->validate(text, pos);
  };
  CHECK(state("0") == QValidator::Acceptable);
  CHECK(state("3") == QValidator::Acceptable);
  CHECK(state("99") == QValidator::Intermediate);
  CHECK(state("x") == QValidator::Invalid);
  line->setText("99");
  delegate->setModelData(line, table->model(), boots);
  CHECK(boots.data().toInt() == 1);
  line->setText("3");
  delegate->setModelData(line, table->model(), boots);
  CHECK(boots.data().toInt() == 3);
}

// rows without their cells, a number or a parent that isn't one and mappings cut short:
// what OK writes leaves them out
void brokenRows()
{
  Rig r;
  r.open();
  QTableWidget* table = tableOf(r);
  delete table->takeItem(rowOf(table, "Armour"), 2);
  table->item(rowOf(table, "Boots"), 0)->setText("0");
  const int weapons = rowOf(table, "Weapons");
  table->item(weapons, 2)->setText("none");
  setMappings(table, weapons,
              {mapping({"only"}), mapping({"", 5}), mapping({"Bad", "x"}),
               mapping({"Zero", 0}), mapping({"Good", 77})});
  r.dialog->commitChanges();
  CHECK(lines(datPath()) == QStringList({"3|Weapons|0", "4|Mine|0"}));
  CHECK(lines(mapPath()).filter("|Good|") == QStringList({"3|Good|77"}));
  CHECK(lines(mapPath()).filter("Bad").isEmpty() &&
        lines(mapPath()).filter("Zero").isEmpty());

  // a row without its number doesn't stop a new one from being numbered
  Rig n;
  n.open();
  table = tableOf(n);
  delete table->takeItem(rowOf(table, "Mine"), 0);
  n.dialog->findChild<QPushButton*>("addCategoryButton")->click();
  const int added = rowOf(table, "new");
  CHECK(added >= 0 && table->item(added, 0)->text().toInt() > 4);

  // Keep the IDs of special filters and removed entries out of new rows.
  Rig nearFilters;
  kit::write(datPath(), "9999|Last|0\n");
  nearFilters.factory.loadCategories();
  nearFilters.open();
  nearFilters.press("New category");
  nearFilters.ok();
  CHECK(lines(datPath()).contains("10011|New category|0"));

  Rig maximum;
  kit::write(datPath(), "1|Old|0\n4|Removed|0\n2147483647|High|0\n");
  maximum.factory.loadCategories();
  maximum.open();
  maximum.choose("Removed");
  maximum.press("Remove");
  maximum.press("New category");
  CHECK(maximum.current() == "New category");
  maximum.ok();
  CHECK(lines(datPath()).contains("5|New category|0"));
  CHECK(lines(datPath()).contains("2147483647|High|0"));
  CHECK(maximum.categoriesOf("B").empty() && maximum.categoriesOf("C").empty());

  // Saving an incomplete list must not remove assignments even in memory.
  Rig locked;
  const auto handle = ::CreateFileW(QDir::toNativeSeparators(mapPath()).toStdWString().c_str(),
                                    GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(handle != INVALID_HANDLE_VALUE);
  if (handle != INVALID_HANDLE_VALUE) {
    locked.factory.loadCategories();
    ::CloseHandle(handle);
    CHECK(!locked.factory.categoriesReadable());
    locked.open();
    locked.choose("Boots");
    locked.press("Remove");
    locked.driver.answers = {QMessageBox::Ok};
    locked.clickOK();
    CHECK(locked.dialog->isVisible() && locked.dialog->result() != QDialog::Accepted);
    QTest::keyClick(locked.dialog.get(), Qt::Key_Escape);
    CHECK(!locked.dialog->isVisible() && locked.dialog->result() == QDialog::Rejected);
    CHECK(locked.factory.categoryExists(2));
    CHECK(locked.categoriesOf("B") == std::set<int>({2}));
    CHECK(locked.filesUnchanged());
    locked.factory.loadCategories();
  }
}

// A file can become locked after both were loaded successfully. Keep the edits
// open on failure and the original catalogue visible even in the error loop.
void saveRetry()
{
  for (const auto& path : {datPath(), mapPath()}) {
    Rig r;
    r.open();
    r.choose("Armour");
    r.press("Remove");
    r.choose("Mine");
    r.type("Renamed");
    int saves = 0;
    QObject::connect(&r.factory, &CategoryFactory::categoriesSaved, r.dialog.get(), [&] {
      ++saves;
      CHECK(!r.factory.categoryExists(1));
      CHECK(r.factory.resolveNexusID(54) == 0);
      CHECK(r.categoriesOf("A") == std::set<int>({2}));
    });
    const auto unchanged = [&] {
      CHECK(saves == 0);
      CHECK(r.factory.categoryExists(1) && r.factory.isDescendantOf(2, 1));
      CHECK(r.factory.getCategoryNameByID(4) == "Mine");
      CHECK(r.factory.resolveNexusID(54) == 1);
      CHECK(r.categoriesOf("A") == std::set<int>({1, 2}));
      CHECK(r.categoriesOf("B") == std::set<int>({2}));
    };
    const auto held = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                                    GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    if (held == INVALID_HANDLE_VALUE) {
      continue;
    }
    r.driver.answers = {QMessageBox::Ok};
    r.driver.beforeAnswer = unchanged;
    if (path == datPath()) {
      auto* ok = r.dialog->findChild<QDialogButtonBox*>("buttonBox")->button(QDialogButtonBox::Ok);
      ok->setFocus();
      QTest::keyClick(ok, Qt::Key_Return);
      CHECK(r.dialog->focusWidget() == ok);
    } else {
      QDialog* base = r.dialog.get();
      base->done(QDialog::Accepted);
      CHECK(r.dialog->focusWidget() == r.nameEdit());
    }
    ::CloseHandle(held);
    r.driver.beforeAnswer = {};
    CHECK(r.driver.texts.size() == 1);
    CHECK(r.dialog->isVisible() && r.dialog->result() != QDialog::Accepted);
    CHECK(r.shape() == "Boots Renamed Weapons" && r.nameEdit()->text() == "Renamed");
    unchanged();
    CHECK(r.filesUnchanged());

    r.ok();
    CHECK(saves == 1 && !r.dialog->isVisible());
    CHECK(lines(datPath()) == QStringList({"2|Boots|0", "3|Weapons|0", "4|Renamed|0"}));
    CHECK(lines(mapPath()).contains("-1|Armour|54"));
    r.factory.loadCategories();
    CHECK(!r.factory.categoryExists(1) && r.factory.resolveNexusID(54) == 0);
    CHECK(r.factory.getCategoryNameByID(4) == "Renamed");
    CHECK(r.categoriesOf("A") == std::set<int>({2}));
  }
}

void storedNames()
{
  Rig r;
  r.open();
  r.choose("Boots");
  r.nameEdit()->selectAll();
  r.nameEdit()->insert("Foot|wear\nItems");
  r.settle();
  CHECK(r.nameEdit()->text() == "Footwear Items");
  r.choose("Mine");
  r.type("| |");
  auto* table = tableOf(r);
  setMappings(table, rowOf(table, "Weapons"),
              {mapping({"| |", 88}), mapping({"Good|\rName", 89})});
  r.ok();
  CHECK(lines(datPath()).contains("2|Footwear Items|1"));
  CHECK(lines(datPath()).contains("4|New category|0"));
  CHECK(lines(mapPath()).filter("|88").isEmpty());
  CHECK(lines(mapPath()).contains("3|Good Name|89"));
  CHECK(r.factory.resolveNexusID(88) == 0);
  CHECK(r.factory.getCategoryNameByID(2) == "Footwear Items");
  r.factory.loadCategories();
  CHECK(r.factory.getCategoryNameByID(2) == "Footwear Items");
  CHECK(r.factory.getCategoryNameByID(4) == "New category");
  CHECK(r.factory.resolveNexusID(89) == 3);
}

// a Nexus answer over such rows: assignments are kept by number, name or the one letter
// label of an old drag and drop, unknown ones once, and namesakes are given nobody
void oddRefresh()
{
  Rig r;
  kit::write(datPath(), "1|Armour|0\n2|Boots|0\n3|Weapons|0\n4|Mine|0\n5|Potions|0\n"
                        "6|Potions|0\n7|Hats|0\n");
  kit::write(mapPath(), "");
  r.factory.loadCategories();
  r.open();
  QTableWidget* table = tableOf(r);
  delete table->takeItem(rowOf(table, "Armour"), 0);   // no number
  table->item(rowOf(table, "Boots"), 1)->setText("");  // no name
  delete table->takeItem(rowOf(table, "Weapons"), 3);  // no mapping cell
  // a mapping of a refreshed name under another number: that row keeps it
  setMappings(table, rowOf(table, "Mine"),
              {mapping({"only"}), mapping({"Swords", 999}), mapping({"Old", 500}),
               mapping({"Older", 501}), mapping({"Old", 500})});
  // one of two namesakes has the old one letter label
  const int labelled = rowOf(table, "Potions") + 1;
  CHECK(table->item(labelled, 1)->text() == "Potions");
  setMappings(table, labelled, {mapping({"P", 888})});
  r.dialog->setNexusRequest(2);
  r.dialog->nxmGameInfoAvailable(
      "skyrimse", {},
      answer({{"Swords", 36}, {"Potions", 90}, {"Twin", 70}, {"Twin", 71}}), 2);
  r.settle();
  const auto ids = [table](int row) {
    QList<int> result;
    for (const QVariant& e : table->item(row, 3)->data(Qt::UserRole).toList()) {
      result << e.toList().value(1).toInt();
    }
    return result;
  };
  CHECK(ids(rowOf(table, "Mine")) == QList<int>({500, 501, 36}));
  CHECK(ids(labelled) == QList<int>({90}));
  for (int row = 0; row < table->rowCount(); ++row) {
    CHECK(table->item(row, 3) != nullptr &&
          !table->item(row, 3)->text().contains("Twin"));
  }
}

// importing over rows without a mapping cell or with broken mappings
void oddImport()
{
  Rig r;
  r.open();
  r.dialog->setNexusRequest(1);
  r.dialog->nxmGameInfoAvailable(
      "skyrimse", {}, answer({{"Weapons", 40}, {"Potions", 90}, {"Boots", 55}}), 1);
  r.settle();
  QTableWidget* table = tableOf(r);
  delete table->takeItem(rowOf(table, "Weapons"), 3);
  setMappings(table, rowOf(table, "Armour"),
              {mapping({"only"}), mapping({"Moved", 90})});
  setMappings(table, rowOf(table, "Boots"), {});
  r.driver.imports = {"merge"};
  r.press("Import…");
  CHECK(r.mappingsOf("Weapons") == QStringList({"40"}));
  CHECK(r.mappingsOf("Boots") == QStringList({"55"}));
  // 90 already belongs to a category: no second one is made for it
  CHECK(r.shape() == "Armour(Boots) Mine Weapons");
  setMappings(table, rowOf(table, "Armour"), {mapping({"only"})});
  r.driver.imports = {"merge"};
  r.press("Import…");
  CHECK(r.shape() == "Armour(Boots) Mine Potions Weapons");
  CHECK(r.mappingsOf("Potions") == QStringList({"90"}));
}

// the cards over data that changed under them
void staleCards()
{
  Rig r;
  r.open();
  QTableWidget* table = tableOf(r);
  // a row without a number isn't listed; categories inside each other are top ones
  table->item(rowOf(table, "Mine"), 0)->setText("0");
  table->item(rowOf(table, "Armour"), 2)->setData(Qt::DisplayRole, 2);
  r.settle();
  CHECK(r.shape() == "Armour Boots Weapons");
  // mappings cut short, without a number or a name, or repeated aren't shown
  setMappings(table, rowOf(table, "Armour"),
              {mapping({"only"}), mapping({"Bad", "x"}), mapping({" ", 5}),
               mapping({"Armour", 54}), mapping({"Again", 54}), mapping({"Other", 55})});
  r.choose("Weapons");
  CHECK(r.mappingsOf("Armour") == QStringList({"54", "55"}));
  // one of two taken off
  const auto takeOff = [&]() -> QToolButton* {
    for (auto* b : r.dialog->findChildren<QToolButton*>()) {
      if (b->toolTip() == "Take this Nexus category off" && b->isVisible()) {
        return b;
      }
    }
    return nullptr;
  };
  CHECK(takeOff() != nullptr);
  takeOff()->click();
  r.settle();
  CHECK(r.mappingsOf("Armour") == QStringList({"55"}));
  // a category without its mapping cell gets one when a Nexus category is chosen
  delete table->takeItem(rowOf(table, "Weapons"), 3);
  r.choose("Armour");
  r.choose("Weapons");
  r.pick(r.picker(), "Swords");
  CHECK(r.mappingsOf("Weapons") == QStringList({"36"}));
  // a card's button after its category went, before the cards were drawn again
  r.choose("Armour");
  QToolButton* stale = takeOff();
  CHECK(stale != nullptr);
  table->removeRow(rowOf(table, "Armour"));
  stale->click();
  r.settle();
  CHECK(r.shape() == "Boots Weapons");
  // and the menu of one that went: nothing is offered
  const QPoint pos = r.tree()->visualItemRect(r.item("Weapons")).center();
  table->removeRow(rowOf(table, "Weapons"));
  r.driver.menuEntries.clear();
  emit r.tree()->customContextMenuRequested(pos);
  r.settle();
  CHECK(r.driver.menuEntries.isEmpty());
  CHECK(r.shape() == "Boots");
}

// the import window: its two groups are named, and with neither choice there is none
void importWindow()
{
  CategoryImportDialog dialog(nullptr);
  QStringList headings;
  for (auto* l : dialog.findChildren<QLabel*>("fluentCardTitle")) {
    headings << l->text();
  }
  CHECK(headings == QStringList({"MO2 category list", "Nexus mappings"}));
  CHECK(dialog.strategy() == CategoryImportDialog::Merge);
  auto* assign = dialog.findChild<QCheckBox*>("assignOption");
  auto* remap  = dialog.findChild<QCheckBox*>("remapOption");
  CHECK(dialog.assign() && remap->isEnabled() && !dialog.remap());
  remap->click();
  CHECK(dialog.remap());
  assign->setChecked(false);
  CHECK(!remap->isEnabled() && !dialog.remap());
  assign->setChecked(true);
  CHECK(remap->isEnabled() && !dialog.remap());
  remap->click();
  dialog.findChild<QRadioButton*>("replaceOption")->setChecked(true);
  CHECK(!remap->isEnabled() && !dialog.remap());
  dialog.findChild<QRadioButton*>("mergeOption")->setChecked(true);
  CHECK(remap->isEnabled() && !dialog.remap());
  dialog.findChild<QButtonGroup*>("strategyGroup")->setExclusive(false);
  for (auto* radio : dialog.findChildren<QRadioButton*>()) {
    radio->setAutoExclusive(false);
    radio->setChecked(false);
  }
  CHECK(dialog.strategy() == CategoryImportDialog::None);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("categoriesdialog_test");
  g_root = kit::scratch("categoriesdialog");
  app.setProperty("dataPath", g_root);
  MOBase::TutorialManager::init(QString(), nullptr);
  Settings settings(g_root + "/settings/ModOrganizer.ini", true);
  Driver driver;
  g_driver = &driver;

  const std::pair<const char*, void (*)()> parts[] = {
      {"showing", showing},   {"editing", editing},         {"removing", removing},
      {"menus", menus},       {"tableCommands", tableCommands},
      {"mappings", mappings}, {"nexusAnswer", nexusAnswer}, {"importing", importing},
      {"oddFiles", oddFiles}, {"parentColumn", parentColumn}, {"brokenRows", brokenRows},
      {"saveRetry", saveRetry}, {"storedNames", storedNames},
      {"oddRefresh", oddRefresh}, {"oddImport", oddImport}, {"staleCards", staleCards},
      {"interfaceMappings", interfaceMappings}, {"bugfixMappings", bugfixMappings},
      {"nexusNames", nexusNames},
      {"importWindow", importWindow}};
  const QByteArray only = qgetenv("MO2R_CD_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  TestMod::collection().clear();
  TestMod::reindex();
  return kit::finish("categoriesdialog_test");
}
