// MO2 Revamped: tests for the mod list's rules (modrules.cpp, not shipped):
// what makes a mod a backup, a separator or a reserved name, which renames are
// refused, how a priority change shifts the others and in which order a group
// of mods moves.
// Build and run: run.ps1 in this folder.
#include "modrules.h"

#include <QString>
#include <QStringList>

#include <algorithm>
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <vector>

using namespace ModRules;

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

void testNames()
{
  CHECK(isBackupName("Mod_backup"));
  CHECK(isBackupName("Mod_backup2"));
  CHECK(isBackupName("Mod_backup12"));
  CHECK(isBackupName("_backup"));
  CHECK(!isBackupName("Weapons backup"));
  CHECK(!isBackupName("Mod_backup_final"));
  CHECK(!isBackupName("Mod_backupX"));
  CHECK(!isBackupName("backup"));
  CHECK(!isBackupName(""));

  CHECK(isSeparatorName("Textures_separator"));
  CHECK(isSeparatorName("_separator"));
  CHECK(!isSeparatorName("Textures separator"));
  CHECK(!isSeparatorName("Textures_separator2"));
  CHECK(!isSeparatorName("separator"));

  // the part before the first dot, ignoring case and spaces
  CHECK(isReservedDeviceName("CON"));
  CHECK(isReservedDeviceName("con"));
  CHECK(isReservedDeviceName("nul.txt"));
  CHECK(isReservedDeviceName(" Aux "));
  CHECK(isReservedDeviceName("COM1"));
  CHECK(isReservedDeviceName("lpt3.log"));
  CHECK(!isReservedDeviceName("Console"));
  CHECK(!isReservedDeviceName("My CON"));
  CHECK(!isReservedDeviceName(""));
  CHECK(!isReservedDeviceName(".hidden"));

  const QStringList secondary{"Data2", "Extra"};
  CHECK(isReservedModName("data", {}));
  CHECK(isReservedModName("  DATA ", {}));
  CHECK(isReservedModName("Overwrite", {}));
  CHECK(isReservedModName("extra", secondary));
  CHECK(!isReservedModName("extra", {}));
  CHECK(!isReservedModName("Database", secondary));
}

QStringList mods{"SkyUI", "Weapons Pack", "Textures_separator", "SkyUI_backup"};

void testRename()
{
  auto problem = [](const QString& name, const QString& current = "SkyUI",
                    bool special = false, const QStringList& secondary = {}) {
    return checkRename(name, mods, current, special, secondary).problem;
  };

  CHECK(problem("New Name") == RenameProblem::None);
  // a name differing only in case from the mod's own is a rename, not a clash
  CHECK(problem("skyui") == RenameProblem::None);
  CHECK(problem("SKYUI") == RenameProblem::None);
  // but another mod's name, in any case, is taken
  CHECK(problem("weapons pack") == RenameProblem::InUse);
  CHECK(problem("WEAPONS PACK") == RenameProblem::InUse);
  CHECK(problem("Weapons Pack") == RenameProblem::InUse);

  CHECK(problem("") == RenameProblem::Invalid);
  CHECK(problem("   ") == RenameProblem::Invalid);
  CHECK(problem("CON") == RenameProblem::DeviceName);
  CHECK(problem(" nul.txt") == RenameProblem::DeviceName);
  CHECK(problem("data") == RenameProblem::ReservedName);
  CHECK(problem("Overwrite") == RenameProblem::ReservedName);
  CHECK(problem("Extra", "SkyUI", false, {"extra"}) == RenameProblem::ReservedName);

  // a regular mod can't take a backup's or a separator's name
  CHECK(problem("Other_backup") == RenameProblem::BackupName);
  CHECK(problem("Other_backup3") == RenameProblem::BackupName);
  CHECK(problem("Other_separator") == RenameProblem::SeparatorName);
  // a backup or a separator can keep one
  CHECK(problem("Other_backup", "SkyUI_backup", true) == RenameProblem::None);
  CHECK(problem("Other_separator", "Textures_separator", true) == RenameProblem::None);

  // the name is made a valid folder name (Windows-forbidden characters go)
  const auto fixed = checkRename("a:b?c", mods, "SkyUI", false, {});
  CHECK(fixed.problem == RenameProblem::None);
  CHECK(!fixed.fixed.contains(':') && !fixed.fixed.contains('?'));
  // a name that is another mod's only once fixed is a clash too
  const auto clash = checkRename("Weapons Pack?", mods, "SkyUI", false, {});
  CHECK(clash.problem == RenameProblem::InUse || clash.fixed != "Weapons Pack");
  // a name that is only reserved once fixed
  CHECK(checkRename("data?", mods, "SkyUI", false, {}).problem == RenameProblem::ReservedName);
  CHECK(checkRename("con?", mods, "SkyUI", false, {}).problem != RenameProblem::None);
}

