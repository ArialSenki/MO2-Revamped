// MO2 Revamped: tests for the plugin list's ordering rules (pluginorder.h, not
// shipped): where a moved plugin settles, batches, normalizing priorities, a
// load order set from outside, masters before children, the load order index
// text and the locked order file's lines.
// Build and run: run.ps1 in this folder.
#include "pluginorder.h"

#include <QString>

#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <vector>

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

// as uibase's FileNameComparator
struct NameLess
{
  bool operator()(const QString& a, const QString& b) const
  {
    return a.compare(b, Qt::CaseInsensitive) < 0;
  }
};

struct Esp
{
  QString name;
  int priority = -1;
  bool enabled = true;
  bool forceLoaded = false;
  bool hasMasterExtension = false;
  bool hasLightExtension  = false;
  bool isMasterFlagged    = false;
  bool isMediumFlagged    = false;
  bool isLightFlagged     = false;
  QString index;
  bool overIndexLimit = false;
  std::set<QString, NameLess> masters;
};

using NameMap = std::map<QString, int, NameLess>;

// a list of plugins with their rows by priority and by name
struct List
{
  std::vector<Esp> esps;
  std::vector<int> byPriority;
  NameMap byName;

  int add(const QString& name, bool master = false)
  {
    Esp e;
    e.name               = name;
    e.priority           = static_cast<int>(esps.size());
    e.hasMasterExtension = master;
    esps.push_back(e);
    reindex();
    return static_cast<int>(esps.size()) - 1;
  }

  void reindex()
  {
    byPriority.assign(esps.size(), 0);
    byName.clear();
    for (int i = 0; i < static_cast<int>(esps.size()); ++i) {
      byName[esps[i].name] = i;
      if (esps[i].priority >= 0 && esps[i].priority < static_cast<int>(esps.size())) {
        byPriority[esps[i].priority] = i;
      }
    }
  }

  int row(const QString& name) const { return byName.at(name); }
  int prio(const QString& name) const { return esps[row(name)].priority; }

  // the names by priority
  QStringList order() const
  {
    QStringList out;
    for (int r : byPriority) {
      out << esps[r].name;
    }
    return out;
  }

  // priorities 0..n-1 each once, and the rows by priority agreeing with them
  bool consistent() const
  {
    std::set<int> seen;
    for (int i = 0; i < static_cast<int>(esps.size()); ++i) {
      const int p = esps[i].priority;
      if (p < 0 || p >= static_cast<int>(esps.size()) || !seen.insert(p).second) {
        return false;
      }
      if (byPriority[p] != i) {
        return false;
      }
    }
    return true;
  }

  // the move setPluginPriority makes
  int move(const QString& name, int to)
  {
    const int r = row(name);
    const int t = PluginOrder::settledPriority(esps, byPriority, byName, r, to);
    PluginOrder::applyMove(esps, byPriority, r, t);
    return t;
  }
};

// Skyrim-like: two masters, then plain plugins
List basicList()
{
  List l;
  l.add("Skyrim.esm", true);
  l.add("Update.esm", true);
  l.add("A.esp");
  l.add("B.esp");
  l.add("C.esp");
  return l;
}

