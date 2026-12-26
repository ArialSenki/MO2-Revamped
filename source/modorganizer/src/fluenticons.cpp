#include "fluenticons.h"
#include "../../revamped/wine/qtstartup.h"
#include "revampedtheme.h"
#include "usertheme.h"

#include <QAbstractButton>
#include <algorithm>
#include <optional>
#include <QAction>
#include <QBuffer>
#include <QApplication>
#include <QCache>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QSet>
#include <log.h>
#include <QHash>
#include <QIconEngine>
#include <QImage>
#include <QImageReader>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QToolBar>
#include <QToolButton>
#include <QPushButton>
#include <QCommandLinkButton>

using namespace MOBase;

namespace
{
using FluentIcons::Tone;

constexpr int Sizes[] = {16, 20, 24, 32};

// icon names of the glyph engine start with this, so a glyph icon can be told
// apart from others
const QString GlyphPrefix = QStringLiteral("fluent:");

// the original icon of an action or button, kept so a theme change redraws
// from the source rather than from an already recolored copy
const char* const OriginalProperty = "fluentOriginalIcon";
const char* const InkProperty      = "fluentIconInk";
const char* const ShownProperty    = "fluentIconShown";
// a push button's icon with room for the gap to its text (see apply())
const char* const GapIconProperty  = "fluentGapIcon";
const char* const GapInnerProperty = "fluentGapInner";
const char* const GapSizeProperty  = "fluentGapSize";
// Windows 11 leaves 8 px between a button's icon and its text; Qt's button
// label leaves 2, so the icon carries the other 6 on its right
constexpr int IconGap = 6;

// how much larger than its own 20 px a glyph's SVG is drawn: 1.25 (see
// svgGlyph), or as much as keeps its shapes inside the square when they reach
// further out than Fluent's 2 px margin. Measured once per glyph, from where
// it draws
qreal svgGlyphScale(char16_t codepoint, const QString& path)
{
  static QHash<int, qreal> scales;
  if (const auto it = scales.constFind(codepoint); it != scales.constEnd()) {
    return *it;
  }
  constexpr int Probe = 160;  // 8 px for each of the SVG's 20 units
  QImageReader reader(path, "svg");
  reader.setScaledSize(QSize(Probe, Probe));
  const QImage shapes = reader.read().convertToFormat(QImage::Format_ARGB32);
  // the drawn pixel furthest from the center along x or y, in half pixels
  int reach = 0;
  for (int y = 0; y < shapes.height(); ++y) {
    const QRgb* line = reinterpret_cast<const QRgb*>(shapes.constScanLine(y));
    for (int x = 0; x < shapes.width(); ++x) {
      if (qAlpha(line[x]) > 32) {
        reach = qMax(reach, qMax(qAbs(2 * x + 1 - Probe), qAbs(2 * y + 1 - Probe)));
      }
    }
  }
  const qreal scale = reach > 0 ? qBound(1.0, qreal(Probe) / reach, 1.25) : 1.25;
  scales.insert(codepoint, scale);
  return scale;
}

// the glyph's SVG (Fluent UI System Icons, resources/glyphs) in the ink, on a
// pixels-wide square; transparent when the glyph has no SVG. Its shapes are one
// color, so painting the ink over them where they are keeps their edges
QImage svgGlyph(char16_t codepoint, int pixels, const QColor& ink)
{
  QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  const QString path =
      // four digits, as the Python plugins ask for them (revamped_fluent.py)
      QStringLiteral(":/MO/glyphs/%1")
          .arg(QStringLiteral("%1").arg(int(codepoint), 4, 16, QLatin1Char('0')).toUpper());
  if (!QFile::exists(path)) {
    static QSet<int> told;
    if (!told.contains(codepoint)) {
      told.insert(codepoint);
      log::warn("no image for the icon glyph {:04X} without the icon font", int(codepoint));
    }
    return image;
  }
  // Under Wine render small SVGs on a finer grid before tinting. Center the
  // painted bounds, not the viewBox, keeping optical bias for play triangles.
  if (mo2r::wine::nativeWine() && pixels >= 10 && pixels <= 128) {
    constexpr int samples = 4;
    const int side = pixels * samples;
    const int extent = qRound((side - samples) * svgGlyphScale(codepoint, path));
    QImageReader reader(path, "svg");
    reader.setScaledSize(QSize(extent, extent));
    const auto src = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QRect bounds;
    for (int y = 0; y < src.height(); ++y) {
      const auto* row = reinterpret_cast<const QRgb*>(src.constScanLine(y));
      for (int x = 0; x < src.width(); ++x) {
        if (qAlpha(row[x]) > 16) {
          bounds |= QRect(x, y, 1, 1);
        }
      }
    }
    if (bounds.isValid()) {
      int x = (side - bounds.width()) / 2 - bounds.left();
      if (codepoint == 0xE768) {
        x += qMin(samples, (side - bounds.width()) / 4);
      }
      const int y = (side - bounds.height()) / 2 - bounds.top();
      QImage mask(side, side, QImage::Format_ARGB32_Premultiplied);
      mask.fill(Qt::transparent);
      QPainter pen(&mask);
      pen.drawImage(x, y, src);
      pen.setCompositionMode(QPainter::CompositionMode_SourceIn);
      pen.fillRect(mask.rect(), ink);
      pen.end();
      return mask.scaled(pixels, pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
  }
  // drawn at the size asked for by the svg image plugin (imageformats/qsvg,
  // shipped). Not through QIcon: without the svg icon engine (iconengines,
  // not shipped) a QIcon reads an SVG once as a bitmap of its own 20 px and
  // never scales it up, so every glyph above 20 device pixels came out 20 px
  // Fluent UI System Icons keep 2 px free around a 20 px icon, where a font
  // glyph fills its em: read 20/16 larger and centered, the shapes reach the
  // same extent as the font's (3 px more at 16 px) and stay inside the square
  // Less than that for the icons that draw into those 2 px (the sync arrows
  // reach 0.8 px from the edge): at 1.25 they lost a pixel top and bottom
  const int drawn  = qRound(pixels * svgGlyphScale(codepoint, path));
  const int offset = (pixels - drawn) / 2;
  QImageReader reader(path, "svg");
  reader.setScaledSize(QSize(drawn, drawn));
  const QImage shapes = reader.read();
  QPainter painter(&image);
  painter.drawImage(offset, offset, shapes);
  painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
  painter.fillRect(image.rect(), ink);
  return image;
}

struct Glyph
{
  char16_t codepoint;
  Tone tone;
};

// every icon of resources.qrc, by path, and the glyph that stands for it
const QHash<QString, Glyph>& glyphTable()
{
  static const QHash<QString, Glyph> table = [] {
    QHash<QString, Glyph> t;

    auto add = [&t](const char* prefix, std::initializer_list<
                                            std::tuple<const char*, char16_t, Tone>>
                                            list) {
      for (const auto& [name, codepoint, tone] : list) {
        t.insert(QString::fromLatin1(prefix) + QString::fromLatin1(name),
                 Glyph{codepoint, tone});
      }
    };

    add(":/MO/gui/", {
                         // the filter list's three states: off, include, exclude
                         {"unchecked-checkbox", 0xE739, Tone::Muted},
                         {"checked-checkbox", 0xE73D, Tone::Accent},
                         {"indeterminate-checkbox", 0xE711, Tone::Critical},
                         {"save", 0xE74E, Tone::Ink},
                         {"word-wrap", 0xE8E4, Tone::Ink},
                         {"remove", 0xE711, Tone::Ink},
                         {"executable", 0xECAA, Tone::Ink},
                         {"next", 0xE72A, Tone::Ink},
                         {"previous", 0xE72B, Tone::Ink},
                         {"refresh", 0xE72C, Tone::Ink},
                         {"check", 0xE73E, Tone::Success},
                         {"warning", 0xE7BA, Tone::Caution},
                         {"edit_clear", 0xE894, Tone::Ink},
                         {"icon_favorite", 0xE735, Tone::Caution},
                         {"folder", 0xE8B7, Tone::Ink},
                         {"tracked", 0xE7B3, Tone::Accent},
                         {"resources/internet-web-browser.png", 0xE774, Tone::Ink},
                     });

    add(":/MO/gui/contextmenu/", {
                                     {"all-mods.svg", 0xE8A9, Tone::Ink},
                                     {"categories.svg", 0xE8EC, Tone::Ink},
                                     {"update-check.svg", 0xE895, Tone::Ink},
                                     {"enable.svg", 0xE73E, Tone::Ink},
                                     {"disable.svg", 0xE711, Tone::Ink},
                                     {"rename.svg", 0xE8AC, Tone::Ink},
                                     {"reinstall.svg", 0xE777, Tone::Ink},
                                     {"remove.svg", 0xE74D, Tone::Ink},
                                     {"backup.svg", 0xEA35, Tone::Ink},
                                     {"endorse.svg", 0xE8E1, Tone::Ink},
                                     {"wont-endorse.svg", 0xE8E0, Tone::Ink},
                                     {"remap-category.svg", 0xE8AB, Tone::Ink},
                                     {"tracking.svg", 0xE7B3, Tone::Ink},
                                     {"visit.svg", 0xE8A7, Tone::Ink},
                                     {"explorer.svg", 0xE838, Tone::Ink},
                                     {"information.svg", 0xE946, Tone::Ink},
                                     {"create-mod.svg", 0xE8F4, Tone::Ink},
                                     {"separator.svg", 0xE76F, Tone::Ink},
                                     {"collapse.svg", 0xF166, Tone::Ink},
                                     {"expand.svg", 0xF164, Tone::Ink},
                                     {"export.svg", 0xEDE1, Tone::Ink},
                                     {"visibility-hide.svg", 0xED1A, Tone::Ink},
                                     {"visibility-show.svg", 0xE890, Tone::Ink},
                                     {"unlock.svg", 0xE785, Tone::Ink},
                                 });

    add(":/MO/gui/mainwindow/", {
                                    {"install.svg", 0xE896, Tone::Ink},
                                    {"profile.svg", 0xE77B, Tone::Ink},
                                    {"executables.svg", 0xE71D, Tone::Ink},
                                    {"tools.svg", 0xE90F, Tone::Ink},
                                    {"github-updates.svg", 0xE895, Tone::Ink},
                                    {"settings.svg", 0xE713, Tone::Ink},
                                    {"mod-page.svg", 0xE774, Tone::Ink},
                                    {"notifications.svg", 0xEA8F, Tone::Ink},
                                    {"help.svg", 0xE897, Tone::Ink},
                                    {"instance.svg", 0xE8AB, Tone::Ink},
                                    {"run.svg", 0xE768, Tone::Ink},
                                    {"explore-virtual-folder.svg", 0xE8DA, Tone::Ink},
                                    {"refresh.svg", 0xE72C, Tone::Ink},
                                    {"restore.svg", 0xE777, Tone::Ink},
                                    {"sort.svg", 0xE8CB, Tone::Ink},
                                    {"clear.svg", 0xE894, Tone::Ink},
                                    {"filter.svg", 0xE71C, Tone::Ink},
                                    {"shortcut-add.svg", 0xE71B, Tone::Ink},
                                    {"shortcut-remove.svg", 0xE74D, Tone::Ink},
                                    {"action-add-light.svg", 0xE710, Tone::Ink},
                                    {"action-down.svg", 0xE74B, Tone::Ink},
                                    {"action-reset.svg", 0xE7A7, Tone::Ink},
                                    {"action-up.svg", 0xE74A, Tone::Ink},
                                });

    add(":/MO/gui/mainwindow/status/",
        {
            {"warning.svg", 0xE7BA, Tone::Caution},
            {"error.svg", 0xE783, Tone::Critical},
            {"info.svg", 0xE946, Tone::Accent},
            {"about-revamped.svg", 0xE946, Tone::Ink},
            {"debug.svg", 0xEBE8, Tone::Muted},
            {"update.svg", 0xE896, Tone::Accent},
            {"backup.svg", 0xEA35, Tone::Muted},
            {"locked.svg", 0xE72E, Tone::Ink},
            {"attachment.svg", 0xE723, Tone::Ink},
            {"notes.svg", 0xE70B, Tone::Ink},
            {"hidden-files.svg", 0xED1A, Tone::Muted},
            {"not-endorsed.svg", 0xE8E1, Tone::Muted},
            {"alternate-game.svg", 0xE7FC, Tone::Caution},
            {"tracked.svg", 0xE7B3, Tone::Accent},
            {"awaiting.svg", 0xE823, Tone::Muted},
            {"plugin-flag.svg", 0xEA86, Tone::Ink},
            {"archive-neutral.svg", 0xF012, Tone::Muted},
            {"no-records.svg", 0xE9CE, Tone::Muted},
            {"cleanup.svg", 0xE75C, Tone::Ink},
            {"conflict-mixed.svg", 0xE8AB, Tone::Caution},
            {"conflict-overwrite.svg", 0xE74A, Tone::Success},
            {"conflict-overwritten.svg", 0xE74B, Tone::Critical},
            {"conflict-redundant.svg", 0xE711, Tone::Critical},
            {"loose-overwrite.svg", 0xE74A, Tone::Success},
            {"loose-overwritten.svg", 0xE74B, Tone::Critical},
            {"archive-mixed.svg", 0xF012, Tone::Caution},
            {"archive-winner.svg", 0xF012, Tone::Success},
            {"archive-loser.svg", 0xF012, Tone::Critical},
        });

    add(":/MO/gui/mainwindow/files/", {
                                          {"folder.svg", 0xE8B7, Tone::Ink},
                                          {"file.svg", 0xE7C3, Tone::Ink},
                                          {"executable.svg", 0xECAA, Tone::Ink},
                                          {"library.svg", 0xE950, Tone::Ink},
                                          {"game-data.svg", 0xE7B8, Tone::Ink},
                                          {"archive.svg", 0xF012, Tone::Ink},
                                          {"config.svg", 0xE713, Tone::Ink},
                                          {"script.svg", 0xE943, Tone::Ink},
                                          {"image.svg", 0xEB9F, Tone::Ink},
                                          {"save.svg", 0xE74E, Tone::Ink},
                                          {"text.svg", 0xF000, Tone::Ink},
                                      });

    add(":/MO/gui/content/", {
                                 {"plugin", 0xEA86, Tone::Ink},
                                 {"skyproc", 0xE945, Tone::Ink},
                                 {"texture", 0xEB9F, Tone::Ink},
                                 {"music", 0xEC4F, Tone::Ink},
                                 {"sound", 0xE8D6, Tone::Ink},
                                 {"interface", 0xE7F4, Tone::Ink},
                                 {"skse", 0xE943, Tone::Ink},
                                 {"extenderdata", 0xE8A5, Tone::Ink},
                                 {"script", 0xE943, Tone::Ink},
                                 {"mesh", 0xF158, Tone::Ink},
                                 {"bsa", 0xF012, Tone::Ink},
                                 {"menu", 0xE8FD, Tone::Ink},
                                 {"inifile", 0xE713, Tone::Ink},
                                 {"modgroup", 0xE8F1, Tone::Ink},
                                 {"facegen", 0xE77B, Tone::Ink},
                             });

    return t;
  }();

  return table;
}

// paints one glyph; the color is looked up on every paint so the icon follows
// the theme, and the pixmaps are cached per size, color and scale
// an icon drawn at the left of a wider box: the rest of the box is the gap
// between a button's icon and its text
class GapEngine : public QIconEngine
{
public:
  explicit GapEngine(const QIcon& inner) : m_inner(inner) {}

  QIconEngine* clone() const override { return new GapEngine(m_inner); }

  QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override
  {
    return size;
  }

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode,
             QIcon::State state) override
  {
    const int side = qMin(rect.width(), rect.height());
    m_inner.paint(painter,
                  QRect(rect.x(), rect.y() + (rect.height() - side) / 2, side, side),
                  Qt::AlignCenter, mode, state);
  }

  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
  {
    return scaledPixmap(size, mode, state, 1.0);
  }

  // size is in device pixels, as QIcon asks for it
  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state,
                       qreal scale) override
  {
    QPixmap result(size);
    result.fill(Qt::transparent);
    result.setDevicePixelRatio(scale);
    const QSizeF logical = QSizeF(size) / scale;
    const int side       = qMax(1, qRound(qMin(logical.width(), logical.height())));
    const QPixmap icon   = m_inner.pixmap(QSize(side, side), scale, mode, state);
    if (!icon.isNull()) {
      const QSizeF drawn = QSizeF(icon.size()) / icon.devicePixelRatio();
      QPainter painter(&result);
      painter.setRenderHint(QPainter::SmoothPixmapTransform);
      painter.drawPixmap(QRectF(QPointF((side - drawn.width()) / 2.0,
                                        (logical.height() - drawn.height()) / 2.0),
                                drawn),
                         icon, QRectF(icon.rect()));
    }
    return result;
  }

private:
  QIcon m_inner;
};

class GlyphEngine : public QIconEngine
{
public:
  GlyphEngine(char16_t codepoint, Tone tone) : m_codepoint(codepoint), m_tone(tone) {}

