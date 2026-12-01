// MO2 Revamped: tests for fluenticons.cpp (not shipped): the glyphs drawn from their SVGs on a
// computer without the icon font (MO2R_GLYPH_SVG=1 asks for the same), the glyph icons as
// pixmaps and in widgets, the icons of file types, the recoloring of other icons and the gap
// between a button's icon and its text; with MO2's own resources, on Qt's offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluenticons_test
#include "fluenticons.h"

#include "testkit.h"
#include "testlog.h"

#include <private/qicon_p.h>

#include <QAction>
#include <QApplication>
#include <QCommandLinkButton>
#include <QDataStream>
#include <QIconEngine>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include <windows.h>

namespace
{
using FluentIcons::Tone;

// the drawn part of a picture
QRect drawn(const QImage& image, int threshold = 32)
{
  QRect box;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (image.pixelColor(x, y).alpha() > threshold) {
        box |= QRect(x, y, 1, 1);
      }
    }
  }
  return box;
}

// every drawn pixel of a picture is in this color
bool inked(const QImage& image, const QColor& color)
{
  bool any = false;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      const QColor c = image.pixelColor(x, y);
      if (c.alpha() < 128) {
        continue;
      }
      any = true;
      if (qAbs(c.red() - color.red()) > 8 || qAbs(c.green() - color.green()) > 8 ||
          qAbs(c.blue() - color.blue()) > 8) {
        return false;
      }
    }
  }
  return any;
}

QImage render(const QIcon& icon, int size = 16, QIcon::Mode mode = QIcon::Normal)
{
  return icon.pixmap(QSize(size, size), 1.0, mode).toImage();
}

void colors()
{
  qApp->setProperty("revampedDark", false);
  const QColor light = FluentIcons::builtInColor(Tone::OnAccent);
  CHECK(light == QColor(Qt::white));
  qApp->setProperty("revampedDark", true);
  CHECK(FluentIcons::builtInColor(Tone::OnAccent) == QColor(Qt::black));
  CHECK(FluentIcons::builtInColor(Tone::Ink) == QColor(Qt::white));
  qApp->setProperty("revampedDark", false);
}

void drawings()
{
  CHECK(!FluentIcons::hasGlyphFont());
  CHECK(kit::logHas("MO2R_GLYPH_SVG=1"));
  // a glyph is its SVG in the ink, larger than the SVG's own 20 px square keeps it, and
  // inside the square
  const QColor ink(10, 200, 30);
  for (const char16_t code : {char16_t(0xE713), char16_t(0xE895), char16_t(0xE711)}) {
    const QImage image = FluentIcons::glyphImage(code, 64, ink);
    const QRect box    = drawn(image);
    CHECK(image.size() == QSize(64, 64) && inked(image, ink));
    CHECK(box.width() >= 32 && box.left() >= 0 && box.right() <= 63);
    // measured once, the same the next time
    CHECK(FluentIcons::glyphImage(code, 64, ink) == image);
  }
  // one without an SVG is empty, and said once
  kit::logLines().clear();
  CHECK(drawn(FluentIcons::glyphImage(0x1234, 16, ink)).isNull());
  CHECK(drawn(FluentIcons::glyphImage(0x1234, 16, ink)).isNull());
  CHECK(std::count_if(kit::logLines().begin(), kit::logLines().end(),
                      [](const std::string& line) {
                        return line.find("no image for the icon glyph") !=
                               std::string::npos;
                      }) == 1);
  CHECK(FluentIcons::glyphImage(0xE713, 0, ink).size() == QSize(1, 1));
}