void testSettle()
{
  {
    List l = basicList();
    // a plain plugin can't go above the masters
    CHECK(l.move("C.esp", 0) == 2);
    CHECK((l.order() == QStringList{"Skyrim.esm", "Update.esm", "C.esp", "A.esp", "B.esp"}));
    CHECK(l.consistent());
  }
  {
    List l = basicList();
    // a master can't go below the plain plugins
    CHECK(l.move("Skyrim.esm", 4) == 1);
    CHECK((l.order() == QStringList{"Update.esm", "Skyrim.esm", "A.esp", "B.esp", "C.esp"}));
    CHECK(l.consistent());
  }
  {
    List l = basicList();
    // out of range is clamped, not an error
    CHECK(l.move("A.esp", 99) == 4);
    CHECK(l.move("B.esp", -5) == 2);
    CHECK(l.consistent());
  }
  {
    // a plugin never goes above its masters
    List l = basicList();
    l.esps[l.row("C.esp")].masters.insert("B.esp");
    CHECK(l.move("C.esp", 2) == 4);  // stays below B (it already was)
    l.move("B.esp", 4);              // B can't go below its child C
    CHECK(l.prio("B.esp") < l.prio("C.esp"));
    CHECK(l.consistent());
  }
  {
    // case-insensitive master names
    List l = basicList();
    l.esps[l.row("C.esp")].masters.insert("a.ESP");
    l.move("A.esp", 4);
    CHECK(l.prio("A.esp") < l.prio("C.esp"));
    CHECK(l.consistent());
  }
  {
    // a child moved up stops right below its latest master
    List l = basicList();
    l.esps[l.row("C.esp")].masters.insert("B.esp");
    CHECK(l.move("C.esp", 2) == l.prio("C.esp"));
    CHECK(l.prio("C.esp") == l.prio("B.esp") + 1);
  }
  {
    // a master moved down isn't pushed past the children that follow it
    List l = basicList();
    l.esps[l.row("Update.esm")].masters.insert("Skyrim.esm");
    l.move("Skyrim.esm", 1);
    CHECK(l.prio("Skyrim.esm") < l.prio("Update.esm"));
    CHECK(l.consistent());
  }
  {
    // forced (primary) plugins keep the front: a regular master goes after them
    List l;
    l.add("Skyrim.esm", true);
    l.add("Update.esm", true);
    l.add("Mod.esm", true);
    l.add("A.esp");
    l.esps[0].forceLoaded = true;
    l.esps[1].forceLoaded = true;
    CHECK(l.move("Mod.esm", 0) == 2);
    CHECK((l.order() == QStringList{"Skyrim.esm", "Update.esm", "Mod.esm", "A.esp"}));
  }
  {
    // light and flagged masters count as masters
    List l = basicList();
    l.esps[l.row("A.esp")].hasLightExtension = true;
    l.esps[l.row("B.esp")].isMasterFlagged   = true;
    CHECK(PluginOrder::isMasterLike(l.esps[l.row("A.esp")]));
    CHECK(PluginOrder::isMasterLike(l.esps[l.row("B.esp")]));
    CHECK(!PluginOrder::isMasterLike(l.esps[l.row("C.esp")]));
    CHECK(l.move("C.esp", 0) == 4);  // stays below the three flagged ones
  }
}

// a long run of random moves keeps the priorities a permutation
void testRandomMoves()
{
  std::mt19937 rng(12345);
  for (int round = 0; round < 40; ++round) {
    List l;
    const int n = 3 + static_cast<int>(rng() % 20);
    for (int i = 0; i < n; ++i) {
      l.add(QString("p%1.%2").arg(i).arg(i < n / 3 ? "esm" : "esp"), i < n / 3);
    }
    // random masters, always from earlier plugins so the list is valid
    for (int i = 1; i < n; ++i) {
      if (rng() % 3 == 0) {
        const int m = static_cast<int>(rng() % i);
        if (l.esps[m].hasMasterExtension || !l.esps[i].hasMasterExtension) {
          l.esps[i].masters.insert(l.esps[m].name);
        }
      }
    }
    bool ok = l.consistent();
    for (int step = 0; step < 60 && ok; ++step) {
      const int r = static_cast<int>(rng() % n);
      l.move(l.esps[r].name, static_cast<int>(rng() % (n + 4)) - 2);
      ok = l.consistent();
      // masters are never below their children, masters-flagged never below plain ones
      for (const Esp& e : l.esps) {
        for (const QString& m : e.masters) {
          if (l.prio(m) >= e.priority) {
            ok = false;
          }
        }
      }
    }
    CHECK(ok);
  }
}

void testBatch()
{
  List l = basicList();
  // dropped at the end: moving down takes one off
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("A.esp")}, 5) == 4);
  // moving up doesn't
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("C.esp")}, 3) == 3);
  // no priority below the first, none past the end
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("C.esp")}, -4) == 0);
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("C.esp")}, 40) == 4);
  // past the forced plugins
  l.esps[0].forceLoaded = true;
  l.esps[1].forceLoaded = true;
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("C.esp")}, 0) == 2);
  // the rows' order doesn't matter
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("C.esp"), l.row("A.esp")}, 3) ==
        PluginOrder::batchTarget(l.esps, {l.row("A.esp"), l.row("C.esp")}, 3));
}

