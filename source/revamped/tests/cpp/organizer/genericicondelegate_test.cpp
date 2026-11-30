// MO2 Revamped: tests for the delegate that paints the icons a model gives for a cell
// (genericicondelegate.cpp: the plugin list's flags) (not shipped): the icons of its role in
// order, the empty places that keep them aligned, and their removal in a narrow column. Icons
// are painted from picture files into an image. Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests genericicondelegate_test
#include "testkit.h"

#include <QApplication>
#include <QHeaderView>
#include <QImage>
#include <QPainter>
#include <QStandardItemModel>
#include <QTreeView>

// the delegate's file includes the plugin list's header and uses nothing of it
#define PLUGINLIST_H

#include "genericicondelegate.cpp"

namespace
{
constexpr int Role = Qt::UserRole + 7;

QString g_red, g_blue;

QString picture(const QString& dir, const QString& name, const QColor& color)
{
  QImage image(16, 16, QImage::Format_ARGB32);
  image.fill(color);
  const QString path = dir + "/" + name + ".png";
  image.save(path);
  return path;
}

// the count of icons, which only subclasses may ask
struct Access : IconDelegate
{
  using IconDelegate::getNumIcons;
};

struct Rig
{
  QStandardItemModel model{1, 2};
  QTreeView view;

  Rig()
  {
    view.setModel(&model);
    view.header()->setStretchLastSection(false);
    view.header()->resizeSection(1, 200);
  }

  // the cell as painted: 60 by 20, wide enough for three icons of 16 and their gaps
  QImage paint(const IconDelegate& delegate, const QModelIndex& index)
  {
    QImage image(60, 20, QImage::Format_ARGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    QStyleOptionViewItem option;
    option.initFrom(&view);
    option.rect = image.rect();
    delegate.paint(&painter, option, index);
    return image;
  }

  // the colors in the middle of the three places
  static QList<QColor> places(const QImage& image)
  {
    // 3 icons of 16 with gaps of 4, centered: they start at 2, 22 and 42
    return {image.pixelColor(10, 10), image.pixelColor(30, 10),
            image.pixelColor(50, 10)};
  }
};

void testIcons()
{
  Rig r;
  GenericIconDelegate delegate(&r.view, Role, 1, 150);
  CHECK(delegate.parent() == &r.view);
  const QModelIndex cell = r.model.index(0, 1);
  r.model.setData(cell, QVariantList{g_red, QString(), g_blue}, Role);
  r.model.setData(cell, QVariantList{g_blue}, Qt::UserRole + 1);

  // an empty one keeps its place, so the same icons line up
  CHECK(Rig::places(r.paint(delegate, cell)) ==
        QList<QColor>({Qt::red, Qt::white, Qt::blue}));
  CHECK((static_cast<IconDelegate&>(delegate).*&Access::getNumIcons)(cell) == 3);

  // narrow: the empty places go
  r.view.header()->resizeSection(1, 100);
  const QImage narrow = r.paint(delegate, cell);
  // two icons, centered: they start at 12 and 32
  CHECK(narrow.pixelColor(20, 10) == QColor(Qt::red));
  CHECK(narrow.pixelColor(40, 10) == QColor(Qt::blue));

  // another column's width changes nothing
  r.view.header()->resizeSection(0, 300);
  CHECK(r.paint(delegate, cell) == narrow);
  r.view.header()->resizeSection(1, 150);
  CHECK(Rig::places(r.paint(delegate, cell)) ==
        QList<QColor>({Qt::red, Qt::white, Qt::blue}));

  // nothing for the role, or no cell: no icons
  const QList<QColor> blank{Qt::white, Qt::white, Qt::white};
  CHECK(Rig::places(r.paint(delegate, r.model.index(0, 0))) == blank);
  CHECK(Rig::places(r.paint(delegate, QModelIndex())) == blank);
}

void testDefaults()
{
  Rig r;
  // by default the role is the one after the user role, and no column makes it narrow
  GenericIconDelegate delegate(&r.view);
  const QModelIndex cell = r.model.index(0, 1);
  r.model.setData(cell, QVariantList{QString(), g_blue, g_red}, Qt::UserRole + 1);
  r.view.header()->resizeSection(1, 40);
  CHECK(Rig::places(r.paint(delegate, cell)) ==
        QList<QColor>({Qt::white, Qt::blue, Qt::red}));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setStyle("Fusion");
  const QString dir = kit::scratch("genericicondelegate");
  g_red             = picture(dir, "red", Qt::red);
  g_blue            = picture(dir, "blue", Qt::blue);

  testIcons();
  testDefaults();

  QDir(dir).removeRecursively();
  return kit::finish("genericicondelegate_test");
}
