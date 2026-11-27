#include "fluentsettings.h"
#include "fluentswitch.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QGroupBox>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QBoxLayout>
#include <QCheckBox>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QStyle>
#include <QTextDocumentFragment>

namespace
{
constexpr int DescriptionLimit = 180;

// the first sentence of a (possibly rich text) tooltip, or nothing when the
// tooltip only repeats the label
QString describe(const QString& toolTip, const QString& title)
{
  QString text = QTextDocumentFragment::fromHtml(toolTip).toPlainText();
  text         = text.simplified();
  if (text.isEmpty()) {
    return {};
  }

  const QString label = QString(title).remove(QLatin1Char('&')).simplified();
  if (text.compare(label, Qt::CaseInsensitive) == 0) {
    return {};
  }

  static const QRegularExpression sentenceEnd(QStringLiteral("[.!?](\\s|$)"));
  const auto match = sentenceEnd.match(text);
  if (match.hasMatch() && match.capturedStart() + 1 < text.size()) {
    text = text.left(match.capturedStart() + 1);
  }
  if (text.size() > DescriptionLimit) {
    text = text.left(DescriptionLimit - 1).trimmed() + QChar(0x2026);
  }
  return text;
}

// toggles the switch when the row or its labels are clicked, dims the labels
// with the switch, and keeps a description taken from the tooltip up to date
class RowBehavior : public QObject
{
public:
  // description is the label that shows the tooltip, or null where the row
  // has a text of its own
  RowBehavior(QFrame* row, QCheckBox* box, QList<QLabel*> labels,
              QLabel* description, QString title)
      : QObject(row), m_row(row), m_box(box), m_labels(std::move(labels)),
        m_description(description), m_title(std::move(title))
  {
    row->installEventFilter(this);
    box->installEventFilter(this);
    for (QLabel* label : m_labels) {
      label->setAttribute(Qt::WA_TransparentForMouseEvents);
    }
    syncEnabled();
  }

protected:
  bool eventFilter(QObject* watched, QEvent* event) override
  {
    if (watched == m_box && event->type() == QEvent::EnabledChange) {
      syncEnabled();
    } else if (watched == m_box && event->type() == QEvent::ToolTipChange) {
      syncDescription();
    } else if (watched == m_row && event->type() == QEvent::MouseButtonRelease) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::LeftButton && m_box->isEnabled() &&
          m_row->rect().contains(mouse->position().toPoint())) {
        m_box->click();
        return true;
      }
    }
    return false;
  }

private:
  QFrame* m_row;
  QCheckBox* m_box;
  QList<QLabel*> m_labels;
  QLabel* m_description;
  QString m_title;

  // MO2 Revamped: one switch can stand for one thing after another (the
  // plugins page's): the text of a core plugin stayed under all the others
  void syncDescription()
  {
    if (m_description == nullptr) {
      return;
    }
    const QString text = describe(m_box->toolTip(), m_title);
    m_description->setText(text);
    m_description->setVisible(!text.isEmpty());
    m_box->setAccessibleDescription(text);
  }

  void syncEnabled()
  {
    for (QLabel* label : m_labels) {
      label->setEnabled(m_box->isEnabled());
    }
    m_row->setCursor(m_box->isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
  }
};

// a form row's title dims with its field; the original label is hidden
class EnabledMirror : public QObject
{
public:
  EnabledMirror(QWidget* control, QWidget* title)
      : QObject(title), m_control(control), m_title(title)
  {
    control->installEventFilter(this);
    m_title->setEnabled(control->isEnabled());
  }

protected:
  bool eventFilter(QObject*, QEvent* event) override
  {
    if (event->type() == QEvent::EnabledChange) {
      m_title->setEnabled(m_control->isEnabled());
    }
    return false;
  }

private:
  QWidget* m_control;
  QWidget* m_title;
};

// settings code shows and hides some controls (per game, per option); the
// row that now holds a control follows it
class VisibilityMirror : public QObject
{
public:
  VisibilityMirror(QWidget* control, QWidget* row) : QObject(row), m_row(row)
  {
    control->installEventFilter(this);
    // only an explicit hide counts; moving into the row hid it implicitly
    const bool hidden = control->testAttribute(Qt::WA_WState_ExplicitShowHide) &&
                        control->testAttribute(Qt::WA_WState_Hidden);
    if (hidden) {
      m_row->hide();
    }
  }

protected:
  bool eventFilter(QObject*, QEvent* event) override
  {
    if (event->type() == QEvent::ShowToParent) {
      m_row->show();
    } else if (event->type() == QEvent::HideToParent) {
      m_row->hide();
    }
    return false;
  }

private:
  QWidget* m_row;
};