void testFinalPriority()
{
  auto land = [](List& l, std::vector<int> rows, int typed) {
    const int drop = PluginOrder::dropForFinalPriority(l.esps, rows, typed);
    return PluginOrder::batchTarget(l.esps, rows, drop);
  };
  List l;  // five plugins, priorities 0..4
  for (const char* n : {"A.esp", "B.esp", "C.esp", "D.esp", "E.esp"}) l.add(n);
  // one place down: typing the next priority gives it
  CHECK(land(l, {l.row("A.esp")}, 1) == 1);
  CHECK(land(l, {l.row("B.esp")}, 3) == 3);
  // to the end
  CHECK(land(l, {l.row("A.esp")}, 4) == 4);
  CHECK(land(l, {l.row("A.esp")}, 40) == 4);
  // up
  CHECK(land(l, {l.row("D.esp")}, 1) == 1);
  CHECK(land(l, {l.row("E.esp")}, 0) == 0);
  // the same place
  CHECK(land(l, {l.row("C.esp")}, 2) == 2);
  // several: the first of the block ends at the number
  CHECK(land(l, {l.row("B.esp"), l.row("C.esp")}, 3) == 3);
  CHECK(land(l, {l.row("D.esp"), l.row("E.esp")}, 1) == 1);
  CHECK(land(l, {l.row("C.esp"), l.row("A.esp")}, 3) == 3);
  // drop semantics are unchanged
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("A.esp")}, 5) == 4);
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("A.esp")}, 1) == 0);
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("C.esp")}, 3) == 2);  // dropped right after itself: stays
  CHECK(PluginOrder::batchTarget(l.esps, {l.row("D.esp")}, 2) == 2);  // moving up takes none off
}

void testNormalize()
{
  std::vector<Esp> v(5);
  v[0].name = "zeta.esp";  v[0].priority = 7;
  v[1].name = "Alpha.esp"; v[1].priority = 7;   // ties by name, ignoring case
  v[2].name = "new.esp";   v[2].priority = -1;  // none: last
  v[3].name = "mid.esp";   v[3].priority = 2;
  v[4].name = "Newer.esp"; v[4].priority = -1;
  PluginOrder::normalizePriorities(v);
  CHECK(v[3].priority == 0);
  CHECK(v[1].priority == 1);
  CHECK(v[0].priority == 2);
  CHECK(v[2].priority == 3);  // "new.esp" before "Newer.esp": '.' sorts before 'e'
  CHECK(v[4].priority == 4);
  std::set<int> seen;
  for (const Esp& e : v) seen.insert(e.priority);
  CHECK(seen.size() == 5 && *seen.begin() == 0 && *seen.rbegin() == 4);

  std::vector<Esp> none;
  PluginOrder::normalizePriorities(none);
  CHECK(none.empty());
}

void testLoadOrder()
{
  {
    List l = basicList();
    PluginOrder::applyLoadOrder(l.esps, l.byName,
                                {"skyrim.ESM", "C.esp", "Update.esm", "Missing.esp"});
    l.reindex();
    // the listed ones by the list (names ignore case; the missing one is skipped),
    // the rest after them in their old order
    CHECK((l.order() == QStringList{"Skyrim.esm", "C.esp", "Update.esm", "A.esp", "B.esp"}));
    CHECK(l.consistent());
  }
  {
    // an empty list leaves the order as it was
    List l = basicList();
    const QStringList before = l.order();
    PluginOrder::applyLoadOrder(l.esps, l.byName, {});
    l.reindex();
    CHECK(l.order() == before);
  }
  {
    // a plugin named twice in the list is placed once and the others still
    // get priorities 0..n-1 without a gap
    List l = basicList();
    PluginOrder::applyLoadOrder(l.esps, l.byName, {"C.esp", "A.esp", "C.esp"});
    l.reindex();
    CHECK(l.consistent());
    CHECK((l.order().mid(0, 2) == QStringList{"C.esp", "A.esp"}));
  }
  {
    // unlisted plugins without a priority (a new one) come last, by name
    List l = basicList();
    l.add("Zed.esp");
    l.add("Bee.esp");
    l.esps[l.row("Zed.esp")].priority = -1;
    l.esps[l.row("Bee.esp")].priority = -1;
    PluginOrder::applyLoadOrder(l.esps, l.byName, {"B.esp"});
    l.reindex();
    CHECK(l.order().first() == "B.esp");
    CHECK((l.order().mid(5) == QStringList{"Bee.esp", "Zed.esp"}));
    CHECK(l.consistent());
  }
}

