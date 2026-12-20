// MO2 Revamped: part of modlistview_test.cpp (not shipped): what the mod list's delegates
// paint (the status pills, the icons of the flags, contents, conflicts and versions), the
// counters, the marks of a scroll bar and the card that says what a drop does. Pictures and
// the shapes and texts a painting is made of are read back.

// ---- what a painting is made of: its filled shapes and the texts written over them

struct Pill
{
  QRectF rect;
  QColor fill;
  QString text;
  QColor ink;
};

class PillEngine : public QPaintEngine
{
public:
  std::vector<Pill> shapes;
  // the text written, shape by shape; shapes without text are left out
  std::vector<Pill> pills() const
  {
    std::vector<Pill> result;
    for (const Pill& p : shapes) {
      if (!p.text.isEmpty()) {
        result.push_back(p);
      }
    }
    return result;
  }

  PillEngine() : QPaintEngine(QPaintEngine::AllFeatures) {}
  bool begin(QPaintDevice*) override { return true; }
  bool end() override { return true; }
  Type type() const override { return QPaintEngine::User; }
  void updateState(const QPaintEngineState& s) override
  {
    if (s.state() & QPaintEngine::DirtyPen) {
      m_pen = s.pen();
    }
    if (s.state() & QPaintEngine::DirtyBrush) {
      m_brush = s.brush();
    }
  }
  void drawPath(const QPainterPath& path) override
  {
    if (m_brush.style() == Qt::SolidPattern) {
      shapes.push_back({path.boundingRect(), m_brush.color(), {}, {}});
    }
  }
  void drawPolygon(const QPointF*, int, PolygonDrawMode) override {}
  void drawPolygon(const QPoint*, int, PolygonDrawMode) override {}
  void drawPixmap(const QRectF&, const QPixmap&, const QRectF&) override {}
  void drawImage(const QRectF&, const QImage&, const QRectF&,
                 Qt::ImageConversionFlags) override
  {}
  void drawTextItem(const QPointF&, const QTextItem& item) override
  {
    if (!shapes.empty()) {
      shapes.back().text += item.text();
      shapes.back().ink = m_pen.color();
    }
  }

private:
  QPen m_pen;
  QBrush m_brush;
};

class PillDevice : public QPaintDevice
{
public:
  mutable PillEngine engine;
  QPaintEngine* paintEngine() const override { return &engine; }

protected:
  int metric(PaintDeviceMetric m) const override
  {
    switch (m) {
    case PdmWidth:
    case PdmHeight:
      return 1000;
    case PdmWidthMM:
    case PdmHeightMM:
      return 264;
    case PdmDpiX:
    case PdmDpiY:
    case PdmPhysicalDpiX:
    case PdmPhysicalDpiY:
      return 96;
    case PdmDepth:
      return 32;
    case PdmNumColors:
      return 1 << 24;
    case PdmDevicePixelRatio:
      return 1;
    case PdmDevicePixelRatioScaled:
      return static_cast<int>(devicePixelRatioFScale());
    default:
      return QPaintDevice::metric(m);
    }
  }
};

// a theme's style: it draws no item of its own, and says in which state it was asked to
class SilentItems : public QProxyStyle
{
public:
  mutable QStyle::State asked;
  void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                   const QWidget* widget) const override
  {
    if (element == CE_ItemViewItem) {
      asked = option->state;
      return;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
  }
};

// pixels painted at all, within an area
QRect inkedBox(const QImage& image, const QRect& area)
{
  QRect box;
  for (int y = std::max(0, area.top()); y <= area.bottom() && y < image.height(); ++y) {
    for (int x = std::max(0, area.left()); x <= area.right() && x < image.width(); ++x) {
      if (qAlpha(image.pixel(x, y)) > 40) {
        box = box.isNull() ? QRect(x, y, 1, 1) : box.united(QRect(x, y, 1, 1));
      }
    }
  }
  return box;
}

// pixels close to a color, whatever the blending left of it
int nearColor(const QImage& image, const QRect& area, const QColor& c, int off = 40)
{
  int n = 0;
  for (int y = std::max(0, area.top()); y <= area.bottom() && y < image.height(); ++y) {
    for (int x = std::max(0, area.left()); x <= area.right() && x < image.width(); ++x) {
      const QColor p = image.pixelColor(x, y);
      if (p.alpha() > 100 && std::abs(p.red() - c.red()) <= off &&
          std::abs(p.green() - c.green()) <= off &&
          std::abs(p.blue() - c.blue()) <= off) {
        ++n;
      }
    }
  }
  return n;
}

// ---- the status pills

