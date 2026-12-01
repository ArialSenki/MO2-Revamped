#include "texteditor.h"
#include "fluenticons.h"
#include "utility.h"
#include <QDir>
#include <QSaveFile>
#include <QSplitter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <log.h>
#include <report.h>

using namespace MOBase;

TextEditor::TextEditor(QWidget* parent)
    : QPlainTextEdit(parent), m_toolbar(nullptr), m_lineNumbers(nullptr),
      m_highlighter(nullptr), m_needsBOM(false), m_dirty(false), m_loading(false)
{
  m_toolbar     = new TextEditorToolbar(*this);
  m_lineNumbers = new TextEditorLineNumbers(*this);
  m_highlighter = new TextEditorHighlighter(document());

  setDefaultStyle();
  wordWrap(true);

  emit modified(false);

  connect(document(), &QTextDocument::modificationChanged, [&](bool b) {
    onModified(b);
  });

  connect(this, &QPlainTextEdit::cursorPositionChanged, [&] {
    highlightCurrentLine();
  });
}

void TextEditor::setDefaultStyle()
{
  const auto font = QFontDatabase::systemFont(QFontDatabase::FixedFont);

  setFont(font);
  m_lineNumbers->setFont(font);

  QColor textColor(Qt::black);
  QColor altTextColor(Qt::darkGray);

  {
    auto w = std::make_unique<QWidget>();

    if (auto* s = style()) {
      s->polish(w.get());
    }

    textColor       = w->palette().color(QPalette::WindowText);
    altTextColor    = w->palette().color(QPalette::Disabled, QPalette::WindowText);
  }

  setTextColor(textColor);
  m_lineNumbers->setTextColor(altTextColor);

  // no colour of its own: the theme's field surface shows through, the
  // same one the Notes editor has
  setBackgroundColor(Qt::transparent);
  m_lineNumbers->setBackgroundColor(Qt::transparent);
  // the theme's rule for plain widgets would paint the window colour here
  m_lineNumbers->setStyleSheet(QStringLiteral("background: transparent;"));

  setHighlightBackgroundColor(Qt::transparent);
}

void TextEditor::clear()
{
  QScopedValueRollback loading(m_loading, true);

  m_filename.clear();
  m_encoding.clear();
  m_needsBOM = false;
  setPlainText("");
  dirty(false);
  document()->setModified(false);
  // MO2 Revamped: said here, as onModified() is silent while loading: after
  // changes were thrown away, Save stayed on for the next file
  emit modified(false);

  emit loaded("");
}

bool TextEditor::load(const QString& filename)
{
  clear();

  QScopedValueRollback loading(m_loading, true);

  m_filename = filename;

  const QString s = MOBase::readFileText(filename, &m_encoding);

  // from MO2 62ccbb1 (#2213): keep the byte order mark the file had when saving
  {
    QFile file(filename);
    if (file.open(QIODevice::ReadOnly)) {
      const QByteArray head = file.read(3);
      m_needsBOM = head.startsWith("\xEF\xBB\xBF") || head.startsWith("\xFF\xFE") ||
                   head.startsWith("\xFE\xFF");
    }
  }

  setPlainText(s);
  document()->setModified(false);

  if (s.isEmpty()) {
    // the modificationChanged even is not fired by the setModified() call
    // above when the text being set is empty
    onModified(false);
  }

  emit loaded(m_filename);

  return true;
}

