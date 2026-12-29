// MO2 Revamped: tests for modinfodialog.cpp and modinfodialogimages.cpp (not shipped), the mod
// information window and its Images page: which pages a mod gets and in what order, the files
// each page is given (also of a folder that is gone), saving the mod when leaving it (Close,
// Esc, Page Up and Down, a page opening another mod) and staying when a page objects, the
// unsaved comment, the Delete key, the mod's card, and listing, filtering and showing the
// pictures of a mod without ever writing to them. The real window layout, the real Notes and
// Images pages on real files; the other pages, the core, the mods and the settings are
// stand-ins (modinfodialog_fakes.h). Both sources are part of this source: Explorer and the
// browser are stand-ins. Offscreen platform: the clipboard is the process's own.
// Build and run: coverage.ps1 -Only organizer -OnlyTests modinfodialog_test
#include "filerenamer.h"
#include "modinfodialogfwd.h"
#include "modinfodialogtab.h"
#include <tutorabledialog.h>

#include <filterwidget.h>

#include <QImage>
#include <QPainter>
#include <QScrollBar>

#include <functional>

// the window's pages and the Images page's own parts are looked at
#define private public
#include "modinfodialog.h"
#include "modinfodialogimages.h"
#undef private

#include "fluentdialogs.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"
#include "texteditor.h"
#include "ui_modinfodialog.h"

#include <tutorialmanager.h>
#include <utility.h>

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QHelpEvent>
#include <QImageReader>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPluginLoader>
#include <QProcess>
#include <QSignalSpy>
#include <QTabBar>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QWheelEvent>

#include <Windows.h>

#include "ddsstandin.h"
Q_IMPORT_PLUGIN(DdsStandIn)

void setExceptionHandlers() {}

namespace FluentDialogs
{
void keepRhiContentInside(QWidget*) {}
}  // namespace FluentDialogs

namespace
{
QStringList g_explored;
QStringList g_opened;
}  // namespace

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
void Open(const QUrl& url)
{
  g_opened << url.toString();
}
}  // namespace testshell

#define shell testshell
#include "modinfodialog.cpp"
#include "modinfodialogimages.cpp"
#undef shell

// the Categories page (its header comes with modinfodialog.cpp): only noted
CategoriesTab::CategoriesTab(ModInfoDialogTabContext cx) : ModInfoDialogTab(std::move(cx))
{}
void CategoriesTab::clear()
{
  ++fake::page(ModInfoTabIDs::Categories).clears;
}
void CategoriesTab::update()
{
  ++fake::page(ModInfoTabIDs::Categories).updates;
  setHasData(fake::page(ModInfoTabIDs::Categories).data);
}
bool CategoriesTab::canHandleSeparators() const
{
  return true;
}
bool CategoriesTab::usesOriginFiles() const
{
  return false;
}

namespace
{
QString g_root;
using Id = ModInfoTabIDs;

QString modDir(const QString& name)
{
  return g_root + "/mods/" + name;
}

ModInfo::Ptr makeMod(const QString& name)
{
  auto m    = ModInfo::Ptr::create();
  m->m_name = name;
  m->m_path = modDir(name);
  QDir().mkpath(m->m_path);
  ModInfo::s_mods.push_back(m);
  return m;
}

struct Rig
{
  OrganizerCore core;
  PluginContainer plugins;
  QWidget window;
  ModListView* view;

