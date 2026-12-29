#pragma once

#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QString>

namespace mo2r::wine
{
// The system may have only Wine's alias for Segoe UI. Keep the Linux faces
// private to Qt. Load the whole set to avoid synthesizing bold or italic.
// Leave Qt's script fallback and MO2's explicit icon/monospace fonts intact.
inline QString loadInter(const QDir& app)
{
  const auto family = QStringLiteral("Inter");
  const auto dir = QDir(app.filePath(QStringLiteral("fonts/inter")));
  const auto regular = dir.filePath(QStringLiteral("Inter-Regular.ttf"));
  if (!QFileInfo::exists(regular)) return {};
  const int id = QFontDatabase::addApplicationFont(regular);
  if (id < 0 || !QFontDatabase::applicationFontFamilies(id).contains(family)) {
    if (id >= 0) QFontDatabase::removeApplicationFont(id);
    return {};
  }
  for (const auto* style : {"Medium", "SemiBold", "Bold", "Italic"}) {
    QFontDatabase::addApplicationFont(
        dir.filePath(QStringLiteral("Inter-%1.ttf").arg(QString::fromLatin1(style))));
  }
  return family;
}

inline QFont textFont(QFont font, const QString& family)
{
  font.setFamily(family);
  // Preserve fractional advances when the desktop is scaled. Pixel-align
  // horizontal strokes, without forcing letters onto an integer-width grid.
  font.setHintingPreference(QFont::PreferVerticalHinting);
  font.setStyleStrategy(QFont::StyleStrategy(font.styleStrategy() | QFont::PreferAntialias));
  return font;
}
}  // namespace mo2r::wine