  void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode,
             QIcon::State state) override
  {
    const qreal scale = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const QPixmap pm  = scaledPixmap(rect.size(), mode, state, scale);
    const QSize logical =
        (QSizeF(pm.size()) / pm.devicePixelRatio()).toSize();
    QRect target(QPoint(0, 0), logical);
    target.moveCenter(rect.center());
    painter->drawPixmap(target, pm);
  }

  QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
  {
    return scaledPixmap(size, mode, state, 1.0);
  }

  QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State,
                       qreal scale) override
  {
    const int extent = qMax(1, qMin(size.width(), size.height()));
    QColor ink       = FluentIcons::color(m_tone);
    if (mode == QIcon::Disabled) {
      ink.setAlphaF(ink.alphaF() * 0.4);
    }

    const int pixels  = qMax(1, qRound(extent * scale));
    const QString key = QStringLiteral("fluentglyph-%1-%2-%3-%4")
                            .arg(int(m_codepoint), 0, 16)
                            .arg(pixels)
                            .arg(ink.rgba(), 0, 16)
                            .arg(scale);

    QPixmap pm;
    if (!QPixmapCache::find(key, &pm)) {
      pm = QPixmap(pixels, pixels);
      pm.fill(Qt::transparent);

      QPainter p(&pm);
      p.setRenderHint(QPainter::Antialiasing);
      p.setRenderHint(QPainter::TextAntialiasing);
      if (FluentIcons::hasGlyphFont()) {
        p.setFont(FluentIcons::font(pixels));
        p.setPen(ink);
        p.drawText(QRect(0, 0, pixels, pixels), Qt::AlignCenter,
                   QString(QChar(m_codepoint)));
      } else {
        p.drawImage(0, 0, svgGlyph(m_codepoint, pixels, ink));
      }
      p.end();

      // the ratio is part of the cached pixmap, so painting never detaches it
      pm.setDevicePixelRatio(scale);
      QPixmapCache::insert(key, pm);
    }

    return pm;
  }

  QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override
  {
    const int extent = qMin(size.width(), size.height());
    return {extent, extent};
  }

  QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override
  {
    QList<QSize> sizes;
    for (int s : Sizes) {
      sizes.append(QSize(s, s));
    }
    return sizes;
  }

  // "fluent:<code point>:<tone>", read back by inkVersion()
  QString iconName() override
  {
    return GlyphPrefix + QString::number(int(m_codepoint), 16) + QLatin1Char(':') +
           QString::number(int(m_tone));
  }

  bool isNull() override { return false; }

  QString key() const override { return QStringLiteral("fluentglyph"); }

  QIconEngine* clone() const override { return new GlyphEngine(m_codepoint, m_tone); }