  Rig()
  {
    ModInfo::s_mods.clear();
    fake::pages.clear();
    fake::calls.clear();
    fake::noID.clear();
    fake::onFed = nullptr;
    g_explored.clear();
    g_opened.clear();
    Settings::s_instance = &core.m_settings;
    view                 = new ModListView(&window);
    QDir(g_root + "/mods").removeRecursively();
    fake::page(Id::TextFiles).wants = ".txt";
    fake::page(Id::IniFiles).wants  = ".ini";
    fake::page(Id::Esps).wants      = ".esp";
    fake::page(Id::Conflicts).separators = false;
  }
};

// the window while exec() runs: the script, then it is closed if still open
void run(ModInfoDialog& dialog, const std::function<void()>& script)
{
  QTimer::singleShot(0, &dialog, [&] {
    script();
    for (auto& p : fake::pages) {
      p.close = true;
    }
    if (dialog.isVisible()) {
      dialog.close();
    }
  });
  dialog.exec();
}

QTabWidget* tabs(QDialog& d)
{
  return d.findChild<QTabWidget*>("tabWidget");
}

QStringList shownPages(QDialog& d)
{
  QStringList names;
  for (int i = 0; i < tabs(d)->count(); ++i) {
    names << tabs(d)->widget(i)->objectName();
  }
  return names;
}

QString current(QDialog& d)
{
  return tabs(d)->currentWidget()->objectName();
}

QPushButton* button(QDialog& d, const char* name)
{
  return d.findChild<QPushButton*>(name);
}

const QStringList AllPages{"tabText",       "tabIni",   "tabImages",
                           "tabESPs",       "tabConflicts", "tabCategories",
                           "tabNexus",      "tabNotes", "tabFiles"};

// ---- the window

void pagesAndFiles()
{
  Rig r;
  auto mod = makeMod("A");
  kit::write(modDir("A") + "/readme.txt");
  kit::write(modDir("A") + "/deep/folder/settings.ini");
  kit::write(modDir("A") + "/A.esp");
  kit::write(modDir("A") + "/other.bin");
  r.core.m_directory.origins["A"] = {};

  ModInfoDialog d(r.core, r.plugins, mod, r.view);
  run(d, [&] {
    CHECK(d.windowTitle() == "A");
    CHECK(shownPages(d) == AllPages);
    CHECK(fake::page(Id::TextFiles).fed == QStringList{"readme.txt"});
    CHECK(fake::page(Id::IniFiles).fed == QStringList{"settings.ini"});
    CHECK(fake::page(Id::Esps).fed == QStringList{"A.esp"});
    for (const Id id : {Id::TextFiles, Id::IniFiles, Id::Esps, Id::Conflicts, Id::Nexus,
                        Id::Filetree}) {
      CHECK(fake::page(id).clears == 1 && fake::page(id).updates == 1);
      CHECK(fake::page(id).mods == QStringList{"A"});
      CHECK(fake::page(id).restores == 1);
    }
    // the open page was activated
    CHECK(fake::page(Id::TextFiles).firsts == 1);
    auto* title    = d.findChild<QLabel*>("modInfoPageTitle");
    auto* subtitle = d.findChild<QLabel*>("modInfoPageSubtitle");
    QStringList seen;
    for (int i = 0; i < tabs(d)->count(); ++i) {
      tabs(d)->setCurrentIndex(i);
      seen << subtitle->text();
      CHECK(title->text() == tabs(d)->tabText(i));
    }
    seen.removeDuplicates();
    CHECK(seen.size() == 9);
    // a page is activated the first time it is shown, selected every time
    tabs(d)->setCurrentIndex(0);
    CHECK(fake::page(Id::TextFiles).firsts == 1);
    CHECK(fake::page(Id::TextFiles).selections >= 2);

    // a page asking for the focus is shown
    static_cast<FakeTab*>(fake::page(Id::Conflicts).tab)->askFocus();
    CHECK(current(d) == "tabConflicts");
    d.selectTab(Id::Filetree);
    CHECK(current(d) == "tabFiles");

    // the Delete key goes to the open page only
    for (QShortcut* s : d.findChildren<QShortcut*>()) {
      if (s->key() == QKeySequence(QKeySequence::Delete)) {
        emit s->activated();
      }
    }
    CHECK(fake::page(Id::Filetree).deletes == 1);
    CHECK(fake::page(Id::TextFiles).deletes == 0);

    // a page without anything is greyed in the list, and again not when it has
    auto* text = static_cast<FakeTab*>(fake::page(Id::TextFiles).tab);
    text->data(false);
    CHECK(tabs(d)->tabBar()->tabTextColor(0).isValid());
    text->data(true);
  });
  CHECK(!d.isVisible());
  // closing saved the mod, told the list and kept every page's layout
  CHECK(fake::calls.contains("save A []"));
  CHECK(fake::calls.contains("disk A") && fake::calls.contains("changed 0"));
  CHECK(fake::page(Id::Filetree).saves == 1);
  CHECK(r.core.m_settings.m_geometry.tabOrder == AllPages.join(' '));
  CHECK(QFileInfo(modDir("A") + "/readme.txt").size() == 1);
}

void kindsOfMods()
{
  Rig r;
  auto plain = makeMod("A");
  auto dlc   = makeMod("DLC");
  dlc->m_flags = {ModInfo::FLAG_FOREIGN};
  auto sep     = makeMod("Gear_separator");
  sep->m_flags = {ModInfo::FLAG_SEPARATOR};
  auto gone    = makeMod("Gone");
  QDir(modDir("Gone")).removeRecursively();
  kit::write(modDir("DLC") + "/game.txt");
  fake::page(Id::Conflicts).unmanaged = true;
  fake::page(Id::Filetree).unmanaged  = true;

  {
    ModInfoDialog d(r.core, r.plugins, dlc, r.view);
    run(d, [&] {
      CHECK(shownPages(d) == QStringList({"tabConflicts", "tabFiles"}));
      // no page takes files: the folder (the game's data) isn't scanned
      CHECK(fake::page(Id::TextFiles).fed.isEmpty());
    });
    // pages are missing, so the saved order isn't touched
    CHECK(r.core.m_settings.m_geometry.tabOrder.isEmpty());
  }
  {
    ModInfoDialog d(r.core, r.plugins, sep, r.view);
    run(d, [&] {
      CHECK(d.windowTitle() == "Gear");
      CHECK(shownPages(d) == QStringList({"tabCategories", "tabNotes"}));
    });
  }
  {
    // a folder deleted in Explorer: logged, the window opens
    kit::logLines().clear();
    ModInfoDialog d(r.core, r.plugins, gone, r.view);
    run(d, [&] {
      CHECK(shownPages(d) == AllPages);
      CHECK(kit::logHas("can't list the files"));
    });
  }
  {
    // a game without plugins has no ESPs page; its place in the order is kept
    r.core.m_features.plugins = false;
    ModInfoDialog d(r.core, r.plugins, plain, r.view);
    run(d, [&] {
      CHECK(!shownPages(d).contains("tabESPs") && shownPages(d).size() == 8);
    });
    CHECK(r.core.m_settings.m_geometry.tabOrder.split(' ').size() == 9);
    CHECK(r.core.m_settings.m_geometry.tabOrder.endsWith(" tabESPs"));
  }
}

void orderAndFirstPage()
{
  Rig r;
  auto mod = makeMod("A");
  const QString order =
      "tabNotes tabText tabIni tabImages tabESPs tabConflicts tabCategories tabNexus tabFiles";
  r.core.m_settings.m_geometry.tabOrder = order;
  {
    ModInfoDialog d(r.core, r.plugins, mod, r.view);
    run(d, [&] {
      CHECK(shownPages(d).join(' ') == order);
      // moving a page keeps the window working
      tabs(d)->tabBar()->moveTab(0, 2);
      tabs(d)->setCurrentIndex(2);
      CHECK(current(d) == "tabNotes");
    });
    CHECK(r.core.m_settings.m_geometry.tabOrder.startsWith("tabText tabIni tabNotes"));
  }
  {
    // an order that doesn't name every page isn't used
    r.core.m_settings.m_geometry.tabOrder = "tabNotes tabText";
    kit::logLines().clear();
    ModInfoDialog d(r.core, r.plugins, mod, r.view);
    run(d, [&] {
      CHECK(shownPages(d) == AllPages);
      CHECK(kit::logHas("can't sort tabs"));
    });
  }
  {
    // the last page used had nothing to list: the first with something is opened,
    // and the saved one stays
    r.core.m_settings.m_widgets.index = 0;
    fake::page(Id::TextFiles).data    = false;
    fake::page(Id::IniFiles).data     = false;
    ModInfoDialog d(r.core, r.plugins, mod, r.view);
    run(d, [&] {
      CHECK(current(d) == "tabESPs" || current(d) == "tabConflicts");
    });
    CHECK(r.core.m_settings.m_widgets.index == 0);
    fake::page(Id::TextFiles).data = true;
    fake::page(Id::IniFiles).data  = true;
  }
  {
    // asked for a page before it opens: that one, whatever was last used
    ModInfoDialog d(r.core, r.plugins, mod, r.view);
    d.selectTab(Id::Nexus);
    run(d, [&] {
      CHECK(current(d) == "tabNexus");
    });
  }
}

void leaving()
{
  Rig r;
  auto a = makeMod("A");
  auto b = makeMod("B");
  auto* comments = static_cast<QLineEdit*>(nullptr);

  // a page with unsaved changes says no: the window stays, nothing is saved
  {
    ModInfoDialog d(r.core, r.plugins, a, r.view);
    QSignalSpy changed(&d, &ModInfoDialog::modChanged);
    run(d, [&] {
      fake::page(Id::IniFiles).close = false;
      button(d, "close")->click();
      CHECK(d.isVisible());
      QTest::keyClick(&d, Qt::Key_Escape);
      CHECK(d.isVisible());
      d.close();
      CHECK(d.isVisible());
      button(d, "nextMod")->click();
      static_cast<FakeTab*>(fake::page(Id::TextFiles).tab)->openMod("B");
      CHECK(d.windowTitle() == "A" && changed.isEmpty());
      CHECK(fake::calls.filter("save A").isEmpty());
      CHECK(fake::calls.filter("refused by 1").size() == 5);
    });
  }

  // a comment typed and not yet finished is saved by Page Down, and by Esc
  fake::calls.clear();
  {
    ModInfoDialog d(r.core, r.plugins, a, r.view);
    QSignalSpy changed(&d, &ModInfoDialog::modChanged);
    d.selectTab(Id::Notes);
    run(d, [&] {
      d.activateWindow();
      comments = d.findChild<QLineEdit*>("comments");
      comments->setFocus();
      QCoreApplication::processEvents();
      QTest::keyClicks(comments, "first");
      CHECK(a->m_comments.isEmpty());
      button(d, "nextMod")->click();
      CHECK(a->m_comments == "first");
      CHECK(fake::calls.contains("save A [first]"));
      CHECK(d.windowTitle() == "B" && changed.size() == 1);
      CHECK(changed.value(0).value(0).toUInt() == 1);
      CHECK(comments->text().isEmpty() && b->m_comments.isEmpty());

      // no mod below the last one
      fake::calls.clear();
      button(d, "nextMod")->click();
      CHECK(d.windowTitle() == "B" && fake::calls.isEmpty());

      comments->setFocus();
      QCoreApplication::processEvents();
      QTest::keyClicks(comments, "second");
      QTest::keyClick(&d, Qt::Key_Escape);
      CHECK(!d.isVisible());
      CHECK(b->m_comments == "second");
    });
    CHECK(fake::calls.contains("save B [second]"));
    CHECK(a->m_comments == "first");
  }

  // back up with Page Up, and a page opening another mod
  fake::calls.clear();
  {
    ModInfoDialog d(r.core, r.plugins, b, r.view);
    run(d, [&] {
      button(d, "previousMod")->click();
      CHECK(d.windowTitle() == "A");
      CHECK(fake::calls.contains("save B [second]"));
      button(d, "previousMod")->click();
      CHECK(d.windowTitle() == "A");
      static_cast<FakeTab*>(fake::page(Id::TextFiles).tab)->openMod("B");
      CHECK(d.windowTitle() == "B");
      CHECK(fake::calls.contains("save A [first]"));
      kit::logLines().clear();
      static_cast<FakeTab*>(fake::page(Id::TextFiles).tab)->openMod("Nobody");
      CHECK(d.windowTitle() == "B" && kit::logHas("failed to resolve mod name"));

      // Page Down is the text's own key inside an editor
      QShortcut* next = nullptr;
      for (QShortcut* s : d.findChildren<QShortcut*>()) {
        if (s->key() == QKeySequence(QKeySequence::MoveToNextPage)) {
          next = s;
        }
      }
      CHECK(next != nullptr);
      d.selectTab(Id::Notes);
      d.activateWindow();
      d.findChild<QWidget*>("notes")->setFocus();
      QCoreApplication::processEvents();
      CHECK(next && !next->isEnabled());
      d.findChild<QLineEdit*>("comments")->setFocus();
      QCoreApplication::processEvents();
      CHECK(next && next->isEnabled());
      d.selectTab(Id::TextFiles);
      fake::calls.clear();
      for (QShortcut* s : d.findChildren<QShortcut*>()) {
        if (s->key() == QKeySequence(QKeySequence::MoveToPreviousPage)) {
          emit s->activated();
        }
      }
      CHECK(d.windowTitle() == "A");
      if (next) {
        emit next->activated();
      }
      CHECK(d.windowTitle() == "B");
    });
  }
}

void originChanges()
{
  Rig r;
  auto a = makeMod("A");
  r.core.m_directory.origins["A"].id = 7;
  fake::page(Id::Categories).originFiles = false;
  ModInfoDialog d(r.core, r.plugins, a, r.view);
  QSignalSpy modified(&d, &ModInfoDialog::originModified);
  run(d, [&] {
    auto* files = static_cast<FakeTab*>(fake::page(Id::Filetree).tab);
    const int text  = fake::page(Id::TextFiles).updates;
    const int categories = fake::page(Id::Categories).updates;
    files->originChanged();
    CHECK(modified.size() <= 1);
    CHECK(fake::page(Id::TextFiles).updates == text + 1);
    CHECK(fake::page(Id::Categories).updates == categories);
    // unsaved text elsewhere: the pages aren't reloaded over it
    fake::page(Id::IniFiles).close = false;
    files->originChanged();
    CHECK(fake::page(Id::TextFiles).updates == text + 1);
  });

  // a disabled mod has no origin to announce
  r.core.m_directory.origins["A"].disabled = true;
  ModInfoDialog off(r.core, r.plugins, a, r.view);
  QSignalSpy none(&off, &ModInfoDialog::originModified);
  run(off, [&] {
    static_cast<FakeTab*>(fake::page(Id::Filetree).tab)->originChanged();
    CHECK(none.isEmpty());
  });
}

void card()
{
  Rig r;
  auto a       = makeMod("A");
  a->m_version = "1.2";
  a->m_nexus   = 42;
  auto b       = makeMod("B");
  auto dlc     = makeMod("DLC");
  dlc->m_flags = {ModInfo::FLAG_FOREIGN};
  fake::page(Id::Conflicts).unmanaged = true;
  auto over         = makeMod("Overwrite");
  over->m_overwrite = true;
  const auto texts  = [](QDialog& d) {
    QStringList s;
    for (QLabel* l : d.findChildren<QLabel*>()) {
      s << l->text();
    }
    return s.join('\n');
  };
  const auto tool = [](QDialog& d, const QString& tip) -> QToolButton* {
    for (QToolButton* b : d.findChildren<QToolButton*>()) {
      if (b->toolTip() == tip) {
        return b;
      }
    }
    return nullptr;
  };
  {
    ModInfoDialog d(r.core, r.plugins, a, r.view);
    run(d, [&] {
      // the card is narrow: a line may break after a dot, not inside a fact
      const QString nb = QString::fromUtf8("\xc2\xa0");
      CHECK(texts(d).contains("Version" + nb + "1.2"));
      CHECK(texts(d).contains("Active" + nb + QString::fromUtf8("\xc2\xb7") +
                              " Priority" + nb + "3"));
      QToolButton* folder = tool(d, "Open the mod's folder");
      QToolButton* page   = tool(d, "Open the mod's page");
      QToolButton* copy   = tool(d, "Copy the mod's name");
      CHECK(folder && page && copy);
      if (!(folder && page && copy)) {
        return;
      }
      folder->click();
      CHECK(g_explored == QStringList{modDir("A")});
      page->click();
      CHECK(g_opened == QStringList{"https://example.invalid/SkyrimSE/mods/42"});
      a->m_url = QUrl("https://example.invalid/custom");
      page->click();
      CHECK(g_opened.value(1) == "https://example.invalid/custom");
      copy->click();
      CHECK(QApplication::clipboard()->text() == "A");
      // without a page there is nothing to open
      button(d, "nextMod")->click();
      CHECK(!page->isEnabled());
      CHECK(texts(d).contains("Inactive"));
    });
  }
  {
    ModInfoDialog d(r.core, r.plugins, dlc, r.view);
    run(d, [&] {
      CHECK(texts(d).contains("Not managed by Mod Organizer"));
    });
  }
  {
    ModInfoDialog d(r.core, r.plugins, over, r.view);
    run(d, [&] {
      CHECK(texts(d).contains("Files outside any mod"));
    });
  }
}

// ---- the Images page

QByteArray digest(const QString& dir)
{
  QCryptographicHash hash(QCryptographicHash::Sha1);
  QStringList files = QDir(dir).entryList(QDir::Files, QDir::Name);
  for (const QString& f : files) {
    hash.addData(f.toUtf8());
    hash.addData(kit::read(dir + "/" + f));
  }
  return hash.result();
}

void picture(const QString& path, int w, int h, Qt::GlobalColor color)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QImage image(w, h, QImage::Format_RGB32);
  image.fill(color);
  CHECK(image.save(path));
}

