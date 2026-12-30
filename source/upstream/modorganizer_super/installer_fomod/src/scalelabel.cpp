#include "scalelabel.h"
#include "fomodimages.h"
#include <QFileInfo>
#include <QImageReader>
#include <QResizeEvent>

static bool isResourceMovie(const QString& path)
{
  for (QByteArray format : QMovie::supportedFormats()) {
    QString fileExtension = "." + QString::fromUtf8(format);
    if (path.endsWith(fileExtension, Qt::CaseInsensitive)) {
      return true;
    }
  }

  return false;
}

ScaleLabel::ScaleLabel(QWidget* parent) : QLabel(parent) {}

void ScaleLabel::setScalableResource(const QString& path)
{
  if (auto m = movie()) {
    setMovie(nullptr);
    delete m;
    m_OriginalMovieSize = QSize();
  }
  if (!pixmap().isNull()) {
    setPixmap(QPixmap());
    m_UnscaledImage = QImage();
  }

  if (path.isEmpty()) {
    return;
  }

  if (isResourceMovie(path)) {
    setScalableMovie(path);
  } else {
    setScalableImage(path);
  }
}

void ScaleLabel::setScalableMovie(const QString& path)
{
  QImageReader reader(path);
  if (FomodImages::prepareReader(reader).isEmpty()) {
    return;
  }
  QMovie* m = new QMovie(path, reader.format());
  if (!m->isValid()) {
    qWarning(">%s< is an invalid movie. Reason: %s", qUtf8Printable(path),
             m->lastErrorString().toStdString().c_str());
    delete m;
    return;
  }

  m->setParent(this);
  setMovie(m);
  m->start();
  m->stop();
  m_OriginalMovieSize = m->currentImage().size();

  m->setScaledSize(m_OriginalMovieSize.scaled(size(), Qt::KeepAspectRatio));
  m->start();
}

void ScaleLabel::setScalableImage(const QString& path)
{
  // MO2 Revamped: each hover and focus showed the picture again, read whole
  // from the disk each time. This label keeps the ones it read (by path, date
  // and size, as another mod's FOMOD can use the same temporary path), read at
  // most 2048 px wide or high, up to about 96 MB
  const QFileInfo info(path);
  const QString key = path + QLatin1Char('|') +
                      QString::number(info.lastModified().toMSecsSinceEpoch()) +
                      QLatin1Char('|') + QString::number(info.size());
  QImage image;
  if (const QImage* cached = m_Cache.object(key)) {
    image = *cached;
  } else {
    QImageReader reader(path);
    const QSize size = FomodImages::prepareReader(reader);
    if (size.isEmpty()) {
      return;
    }
    reader.setAutoTransform(true);
    if (qMax(size.width(), size.height()) > 2048) {
      reader.setScaledSize(size.scaled(2048, 2048, Qt::KeepAspectRatio));
    }
    image = reader.read();
    if (!image.isNull()) {
      m_Cache.insert(key, new QImage(image),
                     static_cast<qsizetype>(qMax<qint64>(1, image.sizeInBytes() / 1024)));
    }
  }
  if (image.isNull()) {
    qWarning(">%s< is a null image", qUtf8Printable(path));
  } else {
    m_UnscaledImage = image;
    setPixmap(QPixmap::fromImage(image).scaled(size(), Qt::KeepAspectRatio,
                                                Qt::SmoothTransformation));
  }
}

void ScaleLabel::resizeEvent(QResizeEvent* event)
{
  if (auto m = movie()) {
    m->stop();
    m->setScaledSize(m_OriginalMovieSize.scaled(event->size(), Qt::KeepAspectRatio));
    m->start();
  }
  auto p = pixmap();
  if (!p.isNull()) {
    setPixmap(
        QPixmap::fromImage(m_UnscaledImage)
            .scaled(event->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
  }
}
