/*
Copyright (C) 2014 Sebastian Herbord. All rights reserved.

This file is part of Base Preview plugin for MO

Base Preview plugin is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Base Preview plugin is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Base Preview plugin.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "previewbase.h"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QBuffer>
#include <QFontDatabase>
#include <QLabel>
#include <QMovie>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QtPlugin>
#include <utility.h>

using namespace MOBase;

namespace
{

// MO2 Revamped: the start of a file cut where a character ends, so it decodes
// as the rest of the file would: a cut inside a UTF-8 character made the whole
// start read as the system code page (Cyrillic or CJK logs garbled), and an odd
// length made UTF-16 text read as UTF-8 with a NUL between letters. At the last
// line break when there is one
void cutAtCharacter(QByteArray& bytes)
{
  if (bytes.isEmpty()) {
    return;
  }
  const bool utf16 = bytes.startsWith("\xFF\xFE") || bytes.startsWith("\xFE\xFF") ||
                     bytes.at(0) == '\0' || (bytes.size() > 1 && bytes.at(1) == '\0');
  const qsizetype line = bytes.lastIndexOf('\n');
  qsizetype length     = line > 0 ? line + 1 : bytes.size();
  if (utf16) {
    // a line break is 0A 00 (little endian) or 00 0A (big endian): its second
    // byte stays
    length += length % 2;
    bytes.truncate(qMin(length, bytes.size() - bytes.size() % 2));
    return;
  }
  bytes.truncate(length);
  if (line > 0) {
    return;
  }
  // no line break: an unfinished UTF-8 sequence at the end goes
  qsizetype lead = bytes.size() - 1;
  while (lead > 0 && bytes.size() - lead < 4 && (uchar(bytes.at(lead)) & 0xC0) == 0x80) {
    --lead;
  }
  const uchar first = uchar(bytes.at(lead));
  const int needed  = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1;
  if (bytes.size() - lead < needed) {
    bytes.truncate(lead);
  }
}

// MO2 Revamped: a mod's picture is read only as the format its extension
// names. Qt otherwise looked at the content: an SVG named .png reached the SVG
// reader, whose <image href="\\server\..."> made Windows send the password
// hash to that server. SVG (and PDF) aren't previewed at all, and no picture
// may take more than 128 MB to decode
constexpr int MaxDecodeMegabytes = 128;
bool isRefusedFormat(const QString& format)
{
  return format == u"svg" || format == u"svgz" || format == u"pdf";
}

// true when the data is a picture of the format its extension names
bool readsAsItsExtension(const QString& fileName, const QByteArray& fileData)
{
  const QByteArray format = QFileInfo(fileName).suffix().toLower().toLatin1();
  if (format.isEmpty() || isRefusedFormat(QString::fromLatin1(format))) {
    return false;
  }
  QBuffer buffer;
  QFile file(fileName);
  QIODevice* device = &file;
  if (!fileData.isNull()) {
    buffer.setData(fileData);
    device = &buffer;
  }
  if (!device->open(QIODevice::ReadOnly)) {
    return false;
  }
  QImageReader reader(device, format);
  reader.setAutoDetectImageFormat(false);
  reader.setDecideFormatFromContent(false);
  reader.setAllocationLimit(MaxDecodeMegabytes);
  if (!reader.canRead()) {
    return false;
  }
  // a frame QMovie (which has no allocation limit) would decode: its size
  // from the header, or (GIF reports none before decoding) the first frame
  // decoded under the limit; the later frames share its canvas
  const QSize size = reader.size();
  if (size.isValid()) {
    return qint64(size.width()) * size.height() * 4 <= qint64(MaxDecodeMegabytes) * 1024 * 1024;
  }
  return !reader.read().isNull();
}

QPixmap readPicture(const QString& fileName, const QByteArray& fileData)
{
  const QByteArray format = QFileInfo(fileName).suffix().toLower().toLatin1();
  QBuffer buffer;
  QFile file(fileName);
  QIODevice* device = &file;
  if (!fileData.isNull()) {
    buffer.setData(fileData);
    device = &buffer;
  }
  if (!device->open(QIODevice::ReadOnly)) {
    return {};
  }
  QImageReader reader(device, format);
  reader.setAutoDetectImageFormat(false);
  reader.setDecideFormatFromContent(false);
  reader.setAllocationLimit(MaxDecodeMegabytes);
  return QPixmap::fromImage(reader.read());
}

// MO2 Revamped: the picture scaled to fit the preview with its proportions,
// never above its own size, so a large picture never makes the window grow and
// a small one stays sharp. An animated GIF plays
class ImageView : public QWidget
{
public:
  ImageView(const QString& fileName, const QByteArray& fileData, QWidget* parent)
      : QWidget(parent)
  {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (!readsAsItsExtension(fileName, fileData)) {
      return;
    }
    // only these formats animate; checked above to be what the data is
    static const QStringList animated = {"gif", "webp", "mng", "apng"};
    const QString format = QFileInfo(fileName).suffix().toLower();
    if (animated.contains(format)) {
      if (!fileData.isNull()) {
        m_buffer.setData(fileData);
        m_buffer.open(QIODevice::ReadOnly);
        m_movie.setDevice(&m_buffer);
      } else {
        m_movie.setFileName(fileName);
      }
      m_movie.setFormat(format.toLatin1());
    }
    if (animated.contains(format) && m_movie.isValid() && m_movie.frameCount() > 1) {
      QObject::connect(&m_movie, &QMovie::frameChanged, this, [this] {
        m_picture = m_movie.currentPixmap();
        update();
        // MO2 Revamped: a frame may give no delay (0, or 10 ms): QMovie then
        // asks for the next one at once and keeps a processor core busy. Such
        // a frame stays on screen for 100 ms, as in web browsers
        if (m_movie.state() == QMovie::Running && m_movie.nextFrameDelay() <= 10) {
          m_movie.setPaused(true);
          QTimer::singleShot(100, this, [this] {
            m_movie.setPaused(false);
          });
        }
      });
      m_movie.start();
      m_picture = m_movie.currentPixmap();
    } else {
      m_picture = readPicture(fileName, fileData);
    }
  }

  QSize pictureSize() const { return m_picture.size(); }

  QSize sizeHint() const override
  {
    return (QSizeF(m_picture.size()) / devicePixelRatioF()).toSize().boundedTo(QSize(800, 600));
  }
  QSize minimumSizeHint() const override { return {64, 64}; }

protected:
  void paintEvent(QPaintEvent*) override
  {
    if (m_picture.isNull()) {
      return;
    }
    // at most one picture pixel per screen pixel, also with display scaling
    const QSize natural = (QSizeF(m_picture.size()) / devicePixelRatioF()).toSize();
    const QSize size = natural.scaled(rect().size(), Qt::KeepAspectRatio).boundedTo(natural);
    QRect target(QPoint(0, 0), size);
    target.moveCenter(rect().center());
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, size != natural);
    painter.drawPixmap(target, m_picture);
  }

private:
  QBuffer m_buffer;
  QMovie m_movie;
  QPixmap m_picture;
};

}  // namespace

PreviewBase::PreviewBase() : m_MOInfo(nullptr) {}

bool PreviewBase::init(IOrganizer* moInfo)
{
  m_MOInfo = moInfo;

  const QStringList& blacklist =
      m_MOInfo->pluginSetting(name(), "blacklisted_extensions")
          .toString()
          .toLower()
          .split(',');

  // set up image reader to be used for all image types qt (the current installation)
  // supports
  auto imageReader =
      std::bind(&PreviewBase::genImagePreview, this, std::placeholders::_1,
                std::placeholders::_2, std::placeholders::_3);

  foreach (const QByteArray& fileType, QImageReader::supportedImageFormats()) {
    auto strFileType = QString(fileType).toLower();

    // skip dds as that one is handled by the dds preview plugin.
    if (strFileType == "dds" || isRefusedFormat(strFileType) || blacklist.contains(strFileType))
      continue;

    m_PreviewGenerators[strFileType] = imageReader;
  }

  const QStringList supportedTextFormats = {"txt", "ini", "json", "log", "cfg", "psc"};

  auto textReader = std::bind(&PreviewBase::genTxtPreview, this, std::placeholders::_1,
                              std::placeholders::_2, std::placeholders::_3);

  foreach (const QString fileType, supportedTextFormats) {

    // skip blacklisted ones
    if (blacklist.contains(fileType))
      continue;

    m_PreviewGenerators[fileType] = textReader;
  }

  return true;
}

QString PreviewBase::name() const
{
  return "Preview Base";
}

QString PreviewBase::localizedName() const
{
  return tr("Preview Base");
}

QString PreviewBase::author() const
{
  return "Tannin";
}

QString PreviewBase::description() const
{
  return tr("Supports previewing various types of data files");
}

MOBase::VersionInfo PreviewBase::version() const
{
  return VersionInfo(1, 1, 0, VersionInfo::RELEASE_FINAL);
}

QList<MOBase::PluginSetting> PreviewBase::settings() const
{
  QList<PluginSetting> result;
  result.push_back(PluginSetting(
      "enabled",
      tr("Enable previewing of basic file types, such as images and text files."),
      QVariant(true)));
  result.push_back(
      PluginSetting("blacklisted_extensions",
                    tr("Specify a list of comma separated extensions (without \".\") "
                       "that should not be previewed by this plugin."),
                    QVariant("")));
  return result;
}

std::set<QString> PreviewBase::supportedExtensions() const
{
  std::set<QString> extensions;
  for (const auto& generator : m_PreviewGenerators) {
    extensions.insert(generator.first);
  }

  return extensions;
}

QWidget* PreviewBase::genFilePreview(const QString& fileName,
                                     const QSize& maxSize) const
{
  return genDataPreview(nullptr, fileName, maxSize);
}

QWidget* PreviewBase::genDataPreview(const QByteArray& fileData,
                                     const QString& fileName,
                                     const QSize& maxSize) const
{
  auto iter = m_PreviewGenerators.find(QFileInfo(fileName).suffix().toLower());
  if (iter != m_PreviewGenerators.end()) {
    return iter->second(fileName, maxSize, fileData);
  } else {
    return nullptr;
  }
}

QWidget* PreviewBase::genImagePreview(const QString& fileName, const QSize&,
                                      const QByteArray& fileData) const
{
  // MO2 Revamped: the picture fits the window (2.5.2 showed it at full size,
  // only capped to 80% of the screen's height), with its size below it
  auto* wrapper = new QWidget();
  auto* layout  = new QVBoxLayout(wrapper);
  layout->setContentsMargins(12, 12, 12, 8);
  layout->setSpacing(8);
  auto* view = new ImageView(fileName, fileData, wrapper);
  layout->addWidget(view, 1);
  auto* size = new QLabel(wrapper);
  size->setAlignment(Qt::AlignCenter);
  size->setText(view->pictureSize().isEmpty()
                    ? tr("This picture can't be read.")
                    : tr("%1 \xC3\x97 %2 pixels")  // "%1 × %2 pixels" in UTF-8
                          .arg(view->pictureSize().width())
                          .arg(view->pictureSize().height()));
  layout->addWidget(size);
  return wrapper;
}

QWidget* PreviewBase::genTxtPreview(const QString& fileName, const QSize&,
                                    const QByteArray& fileData) const
{
  // MO2 Revamped: plain text. 2.5.2's QTextEdit::setText read a file that
  // looked like HTML as HTML. Settings, logs and scripts in a fixed-width font
  // without wrapping, so their columns line up; a .txt wraps like prose
  auto* edit = new QPlainTextEdit();
  edit->setReadOnly(true);
  // only the start of a big file: a log of a few GB was read whole, decoded and
  // copied several times over (GBs of memory, the window frozen for minutes)
  constexpr qint64 limit = 8 * 1024 * 1024;
  QByteArray bytes;
  bool cut = false;
  if (!fileData.isNull()) {
    cut   = fileData.size() > limit;
    bytes = cut ? fileData.left(limit) : fileData;
  } else if (QFileInfo(fileName).size() > limit) {
    QFile file(fileName);
    if (file.open(QIODevice::ReadOnly)) {
      bytes = file.read(limit);
      cut   = true;
    }
  }
  if (cut) {
    cutAtCharacter(bytes);
  }
  QString text;
  if (cut) {
    text = MOBase::decodeTextData(bytes) + QStringLiteral("\n\n") +
           tr("Only the first %1 MB of this file are shown.").arg(limit / (1024 * 1024));
  } else {
    text = fileData.isNull() ? MOBase::readFileText(fileName)
                             : MOBase::decodeTextData(fileData);
  }
  edit->setPlainText(text);
  if (QFileInfo(fileName).suffix().compare("txt", Qt::CaseInsensitive) != 0) {
    // a rule of its own: the theme's font for text fields would win over setFont()
    edit->setStyleSheet(QStringLiteral("QPlainTextEdit { font-family: \"%1\"; }")
                            .arg(QFontDatabase::systemFont(QFontDatabase::FixedFont).family()));
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
  }
  return edit;
}

#if QT_VERSION < QT_VERSION_CHECK(5, 0, 0)
Q_EXPORT_PLUGIN2(previewBase, PreviewBase)
#endif