private:
  char16_t m_codepoint;
  Tone m_tone;
};

// fingerprint of an icon's small pixmap, used to recognize icons that were
// created from a resource elsewhere (a .ui file, a plugin)
size_t fingerprint(const QIcon& icon)
{
  const QImage image =
      icon.pixmap(QSize(16, 16)).toImage().convertToFormat(QImage::Format_ARGB32);
  if (image.isNull()) {
    return 0;
  }
  return qHashBits(image.constBits(), static_cast<size_t>(image.sizeInBytes()),
                   static_cast<size_t>(image.width()));
}

// glyphs by the fingerprint of the resource they replace, computed on first
// use
const QHash<size_t, Glyph>& fingerprintTable()
{
  static const QHash<size_t, Glyph> table = [] {
    QHash<size_t, Glyph> t;
    const auto& glyphs = glyphTable();
    for (auto it = glyphs.begin(); it != glyphs.end(); ++it) {
      const size_t f = fingerprint(QIcon(it.key()));
      // the old 2.5.2 paths are aliases of the glyph SVGs, so two of them can
      // share a picture ("remove" and "indeterminate-checkbox"): the plain ink
      // wins over a colored tone
      if (f != 0 && (!t.contains(f) || it.value().tone == Tone::Ink)) {
        t.insert(f, it.value());
      }
    }
    return t;
  }();
  return table;
}

