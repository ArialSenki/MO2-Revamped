/*
Copyright (C) 2012 Sebastian Herbord. All rights reserved.

This file is part of Mod Organizer.

Mod Organizer is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Mod Organizer is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Mod Organizer.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "bbcode.h"
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>
#include <map>
#include <vector>

namespace BBCode
{
namespace
{
// Only these templates and the typed attributes below can emit markup. Text
// and attribute values are separate from the start. In particular, never
// parse an already generated HTML fragment as though it were more BBCode.
struct Markup
{
  QString open;
  QString close;
};

const std::map<QString, Markup> formats{
    {"b", {"<b>", "</b>"}},
    {"i", {"<i>", "</i>"}},
    {"u", {"<u>", "</u>"}},
    {"s", {"<s>", "</s>"}},
    {"sub", {"<sub>", "</sub>"}},
    {"sup", {"<sup>", "</sup>"}},
    {"center", {"<div align=\"center\">", "</div>"}},
    {"right", {"<div align=\"right\">", "</div>"}},
    {"quote", {"<figure class=\"quote\"><blockquote>", "</blockquote></figure>"}},
    {"spoiler", {"<details><summary>Spoiler:  <div class=\"bbc_spoiler_show\">"
                 "Show</div></summary><div class=\"spoiler_content\">",
                 "</div></details>"}},
    {"code", {"<code>", "</code>"}},
    {"heading", {"<h2><strong>", "</strong></h2>"}},
    {"ul", {"<ul>", "</ul>"}},
    {"ol", {"<ol>", "</ol>"}},
    {"li", {"<li>", "</li>"}},
    {"table", {"<table>", "</table>"}},
    {"tr", {"<tr>", "</tr>"}},
    {"th", {"<th>", "</th>"}},
    {"td", {"<td>", "</td>"}},
};

const std::map<QString, QString> colors{
    {"red", "FF0000"},     {"green", "00FF00"},    {"blue", "0000FF"},
    {"black", "000000"},   {"gray", "7F7F7F"},     {"white", "FFFFFF"},
    {"yellow", "FFFF00"},  {"cyan", "00FFFF"},     {"magenta", "FF00FF"},
    {"brown", "A52A2A"},   {"orange", "FFA500"},   {"gold", "FFD700"},
    {"deepskyblue", "00BFFF"}, {"salmon", "FA8072"}, {"dodgerblue", "1E90FF"},
    {"greenyellow", "ADFF2F"}, {"peru", "CD853F"},
};

QString text(QString value)
{
  return value.toHtmlEscaped().replace('\n', "<br/>");
}

QString unquote(QString value)
{
  value = value.trimmed();
  if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
      value.back() == value.front()) {
    return value.mid(1, value.size() - 2);
  }
  return value;
}

// Invalid destinations retain their readable caption. Only explicit web
// URLs may load without a click. The other protocols match the Nexus tab.
QString address(const QString& value, bool image)
{
  QString raw = value.trimmed();
  if (raw.contains('\\') || raw.contains('\n') || raw.contains('\r') ||
      raw.contains('\t') || raw.contains(QChar::Null)) {
    return {};
  }
  const QUrl url(raw.replace(' ', "%20"), QUrl::StrictMode);
  if (!url.isValid() || !url.userInfo().isEmpty()) {
    return {};
  }
  const QString scheme = url.scheme();
  const bool web = (scheme == "http" || scheme == "https") && !url.host().isEmpty();
  const bool click = (scheme == "nxm" && !url.host().isEmpty()) ||
                     (scheme == "mailto" && url.authority().isEmpty() &&
                      !url.path().isEmpty());
  if (web || (!image && click)) {
    return url.toString(QUrl::FullyEncoded).toHtmlEscaped();
  }
  return {};
}

Markup link(const QString& value)
{
  const auto href = address(value, false);
  if (href.isEmpty()) {
    return {};
  }
  return {"<a href=\"" + href + "\">", "</a>"};
}

Markup font(const QString& name, QString value)
{
  // Restrict CSS and legacy HTML values to the grammar we actually support.
  static const QRegularExpression size(R"(\A[-+]?[1-7]\z)");
  static const QRegularExpression family(R"(\A[\p{L}\p{N} _-]{1,128}\z)");
  static const QRegularExpression hex(R"(\A#?(?:[A-Fa-f0-9]{3}|[A-Fa-f0-9]{6})\z)");
  if (name == "size" && size.match(value).hasMatch()) {
    return {"<font size=\"" + value + "\">", "</font>"};
  }
  if (name == "font" && value.size() <= 128) {
    auto families = value.split(',');
    for (auto& item : families) {
      item = unquote(item).trimmed();
      if (!family.match(item).hasMatch()) {
        return {};
      }
    }
    return {"<font style=\"font-family: " + families.join(", ") + ";\">", "</font>"};
  }
  if (name == "color") {
    const auto it = colors.find(value.toLower());
    if (it != colors.end()) {
      value = it->second;
    }
    if (hex.match(value).hasMatch()) {
      if (!value.startsWith('#')) {
        value.prepend('#');
      }
      return {"<font style=\"color: " + value + ";\">", "</font>"};
    }
  }
  return {};
}

// Tags whose entire contents are a single literal, never a nested fragment.
QString literal(const QString& name, const QString& body, const QString& alt)
{
  if (name == "img") {
    const auto src = address(body, true);
    if (src.isEmpty()) {
      return text(alt.isEmpty() ? body : alt);
    }
    QString html = "<img src=\"" + src + "\"";
    if (!alt.isEmpty()) {
      html += " alt=\"" + alt.toHtmlEscaped() + "\"";
    }
    return html + '>';
  }

  QString target = body;
  if (name == "youtube") {
    static const QRegularExpression id(R"(\A[A-Za-z0-9_-]{1,64}\z)");
    if (!id.match(body.trimmed()).hasMatch()) {
      return text(body);
    }
    target = "https://www.youtube.com/watch?v=" + body.trimmed();
  }
  const auto a = link(target);
  return a.open + text(target) + a.close;
}

struct Frame
{
  QString name;
  QString close;
};

}  // namespace

QString convertToHTML(const QString& inputParam)
{
  QString input = inputParam;
  input.replace("\r\n", "\n").replace('\r', '\n');
  input.replace("\\\"", "\"").replace("\\'", "'");

  QString result;
  result.reserve(input.size());
  std::vector<Frame> stack;
  const auto finish = [&] {
    if (stack.back().name == "*" && result.endsWith("<br/>")) {
      result.chop(5);
    }
    result += stack.back().close;
    stack.pop_back();
  };
  const auto close = [&](const QString& name) {
    for (size_t i = stack.size(); i > 0; --i) {
      if (stack[i - 1].name == name) {
        while (stack.size() >= i) {
          finish();
        }
        break;
      }
    }
  };

  static const QRegularExpression dimensions(
      R"(\Aimg\s+width=\d+\s*,?\s*height=\d+\z)", QRegularExpression::CaseInsensitiveOption);
  qsizetype pos = 0;
  while (pos < input.size()) {
    const auto start = input.indexOf('[', pos);
    if (start < 0) {
      result += text(input.mid(pos));
      break;
    }
    result += text(input.mid(pos, start - pos));
    const auto end = input.indexOf(']', start + 1);
    if (end < 0) {
      result += text(input.mid(start + (input.mid(start, 2) == "[/" ? 1 : 0)));
      break;
    }
    pos = end + 1;
    const auto tag = input.mid(start + 1, end - start - 1);
    if (tag.startsWith('/')) {
      close(tag.mid(1).toLower());
      continue;
    }

    const auto eq = tag.indexOf('=');
    const bool named = eq >= 0;
    const QString name = tag.left(eq).toLower();
    const QString value = named ? tag.mid(eq + 1) : QString();
    const bool dimensioned = name.startsWith("img") && dimensions.match(tag).hasMatch();
    if (name == "img" || dimensioned ||
        (!named && (name == "url" || name == "youtube"))) {
      const QString kind = dimensioned ? "img" : name;
      const QString stop = "[/" + kind + "]";
      const auto last = input.indexOf(stop, pos, Qt::CaseInsensitive);
      const auto body = input.mid(pos, (last < 0 ? input.size() : last) - pos);
      result += literal(kind, body, dimensioned ? QString() : value);
      pos = last < 0 ? input.size() : last + stop.size();
      continue;
    }

    Markup markup;
    if (name == "line" && !named) {
      result += "<hr>";
      continue;
    } else if (name == "*" && !named) {
      if (!stack.empty() && stack.back().name == "*") {
        finish();
      }
      markup = formats.at("li");
    } else if (name == "list") {
      markup = formats.at(named ? "ol" : "ul");
    } else if (name == "url" || (name == "email" && named)) {
      markup = link((name == "email" ? "mailto:" : "") + unquote(value));
    } else if (named && (name == "color" || name == "font" || name == "size")) {
      markup = font(name, name == "font" ? value : unquote(value));
    } else {
      const auto it = formats.find(name);
      if (it == formats.end() || (named && name != "quote")) {
        // A literal opening bracket can surround a real tag. Retry only the
        // last opening bracket so even a long run of '[' is scanned twice at most.
        const auto nested = tag.lastIndexOf('[');
        if (nested >= 0) {
          pos = start + 1 + nested;
        }
        result += text(input.mid(start, pos - start));
        continue;
      }
      markup = it->second;
    }

    // Keep deeply nested descriptions readable without unbounded recursion.
    if (stack.size() >= 64) {
      result += text(input.mid(start));
      break;
    }
    result += markup.open;
    stack.push_back({name, markup.close});
  }
  while (!stack.empty()) {
    finish();
  }
  return result;
}

}  // namespace BBCode
