#pragma once

#include "../../installer_fomod_csharp/src/fomodlimits.h"
#include <utility.h>
#include <QFileInfo>
#include <QImageReader>

namespace FomodImages
{
// Check the compressed file before asking Qt for its header, and the original
// dimensions before decoding (including when Qt will scale the result).
inline QSize prepareReader(QImageReader& reader)
{
  const QFileInfo file(reader.fileName());
  if (!file.isFile() || file.size() <= 0 ||
      quint64(file.size()) > FomodLimits::imageBytes ||
      !MOBase::restrictImageReader(reader)) {
    return {};
  }
  const QSize size = reader.size();
  return FomodLimits::validImageSize(size) ? size : QSize();
}
}  // namespace FomodImages