// the word-wrapped label a plugin put right below the check box to explain
// it, if any
QLabel* takeDetailLabel(QCheckBox* box)
{
  auto* layout = qobject_cast<QBoxLayout*>(box->parentWidget()->layout());
  if (layout == nullptr) {
    return nullptr;
  }
  const int index = layout->indexOf(box);
  if (index < 0 || index + 1 >= layout->count()) {
    return nullptr;
  }
  auto* label = qobject_cast<QLabel*>(layout->itemAt(index + 1)->widget());
  if (label == nullptr || !label->wordWrap() || !label->objectName().isEmpty() ||
      label->text().isEmpty()) {
    return nullptr;
  }
  layout->removeWidget(label);
  return label;
}

void makeRow(QCheckBox* box, bool takeDetail = false)
{
  QWidget* parent = box->parentWidget();
  if (parent == nullptr || parent->layout() == nullptr) {
    return;
  }

  QLabel* detail = takeDetail ? takeDetailLabel(box) : nullptr;

  auto* row = new QFrame(parent);
  row->setObjectName(QStringLiteral("fluentSettingRow"));

  // a box alone on a form row sat in the label column, which then took the
  // whole row's width and squeezed the fields above it; the row spans both
  bool placed = false;
  if (auto* form = qobject_cast<QFormLayout*>(parent->layout())) {
    int formRow                 = -1;
    QFormLayout::ItemRole role  = QFormLayout::LabelRole;
    form->getWidgetPosition(box, &formRow, &role);
    if (formRow >= 0 && role == QFormLayout::LabelRole &&
        form->itemAt(formRow, QFormLayout::FieldRole) == nullptr) {
      form->removeWidget(box);
      form->setWidget(formRow, QFormLayout::SpanningRole, row);
      placed = true;
    }
  }
  if (!placed && parent->layout()->replaceWidget(box, row) == nullptr) {
    delete row;
    return;
  }
  if (detail != nullptr) {
    detail->setParent(row);
  }

  const QString title       = box->text();
  const QString description = describe(box->toolTip(), title);

  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(4, 8, 4, 8);
  layout->setSpacing(16);

  auto* text = new QVBoxLayout;
  text->setSpacing(2);
  auto* titleLabel = new QLabel(title, row);
  titleLabel->setObjectName(QStringLiteral("fluentSettingTitle"));
  titleLabel->setTextFormat(Qt::PlainText);
  titleLabel->setWordWrap(true);
  // the title keeps the box's &-mnemonic: Alt+letter toggles the switch as it
  // did when the text was on the box itself
  titleLabel->setBuddy(box);
  text->addWidget(titleLabel);
  QList<QLabel*> labels    = {titleLabel};
  QLabel* descriptionLabel = nullptr;
  if (detail != nullptr) {
    // the plugin's own label keeps its text and any later updates to it
    detail->setObjectName(QStringLiteral("fluentSettingDescription"));
    detail->setContentsMargins(0, 0, 0, 0);
    detail->style()->unpolish(detail);
    detail->style()->polish(detail);
    text->addWidget(detail);
    labels << detail;
  } else {
    // there, hidden, without a tooltip too: one may come later
    descriptionLabel = new QLabel(description, row);
    descriptionLabel->setObjectName(QStringLiteral("fluentSettingDescription"));
    descriptionLabel->setTextFormat(Qt::PlainText);
    descriptionLabel->setWordWrap(true);
    text->addWidget(descriptionLabel);
    if (description.isEmpty()) {
      descriptionLabel->hide();
    }
    labels << descriptionLabel;
  }
  layout->addLayout(text, 1);
  layout->setAlignment(text, Qt::AlignVCenter);

  // the box keeps its name and tooltip for screen readers and the tutorial
  box->setAccessibleName(QString(title).remove(QLatin1Char('&')));
  // and its description, which a screen reader reads after the name
  if (labels.size() > 1 && !labels.last()->text().isEmpty()) {
    box->setAccessibleDescription(labels.last()->text());
  }
  box->setText(QString());
  box->setProperty("fluentSwitch", true);
  // the theme hides its still image of the switch; FluentSwitch draws it
  box->setProperty("fluentAnimated", true);
  FluentSwitch::animate(box);
  // the property selects the switch rules; repolish when the page is shown
  box->style()->unpolish(box);
  box->style()->polish(box);
  row->setToolTip(box->toolTip());
  layout->addWidget(box, 0, Qt::AlignVCenter | Qt::AlignRight);

  new RowBehavior(row, box, labels, descriptionLabel, title);
  new VisibilityMirror(box, row);
  // one hidden before it became a row stays out
  if (box->isHidden()) {
    row->hide();
  }
}


