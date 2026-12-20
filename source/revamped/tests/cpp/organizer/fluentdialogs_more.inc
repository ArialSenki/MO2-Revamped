// MO2 Revamped: more of fluentdialogs_test.cpp (not shipped), which includes this file: the
// odd shapes the pass over other dialogs meets, the cards under the mouse and in the dark,
// the windows that don't grow, and a window kept from being redirected by the video inside it.

void oddDialogs()
{
  {
    // not shown yet, an input dialog has no widgets to arrange
    QInputDialog d;
    d.setWindowTitle("Later");
    FluentDialogs::polish(&d);
    CHECK(d.findChild<QLabel*>("fluentDialogTitle") == nullptr);
  }
  {
    // a layout inside the dialog's own goes with the old arrangement
    QInputDialog d;
    d.setWindowTitle("Nested");
    d.show();
    pump();
    QPointer<QHBoxLayout> extra = new QHBoxLayout;
    qobject_cast<QVBoxLayout*>(d.layout())->addLayout(extra);
    FluentDialogs::polish(&d);
    CHECK(extra.isNull() && d.findChild<QLabel*>("fluentDialogTitle") != nullptr);
  }
  {
    // a choice dialog without its buttons stays as it is
    QDialog d;
    d.setObjectName("SelectionDialog");
    new QVBoxLayout(&d);
    FluentDialogs::polish(&d);
    CHECK(d.findChildren<QAbstractButton*>("fluentOptionCard").isEmpty());
  }
  {
    // marked choices whose place can't be told keep their command link
    QDialog d;
    auto* layout = new QVBoxLayout(&d);
    auto* bare = new QWidget(&d);
    auto* orphan = new QCommandLinkButton("No layout", "", bare);
    orphan->setProperty("revampedOptionCard", true);
    layout->addWidget(bare);
    auto* loose = new QCommandLinkButton("Not in it", "", &d);
    loose->setProperty("revampedOptionCard", true);
    FluentDialogs::polish(&d);
    CHECK(!orphan->isHidden() && d.findChildren<QAbstractButton*>("fluentOptionCard")
                                     .isEmpty());
  }
  {
    // headings, buttons and tool buttons that keep their look
    QDialog d;
    auto* layout = new QVBoxLayout(&d);
    auto* intro  = new QFrame(&d);
    intro->setObjectName("introPanel");
    auto* inside = new QVBoxLayout(intro);
    auto* framed = new QLabel("Framed", intro);
    framed->setFrameShape(QFrame::Box);
    inside->addWidget(framed);
    layout->addWidget(intro);
    auto* title = new QLabel("Bold title", &d);
    QFont bold  = title->font();
    bold.setPointSize(d.font().pointSize() + 4);
    bold.setBold(true);
    title->setFont(bold);
    layout->addWidget(title);
    auto* bar  = new QToolBar(&d);
    auto* onBar = new QToolButton(bar);
    onBar->setText("On a bar");
    layout->addWidget(bar);
    auto* tree   = new QTreeWidget(&d);
    auto* inView = new QPushButton("In a list", tree->viewport());
    inView->setDefault(true);
    layout->addWidget(tree);
    // one given its accent already stays so
    auto* accept = new QDialogButtonBox(&d);
    auto* done   = accept->addButton("Done", QDialogButtonBox::AcceptRole);
    done->setProperty("fluentPrimary", true);
    layout->addWidget(accept);
    FluentDialogs::polish(&d);
    CHECK(framed->indent() == 0);
    CHECK(title->font().weight() == QFont::DemiBold);
    CHECK(!onBar->property("fluentButton").toBool());
    CHECK(!inView->property("fluentPrimary").toBool());
    CHECK(done->property("fluentPrimary").toBool());
  }
  {
    // Cancel alone can be the accented button
    QDialog d;
    auto* layout = new QVBoxLayout(&d);
    auto* only   = new QDialogButtonBox(QDialogButtonBox::Cancel, &d);
    only->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addWidget(only);
    FluentDialogs::polish(&d);
    CHECK(only->button(QDialogButtonBox::Cancel)->property("fluentPrimary").toBool());
  }
  {
    // a status colour follows the theme
    QDialog d;
    auto* layout = new QVBoxLayout(&d);
    auto* status = new QLabel("bad", &d);
    status->setStyleSheet("color: red;");
    layout->addWidget(status);
    FluentDialogs::polish(&d);
    const QString light = status->styleSheet();
    qApp->setProperty("revampedDark", true);
    QEvent change(QEvent::StyleChange);
    QApplication::sendEvent(status, &change);
    CHECK(status->styleSheet() != light &&
          status->styleSheet().contains(
              FluentIcons::color(FluentIcons::Tone::Critical).name()));
    qApp->setProperty("revampedDark", false);
    // another sheet of the plugin's own is left as it is
    status->setStyleSheet("font-weight: bold;");
    CHECK(status->styleSheet() == "font-weight: bold;");
  }
}