QPixmap recolor(const QPixmap& source, const QColor& ink)
{
  QImage image = source.toImage().convertToFormat(QImage::Format_ARGB32);

  // a glyph drawn in one color (the plugins paint theirs in the text color,
  // white on Dark) keeps its whole shape: only drawings with several colors
  // have pale fills to drop
  bool singleColor = true;
  QRgb first       = 0;
  bool seen        = false;
  for (int y = 0; y < image.height() && singleColor; ++y) {
    const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for (int x = 0; x < image.width(); ++x) {
      if (qAlpha(line[x]) < 128) {
        continue;
      }
      // antialiased edges round a little differently
      const QRgb color = line[x];
      if (!seen) {
        first = color;
        seen  = true;
      } else if (std::abs(qRed(color) - qRed(first)) > 4 ||
                 std::abs(qGreen(color) - qGreen(first)) > 4 ||
                 std::abs(qBlue(color) - qBlue(first)) > 4) {
        singleColor = false;
        break;
      }
    }
  }

  for (int y = 0; y < image.height(); ++y) {
    auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < image.width(); ++x) {
      const QRgb px   = line[x];
      const int alpha = qAlpha(px);
      if (alpha == 0) {
        continue;
      }
      // darker source pixels carry more ink; the pale tints the drawings use
      // as fills (almost white) nearly vanish
      const double luminance =
          (0.2126 * qRed(px) + 0.7152 * qGreen(px) + 0.0722 * qBlue(px)) / 255.0;
      const double strength =
          singleColor ? 1.0 : std::clamp((1.0 - luminance) / 0.55, 0.0, 1.0);
      // the ink's own opacity too: a disabled icon is drawn in a fainter ink
      line[x] = qRgba(ink.red(), ink.green(), ink.blue(),
                      static_cast<int>(alpha * strength * ink.alphaF()));
    }
  }
  QPixmap result = QPixmap::fromImage(image);
  result.setDevicePixelRatio(source.devicePixelRatio());
  return result;
}