void statusPills()
{
  Rig r("status");
  const FluentStatusDelegate delegate;
  QStandardItemModel model(1, 1);
  const QModelIndex cell = model.index(0, 0);
  const auto pointAt     = [&](const QString& name) {
    model.setData(cell, static_cast<int>(r.id(name)), ModList::IndexRole);
  };
  const auto painted = [&](int width) {
    PillDevice device;
    QStyleOptionViewItem option;
    option.rect = QRect(0, 0, width, 30);
    option.font = QApplication::font();
    {
      QPainter painter(&device);
      delegate.paint(&painter, option, cell);
    }
    return device.engine.pills();
  };
  const auto texts = [&](int width) {
    QStringList result;
    for (const Pill& p : painted(width)) {
      result << p.text;
    }
    return result.join('|');
  };
  const QString up(QChar(0x2191)), down(QChar(0x2193)), both(QChar(0x2195));

  QSharedPointer<ViewMod> a = r.mod("A1");
  pointAt("A1");
  CHECK(painted(400).empty());
  CHECK(FluentStatusDelegate::sortKey(a) == 0);

  struct Case
  {
    std::vector<ModInfo::EConflictFlag> flags;
    std::size_t others;
    QString text;
    quint64 side;
  };
  const Case cases[] = {
      {{ModInfo::FLAG_CONFLICT_OVERWRITE}, 1, up + " 1 conflict", 1},
      {{ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE}, 2, up + " 2 conflicts", 1},
      {{ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE}, 2, up + " 2 conflicts", 1},
      {{ModInfo::FLAG_CONFLICT_MIXED}, 4, both + " 4 conflicts", 2},
      {{ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED}, 4, both + " 4 conflicts", 2},
      {{ModInfo::FLAG_CONFLICT_OVERWRITE,
        ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN},
       5, both + " 5 conflicts", 2},
      {{ModInfo::FLAG_CONFLICT_OVERWRITTEN}, 3, down + " 3 conflicts", 3},
      {{ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN}, 1, down + " 1 conflict", 3},
      {{ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN}, 3, down + " 3 conflicts", 3},
      // other mods share files, but nobody wins
      {{ModInfo::FLAG_OVERWRITE_CONFLICT}, 2, "2 conflicts", 0},
      {{}, 7, "7 conflicts", 0},
      {{ModInfo::FLAG_CONFLICT_REDUNDANT}, 6, "Fully overwritten", 4},
      {{ModInfo::FLAG_CONFLICT_OVERWRITE, ModInfo::FLAG_CONFLICT_REDUNDANT}, 6,
       "Fully overwritten", 4},
  };
  for (const Case& c : cases) {
    a->m_conflictFlags = c.flags;
    a->conflictCount   = c.others;
    CHECK(texts(400) == c.text);
    // sorted: updates first, then the side, then how many
    const quint64 count = c.side == 4 ? 0 : c.others;
    CHECK(FluentStatusDelegate::sortKey(a) == ((c.side << 32) | count));
  }
  a->m_conflictFlags = {};
  a->conflictCount   = 0;
  CHECK(painted(400).empty());

  // the Nexus labels: a removed file says only that
  const quint64 updated = 1ull << 40;
  a->m_update           = true;
  CHECK(texts(400) == "New version");
  CHECK(FluentStatusDelegate::sortKey(a) == updated);
  a->m_fileStatus = NexusInterface::FileStatus::REMOVED;
  a->m_downgrade  = true;
  CHECK(texts(400) == "Removed from Nexus");
  a->m_update = a->m_downgrade = false;
  CHECK(texts(400) == "Removed from Nexus");
  CHECK(FluentStatusDelegate::sortKey(a) == updated);
  a->m_fileStatus = 0;
  a->m_downgrade  = true;
  CHECK(texts(400) == "Older on Nexus");
  CHECK(FluentStatusDelegate::sortKey(a) == updated);
  a->m_downgrade = false;

  // two pills: full where they fit, short where they don't, and cut at the edge
  a->m_update        = true;
  a->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITE};
  a->conflictCount   = 2;
  CHECK(FluentStatusDelegate::sortKey(a) == (updated | (1ull << 32) | 2));
  auto wide = painted(400);
  CHECK(texts(400) == "New version|" + up + " 2 conflicts");
  if (wide.size() == 2) {
    // side by side from the left, 4 pixels apart, in the row's middle
    CHECK(std::abs(wide[0].rect.left() - 6) <= 1);
    CHECK(std::abs(wide[1].rect.left() - wide[0].rect.right() - 4) <= 1.5);
    CHECK(std::abs(wide[0].rect.center().y() - 15) <= 1.5);
    CHECK(wide[0].rect.height() <= 24);
    CHECK(wide[1].rect.right() <= 394);
  }
  CHECK(texts(150) == "New version|" + up + " 2");
  // no room for the second
  const auto narrow = painted(100);
  CHECK(narrow.size() >= 1 && narrow[0].text == "New version");
  const auto narrower = painted(60);
  CHECK(narrower.size() == 1 && narrower[0].text.endsWith(QChar(0x2026)) &&
        narrower[0].rect.right() <= 54.5);
  CHECK(painted(30).empty());
  // a single pill is never shortened to its number
  a->m_update = false;
  CHECK(texts(70).contains(QChar(0x2026)));

  // the colors of each tone, light and dark
  struct Tone
  {
    std::vector<ModInfo::EConflictFlag> flags;
    bool update;
    QColor light, lightInk, dark, darkInk;
  };
  const Tone tones[] = {
      {{}, true, "#DCE8F5", "#005FB8", "#1F3443", "#60CDFF"},
      {{ModInfo::FLAG_CONFLICT_OVERWRITE}, false, "#DFF6DD", "#0E700E", "#2A3B22",
       "#9FD89F"},
      {{ModInfo::FLAG_CONFLICT_MIXED}, false, "#FFF4CE", "#6B4A00", "#433519",
       "#F5D58C"},
      {{ModInfo::FLAG_CONFLICT_REDUNDANT}, false, "#FDE7E9", "#C42B1C", "#442726",
       "#FF99A4"},
  };
  for (const bool dark : {false, true}) {
    qApp->setProperty("revampedDark", dark);
    for (const Tone& t : tones) {
      a->m_conflictFlags = t.flags;
      a->conflictCount   = t.flags.empty() ? 0 : 1;
      a->m_update        = t.update;
      const auto pills   = painted(400);
      CHECK(pills.size() == 1 && pills[0].fill == (dark ? t.dark : t.light) &&
            pills[0].ink == (dark ? t.darkInk : t.lightInk));
    }
  }
  qApp->setProperty("revampedDark", false);

  // separators, Overwrite and what the game brings say nothing, whatever they claim;
  // nor does a cell that is no mod's
  for (const QString& name : {QString("SepA"), QString("Overwrite"), QString("DLC")}) {
    auto m             = r.mod(name);
    m->m_update        = true;
    m->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITE};
    pointAt(name);
    CHECK(painted(400).empty());
    CHECK(FluentStatusDelegate::sortKey(m) == 0);
  }
  CHECK(FluentStatusDelegate::sortKey(ModInfo::Ptr()) == 0);
  for (const QVariant& none : {QVariant(), QVariant(-1), QVariant(1000),
                               QVariant("not a number")}) {
    model.setData(cell, none, ModList::IndexRole);
    CHECK(painted(400).empty());
  }

  // wide enough for a pill
  QStyleOptionViewItem option;
  CHECK(delegate.sizeHint(option, cell).width() == 140);
  model.setData(cell, QString(60, 'W'), Qt::DisplayRole);
  CHECK(delegate.sizeHint(option, cell).width() > 140);
}

