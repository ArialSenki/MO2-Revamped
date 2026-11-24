// MO2 Revamped: tests for where downloads dragged inside the downloads list go
// (not shipped): DownloadDrop::accepts/destination and the in-list drag
// gesture (downloaddrop.cpp).
// Build and run: run.ps1 in this folder, or from a Developer prompt with the
// Qt path of run.ps1:
//   cl /nologo /std:c++20 /EHsc /permissive- /utf-8 /MD /DUNICODE /D_UNICODE /DNOMINMAX
//      /I<qt>\include /I<qt>\include\QtCore /I<src> download_drop_test.cpp
//      <src>\downloaddrop.cpp /link <qt>\lib\Qt6Core.lib
//   download_drop_test
#include "downloaddrop.h"

#include <QMap>

#include <cstdio>

using namespace DownloadDrop;
using Step = Gesture::Step;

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

#define CHECK(x) check((x), #x, __LINE__)

// a small list: two Nexus downloads, one from another site, one from a
// collection; "tex" and "mesh" are categories
QMap<QString, QString> category = {
    {"a.zip", ""},        // Nexus, no category
    {"b.zip", "tex"},     // Nexus, in "tex"
    {"c.7z", "tex"},      // other site, in "tex"
    {"d.rar", "mesh"},    // collection "BG3 Essentials", in "mesh"
    {"e.zip", ""},        // other site, no category
};
QMap<QString, QString> origin = {
    {"a.zip", "nexus"},
    {"b.zip", "nexus"},
    {"c.7z", "other"},
    {"d.rar", "list:BG3 Essentials"},
    {"e.zip", "other"},
};

const FileLookup categoryOf = [](const QString& file) {
  return category.value(file);
};
const FileLookup originOf = [](const QString& file) {
  return origin.value(file);
};

Group cat(const QString& name)
{
  Group g;
  g.category = true;
  g.name     = name;
  return g;
}

Group autoGroup(const QString& key)
{
  Group g;
  g.key  = key;
  g.name = key;
  return g;
}

void testAccepts()
{
  // into a category, from anywhere
  CHECK(accepts(cat("tex"), {"a.zip"}, categoryOf, originOf));
  CHECK(accepts(cat("mesh"), {"b.zip", "c.7z"}, categoryOf, originOf));
  CHECK(accepts(cat("tex"), {"d.rar"}, categoryOf, originOf));
  // a new, empty category takes them as well
  CHECK(accepts(cat("new"), {"a.zip", "e.zip"}, categoryOf, originOf));
  // several, some already there: the others move
  CHECK(accepts(cat("tex"), {"b.zip", "a.zip"}, categoryOf, originOf));
  // all already there: nothing to do, refused
  CHECK(!accepts(cat("tex"), {"b.zip", "c.7z"}, categoryOf, originOf));
  // a category without a name is no target
  CHECK(!accepts(cat(""), {"a.zip"}, categoryOf, originOf));

  // back to where they came from, out of their category
  CHECK(accepts(autoGroup("nexus"), {"b.zip"}, categoryOf, originOf));
  CHECK(accepts(autoGroup("other"), {"c.7z"}, categoryOf, originOf));
  CHECK(accepts(autoGroup("list:BG3 Essentials"), {"d.rar"}, categoryOf, originOf));
  // with some already in that group: the others go back
  CHECK(accepts(autoGroup("nexus"), {"a.zip", "b.zip"}, categoryOf, originOf));
  // not where they came from: they would land somewhere else than dropped
  CHECK(!accepts(autoGroup("other"), {"b.zip"}, categoryOf, originOf));
  CHECK(!accepts(autoGroup("nexus"), {"d.rar"}, categoryOf, originOf));
  // a mixed selection: one of them would go elsewhere, so none moves
  CHECK(!accepts(autoGroup("nexus"), {"b.zip", "c.7z"}, categoryOf, originOf));
  // already in their own group: nothing to do
  CHECK(!accepts(autoGroup("nexus"), {"a.zip"}, categoryOf, originOf));
  CHECK(!accepts(autoGroup("other"), {"e.zip"}, categoryOf, originOf));
  // nothing dragged
  CHECK(!accepts(cat("tex"), {}, categoryOf, originOf));
  CHECK(!accepts(autoGroup("nexus"), {}, categoryOf, originOf));
}

void testDestination()
{
  CHECK(destination(cat("tex")) == "tex");
  CHECK(destination(autoGroup("nexus")).isEmpty());
  CHECK(destination(autoGroup("list:BG3 Essentials")).isEmpty());
}

void testGesture()
{
  const QRect list(0, 0, 300, 400);
  const int distance = 10;

  // a press on a download, a short move: not a drag yet, the press stays armed
  {
    Gesture g;
    g.press({50, 50}, true);
    CHECK(g.armed());
    CHECK(!g.active());
    CHECK(g.move({53, 52}, true, list, distance) == Step::None);
    CHECK(g.armed());
    CHECK(!g.active());
    // far enough: the in-list drag begins, then follows the mouse
    CHECK(g.move({50, 70}, true, list, distance) == Step::Started);
    CHECK(g.active());
    CHECK(g.move({50, 200}, true, list, distance) == Step::Moving);
    CHECK(g.move({299, 399}, true, list, distance) == Step::Moving);
    // out of the list: handed over to a system drag, and over here
    CHECK(g.move({320, 200}, true, list, distance) == Step::LeftList);
    CHECK(!g.active());
    CHECK(!g.armed());
    CHECK(g.move({50, 200}, true, list, distance) == Step::None);
  }

  // a press on a group header or empty space never drags
  {
    Gesture g;
    g.press({50, 50}, false);
    CHECK(!g.armed());
    CHECK(g.move({50, 150}, true, list, distance) == Step::None);
    CHECK(!g.active());
  }

  // a fast move straight out of the list: a system drag at once
  {
    Gesture g;
    g.press({290, 50}, true);
    CHECK(g.move({330, 50}, true, list, distance) == Step::LeftList);
    CHECK(!g.armed());
  }

  // the button let go somewhere else: nothing more happens
  {
    Gesture g;
    g.press({50, 50}, true);
    CHECK(g.move({50, 80}, true, list, distance) == Step::Started);
    CHECK(g.move({50, 90}, false, list, distance) == Step::None);
    CHECK(!g.active());
    CHECK(!g.armed());
  }

  // reset (Escape, focus lost, release) ends it
  {
    Gesture g;
    g.press({50, 50}, true);
    CHECK(g.move({80, 50}, true, list, distance) == Step::Started);
    g.reset();
    CHECK(!g.active());
    CHECK(g.move({90, 50}, true, list, distance) == Step::None);
  }

  // a new press starts over
  {
    Gesture g;
    g.press({50, 50}, true);
    CHECK(g.move({50, 80}, true, list, distance) == Step::Started);
    g.press({60, 60}, true);
    CHECK(!g.active());
    CHECK(g.move({62, 61}, true, list, distance) == Step::None);
    CHECK(g.move({60, 90}, true, list, distance) == Step::Started);
  }
}
}  // namespace

int main()
{
  testAccepts();
  testDestination();
  testGesture();
  std::printf("download_drop_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
