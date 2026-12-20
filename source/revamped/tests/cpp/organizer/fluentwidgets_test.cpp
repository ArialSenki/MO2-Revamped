// MO2 Revamped: tests for the shared Fluent pieces of the windows (not shipped): the Settings
// rows and page geometry (fluentsettings.cpp), the page list of the tabbed windows
// (fluentnavigation.cpp), the animated switches (fluentswitch.cpp), the plain headings
// (circularuihelpers.h) and the round game badge (gameiconutils.h), over real widgets on Qt's
// offscreen platform; the mouse is synthetic events and the user's cursor is never moved.
// Build and run: coverage.ps1 -Only organizer -OnlyTests fluentwidgets_test
#include "circularuihelpers.h"
#include "fluenticons.h"
#include "fluentmotion.h"
#include "fluentnavigation.h"
#include "fluentpanels.h"
#include "fluentsettings.h"
#include "fluentswitch.h"
#include "gameiconutils.h"

#include "testkit.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEnterEvent>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIconEngine>
#include <QImage>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace
{
QList<QFrame*> rowsOf(QWidget* root)
{
  return root->findChildren<QFrame*>("fluentSettingRow");
}

QFrame* rowHolding(QWidget* control)
{
  for (QWidget* w = control->parentWidget(); w != nullptr; w = w->parentWidget()) {
    if (w->objectName() == "fluentSettingRow") {
      return qobject_cast<QFrame*>(w);
    }
  }
  return nullptr;
}

QString labelText(QWidget* row, const char* name)
{
  auto* label = row->findChild<QLabel*>(name);
  return label ? label->text() : QString("<none>");
}

void release(QWidget* to, const QPoint& at, Qt::MouseButton button = Qt::LeftButton)
{
  QMouseEvent e(QEvent::MouseButtonRelease, at, to->mapToGlobal(at), button, Qt::NoButton,
                Qt::NoModifier);
  QApplication::sendEvent(to, &e);
}

// ---- switch rows

void switchRows()
{
  QWidget root;
  auto* layout = new QVBoxLayout(&root);

  // a long tooltip is cut to its first sentence, and a long sentence to the limit
  auto* longBox = new QCheckBox("&Long", &root);
  longBox->setToolTip(QString(300, 'a'));
  layout->addWidget(longBox);
  auto* sentences = new QCheckBox("Two", &root);
  sentences->setToolTip("<b>First one.</b> Second one.");
  layout->addWidget(sentences);
  auto* repeats = new QCheckBox("&Same thing", &root);
  repeats->setToolTip("same thing");
  layout->addWidget(repeats);

  // a plugin's word-wrapped label right under its box explains it
  auto* detailed = new QCheckBox("Detailed", &root);
  layout->addWidget(detailed);
  auto* detail = new QLabel("What it does, in the plugin's words", &root);
  detail->setWordWrap(true);
  layout->addWidget(detail);
  // none of these are that label: no word wrap, a name of its own, no text
  auto* unwrapped = new QCheckBox("Unwrapped", &root);
  layout->addWidget(unwrapped);
  auto* plain = new QLabel("not wrapped", &root);
  layout->addWidget(plain);
  auto* named = new QCheckBox("Named", &root);
  layout->addWidget(named);
  auto* own = new QLabel("another thing", &root);
  own->setObjectName("somethingElse");
  own->setWordWrap(true);
  layout->addWidget(own);
  auto* last = new QCheckBox("Last", &root);
  layout->addWidget(last);

  // a box in a grid (not a box layout) takes no label
  auto* gridHost = new QWidget(&root);
  auto* grid     = new QGridLayout(gridHost);
  auto* inGrid   = new QCheckBox("In a grid", gridHost);
  grid->addWidget(inGrid, 0, 0);
  layout->addWidget(gridHost);
  // one its parent's layout doesn't hold stays as it is
  auto* looseHost = new QWidget(&root);
  new QVBoxLayout(looseHost);
  auto* loose = new QCheckBox("Loose", looseHost);
  layout->addWidget(looseHost);
  // as does one whose parent has no layout, one without text, one in a list and one that
  // asked to be left alone
  auto* bareHost = new QWidget(&root);
  auto* bare     = new QCheckBox("Bare", bareHost);
  layout->addWidget(bareHost);
  auto* mute = new QCheckBox(&root);
  layout->addWidget(mute);
  auto* tree = new QTreeWidget(&root);
  auto* inView = new QCheckBox("In a view", tree->viewport());
  layout->addWidget(tree);
  auto* kept = new QCheckBox("Kept", &root);
  kept->setProperty("fluentKeepCheckBox", true);
  layout->addWidget(kept);

  FluentSettings::switchRows(&root);
  FluentSettings::switchRows(&root);
  FluentSettings::switchRows(nullptr);

  CHECK(longBox->text().isEmpty() && rowHolding(longBox));
  const QString cut = labelText(rowHolding(longBox), "fluentSettingDescription");
  CHECK(cut.size() == 180 && cut.endsWith(QChar(0x2026)));
  CHECK(longBox->accessibleName() == "Long");
  CHECK(labelText(rowHolding(sentences), "fluentSettingDescription") == "First one.");
  CHECK(rowHolding(repeats)->findChild<QLabel*>("fluentSettingDescription")->isHidden());

  QFrame* row = rowHolding(detailed);
  CHECK(row && detail->parentWidget() == row &&
        detail->objectName() == "fluentSettingDescription");
  CHECK(detailed->accessibleDescription() == detail->text());
  CHECK(plain->parentWidget() == &root && own->parentWidget() == &root);
  CHECK(rowHolding(unwrapped) && rowHolding(named) && rowHolding(last));
  CHECK(rowHolding(inGrid) != nullptr);
  CHECK(rowHolding(loose) == nullptr && loose->text() == "Loose");
  CHECK(rowsOf(looseHost).isEmpty());
  CHECK(rowHolding(bare) == nullptr && bare->text() == "Bare");
  CHECK(rowHolding(mute) == nullptr && rowHolding(inView) == nullptr &&
        rowHolding(kept) == nullptr);

  root.resize(500, 900);
  root.show();
  QApplication::processEvents();
  // a click anywhere on the row toggles the switch
  release(row, row->rect().center() - QPoint(row->width() / 3, 0));
  CHECK(detailed->isChecked());
  release(row, QPoint(5, 5));
  CHECK(!detailed->isChecked());
  // not with another button, outside the row, or while the box is off
  release(row, QPoint(5, 5), Qt::RightButton);
  release(row, QPoint(-5, -5));
  CHECK(!detailed->isChecked());
  detailed->setEnabled(false);
  CHECK(!detail->isEnabled() && row->cursor().shape() == Qt::ArrowCursor);
  release(row, QPoint(5, 5));
  CHECK(!detailed->isChecked());
  detailed->setEnabled(true);
  CHECK(detail->isEnabled() && row->cursor().shape() == Qt::PointingHandCursor);
  // the row follows the box's visibility, and the description its tooltip
  detailed->hide();
  CHECK(row->isHidden());
  detailed->show();
  CHECK(!row->isHidden());
  repeats->setToolTip("Something new to say.");
  CHECK(labelText(rowHolding(repeats), "fluentSettingDescription") ==
        "Something new to say.");
  // a row with the plugin's own label keeps that label's text
  detailed->setToolTip("Another tooltip.");
  CHECK(detail->text() == "What it does, in the plugin's words");
}

// ---- a Settings page: cards in one column, fields and switches as rows

void cards()
{
  QWidget root;
  auto* outer = new QVBoxLayout(&root);

  const auto card = [](const char* name, QWidget* parent) {
    auto* w = new QFrame(parent);
    w->setObjectName(name);
    return w;
  };

  // two columns built as box layouts, with a stretch: one column of cards
  auto* columnsHost = new QWidget(&root);
  auto* columns     = new QGridLayout(columnsHost);
  auto* left        = new QVBoxLayout;
  auto* right       = new QVBoxLayout;
  QWidget* a = card("aCard", columnsHost);
  QWidget* b = card("bCard", columnsHost);
  QWidget* c = new QGroupBox("C", columnsHost);
  left->addWidget(a);
  left->addStretch();
  left->addWidget(b);
  right->addWidget(c);
  columns->addLayout(left, 0, 0);
  columns->addLayout(right, 0, 1);
  columns->addItem(new QSpacerItem(1, 1), 1, 0);
  // a card in a row below comes after them
  QWidget* d = card("zCard", columnsHost);
  columns->addWidget(d, 2, 0);
  outer->addWidget(columnsHost);

  // a column holding something that is no card stays as it was
  auto* mixedHost = new QWidget(&root);
  auto* mixed     = new QGridLayout(mixedHost);
  auto* column    = new QVBoxLayout;
  column->addWidget(card("dCard", mixedHost));
  column->addWidget(new QLabel("a note", mixedHost));
  mixed->addLayout(column, 0, 0);
  mixed->addWidget(card("eCard", mixedHost), 0, 1);
  outer->addWidget(mixedHost);
  // as does a grid with a plain widget in it
  auto* plainHost = new QWidget(&root);
  auto* plain     = new QGridLayout(plainHost);
  plain->addWidget(card("fCard", plainHost), 0, 0);
  plain->addWidget(new QPushButton("button", plainHost), 0, 1);
  outer->addWidget(plainHost);

  // cards side by side in a box stack; with a button among them they don't
  auto* side = new QHBoxLayout;
  side->addWidget(card("gCard", &root));
  side->addStretch();
  side->addWidget(card("hCard", &root));
  outer->addLayout(side);
  auto* sideMixed = new QHBoxLayout;
  sideMixed->addWidget(card("iCard", &root));
  sideMixed->addWidget(new QPushButton("go", &root));
  outer->addLayout(sideMixed);

  FluentSettings::restyle(&root, false);
  CHECK(root.findChild<QScrollArea*>() == nullptr);
  const auto at = [columns](QWidget* w) {
    int row = -1, col = -1, rs = 0, cs = 0;
    columns->getItemPosition(columns->indexOf(w), &row, &col, &rs, &cs);
    return QPoint(col, row);
  };
  // the left column's cards, then the right one's
  CHECK(at(a) == QPoint(0, 0) && at(b) == QPoint(0, 1) && at(c) == QPoint(0, 2) &&
        at(d) == QPoint(0, 3));
  CHECK(mixed->itemAtPosition(0, 1) != nullptr && column->count() == 2);
  CHECK(plain->itemAtPosition(0, 1) != nullptr);
  CHECK(side->direction() == QBoxLayout::TopToBottom);
  CHECK(sideMixed->direction() == QBoxLayout::LeftToRight);
  // once only
  side->setDirection(QBoxLayout::LeftToRight);
  FluentSettings::restyle(&root, false);
  CHECK(side->direction() == QBoxLayout::LeftToRight);
  FluentSettings::restyle(nullptr);
}

void optionGrids()
{
  QWidget root;
  auto* outer = new QVBoxLayout(&root);

  // "label | rows": a container of rows with a spacer becomes a list under a heading
  auto* host = new QWidget(&root);
  auto* grid = new QGridLayout(host);
  auto* heading = new QLabel("Show", host);
  auto* holder  = new QWidget(host);
  auto* sideBox = new QHBoxLayout(holder);
  auto* one     = new QCheckBox("One", holder);
  auto* two     = new QCheckBox("Two", holder);
  sideBox->addWidget(one);
  sideBox->addWidget(two);
  sideBox->addStretch();
  grid->addWidget(holder, 0, 1);
  grid->addWidget(heading, 0, 0);
  auto* single = new QCheckBox("Alone", host);
  grid->addWidget(single, 1, 0, 1, 2);
  grid->addItem(new QSpacerItem(1, 1), 2, 0);
  outer->addWidget(host);

  // a line that isn't that leaves the whole grid alone: a container with something else
  // in it, an empty one, a nested layout
  auto* otherHost = new QWidget(&root);
  auto* other     = new QGridLayout(otherHost);
  other->addWidget(new QLabel("Mixed", otherHost), 0, 0);
  auto* mixed = new QWidget(otherHost);
  auto* mixedBox = new QHBoxLayout(mixed);
  mixedBox->addWidget(new QPushButton("no", mixed));
  other->addWidget(mixed, 0, 1);
  other->addWidget(new QLabel("Empty", otherHost), 1, 0);
  auto* empty = new QWidget(otherHost);
  new QHBoxLayout(empty);
  other->addWidget(empty, 1, 1);
  auto* nestedRow = new QLabel("Nested", otherHost);
  other->addWidget(nestedRow, 2, 0);
  other->addLayout(new QHBoxLayout, 2, 1);
  outer->addWidget(otherHost);

  FluentSettings::restyle(&root, false);
  CHECK(heading->objectName() == "fluentSettingSubheading");
  CHECK(sideBox->direction() == QBoxLayout::TopToBottom && sideBox->count() == 2);
  int row = -1, col = -1, rs = 0, cs = 0;
  grid->getItemPosition(grid->indexOf(holder), &row, &col, &rs, &cs);
  CHECK(row == 1 && col == 0 && cs == 2);
  CHECK(mixedBox->direction() == QBoxLayout::LeftToRight);
  CHECK(nestedRow->objectName().isEmpty());
}

void formRows()
{
  QWidget root;
  auto* outer = new QVBoxLayout(&root);

  // a form: fields and a field with its button become rows; a spin box keeps a width, a
  // line edit takes the room, a value label becomes a row when the card asks
  auto* host = new QWidget(&root);
  auto* form = new QFormLayout(host);
  auto* combo = new QComboBox(host);
  auto* spin  = new QSpinBox(host);
  auto* edit  = new QLineEdit(host);
  auto* keys  = new QKeySequenceEdit(host);
  form->addRow(new QLabel("Combo", host), combo);
  form->addRow(new QLabel("Spin", host), spin);
  auto* line = new QHBoxLayout;
  line->addWidget(edit);
  auto* browse = new QPushButton("...", host);
  line->addWidget(browse);
  form->addRow(new QLabel("Path", host), line);
  form->addRow(new QLabel("Keys", host), keys);
  auto* button = new QPushButton("a button", host);
  form->addRow(new QLabel("Button", host), button);
  form->addRow(new QLabel("  ", host), new QLineEdit(host));
  form->addRow("", new QLineEdit(host));
  auto* alone = new QCheckBox("Alone on its row", host);
  form->addRow(alone);
  // a check box in the label column with nothing beside it spans the row
  auto* labelled = new QCheckBox("In the label column", host);
  form->setWidget(form->rowCount(), QFormLayout::LabelRole, labelled);
  outer->addWidget(host);

  auto* values = new QWidget(&root);
  values->setProperty("fluentValueRows", true);
  auto* valueForm = new QFormLayout(values);
  auto* value     = new QLabel("42", values);
  valueForm->addRow(new QLabel("Count:", values), value);
  outer->addWidget(values);

  // a grid: label | control [| button]
  auto* gridHost = new QWidget(&root);
  auto* grid     = new QGridLayout(gridHost);
  auto* gSpin    = new QSpinBox(gridHost);
  auto* gEdit    = new QLineEdit(gridHost);
  auto* gCombo   = new QComboBox(gridHost);
  auto* gButton  = new QPushButton("...", gridHost);
  auto* gLeft    = new QComboBox(gridHost);
  auto* gSpans   = new QLineEdit(gridHost);
  auto* gOdd     = new QComboBox(gridHost);
  grid->addWidget(new QLabel("Spin", gridHost), 0, 0);
  grid->addWidget(gSpin, 0, 1);
  grid->addWidget(new QLabel("Path", gridHost), 1, 0);
  grid->addWidget(gEdit, 1, 1);
  grid->addWidget(gButton, 1, 2);
  grid->addWidget(new QLabel("Combo", gridHost), 2, 0);
  grid->addWidget(gCombo, 2, 1, 1, 2);
  // a label that starts in the first column and spans into the second, a control that
  // spans in from the left, and a third column that is no button: none become rows
  auto* wide = new QLabel("Wide label", gridHost);
  grid->addWidget(wide, 3, 0, 1, 2);
  grid->addWidget(gLeft, 4, 0, 1, 2);
  grid->addWidget(new QLabel("Spans", gridHost), 5, 0);
  grid->addWidget(gSpans, 5, 1);
  grid->addWidget(new QLabel("Odd", gridHost), 6, 0);
  grid->addWidget(gOdd, 6, 1);
  grid->addWidget(new QLabel("odd", gridHost), 6, 2);
  outer->addWidget(gridHost);

  // layouts that sit on no widget are passed over
  auto* holder = new QObject(&root);
  auto* strayForm = new QFormLayout;
  auto* strayGrid = new QGridLayout;
  strayForm->setParent(holder);
  strayGrid->setParent(holder);

  gSpans->hide();
  FluentSettings::restyle(&root, false);

  CHECK(rowHolding(combo) && labelText(rowHolding(combo), "fluentSettingTitle") == "Combo");
  CHECK(combo->minimumWidth() == 260 && combo->maximumWidth() == 360);
  CHECK(rowHolding(spin) && spin->width() == 140 && spin->maximumWidth() == 140);
  CHECK(rowHolding(edit) && rowHolding(browse) == rowHolding(edit));
  CHECK(rowHolding(edit)->findChild<QLabel*>("fluentSettingTitle")->minimumWidth() == 170);
  CHECK(rowHolding(keys) != nullptr);
  CHECK(rowHolding(button) == nullptr);
  CHECK(rowHolding(alone) != nullptr);
  int formRow = -1;
  QFormLayout::ItemRole role = QFormLayout::LabelRole;
  form->getWidgetPosition(rowHolding(labelled), &formRow, &role);
  CHECK(formRow >= 0 && role == QFormLayout::SpanningRole);
  // the title dims with its field
  auto* title = rowHolding(combo)->findChild<QLabel*>("fluentSettingTitle");
  combo->setEnabled(false);
  CHECK(!title->isEnabled());
  combo->setEnabled(true);
  CHECK(title->isEnabled());

  CHECK(rowHolding(value) && labelText(rowHolding(value), "fluentSettingTitle") == "Count");
  CHECK(rowHolding(value)->minimumHeight() == 37 &&
        (value->alignment() & Qt::AlignRight));

  CHECK(rowHolding(gSpin) && gSpin->maximumWidth() == 140);
  CHECK(rowHolding(gEdit) && rowHolding(gButton) == rowHolding(gEdit));
  CHECK(rowHolding(gCombo) && gCombo->maximumWidth() == 360);
  CHECK(!wide->isHidden() && rowHolding(gLeft) == nullptr);
  CHECK(rowHolding(gOdd) == nullptr);
  CHECK(rowHolding(gSpans) && rowHolding(gSpans)->isHidden());
}

void scrolling()
{
  QWidget page;
  new QVBoxLayout(&page);
  page.layout()->addWidget(new QLabel("content"));
  FluentSettings::wrapInScrollArea(&page);
  FluentSettings::wrapInScrollArea(&page);
  FluentSettings::wrapInScrollArea(nullptr);
  CHECK(page.findChildren<QScrollArea*>().size() == 1);
  QScrollArea* area = page.findChild<QScrollArea*>("fluentPageScroll");
  CHECK(area && area->widget()->objectName() == "fluentPageContent");
}

// ---- the page geometry

void normalize()
{
  FluentSettings::normalizePage(nullptr);
  {
    // no title and subtitle: nothing to line up
    QWidget page;
    auto* layout = new QVBoxLayout(&page);
    layout->setContentsMargins(1, 2, 3, 4);
    auto* only = new QLabel("title", &page);
    only->setObjectName("xPageTitle");
    only->setIndent(7);
    layout->addWidget(only);
    FluentSettings::normalizePage(&page);
    CHECK(only->indent() == 0 && layout->contentsMargins() == QMargins(1, 2, 3, 4));
  }
  {
    // title and subtitle in layouts apart: no header either
    QWidget page;
    auto* layout = new QHBoxLayout(&page);
    auto* one    = new QVBoxLayout;
    auto* two    = new QVBoxLayout;
    auto* title  = new QLabel("title", &page);
    auto* sub    = new QLabel("sub", &page);
    title->setObjectName("xPageTitle");
    sub->setObjectName("xPageSubtitle");
    one->addWidget(sub);
    two->addWidget(title);
    layout->addLayout(two);
    auto* inner = new QWidget(&page);
    inner->setLayout(one);
    layout->addWidget(inner);
    FluentSettings::normalizePage(&page);
    CHECK(page.findChild<QWidget*>("fluentPageHeader") == nullptr);
  }

  QWidget window;
  auto* windowLayout = new QVBoxLayout(&window);
  auto* page         = new QWidget(&window);
  windowLayout->addWidget(page);
  auto* pageLayout = new QVBoxLayout(page);
  pageLayout->setContentsMargins(20, 20, 20, 20);
  auto* inner  = new QWidget(page);
  pageLayout->addWidget(inner);
  auto* layout = new QVBoxLayout(inner);

  // a layout before the title stays above the header
  auto* lead = new QHBoxLayout;
  lead->addWidget(new QLabel("lead", inner));
  layout->addLayout(lead);
  auto* title = new QLabel("Title", inner);
  title->setObjectName("generalPageTitle");
  auto* titleRow = new QHBoxLayout;
  titleRow->addWidget(title);
  layout->addLayout(titleRow);
  layout->addSpacing(30);
  auto* sub = new QLabel("What it is", inner);
  sub->setObjectName("generalPageDescription");
  layout->addWidget(sub);

  // a scroll area of cards, a splitter, an empty scroll area and a grid of cards
  auto* scroll  = new QScrollArea(inner);
  auto* content = new QWidget;
  auto* scrolled = new QVBoxLayout(content);
  auto* group    = new QGroupBox("Group", content);
  auto* groupLayout = new QVBoxLayout(group);
  auto* nestedGroup = new QGroupBox("Nested", group);
  new QVBoxLayout(nestedGroup);
  nestedGroup->layout()->setContentsMargins(3, 3, 3, 3);
  groupLayout->addWidget(nestedGroup);
  auto* bareGroup = new QGroupBox("No layout", content);
  scrolled->addWidget(group);
  scrolled->addWidget(bareGroup);
  scroll->setWidget(content);
  scroll->setWidgetResizable(true);
  layout->addWidget(scroll);
  auto* emptyScroll = new QScrollArea(inner);
  layout->addWidget(emptyScroll);
  layout->addWidget(new QSplitter(inner));
  auto* gridHost = new QWidget(inner);
  auto* grid     = new QGridLayout(gridHost);
  grid->addWidget(new QGroupBox("g", gridHost), 0, 0);
  layout->addWidget(gridHost);

  // inside a card: labels, rows, a line of buttons, a line of labels, columns, a bare
  // control, a widget with a layout of its own, and a grid with a bare control
  auto* card = new QFrame(inner);
  card->setObjectName("optionsCard");
  auto* cardLayout = new QVBoxLayout(card);
  auto* note       = new QLabel("note", card);
  auto* icon       = new QLabel(card);
  icon->setObjectName("noteIcon");
  cardLayout->addWidget(note);
  cardLayout->addWidget(icon);
  auto* first = new QFrame(card);
  first->setObjectName("fluentSettingRow");
  auto* firstLayout = new QHBoxLayout(first);
  auto* rowLabel    = new QLabel("in a row", first);
  auto* rowSpin     = new QSpinBox(first);
  firstLayout->addWidget(rowLabel);
  firstLayout->addWidget(rowSpin);
  auto* second = new QFrame(card);
  second->setObjectName("fluentSettingRow");
  cardLayout->addWidget(first);
  cardLayout->addWidget(second);
  auto* buttons = new QHBoxLayout;
  buttons->addWidget(new QPushButton("a", card));
  buttons->addStretch();
  buttons->addWidget(new QPushButton("b", card));
  cardLayout->addLayout(buttons);
  auto* labels = new QHBoxLayout;
  labels->addWidget(new QLabel("x", card));
  cardLayout->addLayout(labels);
  auto* side    = new QHBoxLayout;
  auto* sideCol = new QVBoxLayout;
  auto* sideControl = new QPushButton("in a column", card);
  side->addLayout(sideCol);
  side->addWidget(sideControl);
  auto* sideHolder = new QWidget(card);
  new QVBoxLayout(sideHolder);
  side->addWidget(sideHolder);
  cardLayout->addLayout(side);
  auto* control = new QPushButton("alone", card);
  cardLayout->addWidget(control, 3);
  cardLayout->addStretch();
  auto* holder = new QWidget(card);
  auto* held   = new QHBoxLayout(holder);
  held->addWidget(new QPushButton("held", holder));
  cardLayout->addWidget(holder);
  auto* bareGrid  = new QGridLayout;
  auto* gridLabel = new QLabel("heading", card);
  auto* gridButton = new QPushButton("grid", card);
  bareGrid->addWidget(gridLabel, 0, 0);
  bareGrid->addWidget(gridButton, 1, 0, 1, 2);
  bareGrid->addItem(new QSpacerItem(1, 1), 2, 0);
  cardLayout->addLayout(bareGrid);
  auto* rowGrid = new QGridLayout;
  auto* gridRow = new QFrame(card);
  gridRow->setObjectName("fluentSettingRow");
  auto* otherRow = new QFrame(card);
  otherRow->setObjectName("fluentSettingRow");
  rowGrid->addWidget(gridRow, 0, 0);
  rowGrid->addWidget(otherRow, 1, 0);
  cardLayout->addLayout(rowGrid);
  auto* formInCard = new QFormLayout;
  auto* formRowA = new QFrame(card);
  formRowA->setObjectName("fluentSettingRow");
  auto* formRowB = new QFrame(card);
  formRowB->setObjectName("fluentSettingRow");
  formInCard->addRow(formRowA);
  formInCard->addRow(formRowB);
  cardLayout->addLayout(formInCard);
  layout->addWidget(card);

  FluentSettings::normalizePage(page);
  FluentSettings::normalizePage(page);

  auto* header = page->findChild<QWidget*>("fluentPageHeader");
  CHECK(header && title->parentWidget() == header && sub->parentWidget() == header);
  CHECK(header->layout()->count() == 2 && header->layout()->spacing() == 6);
  CHECK(layout->contentsMargins() == QMargins(9, 9, 9, 9) && layout->spacing() == 12);
  CHECK(pageLayout->contentsMargins() == QMargins(0, 0, 0, 0));
  CHECK(scrolled->contentsMargins() == QMargins(0, 0, 9, 0));
  CHECK(grid->horizontalSpacing() == 12 && grid->verticalSpacing() == 12);
  CHECK(groupLayout->contentsMargins() == QMargins(9, 9, 9, 9) && groupLayout->spacing() == 6);
  CHECK(nestedGroup->layout()->contentsMargins() == QMargins(3, 3, 3, 3));
  CHECK(note->contentsMargins().left() == 4 && icon->contentsMargins().left() == 0);
  CHECK(rowLabel->contentsMargins().left() == 0);
  CHECK(rowSpin->width() == 260);
  CHECK(buttons->contentsMargins().left() >= 4 && buttons->spacing() == 8);
  CHECK(labels->contentsMargins().left() == 0);
  CHECK(control->parentWidget() == card && cardLayout->indexOf(control) < 0);
  CHECK(held->contentsMargins().left() >= 4);
  int row = -1, col = -1, rs = 0, cs = 0;
  CHECK(bareGrid->indexOf(gridButton) < 0 && bareGrid->itemAtPosition(1, 0)->layout() != nullptr);
  bareGrid->getItemPosition(bareGrid->indexOf(gridLabel), &row, &col, &rs, &cs);
  CHECK(row == 0 && col == 0);
  CHECK(rowGrid->indexOf(gridRow) >= 0 && rowGrid->verticalSpacing() == 6);
  CHECK(formInCard->verticalSpacing() == 6);
}

void edgeScroll()
{
  FluentSettings::scrollAtEdge(nullptr);
  QWidget window;
  auto* windowLayout = new QVBoxLayout(&window);
  auto* page         = new QWidget(&window);
  windowLayout->addWidget(page);
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(5, 5, 5, 5);
  auto* holder       = new QWidget(page);
  auto* holderLayout = new QVBoxLayout(holder);
  holderLayout->setContentsMargins(5, 5, 5, 5);
  layout->addWidget(holder);
  auto* area    = new QScrollArea(holder);
  auto* content = new QWidget;
  auto* contentLayout = new QVBoxLayout(content);
  contentLayout->setContentsMargins(0, 0, 0, 0);
  auto* nested = new QScrollArea(content);
  auto* nestedContent = new QWidget;
  new QVBoxLayout(nestedContent);
  nestedContent->layout()->setContentsMargins(0, 0, 0, 0);
  nested->setWidget(nestedContent);
  contentLayout->addWidget(nested);
  area->setWidget(content);
  area->setWidgetResizable(true);
  holderLayout->addWidget(area);
  auto* empty = new QScrollArea(page);
  layout->addWidget(empty);
  auto* bare = new QScrollArea(page);
  bare->setWidget(new QWidget);
  layout->addWidget(bare);

  FluentSettings::scrollAtEdge(page, 16);
  FluentSettings::scrollAtEdge(page, 16);
  CHECK(nestedContent->layout()->contentsMargins().right() == 0);
  CHECK(holderLayout->contentsMargins() == QMargins(5, 5, 0, 5));
  CHECK(layout->contentsMargins() == QMargins(5, 5, 0, 5));
  CHECK(windowLayout->contentsMargins().right() != 0);
  // the bar takes its width from the gap while there is something to scroll
  QScrollBar* bar = area->verticalScrollBar();
  bar->setRange(0, 100);
  CHECK(contentLayout->contentsMargins().right() ==
        qMax(0, 16 - bar->sizeHint().width()));
  bar->setRange(0, 0);
  CHECK(contentLayout->contentsMargins().right() == 16);
}

// ---- the managers' switch rows

void panelRows()
{
  QWidget window;
  auto* layout = new QVBoxLayout(&window);
  Q_UNUSED(layout);
  auto* box = new QCheckBox(&window);
  QFrame* row = FluentPanels::addSwitchRow(&window, 0xE713, "Title", "What it does", box);
  window.show();
  QApplication::processEvents();
  CHECK(row && !row->isHidden() && box->parentWidget() == row);
  // code that hides the box hides the whole row
  box->hide();
  CHECK(row->isHidden());
  box->show();
  CHECK(!row->isHidden());
}

// ---- switches

int drawnPixels(const QImage& image, const QColor& color)
{
  int n = 0;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      n += image.pixelColor(x, y) == color ? 1 : 0;
    }
  }
  return n;
}