// a colored row outside the mod list: its band, lighter under the mouse or selected
void statusBand()
{
  const FluentStatusDelegate delegate;
  QStandardItemModel model(1, 1);
  const QModelIndex cell = model.index(0, 0);
  const QColor own(120, 60, 30);
  model.setData(cell, own, Qt::BackgroundRole);
  SilentItems style;
  QWidget host;
  host.setStyle(&style);
  const auto paint = [&](QStyle::State state) {
    QImage image(120, 24, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QStyleOptionViewItem option;
    option.rect   = image.rect();
    option.widget = &host;
    option.state  = state;
    QPainter painter(&image);
    delegate.paint(&painter, option, cell);
    painter.end();
    return image;
  };
  const std::pair<QStyle::State, QColor> states[] = {
      {QStyle::State_Enabled, own},
      {QStyle::State_Enabled | QStyle::State_MouseOver,
       own.lighter(ModListView::HoverLighter)},
      {QStyle::State_Enabled | QStyle::State_Selected,
       own.lighter(ModListView::SelectedLighter)},
      {QStyle::State_Enabled | QStyle::State_Selected | QStyle::State_MouseOver,
       own.lighter(ModListView::SelectedLighter)}};
  for (const auto& [state, wanted] : states) {
    const QImage image = paint(state);
    CHECK(image.pixelColor(60, 12).rgb() == wanted.rgb());
    // a pixel above and below stays the row's
    CHECK(image.pixelColor(60, 0) == QColor(Qt::white));
    CHECK(image.pixelColor(60, 23) == QColor(Qt::white));
    // the style draws no selection of its own over the color
    CHECK(!(style.asked & (QStyle::State_Selected | QStyle::State_MouseOver)));
  }
  // without a color the style keeps the state
  model.setData(cell, QVariant(), Qt::BackgroundRole);
  const QImage image = paint(QStyle::State_Enabled | QStyle::State_Selected);
  CHECK(image.pixelColor(60, 12) == QColor(Qt::white));
  CHECK(style.asked & QStyle::State_Selected);
}

// the same column in the mod list: the row's mark and the separator's color under it
void statusColumn()
{
  Rig r("statuscolumn");
  ModListView& v = *r.view;
  v.setStyleSheet("QTreeView::item { background: transparent; border: 0px; }");
  r.settings->colors().setModlistOverwritingLoose(QColor(100, 60, 20));
  r.mod("A2")->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITE};
  r.mod("A2")->conflictCount   = 1;
  r.mod("A1")->under           = {r.id("A2")};
  v.setColumnHidden(ModList::COL_CONFLICTFLAGS, false);
  v.header()->resizeSection(ModList::COL_CONFLICTFLAGS, 170);
  r.select({"A1"});
  settle(v);
  QCoreApplication::processEvents();
  const QImage image = v.viewport()->grab().toImage();
  const QRect marked = shownAt(v, r.at("A2", ModList::COL_CONFLICTFLAGS));
  const QRect plain  = shownAt(v, r.at("B1", ModList::COL_CONFLICTFLAGS));
  const QRect sep    = shownAt(v, r.at("SepA", ModList::COL_CONFLICTFLAGS));
  // the pill
  CHECK(countColor(image, marked, QColor("#DFF6DD")) > 100);
  CHECK(countColor(image, plain, QColor("#DFF6DD")) == 0);
  // around it, the mark's color over the row's background
  const QColor mark = Peek::marker(v, r.at("A2"));
  CHECK(mark.isValid());
  const auto banded = [&](const QRect& area, const QColor& color) {
    return std::max(
        countColor(image, area, over(v.palette().base().color(), color)),
        countColor(image, area, over(v.palette().alternateBase().color(), color)));
  };
  CHECK(banded(marked, mark) > 300);
  CHECK(banded(plain, mark) == 0);
  // the separator's own color runs through the column
  const QColor tint = r.at("SepA", ModList::COL_CONFLICTFLAGS)
                          .data(Qt::BackgroundRole)
                          .value<QColor>();
  CHECK(tint.rgb() == QColor(10, 120, 40).rgb());
  CHECK(banded(sep, tint) > sep.width() * sep.height() / 2);
}

