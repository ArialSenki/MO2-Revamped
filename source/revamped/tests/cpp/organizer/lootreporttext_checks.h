// Shared by the native LOOT dialog test and the small Qt-only test runner.
#pragma once

#include "lootreporttext.h"
#include "testkit.h"

#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>

namespace loot_test
{
inline QStringList anchors(const QTextDocument& document)
{
  QStringList links;
  for (auto block = document.begin(); block.isValid(); block = block.next()) {
    for (auto it = block.begin(); !it.atEnd(); ++it) {
      const auto format = it.fragment().charFormat();
      if (format.isAnchor() && !format.anchorHref().isEmpty()) {
        links.push_back(format.anchorHref());
      }
    }
  }
  return links;
}

inline void checkReportText()
{
  using namespace LootReportText;
  QTextDocument doc;
  const auto render = [&](const QString& markdown) {
    doc.setMarkdown(markdown,
                    QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectCommonMark) |
                        QTextDocument::MarkdownNoHTML);
    return doc.toPlainText();
  };

  // The visible names must survive rendering, including punctuation that
  // would otherwise trigger Markdown formatting or entity decoding.
  for (const auto& text : QStringList{"A.esp", "Patch [AE] (2.1)", "Sky_One_Two.esp",
                                      "Text <ESL> &amp; More", "**Optional**", "# Règles",
                                      "Clean `now`", "Amélioration · 更新", "C:\\Games\\Mods",
                                      "https://example.org/notes"}) {
    CHECK(render(escape(text)) == text);
    CHECK(doc.blockCount() == 1);
    CHECK(anchors(doc).isEmpty());
  }
  const auto line = render(escape("First line\r\nNext line"));
  CHECK(line.contains("First line") && line.contains("Next line"));
  CHECK(doc.blockCount() == 1);
  for (const auto& text : QStringList{"stats: 1.23s, lootcli 1.8, loot 0.2",
                                      "Version `preview`", "Version [stable]"}) {
    CHECK(render(code(text)) == text);
    CHECK(anchors(doc).isEmpty());
  }
  for (const auto& address : QStringList{"https://example.org/guide",
                                         "http://example.org/notes"}) {
    CHECK(isWebLink(QUrl(address)));
    const auto text = "Read " + address + " for details";
    CHECK(render(message(text)) == text);
    CHECK(anchors(doc) == QStringList{address});
  }
  for (const auto& address : QStringList{"", "notes.txt", "#details", "file:///C:/notes.txt",
                                         "mailto:test@example.org", "qrc:/info",
                                         "https:///notes", "https://reader@example.org/faq"}) {
    CHECK(!isWebLink(QUrl(address)));
  }
}
}  // namespace loot_test
