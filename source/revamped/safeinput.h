#pragma once
#include <QRegularExpression>
#include <QString>
#include <QUrl>

namespace Revamped {
inline bool downloadLink(const QString& text)
{
  if (text.size() > 8192)
    return false;
  static const QRegularExpression link(
      QStringLiteral(R"(\Anxm://[a-z0-9_-]+/(?:mods/([0-9]{1,10})/files/([0-9]{1,10})|collections/[a-z0-9_-]+/revisions/([0-9]{1,10}))/?(?:\?[^\s"\\#\x00-\x1f\x7f]*)?\z)"),
      QRegularExpression::CaseInsensitiveOption);
  const auto match = link.match(text);
  return match.hasMatch() && ((match.captured(1).toInt() > 0 &&
         match.captured(2).toInt() > 0) || match.captured(3).toInt() > 0) &&
          QUrl(text, QUrl::StrictMode).isValid();
}

inline bool allowedMessage(const QString& value)
{
  return value == QStringLiteral("refresh") || downloadLink(value);
}

inline bool archivePath(QString path)
{
  path.replace('\\', '/');
  static const QRegularExpression invalid(
      QStringLiteral(R"([:<>"|?*\x00-\x1f])"));
  static const QRegularExpression device(
      QStringLiteral(R"(\A(?:con|prn|aux|nul|com[0-9\x{00b9}\x{00b2}\x{00b3}]|lpt[0-9\x{00b9}\x{00b2}\x{00b3}]) *(?:\.|\z))"),
      QRegularExpression::CaseInsensitiveOption);
  for (const auto& part : path.split('/', Qt::KeepEmptyParts)) {
    if (part.isEmpty() || part.endsWith('.') || part.endsWith(' ') ||
        part.contains(invalid) || part.contains(device))
      return false;
  }
  return true;
}

inline QString safeLog(QString value)
{
  static const QRegularExpression urls(
      QStringLiteral(R"(\b(?:nxm|https?)://[^\s"'<>]+)"),
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression secrets(
      QStringLiteral(R"(\b(?:key|api[_-]?key|sig(?:nature)?|md5|token|access_token|authorization|x-amz-signature|x-amz-credential|expires|user_id)\b["']?\s*[:=]\s*["']?(?:bearer\s+)?[^\s&,"'<>]+)"),
      QRegularExpression::CaseInsensitiveOption);
  return value.replace(urls, QStringLiteral("[URL]"))
              .replace(secrets, QStringLiteral("[redacted]"));
}
}
