#pragma once

#include "../../revamped/safeinput.h"

namespace NxmHandler {
// Routing needs only the game. The mod/file parser cannot parse collections.
inline QString gameForDownloadLink(const QString& text)
{
  if (!Revamped::downloadLink(text)) {
    return {};
  }
  return text.section(QLatin1Char('/'), 2, 2).toLower();
}
}  // namespace NxmHandler