void switches()
{
  FluentMotion::setEnabled(false);
  const FluentSwitch::Colors colors{Qt::blue, Qt::gray, Qt::black, Qt::white, Qt::red};
  {
    // a disabled switch is faded
    const auto draw = [&](bool enabled) {
      QImage image(40, 20, QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::transparent);
      QPainter p(&image);
      FluentSwitch::paint(&p, QRectF(0, 0, 40, 20), 1.0, 0.0, colors, enabled);
      p.end();
      return image.pixelColor(8, 10);
    };
    CHECK(draw(true) == QColor(Qt::blue));
    CHECK(draw(false).alpha() < 200);
  }
  FluentSwitch::animate(nullptr);

  QWidget window;
  auto* row = new QFrame(&window);
  row->setObjectName("fluentSettingRow");
  auto* box = new QCheckBox(row);
  box->setGeometry(0, 0, 60, 30);
  row->setGeometry(0, 0, 100, 40);
  FluentSwitch::animate(box);
  FluentSwitch::animate(box);
  const auto painters = box->findChildren<FluentSwitchPainter*>();
  CHECK(painters.size() == 1);
  FluentSwitchPainter* painter = painters.first();
  CHECK(row->property("switchRow").toBool() && box->property("fluentAnimated").toBool());
  window.resize(100, 40);
  window.show();
  QApplication::processEvents();

  // without colors from the theme nothing is drawn
  const QSize size(40, 20);
  painter->resize(size);
  const auto draw = [&] {
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    painter->render(&image, QPoint(), QRegion(), QWidget::RenderFlags());
    return image;
  };
  CHECK(draw().pixelColor(20, 10).alpha() == 0);
  painter->setProperty("onColor", QColor(Qt::blue));
  painter->setProperty("offColor", QColor(Qt::gray));
  painter->setProperty("borderColor", QColor(Qt::black));
  painter->setProperty("knobOnColor", QColor(Qt::white));
  painter->setProperty("knobOffColor", QColor(Qt::red));
  // off: the red knob on the left of a grey track
  CHECK(draw().pixelColor(10, 10) == QColor(Qt::red));
  CHECK(draw().pixelColor(28, 10) == QColor(Qt::gray));
  // the knob grows under the mouse, over the box or over its row
  QEnterEvent enter(QPointF(1, 1), QPointF(1, 1), QPointF(1, 1));
  QEvent leave(QEvent::Leave);
  // (offscreen's pointer may be over the window as it shows)
  QApplication::sendEvent(box, &leave);
  const int rest = drawnPixels(draw(), Qt::red);
  QApplication::sendEvent(box, &enter);
  CHECK(drawnPixels(draw(), Qt::red) > rest);
  QApplication::sendEvent(box, &leave);
  CHECK(drawnPixels(draw(), Qt::red) == rest);
  QApplication::sendEvent(row, &enter);
  CHECK(drawnPixels(draw(), Qt::red) > rest);
  QApplication::sendEvent(row, &leave);
  // set with its signals blocked: it shows the box's state all the same
  {
    const QSignalBlocker blocker(box);
    box->setChecked(true);
  }
  CHECK(draw().pixelColor(30, 10) == QColor(Qt::white) &&
        draw().pixelColor(10, 10) == QColor(Qt::blue));
  box->setChecked(false);
  box->setEnabled(false);
  QApplication::processEvents();
  CHECK(draw().pixelColor(10, 10) != QColor(Qt::red));
  box->setEnabled(true);

  // with animations it slides: at first the knob is still on the left
  FluentMotion::setEnabled(true);
  box->setChecked(true);
  CHECK(draw().pixelColor(10, 10) != QColor(Qt::blue));
  // turned back halfway, it goes back from where it is
  QTest::qWait(60);
  box->setChecked(false);
  box->setChecked(true);
  QTest::qWait(500);
  CHECK(draw().pixelColor(30, 10) == QColor(Qt::white));
  FluentMotion::setEnabled(false);
}

