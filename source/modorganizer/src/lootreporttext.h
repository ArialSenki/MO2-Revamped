#pragma once

#include <QRegularExpression>
#include <QString>
#include <QUrl>

namespace LootReportText
{

inline bool isWebLink(const QUrl& url)
{
  return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() &&
         (url.scheme() == "https" || url.scheme() == "http");
}

// Each field belongs to one heading, list item or line of statistics. Only the
// report template can start a new block.
inline QString singleLine(QString text)
{
  for (auto& ch : text) {
    if (ch.category() == QChar::Other_Control || ch == QChar::LineSeparator ||
        ch == QChar::ParagraphSeparator) {
      ch = ' ';
    }
  }
  return text;
}

// Use with CommonMark, without raw HTML or GitHub's implicit link detection.
inline QString escape(const QString& text)
{
  const QString line = singleLine(text);
  QString literal;
  literal.reserve(line.size());
  for (qsizetype i = 0; i < line.size(); ++i) {
    const auto ch = line.at(i);
    const bool listNumber = (ch == '.' || ch == ')') && i && line.at(i - 1).isDigit() &&
                            (i + 1 == line.size() || line.at(i + 1).isSpace());
    if (listNumber || QStringLiteral("\\`*_[]<>&#~!+-").contains(ch)) {
      literal += '\\';
    }
    literal += ch;
  }
  return literal;
}

inline QString code(const QString& text)
{
  // Markdown backslash escaping does not apply within an inline code span.
  if (text.contains('`')) {
    return escape(text);
  }
  return '`' + singleLine(text) + '`';
}

// Make a link only when the full destination is visible. Labels, image
// syntax and other markup from the message remain plain text.
inline QString message(const QString& text)
{
  static const QRegularExpression web(
      QStringLiteral(R"((?:^|[\s(\[<])(https?://[^\s<>"'\\]+))"),
      QRegularExpression::CaseInsensitiveOption |
          QRegularExpression::UseUnicodePropertiesOption);
  QString result;
  qsizetype start = 0;
  auto matches = web.globalMatch(text);
  while (matches.hasNext()) {
    const auto match = matches.next();
    auto address     = match.capturedView(1);
    // Keep sentence punctuation and surrounding parentheses outside the link.
    while (!address.isEmpty() && QStringLiteral(".,;:!?").contains(address.back())) {
      address.chop(1);
    }
    if (address.endsWith(')') && address.count(')') > address.count('(')) {
      address.chop(1);
    }
    const QUrl url(address.toString(), QUrl::StrictMode);
    if (!isWebLink(url)) {
      continue;
    }
    result += escape(text.mid(start, match.capturedStart(1) - start));
    result += '<' + QString::fromLatin1(url.toEncoded()) + '>';
    start = match.capturedStart(1) + address.size();
  }
  return result + escape(text.mid(start));
}

}  // namespace LootReportText