void testRelationships()
{
  {
    // plain plugins above the masters, and a child before its master
    List l;
    l.add("A.esp");
    l.add("Skyrim.esm", true);
    l.add("B.esp");
    l.add("C.esm", true);
    l.esps[l.row("A.esp")].masters.insert("B.esp");
    int moves = 0;
    const bool moved = PluginOrder::fixRelationships(
        l.esps, l.byPriority, l.byName, [&](int, int, int) { ++moves; });
    CHECK(moved);
    CHECK(moves > 0);
    CHECK(l.consistent());
    CHECK(l.prio("Skyrim.esm") < l.prio("A.esp"));
    CHECK(l.prio("C.esm") < l.prio("A.esp"));
    CHECK(l.prio("C.esm") < l.prio("B.esp"));
    CHECK(l.prio("B.esp") < l.prio("A.esp"));
  }
  {
    // masters below plain plugins keep the order they had among themselves
    List l;
    l.add("P.esm", true);
    for (int i = 0; i < 30; ++i) {
      l.add(QString("Plain%1.esp").arg(i));
    }
    QStringList masters{"P.esm"};
    for (int i = 0; i < 8; ++i) {
      masters << QString("M%1.esm").arg(i);
      l.add(masters.back(), true);
    }
    CHECK(PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName, {}));
    CHECK(l.consistent());
    CHECK(l.order().mid(0, 9) == masters);
    // a new one, at the end: after the others
    l.add("New.esm", true);
    CHECK(PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName, {}));
    CHECK(l.order().mid(0, 10) == masters + QStringList{"New.esm"});
    // one the user puts on another master still takes its place
    CHECK(l.move("New.esm", 2) == 2);
  }
  {
    // already right: nothing moves and nothing is told
    List l = basicList();
    int moves = 0;
    CHECK(!PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName,
                                         [&](int, int, int) { ++moves; }));
    CHECK(moves == 0);
  }
  {
    // masters that loop (A needs B, B needs A) end the fix anyway, and the list
    // stays a permutation
    List l = basicList();
    l.esps[l.row("A.esp")].masters.insert("B.esp");
    l.esps[l.row("B.esp")].masters.insert("A.esp");
    PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName, {});
    CHECK(l.consistent());
  }
  {
    // two plugins with the same priority are visited by name, whatever the vector's order
    List l = basicList();
    l.esps[l.row("C.esp")].priority = l.esps[l.row("B.esp")].priority;
    CHECK(!PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName, {}));
  }
  {
    // a master that isn't installed is ignored
    List l = basicList();
    l.esps[l.row("A.esp")].masters.insert("Gone.esm");
    CHECK(!PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName, {}));
  }
  {
    // the same result whatever the vector's order (the rows come from a hash map)
    std::mt19937 rng(7);
    QStringList first;
    for (int round = 0; round < 12; ++round) {
      std::vector<QString> names{"A.esp", "B.esp", "C.esp", "S.esm", "T.esm", "D.esp"};
      std::shuffle(names.begin(), names.end(), rng);
      List l;
      for (const QString& n : names) {
        l.add(n, n.endsWith(".esm"));
      }
      // an order the priorities don't give: the same everywhere
      const std::vector<QString> wanted{"D.esp", "A.esp", "T.esm", "C.esp", "S.esm", "B.esp"};
      for (int i = 0; i < 6; ++i) {
        l.esps[l.row(wanted[i])].priority = i;
      }
      l.reindex();
      l.esps[l.row("C.esp")].masters.insert("D.esp");
      PluginOrder::fixRelationships(l.esps, l.byPriority, l.byName, {});
      CHECK(l.consistent());
      if (round == 0) {
        first = l.order();
      } else {
        CHECK(l.order() == first);
      }
    }
  }
}