QString cacheKey(const QIcon& icon, const QColor& ink)
{
  return QString::number(icon.cacheKey()) + QLatin1Char('/') + ink.name(QColor::HexArgb);
}
}  // namespace

namespace FluentIcons
{

QColor color(Tone tone)
{
  // a user theme recolors the glyphs too (its greys and accent; the status tones
  // keep their hue)
  return UserTheme::recolor(builtInColor(tone));
}

QColor builtInColor(Tone tone)
{
  const bool dark = RevampedTheme::isDark();

  switch (tone) {
  case Tone::Ink:
    return dark ? QColor(0xFF, 0xFF, 0xFF) : QColor(0x1A, 0x1A, 0x1A);
  case Tone::Muted:
    return dark ? QColor(0xC5, 0xC5, 0xC5) : QColor(0x5D, 0x5D, 0x5D);
  case Tone::Accent:
    return dark ? QColor(0x60, 0xCD, 0xFF) : QColor(0x00, 0x5F, 0xB8);
  case Tone::Success:
    return dark ? QColor(0x6C, 0xCB, 0x5F) : QColor(0x0F, 0x7B, 0x0F);
  case Tone::Caution:
    return dark ? QColor(0xFC, 0xE1, 0x00) : QColor(0x9D, 0x5D, 0x00);
  case Tone::Critical:
    return dark ? QColor(0xFF, 0x99, 0xA4) : QColor(0xC4, 0x2B, 0x1C);
  case Tone::OnAccent:
    return dark ? QColor(0x00, 0x00, 0x00) : QColor(0xFF, 0xFF, 0xFF);
  }

  return {};  // cov-exclude: every Tone returns above; this only satisfies the compiler
}

QFont font(int pixelSize)
{
  QFont f;
  f.setFamilies({QStringLiteral("Segoe Fluent Icons"),
                 QStringLiteral("Segoe MDL2 Assets")});
  f.setPixelSize(qMax(1, pixelSize));
  f.setHintingPreference(QFont::PreferNoHinting);
  return f;
}

QIcon glyph(char16_t codepoint, Tone tone)
{
  return QIcon(new GlyphEngine(codepoint, tone));
}

QImage glyphImage(char16_t codepoint, int pixels, const QColor& ink)
{
  return svgGlyph(codepoint, qMax(1, pixels), ink);
}

bool hasGlyphFont()
{
  static const bool found = [] {
    if (qEnvironmentVariableIntValue("MO2R_GLYPH_SVG") == 1) {
      log::info("MO2R_GLYPH_SVG=1: icon glyphs are drawn from their SVGs");
      return false;
    }
    const bool installed = QFontDatabase::hasFamily(QStringLiteral("Segoe Fluent Icons")) ||
                           QFontDatabase::hasFamily(QStringLiteral("Segoe MDL2 Assets"));
    if (!installed) {
      log::warn("neither Segoe Fluent Icons nor Segoe MDL2 Assets is installed: icon "
                "glyphs are drawn from their SVGs (Fluent UI System Icons)");
    }
    return installed;
  }();
  return found;
}

void drawGlyph(QPainter& painter, const QRectF& rect, char16_t codepoint,
               const QColor& ink, int pixelSize, Qt::Alignment alignment)
{
  pixelSize = qMax(1, pixelSize);
  if (hasGlyphFont()) {
    painter.save();
    painter.setFont(font(pixelSize));
    painter.setPen(ink);
    painter.drawText(rect, alignment, QString(QChar(codepoint)));
    painter.restore();
    return;
  }

  // the square the glyph's em box would take, placed as the text would be
  QRectF box(0, 0, pixelSize, pixelSize);
  if (alignment & Qt::AlignLeft) {
    box.moveLeft(rect.left());
  } else if (alignment & Qt::AlignRight) {
    box.moveRight(rect.right());
  } else {
    box.moveLeft(rect.center().x() - pixelSize / 2.0);
  }
  if (alignment & Qt::AlignTop) {
    box.moveTop(rect.top());
  } else if (alignment & Qt::AlignBottom) {
    box.moveBottom(rect.bottom());
  } else {
    box.moveTop(rect.center().y() - pixelSize / 2.0);
  }

  // in the ink asked for, cached as the glyph engine's pixmaps are: item views
  // draw these on every row
  const qreal scale = painter.device() ? painter.device()->devicePixelRatioF() : 1.0;
  const int pixels  = qMax(1, qRound(pixelSize * scale));
  const QString key = QStringLiteral("fluentsvgglyph-%1-%2-%3")
                          .arg(int(codepoint), 0, 16)
                          .arg(pixels)
                          .arg(ink.rgba(), 0, 16);
  QPixmap pm;
  if (!QPixmapCache::find(key, &pm)) {
    pm = QPixmap::fromImage(svgGlyph(codepoint, pixels, ink));
    QPixmapCache::insert(key, pm);
  }
  painter.save();
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.drawPixmap(box, pm, QRectF(pm.rect()));
  painter.restore();
}

namespace
{
// redraws a label's glyph picture in the new theme's color (see setGlyph)
class GlyphLabelFollower : public QObject
{
public:
  using QObject::QObject;

  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
      auto* label = qobject_cast<QLabel*>(watched);
      if (label != nullptr && label->text().isEmpty()) {
        const int size = label->property("fluentGlyphSize").toInt();
        label->setPixmap(glyph(char16_t(label->property("fluentGlyph").toInt()),
                               Tone(label->property("fluentGlyphTone").toInt()))
                             .pixmap(QSize(size, size), label->devicePixelRatioF()));
      }
    }
    return false;
  }
};
}  // namespace

