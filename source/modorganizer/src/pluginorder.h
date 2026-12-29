#ifndef MODORGANIZER_PLUGINORDER_H
#define MODORGANIZER_PLUGINORDER_H

#include <QByteArray>
#include <QList>
#include <QString>

#include <algorithm>
#include <climits>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

// MO2 Revamped: the rules that order the plugin list, kept apart from the model so
// they can be tested without widgets. They work on any plugin record with the
// members of PluginList::ESPInfo (name, priority, masters, forceLoaded,
// hasLightExtension, hasMasterExtension, isMasterFlagged, ...), a vector of
// them, a vector of rows by priority and a case-insensitive map from names to
// rows, so PluginList and the tests share the one implementation.
namespace PluginOrder
{

template <class E>
bool isMasterLike(const E& e)
{
  return e.isMasterFlagged || e.hasLightExtension || e.hasMasterExtension;
}

// where a plugin moved to `requested` really ends up: inside the list, masters
// above the other plugins, after the primary plugins, below its own masters and
// above its children
template <class E, class NameMap>
int settledPriority(const std::vector<E>& esps, const std::vector<int>& byPriority,
                    const NameMap& byName, int row, int requested)
{
  const int count = static_cast<int>(byPriority.size());
  int target      = requested;

  if (target < 0)
    target = 0;
  else if (target >= count)
    target = count - 1;

  if (!isMasterLike(esps[row])) {
    // don't allow esps to be moved above esms
    while (target < count - 1 && isMasterLike(esps.at(byPriority.at(target)))) {
      ++target;
    }
  } else {
    // don't allow esms to be moved below esps
    const int asked = target;
    while (target > 0 && !isMasterLike(esps.at(byPriority.at(target)))) {
      --target;
    }
    // MO2 Revamped: one coming up from among the esps goes after the last esm, not
    // before it: with many esps on top, that put the first esm last (MO2 2215)
    if (target < asked && target < esps.at(row).priority &&
        isMasterLike(esps.at(byPriority.at(target)))) {
      ++target;
    }
    // also don't allow "regular" esms to be moved above primary plugins
    while (target < count - 1 && esps.at(byPriority.at(target)).forceLoaded) {
      ++target;
    }
  }

  const int oldPriority = esps.at(row).priority;
  if (target < oldPriority) {  // moving up
    // don't allow plugins to be moved above their masters
    for (const auto& master : esps[row].masters) {
      auto iter = byName.find(master);
      if (iter != byName.end()) {
        const int masterPriority = esps[iter->second].priority;
        if (masterPriority >= target) {
          target = masterPriority + 1;
        }
      }
    }
  } else if (target > oldPriority) {  // moving down
    // don't allow masters to be moved below their children
    for (int i = oldPriority + 1; i <= target; i++) {
      const E& other = esps.at(byPriority.at(i));
      for (const auto& master : other.masters) {
        if (master.compare(esps[row].name, Qt::CaseInsensitive) == 0) {
          target = other.priority - 1;
          break;
        }
      }
    }
  }
  return target;
}

// puts the row at that priority, shifting those in between by one and keeping
// the rows by priority in step; false when it was there already
template <class E>
bool applyMove(std::vector<E>& esps, std::vector<int>& byPriority, int row, int target)
{
  const int oldPriority = esps.at(row).priority;
  if (target == oldPriority) {
    return false;
  }
  if (target > oldPriority) {
    // the gap we left is in lower priorities
    for (int i = oldPriority + 1; i <= target; ++i) {
      --esps.at(byPriority.at(i)).priority;
    }
    for (int i = oldPriority; i < target; ++i) {
      byPriority.at(i) = byPriority.at(i + 1);
    }
  } else {
    for (int i = target; i < oldPriority; ++i) {
      ++esps.at(byPriority.at(i)).priority;
    }
    for (int i = oldPriority; i > target; --i) {
      byPriority.at(i) = byPriority.at(i - 1);
    }
  }
  esps.at(row).priority = target;
  byPriority.at(target) = row;
  return true;
}

// the priority a batch of plugins dropped at `newPriority` is moved to: past
// the force-loaded plugins, inside the list, and one less when any of them
// moves down
template <class E>
int batchTarget(const std::vector<E>& esps, std::vector<int> rows, int newPriority)
{
  int minPriority = INT_MAX;
  int maxPriority = INT_MIN;
  for (const E& e : esps) {
    if (e.forceLoaded) {
      newPriority = std::max(newPriority, e.priority + 1);
    }
    maxPriority = std::max(maxPriority, e.priority + 1);
    minPriority = std::min(minPriority, e.priority);
  }
  newPriority = std::min(newPriority, maxPriority);
  newPriority = std::max(newPriority, minPriority);

  std::sort(rows.begin(), rows.end(),
            [&esps](int a, int b) { return esps[a].priority < esps[b].priority; });
  for (int row : rows) {
    if (esps[row].priority < newPriority) {
      --newPriority;
      break;
    }
  }
  return newPriority;
}

// the drop position that moves a batch so its first plugin ends at `finalPriority`
// (what the "Send to > Priority..." dialog asks for; batchTarget has drop
// semantics and subtracts one when something moves down)
template <class E>
int dropForFinalPriority(const std::vector<E>& esps, const std::vector<int>& rows,
                         int finalPriority)
{
  int minPriority = INT_MAX;
  for (int row : rows) {
    minPriority = std::min(minPriority, esps[row].priority);
  }
  if (finalPriority > minPriority && finalPriority < INT_MAX) {
    return finalPriority + 1;
  }
  return finalPriority;
}

// priorities 0..n-1 in the order they give; those with none (-1) go last, and
// ties by name
template <class E>
void normalizePriorities(std::vector<E>& esps)
{
  std::vector<std::pair<int, int>> prios;
  for (int i = 0; i < static_cast<int>(esps.size()); ++i) {
    int prio = esps[i].priority;
    if (prio == -1) {
      prio = INT_MAX;
    }
    prios.emplace_back(prio, i);
  }
  std::sort(prios.begin(), prios.end(), [&esps](const auto& lhs, const auto& rhs) {
    if (lhs.first != rhs.first) {
      return lhs.first < rhs.first;
    }
    return esps[lhs.second].name.compare(esps[rhs.second].name, Qt::CaseInsensitive) < 0;
  });
  for (int i = 0; i < static_cast<int>(prios.size()); ++i) {
    esps[prios[i].second].priority = i;
  }
}

// the plugins in the list first, in its order; the others after them in the
// order of their old priorities, then by name
template <class E, class NameMap>
void applyLoadOrder(std::vector<E>& esps, const NameMap& byName,
                    const std::vector<QString>& order)
{
  std::vector<int> oldPriority(esps.size());
  for (int i = 0; i < static_cast<int>(esps.size()); ++i) {
    oldPriority[i]   = esps[i].priority;
    esps[i].priority = -1;
  }
  int maxPriority = 0;
  for (const QString& plugin : order) {
    auto iter = byName.find(plugin);
    // a plugin named twice keeps its first place; a second one left a gap
    if (iter != byName.end() && esps[iter->second].priority == -1) {
      esps[iter->second].priority = maxPriority++;
    }
  }
  std::vector<int> rest;
  for (int i = 0; i < static_cast<int>(esps.size()); ++i) {
    if (esps[i].priority == -1) {
      rest.push_back(i);
    }
  }
  std::sort(rest.begin(), rest.end(), [&](int a, int b) {
    if (oldPriority[a] != oldPriority[b]) {
      return static_cast<unsigned>(oldPriority[a]) < static_cast<unsigned>(oldPriority[b]);
    }
    return esps[a].name.compare(esps[b].name, Qt::CaseInsensitive) < 0;
  });
  for (int i : rest) {
    esps[i].priority = maxPriority++;
  }
}

// masters up top, the others below, and every plugin after its masters; returns
// whether anything moved. onMoved(row, from, to) is told of each move.
template <class E, class NameMap>
bool fixRelationships(std::vector<E>& esps, std::vector<int>& byPriority,
                      const NameMap& byName,
                      const std::function<void(int, int, int)>& onMoved)
{
  int masterCount = 0;
  for (const E& e : esps) {
    if (isMasterLike(e)) {
      masterCount++;
    }
  }

  // by priority, not in the vector's order, which a hash map's seed decides
  const auto visitOrder = [&esps] {
    std::vector<int> rows(esps.size());
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
      rows[i] = i;
    }
    std::sort(rows.begin(), rows.end(), [&esps](int a, int b) {
      if (esps[a].priority != esps[b].priority) {
        return esps[a].priority < esps[b].priority;
      }
      return esps[a].name.compare(esps[b].name, Qt::CaseInsensitive) < 0;
    });
    return rows;
  };

