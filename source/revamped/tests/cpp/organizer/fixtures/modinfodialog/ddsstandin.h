// MO2 Revamped: an image format "dds" for modinfodialog_test (not shipped), a static Qt
// plugin standing in for a DDS reader, which the Qt build of the tests has none of: a file
// that starts with "DDS " reads as an 8x8 picture, anything else fails. It also names an
// empty format, which the Images page leaves out.
#pragma once

#include <QImage>
#include <QImageIOPlugin>

class DdsStandInHandler : public QImageIOHandler
{
public:
  bool canRead() const override { return device()->peek(4) == "DDS "; }
  bool read(QImage* image) override
  {
    if (!canRead()) {
      return false;
    }
    device()->readAll();
    *image = QImage(8, 8, QImage::Format_RGB32);
    image->fill(Qt::green);
    return true;
  }
};

class DdsStandIn : public QImageIOPlugin
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID QImageIOHandlerFactoryInterface_iid FILE "ddsstandin.json")

public:
  Capabilities capabilities(QIODevice* device, const QByteArray& format) const override
  {
    if (format == "dds" || (format.isEmpty() && device == nullptr)) {
      return CanRead;
    }
    if (format.isEmpty() && device->peek(4) == "DDS ") {
      return CanRead;
    }
    return {};
  }
  QImageIOHandler* create(QIODevice* device, const QByteArray& format) const override
  {
    auto* handler = new DdsStandInHandler;
    handler->setDevice(device);
    handler->setFormat(format);
    return handler;
  }
};