void images()
{
  Rig r;
  auto a = makeMod("A");
  auto b = makeMod("B");
  const QString dir = modDir("A");
  for (int i = 0; i < 12; ++i) {
    picture(dir + QString("/shot%1.png").arg(i, 2, 10, QChar('0')), 40 + i, 30, Qt::red);
  }
  picture(dir + "/photo.jpg", 400, 100, Qt::blue);
  // an SVG called .png is not read as one, whatever it names
  kit::write(dir + "/zz_evil.png",
             "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"9\" height=\"9\">"
             "<image href=\"\\\\server\\share\\x.png\"/></svg>");
  kit::write(dir + "/zz_texture.dds", "not really");
  kit::write(dir + "/vector.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\"/>");
  const QByteArray before = digest(dir);
  r.plugins.previews.suffixes = {"png"};
  const bool dds = QImageReader::supportedImageFormats().contains("dds");

  ModInfoDialog d(r.core, r.plugins, a, r.view);
  d.selectTab(Id::Images);
  run(d, [&] {
    auto* thumbs  = d.findChild<QWidget*>("imagesThumbnails");
    auto* path    = d.findChild<QLineEdit*>("imagesPath");
    auto* size    = d.findChild<QLabel*>("imagesSize");
    auto* filter  = d.findChild<QLineEdit*>("imagesFilter");
    auto* bar     = d.findChild<QScrollBar*>("imagesScrollerVBar");
    auto* explore = d.findChild<QToolButton*>("imagesExplore");
    auto* preview = d.findChild<QToolButton*>("previewPluginButton");
    auto* showDds = d.findChild<QCheckBox*>("imagesShowDDS");
    CHECK(thumbs && path && size && filter && bar && explore && preview && showDds);
    if (!(thumbs && path && size && filter && bar && explore && preview && showDds)) {
      return;
    }
    QCoreApplication::processEvents();
    const auto file = [&] {
      return QFileInfo(QDir::fromNativeSeparators(path->text())).fileName();
    };
    CHECK(path->text().isEmpty() && !explore->isEnabled() && !preview->isEnabled());

    const auto key = [&](Qt::Key k) {
      QTest::keyClick(thumbs, k);
      return file();
    };
    CHECK(key(Qt::Key_Home) == "photo.jpg");
    CHECK(size->text().startsWith("400"));
    CHECK(explore->isEnabled() && !preview->isEnabled());
    CHECK(key(Qt::Key_Down) == "shot00.png");
    CHECK(preview->isEnabled());
    CHECK(key(Qt::Key_Up) == "photo.jpg");
    CHECK(key(Qt::Key_Up) == "photo.jpg");
    // Page Down and Up are the window's own keys, also over the pictures: the next mod
    // and back
    QTest::keyClick(thumbs, Qt::Key_PageDown);
    CHECK(d.windowTitle() == "B");
    QTest::keyClick(thumbs, Qt::Key_PageUp);
    CHECK(d.windowTitle() == "A");
    // the SVG in a .png: shown as unreadable, logged
    kit::logLines().clear();
    CHECK(key(Qt::Key_End) == "zz_evil.png");
    CHECK(kit::logHas("failed to load"));
    CHECK(size->text() == QString::fromUtf8("0 \xc3\x97 0"));
    CHECK(bar->value() > 0);
    CHECK(key(Qt::Key_Down) == "zz_evil.png");
    key(Qt::Key_Left);
    CHECK(file() == "zz_evil.png");
    thumbs->grab();

    // the button hands the picture to the preview plugins
    preview->click();
    CHECK(fake::calls.filter("preview ").size() == 1);
    CHECK(fake::calls.filter("zz_evil.png").size() == 1);
    explore->click();
    CHECK(g_explored.size() == 1 && g_explored[0].endsWith("zz_evil.png"));

    // the wheel scrolls, a click selects, only with the left button
    bar->setValue(0);
    const auto wheel = [&](QWidget* w, int delta) {
      QWheelEvent e(QPointF(5, 5), w->mapToGlobal(QPointF(5, 5)), QPoint(),
                    QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                    false);
      QApplication::sendEvent(w, &e);
    };
    wheel(thumbs, -120);
    CHECK(bar->value() == 1);
    wheel(bar, 120);
    CHECK(bar->value() == 0);
    const QPoint top(thumbs->width() / 2, 30);
    QTest::mouseClick(thumbs, Qt::RightButton, {}, top);
    CHECK(file() == "zz_evil.png");
    QTest::mouseClick(thumbs, Qt::LeftButton, {}, top);
    CHECK(file() == "photo.jpg");
    QTest::mouseClick(thumbs, Qt::LeftButton, {}, QPoint(1, 1));  // between pictures
    CHECK(file() == "photo.jpg");
    thumbs->grab();

    const auto tip = [&](const QPoint& at) {
      QHelpEvent e(QEvent::ToolTip, at, thumbs->mapToGlobal(at));
      QApplication::sendEvent(thumbs, &e);
      return QToolTip::text();
    };
    CHECK(tip(top).contains("photo.jpg"));
    tip(QPoint(0, 0));

    // filtering: the selection stays while it matches
    filter->setText("shot0");
    QTest::qWait(700);
    CHECK(path->text().isEmpty());
    CHECK(key(Qt::Key_Home) == "shot00.png");
    CHECK(key(Qt::Key_End) == "shot09.png");
    filter->setText("shot");
    QTest::qWait(700);
    CHECK(file() == "shot09.png");
    filter->setText("nothing at all");
    QTest::qWait(700);
    CHECK(path->text().isEmpty() && !explore->isEnabled());
    CHECK(d.findChild<QLabel*>("modInfoEmptyStateTitle")->text() == "No matching images");
    CHECK(filter->isVisible());
    key(Qt::Key_Home);
    key(Qt::Key_End);
    key(Qt::Key_Down);
    CHECK(path->text().isEmpty());
    filter->clear();
    QTest::qWait(700);
    CHECK(key(Qt::Key_Home) == "photo.jpg");

    // textures only when asked for
    if (dds) {
      CHECK(showDds->isEnabled());
      CHECK(key(Qt::Key_End) == "zz_evil.png");
      showDds->setChecked(true);
      CHECK(file() == "zz_evil.png");
      CHECK(key(Qt::Key_End) == "zz_texture.dds");
      showDds->setChecked(false);
      CHECK(path->text().isEmpty());
    }
    d.resize(1500, 900);
    QCoreApplication::processEvents();

    // a mod without pictures
    button(d, "nextMod")->click();
    CHECK(path->text().isEmpty());
    CHECK(d.findChild<QLabel*>("modInfoEmptyStateTitle")->text() ==
          "No images to display");
    CHECK(!bar->isEnabled());
  });
  // looking at pictures writes nothing
  CHECK(digest(dir) == before);
  CHECK(r.core.m_settings.m_widgets.checks.contains("imagesShowDDS"));
}