bool TextEditor::save()
{
  if (m_filename.isEmpty()) {
    return false;
  }

  // the encoding is empty when the file couldn't be read
  auto codec = QStringConverter::encodingForName(m_encoding.toUtf8());
  if (!codec.has_value()) {
    MOBase::reportError(
        tr("Could not save \"%1\": the file could not be read when it was opened.")
            .arg(m_filename));
    return false;
  }

  QSaveFile file(m_filename);
  // a folder that takes no new files (the file itself is writable) is still
  // written in place, as before
  file.setDirectWriteFallback(true);
  QStringConverter::Flags flags = QStringConverter::Flag::Default;
  if (m_needsBOM) {
    flags |= QStringConverter::Flag::WriteBom;
  }
  QStringEncoder encoder(codec.value(), flags);

  // MO2 Revamped: not toPlainText(), which writes every no-break space of the
  // file back as an ordinary one
  QString data = document()->toRawText();
  data.replace(QChar::ParagraphSeparator, u'\n');
  data.replace(QChar::LineSeparator, u'\n');
  data.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
  const QByteArray bytes = encoder.encode(data);

  // MO2 Revamped: written beside it and swapped in at the end; a failed write
  // (disk full, a scanner holding it) left the file emptied
  const bool saved = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() &&
                     file.commit();

  if (!saved) {
    MOBase::reportError(tr("Could not save \"%1\": %2").arg(m_filename, file.errorString()));
    return false;
  }

  document()->setModified(false);

  return true;
}

const QString& TextEditor::filename() const
{
  return m_filename;
}

void TextEditor::wordWrap(bool b)
{
  if (b) {
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
  } else {
    setLineWrapMode(QPlainTextEdit::NoWrap);
  }

  emit wordWrapChanged(b);
}

void TextEditor::toggleWordWrap()
{
  wordWrap(!wordWrap());
}

bool TextEditor::wordWrap() const
{
  return (lineWrapMode() == QPlainTextEdit::WidgetWidth);
}

void TextEditor::dirty(bool b)
{
  m_dirty = b;
}

bool TextEditor::dirty() const
{
  return m_dirty;
}

QColor TextEditor::backgroundColor() const
{
  return m_highlighter->backgroundColor();
}

void TextEditor::setBackgroundColor(const QColor& c)
{
  if (m_highlighter->backgroundColor() == c) {
    return;
  }

  m_highlighter->setBackgroundColor(c);

  setStyleSheet(QString("QPlainTextEdit{ background-color: rgba(%1, %2, %3, %4); }")
                    .arg(c.redF() * 255)
                    .arg(c.greenF() * 255)
                    .arg(c.blueF() * 255)
                    .arg(c.alphaF()));
}

QColor TextEditor::textColor() const
{
  return m_highlighter->textColor();
}

void TextEditor::setTextColor(const QColor& c)
{
  m_highlighter->setTextColor(c);
}

QColor TextEditor::highlightBackgroundColor() const
{
  return m_highlightBackground;
}

void TextEditor::setHighlightBackgroundColor(const QColor& c)
{
  m_highlightBackground = c;
  update();
}

void TextEditor::explore()
{
  if (m_filename.isEmpty()) {
    return;
  }

  shell::Explore(m_filename);
}

void TextEditor::onModified(bool b)
{
  if (m_loading) {
    return;
  }

  dirty(b);
  emit modified(b);
}

void TextEditor::setupToolbar()
{
  auto* widget = wrapEditWidget();
  if (!widget) {
    return;
  }

  auto* layout = new QVBoxLayout(widget);

  // adding toolbar and edit
  layout->addWidget(m_toolbar);
  layout->addWidget(this);

  // make the edit stretch
  layout->setStretch(0, 0);
  layout->setStretch(1, 1);

  // visuals
  layout->setContentsMargins(0, 0, 0, 0);
  widget->show();
}

QWidget* TextEditor::wrapEditWidget()
{
  auto widget = std::make_unique<QWidget>();

  // wrapping the QPlainTextEdit into a new widget so the toolbar can be
  // displayed above it

  if (auto* parentLayout = parentWidget()->layout()) {
    // the edit's parent has a regular layout, replace the edit by the new
    // widget and delete the QLayoutItem that's returned as it's not needed
    delete parentLayout->replaceWidget(this, widget.get());

  } else if (auto* splitter = qobject_cast<QSplitter*>(parentWidget())) {
    // the edit's parent is a QSplitter, which doesn't have a layout; replace
    // the edit by using its index in the splitter
    auto index = splitter->indexOf(this);

    if (index == -1) {
      log::error("TextEditor: cannot wrap edit widget to display a toolbar, "
                 "parent is a splitter, but widget isn't in it");

      return nullptr;
    }

    splitter->replaceWidget(index, widget.get());

  } else {
    // unknown parent
    log::error("TextEditor: cannot wrap edit widget to display a toolbar, "
               "no parent or parent has no layout");

    return nullptr;
  }

  return widget.release();
}

