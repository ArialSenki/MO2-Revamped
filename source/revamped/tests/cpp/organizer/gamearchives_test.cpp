// MO2 Revamped: tests for gamearchives.cpp, the files inside a game's own
// archives as its plugin lists them (Baldur's Gate 3's paks): reading the
// answer, and asking a plugin with and without the method.
// Build and run: coverage.ps1 -Only organizer -OnlyTests gamearchives_test
#include "gamearchives.h"

#include "gamearchives_plugin.h"

#include <QVariantList>
#include <QVariantMap>

#include <cstdio>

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
    std::fflush(stdout);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QVariantMap archive(const QString& mod, const QString& name, const QVariant& order,
                    const QStringList& files)
{
  QVariantList list;
  for (const auto& f : files) {
    list.append(f);
  }
  return {{"mod", mod}, {"archive", name}, {"order", order}, {"files", list}};
}

void testParse()
{
  using GameArchives::parse;
  CHECK(parse(QVariant()).empty());
  CHECK(parse(QVariant(QString("nonsense"))).empty());
  CHECK(parse(QVariantList{QVariant(42)}).empty());

  const QVariantList answer{
      archive("A", "A.pak", 0, {"Public/Game/x.lsf", "Public\\Game\\y.lsf"}),
      // the path in the mod's folder, a missing order
      archive("B", "Mods\\B.pak", QVariant(), {"/Public/Game/x.lsf"}),
      // what can't be inside the data folder is dropped, then the archive if
      // nothing is left
      archive("C", "C.pak", 2, {"../escape.txt", "C:/abs.txt", "a/./b", "a//b", "dir/", ""}),
      archive("", "D.pak", 3, {"x"}),
      archive("E", "", 4, {"x"}),
      archive("F", "../F.pak", 5, {"x"}),
      archive("G", "G.pak", QString("seven"), {"x", "Public/../x"}),
  };
  const auto out = parse(answer);
  CHECK(out.size() == 3);
  if (out.size() != 3) {
    return;
  }
  CHECK(out[0].mod == "A" && out[0].name == "A.pak" && out[0].order == 0);
  CHECK((out[0].files == QStringList{"Public/Game/x.lsf", "Public/Game/y.lsf"}));
  CHECK(out[1].name == "Mods/B.pak" && out[1].order == -1);
  CHECK((out[1].files == QStringList{"Public/Game/x.lsf"}));
  CHECK(out[2].mod == "G" && out[2].order == -1);
  CHECK((out[2].files == QStringList{"x"}));
}

void testQuery()
{
  const std::vector<std::pair<QString, QString>> mods{{"A", "C:/mods/A"},
                                                      {"B", "C:/mods/B"}};
  CHECK(!GameArchives::query(nullptr, mods).isValid());
  CHECK(!GameArchives::declares(nullptr));

  SilentGame silent;
  CHECK(!GameArchives::declares(&silent));
  CHECK(!GameArchives::query(&silent, mods).isValid());

  ListingGame game;
  CHECK(GameArchives::declares(&game));
  game.answer = QVariantList{archive("A", "A.pak", 1, {"x"})};
  const auto answer = GameArchives::query(&game, mods);
  CHECK(GameArchives::parse(answer).size() == 1);
  const auto asked = game.asked.toList();
  CHECK(asked.size() == 2);
  CHECK((asked.value(0).toStringList() == QStringList{"A", "C:/mods/A"}));
  CHECK((asked.value(1).toStringList() == QStringList{"B", "C:/mods/B"}));
}

}  // namespace

int main()
{
  testParse();
  testQuery();
  std::printf("gamearchives_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
