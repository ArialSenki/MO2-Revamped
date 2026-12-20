// Chinese, Japanese and Korean text in the faces Windows itself uses for them.
// Qt's own choice for what Segoe UI Variable lacks is MS UI Gothic and other old
// faces drawn as bitmaps. Shared by ModOrganizer.exe, nxmhandler.exe and the
// installer.
#pragma once

#include <QFontDatabase>
#include <QString>
#include <QStringList>

namespace mo2r
{

// the faces for a language ("ja", "zh_TW", "zh-CN", "ko"…), its own first: the same
// character is drawn differently in each. The others follow, for what has names in
// them (mods, files)
inline QStringList cjkFaces(const QString& language)
{
  const QString japanese    = QStringLiteral("Yu Gothic UI");
  const QString simplified  = QStringLiteral("Microsoft YaHei UI");
  const QString traditional = QStringLiteral("Microsoft JhengHei UI");
  const QString korean      = QStringLiteral("Malgun Gothic");

  const QString code = QString(language).replace(QLatin1Char('-'), QLatin1Char('_'));
  QStringList faces{japanese, simplified, traditional, korean};
  QString own;
  if (code.startsWith(QLatin1String("zh"), Qt::CaseInsensitive)) {
    const bool hant = code.contains(QLatin1String("TW"), Qt::CaseInsensitive) ||
                      code.contains(QLatin1String("HK"), Qt::CaseInsensitive) ||
                      code.contains(QLatin1String("Hant"), Qt::CaseInsensitive);
    own             = hant ? traditional : simplified;
  } else if (code.startsWith(QLatin1String("ko"), Qt::CaseInsensitive)) {
    own = korean;
  } else {
    own = japanese;
  }
  faces.removeAll(own);
  faces.prepend(own);
  return faces;
}

// for every font; again when the language changes, which also forgets the faces Qt
// chose before. Signs and punctuation only in these languages: in the others a "✓"
// or an arrow keeps the face it has
inline void useCjkFaces(const QString& language)
{
  const QStringList faces = cjkFaces(language);
  static const QStringList own{QStringLiteral("ja"), QStringLiteral("ko"),
                               QStringLiteral("zh")};
  const bool signs = own.contains(language.left(2), Qt::CaseInsensitive);
  QFontDatabase::setApplicationFallbackFontFamilies(QChar::Script_Common,
                                                    signs ? faces : QStringList());
  for (const QChar::Script script :
       {QChar::Script_Han, QChar::Script_Hiragana, QChar::Script_Katakana,
        QChar::Script_Hangul, QChar::Script_Bopomofo}) {
    QFontDatabase::setApplicationFallbackFontFamilies(script, faces);
  }
}

}  // namespace mo2r