void TextEditor::resizeEvent(QResizeEvent* e)
{
  QPlainTextEdit::resizeEvent(e);

  QRect cr = contentsRect();
  m_lineNumbers->setGeometry(
      QRect(cr.left(), cr.top(), m_lineNumbers->areaWidth(), cr.height()));
}

void TextEditor::paintLineNumbers(QPaintEvent* e, const QColor& textColor)
{
  QStyleOption opt;
  opt.initFrom(m_lineNumbers);

  QPainter painter(m_lineNumbers);

  QTextBlock block = firstVisibleBlock();
  int blockNumber  = block.blockNumber();
  int top    = (int)blockBoundingGeometry(block).translated(contentOffset()).top();
  int bottom = top + (int)blockBoundingRect(block).height();

  while (block.isValid() && top <= e->rect().bottom()) {
    if (block.isVisible() && bottom >= e->rect().top()) {
      QString number = QString::number(blockNumber + 1);
      painter.setPen(textColor);

      painter.drawText(0, top, m_lineNumbers->width() - 3, fontMetrics().height(),
                       Qt::AlignRight, number);
    }

    block  = block.next();
    top    = bottom;
    bottom = top + (int)blockBoundingRect(block).height();
    ++blockNumber;
  }
}

void TextEditor::highlightCurrentLine()
{
  QList<QTextEdit::ExtraSelection> extraSelections;

  if (!isReadOnly()) {
    QTextEdit::ExtraSelection selection;

    QColor lineColor = QColor(Qt::yellow).lighter(160);

    selection.format.setBackground(m_highlightBackground);
    selection.format.setProperty(QTextFormat::FullWidthSelection, true);
    selection.cursor = textCursor();
    selection.cursor.clearSelection();
    extraSelections.append(selection);
  }

  setExtraSelections(extraSelections);
}

TextEditorHighlighter::TextEditorHighlighter(QTextDocument* doc)
    : QSyntaxHighlighter(doc), m_background(QColor("transparent")),
      m_text(QColor("black"))
{}

QColor TextEditorHighlighter::backgroundColor() const
{
  return m_background;
}

void TextEditorHighlighter::setBackgroundColor(const QColor& c)
{
  m_background = c;
  changed();
}

QColor TextEditorHighlighter::textColor() const
{
  return m_text;
}

void TextEditorHighlighter::setTextColor(const QColor& c)
{
  m_text = c;
  changed();
}

void TextEditorHighlighter::highlightBlock(const QString& s)
{
  QTextCharFormat f;
  f.setBackground(m_background);
  f.setForeground(m_text);

  setFormat(0, s.size(), f);
}

void TextEditorHighlighter::changed()
{
  rehighlight();
}

TextEditorLineNumbers::TextEditorLineNumbers(TextEditor& editor)
    : QFrame(&editor), m_editor(editor)
{
  setFont(editor.font());

  connect(&m_editor, &QPlainTextEdit::blockCountChanged, [&] {
    updateAreaWidth();
  });
  connect(&m_editor, &QPlainTextEdit::updateRequest, [&](auto&& rect, int dy) {
    updateArea(rect, dy);
  });

  updateAreaWidth();
}

QSize TextEditorLineNumbers::sizeHint() const
{
  return QSize(areaWidth(), 0);
}

int TextEditorLineNumbers::areaWidth() const
{
  int digits = 1;
  int max    = std::max(1, m_editor.blockCount());

  while (max >= 10) {
    max /= 10;
    ++digits;
  }

  digits = std::max(3, digits);

  int space = 3 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits + 3;

  return space;
}

QColor TextEditorLineNumbers::textColor() const
{
  return m_text;
}