  bool moved      = false;
  bool changed    = false;
  const auto move = [&](int row, int wanted) {
    const int from   = esps[row].priority;
    const int target = settledPriority(esps, byPriority, byName, row, wanted);
    if (applyMove(esps, byPriority, row, target)) {
      changed = true;
      if (onMoved) {
        onMoved(row, from, target);
      }
    }
    moved = true;
  };

  // a plugin can't go below its own child, which may not have moved yet: it was left among the
  // masters. The plugins are looked at again until none moves (each pass settles at least one
  // more, so there are no more passes than plugins)
  for (std::size_t pass = 0; pass <= esps.size(); ++pass) {
    changed = false;
    for (int i : visitOrder()) {
      const E& plugin = esps[i];
      if (isMasterLike(plugin)) {
        if (plugin.priority > masterCount) {
          move(i, masterCount + 1);
        }
      } else if (plugin.priority < masterCount) {
        move(i, masterCount + 1);
      }
    }
    if (!changed) {
      break;
    }
  }

  for (int i : visitOrder()) {
    int wanted = esps[i].priority;
    for (const auto& master : esps[i].masters) {
      auto iter = byName.find(master);
      if (iter != byName.end()) {
        wanted = std::max(wanted, esps[iter->second].priority);
      }
    }
    if (wanted != esps[i].priority) {
      move(i, wanted);
    }
  }
  return moved;
}

