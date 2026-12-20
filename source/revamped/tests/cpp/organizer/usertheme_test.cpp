// MO2 Revamped: tests for usertheme.cpp (not shipped): themes of your own read from their
// headers or, for old ones, from their rules; the built-in sheets and images in a theme's
// colors; OLED Black; and the files the theme editor writes. Themes are made in the temp
// folder, and the temp folder itself (where the recolored images go, and older ones are
// removed) is one of the test's own. Build and run: coverage.ps1 -Only organizer
// -OnlyTests usertheme_test.
#include "testkit.h"
#include "testlog.h"

#include "usertheme.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

#include <Windows.h>

namespace
{
using UserTheme::Theme;

QString g_dir;     // the stylesheets folder
QString g_temp;    // the temp folder of this run

QString sheet(const QString& name)
{
  return g_dir + "/" + name;
}

Theme loaded(const QString& name, const QByteArray& content)
{
  kit::write(sheet(name), content);
  const auto theme = UserTheme::load(g_dir, name);
  CHECK(theme.has_value());
  return theme.value_or(Theme{});
}

void basics()
{
  CHECK(UserTheme::colorKeys() ==
        QStringList({"accent", "window", "surface", "border", "text", "muted"}));
  CHECK(UserTheme::isBuiltIn("light.QSS") && UserTheme::isBuiltIn("Dark.qss"));
  CHECK(!UserTheme::isBuiltIn("Ember.qss"));
  CHECK(UserTheme::baseFileName(true) == "dark.qss");
  CHECK(UserTheme::baseFileName(false) == "Light.qss");
  CHECK(UserTheme::previewFileName(0) == ".mo2r-preview-1.qss");
  CHECK(UserTheme::previewFileName(1) == ".mo2r-preview-2.qss");
  CHECK(UserTheme::previewFileName(2) == ".mo2r-preview-1.qss");
  CHECK(UserTheme::oledChoice() == "dark.qss (OLED)");
  CHECK(UserTheme::builtInColors(true).value("accent") == QColor("#4CC2FF"));
  CHECK(UserTheme::builtInColors(false).value("window") == QColor("#F3F3F3"));
  CHECK(UserTheme::builtInColors(false).size() == 6);
}

void headers()
{
  CHECK(!UserTheme::load(g_dir, QString()));
  CHECK(!UserTheme::load(g_dir, "dark.qss"));
  CHECK(!UserTheme::load(g_dir, "Ember.txt"));
  CHECK(!UserTheme::load(g_dir, "missing.qss"));

  kit::logLines().clear();
  const Theme ember = loaded("Ember.qss",
                             "/* MO2R-Theme\n"
                             "   name: Ember glow\n"
                             "   base = Light;\n"
                             "   accent: #E0A84F\n"
                             "   window: #80112233\n"
                             "   surface: nonsense\n"
                             "   weight: 3\n"
                             "*/\nQWidget { color: red; }\n");
  CHECK(ember.name == "Ember glow");
  CHECK(ember.fileName == "Ember.qss");
  CHECK(QFileInfo(ember.path) == QFileInfo(sheet("Ember.qss")));
  CHECK(!ember.dark && !ember.oled);
  CHECK(ember.colors.size() == 2);
  CHECK(ember.colors.value("accent") == QColor("#E0A84F"));
  CHECK(ember.colors.value("window") == QColor("#112233"));   // opaque
  CHECK(kit::logHas("'nonsense' isn't a color for surface", false));
  CHECK(kit::logHas("unknown key 'weight'"));

  const Theme night = loaded("Night.qss", "/* mo2r-theme\n base: dark\n window: #FFFFFF */\n");
  CHECK(night.dark && night.name == "Night");
  // no base, or a wrong one: by the window's lightness
  kit::logLines().clear();
  const Theme grey = loaded("Grey.qss", "/* mo2r-theme\n base: grey\n window: #101010 */\n");
  CHECK(grey.dark);
  CHECK(kit::logHas("base must be light or dark, not 'grey'"));
  CHECK(!loaded("Pale.qss", "/* mo2r-theme\n window: #F0F0F0\n*/").dark);
  CHECK(loaded("Bare.qss", "/* mo2r-theme */").dark);

  // a long name is cut, an empty one leaves the file's and takes no other line
  const Theme longName =
      loaded("Long.qss", "/* mo2r-theme\n name: " + QByteArray(90, 'n') + "\n*/");
  CHECK(longName.name == QString(60, 'n'));
  const Theme unnamed =
      loaded("Unnamed.qss", "/* mo2r-theme\n   name: \n   base: light\n*/\n");
  CHECK(unnamed.name == "Unnamed");
  CHECK(!unnamed.dark);

  // written in an older editor, in the Windows code page
  const Theme old = loaded("Old.qss", "/* mo2r-theme\n name: Caf\xE9\n*/\n");
  CHECK(old.name.startsWith("Caf") && old.name.size() == 4);
  CHECK(old.name != QString("Caf") + QChar(0xFFFD) || GetACP() == CP_UTF8);
}

void oldThemes()
{
  // colors from the rules, the name from the first comment
  kit::logLines().clear();
  const Theme skyrim = loaded(
      "skyrim.qss",
      "/*!\n * ==============\n * Skyrim\n * by someone\n */\n"
      "/* QWidget { background-color: #FF0000; } */\n"
      "QToolTip { color: #123123 }\n"
      "QWidget, QFrame { background-color: #101012; color: rgb(230, 230, 220); }\n"
      "QDialog { background: #999999; color: black }\n"
      "QTreeView:focus { background: #444444; }\n"
      "QTreeView { background: #101012 }\n"
      "QListView { background-color: #202024; border: 1px solid #5F5F5E; }\n"
      "QLineEdit { border-color: #5F5F5E; border-radius: 3px; border-width: 1px;\n"
      "  border-style: solid; }\n"
      "QPushButton { border: 1px solid #777777; border-top: none; }\n"
      "QPushButton:hover { border: 1px solid #C8A050; background-color: #333333; }\n"
      "QMenu::item:selected { background-color: rgba(200, 160, 80, 0.5); color: white }\n"
      "QCheckBox:checked { color: #C8A050 }\n"
      "QTextEdit { selection-background-color: #C8A050; font-weight }\n"
      "QLabel:disabled { color: #BBBBBB }\n"
      "QSpinBox:disabled { color: #AAAAAA }\n");
  CHECK(skyrim.name == "Skyrim");
  CHECK(skyrim.dark);
  CHECK(skyrim.colors.value("window") == QColor("#101012"));
  CHECK(skyrim.colors.value("text") == QColor(230, 230, 220));
  CHECK(skyrim.colors.value("surface") == QColor("#202024"));
  CHECK(skyrim.colors.value("border") == QColor("#5F5F5E"));
  CHECK(skyrim.colors.value("accent") == QColor(200, 160, 80));
  CHECK(skyrim.colors.value("muted") == QColor("#BBBBBB"));   // readable: kept
  CHECK(kit::logHas("theme 'skyrim.qss' has no mo2r-theme header"));

  // a state-less theme: the accent is a hue it uses, the surface the fill used most,
  // and a disabled text too faint to read is mixed again
  const Theme plain = loaded(
      "Plain light.qss",
      "* { background: white; color: black; }\n"
      "QProgressBar::chunk { background: qlineargradient(stop:0 #3388DD, stop:1 #101010) }\n"
      "QPushButton { background: #EEEEEE; }\n"
      "QToolButton { background-color: #EEEEEE; }\n"
      "QFrame { background: #CCCCCC; }\n"
      "QWidget:disabled { color: #F0F0F0 }\n");
  CHECK(!plain.dark);   // by its window
  CHECK(plain.colors.value("window") == QColor(Qt::white));
  CHECK(plain.colors.value("surface") == QColor("#EEEEEE"));
  CHECK(plain.colors.value("accent") == QColor("#3388DD"));
  CHECK(!plain.colors.contains("border"));
  const QColor muted = plain.colors.value("muted");
  CHECK(muted.red() > 60 && muted.red() < 130);

  // no muted at all, a window darker than the text
  const Theme two = loaded("Two.qss",
                           "QMainWindow { background-color: grey; color: #5F5F5F5F5; }\n"
                           "QDialog { color: white; }\n");
  CHECK(two.colors.value("text") == QColor(Qt::white));
  CHECK(two.colors.contains("muted"));
  CHECK(!two.colors.contains("accent") && !two.colors.contains("surface"));

  // nothing to read: dark, as most old themes are, unless its name says otherwise
  CHECK(loaded("Empty.qss", "").dark);
  CHECK(!loaded("Paper.qss", "").dark);
  CHECK(!loaded("Snow white.qss", "QLabel { color: transparent; }").dark);
  CHECK(!loaded("My LIGHT.qss", "/*\n ====\n */").dark);

  // first comments that aren't a name
  CHECK(loaded("a.qss", "/* Version: 2 */").name == "a");
  CHECK(loaded("b.qss", "/* " + QByteArray(50, 'x') + " */").name == "b");
  CHECK(loaded("c.qss", "/* ====\n ---- */").name == "c");
  CHECK(loaded("d.qss", "QLabel {}\n/* Not first */").name == "d");
}

void recoloring()
{
  const QColor red("#C42B1C");
  // the built-in themes show their own colors
  UserTheme::publishColors(nullptr);
  CHECK(!UserTheme::active());
  CHECK(UserTheme::recolor(QColor("#202226")) == QColor("#202226"));
  CHECK(UserTheme::highlight(red) == red);

  Theme theme;
  theme.fileName = "t.qss";
  theme.dark     = true;
  UserTheme::publishColors(&theme);
  CHECK(UserTheme::active());
  CHECK(UserTheme::recolor(QColor("#202226")) == QColor("#202226"));   // sets nothing
  CHECK(UserTheme::highlight(red) == red);

  theme.colors = {{"window", QColor("#100000")}, {"surface", QColor("#200000")},
                  {"border", QColor("#300000")}, {"muted", QColor("#C00000")},
                  {"text", QColor("#F00000")},   {"accent", QColor("#E0A84F")}};
  UserTheme::publishColors(&theme);
  CHECK(!UserTheme::recolor(QColor()).isValid());
  // greys: the theme's colors at the built-in ones, in between in between
  CHECK(UserTheme::recolor(QColor("#000000")) == QColor("#100000"));
  CHECK(UserTheme::recolor(QColor("#FFFFFF")) == QColor("#F00000"));
  const QColor between = UserTheme::recolor(QColor("#343434"));
  CHECK(between.green() == 0 && between.red() > 0x20 && between.red() < 0x30);
  CHECK(UserTheme::recolor(QColor(32, 32, 32, 100)).alpha() == 100);
  // the accent's hue follows the accent, lighter and darker shades too
  const QColor accent = UserTheme::recolor(QColor("#4CC2FF"));
  CHECK(std::abs(accent.hslHue() - QColor("#E0A84F").hslHue()) <= 1);
  CHECK(std::abs(accent.lightness() - QColor("#E0A84F").lightness()) <= 1);
  CHECK(UserTheme::recolor(QColor("#B0E4FF")).lightness() > accent.lightness());
  CHECK(UserTheme::recolor(QColor("#102A3A")).lightness() < accent.lightness());
  // other colors stay
  CHECK(UserTheme::recolor(red) == red);
  CHECK(UserTheme::recolor(QColor("#343B44")) != QColor("#10212C"));

  // light, with a grey accent
  Theme light;
  light.dark   = false;
  light.colors = {{"accent", QColor("#808080")}};
  UserTheme::publishColors(&light);
  CHECK(UserTheme::recolor(QColor("#005FB8")).saturation() == 0);
  CHECK(UserTheme::recolor(QColor("#FBFBFB")) == QColor("#FBFBFB"));
  // without an accent, its hue stays
  light.colors = {{"window", QColor("#EEEEFF")}};
  UserTheme::publishColors(&light);
  CHECK(UserTheme::recolor(QColor("#005FB8")) == QColor("#005FB8"));

  // OLED Black
  const Theme oled = UserTheme::oledTheme(g_dir);
  CHECK(oled.oled && oled.dark && oled.fileName == "dark.qss" && oled.name == "OLED Black");
  CHECK(oled.path == QDir(g_dir).absoluteFilePath("dark.qss"));
  CHECK(oled.colors.size() == 6);
  UserTheme::publishColors(&oled);
  const QColor selected = UserTheme::recolor(QColor(0x34, 0x3B, 0x44, 200));
  CHECK(selected.rgb() == QColor(0x10, 0x21, 0x2C).rgb() && selected.alpha() == 200);
  // status colors toned down: bright ones darker, dark tints darker still
  const QColor bright = UserTheme::recolor(QColor("#FF99A4"));
  CHECK(bright.lightnessF() < QColor("#FF99A4").lightnessF() &&
        bright.hslSaturationF() < 0.85);
  const QColor tint = UserTheme::recolor(QColor("#442726"));
  CHECK(tint.lightnessF() < QColor("#442726").lightnessF() * 0.8);
  CHECK(UserTheme::recolor(red).lightnessF() < 0.62);
  // no shade of the accent brighter than the accent
  CHECK(UserTheme::recolor(QColor("#E0F4FF")).lightnessF() <=
        oled.colors.value("accent").lightnessF() + 0.01);
  CHECK(!UserTheme::highlight(QColor()).isValid());
  const QColor high = UserTheme::highlight(QColor(255, 153, 164, 60));
  CHECK(high.alpha() == 60 && high.lightnessF() < QColor("#FF99A4").lightnessF());
  UserTheme::publishColors(nullptr);

  CHECK(UserTheme::oledRules().contains("QToolButton#startButton"));
}

QStringList imageFolders()
{
  return QDir(g_temp + "/mo2r-theme-images")
      .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
}

void composing()
{
  Theme theme;
  theme.fileName = "Ember.qss";
  theme.path     = sheet("Ember.qss");
  theme.dark     = true;

  kit::write(sheet("images/check.svg"),
             "<svg><path fill=\"#4CC2FF\" stroke=\"rgb(32, 34, 38)\"/></svg>");
  kit::write(sheet("own/knob.svg"), "<svg><path fill=\"#4CC2FF\"/></svg>");
  const QString base =
      "A { color: #fff; background: #202226; border-color: rgba(32,34,38,0.5);\n"
      "  outline: rgb(61, 61, 61); image: url(./images/check.svg); }\n"
      "B { image: url('images/check.svg'); qproperty-icon: url(:/res/a.svg);\n"
      "  a: url(qrc:/b.svg); b: url(file:///c.svg); c: url(\"images/photo.png\");\n"
      "  d: url(images/missing.svg); e: url(C:/nowhere/d.svg) }\n";
  const QString own = "C { image: url(own/knob.svg); color: #202226 }";

  // a theme that sets no colors: only the paths are made absolute
  QString out = UserTheme::composeStyleSheet(theme, base, own);
  CHECK(out.contains("color: #fff;"));
  CHECK(out.contains("url(\"" + g_dir + "/images/check.svg\")"));
  CHECK(out.contains("url(:/res/a.svg)"));
  CHECK(out.contains("url(qrc:/b.svg)"));
  CHECK(out.contains("url(file:///c.svg)"));
  CHECK(out.contains("url(C:/nowhere/d.svg)"));
  CHECK(out.contains("/* ---- Ember.qss ---- */"));
  CHECK(out.contains("url(\"" + g_dir + "/own/knob.svg\")"));
  CHECK(!QDir(g_temp + "/mo2r-theme-images").exists());

  theme.colors = {{"window", QColor("#100000")}, {"text", QColor("#F0F0E0")},
                  {"accent", QColor("#E0A84F")}};
  kit::write(g_temp + "/mo2r-theme-images/older/x.svg");
  out = UserTheme::composeStyleSheet(theme, base, own);
  CHECK(out.contains("color: #F0F0E0;"));
  CHECK(out.contains("background: #100000;"));
  CHECK(out.contains("rgba(16, 0, 0, 0.5)"));
  CHECK(out.contains("outline: rgb(61, 61, 61)"));   // a color the theme doesn't set
  // one set of images at a time
  CHECK(imageFolders().size() == 1);
  const QString cache = g_temp + "/mo2r-theme-images/" + imageFolders().value(0);
  const QString copied = cache + "/images-check.svg";
  CHECK(out.count("url(\"" + copied + "\")") == 2);
  const QByteArray svg = kit::read(copied);
  CHECK(!svg.contains("#4CC2FF") && svg.contains("rgb(16, 0, 0)"));
  CHECK(out.contains("url(\"" + g_dir + "/images/photo.png\")"));
  CHECK(out.contains("url(\"" + g_dir + "/images/missing.svg\")"));
  // the theme's own rules keep their colors and their images
  CHECK(out.contains("url(\"" + g_dir + "/own/knob.svg\")"));
  CHECK(out.contains("color: #202226 }"));

  // the same colors again reuse the folder; one that can't be written keeps the original
  QFile::remove(copied);
  QDir().mkpath(copied);
  kit::write(g_temp + "/mo2r-theme-images/older/x.svg");
  out = UserTheme::composeStyleSheet(theme, base, own);
  CHECK(out.count("url(\"" + g_dir + "/images/check.svg\")") == 2);
  CHECK(imageFolders().size() == 2);

  // OLED Black's own rules use the built-in images, which follow it
  Theme oled = UserTheme::oledTheme(g_dir);
  out = UserTheme::composeStyleSheet(oled, "", "D { image: url(images/check.svg) }");
  CHECK(out.contains("/* ---- OLED Black ---- */"));
  CHECK(out.contains("mo2r-theme-images") && out.contains("images-check.svg"));
  CHECK(imageFolders().size() == 1);

  // nowhere to put the images: the originals
  QDir(g_temp + "/mo2r-theme-images").removeRecursively();
  kit::write(g_temp + "/mo2r-theme-images", "a file");
  kit::logLines().clear();
  out = UserTheme::composeStyleSheet(theme, base, own);
  CHECK(out.contains("url(\"" + g_dir + "/images/check.svg\")"));
  CHECK(kit::logHas("for the theme's images"));
  QFile::remove(g_temp + "/mo2r-theme-images");
}

void applying()
{
  CHECK(UserTheme::Applied::instance() == UserTheme::Applied::instance());
  CHECK(UserTheme::Applied::instance()->parent() == QCoreApplication::instance());
  int calls    = 0;
  auto* holder = new QObject;
  UserTheme::whenApplied(holder, [&] {
    ++calls;
  });
  UserTheme::notifyApplied();
  CHECK(calls == 1);
  delete holder;
  UserTheme::notifyApplied();
  CHECK(calls == 1);
}

void editing()
{
  const QString dir = kit::scratch("usertheme-editor");

  Theme theme;
  theme.name   = "Mine **//\r\nbase: light";
  theme.dark   = true;
  theme.colors = {{"muted", QColor("#abcdef")}, {"accent", QColor("#123456")}};
  const QString head = UserTheme::header(theme);
  CHECK(head == "/* mo2r-theme\n   name: Mine   base: light\n   base: dark\n"
                "   accent: #123456\n   muted: #ABCDEF\n*/\n");
  CHECK(head.count("*/") == 1);
  theme.dark = false;
  CHECK(UserTheme::header(theme).contains("base: light\n"));

  theme.name = "Mine";
  QString error;
  const QString path = dir + "/Mine.qss";
  CHECK(UserTheme::write(path, theme, "QLabel { margin: 1px; }\n", &error));
  CHECK(error.isEmpty());
  CHECK(UserTheme::rulesOf(path) == "QLabel { margin: 1px; }\n");
  auto read = UserTheme::load(dir, "Mine.qss");
  CHECK(read && read->name == "Mine" && !read->dark &&
        read->colors.value("muted") == QColor("#ABCDEF"));
  CHECK(UserTheme::write(path, theme, "  \n", nullptr));
  CHECK(kit::read(path).replace("\r\n", "\n") == UserTheme::header(theme).toUtf8());
  CHECK(UserTheme::rulesOf(path).isEmpty());
  CHECK(UserTheme::rulesOf(dir + "/missing.qss").isEmpty());
  kit::write(dir + "/plain.qss", "\n\nQLabel {}\n");
  CHECK(UserTheme::rulesOf(dir + "/plain.qss") == "QLabel {}\n");

  // a place that can't be written, and a file held open by someone else
  QDir().mkpath(dir + "/folder.qss");
  CHECK(!UserTheme::write(dir + "/folder.qss", theme, "x", &error));
  CHECK(!error.isEmpty());
  CHECK(!UserTheme::write(dir + "/folder.qss", theme, "x", nullptr));
  const QByteArray before = kit::read(path);
  HANDLE held = CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                            GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                            nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  error.clear();
  CHECK(!UserTheme::write(path, theme, "QLabel { margin: 2px; }", &error));
  CHECK(!error.isEmpty());
  CHECK(!UserTheme::write(path, theme, "QLabel { margin: 3px; }", nullptr));
  CloseHandle(held);
  CHECK(kit::read(path) == before);

  // names for new themes
  CHECK(UserTheme::newFileName(dir, "  Ember: glow?  ") == "Ember_ glow_.qss");
  CHECK(UserTheme::newFileName(dir, " ") == "My theme.qss");
  CHECK(UserTheme::newFileName(dir, "Mine") == "Mine 2.qss");
  kit::write(dir + "/Mine 2.qss");
  CHECK(UserTheme::newFileName(dir, "Mine") == "Mine 3.qss");
  CHECK(UserTheme::newFileName(dir, "dark") == "dark 2.qss");
  CHECK(UserTheme::newFileName(dir, QString(80, 'a')) == QString(50, 'a') + ".qss");
  // the built-in themes' source names are never given to a new one
  const QString built = UserTheme::newFileName(dir, "MO2 Fluent v4 - Mine");
  CHECK(built == "My MO2 Fluent v4 - Mine.qss");
  kit::write(dir + "/MO2 Fluent v4 -.qss");
  const QString dashed = UserTheme::newFileName(dir, "MO2 Fluent v4 - ");
  CHECK(!dashed.startsWith("MO2 Fluent v4 - ", Qt::CaseInsensitive));
  CHECK(!QFile::exists(dir + "/" + dashed));

  // the list: user themes only, by name
  const QString listed = kit::scratch("usertheme-list");
  kit::write(listed + "/Light.qss");
  kit::write(listed + "/dark.qss");
  kit::write(listed + "/b.qss", "/* mo2r-theme\n name: Alpha\n*/");
  kit::write(listed + "/a.qss", "/* mo2r-theme\n name: Zulu\n*/");
  kit::write(listed + "/MO2 Fluent v4 - Dark.qss");
  kit::write(listed + "/.mo2r-preview-1.qss");
  kit::write(listed + "/notes.txt");
  const auto themes = UserTheme::list(listed);
  CHECK(themes.size() == 2);
  CHECK(themes.size() == 2 && themes[0].name == "Alpha" && themes[1].name == "Zulu");
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  g_dir  = kit::scratch("usertheme");
  g_temp = kit::scratch("usertheme-temp");
  // the recolored images go to the temp folder, and older ones there are removed: a temp
  // folder of the test's own, so a real MO2's images stay
  const QByteArray temp = QDir::toNativeSeparators(g_temp).toLocal8Bit();
  qputenv("TMP", temp);
  qputenv("TEMP", temp);
  QStandardPaths::setTestModeEnabled(true);
  QCoreApplication app(argc, argv);
  kit::captureLog("usertheme_test");
  CHECK(QDir(QDir::tempPath()) == QDir(g_temp));
  if (QDir(QDir::tempPath()) != QDir(g_temp)) {
    return kit::finish("usertheme_test");
  }

  basics();
  headers();
  oldThemes();
  recoloring();
  composing();
  applying();
  editing();

  return kit::finish("usertheme_test");
}