// the profile: priorities 0..n-1 for n regular mods, then one with an automatic
// priority (Overwrite), as Profile keeps them
struct Model
{
  std::vector<int> prio;  // by mod index
  int regular;

  explicit Model(int n, bool overwrite = true) : regular(n)
  {
    for (int i = 0; i < n; ++i) {
      prio.push_back(i);
    }
    if (overwrite) {
      prio.push_back(n);
    }
  }

  std::map<int, unsigned> byPriority() const
  {
    std::map<int, unsigned> m;
    for (unsigned i = 0; i < prio.size(); ++i) {
      m[prio[i]] = i;
    }
    return m;
  }

  // Profile::setModPriority
  bool set(unsigned index, int& newPriority)
  {
    if (static_cast<int>(index) >= regular) {
      return false;
    }
    const auto changes = planMove(byPriority(), prio[index], newPriority, regular, index);
    for (const auto& c : changes) {
      prio[c.index] = c.priority;
    }
    return !changes.empty();
  }

  // the mods in priority order
  std::vector<int> order() const
  {
    std::vector<int> o(prio.size());
    for (unsigned i = 0; i < prio.size(); ++i) {
      o[prio[i]] = static_cast<int>(i);
    }
    return o;
  }

  bool valid() const
  {
    std::set<int> seen(prio.begin(), prio.end());
    return seen.size() == prio.size() && *seen.begin() == 0 &&
           *seen.rbegin() == static_cast<int>(prio.size()) - 1;
  }
};

void testPlanMove()
{
  {
    Model m(5);
    int to = 1;
    CHECK(m.set(3, to));  // 3 up to 1
    CHECK((m.order() == std::vector<int>{0, 3, 1, 2, 4, 5}));
    CHECK(m.valid());
  }
  {
    Model m(5);
    int to = 3;
    CHECK(m.set(1, to));  // 1 down to 3
    CHECK((m.order() == std::vector<int>{0, 2, 3, 1, 4, 5}));
    CHECK(to == 3);
  }
  {
    // beyond the regular mods it stops at the last of them, the overwrite stays
    Model m(5);
    int to = 99;
    CHECK(m.set(0, to));
    CHECK(to == 4);
    CHECK((m.order() == std::vector<int>{1, 2, 3, 4, 0, 5}));
    int below = -7;
    CHECK(m.set(0, below));
    CHECK(below == 0);
    CHECK((m.order() == std::vector<int>{0, 1, 2, 3, 4, 5}));
  }
  {
    // already there: nothing changes, the clamped priority is still reported
    Model m(5);
    int to = 2;
    CHECK(!m.set(2, to));
    int far = 40;
    CHECK(!m.set(4, far));
    CHECK(far == 4);
    CHECK((m.order() == std::vector<int>{0, 1, 2, 3, 4, 5}));
  }
  {
    // the automatic one can't be moved
    Model m(5);
    int to = 0;
    CHECK(!m.set(5, to));
  }
  {
    // a profile with one mod
    Model m(1);
    int to = 3;
    CHECK(!m.set(0, to));
    CHECK(to == 0);
  }
  {
    // randomly: always a permutation, and the moved mod where it was sent
    std::mt19937 rng(99);
    Model m(12);
    bool ok = true;
    for (int i = 0; i < 500; ++i) {
      const unsigned idx = rng() % 12;
      int to             = static_cast<int>(rng() % 16) - 2;
      const int want     = std::min(std::max(to, 0), 11);
      m.set(idx, to);
      ok = ok && m.valid() && m.prio[idx] == want && m.prio[12] == 12;
    }
    CHECK(ok);
  }
}