// the load order index text of each plugin ("0A", "FE:001", "FD:00") by priority,
// and whether it is past what the game takes; none for disabled plugins
template <class E>
void assignIndexes(std::vector<E>& esps, const std::vector<int>& byPriority,
                   bool lightSupported, bool mediumSupported)
{
  int numESLs    = 0;
  int numESHs    = 0;
  int numSkipped = 0;

  // the first index regular plugins can't have
  const int regularLimit = mediumSupported ? 0xFD : lightSupported ? 0xFE : 0xFF;

  for (int l = 0; l < static_cast<int>(esps.size()); ++l) {
    E& e             = esps[byPriority.at(l)];
    e.overIndexLimit = false;
    if (!e.enabled) {
      e.index = QString();
      ++numSkipped;
      continue;
    }
    if (mediumSupported && e.isMediumFlagged) {
      const int pos = 253 + (numESHs / 256);
      e.index       = QString("%1:%2")
                    .arg(pos, 2, 16, QChar('0'))
                    .arg(numESHs % 256, 2, 16, QChar('0'))
                    .toUpper();
      // the game takes 256 medium plugins
      e.overIndexLimit = numESHs >= 256;
      ++numESHs;
    } else if (lightSupported && (e.hasLightExtension || e.isLightFlagged)) {
      const int pos = 254 + (numESLs / 4096);
      e.index       = QString("%1:%2")
                    .arg(pos, 2, 16, QChar('0'))
                    .arg(numESLs % 4096, 3, 16, QChar('0'))
                    .toUpper();
      // and 4096 light ones
      e.overIndexLimit = numESLs >= 4096;
      ++numESLs;
    } else {
      const int regularIndex = l - numESHs - numESLs - numSkipped;
      e.index                = QString("%1").arg(regularIndex, 2, 16, QChar('0')).toUpper();
      e.overIndexLimit       = regularIndex >= regularLimit;
    }
  }
}

// a line of the locked order file, "name|priority"; none for comments, lines
// without two fields and negative priorities
struct LockedLine
{
  QString name;
  int priority;
};

inline std::optional<LockedLine> parseLockedLine(const QByteArray& line)
{
  if (line.size() <= 0 || line.at(0) == '#') {
    return std::nullopt;
  }
  const QList<QByteArray> fields = line.split('|');
  if (fields.count() != 2) {
    return std::nullopt;
  }
  bool numeric       = false;
  const int priority = fields.at(1).trimmed().toInt(&numeric);
  // "x" is no priority; toInt() took it for 0, the first place
  if (!numeric || priority < 0) {
    return std::nullopt;
  }
  return LockedLine{QString::fromUtf8(fields.at(0)), priority};
}

}  // namespace PluginOrder

#endif  // MODORGANIZER_PLUGINORDER_H