// the Images page of a window that is open
ImagesTab* imagesTab(ModInfoDialog& d)
{
  for (auto& info : d.m_tabs) {
    if (auto* tab = dynamic_cast<ImagesTab*>(info.tab.get())) {
      return tab;
    }
  }
  return nullptr;
}

// textures and the filter, the selection across them, a picture that can't be read and the
// scroll bar
void imagesMore()
{
  Rig r;
  auto a            = makeMod("A");
  auto one          = makeMod("One");
  const QString dir = modDir("A");
  // enough pictures that the last ones are never drawn until they are scrolled to
  for (int i = 0; i < 30; ++i) {
    picture(dir + QString("/shot%1.png").arg(i, 2, 10, QChar('0')), 40, 30, Qt::red);
  }
  kit::write(dir + "/tex_a.dds", "DDS a texture");
  kit::write(dir + "/zz_broken.png", "no picture at all");
  picture(modDir("One") + "/only.png", 20, 20, Qt::blue);
  CHECK(QImageReader::supportedImageFormats().contains("dds"));
  CHECK(QImageReader::supportedImageFormats().contains(""));

  ModInfoDialog d(r.core, r.plugins, a, r.view);
  d.selectTab(Id::Images);
  run(d, [&] {
    auto* tab     = imagesTab(d);
    auto* thumbs  = d.findChild<QWidget*>("imagesThumbnails");
    auto* path    = d.findChild<QLineEdit*>("imagesPath");
    auto* filter  = d.findChild<QLineEdit*>("imagesFilter");
    auto* bar     = d.findChild<QScrollBar*>("imagesScrollerVBar");
    auto* showDds = d.findChild<QCheckBox*>("imagesShowDDS");
    CHECK(tab && thumbs && path && filter && bar && showDds);
    if (!(tab && thumbs && path && filter && bar && showDds)) {
      return;
    }
    QCoreApplication::processEvents();
    const auto file = [&] {
      return QFileInfo(QDir::fromNativeSeparators(path->text())).fileName();
    };
    // narrow thumbnails: several fit
    auto* split = d.findChild<QSplitter*>("tabImagesSplitter");
    CHECK(split != nullptr);
    if (split) {
      split->setSizes({70, 900});
    }
    QCoreApplication::processEvents();
    const auto send = [&](Qt::Key k) {
      // straight to the pictures: as a key they get themselves
      QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier);
      QApplication::sendEvent(thumbs, &e);
      return file();
    };
    // the empty format name the plugin has is left out
    for (const QString& format : tab->m_supportedFormats) {
      CHECK(format.size() > 1);
    }

    // with nothing selected an arrow starts from the first picture
    thumbs->grab();
    CHECK(file().isEmpty());
    CHECK(send(Qt::Key_Down) == "shot01.png");

    // a picture that can't be read, jumped to before it was ever drawn: its
    // thumbnail is the warning
    CHECK(send(Qt::Key_End) == "zz_broken.png");
    thumbs->grab();
    const auto* broken = tab->m_files.selectedFile();
    CHECK(broken && broken->failed());
    CHECK(broken && !broken->thumbnail().isNull());
    // drawn again: still there, over the selection's colour, and not read again
    kit::logLines().clear();
    const QImage again = thumbs->grab().toImage();
    CHECK(!kit::logHas("failed to load"));
    const auto shown = tab->makeGeometry().imageRect(
        tab->m_files.selectedIndex() - std::size_t(bar->value()));
    CHECK(tab->m_theme.highlightBackgroundColor.rgb() !=
          tab->m_theme.backgroundColor.rgb());
    int selected = 0;
    for (int y = shown.top(); y <= shown.bottom(); ++y) {
      for (int x = shown.left(); x <= shown.right(); ++x) {
        selected += again.pixelColor(x, y).rgb() ==
                    tab->m_theme.highlightBackgroundColor.rgb();
      }
    }
    CHECK(again.rect().contains(shown) &&
          selected < shown.width() * shown.height() / 2);

    // the list scrolls back up with the selection
    CHECK(bar->value() > 0);
    const int page = bar->pageStep();
    CHECK(page >= 1);
    CHECK(send(Qt::Key_Home) == "shot00.png");
    CHECK(bar->value() == 0);
    // Page Down and Up, when the pictures get them (the window's own shortcuts take
    // them first), move by a page
    for (QShortcut* s : d.findChildren<QShortcut*>()) {
      s->setEnabled(false);
    }
    CHECK(send(Qt::Key_PageDown) ==
          QString("shot%1.png").arg(page, 2, 10, QChar('0')));
    CHECK(send(Qt::Key_PageUp) == "shot00.png");

    // textures are listed once asked for; the selection stays
    CHECK(showDds->isEnabled() && !showDds->isChecked());
    send(Qt::Key_Down);
    showDds->setChecked(true);
    CHECK(file() == "shot01.png");
    CHECK(!tab->m_files.isFiltered());
    CHECK(tab->m_files.size() == 32);
    bool texture = false;
    send(Qt::Key_Home);
    for (int i = 0; i < 32 && !texture; ++i) {
      texture = file() == "tex_a.dds";
      send(Qt::Key_Down);
    }
    CHECK(texture);
    thumbs->grab();

    // filtered and back: the selected picture stays selected
    filter->setText("shot2");
    QTest::qWait(700);
    CHECK(send(Qt::Key_End) == "shot29.png");
    CHECK(tab->m_files.size() == 10);
    filter->clear();
    QTest::qWait(700);
    CHECK(!tab->m_files.isFiltered() && tab->m_files.size() == 32);
    CHECK(file() == "shot29.png");
    // nothing matched, then everything again: nothing selected
    filter->setText("nothing at all");
    QTest::qWait(700);
    filter->clear();
    QTest::qWait(700);
    CHECK(file().isEmpty() && tab->m_files.selectedIndex() ==
                                  ImagesTabHelpers::BadIndex);

    // textures hidden again, also while filtering
    showDds->setChecked(false);
    filter->setText("tex");
    QTest::qWait(700);
    CHECK(tab->m_files.size() == 0);
    showDds->setChecked(true);
    CHECK(tab->m_files.size() == 1);
    filter->clear();
    QTest::qWait(700);

    // a click where a scroll bar out of range points before the first picture does
    // nothing
    send(Qt::Key_Home);
    bar->setRange(-5, 40);
    bar->setValue(-3);
    const QPoint top(thumbs->width() / 2, 30);
    QTest::mouseClick(thumbs, Qt::LeftButton, {}, top);
    CHECK(file() == "shot00.png");

    // one picture only: nothing to scroll, and a click under it selects nothing
    button(d, "nextMod")->click();
    CHECK(d.windowTitle() == "One");
    QCoreApplication::processEvents();
    CHECK(!bar->isEnabled() && bar->maximum() == 0);
    CHECK(send(Qt::Key_Home) == "only.png");
    tab->select(ImagesTabHelpers::BadIndex);
    const auto geo = tab->makeGeometry();
    QTest::mouseClick(thumbs, Qt::LeftButton, {},
                      geo.thumbRect(1).center());
    CHECK(file().isEmpty());
    QTest::mouseClick(thumbs, Qt::LeftButton, {}, geo.thumbRect(0).center());
    CHECK(file() == "only.png");
  });
}