void testIndexes()
{
  {
    List l;
    l.add("Skyrim.esm", true);
    l.add("Off.esp");
    l.add("A.esp");
    l.esps[l.row("Off.esp")].enabled = false;
    PluginOrder::assignIndexes(l.esps, l.byPriority, false, false);
    CHECK(l.esps[0].index == "00");
    CHECK(l.esps[1].index.isEmpty());  // disabled: none
    CHECK(l.esps[2].index == "01");    // and it takes no index
  }
  {
    List l;
    l.add("Skyrim.esm", true);
    l.add("L.esl", true);
    l.esps[1].hasLightExtension = true;
    l.add("F.esp");
    l.esps[2].isLightFlagged = true;
    l.add("A.esp");
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, false);
    CHECK(l.esps[0].index == "00");
    CHECK(l.esps[1].index == "FE:000");
    CHECK(l.esps[2].index == "FE:001");
    CHECK(l.esps[3].index == "01");  // lights take no regular index
    // a game without light plugins gives the same files regular ones
    PluginOrder::assignIndexes(l.esps, l.byPriority, false, false);
    CHECK(l.esps[1].index == "01");
    CHECK(l.esps[3].index == "03");
  }
  {
    // 256 regular plugins are too many where lights exist (FE is theirs)
    List l;
    for (int i = 0; i < 260; ++i) {
      l.add(QString("p%1.esp").arg(i));
    }
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, false);
    CHECK(!l.esps[0xFD].overIndexLimit);
    CHECK(l.esps[0xFE].overIndexLimit);
    CHECK(l.esps[0xFE].index == "FE");
    PluginOrder::assignIndexes(l.esps, l.byPriority, false, false);
    CHECK(!l.esps[0xFE].overIndexLimit);
    CHECK(l.esps[0x100].overIndexLimit);
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, true);
    CHECK(!l.esps[0xFC].overIndexLimit);
    CHECK(l.esps[0xFD].overIndexLimit);
  }
  {
    // the 4097th light plugin spills over, flagged
    List l;
    for (int i = 0; i < 4098; ++i) {
      l.add(QString("l%1.esl").arg(i));
      l.esps.back().hasLightExtension = true;
    }
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, false);
    CHECK(l.esps[4095].index == "FE:FFF");
    CHECK(!l.esps[4095].overIndexLimit);
    CHECK(l.esps[4096].index == "FF:000");
    CHECK(l.esps[4096].overIndexLimit);
  }
  {
    // medium plugins: FD:00..FD:FF, then over
    List l;
    for (int i = 0; i < 258; ++i) {
      l.add(QString("m%1.esp").arg(i));
      l.esps.back().isMediumFlagged = true;
    }
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, true);
    CHECK(l.esps[0].index == "FD:00");
    CHECK(l.esps[255].index == "FD:FF");
    CHECK(!l.esps[255].overIndexLimit);
    CHECK(l.esps[256].index == "FE:00");
    CHECK(l.esps[256].overIndexLimit);
    // medium isn't a thing in a game that has none: a regular plugin
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, false);
    CHECK(l.esps[0].index == "00");
  }
  {
    // re-assigning clears a stale flag
    List l = basicList();
    l.esps[0].overIndexLimit = true;
    PluginOrder::assignIndexes(l.esps, l.byPriority, true, true);
    CHECK(!l.esps[0].overIndexLimit);
  }
}

void testLockedLines()
{
  using PluginOrder::parseLockedLine;
  auto a = parseLockedLine("Skyrim.esm|0\r\n");
  CHECK(a && a->name == "Skyrim.esm" && a->priority == 0);
  auto b = parseLockedLine("Mod with spaces.esp | 12 \n");
  CHECK(b && b->name == "Mod with spaces.esp " && b->priority == 12);
  auto u = parseLockedLine(QString::fromUtf8("Ã‘andÃº.esp|3").toUtf8());
  CHECK(u && u->name == QString::fromUtf8("Ã‘andÃº.esp") && u->priority == 3);
  CHECK(!parseLockedLine("# comment|1"));
  CHECK(!parseLockedLine(""));
  CHECK(!parseLockedLine("no separator"));
  CHECK(!parseLockedLine("a|b|c"));
  CHECK(!parseLockedLine("a.esp|x"));  // not a number: not priority 0
  CHECK(!parseLockedLine("a.esp|-1"));
}
}  // namespace

int main()
{
  testSettle();
  testRandomMoves();
  testBatch();
  testFinalPriority();
  testNormalize();
  testLoadOrder();
  testRelationships();
  testIndexes();
  testLockedLines();
  std::printf("pluginorder_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
