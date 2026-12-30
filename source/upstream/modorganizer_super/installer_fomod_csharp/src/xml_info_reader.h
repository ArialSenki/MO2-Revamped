#ifndef XML_INFO_READER_H
#define XML_INFO_READER_H

#include <QFile>
#include <QXmlStreamReader>

#include "fomodlimits.h"
#include "log.h"
#include "utility.h"

struct FomodInfoReader : QObject
{

  Q_OBJECT

public:
  struct XmlParseError : MOBase::Exception
  {
    XmlParseError(const QString& message) : MOBase::Exception(message) {}
  };

  template <class Fn>
  static auto readXml(QFile& file, Fn&& fn)
  {
    const auto data = FomodLimits::readBounded(file, FomodLimits::infoBytes);
    if (!data) {
      MOBase::log::error("Cannot read {} within the FOMOD metadata limit.",
                         file.fileName());
      throw XmlParseError(
          tr("Failed to parse %1. See console for details.").arg(file.fileName()));
    }

    // List of encodings to try:
    static const std::vector<QStringConverter::Encoding> encodings{
        QStringConverter::Utf16LE, QStringConverter::Utf16BE, QStringConverter::Utf8,
        QStringConverter::Latin1};

    try {
      QXmlStreamReader reader(*data);
      return fn(reader);
    } catch (const XmlParseError& e) {
      MOBase::log::warn(
          "The {} in this file is incorrectly encoded ({}). Applying heuristics...",
          file.fileName(), e.what());
    }

    // nmm's xml parser is less strict than the one from qt and allows files with
    // wrong encoding in the header. Being strict here would be bad user experience
    // this works around bad headers.
    const QByteArray headerlessData = FomodLimits::withoutXmlDeclaration(*data);

    // try parsing the file with several encodings to support broken files
    for (auto encoding : encodings) {
      MOBase::log::debug("Trying encoding {} for {}... ",
                         QStringConverter::nameForEncoding(encoding), file.fileName());
      try {
        QStringEncoder encoder(encoding);
        QXmlStreamReader reader(
            encoder.encode(QString("<?xml version=\"1.0\" encoding=\"%1\" ?>")
                               .arg(encoder.name())) +
            headerlessData);
        MOBase::log::debug("Interpreting {} as {}.", file.fileName(), encoder.name());
        return fn(reader);
      } catch (const XmlParseError& e) {
        MOBase::log::debug("Not {}: {}.", QStringConverter::nameForEncoding(encoding),
                           e.what());
      }
    }

    throw XmlParseError(
        tr("Failed to parse %1. See console for details.").arg(file.fileName()));
  }

  static std::tuple<QString, int, QString> parseInfo(QXmlStreamReader& reader)
  {
    std::tuple<QString, int, QString> info{"", -1, ""};
    while (!reader.atEnd()) {
      switch (reader.readNext()) {
      case QXmlStreamReader::StartElement: {
        if (reader.name().toString() == "Name") {
          std::get<0>(info) = reader.readElementText();
        } else if (reader.name().toString() == "Author") {
        } else if (reader.name().toString() == "Version") {
          std::get<2>(info) = reader.readElementText();
        } else if (reader.name().toString() == "Id") {
          std::get<1>(info) = reader.readElementText().toInt();
        } else if (reader.name().toString() == "Website") {
        }
      } break;
      default: {
      } break;
      }
    }
    if (reader.hasError()) {
      throw XmlParseError(
          QString("%1 in line %2").arg(reader.errorString()).arg(reader.lineNumber()));
    }
    return info;
  }
};

#endif
