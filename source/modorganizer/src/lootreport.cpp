// MO2 Revamped: how LOOT's dirty and clean plugin records read to the user, moved out of
// loot.cpp (which needs OrganizerCore) so the plugin list's tool tips can be tested
#include "loot.h"
#include "lootreporttext.h"

QString Loot::Dirty::toString(bool isClean) const
{
  if (isClean) {
    return QObject::tr("Verified clean by %1")
        .arg(cleaningUtility.isEmpty() ? "?" : cleaningUtility);
  }

  QString s = cleaningString();

  if (!info.isEmpty()) {
    s += " " + info;
  }

  return s;
}

QString Loot::Dirty::toMarkdown(bool isClean) const
{
  if (isClean || info.isEmpty()) {
    return LootReportText::escape(toString(isClean));
  }
  return LootReportText::escape(cleaningString()) + " " + LootReportText::message(info);
}

QString Loot::Dirty::cleaningString() const
{
  return QObject::tr("%1 found %2 ITM record(s), %3 deleted reference(s) and %4 "
                     "deleted navmesh(es).")
      .arg(cleaningUtility.isEmpty() ? "?" : cleaningUtility, QString::number(itm),
           QString::number(deletedReferences), QString::number(deletedNavmesh));
}