// ---- the icons of the flags, the conflicts and the contents

class FlagPeek : public ModFlagIconDelegate
{
public:
  using ModFlagIconDelegate::getFlagIcon;
  using ModFlagIconDelegate::getIcons;
  using ModFlagIconDelegate::getIconsForFlags;
  using ModFlagIconDelegate::getNumIcons;
  using ModFlagIconDelegate::ModFlagIconDelegate;
};

class ConflictPeek : public ModConflictIconDelegate
{
public:
  using ModConflictIconDelegate::getFlagIcon;
  using ModConflictIconDelegate::getIcons;
  using ModConflictIconDelegate::getIconsForFlags;
  using ModConflictIconDelegate::getNumIcons;
  using ModConflictIconDelegate::ModConflictIconDelegate;
};

class ContentPeek : public ModContentIconDelegate
{
public:
  using ModContentIconDelegate::getIcons;
  using ModContentIconDelegate::getNumIcons;
  using ModContentIconDelegate::ModContentIconDelegate;
};

class FixedIcons : public IconDelegate
{
public:
  using IconDelegate::IconDelegate;
  QList<QString> icons;

protected:
  QList<QString> getIcons(const QModelIndex&) const override { return icons; }
  size_t getNumIcons(const QModelIndex&) const override { return icons.size(); }
};

QString statusIcon(const char* name)
{
  return QString(":/MO/gui/mainwindow/status/%1.svg").arg(name);
}

QImage delegatePicture(const QAbstractItemDelegate& delegate, const QModelIndex& index,
                       const QSize& size)
{
  QImage image(size, QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::transparent);
  QStyleOptionViewItem option;
  option.rect  = image.rect();
  option.state = QStyle::State_Enabled;
  QPainter painter(&image);
  delegate.paint(&painter, option, index);
  painter.end();
  return image;
}

void iconDelegate()
{
  QStandardItemModel model(1, 1);
  const QModelIndex cell = model.index(0, 0);
  model.setData(cell, "WWWW", Qt::DisplayRole);
  FixedIcons delegate(nullptr);

  // without a view, the cell is painted as any other: its text
  const QImage text = delegatePicture(delegate, cell, QSize(100, 30));
  CHECK(!inkedBox(text, text.rect()).isNull());

  model.setData(cell, QVariant(), Qt::DisplayRole);
  CHECK(inkedBox(delegatePicture(delegate, cell, QSize(100, 30)),
                 QRect(0, 0, 100, 30))
            .isNull());
  // an empty name keeps its place; the group is in the cell's middle
  delegate.icons = {QString(), statusIcon("error")};
  QImage image   = delegatePicture(delegate, cell, QSize(100, 30));
  QRect box      = inkedBox(image, image.rect());
  CHECK(!box.isNull() && QRect(52, 7, 16, 16).contains(box));
  CHECK(nearColor(image, box, FluentIcons::color(FluentIcons::Tone::Critical)) > 3);
  // narrower cells make smaller icons, down to a pixel
  delegate.icons = {statusIcon("error"), statusIcon("error")};
  image          = delegatePicture(delegate, cell, QSize(28, 30));
  box            = inkedBox(image, image.rect());
  CHECK(!box.isNull() && box.width() <= 24 && box.height() <= 10);
  delegate.icons = {statusIcon("error"), statusIcon("error"), statusIcon("error")};
  image          = delegatePicture(delegate, cell, QSize(9, 30));
  box            = inkedBox(image, image.rect());
  CHECK(box.isNull() || box.height() <= 1);

  // an icon that can't be loaded is reported once
  kit::logLines().clear();
  delegate.icons = {"nowhere/missing.icon"};
  delegatePicture(delegate, cell, QSize(60, 30));
  CHECK(kit::logHas("failed to load icon nowhere/missing.icon"));
  delegatePicture(delegate, cell, QSize(60, 30));
  CHECK(!kit::logHas("failed to load icon"));
}

