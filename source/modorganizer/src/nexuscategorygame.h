#pragma once

#include <QStringList>

namespace NexusCategoryGame
{
// The same category number has different meanings on different game pages.
// Only games without their own page inherit their primary source's catalogue.
template <class Game>
bool matches(const Game* managed, const QString& source)
{
  if (source.isEmpty()) {
    return true;  // Legacy downloads in the current instance.
  }
  if (!managed) {
    return false;
  }
  const auto same = [&](const QString& name) {
    return !name.isEmpty() && source.compare(name, Qt::CaseInsensitive) == 0;
  };
  if (same(managed->gameShortName()) || same(managed->gameName())) {
    return true;
  }
  const auto domain = managed->gameNexusName();
  if (!domain.isEmpty()) {
    return same(domain);
  }
  const auto sources = managed->primarySources() + managed->validShortNames();
  return !sources.isEmpty() && same(sources.front());
}
}  // namespace NexusCategoryGame