// ---- the navigation of a tabbed window

void navigation()
{
  FluentMotion::setEnabled(false);
  {
    // nowhere to put the list
    QTabWidget alone;
    CHECK(FluentNavigation::attach(&alone, QList<char16_t>{}) == nullptr);
    QWidget bare;
    auto* tabs = new QTabWidget(&bare);
    CHECK(FluentNavigation::attach(tabs, QList<char16_t>{}) == nullptr);
    // a parent whose layout doesn't hold the tabs
    new QVBoxLayout(&bare);
    CHECK(FluentNavigation::attach(tabs, QList<char16_t>{}) == nullptr);
    CHECK(bare.findChild<QWidget*>("fluentNavPage") == nullptr);
    // and nothing to head or to sync without a list
    QWidget header;
    FluentNavigation::setHeader(tabs, &header);
    FluentNavigation::setNavigationHeader(tabs, &header);
    FluentNavigation::sync(tabs);
    CHECK(header.parentWidget() == nullptr);
  }

  QWidget window;
  auto* layout = new QVBoxLayout(&window);
  auto* tabs   = new QTabWidget(&window);
  layout->addWidget(tabs);
  for (const char* name : {"&First", "Second", "Third"}) {
    auto* page = new QWidget;
    auto* button = new QPushButton(name, page);
    Q_UNUSED(button);
    tabs->addTab(page, name);
  }
  tabs->setTabEnabled(2, false);
  tabs->tabBar()->setTabTextColor(1, Qt::gray);
  QListWidget* nav = FluentNavigation::attach(tabs, QList<char16_t>{0xE713});
  CHECK(nav && nav->count() == 3 && tabs->tabBar()->isHidden());
  CHECK(nav->item(0)->text() == "First" &&
        nav->item(0)->data(Qt::UserRole).toString() == QString(QChar(0xE713)) &&
        nav->item(2)->data(Qt::UserRole).toString() == QString(QChar(0xE915)));
  CHECK(nav->item(1)->data(Qt::UserRole + 1).toBool() &&
        !(nav->item(2)->flags() & Qt::ItemIsEnabled));

  // a header over the list, and one over the pages; neither without a widget
  auto* title = new QLabel("Title", &window);
  layout->insertWidget(0, title);
  FluentNavigation::setHeader(tabs, nullptr);
  FluentNavigation::setNavigationHeader(tabs, nullptr);
  FluentNavigation::setHeader(tabs, title);
  CHECK(layout->indexOf(title) < 0 && tabs->parentWidget() != &window);
  auto* account = new QLabel("Account", &window);
  FluentNavigation::setNavigationHeader(tabs, account);
  CHECK(account->maximumWidth() == nav->width() || account->maximumWidth() == 232);

  window.resize(900, 500);
  window.show();
  QApplication::processEvents();

  const auto grab = [nav] {
    return nav->viewport()->grab().toImage();
  };
  // choosing a row shows its page; the pill is drawn beside it
  nav->setCurrentRow(1);
  CHECK(tabs->currentIndex() == 1);
  tabs->setCurrentIndex(0);
  CHECK(nav->currentRow() == 0);

  const auto move = [nav](const QPoint& at) {
    QMouseEvent e(QEvent::MouseMove, at, nav->viewport()->mapToGlobal(at), Qt::NoButton,
                  Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(nav->viewport(), &e);
  };
  const QPoint second = nav->visualItemRect(nav->item(1)).center();
  const QPoint beside(nav->viewport()->width() - 12, second.y());
  const QColor plain = grab().pixelColor(beside);
  move(second);
  move(second);
  CHECK(grab().pixelColor(beside) != plain);
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(nav->viewport(), &leave);
  CHECK(grab().pixelColor(beside) == plain);

  // with animations the fill fades in and out, and the pill slides
  FluentMotion::setEnabled(true);
  move(second);
  const QColor begun = grab().pixelColor(beside);
  QTest::qWait(250);
  const QColor full = grab().pixelColor(beside);
  CHECK(full != plain && begun != full);
  move(nav->visualItemRect(nav->item(0)).center());
  const QColor fading = grab().pixelColor(beside);
  CHECK(fading != plain);
  QTest::qWait(250);
  CHECK(grab().pixelColor(beside) == plain);
  const QRect lower = nav->visualItemRect(nav->item(1));
  const QPoint pill(4, lower.center().y());
  nav->setCurrentRow(1);
  QTest::qWait(500);
  CHECK(grab().pixelColor(pill) == QColor("#005FB8"));
  nav->setCurrentRow(0);
  QTest::qWait(500);
  CHECK(grab().pixelColor(pill) != QColor("#005FB8"));
  // nothing selected: no pill, and a smaller list keeps it in place
  nav->setCurrentIndex(QModelIndex());
  CHECK(grab().pixelColor(QPoint(4, nav->visualItemRect(nav->item(0)).center().y())) !=
        QColor("#005FB8"));
  nav->setCurrentRow(0);
  window.resize(900, 450);
  QTest::qWait(400);
  CHECK(grab().pixelColor(QPoint(4, nav->visualItemRect(nav->item(0)).center().y())) ==
        QColor("#005FB8"));
  FluentMotion::setEnabled(false);

  QStyleOptionViewItem option;
  option.initFrom(nav);
  CHECK(nav->itemDelegate()->sizeHint(option, nav->model()->index(0, 0)).height() == 40);

  // a list too short for its pages: the pill moves with the rows as it scrolls
  nav->setCurrentRow(1);
  QTest::qWait(30);
  nav->setFixedHeight(90);
  QApplication::processEvents();
  QScrollBar* scroll = nav->verticalScrollBar();
  CHECK(scroll->maximum() > 0);
  scroll->setValue(0);
  const auto pillAt = [&](int row) {
    return grab().pixelColor(QPoint(4, nav->visualItemRect(nav->item(row)).center().y()));
  };
  const QRect was = nav->visualItemRect(nav->item(1));
  CHECK(pillAt(1) == QColor("#005FB8"));
  scroll->setValue(1);
  CHECK(nav->visualItemRect(nav->item(1)) != was && pillAt(1) == QColor("#005FB8"));
  nav->setMaximumHeight(QWIDGETSIZE_MAX);

  // a list taken out of its row takes no header
  auto* host = new QWidget(&window);
  nav->setParent(host);
  auto* late = new QLabel("late", &window);
  FluentNavigation::setNavigationHeader(tabs, late);
  CHECK(late->parentWidget() == &window);
}

// ---- headings and the game badge

void fontGlyphs()
{
  // with Windows' icon font a button shows the glyph as its text
  QPushButton button;
  FluentIcons::setGlyph(&button, 0xE713, 16, FluentIcons::Tone::Ink);
  CHECK(FluentIcons::hasGlyphFont() && button.text() == QString(QChar(0xE713)));
}

void headings()
{
  using namespace MOBase;
  QWidget window;
  auto* layout  = new QVBoxLayout(&window);
  auto* heading = new QLabel("Heading", &window);
  layout->addWidget(heading);
  CircularUi::addIconToHeading(heading, ":/none", "headingIcon", 24);
  auto* badge = window.findChild<QLabel*>("headingIcon");
  CHECK(badge && badge->isHidden() && badge->size() == QSize(24, 24));
  CHECK(layout->count() == 1 && layout->itemAt(0)->layout() != nullptr);

  // headings that can't take it stay as they were
  CircularUi::addIconToHeading(nullptr, ":/none", "x", 24);
  QLabel orphan("orphan");
  CircularUi::addIconToHeading(&orphan, ":/none", "x", 24);
  QWidget bare;
  auto* loose = new QLabel("loose", &bare);
  CircularUi::addIconToHeading(loose, ":/none", "x", 24);
  new QVBoxLayout(&bare);
  CircularUi::addIconToHeading(loose, ":/none", "x", 24);
  CHECK(bare.findChild<QLabel*>("x") == nullptr);

  // a group's title becomes a heading inside it, in a box and in a grid
  QGroupBox boxed("Boxed");
  auto* boxLayout = new QVBoxLayout(&boxed);
  boxLayout->addWidget(new QLabel("content"));
  CircularUi::addGroupHeading(&boxed, ":/none", "boxIcon", 20, "boxTitle");
  CHECK(boxed.title().isEmpty() && boxed.findChild<QLabel*>("boxTitle")->text() == "Boxed");
  CHECK(boxLayout->itemAt(0)->layout() != nullptr);
  QGroupBox gridded("Gridded");
  auto* grid = new QGridLayout(&gridded);
  auto* a    = new QLabel("a");
  auto* b    = new QLabel("b");
  grid->addWidget(a, 0, 0);
  grid->addWidget(b, 1, 1);
  CircularUi::addGroupHeading(&gridded, ":/none", "gridIcon", 20, "gridTitle");
  int row = -1, col = -1, rs = 0, cs = 0;
  grid->getItemPosition(grid->indexOf(b), &row, &col, &rs, &cs);
  CHECK(gridded.title().isEmpty() && row == 2 && col == 1);
  grid->getItemPosition(grid->indexOf(a), &row, &col, &rs, &cs);
  CHECK(row == 1 && col == 0);
  // another kind of layout keeps the title; so do groups without one or without a title
  QGroupBox formed("Formed");
  new QFormLayout(&formed);
  CircularUi::addGroupHeading(&formed, ":/none", "formIcon", 20, "formTitle");
  CHECK(formed.title() == "Formed" && formed.findChild<QLabel*>("formTitle") == nullptr);
  QGroupBox untitled;
  new QVBoxLayout(&untitled);
  CircularUi::addGroupHeading(&untitled, ":/none", "i", 20, "t");
  QGroupBox empty("No layout");
  CircularUi::addGroupHeading(&empty, ":/none", "i", 20, "t");
  CircularUi::addGroupHeading(nullptr, ":/none", "i", 20, "t");
  CHECK(empty.title() == "No layout" && untitled.findChild<QLabel*>("t") == nullptr);
}

// an icon that says it is there and gives no picture, as a plugin's broken one
class NoPicture : public QIconEngine
{
public:
  void paint(QPainter*, const QRect&, QIcon::Mode, QIcon::State) override {}
  QPixmap pixmap(const QSize&, QIcon::Mode, QIcon::State) override { return {}; }
  QPixmap scaledPixmap(const QSize&, QIcon::Mode, QIcon::State, qreal) override
  {
    return {};
  }
  bool isNull() override { return false; }
  QIconEngine* clone() const override { return new NoPicture; }
};

void badges()
{
  using namespace MOBase;
  CHECK(makeRunStyleGameIcon(QIcon(), nullptr).isNull());
  // an icon with no picture to give stays as it is
  const QIcon missing(new NoPicture);
  CHECK(!missing.isNull() &&
        makeRunStyleGameIcon(missing, nullptr).cacheKey() == missing.cacheKey());

  // the artwork round, on a disc, with transparent corners
  QPixmap art(64, 32);
  art.fill(Qt::red);
  const QIcon badge = makeRunStyleGameIcon(QIcon(art), nullptr, QSize(32, 32));
  const QImage image = badge.pixmap(QSize(32, 32), 3.0).toImage();
  CHECK(image.size() == QSize(96, 96));
  CHECK(image.pixelColor(0, 0).alpha() == 0);
  CHECK(image.pixelColor(48, 48) == QColor(Qt::red));
  CHECK(image.pixelColor(48, 5) == QColor("#293F50"));
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  // offscreen has no fonts of its own
  const QString fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
  for (const char* file : {"segoeui.ttf", "seguisb.ttf", "SegoeIcons.ttf", "segmdl2.ttf"}) {
    QFontDatabase::addApplicationFont(fonts + file);
  }
  QApplication::setFont(QFont("Segoe UI", 9));

  const std::pair<const char*, void (*)()> parts[] = {
      {"switchRows", switchRows}, {"cards", cards},
      {"optionGrids", optionGrids}, {"formRows", formRows},
      {"scrolling", scrolling},   {"normalize", normalize},
      {"edgeScroll", edgeScroll}, {"panelRows", panelRows},
      {"switches", switches},
      {"navigation", navigation}, {"headings", headings},
      {"fontGlyphs", fontGlyphs},
      {"badges", badges}};
  const QByteArray only = qgetenv("MO2R_FW_ONLY");
  for (const auto& [name, part] : parts) {
    if (!only.isEmpty() && !only.split(',').contains(name)) {
      continue;
    }
    std::printf("-- %s\n", name);
    part();
  }
  return kit::finish("fluentwidgets_test");
}