void cardsDrawn()
{
  const auto card = [] {
    auto* c = new FluentOptionCard(0, "Title", "Description", nullptr);
    c->resize(300, 70);
    return std::unique_ptr<FluentOptionCard>(c);
  };
  for (const bool dark : {false, true}) {
    qApp->setProperty("revampedDark", dark);
    auto c = card();
    const QColor rest = c->grab().toImage().pixelColor(260, 35);
    c->setAttribute(Qt::WA_UnderMouse, true);
    const QColor under = c->grab().toImage().pixelColor(260, 35);
    CHECK(under != rest);
  }
  qApp->setProperty("revampedDark", false);
  // the mouse coming and going redraws it
  auto c = card();
  c->show();
  pump();
  struct Paints : QObject
  {
    int count = 0;
    bool eventFilter(QObject*, QEvent* e) override
    {
      count += e->type() == QEvent::Paint ? 1 : 0;
      return false;
    }
  } paints;
  c->installEventFilter(&paints);
  for (const auto type : {QEvent::HoverEnter, QEvent::HoverLeave}) {
    const int before = paints.count;
    QHoverEvent hover(type, QPointF(5, 5), QPointF(5, 5), QPointF(-1, -1));
    QApplication::sendEvent(c.get(), &hover);
    pump(50);
    CHECK(paints.count > before);
  }
  // a theme none of the tiles stands for stays as it was
  onModal([](QDialog* d) {
    byText<QPushButton>(d, "Use this theme")->click();
  });
  const auto other = static_cast<Theme>(7);
  CHECK(askTheme(other) == other);
}

void growthElsewhere()
{
  GlobalSettings::values().clear();
  const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
  const int base     = FluentDialogs::maxSize(screen).height() / 2;
  {
    // at the bottom of the screen it grows upwards
    std::unique_ptr<QDialog> d(scrolling("Low", base + 60, base));
    d->move(10, screen.bottom() - base + 1);
    pump();
    FluentDialogs::growForShortScroll(d.get());
    CHECK(d->height() > base && d->geometry().bottom() <= screen.bottom());
  }
  {
    // off every screen, it goes by the screen it belongs to
    std::unique_ptr<QDialog> d(scrolling("Away", base + 60, base));
    d->move(screen.right() + 5000, screen.bottom() + 5000);
    pump();
    FluentDialogs::growForShortScroll(d.get());
    CHECK(d->height() > base);
  }
  {
    // an area inside another scroll area doesn't make the window taller, nor one held
    // at a height of its own
    std::unique_ptr<QDialog> d(scrolling("Nested", base / 2, base));
    auto* outer = d->findChild<QScrollArea*>();
    auto* inner = new QScrollArea(outer->widget());
    inner->setWidgetResizable(true);
    auto* tall = new QWidget;
    tall->setMinimumHeight(500);
    inner->setWidget(tall);
    inner->setGeometry(0, 0, 200, 100);
    inner->show();
    auto* held = new QScrollArea(d.get());
    held->setWidgetResizable(true);
    auto* more = new QWidget;
    more->setMinimumHeight(200);
    held->setWidget(more);
    held->setFixedHeight(80);
    d->layout()->addWidget(held);
    d->resize(300, base);
    pump();
    FluentDialogs::growForShortScroll(d.get());
    CHECK(d->height() == base);
  }
}

void nativeInside()
{
  FluentDialogs::keepRhiContentInside(nullptr);
  QWidget parent;
  auto* window = new QWidget(&parent);
  auto* beside = new QWidget(&parent);
  const bool before =
      QCoreApplication::testAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
  FluentDialogs::keepRhiContentInside(window);
  CHECK(window->testAttribute(Qt::WA_NativeWindow));
  CHECK(!beside->testAttribute(Qt::WA_NativeWindow));
  CHECK(QCoreApplication::testAttribute(Qt::AA_DontCreateNativeWidgetSiblings) == before);
  FluentDialogs::keepRhiContentInside(window);
  CHECK(window->testAttribute(Qt::WA_NativeWindow));
}