void TextEditorLineNumbers::setTextColor(const QColor& c)
{
  m_text = c;
  m_editor.update();
}

QColor TextEditorLineNumbers::backgroundColor() const
{
  return m_background;
}

void TextEditorLineNumbers::setBackgroundColor(const QColor& c)
{
  m_background = c;
  m_editor.update();
}

void TextEditorLineNumbers::paintEvent(QPaintEvent* e)
{
  QPainter painter(this);
  painter.fillRect(e->rect(), m_background);

  QFrame::paintEvent(e);
  m_editor.paintLineNumbers(e, m_text);
}

void TextEditorLineNumbers::updateAreaWidth()
{
  m_editor.setViewportMargins(areaWidth(), 0, 0, 0);
}

void TextEditorLineNumbers::updateArea(const QRect& rect, int dy)
{
  if (dy) {
    scroll(0, dy);
  } else {
    update(0, rect.y(), width(), rect.height());
  }

  if (rect.contains(m_editor.viewport()->rect())) {
    updateAreaWidth();
  }
}

TextEditorToolbar::TextEditorToolbar(TextEditor& editor)
    : m_editor(editor), m_save(nullptr), m_wordWrap(nullptr), m_explore(nullptr),
      m_path(nullptr)
{
  m_save = new QAction(FluentIcons::icon(":/MO/gui/save"), QObject::tr("&Save"), &editor);

  m_save->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  m_save->setShortcut(Qt::CTRL + Qt::Key_S);
  m_editor.addAction(m_save);

  m_wordWrap =
      new QAction(FluentIcons::icon(":/MO/gui/word-wrap"), QObject::tr("&Word wrap"), &editor);

  m_wordWrap->setCheckable(true);

  m_explore = new QAction(QObject::tr("&Open in Explorer"), &editor);

  m_path = new QLineEdit;
  m_path->setReadOnly(true);

  QObject::connect(m_save, &QAction::triggered, [&] {
    m_editor.save();
  });
  QObject::connect(m_wordWrap, &QAction::triggered, [&] {
    m_editor.toggleWordWrap();
  });
  QObject::connect(m_explore, &QAction::triggered, [&] {
    m_editor.explore();
  });

  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setAlignment(Qt::AlignLeft);

  auto* b = new QToolButton;
  b->setDefaultAction(m_save);
  layout->addWidget(b);

  b = new QToolButton;
  b->setDefaultAction(m_wordWrap);
  layout->addWidget(b);

  b = new QToolButton;
  b->setDefaultAction(m_explore);
  layout->addWidget(b);

  layout->addWidget(m_path);

  QObject::connect(&m_editor, &TextEditor::modified, [&](bool b) {
    onTextModified(b);
  });
  QObject::connect(&m_editor, &TextEditor::wordWrapChanged, [&](bool b) {
    onWordWrap(b);
  });
  QObject::connect(&m_editor, &TextEditor::loaded, [&](QString f) {
    onLoaded(f);
  });
}

void TextEditorToolbar::onTextModified(bool b)
{
  m_save->setEnabled(b);
}

void TextEditorToolbar::onWordWrap(bool b)
{
  m_wordWrap->setChecked(b);
}

void TextEditorToolbar::onLoaded(const QString& path)
{
  const auto hasDoc = !path.isEmpty();

  m_explore->setEnabled(hasDoc);
  m_wordWrap->setEnabled(hasDoc);
  m_path->setEnabled(hasDoc);
  m_path->setText(QDir::toNativeSeparators(path));
  m_path->setCursorPosition(0);
}

void HTMLEditor::focusOutEvent(QFocusEvent* e)
{
  if (document() && document()->isModified()) {
    emit editingFinished();
  }

  QTextEdit::focusOutEvent(e);
}