void flagIcons()
{
  Rig r("flagicons");
  ModListView& v = *r.view;
  FlagPeek delegate(&v, ModList::COL_FLAGS, 120);

  const std::pair<ModInfo::EFlag, const char*> known[] = {
      {ModInfo::FLAG_BACKUP, "backup"},
      {ModInfo::FLAG_INVALID, "error"},
      {ModInfo::FLAG_NOTENDORSED, "not-endorsed"},
      {ModInfo::FLAG_NOTES, "notes"},
      {ModInfo::FLAG_HIDDEN_FILES, "hidden-files"},
      {ModInfo::FLAG_ALTERNATE_GAME, "alternate-game"},
      {ModInfo::FLAG_TRACKED, "tracked"}};
  for (const auto& [flag, name] : known) {
    CHECK(FlagPeek::getFlagIcon(flag) == statusIcon(name));
    CHECK(!FluentIcons::icon(statusIcon(name)).isNull());
  }
  kit::logLines().clear();
  for (const auto flag : {ModInfo::FLAG_FOREIGN, ModInfo::FLAG_SEPARATOR,
                          ModInfo::FLAG_OVERWRITE, ModInfo::FLAG_PLUGIN_SELECTED}) {
    CHECK(FlagPeek::getFlagIcon(flag).isEmpty());
  }
  CHECK(!kit::logHas("has no defined icon"));
  CHECK(FlagPeek::getFlagIcon(static_cast<ModInfo::EFlag>(999)).isEmpty());
  CHECK(kit::logHas("ModInfo flag 999 has no defined icon"));

  // those without an icon leave no gap, and Overwrite shows none at all
  CHECK(FlagPeek::getIconsForFlags(
            {ModInfo::FLAG_NOTES, ModInfo::FLAG_FOREIGN, ModInfo::FLAG_BACKUP},
            false) == (QList<QString>{statusIcon("notes"), statusIcon("backup")}));
  CHECK(FlagPeek::getIconsForFlags({ModInfo::FLAG_NOTES, ModInfo::FLAG_OVERWRITE}, false)
            .isEmpty());

  r.mod("A1")->m_flags = {ModInfo::FLAG_INVALID, ModInfo::FLAG_NOTES,
                          ModInfo::FLAG_HIDDEN_FILES};
  const QModelIndex a1 = r.at("A1", ModList::COL_FLAGS);
  CHECK(delegate.getIcons(a1).size() == 3 && delegate.getNumIcons(a1) == 3);
  // 40 pixels an icon, never wider than the cell
  QStyleOptionViewItem option;
  CHECK(delegate.sizeHint(option, a1) == QSize(120, 20));
  option.rect = QRect(0, 0, 50, 20);
  CHECK(delegate.sizeHint(option, a1) == QSize(50, 20));
  option.rect = QRect(0, 0, 500, 20);
  CHECK(delegate.sizeHint(option, a1) == QSize(120, 20));
  // no mod: no icons and a pixel
  QStandardItemModel other(1, 1);
  const QModelIndex none = other.index(0, 0);
  CHECK(delegate.getIcons(none).isEmpty() && delegate.getNumIcons(none) == 0);
  CHECK(delegate.sizeHint(option, none) == QSize(1, 20));

  // painted in the list: each flag's picture in the cell
  v.setColumnHidden(ModList::COL_FLAGS, false);
  v.header()->resizeSection(ModList::COL_FLAGS, 140);
  QCoreApplication::processEvents();
  const QImage image = v.viewport()->grab().toImage();
  const QRect with   = shownAt(v, r.at("A1", ModList::COL_FLAGS));
  const QColor error = FluentIcons::color(FluentIcons::Tone::Critical);
  CHECK(nearColor(image, with, error) > 3);
  CHECK(nearColor(image, shownAt(v, r.at("B1", ModList::COL_FLAGS)), error) == 0);
}

void conflictIcons()
{
  Rig r("conflicticons");
  ModListView& v = *r.view;
  ConflictPeek delegate(&v, ModList::COL_CONFLICTFLAGS, 80);

  const std::pair<ModInfo::EConflictFlag, const char*> known[] = {
      {ModInfo::FLAG_CONFLICT_MIXED, "conflict-mixed"},
      {ModInfo::FLAG_CONFLICT_OVERWRITE, "conflict-overwrite"},
      {ModInfo::FLAG_CONFLICT_OVERWRITTEN, "conflict-overwritten"},
      {ModInfo::FLAG_CONFLICT_REDUNDANT, "conflict-redundant"},
      {ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE, "loose-overwrite"},
      {ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN, "loose-overwritten"},
      {ModInfo::FLAG_ARCHIVE_CONFLICT_MIXED, "archive-mixed"},
      {ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE, "archive-winner"},
      {ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN, "archive-loser"}};
  for (const auto& [flag, name] : known) {
    CHECK(ConflictPeek::getFlagIcon(flag) == statusIcon(name));
  }
  kit::logLines().clear();
  CHECK(ConflictPeek::getFlagIcon(ModInfo::FLAG_OVERWRITE_CONFLICT).isEmpty());
  CHECK(!kit::logHas("has no defined icon"));
  CHECK(ConflictPeek::getFlagIcon(static_cast<ModInfo::EConflictFlag>(999)).isEmpty());
  CHECK(kit::logHas("ModInfo flag 999 has no defined icon"));

  using List = QList<QString>;
  const QString none;
  // four places, in an order of their own, empty where the mod has nothing
  CHECK(ConflictPeek::getIconsForFlags({}, false) == (List{none, none, none, none}));
  CHECK(ConflictPeek::getIconsForFlags({}, true).isEmpty());
  const std::vector<ModInfo::EConflictFlag> all{
      ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITE,
      ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITTEN,
      ModInfo::FLAG_ARCHIVE_LOOSE_CONFLICT_OVERWRITE,
      ModInfo::FLAG_CONFLICT_OVERWRITTEN,
      // a second of a kind comes after them
      ModInfo::FLAG_ARCHIVE_CONFLICT_OVERWRITTEN};
  const List ordered{statusIcon("conflict-overwritten"), statusIcon("loose-overwrite"),
                     statusIcon("loose-overwritten"), statusIcon("archive-winner"),
                     statusIcon("archive-loser")};
  CHECK(ConflictPeek::getIconsForFlags(all, false) == ordered);
  CHECK(ConflictPeek::getIconsForFlags(all, true) == ordered);
  CHECK(ConflictPeek::getIconsForFlags({ModInfo::FLAG_CONFLICT_MIXED}, false) ==
        (List{statusIcon("conflict-mixed"), none, none, none}));
  CHECK(ConflictPeek::getIconsForFlags({ModInfo::FLAG_OVERWRITE_CONFLICT,
                                        ModInfo::FLAG_CONFLICT_MIXED},
                                       false)
            .isEmpty());
  // a flag without an icon adds nothing at the end
  CHECK(ConflictPeek::getIconsForFlags(
            {ModInfo::FLAG_CONFLICT_MIXED, static_cast<ModInfo::EConflictFlag>(999)},
            true) == (List{statusIcon("conflict-mixed")}));

  r.mod("A1")->m_conflictFlags = {ModInfo::FLAG_CONFLICT_OVERWRITE};
  const QModelIndex a1         = r.at("A1", ModList::COL_CONFLICTFLAGS);
  v.setColumnHidden(ModList::COL_CONFLICTFLAGS, false);
  v.header()->resizeSection(ModList::COL_CONFLICTFLAGS, 200);
  // the list asks for the short form at any width (it shows these as pills now)
  CHECK(delegate.getIcons(a1) == (List{statusIcon("conflict-overwrite")}));
  v.header()->resizeSection(ModList::COL_CONFLICTFLAGS, 60);
  CHECK(delegate.getIcons(a1) == (List{statusIcon("conflict-overwrite")}));
  // painted by the delegate: the flag's picture in the cell's middle
  QStyleOptionViewItem place;
  place.rect = shownAt(v, a1);
  QImage image(v.viewport()->size(), QImage::Format_ARGB32_Premultiplied);
  image.fill(Qt::white);
  {
    QPainter painter(&image);
    delegate.paint(&painter, place, a1);
  }
  CHECK(nearColor(image, place.rect,
                  FluentIcons::color(FluentIcons::Tone::Success)) > 3);

  CHECK(delegate.getNumIcons(a1) == 1);
  QStyleOptionViewItem option;
  CHECK(delegate.sizeHint(option, a1) == QSize(40, 20));
  option.rect = QRect(0, 0, 25, 20);
  CHECK(delegate.sizeHint(option, a1) == QSize(25, 20));
  // a group heading is no mod
  const QModelIndex heading = r.groupByPage();
  CHECK(delegate.getIcons(heading).isEmpty() && delegate.getNumIcons(heading) == 0);
  CHECK(delegate.sizeHint(option, heading) == QSize(1, 20));
}