void testMoveGroup()
{
  auto run = [](Model& m, std::vector<int> group, int target,
                std::vector<std::pair<int, int>>* moves = nullptr) {
    moveGroup(
        group, target, [&](int i) { return m.prio[i]; },
        [&](int i, int& p) { return m.set(i, p); },
        [&](int i, int, int) {
          if (moves) {
            moves->push_back({i, m.prio[i]});
          }
        });
  };
  {
    // two mods dropped above everything, in their own order
    Model m(8);
    run(m, {5, 3}, 0);
    CHECK((m.order() == std::vector<int>{3, 5, 0, 1, 2, 4, 6, 7, 8}));
    CHECK(m.valid());
  }
  {
    // two mods dropped below the last regular one (the drop at "the end")
    Model m(8);
    run(m, {1, 4}, 8);
    CHECK((m.order() == std::vector<int>{0, 2, 3, 5, 6, 7, 1, 4, 8}));
    CHECK(m.valid());
  }
  {
    // the drop row is the one the group lands before: mods 0 and 1 moving down
    // to row 4 end up right above the mod that was there
    Model m(8);
    run(m, {0, 1}, 4);
    CHECK((m.order() == std::vector<int>{2, 3, 0, 1, 4, 5, 6, 7, 8}));
  }
  {
    // a group split by the drop point: one goes up, one goes down
    Model m(8);
    run(m, {1, 6}, 4);
    CHECK(m.valid());
    // 1 lands above the mod that was at 4, 6 lands right before it
    const auto o = m.order();
    CHECK(std::find(o.begin(), o.end(), 1) < std::find(o.begin(), o.end(), 6));
  }
  {
    // a mod dropped where it already is doesn't move
    Model m(6);
    std::vector<std::pair<int, int>> moves;
    run(m, {2}, 2, &moves);
    CHECK(moves.empty());
    CHECK((m.order() == std::vector<int>{0, 1, 2, 3, 4, 5, 6}));
  }
  {
    // a group containing the overwrite does not move it
    Model m(6);
    run(m, {1, 6}, 0);
    CHECK(m.valid());
    CHECK(m.prio[6] == 6);
    CHECK(m.prio[1] == 0);
  }
  {
    // random groups: always a permutation, the group stays in relative order
    std::mt19937 rng(5);
    bool ok = true;
    for (int round = 0; round < 300; ++round) {
      Model m(10);
      std::set<int> picked;
      const int k = 1 + static_cast<int>(rng() % 4);
      while (static_cast<int>(picked.size()) < k) {
        picked.insert(static_cast<int>(rng() % 10));
      }
      std::vector<int> group(picked.begin(), picked.end());
      std::vector<int> before = m.order();
      std::vector<int> relative;
      for (int i : before) {
        if (picked.count(i)) relative.push_back(i);
      }
      const int target = static_cast<int>(rng() % 11);
      run(m, group, target);
      std::vector<int> after;
      for (int i : m.order()) {
        if (picked.count(i)) after.push_back(i);
      }
      ok = ok && m.valid() && after == relative;
      // and together, one next to the other
      int first = -1, last = -1, n = 0;
      const auto o = m.order();
      for (int pos = 0; pos < static_cast<int>(o.size()); ++pos) {
        if (picked.count(o[pos])) {
          if (first < 0) first = pos;
          last = pos;
          ++n;
        }
      }
      ok = ok && (last - first + 1 == n);
    }
    CHECK(ok);
  }
}

void testShiftOrder()
{
  const std::vector<int> prio{4, 0, 2, 1, 3};
  auto of = [&](int i) { return prio[i]; };
  // shifting down in priority number: the lowest first
  CHECK((shiftOrder({0, 1, 2}, -1, of) == std::vector<int>{1, 2, 0}));
  // shifting up: the highest first
  CHECK((shiftOrder({0, 1, 2}, 1, of) == std::vector<int>{0, 2, 1}));
  CHECK(shiftOrder({}, 1, of).empty());

  // shifted one by one in that order, a block moves as a block
  Model m(6);
  const auto moved = shiftOrder({1, 2, 3}, 1, [&](int i) { return m.prio[i]; });
  for (int i : moved) {
    int p = m.prio[i] + 1;
    m.set(i, p);
  }
  CHECK((m.order() == std::vector<int>{0, 4, 1, 2, 3, 5, 6}));
}
}  // namespace

int main()
{
  testNames();
  testRename();
  testPlanMove();
  testMoveGroup();
  testShiftOrder();
  std::printf("modrules_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