void setGlyph(QLabel* label, char16_t codepoint, int pixelSize, Tone tone)
{
  if (hasGlyphFont()) {
    label->setText(QString(QChar(codepoint)));
    return;
  }
  label->setText({});
  label->setPixmap(glyph(codepoint, tone).pixmap(QSize(pixelSize, pixelSize),
                                                 label->devicePixelRatioF()));
  // the picture is in the theme's color of now: drawn again when the theme
  // changes (Settings applies one to the open windows, such as the main
  // window's summary badges), as the font glyph is by the style sheet
  label->setProperty("fluentGlyph", int(codepoint));
  label->setProperty("fluentGlyphSize", pixelSize);
  label->setProperty("fluentGlyphTone", int(tone));
  if (!label->property("fluentGlyphFollows").toBool()) {
    label->setProperty("fluentGlyphFollows", true);
    label->installEventFilter(new GlyphLabelFollower(label));
  }
}

void setGlyph(QAbstractButton* button, char16_t codepoint, int pixelSize, Tone tone)
{
  if (hasGlyphFont()) {
    button->setText(QString(QChar(codepoint)));
    return;
  }
  button->setText({});
  button->setIcon(glyph(codepoint, tone));
  button->setIconSize(QSize(pixelSize, pixelSize));
  if (auto* tool = qobject_cast<QToolButton*>(button)) {
    if (tool->toolButtonStyle() == Qt::ToolButtonTextOnly) {
      tool->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
  }
}

QIcon icon(const QString& resource)
{
  // glyph icons pick their colors when painted, so one per resource serves
  // every theme; item views ask for these on every row
  static QHash<QString, QIcon> glyphs;
  static QHash<QString, QIcon> originals;

  auto cached = glyphs.constFind(resource);
  if (cached != glyphs.constEnd()) {
    return *cached;
  }

  const auto& table = glyphTable();
  auto it           = table.find(resource);
  if (it != table.end()) {
    return *glyphs.insert(resource, glyph(it->codepoint, it->tone));
  }

  auto original = originals.constFind(resource);
  if (original != originals.constEnd()) {
    return *original;
  }
  return *originals.insert(resource, QIcon(resource));
}

QString imageUrl(const QString& resource, int size)
{
  // twice the size, so a scaled display still gets a sharp picture. The glyph
  // engine caches its pixmaps per color, so the pixmap's key changes with the
  // theme and the encoded picture is kept per key
  // bounded: each time Qt's pixmap cache drops and redraws a glyph, or the theme
  // changes, the key is new and the old picture would stay forever
  static QCache<qint64, QString> cache(64);
  const QPixmap pixmap = icon(resource).pixmap(QSize(size, size) * 2);
  if (const QString* hit = cache.object(pixmap.cacheKey())) {
    return *hit;
  }
  QByteArray png;
  QBuffer buffer(&png);
  buffer.open(QIODevice::WriteOnly);
  pixmap.save(&buffer, "PNG");
  const QString url =
      QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
  cache.insert(pixmap.cacheKey(), new QString(url));
  return url;
}

QIcon file(const QString& fileName, bool directory)
{
  // the icons are cached by icon(), so asking for one per row is cheap
  const auto fileIcon = [](const QString& name) {
    return FluentIcons::icon(QStringLiteral(":/MO/gui/mainwindow/files/") + name +
                             QStringLiteral(".svg"));
  };

  const auto typeGlyph = [](char16_t codepoint) {
    static QHash<char16_t, QIcon> icons;
    auto found = icons.constFind(codepoint);
    return found != icons.constEnd() ? *found
                                     : *icons.insert(codepoint, glyph(codepoint));
  };

  if (directory) {
    return fileIcon(QStringLiteral("folder"));
  }

  const QString extension = QFileInfo(fileName).suffix().toLower();
  if (extension == "exe" || extension == "com") {
    return fileIcon(QStringLiteral("executable"));
  }
  if (extension == "dll" || extension == "so" || extension == "dylib") {
    return fileIcon(QStringLiteral("library"));
  }
  // the game's containers also come as tpfbhd, hkxbdt, anibnd, behbnd...
  if (extension.endsWith("bdt") || extension.endsWith("bhd") || extension == "bin" ||
      extension == "dat") {
    return fileIcon(QStringLiteral("game-data"));
  }
  if (extension == "dcx" || extension.endsWith("bnd") || extension == "zip" ||
      extension == "7z" || extension == "rar" || extension == "tar" ||
      extension == "gz" || extension == "xz" || extension == "bsa" ||
      extension == "ba2" || extension == "pak") {
    return fileIcon(QStringLiteral("archive"));
  }
  if (extension == "ini" || extension == "json" || extension == "xml" ||
      extension == "toml" || extension == "yaml" || extension == "yml" ||
      extension == "cfg" || extension == "conf" || extension == "me3" ||
      extension == "vdf" || extension == "layout") {
    return fileIcon(QStringLiteral("config"));
  }
  if (extension == "hks" || extension == "lua" || extension == "py" ||
      extension == "js" || extension == "bat" || extension == "cmd" ||
      extension == "ps1" || extension == "sh") {
    return fileIcon(QStringLiteral("script"));
  }
  if (extension == "png" || extension == "jpg" || extension == "jpeg" ||
      extension == "dds" || extension == "tga" || extension == "bmp" ||
      extension == "gif" || extension == "webp" || extension == "ico") {
    return fileIcon(QStringLiteral("image"));
  }
  // Elden Ring saves, Seamless Co-op (co2), Convergence (cnv) and Reforged (err)
  const auto isSave = [](const QString& suffix) {
    return suffix == "sl2" || suffix == "co2" || suffix == "cnv" || suffix == "err";
  };
  if (isSave(extension)) {
    return fileIcon(QStringLiteral("save"));
  }
  // a copy of a save still reads as a save; a copy of anything else doesn't
  if (extension.startsWith("bak") || extension == "prev" || extension == "dsasbak") {
    if (isSave(QFileInfo(QFileInfo(fileName).completeBaseName()).suffix().toLower())) {
      return fileIcon(QStringLiteral("save"));
    }
    return typeGlyph(0xEA35);
  }
  if (extension == "wem" || extension == "wav" || extension == "bnk" ||
      extension == "mp3" || extension == "ogg" || extension == "flac") {
    return typeGlyph(0xE8D6);
  }
  if (extension == "bk2" || extension == "mp4" || extension == "webm") {
    return typeGlyph(0xE714);
  }
  if (extension == "gfx") {
    return typeGlyph(0xE7F4);
  }
  if (extension == "lnk") {
    return typeGlyph(0xE71B);
  }
  if (extension == "txt" || extension == "md" || extension == "log" ||
      extension == "csv") {
    return fileIcon(QStringLiteral("text"));
  }

  return fileIcon(QStringLiteral("file"));
}

bool isGlyph(const QIcon& icon)
{
  return !icon.isNull() && icon.name().startsWith(GlyphPrefix);
}

QIcon fluent(const QIcon& icon)
{
  if (icon.isNull() || isGlyph(icon)) {
    return icon;
  }

  // the same QIcon is often set on many actions; remember the answer per
  // icon. Plugins and views create icons all the time, so keep the most
  // recent ones only.
  static QCache<qint64, std::optional<Glyph>> known(1024);
  const std::optional<Glyph>* answer = known.object(icon.cacheKey());
  if (answer == nullptr) {
    const auto& table = fingerprintTable();
    auto match        = table.find(fingerprint(icon));
    auto* found       = new std::optional<Glyph>(
        match == table.end() ? std::nullopt : std::optional<Glyph>(*match));
    known.insert(icon.cacheKey(), found);
    answer = found;
  }

  if (!answer->has_value()) {
    return icon;
  }
  return glyph((*answer)->codepoint, (*answer)->tone);
}

QIcon monochrome(const QIcon& icon, const QColor& ink)
{
  if (icon.isNull()) {
    return icon;
  }

  static QCache<QString, QIcon> cache(400);
  const QString key = cacheKey(icon, ink);
  if (const QIcon* cached = cache.object(key)) {
    return *cached;
  }

  QIcon result;
  for (int size : Sizes) {
    for (auto mode : {QIcon::Normal, QIcon::Disabled}) {
      const QPixmap pixmap = icon.pixmap(QSize(size, size), QIcon::Normal);
      if (pixmap.isNull()) {
        continue;
      }
      QColor color = ink;
      if (mode == QIcon::Disabled) {
        color.setAlphaF(color.alphaF() * 0.4);
      }
      result.addPixmap(recolor(pixmap, color), mode);
    }
  }
  cache.insert(key, new QIcon(result));
  return result;
}

// the same glyph in the text color: buttons and menu entries show their
// icons in ink like Windows 11 (status colors are for status indicators);
// null when the icon already is an ink glyph
QIcon inkVersion(const QIcon& glyphIcon)
{
  const QStringList parts = glyphIcon.name().mid(GlyphPrefix.size()).split(QLatin1Char(':'));
  if (parts.size() != 2 || parts[1].toInt() == int(Tone::Ink)) {
    return {};
  }
  bool ok                 = false;
  const char16_t codepoint = static_cast<char16_t>(parts[0].toUInt(&ok, 16));
  if (!ok) {
    return {};
  }
  static QHash<char16_t, QIcon> inked;
  auto it = inked.constFind(codepoint);
  if (it == inked.constEnd()) {
    it = inked.insert(codepoint, glyph(codepoint, Tone::Ink));
  }
  return *it;
}

// gives an action's or a button's icon the Fluent look: the glyph of a known
// resource, or a monochrome copy of anything else. When code or the style
// sheet has put a different icon there since, that one becomes the new
// original.
template <class T>
void restyle(T* object, const QColor& ink)
{
  const QIcon current = object->icon();
  if (current.isNull()) {
    return;
  }
  if (isGlyph(current)) {
    if (const QIcon inked = inkVersion(current); !inked.isNull()) {
      object->setIcon(inked);
    }
    return;
  }

  const bool ours = current.cacheKey() == object->property(ShownProperty).toLongLong();
  if (ours && object->property(InkProperty).template value<QColor>() == ink) {
    return;
  }

  const QIcon original =
      ours ? object->property(OriginalProperty).template value<QIcon>() : current;

  const QIcon glyphIcon = fluent(original);
  if (isGlyph(glyphIcon)) {
    const QIcon inked = inkVersion(glyphIcon);
    object->setIcon(inked.isNull() ? glyphIcon : inked);
    return;
  }

  const QIcon result = monochrome(original, ink);
  object->setProperty(OriginalProperty, QVariant::fromValue(original));
  object->setIcon(result);
  object->setProperty(ShownProperty, result.cacheKey());
  object->setProperty(InkProperty, ink);
}

void apply(QMenu* menu)
{
  if (menu == nullptr) {
    return;
  }

  const QColor ink = menu->palette().color(QPalette::Active, QPalette::Text);
  for (QAction* action : menu->actions()) {
    restyle(action, ink);
  }
}

void apply(QAbstractButton* button)
{
  if (button == nullptr) {
    return;
  }

  // a push button with an icon and a text: the gap between them (command
  // links lay out their own icon); tool buttons that show their text beside
  // the icon too, except on toolbars, which space their own, and those that
  // keep their icon (the run button sets its gap itself)
  auto* push = qobject_cast<QPushButton*>(button);
  auto* tool = qobject_cast<QToolButton*>(button);
  const bool spaced =
      (push != nullptr && qobject_cast<QCommandLinkButton*>(button) == nullptr) ||
      (tool != nullptr && tool->toolButtonStyle() == Qt::ToolButtonTextBesideIcon &&
       qobject_cast<QToolBar*>(button->parentWidget()) == nullptr &&
       !button->property("fluentKeepIcon").toBool());
  if (spaced) {
    // back to the icon and size the button had, so restyling sees its icon
    // and the gap is never added twice
    const QVariant base = button->property(GapSizeProperty);
    if (base.isValid() &&
        button->iconSize() == base.toSize() + QSize(IconGap, 0)) {
      button->setIconSize(base.toSize());
    }
    if (!button->icon().isNull() &&
        button->icon().cacheKey() == button->property(GapIconProperty).toLongLong()) {
      button->setIcon(button->property(GapInnerProperty).value<QIcon>());
    }
  }

  if (!button->property("fluentKeepIcon").toBool() &&
      qobject_cast<QToolBar*>(button->parentWidget()) == nullptr) {
    restyle(button, button->palette().color(QPalette::Active, QPalette::ButtonText));
  }

  if (spaced && !button->icon().isNull() && !button->text().isEmpty()) {
    const QIcon inner = button->icon();
    const QSize size  = button->iconSize();
    const QIcon withGap(new GapEngine(inner));
    button->setProperty(GapInnerProperty, QVariant::fromValue(inner));
    button->setProperty(GapSizeProperty, size);
    button->setIcon(withGap);
    button->setIconSize(size + QSize(IconGap, 0));
    button->setProperty(GapIconProperty, withGap.cacheKey());
  }
}

void applyIfNew(QAbstractButton* button)
{
  if (button != nullptr && !button->icon().isNull() &&
      button->icon().cacheKey() == button->property(GapIconProperty).toLongLong()) {
    return;
  }
  apply(button);
}

QIcon withGap(const QIcon& icon)
{
  return QIcon(new GapEngine(icon));
}

int gapWidth()
{
  return IconGap;
}

}  // namespace FluentIcons