void contentIconDelegate()
{
  Rig r("contenticons");
  ModListView& v = *r.view;
  ContentPeek delegate(&v, ModList::COL_CONTENT, 150);
  r.mod("A1")->m_noContents = {2};
  v.setColumnHidden(ModList::COL_CONTENT, false);
  v.header()->resizeSection(ModList::COL_CONTENT, 200);
  const QModelIndex a1 = r.at("A1", ModList::COL_CONTENT);
  CHECK(delegate.getIcons(a1) ==
        (QList<QString>{QString(), ":/MO/gui/content/texture"}));
  CHECK(delegate.getNumIcons(a1) == 2);
  v.header()->resizeSection(ModList::COL_CONTENT, 100);
  CHECK(delegate.getIcons(a1) == (QList<QString>{":/MO/gui/content/texture"}));
  CHECK(delegate.getNumIcons(a1) == 1);

  QStandardItemModel other(1, 1);
  const QModelIndex none = other.index(0, 0);
  CHECK(delegate.getIcons(none).isEmpty() && delegate.getNumIcons(none) == 0);

  // help: nothing without an event or a view; a tooltip of its own; the rest as usual
  QStyleOptionViewItem option;
  QHelpEvent tip(QEvent::ToolTip, QPoint(3, 3), v.mapToGlobal(QPoint(3, 3)));
  CHECK(!delegate.helpEvent(nullptr, &v, option, a1));
  CHECK(!delegate.helpEvent(&tip, nullptr, option, a1));
  QHelpEvent what(QEvent::QueryWhatsThis, QPoint(3, 3), v.mapToGlobal(QPoint(3, 3)));
  CHECK(!delegate.helpEvent(&what, &v, option, none));
  other.setData(none, "what", Qt::WhatsThisRole);
  CHECK(delegate.helpEvent(&what, &v, option, none));
  // no cell under the mouse: an empty tooltip, not accepted
  CHECK(delegate.helpEvent(&tip, &v, option, QModelIndex()));
  CHECK(!tip.isAccepted());
  CHECK(delegate.helpEvent(&tip, &v, option, a1));
  CHECK(tip.isAccepted() && QToolTip::text().contains("Textures"));
  QToolTip::hideText();
}

// ---- the version of a closed separator