void placed()
{
  const QColor ink(200, 0, 0);
  const auto draw = [&](Qt::Alignment alignment) {
    QImage image(60, 60, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    FluentIcons::drawGlyph(p, QRectF(0, 0, 60, 60), 0xE713, ink, 20, alignment);
    p.end();
    return drawn(image);
  };
  const QRect middle = draw(Qt::AlignCenter);
  CHECK(QRect(18, 18, 24, 24).contains(middle) && middle.width() > 10);
  const QRect topLeft = draw(Qt::AlignLeft | Qt::AlignTop);
  CHECK(QRect(0, 0, 21, 21).contains(topLeft));
  const QRect bottomRight = draw(Qt::AlignRight | Qt::AlignBottom);
  CHECK(QRect(38, 38, 22, 22).contains(bottomRight));
}

void glyphIcons()
{
  const QIcon icon = FluentIcons::glyph(0xE713, Tone::Accent);
  CHECK(!icon.isNull() && FluentIcons::isGlyph(icon));
  CHECK(icon.name() == "fluent:e713:2");
  CHECK(icon.availableSizes() ==
        (QList<QSize>{{16, 16}, {20, 20}, {24, 24}, {32, 32}}));
  CHECK(icon.actualSize(QSize(40, 24)) == QSize(24, 24));
  CHECK(inked(render(icon, 32), FluentIcons::color(Tone::Accent)));
  // disabled: fainter
  const QImage faint = render(icon, 32, QIcon::Disabled);
  int strongest = 0;
  for (int y = 0; y < faint.height(); ++y) {
    for (int x = 0; x < faint.width(); ++x) {
      strongest = qMax(strongest, faint.pixelColor(x, y).alpha());
    }
  }
  CHECK(strongest > 0 && strongest < 120);
  // painted into a rectangle, in its middle; a copy of the icon draws the same
  QImage canvas(40, 24, QImage::Format_ARGB32_Premultiplied);
  canvas.fill(Qt::transparent);
  QPainter p(&canvas);
  icon.paint(&p, QRect(0, 0, 40, 24));
  p.end();
  CHECK(QRect(8, 0, 24, 24).contains(drawn(canvas)));
  // changing a copy clones the engine; the picture stays the glyph's
  QIcon copy = icon;
  QPixmap red(8, 8);
  red.fill(Qt::red);
  copy.addPixmap(red);
  CHECK(copy.cacheKey() != icon.cacheKey() && FluentIcons::isGlyph(copy));
  CHECK(render(copy, 32) == render(icon, 32));
  // asked of the engine itself, as a style may, the same picture
  QIcon asked = icon;
  CHECK(asked.data_ptr()->engine->pixmap(QSize(32, 32), QIcon::Normal, QIcon::Off)
            .toImage() == render(icon, 32));
  // saved to a stream, it names its engine
  QByteArray saved;
  QDataStream stream(&saved, QIODevice::WriteOnly);
  stream << icon;
  QDataStream back(saved);
  QString key;
  back >> key;
  CHECK(key == "fluentglyph");

  // labels and buttons show the picture where there is no font
  QWidget window;
  auto* label = new QLabel(&window);
  FluentIcons::setGlyph(label, 0xE713, 20, Tone::Ink);
  CHECK(label->text().isEmpty() && !label->pixmap().isNull());
  const qint64 before = label->pixmap().cacheKey();
  qApp->setProperty("revampedDark", true);
  QEvent change(QEvent::StyleChange);
  QApplication::sendEvent(label, &change);
  CHECK(label->pixmap().cacheKey() != before &&
        inked(label->pixmap().toImage(), Qt::white));
  qApp->setProperty("revampedDark", false);
  auto* tool = new QToolButton(&window);
  tool->setToolButtonStyle(Qt::ToolButtonTextOnly);
  tool->setText("x");
  FluentIcons::setGlyph(tool, 0xE713, 18, Tone::Ink);
  CHECK(tool->text().isEmpty() && tool->toolButtonStyle() == Qt::ToolButtonIconOnly &&
        tool->iconSize() == QSize(18, 18));

  // the glyph of one of MO2's resources, one per resource; anything else as it is
  const QIcon save = FluentIcons::icon(":/MO/gui/save");
  CHECK(FluentIcons::isGlyph(save) &&
        save.cacheKey() == FluentIcons::icon(":/MO/gui/save").cacheKey());
  const QIcon other = FluentIcons::icon(":/none");
  CHECK(!FluentIcons::isGlyph(other) &&
        other.cacheKey() == FluentIcons::icon(":/none").cacheKey());
  const QString url = FluentIcons::imageUrl(":/MO/gui/save", 16);
  CHECK(url.startsWith("data:image/png;base64,") &&
        url == FluentIcons::imageUrl(":/MO/gui/save", 16));
}

void files()
{
  const auto of = [](const char* name) {
    return FluentIcons::file(QString::fromLatin1(name), false).name();
  };
  const auto type = [](const char* name) {
    return FluentIcons::icon(QString(":/MO/gui/mainwindow/files/%1.svg").arg(name)).name();
  };
  const auto glyphName = [](char16_t code) {
    return FluentIcons::glyph(code).name();
  };
  CHECK(FluentIcons::file("anything.exe", true).name() == type("folder"));
  const std::pair<const char*, const char*> expected[] = {
      {"a.EXE", "executable"},  {"a.com", "executable"},  {"a.dll", "library"},
      {"a.so", "library"},      {"a.dylib", "library"},   {"a.tpfbhd", "game-data"},
      {"a.bdt", "game-data"},   {"a.bin", "game-data"},   {"a.dat", "game-data"},
      {"a.dcx", "archive"},     {"a.anibnd", "archive"},  {"a.zip", "archive"},
      {"a.7z", "archive"},      {"a.rar", "archive"},     {"a.tar", "archive"},
      {"a.gz", "archive"},      {"a.xz", "archive"},      {"a.bsa", "archive"},
      {"a.ba2", "archive"},     {"a.pak", "archive"},     {"a.ini", "config"},
      {"a.json", "config"},     {"a.xml", "config"},      {"a.toml", "config"},
      {"a.yaml", "config"},     {"a.yml", "config"},      {"a.cfg", "config"},
      {"a.conf", "config"},     {"a.me3", "config"},      {"a.vdf", "config"},
      {"a.layout", "config"},   {"a.hks", "script"},      {"a.lua", "script"},
      {"a.py", "script"},       {"a.js", "script"},       {"a.bat", "script"},
      {"a.cmd", "script"},      {"a.ps1", "script"},      {"a.sh", "script"},
      {"a.png", "image"},       {"a.jpg", "image"},       {"a.jpeg", "image"},
      {"a.dds", "image"},       {"a.tga", "image"},       {"a.bmp", "image"},
      {"a.gif", "image"},       {"a.webp", "image"},      {"a.ico", "image"},
      {"a.sl2", "save"},        {"a.co2", "save"},        {"a.cnv", "save"},
      {"a.err", "save"},        {"ER0000.sl2.bak", "save"},
      {"ER0000.co2.prev", "save"},                       {"a.sl2.dsasbak", "save"},
      {"a.txt", "text"},        {"a.md", "text"},         {"a.log", "text"},
      {"a.csv", "text"},        {"a.unknown", "file"},    {"noextension", "file"}};
  for (const auto& [name, kind] : expected) {
    const bool ok = of(name) == type(kind);
    if (!ok) {
      std::printf("  %s is not %s\n", name, kind);
    }
    CHECK(ok);
  }
  CHECK(of("a.ini.bak") == glyphName(0xEA35) && of("a.prev") == glyphName(0xEA35));
  for (const char* sound : {"a.wem", "a.wav", "a.bnk", "a.mp3", "a.ogg", "a.flac"}) {
    CHECK(of(sound) == glyphName(0xE8D6));
  }
  for (const char* video : {"a.bk2", "a.mp4", "a.webm"}) {
    CHECK(of(video) == glyphName(0xE714));
  }
  CHECK(of("a.gfx") == glyphName(0xE7F4) && of("a.lnk") == glyphName(0xE71B));
}

QIcon picture(const QColor& color, const QColor& second = {})
{
  QPixmap pm(32, 32);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.fillRect(4, 4, 24, 12, color);
  p.fillRect(4, 16, 24, 12, second.isValid() ? second : color);
  p.end();
  return QIcon(pm);
}

void recolored()
{
  CHECK(FluentIcons::fluent(QIcon()).isNull());
  const QIcon already = FluentIcons::glyph(0xE713);
  CHECK(FluentIcons::fluent(already).cacheKey() == already.cacheKey());
  // a copy of one of MO2's pictures, made elsewhere, becomes its glyph: where two
  // glyphs share a picture, the ink one
  const QIcon copied(":/MO/gui/remove");
  const QIcon glyph = FluentIcons::fluent(copied);
  CHECK(FluentIcons::isGlyph(glyph) && glyph.name().endsWith(":0"));
  CHECK(FluentIcons::fluent(copied).name() == glyph.name());
  const QIcon unknown = picture(Qt::red);
  CHECK(FluentIcons::fluent(unknown).cacheKey() == unknown.cacheKey());

  CHECK(FluentIcons::monochrome(QIcon(), Qt::blue).isNull());
  // a drawing in one color takes the ink whole; one with pale fills loses them
  const QIcon one = FluentIcons::monochrome(picture(Qt::white), Qt::blue);
  CHECK(render(one, 32).pixelColor(16, 8) == QColor(Qt::blue));
  const QIcon two = FluentIcons::monochrome(picture(Qt::black, QColor(250, 250, 250)),
                                            Qt::blue);
  CHECK(render(two, 32).pixelColor(16, 8).alpha() == 255 &&
        render(two, 32).pixelColor(16, 22).alpha() < 40);
  CHECK(render(two, 32, QIcon::Disabled).pixelColor(16, 8).alpha() < 120);
  // an icon with no picture gives none
  CHECK(FluentIcons::monochrome(QIcon("no such picture.png"), Qt::blue)
            .pixmap(QSize(16, 16))
            .isNull());
}

// an icon that says it is there and gives no picture, under a name
class NoPicture : public QIconEngine
{
public:
  explicit NoPicture(const char* name) : m_name(QString::fromLatin1(name)) {}
  void paint(QPainter*, const QRect&, QIcon::Mode, QIcon::State) override {}
  QPixmap pixmap(const QSize&, QIcon::Mode, QIcon::State) override { return {}; }
  QPixmap scaledPixmap(const QSize&, QIcon::Mode, QIcon::State, qreal) override
  {
    return {};
  }
  bool isNull() override { return false; }
  QString iconName() override { return m_name; }
  QIconEngine* clone() const override
  {
    return new NoPicture(m_name.toLatin1().constData());
  }

private:
  QString m_name;
};

void buttonsAndMenus()
{
  FluentIcons::apply(static_cast<QMenu*>(nullptr));
  FluentIcons::apply(static_cast<QAbstractButton*>(nullptr));
  FluentIcons::applyIfNew(nullptr);

  QMenu menu;
  QAction* colored = menu.addAction(FluentIcons::glyph(0xE713, Tone::Accent), "glyph");
  QAction* plain   = menu.addAction(FluentIcons::glyph(0xE713), "ink");
  QAction* known   = menu.addAction(QIcon(":/MO/gui/tracked"), "known");
  QAction* drawing = menu.addAction(picture(Qt::red), "drawing");
  QAction* none    = menu.addAction("none");
  const qint64 inkKey = plain->icon().cacheKey();
  FluentIcons::apply(&menu);
  CHECK(colored->icon().name() == "fluent:e713:0");
  CHECK(plain->icon().cacheKey() == inkKey);
  CHECK(known->icon().name() == "fluent:e7b3:0" && none->icon().isNull());
  const QColor ink = menu.palette().color(QPalette::Active, QPalette::Text);
  CHECK(inked(render(drawing->icon(), 32), ink));
  // again: nothing changes; another ink: redrawn from the original
  const qint64 once = drawing->icon().cacheKey();
  FluentIcons::apply(&menu);
  CHECK(drawing->icon().cacheKey() == once);
  QPalette palette = menu.palette();
  palette.setColor(QPalette::Text, Qt::green);
  menu.setPalette(palette);
  FluentIcons::apply(&menu);
  CHECK(drawing->icon().cacheKey() != once &&
        inked(render(drawing->icon(), 32), Qt::green));

  // a push button's icon carries the gap to its text, once however often it is applied
  QWidget window;
  auto* push = new QPushButton(picture(Qt::red), "Text", &window);
  push->setIconSize(QSize(16, 16));
  FluentIcons::apply(push);
  CHECK(push->iconSize() == QSize(16 + FluentIcons::gapWidth(), 16));
  const qint64 gapped = push->icon().cacheKey();
  FluentIcons::applyIfNew(push);
  CHECK(push->icon().cacheKey() == gapped);
  FluentIcons::apply(push);
  CHECK(push->iconSize() == QSize(22, 16) && !push->icon().isNull());
  // the icon sits at the left of the wider box, the gap stays empty
  const QImage wide = push->icon().pixmap(QSize(22, 16), 1.0).toImage();
  CHECK(wide.size() == QSize(22, 16) && drawn(wide).right() < 16 && !drawn(wide).isNull());
  QImage canvas(30, 20, QImage::Format_ARGB32_Premultiplied);
  canvas.fill(Qt::transparent);
  QPainter p(&canvas);
  push->icon().paint(&p, QRect(0, 0, 30, 20));
  p.end();
  CHECK(!drawn(canvas).isNull() && drawn(canvas).right() < 20);
  const QIcon again = FluentIcons::withGap(picture(Qt::blue));
  CHECK(again.actualSize(QSize(22, 16)) == QSize(22, 16));
  // changing a copy clones the engine, the picture and its gap with it
  QIcon detached = again;
  QPixmap red(8, 8);
  red.fill(Qt::red);
  detached.addPixmap(red);
  CHECK(detached.cacheKey() != again.cacheKey());
  const QImage cloned = detached.pixmap(QSize(22, 16), 1.0).toImage();
  CHECK(cloned == again.pixmap(QSize(22, 16), 1.0).toImage());
  // asked of the engine itself, as a style may, the same picture
  QIcon asked = again;
  CHECK(asked.data_ptr()->engine->pixmap(QSize(22, 16), QIcon::Normal, QIcon::Off)
            .toImage() == again.pixmap(QSize(22, 16), 1.0).toImage());
  CHECK(FluentIcons::withGap(QIcon()).pixmap(QSize(22, 16)).toImage().pixelColor(0, 0)
            .alpha() == 0);
  // recoloured once for the same icon and ink; one with no picture gives none
  const QIcon blue = picture(Qt::blue);
  CHECK(FluentIcons::monochrome(blue, Qt::green).cacheKey() ==
        FluentIcons::monochrome(blue, Qt::green).cacheKey());
  CHECK(FluentIcons::monochrome(QIcon(new NoPicture("")), Qt::green)
            .pixmap(QSize(16, 16))
            .isNull());
  // a glyph's name that isn't a code point is left as it is
  QAction odd(QIcon(new NoPicture("fluent:zz:2")), "odd");
  QMenu menu2;
  menu2.addAction(&odd);
  const qint64 oddKey = odd.icon().cacheKey();
  FluentIcons::apply(&menu2);
  CHECK(odd.icon().cacheKey() == oddKey);

  // a command link, a button on a toolbar and one keeping its icon stay as they are
  auto* link = new QCommandLinkButton("Link", &window);
  link->setIcon(picture(Qt::red));
  const QSize linkSize = link->iconSize();
  FluentIcons::apply(link);
  CHECK(link->iconSize() == linkSize);
  auto* bar  = new QToolBar(&window);
  auto* onBar = new QToolButton(bar);
  onBar->setIcon(picture(Qt::red));
  onBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  const qint64 barKey = onBar->icon().cacheKey();
  FluentIcons::apply(onBar);
  CHECK(onBar->icon().cacheKey() == barKey);
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  // as on a computer without Segoe Fluent Icons
  qputenv("MO2R_GLYPH_SVG", "1");
  // MO2's resources bring its qt.conf, which looks for Qt's plugins beside the program:
  // they are where the Qt DLLs are loaded from
  wchar_t core[MAX_PATH] = {};
  ::GetModuleFileNameW(::GetModuleHandleW(L"Qt6Core.dll"), core, MAX_PATH);
  const QString plugins =
      QFileInfo(QString::fromWCharArray(core)).absolutePath() + "/../plugins";
  qputenv("QT_PLUGIN_PATH", QDir::toNativeSeparators(plugins).toLocal8Bit());
  QApplication app(argc, argv);
  kit::captureLog("fluenticons_test");
  const std::pair<const char*, void (*)()> parts[] = {
      {"colors", colors},         {"drawings", drawings},
      {"placed", placed},         {"glyphIcons", glyphIcons},
      {"files", files},           {"recolored", recolored},
      {"buttonsAndMenus", buttonsAndMenus}};
  for (const auto& [name, part] : parts) {
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("fluenticons_test");
}