// the picture shown large takes an image already read; the list of pictures says where
// each one is
void imageParts()
{
  using namespace ImagesTabHelpers;
  const QString dir = g_root + "/parts";
  picture(dir + "/green.png", 12, 12, Qt::green);
  kit::write(dir + "/bad.png", "bad");

  ScalableImage image;
  image.setColors(Qt::black, Qt::white);
  image.resize(40, 40);
  const auto middle = [&] {
    return image.grab().toImage().pixelColor(20, 20);
  };
  image.setImage(QImage(dir + "/green.png"));
  CHECK(middle() == QColor(Qt::green));
  // another file replaces it, one that can't be read shows nothing
  image.setImage(QImage(dir + "/bad.png"));
  CHECK(middle() != QColor(Qt::green));
  image.setImage(QImage());
  CHECK(middle() != QColor(Qt::green));
  CHECK(image.hasHeightForWidth() && image.heightForWidth(33) == 33);

  Files files;
  files.add(File(dir + "/green.png"));
  files.add(File(dir + "/bad.png"));
  File* first  = files.get(0);
  File* second = files.get(1);
  File other(dir + "/other.png");
  CHECK(files.indexOf(second) == 1);
  CHECK(files.indexOf(&other) == BadIndex);
  files.switchToFiltered();
  files.addFiltered(second);
  CHECK(files.size() == 1 && files.indexOf(second) == 0);
  CHECK(files.indexOf(first) == BadIndex);
  files.switchToAll();
  CHECK(files.size() == 2 && files.indexOf(second) == 1);
  files.select(1);
  CHECK(std::as_const(files).selectedFile() == second);
}