void versionIcons()
{
  Rig r("versionicons");
  ModListView& v = *r.view;
  v.setStyleSheet("QTreeView::item { background: transparent; border: 0px; }");
  v.setColumnHidden(ModList::COL_VERSION, false);
  v.header()->resizeSection(ModList::COL_VERSION, 140);
  r.settings->interface().setCollapsibleSeparatorsIcons(ModList::COL_VERSION, true);
  v.collapse(r.at("SepA", 0));
  const auto cell = [&] {
    QCoreApplication::processEvents();
    const QRect rect = shownAt(v, r.at("SepA", ModList::COL_VERSION));
    return v.viewport()->grab().toImage().copy(rect);
  };
  // where two pictures differ
  const auto changed = [](const QImage& a, const QImage& b) {
    QRect box;
    for (int y = 0; y < a.height(); ++y) {
      for (int x = 0; x < a.width(); ++x) {
        if (a.pixel(x, y) != b.pixel(x, y)) {
          box = box.isNull() ? QRect(x, y, 1, 1) : box.united(QRect(x, y, 1, 1));
        }
      }
    }
    return box;
  };
  const QColor accent  = FluentIcons::color(FluentIcons::Tone::Accent);
  const QColor caution = FluentIcons::color(FluentIcons::Tone::Caution);

  const QImage plain = cell();
  r.mod("A1")->m_update = true;
  const QImage upgrade  = cell();
  const QRect first     = changed(plain, upgrade);
  CHECK(!first.isNull() && first.left() < 30 && first.width() <= 24);
  CHECK(nearColor(upgrade, first, accent) > 3);

  r.mod("A1")->m_update    = false;
  r.mod("A2")->m_downgrade = true;
  const QImage downgrade   = cell();
  const QRect alone        = changed(plain, downgrade);
  // in the same place when it is the only one
  CHECK(!alone.isNull() && std::abs(alone.center().x() - first.center().x()) <= 3);
  CHECK(nearColor(downgrade, alone, caution) > 3);

  // both, side by side
  r.mod("A1")->m_update = true;
  const QImage two      = cell();
  const QRect pair      = changed(plain, two);
  CHECK(pair.right() > first.right() + 10);
  CHECK(nearColor(two, QRect(pair.left(), 0, first.width() + 1, two.height()), accent) >
        3);
  CHECK(nearColor(two,
                  QRect(first.right() + 2, 0, pair.right() - first.right(), two.height()),
                  caution) > 3);

  // not in another column, not when the setting is off, not for an open separator
  const auto colored = [&](const QImage& image) {
    return changed(plain, image);
  };
  r.settings->interface().setCollapsibleSeparatorsIcons(ModList::COL_VERSION, false);
  CHECK(colored(cell()).isNull());
  r.settings->interface().setCollapsibleSeparatorsIcons(ModList::COL_VERSION, true);
  CHECK(!colored(cell()).isNull());
  v.expand(r.at("SepA", 0));
  const QImage open = cell();
  CHECK(nearColor(open, open.rect(), caution) == 0);
}

// ---- the counters