// pages without a scroll area of their own get one, so they can grow into a
// single column without clipping
void ensureScrolling(QWidget* page)
{
  if (page->layout() == nullptr || page->findChild<QScrollArea*>() != nullptr) {
    return;
  }

  auto* content = new QWidget;
  content->setObjectName(QStringLiteral("fluentPageContent"));
  // takes the page's layout and moves its widgets along
  content->setLayout(page->layout());

  auto* scroll = new QScrollArea(page);
  scroll->setObjectName(QStringLiteral("fluentPageScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setWidget(content);

  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(scroll);
}

// a settings card: a group box, or a container the pages name "...Card"
QWidget* asCard(QWidget* w)
{
  if (w == nullptr) {
    return nullptr;
  }
  if (qobject_cast<QGroupBox*>(w) != nullptr ||
      w->objectName().endsWith(QLatin1String("Card"), Qt::CaseInsensitive) ||
      w->property("fluentCard").toBool()) {
    return w;
  }
  return nullptr;
}

// cards laid out side by side become one column, like Windows 11 Settings
void singleColumn(QWidget* root)
{
  for (QGridLayout* grid : root->findChildren<QGridLayout*>()) {
    if (grid->columnCount() < 2 || grid->count() < 2) {
      continue;
    }

    // a cell holds a card, or a column layout of cards (pages build their
    // columns in code)
    struct Placed
    {
      QWidget* widget;
      int row, column, order;
    };
    std::vector<Placed> cards;
    std::vector<QLayout*> columns;
    bool onlyCards = true, sideBySide = false;
    for (int i = 0; i < grid->count() && onlyCards; ++i) {
      int row, column, rowSpan, columnSpan;
      grid->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
      QLayoutItem* item = grid->itemAt(i);
      sideBySide        = sideBySide || column > 0;
      if (QWidget* group = asCard(item->widget())) {
        cards.push_back({group, row, column, 0});
      } else if (auto* box = qobject_cast<QBoxLayout*>(item->layout())) {
        columns.push_back(box);
        for (int j = 0; j < box->count(); ++j) {
          QLayoutItem* inner = box->itemAt(j);
          if (inner->spacerItem() != nullptr) {
            continue;
          }
          QWidget* group = asCard(inner->widget());
          if (group == nullptr) {
            onlyCards = false;
            break;
          }
          cards.push_back({group, row, column, j});
        }
      } else if (item->spacerItem() == nullptr) {
        onlyCards = false;
      }
    }
    if (!onlyCards || !sideBySide || cards.size() < 2) {
      continue;
    }

    std::stable_sort(cards.begin(), cards.end(), [](auto&& a, auto&& b) {
      if (a.row != b.row) {
        return a.row < b.row;
      }
      return a.column != b.column ? a.column < b.column : a.order < b.order;
    });
    for (const auto& card : cards) {
      grid->removeWidget(card.widget);
      for (QLayout* column : columns) {
        column->removeWidget(card.widget);
      }
    }
    for (QLayout* column : columns) {
      grid->removeItem(column);
      delete column;
    }
    for (int column = 0; column < grid->columnCount(); ++column) {
      grid->setColumnStretch(column, column == 0 ? 1 : 0);
    }
    int row = 0;
    for (const auto& card : cards) {
      grid->setRowStretch(row, 0);
      grid->addWidget(card.widget, row++, 0);
    }
    // the cards stay at the top of the page
    grid->setRowStretch(row, 1);
  }
}

// cards in a horizontal box stack vertically instead
void stackCardRows(QWidget* root)
{
  for (QBoxLayout* box : root->findChildren<QBoxLayout*>()) {
    if (box->direction() != QBoxLayout::LeftToRight || box->count() < 2) {
      continue;
    }
    int cards = 0;
    bool onlyCards = true;
    for (int i = 0; i < box->count(); ++i) {
      QLayoutItem* item = box->itemAt(i);
      if (asCard(item->widget()) != nullptr) {
        ++cards;
      } else if (item->spacerItem() == nullptr) {
        onlyCards = false;
        break;
      }
    }
    if (onlyCards && cards >= 2) {
      box->setDirection(QBoxLayout::TopToBottom);
    }
  }
}

// grids of "label | option rows…" (several switches per line) become a list:
// the label as a small heading, then one row per option
void flattenOptionGrids(QWidget* root)
{
  for (QGridLayout* grid : root->findChildren<QGridLayout*>()) {
    std::vector<std::vector<QWidget*>> lines(grid->rowCount());
    bool matches = false, other = false;
    for (int i = 0; i < grid->count(); ++i) {
      int row, column, rowSpan, columnSpan;
      grid->getItemPosition(i, &row, &column, &rowSpan, &columnSpan);
      QWidget* w = grid->itemAt(i)->widget();
      if (w == nullptr) {
        if (grid->itemAt(i)->spacerItem() == nullptr) {
          other = true;
        }
        continue;
      }
      lines[row].push_back(w);
    }

    for (auto& line : lines) {
      std::sort(line.begin(), line.end(), [grid](QWidget* a, QWidget* b) {
        int ra, ca, rsa, csa, rb, cb, rsb, csb;
        grid->getItemPosition(grid->indexOf(a), &ra, &ca, &rsa, &csa);
        grid->getItemPosition(grid->indexOf(b), &rb, &cb, &rsb, &csb);
        return ca < cb;
      });
      // a row, or a plain container that lays out rows side by side
      const auto isRows = [](QWidget* w) {
        if (w->objectName() == QLatin1String("fluentSettingRow")) {
          return true;
        }
        auto* box = qobject_cast<QBoxLayout*>(w->layout());
        if (box == nullptr || box->count() == 0) {
          return false;
        }
        for (int i = 0; i < box->count(); ++i) {
          QWidget* inner = box->itemAt(i)->widget();
          if (inner == nullptr ? box->itemAt(i)->spacerItem() == nullptr
                               : inner->objectName() != QLatin1String("fluentSettingRow")) {
            return false;
          }
        }
        return true;
      };
      if (line.size() >= 2 && qobject_cast<QLabel*>(line[0]) != nullptr &&
          std::all_of(line.begin() + 1, line.end(), isRows)) {
        for (auto it = line.begin() + 1; it != line.end(); ++it) {
          // only containers of rows stack; a row keeps its own layout
          if ((*it)->objectName() == QLatin1String("fluentSettingRow")) {
            continue;
          }
          if (auto* box = qobject_cast<QBoxLayout*>((*it)->layout())) {
            box->setDirection(QBoxLayout::TopToBottom);
            box->setSpacing(0);
            box->setContentsMargins(0, 0, 0, 0);
            // the spacer that pushed the side-by-side rows left would now add
            // an empty line under them
            for (int i = box->count() - 1; i >= 0; --i) {
              if (box->itemAt(i)->spacerItem() != nullptr) {
                delete box->takeAt(i);
              }
            }
          }
        }
        matches = true;
      } else if (line.size() > 1) {
        other = true;
      }
    }
    if (!matches || other) {
      continue;
    }

    std::vector<QWidget*> order;
    for (auto& line : lines) {
      for (QWidget* w : line) {
        grid->removeWidget(w);
        order.push_back(w);
      }
      if (line.size() >= 2) {
        line[0]->setObjectName(QStringLiteral("fluentSettingSubheading"));
        line[0]->style()->unpolish(line[0]);
        line[0]->style()->polish(line[0]);
      }
    }
    const int span = std::max(1, grid->columnCount());
    for (int column = 0; column < span; ++column) {
      grid->setColumnStretch(column, column == 0 ? 1 : 0);
    }
    int row = 0;
    for (int r = 0; r < grid->rowCount(); ++r) {
      grid->setRowStretch(r, 0);
      grid->setRowMinimumHeight(r, 0);
    }
    grid->setVerticalSpacing(0);
    for (QWidget* w : order) {
      // sizes from the old side-by-side cells no longer apply
      w->setMinimumSize(0, 0);
      w->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
      grid->addWidget(w, row++, 0, 1, span);
    }
  }
}

bool isFieldControl(const QWidget* w)
{
  return qobject_cast<const QComboBox*>(w) != nullptr ||
         qobject_cast<const QAbstractSpinBox*>(w) != nullptr ||
         qobject_cast<const QLineEdit*>(w) != nullptr ||
         qobject_cast<const QKeySequenceEdit*>(w) != nullptr;
}

QWidget* widgetAt(QGridLayout* grid, int row, int column, int* columnSpan = nullptr)
{
  QLayoutItem* item = grid->itemAtPosition(row, column);
  if (item == nullptr || item->widget() == nullptr) {
    return nullptr;
  }
  if (columnSpan != nullptr) {
    int r, c, rs;
    grid->getItemPosition(grid->indexOf(item->widget()), &r, &c, &rs, columnSpan);
    if (c != column) {
      return nullptr;  // spans into this column from the left
    }
  }
  return item->widget();
}

// "label | control [| button]" rows of a grid become Settings rows: the
// title on the left, the control (and its button) on the right
// the same for form layouts: "label | field" where the field is a control or
// a row of a control and its buttons
void makeFormRows(QFormLayout* form)
{
  QWidget* parent = form->parentWidget();
  if (parent == nullptr) {
    return;
  }

  for (int row = 0; row < form->rowCount(); ++row) {
    QLayoutItem* labelItem = form->itemAt(row, QFormLayout::LabelRole);
    QLayoutItem* fieldItem = form->itemAt(row, QFormLayout::FieldRole);
    auto* label = labelItem ? qobject_cast<QLabel*>(labelItem->widget()) : nullptr;
    if (label == nullptr || fieldItem == nullptr || label->text().trimmed().isEmpty()) {
      continue;
    }

    QWidget* control = fieldItem->widget();
    auto* fieldLayout = qobject_cast<QBoxLayout*>(fieldItem->layout());
    if (control == nullptr && fieldLayout != nullptr && fieldLayout->count() > 0) {
      control = fieldLayout->itemAt(0)->widget();
    }
    // a card can ask for its "label | value" lines as rows too
    auto* valueLabel = parent->property("fluentValueRows").toBool()
                           ? qobject_cast<QLabel*>(control)
                           : nullptr;
    if (control == nullptr || (valueLabel == nullptr && !isFieldControl(control))) {
      continue;
    }

    const auto taken = form->takeRow(row);
    label->hide();

    auto* rowFrame = new QFrame(parent);
    rowFrame->setObjectName(QStringLiteral("fluentSettingRow"));
    auto* layout = new QHBoxLayout(rowFrame);
    layout->setContentsMargins(4, 6, 4, 6);
    layout->setSpacing(12);

    auto* title = new QLabel(label->text(), rowFrame);
    title->setObjectName(QStringLiteral("fluentSettingTitle"));
    title->setTextFormat(label->textFormat());
    title->setToolTip(label->toolTip());
    title->setBuddy(control);
    new EnabledMirror(control, title);
    if (valueLabel != nullptr && title->text().endsWith(QLatin1Char(':'))) {
      // row titles have no colon
      title->setText(title->text().chopped(1));
    }

    const bool wide = qobject_cast<QLineEdit*>(control) != nullptr;
    if (wide) {
      title->setMinimumWidth(170);
      layout->addWidget(title);
    } else {
      layout->addWidget(title, 1);
      if (valueLabel != nullptr) {
        // as tall as a one-line switch row, the value at the row's end
        valueLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        rowFrame->setMinimumHeight(37);
      } else if (qobject_cast<QAbstractSpinBox*>(control) != nullptr) {
        control->setFixedWidth(140);
      } else {
        control->setMinimumWidth(260);
        control->setMaximumWidth(360);
      }
    }

    if (fieldLayout != nullptr) {
      layout->addLayout(fieldLayout, wide ? 1 : 0);
    } else {
      layout->addWidget(control, wide ? 1 : 0);
    }
    delete taken.labelItem;
    if (taken.fieldItem != nullptr && taken.fieldItem->layout() == nullptr) {
      delete taken.fieldItem;
    }

    form->insertRow(row, rowFrame);
    new VisibilityMirror(control, rowFrame);
  }
}

void makeFormRows(QGridLayout* grid)
{
  QWidget* parent = grid->parentWidget();
  if (parent == nullptr) {
    return;
  }

  for (int row = 0; row < grid->rowCount(); ++row) {
    int labelSpan = 1;
    auto* label   = qobject_cast<QLabel*>(widgetAt(grid, row, 0, &labelSpan));
    QWidget* control = widgetAt(grid, row, 1);
    QWidget* button  = grid->columnCount() > 2 ? widgetAt(grid, row, 2) : nullptr;
    if (button == control) {
      button = nullptr;  // the control spans the remaining columns
    }
    if (label == nullptr || labelSpan != 1 || label->text().trimmed().isEmpty() ||
        control == nullptr || !isFieldControl(control)) {
      continue;
    }
    if (button != nullptr && qobject_cast<QAbstractButton*>(button) == nullptr) {
      continue;
    }

    auto* rowFrame = new QFrame(parent);
    rowFrame->setObjectName(QStringLiteral("fluentSettingRow"));
    auto* layout = new QHBoxLayout(rowFrame);
    layout->setContentsMargins(4, 6, 4, 6);
    layout->setSpacing(12);

    auto* title = new QLabel(label->text(), rowFrame);
    title->setObjectName(QStringLiteral("fluentSettingTitle"));
    title->setTextFormat(label->textFormat());
    title->setToolTip(label->toolTip());
    title->setBuddy(control);
    new EnabledMirror(control, title);

    const bool wide = qobject_cast<QLineEdit*>(control) != nullptr;
    grid->removeWidget(label);
    label->hide();
    grid->removeWidget(control);
    if (button != nullptr) {
      grid->removeWidget(button);
    }

    if (wide) {
      // paths and text fields take the room they need
      title->setMinimumWidth(170);
      layout->addWidget(title);
      layout->addWidget(control, 1);
    } else {
      layout->addWidget(title, 1);
      if (qobject_cast<QAbstractSpinBox*>(control) != nullptr) {
        control->setFixedWidth(140);
      } else {
        control->setMinimumWidth(260);
        control->setMaximumWidth(360);
      }
      layout->addWidget(control);
    }
    if (button != nullptr) {
      layout->addWidget(button);
    }

    grid->addWidget(rowFrame, row, 0, 1, std::max(1, grid->columnCount()));
    new VisibilityMirror(control, rowFrame);
  }
}
}  // namespace

namespace FluentSettings
{

void makeRows(QWidget* root, bool takeDetails)
{
  for (QCheckBox* box : root->findChildren<QCheckBox*>()) {
    // already a row, part of an item view, or explicitly kept as is
    if (box->property("fluentSwitch").toBool() || box->property("fluentKeepCheckBox").toBool() ||
        box->text().isEmpty()) {
      continue;
    }
    bool inView = false;
    for (QWidget* p = box->parentWidget(); p != nullptr && p != root; p = p->parentWidget()) {
      if (qobject_cast<QAbstractItemView*>(p) != nullptr) {
        inView = true;
        break;
      }
    }
    if (!inView) {
      makeRow(box, takeDetails);
    }
  }
}

void restyle(QWidget* root, bool allowScroll)
{
  if (root == nullptr || root->property("fluentRestyled").toBool()) {
    return;
  }
  root->setProperty("fluentRestyled", true);

  if (allowScroll) {
    ensureScrolling(root);
  }
  singleColumn(root);
  stackCardRows(root);
  for (QGridLayout* grid : root->findChildren<QGridLayout*>()) {
    makeFormRows(grid);
  }
  for (QFormLayout* form : root->findChildren<QFormLayout*>()) {
    makeFormRows(form);
  }

  makeRows(root, false);
  flattenOptionGrids(root);
}

void switchRows(QWidget* root)
{
  if (root == nullptr || root->property("fluentSwitchRows").toBool()) {
    return;
  }
  root->setProperty("fluentSwitchRows", true);
  makeRows(root, true);
}

}  // namespace FluentSettings

namespace
{
// one geometry for every Settings page: the pages were built at different
// times and each set its own margins, so headers and cards sat a few pixels
// apart from page to page
constexpr int PageMargin    = 9;
constexpr int HeaderSpacing = 6;
constexpr int CardGap       = 12;
constexpr int CardMargin    = 9;
constexpr int CardSpacing   = 6;
constexpr int RowInset      = 4;
constexpr int ButtonGap     = 8;
constexpr int ControlWidth  = 260;

bool layoutHolds(QLayout* layout, const QWidget* w)
{
  for (int i = 0; i < layout->count(); ++i) {
    QLayoutItem* item = layout->itemAt(i);
    if (item->widget() == w || (item->layout() != nullptr && layoutHolds(item->layout(), w))) {
      return true;
    }
  }
  return false;
}

QLabel* pageLabel(QWidget* page, std::initializer_list<QLatin1String> suffixes)
{
  for (QLabel* label : page->findChildren<QLabel*>()) {
    for (const QLatin1String& suffix : suffixes) {
      if (label->objectName().endsWith(suffix)) {
        return label;
      }
    }
  }
  return nullptr;
}

// puts the page's title and subtitle in one header, so the gap between them
// no longer depends on the spacing between the cards; returns the layout the
// header sits in, or nothing when the page has no such pair
QBoxLayout* makeHeader(QWidget* page)
{
  QLabel* title    = pageLabel(page, {QLatin1String("PageTitle")});
  QLabel* subtitle = pageLabel(page, {QLatin1String("PageSubtitle"), QLatin1String("PageDescription")});
  if (title == nullptr || subtitle == nullptr) {
    return nullptr;
  }

  QList<QBoxLayout*> layouts = page->findChildren<QBoxLayout*>();
  if (auto* own = qobject_cast<QBoxLayout*>(page->layout())) {
    layouts.prepend(own);
  }
  for (QBoxLayout* layout : layouts) {
    int first = -1, last = -1;
    for (int i = 0; i < layout->count(); ++i) {
      QLayoutItem* item = layout->itemAt(i);
      auto holds = [item](const QWidget* w) {
        return item->widget() == w ||
               (item->layout() != nullptr && layoutHolds(item->layout(), w));
      };
      if (holds(title)) {
        first = i;
      } else if (first >= 0 && holds(subtitle)) {
        last = i;
        break;
      }
    }
    if (first < 0 || last < 0) {
      continue;
    }

    auto* header = new QWidget;
    header->setObjectName(QStringLiteral("fluentPageHeader"));
    auto* headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(HeaderSpacing);
    for (int i = first; i <= last; ++i) {
      QLayoutItem* item = layout->takeAt(first);
      if (QWidget* w = item->widget()) {
        headerLayout->addWidget(w);
        delete item;
      } else if (QLayout* inner = item->layout()) {
        inner->setParent(nullptr);
        headerLayout->addLayout(inner);
      } else {
        delete item;
      }
    }
    layout->insertWidget(first, header);
    return layout;
  }
  return nullptr;
}

// the same gap between all cards, however a page nests them; returns whether
// the layout holds a card
bool spaceCards(QLayout* layout)
{
  bool holds = false;
  for (int i = 0; i < layout->count(); ++i) {
    QLayoutItem* item = layout->itemAt(i);
    QLayout* inner    = item->layout();
    if (QWidget* w = item->widget()) {
      if (asCard(w) != nullptr) {
        holds = true;
        continue;
      }
      if (auto* scroll = qobject_cast<QScrollArea*>(w)) {
        inner = scroll->widget() != nullptr ? scroll->widget()->layout() : nullptr;
      } else if (qobject_cast<QSplitter*>(w) == nullptr) {
        inner = w->layout();
      }
    }
    if (inner != nullptr && spaceCards(inner)) {
      // a scroll area below the header keeps the page margin on its right,
      // where the cards of the pages that scroll whole end
      const bool scrolls = qobject_cast<QScrollArea*>(item->widget()) != nullptr;
      inner->setContentsMargins(0, 0, scrolls ? PageMargin : 0, 0);
      holds = true;
    }
  }
  if (holds) {
    if (auto* grid = qobject_cast<QGridLayout*>(layout)) {
      grid->setHorizontalSpacing(CardGap);
      grid->setVerticalSpacing(CardGap);
    } else {
      layout->setSpacing(CardGap);
    }
  }
  return holds;
}

bool isSettingRow(const QWidget* w)
{
  return w != nullptr && w->objectName() == QLatin1String("fluentSettingRow");
}

// the same space between rows however a page laid them out: a row's height is
// one value per kind of row, and the gap is part of it
void spaceRows(QWidget* page)
{
  const auto countRows = [](QLayout* layout) {
    int rows = 0;
    for (int i = 0; i < layout->count(); ++i) {
      rows += isSettingRow(layout->itemAt(i)->widget()) ? 1 : 0;
    }
    return rows;
  };

  for (QLayout* layout : page->findChildren<QLayout*>()) {
    if (countRows(layout) < 2) {
      continue;
    }
    if (auto* grid = qobject_cast<QGridLayout*>(layout)) {
      grid->setVerticalSpacing(CardSpacing);
    } else if (auto* form = qobject_cast<QFormLayout*>(layout)) {
      form->setVerticalSpacing(CardSpacing);
    } else {
      layout->setSpacing(CardSpacing);
    }
  }
}

void addSideMargins(QLayout* layout, int side)
{
  QMargins margins = layout->contentsMargins();
  margins.setLeft(margins.left() + side);
  margins.setRight(margins.right() + side);
  layout->setContentsMargins(margins);
}

void insetCardContent(QLayout* layout);

// a row keeps a small inset for its hover, so its text and controls start and
// end RowInset inside the card; the buttons, fields and lists that aren't in a
// row start and end there too
void insetBoxContent(QBoxLayout* box)
{
  const bool horizontal = box->direction() == QBoxLayout::LeftToRight ||
                          box->direction() == QBoxLayout::RightToLeft;

  bool columns = false, onlyLabels = true, onlyButtons = true;
  int buttons = 0;
  for (int i = 0; i < box->count(); ++i) {
    QLayoutItem* item = box->itemAt(i);
    if (item->spacerItem() != nullptr) {
      continue;
    }
    QWidget* w = item->widget();
    columns    = columns || item->layout() != nullptr || (w != nullptr && w->layout() != nullptr);
    onlyLabels = onlyLabels && qobject_cast<QLabel*>(w) != nullptr;
    onlyButtons = onlyButtons && qobject_cast<QAbstractButton*>(w) != nullptr;
    buttons += qobject_cast<QAbstractButton*>(w) != nullptr ? 1 : 0;
  }

  if (horizontal && !columns) {
    // one line of controls moves as a whole; a heading already starts at the
    // text's edge
    if (!onlyLabels) {
      addSideMargins(box, RowInset);
    }
    if (onlyButtons && buttons >= 2 && !box->property("fluentKeepSpacing").toBool()) {
      box->setSpacing(ButtonGap);
    }
    return;
  }

  for (int i = 0; i < box->count(); ++i) {
    QLayoutItem* item = box->itemAt(i);
    if (item->layout() != nullptr) {
      insetCardContent(item->layout());
      continue;
    }
    QWidget* w = item->widget();
    if (w == nullptr || isSettingRow(w) || qobject_cast<QLabel*>(w) != nullptr) {
      continue;
    }
    if (w->layout() != nullptr) {
      insetCardContent(w->layout());
      continue;
    }
    if (horizontal) {
      continue;
    }

    const int stretch = box->stretch(i);
    delete box->takeAt(i);
    auto* inset = new QHBoxLayout;
    inset->setContentsMargins(RowInset, 0, RowInset, 0);
    inset->setSpacing(0);
    inset->addWidget(w);
    box->insertLayout(i, inset, stretch);
  }
}

void insetCardContent(QLayout* layout)
{
  if (auto* box = qobject_cast<QBoxLayout*>(layout)) {
    insetBoxContent(box);
  } else if (auto* grid = qobject_cast<QGridLayout*>(layout)) {
    // a grid of rows has its inset already; a bare control gets one of its
    // own, and a heading that was moved into the grid stays where it is
    std::vector<QWidget*> controls;
    for (int i = 0; i < grid->count(); ++i) {
      QWidget* w = grid->itemAt(i)->widget();
      if (isSettingRow(w)) {
        return;
      }
      if (w != nullptr && qobject_cast<QLabel*>(w) == nullptr) {
        controls.push_back(w);
      }
    }
    for (QWidget* w : controls) {
      int row, column, rowSpan, columnSpan;
      grid->getItemPosition(grid->indexOf(w), &row, &column, &rowSpan, &columnSpan);
      grid->removeWidget(w);
      auto* inset = new QHBoxLayout;
      inset->setContentsMargins(RowInset, 0, RowInset, 0);
      inset->setSpacing(0);
      inset->addWidget(w);
      grid->addLayout(inset, row, column, rowSpan, columnSpan);
    }
  }
}
}  // namespace

namespace FluentSettings
{

void normalizePage(QWidget* page)
{
  if (page == nullptr || page->property("fluentNormalized").toBool()) {
    return;
  }
  page->setProperty("fluentNormalized", true);

  // a label's default indent depends on its font: titles and the text under
  // them started a few pixels apart
  for (QLabel* label : page->findChildren<QLabel*>()) {
    label->setIndent(0);
  }

  QBoxLayout* content = makeHeader(page);
  if (content == nullptr) {
    return;
  }

  // the header's layout alone keeps the page margin; the layouts and scroll
  // areas holding it add none
  content->setContentsMargins(PageMargin, PageMargin, PageMargin, PageMargin);
  QWidget* holder = content->parentWidget();
  for (QWidget* w = holder; w != nullptr && w != page->parentWidget(); w = w->parentWidget()) {
    if (w != holder && w->layout() != nullptr) {
      w->layout()->setContentsMargins(0, 0, 0, 0);
    }
    if (w == page) {
      break;
    }
  }
  spaceCards(content);
  // the header keeps the cards' gap below it
  content->setSpacing(CardGap);

  // and the same inner margins in every card; cards inside cards keep theirs
  for (QGroupBox* group : page->findChildren<QGroupBox*>()) {
    bool nested = false;
    for (QWidget* w = group->parentWidget(); w != nullptr && w != page; w = w->parentWidget()) {
      if (asCard(w) != nullptr) {
        nested = true;
        break;
      }
    }
    if (nested || group->layout() == nullptr) {
      continue;
    }
    group->layout()->setContentsMargins(CardMargin, CardMargin, CardMargin, CardMargin);
    if (qobject_cast<QBoxLayout*>(group->layout()) != nullptr) {
      group->layout()->setSpacing(CardSpacing);
    }
  }

  // headings and notes start where the rows' titles do: a row keeps a small
  // inset for its hover
  for (QWidget* card : page->findChildren<QWidget*>()) {
    if (asCard(card) == nullptr) {
      continue;
    }
    for (QLabel* label : card->findChildren<QLabel*>()) {
      bool inRow = false;
      for (QWidget* w = label->parentWidget(); w != nullptr && w != card;
           w = w->parentWidget()) {
        inRow = inRow || w->objectName() == QLatin1String("fluentSettingRow");
      }
      if (inRow || label->objectName().endsWith(QLatin1String("Icon"))) {
        continue;
      }
      QMargins margins = label->contentsMargins();
      margins.setLeft(std::max(margins.left(), RowInset));
      label->setContentsMargins(margins);
    }
  }

  spaceRows(page);

  // the top-level cards only: a card inside a card is reached from it
  for (QWidget* card : page->findChildren<QWidget*>()) {
    if (asCard(card) == nullptr || card->layout() == nullptr) {
      continue;
    }
    bool nested = false;
    for (QWidget* w = card->parentWidget(); w != nullptr && w != page; w = w->parentWidget()) {
      nested = nested || asCard(w) != nullptr;
    }
    if (!nested) {
      insetCardContent(card->layout());
    }
  }

  // a spin box shares the column of the combo boxes
  for (QAbstractSpinBox* spin : page->findChildren<QAbstractSpinBox*>()) {
    if (isSettingRow(spin->parentWidget())) {
      spin->setFixedWidth(ControlWidth);
    }
  }
}

}  // namespace FluentSettings

namespace FluentSettings
{

void scrollAtEdge(QWidget* page, int gap)
{
  if (page == nullptr) {
    return;
  }
  for (QScrollArea* scroll : page->findChildren<QScrollArea*>()) {
    // only the page's own scroll areas, not ones inside its cards
    bool nested = false;
    for (QWidget* w = scroll->parentWidget(); w != nullptr && w != page;
         w = w->parentWidget()) {
      if (qobject_cast<QScrollArea*>(w) != nullptr) {
        nested = true;
        break;
      }
    }
    QWidget* content = scroll->widget();
    if (nested || content == nullptr || content->layout() == nullptr ||
        content->property("fluentEdgeGap").toBool()) {
      continue;
    }
    QMargins margins = content->layout()->contentsMargins();
    margins.setRight(margins.right() + gap);
    content->layout()->setContentsMargins(margins);
    content->setProperty("fluentEdgeGap", true);

    // the bar takes its width from the gap: the cards and their switches end at
    // one place on a page with a bar and on one without
    QScrollBar* bar = scroll->verticalScrollBar();
    const auto fit  = [content, bar, margins](int, int maximum) {
      QMargins now = margins;
      if (maximum > 0) {
        now.setRight(qMax(0, margins.right() - bar->sizeHint().width()));
      }
      content->layout()->setContentsMargins(now);
    };
    QObject::connect(bar, &QScrollBar::rangeChanged, content, fit);
    fit(bar->minimum(), bar->maximum());

    // and the layouts holding the scroll area leave no gap of their own
    for (QWidget* w = scroll->parentWidget(); w != nullptr; w = w->parentWidget()) {
      if (QLayout* holder = w->layout()) {
        QMargins outer = holder->contentsMargins();
        outer.setRight(0);
        holder->setContentsMargins(outer);
      }
      if (w == page) {
        break;
      }
    }
  }
}

void wrapInScrollArea(QWidget* page)
{
  if (page != nullptr) {
    ensureScrolling(page);
  }
}

}  // namespace FluentSettings
