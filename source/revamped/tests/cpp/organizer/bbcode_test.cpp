// MO2 Revamped: tests for the BBCode to HTML conversion Nexus descriptions go
// through (bbcode.cpp, not shipped).
// Build and run: run.ps1 in this folder.
#include "bbcode.h"

#include <QString>

#include <cstdio>

using BBCode::convertToHTML;

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

#define EXPECT(input, expected)                                                            \
  do {                                                                                     \
    const QString got_ = convertToHTML(input);                                             \
    if (got_ != QString(expected)) {                                                       \
      std::printf("   input %s\n   got  %s\n   want %s\n", qUtf8Printable(QString(input)),  \
                  qUtf8Printable(got_), qUtf8Printable(QString(expected)));                \
    }                                                                                      \
    check(got_ == QString(expected), #input, __LINE__);                                    \
  } while (false)

void testSimpleTags()
{
  EXPECT("plain text", "plain text");
  EXPECT("", "");
  EXPECT("[b]bold[/b]", "<b>bold</b>");
  EXPECT("[B]bold[/B]", "<b>bold</b>");
  EXPECT("[i]a[/i] and [u]b[/u] and [s]c[/s]", "<i>a</i> and <u>b</u> and <s>c</s>");
  EXPECT("x[sub]2[/sub] y[sup]3[/sup]", "x<sub>2</sub> y<sup>3</sup>");
  EXPECT("[size=5]big[/size]", "<font size=\"5\">big</font>");
  EXPECT("[font=Arial]text[/font]", "<font style=\"font-family: Arial;\">text</font>");
  EXPECT("[center]c[/center]", "<div align=\"center\">c</div>");
  EXPECT("[right]r[/right]", "<div align=\"right\">r</div>");
  EXPECT("[code]x = 1[/code]", "<code>x = 1</code>");
  EXPECT("[heading]Title[/heading]", "<h2><strong>Title</strong></h2>");
  EXPECT("above[line]below", "above<hr>below");
  EXPECT("[quote]q[/quote]", "<figure class=\"quote\"><blockquote>q</blockquote></figure>");
  EXPECT("[quote=Ann]q[/quote]", "<figure class=\"quote\"><blockquote>q</blockquote></figure>");
  CHECK(convertToHTML("[spoiler]hidden[/spoiler]").contains("<div class=\"spoiler_content\">hidden</div>"));
}

void testNesting()
{
  EXPECT("[b][i]both[/i][/b]", "<b><i>both</i></b>");
  EXPECT("[b]one[/b] two [b]three[/b]", "<b>one</b> two <b>three</b>");
  // the same tag inside itself: the outer one closes at its own end
  EXPECT("[b]a[b]b[/b]c[/b]", "<b>a<b>b</b>c</b>");
  EXPECT("[center][b]x[/b][/center]", "<div align=\"center\"><b>x</b></div>");
}

void testColors()
{
  EXPECT("[color=red]r[/color]", "<font style=\"color: #FF0000;\">r</font>");
  EXPECT("[color=Blue]b[/color]", "<font style=\"color: #0000FF;\">b</font>");
  EXPECT("[color=#12ab34]c[/color]", "<font style=\"color: #12ab34;\">c</font>");
  // Unsupported styles lose only their formatting.
  EXPECT("[color=nosuchcolor]c[/color]", "c");
  EXPECT("[color=]empty[/color]", "empty");
  EXPECT("[color=ABC]short[/color]", "<font style=\"color: #ABC;\">short</font>");
  EXPECT("[font=Segoe UI]word[/font]", "<font style=\"font-family: Segoe UI;\">word</font>");
  EXPECT("[font='Times New Roman', Arial, serif]Texto[/font]",
         "<font style=\"font-family: Times New Roman, Arial, serif;\">Texto</font>");
  EXPECT("[font=\"Segoe UI\",  \"Arial\"]a[/font]",
         "<font style=\"font-family: Segoe UI, Arial;\">a</font>");
  EXPECT("[font=Arial, , serif]x[/font]", "x");
  EXPECT("[font=Arial,'Rock & Roll']x[/font]", "x");
  EXPECT("[font=Rock & Roll][i]song[/i][/font]", "<i>song</i>");
  EXPECT("[size=large]word[/size]", "word");
}

void testLinks()
{
  EXPECT("[url]https://example.com/a[/url]",
         "<a href=\"https://example.com/a\">https://example.com/a</a>");
  EXPECT("[url=https://example.com/a]text[/url]", "<a href=\"https://example.com/a\">text</a>");
  EXPECT("[[url=https://example.com/]Guía[/url]]",
         "[<a href=\"https://example.com/\">Guía</a>]");
  const QString brackets(16384, QChar('['));
  CHECK(convertToHTML(brackets + "[b]note[/b]") == brackets + "<b>note</b>");
  // Non-web destinations keep their readable labels.
  EXPECT("[url=x\" onclick=\"y]text[/url]", "text");
  EXPECT("[url=a&b]t[/url]", "t");
  EXPECT("[url=https://example.com/a?p=1&q=2]A & B[/url]",
         "<a href=\"https://example.com/a?p=1&amp;q=2\">A &amp; B</a>");
  EXPECT("[url=nxm://skyrimse/mods/1/files/2][b]Download[/b][/url]",
         "<a href=\"nxm://skyrimse/mods/1/files/2\"><b>Download</b></a>");
  EXPECT("[url=ftp://example.com/pack]mod[/url]", "mod");
  EXPECT("[img]https://example.com/a.png[/img]", "<img src=\"https://example.com/a.png\">");
  EXPECT("[img width=100, height=50]https://e.com/a.png[/img]", "<img src=\"https://e.com/a.png\">");
  EXPECT("[IMG  width=100 height=50]https://e.com/a.png[/IMG]", "<img src=\"https://e.com/a.png\">");
  EXPECT("[img=Alt]https://e.com/a.png[/img]", "<img src=\"https://e.com/a.png\" alt=\"Alt\">");
  EXPECT("[email=a@b.c]mail[/email]", "<a href=\"mailto:a@b.c\">mail</a>");
  EXPECT("[email=\"name@example.com\"]Contact[/email]",
         "<a href=\"mailto:name@example.com\">Contact</a>");
  EXPECT("[youtube]abc123[/youtube]",
         "<a href=\"https://www.youtube.com/watch?v=abc123\">https://www.youtube.com/watch?v=abc123</a>");
}

void testDescriptionText()
{
  EXPECT("[b]R&D <edition>[/b]", "<b>R&amp;D &lt;edition&gt;</b>");
  EXPECT("<b>plain text</b>\nNext", "&lt;b&gt;plain text&lt;/b&gt;<br/>Next");
  EXPECT("[img=Jim's \"A&B\" <edition>]https://e.com/a b.png?x=3&y=4[/img]",
         "<img src=\"https://e.com/a%20b.png?x=3&amp;y=4\" "
         "alt=\"Jim's &quot;A&amp;B&quot; &lt;edition&gt;\">");
  EXPECT("[url=https://e.com/][img=Map]https://e.com/map.png[/img][/url]",
         "<a href=\"https://e.com/\"><img src=\"https://e.com/map.png\" alt=\"Map\"></a>");
  EXPECT("[img=Map]images/map.png[/img]", "Map");
  EXPECT("[img=Map]nxm://skyrimse/mods/1/files/2[/img]", "Map");
  EXPECT("[img=Map]mailto:name@example.com[/img]", "Map");
  EXPECT("[img=Map]https:nohost[/img]", "Map");
  EXPECT("[img=A & B]//example.com/icon.png[/img]", "A &amp; B");
  EXPECT("[img]https://example.com/picture.png[/img][i]note[/i]",
         "<img src=\"https://example.com/picture.png\"><i>note</i>");
  EXPECT("[youtube]Episode One[/youtube]", "Episode One");
  const QString nested = convertToHTML(QString("[b]").repeated(70) + "Text");
  CHECK(nested.count("<b>") == 64 && nested.count("</b>") == 64);
  CHECK(nested.contains("Text"));
}

void testListsAndTables()
{
  EXPECT("[list][*]one[*]two[/list]", "<ul><li>one</li><li>two</li></ul>");
  EXPECT("[list=1][*]one[*]two[/list]", "<ol><li>one</li><li>two</li></ol>");
  EXPECT("[ul][li]a[/li][li]b[/li][/ul]", "<ul><li>a</li><li>b</li></ul>");
  EXPECT("[ol][li]a[/li][/ol]", "<ol><li>a</li></ol>");
  EXPECT("[table][tr][th]h[/th][/tr][tr][td]d[/td][/tr][/table]",
         "<table><tr><th>h</th></tr><tr><td>d</td></tr></table>");
  // a bullet's line break before the next one
  EXPECT("[list]\r\n[*]one\r\n[*]two\r\n[/list]", "<ul><br/><li>one</li><li>two</li></ul>");
}

void testBrokenInput()
{
  // an end tag with no start is dropped
  EXPECT("a[/b]c", "ac");
  EXPECT("a[/b", "a/b");  // the bracket of an end tag that never ends is dropped
  // a tag that isn't one stays as it is
  EXPECT("[nonsense]x[/nonsense]", "[nonsense]x");
  EXPECT("a [ b", "a [ b");
  EXPECT("[]", "[]");
  // a start tag without its end gets one
  EXPECT("[b]open", "<b>open</b>");
  {
    const QString html = convertToHTML("[i]a [u]b");
    CHECK(html.startsWith("<i>a <u>b") && html.contains("</i>") && html.contains("</u>"));
  }
  // line breaks, and escaped quotes from Nexus' JSON
  EXPECT("one\r\ntwo", "one<br/>two");
  EXPECT("it\\'s a \\\"test\\\"", "it's a &quot;test&quot;");
  // text around tags is kept
  EXPECT("before [b]x[/b] after", "before <b>x</b> after");
  // a tag name alone
  CHECK(convertToHTML("[color=]x[/color]").contains("x"));
}
void testMismatch()
{
  // [img foo] is not what the img pattern takes: no image comes out
  const QString out = convertToHTML("before [img foo]x[/img] after");
  CHECK(out == "before [img foo]x after");  // the unmatched tag's text, without its end tag
  CHECK(!out.contains("<img"));
  CHECK(out.startsWith("before "));
  CHECK(out.endsWith(" after"));
}

}  // namespace

int main()
{
  testSimpleTags();
  testNesting();
  testColors();
  testLinks();
  testDescriptionText();
  testListsAndTables();
  testBrokenInput();
  testMismatch();
  std::printf("bbcode_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