// what the window does with pages that come and go, are unknown or have no ID, and with a
// folder it can only read in part
void pagesOddities()
{
  Rig r;
  auto a      = makeMod("A");
  auto sep    = makeMod("Gear_separator");
  sep->m_flags = {ModInfo::FLAG_SEPARATOR};
  auto c      = makeMod("C");
  fake::noID  = {int(Id::Nexus)};
  const auto title = [](QDialog& d) {
    return d.findChild<QLabel*>("modInfoPageTitle")->text();
  };
  const auto subtitle = [](QDialog& d) {
    return d.findChild<QLabel*>("modInfoPageSubtitle")->text();
  };
  const QString general =
      "Inspect this mod's contents, metadata, and file conflicts.";

  {
    ModInfoDialog d(r.core, r.plugins, a, r.view);
    run(d, [&] {
      auto* t = tabs(d);
      // a page that gives no ID: the general line under its title
      for (int i = 0; i < t->count(); ++i) {
        if (t->widget(i)->objectName() == "tabNexus") {
          t->setCurrentIndex(i);
        }
      }
      CHECK(subtitle(d) == general);
      // a page that isn't there is only logged
      kit::logLines().clear();
      d.selectTab(static_cast<Id>(99));
      CHECK(current(d) == "tabNexus");
      CHECK(kit::logHas("can't switch to tab ID 99"));

      // the pages a mod hasn't go away and come back, in the order chosen; the page
      // shown stays when the next mod has it
      t->tabBar()->moveTab(7, 0);  // Notes first
      d.selectTab(Id::Notes);
      CHECK(current(d) == "tabNotes");
      d.setMod(ModInfo::s_mods[1]);
      d.update();
      CHECK(shownPages(d) == QStringList({"tabNotes", "tabCategories"}) ||
            shownPages(d) == QStringList({"tabCategories", "tabNotes"}));
      CHECK(current(d) == "tabNotes");
      CHECK(r.core.m_settings.m_geometry.tabOrder.startsWith("tabNotes "));
      d.setMod(ModInfo::s_mods[2]);
      d.update();
      CHECK(shownPages(d).size() == 9 && shownPages(d).first() == "tabNotes");
      CHECK(current(d) == "tabNotes");

      // a mod the list can't give is logged, the window stays on its own
      ModInfo::s_mods[0]->m_gone = true;
      kit::logLines().clear();
      d.setMod(QString("A"));
      CHECK(kit::logHas("is null"));
      CHECK(d.windowTitle() == "C");
      ModInfo::s_mods[0]->m_gone = false;

      // no mod above that can be left for: a page holds the window
      fake::page(Id::IniFiles).close = false;
      button(d, "previousMod")->click();
      CHECK(d.windowTitle() == "C");
      fake::page(Id::IniFiles).close = true;

      // a page the window doesn't know about gets a general icon, no ID and a log
      // line when moved
      auto* strange = new QWidget;
      strange->setObjectName("tabStrange");
      t->addTab(strange, "Strange");
      d.setTabsColors();
      auto* nav = d.findChild<QListWidget*>();
      CHECK(nav && nav->count() == t->count());
      bool glyph = false;
      if (nav) {
        const QModelIndex last = nav->model()->index(nav->count() - 1, 0);
        for (int role = Qt::UserRole; role < Qt::UserRole + 6; ++role) {
          glyph = glyph || last.data(role).toString() == QString(QChar(0xE915));
        }
      }
      CHECK(glyph);
      kit::logLines().clear();
      t->tabBar()->moveTab(t->count() - 1, 0);
      CHECK(kit::logHas("unknown tab at index 0"));
      t->setCurrentIndex(0);
      CHECK(title(d) == "Mod information" && subtitle(d) == general);
      d.update();
      CHECK(kit::logHas("tab index 0 not found"));
      t->removeTab(0);

      // no pages at all
      t->clear();
      CHECK(d.currentTab() == nullptr);
      CHECK(title(d) == "Mod information");

      // the card has nothing to show without a mod
      const ModInfo::Ptr kept = d.m_mod;
      const QString shown     = d.m_modCardName->text();
      d.m_mod.reset();
      d.updateModCard();
      CHECK(d.m_modCardName->text() == shown);
      d.m_mod = kept;
    });
  }

  // a form with more pages than the window has: the extra ones are left alone
  {
    ModInfoDialog d(r.core, r.plugins, a, r.view);
    run(d, [&] {
      auto* extra = new QWidget;
      extra->setObjectName("tabExtra");
      tabs(d)->addTab(extra, "Extra");
      d.m_tabs.clear();
      kit::logLines().clear();
      d.createTabs();
      CHECK(kit::logHas("more tabs than expected"));
      CHECK(d.m_tabs.size() == 9);
      tabs(d)->removeTab(tabs(d)->count() - 1);
    });
  }

  // a folder another program holds: what could be read is listed, and it is logged
  {
    fake::pages.clear();
    fake::page(Id::TextFiles).wants = ".txt";
    auto d1 = makeMod("Locked");
    kit::write(modDir("Locked") + "/a.txt");
    kit::write(modDir("Locked") + "/b/inside.txt");
    kit::write(modDir("Locked") + "/c.txt");
    const std::wstring held =
        QDir::toNativeSeparators(modDir("Locked") + "/b").toStdWString();
    HANDLE h = ::CreateFileW(held.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    kit::logLines().clear();
    ModInfoDialog d(r.core, r.plugins, d1, r.view);
    run(d, [&] {
      // the files after that folder are listed too
      CHECK(fake::page(Id::TextFiles).fed == QStringList({"a.txt", "c.txt"}));
      CHECK(kit::logHas("can't list all the files"));
    });
    ::CloseHandle(h);
  }

  // a junction in the mod isn't followed
  {
    fake::pages.clear();
    fake::page(Id::TextFiles).wants = ".txt";
    auto d3 = makeMod("Linked");
    kit::write(modDir("Linked") + "/a.txt");
    kit::write(g_root + "/elsewhere/linked.txt");
    QProcess link;
    link.start("cmd.exe",
               {"/c", "mklink", "/J",
                QDir::toNativeSeparators(modDir("Linked") + "/b"),
                QDir::toNativeSeparators(g_root + "/elsewhere")});
    link.waitForFinished(20000);
    CHECK(QFileInfo::exists(modDir("Linked") + "/b/linked.txt"));
    ModInfoDialog d(r.core, r.plugins, d3, r.view);
    run(d, [&] {
      CHECK(fake::page(Id::TextFiles).fed == QStringList{"a.txt"});
    });
    QDir().rmdir(modDir("Linked") + "/b");
  }

  // a folder deleted while the files are read: the same
  {
    fake::pages.clear();
    fake::page(Id::TextFiles).wants = ".txt";
    auto d2 = makeMod("Shrinking");
    kit::write(modDir("Shrinking") + "/a.txt");
    kit::write(modDir("Shrinking") + "/b/inside.txt");
    kit::write(modDir("Shrinking") + "/c.txt");
    fake::onFed = [&](const QString& path) {
      if (path.endsWith("a.txt")) {
        QDir(modDir("Shrinking") + "/b").removeRecursively();
      }
    };
    ModInfoDialog d(r.core, r.plugins, d2, r.view);
    run(d, [&] {
      CHECK(fake::page(Id::TextFiles).fed == QStringList({"a.txt", "c.txt"}));
    });
    fake::onFed = nullptr;
  }
}

// ---- hiding and un-hiding, as the lists and "Restore hidden files" do it

void hidingFiles()
{
  CHECK(canPreviewFile(PluginContainer{{{"png"}}}, false, "a.PNG"));
  CHECK(!canPreviewFile(PluginContainer{{{"png"}}}, false, "a.txt"));
  CHECK(canRunFile(false, "x.EXE") && canRunFile(false, "x.bat"));
  CHECK(!canRunFile(true, "x.exe") && !canRunFile(false, "x.txt"));
  CHECK(canOpenFile(false, "x.txt") && !canOpenFile(false, "x.cmd"));
  CHECK(!canOpenFile(true, "x.txt"));
  CHECK(canExploreFile(false, "x") && !canExploreFile(true, "x"));
  CHECK(canHideFile(false, "x.txt") && !canHideFile(false, "x.MOHIDDEN"));
  CHECK(!canHideFile(true, "x.txt"));
  CHECK(canUnhideFile(false, "x.mohidden") && !canUnhideFile(false, "x.txt"));
  CHECK(!canUnhideFile(true, "x.mohidden"));

  const QString dir = g_root + "/restore";
  const auto fresh  = [&] {
    QDir(dir).removeRecursively();
    kit::write(dir + "/a.txt.mohidden", "hidden a");
    kit::write(dir + "/b.txt.mohidden", "hidden b");
    kit::write(dir + "/plain.txt", "plain");
    kit::write(dir + "/folder.mohidden/inside.txt.mohidden", "inside");
    kit::write(dir + "/sub/c.txt.mohidden", "hidden c");
  };
  kit::DialogCloser boxes;
  auto several = QFlags(FileRenamer::UNHIDE);
  several |= FileRenamer::MULTIPLE;

  {
    fresh();
    FileRenamer renamer(nullptr, QFlags(FileRenamer::UNHIDE));
    CHECK(hideFile(renamer, dir + "/plain.txt") == FileRenamer::RESULT_OK);
    CHECK(kit::read(dir + "/plain.txt.mohidden") == "plain");
    CHECK(unhideFile(renamer, dir + "/plain.txt.mohidden") == FileRenamer::RESULT_OK);
    CHECK(kit::read(dir + "/plain.txt") == "plain");
  }

  // everything comes back, folders and what is inside them too
  {
    fresh();
    FileRenamer renamer(nullptr, several);
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_OK);
    CHECK(kit::read(dir + "/a.txt") == "hidden a");
    CHECK(kit::read(dir + "/folder/inside.txt") == "inside");
    CHECK(kit::read(dir + "/sub/c.txt") == "hidden c");
    CHECK(boxes.texts.empty());
  }

  // a visible file in the way: No keeps both and goes on
  {
    fresh();
    kit::write(dir + "/a.txt", "visible a");
    kit::write(dir + "/sub/c.txt", "visible c");
    FileRenamer renamer(nullptr, several);
    boxes.answers = {QMessageBox::No, QMessageBox::Yes};
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_SKIP);
    CHECK(kit::read(dir + "/a.txt") == "visible a");
    CHECK(kit::read(dir + "/a.txt.mohidden") == "hidden a");
    CHECK(kit::read(dir + "/b.txt") == "hidden b");
    CHECK(kit::read(dir + "/sub/c.txt") == "hidden c");
    CHECK(boxes.texts.size() == 2);
  }

  // Cancel stops there, also from inside a folder
  {
    fresh();
    kit::write(dir + "/a.txt", "visible a");
    FileRenamer renamer(nullptr, several);
    boxes.answers = {QMessageBox::Cancel};
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_CANCEL);
    CHECK(kit::read(dir + "/a.txt") == "visible a");
    CHECK(QFileInfo::exists(dir + "/b.txt.mohidden"));
    CHECK(QFileInfo::exists(dir + "/sub/c.txt.mohidden"));
  }
  {
    fresh();
    kit::write(dir + "/sub/c.txt", "visible c");
    kit::write(dir + "/sub/deeper/d.txt.mohidden", "hidden d");
    FileRenamer renamer(nullptr, several);
    boxes.answers = {QMessageBox::Cancel};
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_CANCEL);
    CHECK(kit::read(dir + "/sub/c.txt") == "visible c");
    CHECK(QFileInfo::exists(dir + "/sub/deeper/d.txt.mohidden"));
  }
  // a skip further down is reported
  {
    fresh();
    kit::write(dir + "/sub/c.txt", "visible c");
    FileRenamer renamer(nullptr, several);
    boxes.answers = {QMessageBox::No};
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_SKIP);
  }

  // a hidden folder beside a visible one of the same name: nothing of either is lost
  {
    fresh();
    kit::write(dir + "/folder/kept.txt", "kept");
    FileRenamer renamer(nullptr, several);
    boxes.answers = {QMessageBox::Yes, QMessageBox::Ok};
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_SKIP);
    CHECK(kit::read(dir + "/folder/kept.txt") == "kept");
    CHECK(QFileInfo::exists(dir + "/folder.mohidden"));
  }

  // a file another program holds stays hidden, the rest come back
  {
    fresh();
    HANDLE held = ::CreateFileW(
        QDir::toNativeSeparators(dir + "/a.txt.mohidden").toStdWString().c_str(),
        GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
        nullptr);
    FileRenamer renamer(nullptr, several);
    boxes.answers = {QMessageBox::Ok};
    CHECK(restoreHiddenFilesRecursive(renamer, dir) == FileRenamer::RESULT_SKIP);
    ::CloseHandle(held);
    CHECK(kit::read(dir + "/a.txt.mohidden") == "hidden a");
    CHECK(kit::read(dir + "/b.txt") == "hidden b");
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  kit::captureLog("modinfodialog_test");
  MOBase::TutorialManager::init(QString(), nullptr);  // the window is a tutorable one
  g_root = kit::scratch("modinfodialog");

  const std::pair<const char*, void (*)()> parts[] = {
      {"pagesAndFiles", pagesAndFiles}, {"kindsOfMods", kindsOfMods},
      {"orderAndFirstPage", orderAndFirstPage}, {"leaving", leaving},
      {"originChanges", originChanges}, {"card", card}, {"images", images},
      {"imagesMore", imagesMore}, {"imageParts", imageParts},
      {"pagesOddities", pagesOddities}, {"hidingFiles", hidingFiles}};
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }

  QDir(g_root).removeRecursively();
  return kit::finish("modinfodialog_test");
}