namespace
{

bool isOfflineResource(const QUrl& url)
{
  const QString scheme = url.scheme().toLower();
  return scheme == "data" || scheme == "qrc";
}

// an empty answer, not a null one: QTextDocument would then read the file
// itself
class OfflineTextDocument : public QTextDocument
{
public:
  using QTextDocument::QTextDocument;

protected:
  QVariant loadResource(int type, const QUrl& name) override
  {
    if (isOfflineResource(name)) {
      return QTextDocument::loadResource(type, name);
    }
    return QByteArray();
  }
};

template <class Format>
bool dropBackgroundImage(Format& format)
{
  if (!format.hasProperty(QTextFormat::BackgroundImageUrl)) {
    return false;
  }
  format.clearProperty(QTextFormat::BackgroundImageUrl);
  return true;
}

void dropFrameImages(QTextFrame* frame)
{
  QTextFrameFormat format = frame->frameFormat();
  if (dropBackgroundImage(format)) {
    frame->setFrameFormat(format);
  }
  if (auto* table = qobject_cast<QTextTable*>(frame)) {
    for (int row = 0; row < table->rows(); ++row) {
      for (int column = 0; column < table->columns(); ++column) {
        QTextTableCell cell       = table->cellAt(row, column);
        QTextCharFormat cellFormat = cell.format();
        if (dropBackgroundImage(cellFormat)) {
          cell.setFormat(cellFormat);
        }
      }
    }
  }
  for (QTextFrame* child : frame->childFrames()) {
    dropFrameImages(child);
  }
}

}  // namespace

QVariant HTMLEditor::loadResource(int type, const QUrl& name)
{
  if (isOfflineResource(name)) {
    return QTextEdit::loadResource(type, name);
  }
  return QByteArray();
}

QString htmlToPlainText(const QString& html)
{
  OfflineTextDocument document;
  document.setHtml(html);
  return document.toPlainText();
}

QString offlineNotesHtml(const QString& notes)
{
  if (!Qt::mightBeRichText(notes)) {
    return notes.toHtmlEscaped();
  }

  OfflineTextDocument document;
  document.setHtml(notes);

  // images and background images out; what Qt itself takes for one is what
  // goes, whatever the markup looked like. An image from data: or qrc: (a
  // pasted screenshot) stays. Everything is found first and changed after:
  // setCharFormat() can merge the fragment being looked at into its neighbour,
  // which the fragment iterator doesn't survive
  struct Range
  {
    int position;
    int length;
    QTextCharFormat format;
  };
  QList<Range> recoloured;
  QList<QPair<int, QTextBlockFormat>> blocks;
  QList<QPair<int, int>> images;
  for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
    QTextBlockFormat blockFormat = block.blockFormat();
    if (dropBackgroundImage(blockFormat)) {
      blocks.append({block.position(), blockFormat});  // cov-exclude: kept as a guard; Qt's HTML reader gives no paragraph a background image (CSS and attributes tried)
    }
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const QTextFragment fragment = it.fragment();
      if (!fragment.isValid()) {
        continue;  // cov-exclude: an iterator that isn't at its block's end has a fragment
      }
      QTextCharFormat charFormat = fragment.charFormat();
      if (charFormat.isImageFormat()) {
        if (!isOfflineResource(QUrl(charFormat.toImageFormat().name()))) {
          images.append({fragment.position(), fragment.length()});
        }
      } else if (dropBackgroundImage(charFormat)) {
        recoloured.append({fragment.position(), fragment.length(), charFormat});
      }
    }
  }
  for (const Range& range : recoloured) {
    QTextCursor cursor(&document);
    cursor.setPosition(range.position);
    cursor.setPosition(range.position + range.length, QTextCursor::KeepAnchor);
    cursor.setCharFormat(range.format);
  }
  for (const auto& [position, format] : blocks) {
    // cov-exclude-begin: the list stays empty, see where it is filled
    QTextCursor cursor(&document);
    cursor.setPosition(position);
    cursor.setBlockFormat(format);
  }
  // cov-exclude-end
  for (auto image = images.crbegin(); image != images.crend(); ++image) {
    QTextCursor cursor(&document);
    cursor.setPosition(image->first);
    cursor.setPosition(image->first + image->second, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
  }
  dropFrameImages(document.rootFrame());

  return document.toHtml();
}