void counters()
{
  QWidget window;
  window.resize(300, 100);
  auto* lcd = new LCDNumber(&window);
  lcd->setObjectName("counter");
  lcd->setToolTip("3 of 4 mods");
  lcd->setGeometry(10, 10, 80, 24);
  // no layout to move within, or not in it: left where it is
  lcd->useFrame();
  CHECK(lcd->parentWidget() == &window);
  auto* layout = new QHBoxLayout(&window);
  auto* other  = new QLabel("other", &window);
  layout->addWidget(other);
  lcd->useFrame();
  CHECK(lcd->parentWidget() == &window);
  CHECK(window.findChildren<QFrame*>("counterFrame").isEmpty());
  LCDNumber::useFrames(nullptr);
  {
    LCDNumber orphan;
    orphan.useFrame();
    CHECK(orphan.parentWidget() == nullptr);
  }
  layout->addWidget(lcd);
  LCDNumber::useFrames(&window);
  CHECK(lcd->parentWidget()->objectName() == "counterFrame");
  CHECK(lcd->parentWidget()->toolTip() == "3 of 4 mods");

  // a click says what the number is, a moment later, where it was clicked
  window.show();
  QCoreApplication::processEvents();
  QToolTip::hideText();
  const QPoint at(5, 5);
  QMouseEvent press(QEvent::MouseButtonPress, at, lcd->mapToGlobal(at), Qt::LeftButton,
                    Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(lcd, &press);
  CHECK(!QToolTip::isVisible() || QToolTip::text() != "3 of 4 mods");
  CHECK(QTest::qWaitFor(
      [] {
        return QToolTip::isVisible() && QToolTip::text() == "3 of 4 mods";
      },
      3000));
  QToolTip::hideText();
}

// ---- the marks beside a scroll bar

class CountingBar : public ViewMarkingScrollBar
{
public:
  using ViewMarkingScrollBar::ViewMarkingScrollBar;
  mutable int reads = 0;

protected:
  QColor color(const QModelIndex& index) const override
  {
    ++reads;
    return ViewMarkingScrollBar::color(index);
  }
};

void markBar()
{
  const QColor red(230, 10, 10), blue(10, 10, 230);
  QTreeView tree;
  auto* bar = new CountingBar(&tree, Qt::UserRole);
  tree.setVerticalScrollBar(bar);
  tree.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
  tree.resize(200, 300);
  tree.show();
  QCoreApplication::processEvents();
  const auto grab = [&] {
    return bar->grab().toImage();
  };
  // no model: nothing to mark, nothing read
  QImage image = grab();
  CHECK(nearColor(image, image.rect(), red) == 0 && bar->reads == 0);

  QStandardItemModel first(4, 1), second(4, 1);
  first.setData(first.index(1, 0), red, Qt::UserRole);
  second.setData(second.index(2, 0), blue, Qt::UserRole);
  tree.setModel(&first);
  image = grab();
  CHECK(nearColor(image, image.rect(), red) > 5 && bar->reads == 4);
  tree.setModel(&second);
  bar->reads = 0;
  image      = grab();
  CHECK(nearColor(image, image.rect(), blue) > 5 &&
        nearColor(image, image.rect(), red) == 0);
  CHECK(bar->reads == 4);
  // the model before says nothing more to the bar
  first.setData(first.index(0, 0), red, Qt::UserRole);
  grab();
  CHECK(bar->reads == 4);
  second.setData(second.index(0, 0), blue, Qt::UserRole);
  grab();
  CHECK(bar->reads == 8);
  tree.setModel(nullptr);
  bar->reads = 0;
  image      = grab();
  CHECK(nearColor(image, image.rect(), blue) == 0 && bar->reads == 0);
}

// ---- the card over a list while files are dragged to it

void dropCard()
{
  QWidget window;
  window.resize(500, 400);
  auto* panel = new QWidget(&window);
  panel->setGeometry(0, 0, 500, 400);
  auto* list = new QTreeView(panel);
  list->setGeometry(20, 20, 400, 300);
  window.show();
  QCoreApplication::processEvents();

  QPointer<DropHintOverlay> slot;
  CHECK(DropHintOverlay::forView(slot, nullptr, "x", {}) == nullptr && slot == nullptr);

  const auto picture = [](DropHintOverlay& card) {
    QImage image(card.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    card.render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
    return image;
  };
  const auto opaque = [](const QImage& image, const QColor& c) {
    QRect box;
    for (int y = 0; y < image.height(); ++y) {
      for (int x = 0; x < image.width(); ++x) {
        if (image.pixelColor(x, y) == c) {
          box = box.isNull() ? QRect(x, y, 1, 1) : box.united(QRect(x, y, 1, 1));
        }
      }
    }
    return box;
  };
  QPixmap square(16, 16);
  square.fill(QColor(0, 255, 0));

  for (const bool dark : {false, true}) {
    qApp->setProperty("revampedDark", dark);
    const QColor accent = dark ? QColor(0x4C, 0xC2, 0xFF) : QColor(0x00, 0x5F, 0xB8);
    // black on the light accent, white on the dark one
    const QColor ink   = dark ? QColor(Qt::black) : QColor(Qt::white);
    const QColor wrong = dark ? QColor(Qt::white) : QColor(Qt::black);

    DropHintOverlay card(list, "Drop to install", QIcon(square));
    CHECK(card.geometry() == QRect(15, 15, 410, 310) && !card.isVisible());
    card.showHint();
    CHECK(card.isVisible());
    const QImage image = picture(card);

    // a light wash of the accent over the list
    const QColor wash = image.pixelColor(60, 270);
    CHECK(wash.alpha() > 4 && wash.alpha() < 25 && wash.blue() > wash.red());
    // dashes along the edge: parts of it strong, parts only washed
    int strong = 0, weak = 0;
    for (int y = 30; y < 280; ++y) {
      const int a = std::max(image.pixelColor(1, y).alpha(),
                             image.pixelColor(2, y).alpha());
      (a > 80 ? strong : weak) += 1;
    }
    CHECK(strong > 80 && weak > 30);
    // nothing outside the frame
    CHECK(image.pixelColor(0, 0).alpha() == 0);

    // the label: a pill of the accent, a third of the way down, in the middle
    const QRect pill = opaque(image, accent);
    CHECK(!pill.isNull() && pill.width() > 120 && pill.height() >= 30 &&
          pill.height() <= 44);
    CHECK(std::abs(pill.center().x() - 205) <= 2);
    CHECK(std::abs(pill.center().y() - 103) <= 4);
    // its text and its icon in the color that stands out; the icon's own color is gone
    CHECK(countColor(image, pill, ink) > 150);
    CHECK(countColor(image, pill.adjusted(20, 8, -20, -8), wrong) == 0);
    CHECK(countColor(image, image.rect(), QColor(0, 255, 0)) == 0);
    const QRect iconPlace(pill.left() + 17, pill.center().y() - 6, 12, 12);
    CHECK(countColor(image, iconPlace, ink) > 120);
    // a soft shadow under it
    const QColor under = image.pixelColor(pill.center().x(), pill.bottom() + 2);
    CHECK(under.alpha() > wash.alpha() + 15);

    // without an icon the text takes its place
    DropHintOverlay bare(list, "Drop to install", QIcon());
    bare.showHint();
    const QRect narrow = opaque(picture(bare), accent);
    CHECK(std::abs((pill.width() - narrow.width()) - 24) <= 1);
    // a text longer than the list is cut, inside the frame
    DropHintOverlay wordy(list, QString("Drop to install ").repeated(20), QIcon(square));
    wordy.showHint();
    const QRect full = opaque(picture(wordy), accent);
    CHECK(full.left() >= 16 && full.right() <= 394 && full.width() > 300);
  }
  qApp->setProperty("revampedDark", false);

  // a list too small for the card paints none
  list->resize(25, 300);
  DropHintOverlay tiny(list, "Drop to install", QIcon());
  tiny.showHint();
  QImage nothing(tiny.size(), QImage::Format_ARGB32_Premultiplied);
  nothing.fill(Qt::transparent);
  CHECK(picture(tiny) == nothing);
  list->resize(400, 25);
  tiny.showHint();
  CHECK(tiny.width() == 410 && picture(tiny).pixelColor(60, 17).alpha() == 0);

  // the list gone, the card stays where it was
  list->resize(400, 300);
  DropHintOverlay left(list, "Drop to install", QIcon());
  const QRect before = left.geometry();
  delete list;
  left.showHint();
  CHECK(left.isVisible() && left.geometry() == before);
  left.hideHint();
  CHECK(!left.isVisible());
}
