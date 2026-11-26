// MO2 Revamped: runs LOOT with its window for the running program, moved out of loot.cpp
// (which can then be tested without OrganizerCore and the web view of LootDialog)
#include "loot.h"

#include "lootdialog.h"
#include "organizercore.h"
#include "organizerloothost.h"
#include "testerevents.h"
#include "usvfsconnector.h"
#include <log.h>
#include <report.h>

#include <QElapsedTimer>

using namespace MOBase;

static bool runLootNow(QWidget* parent, OrganizerCore& core, bool didUpdateMasterList);

bool runLoot(QWidget* parent, OrganizerCore& core, bool didUpdateMasterList)
{
  // MO2 Revamped: Tester mode notes the sort and how it ended
  QElapsedTimer timer;
  timer.start();
  const bool ok = runLootNow(parent, core, didUpdateMasterList);
  TesterEvents::record(QStringLiteral("plugins.loot_sort"),
                       ok ? TesterEvents::Result::Ok : TesterEvents::Result::Failed,
                       ok ? QStringLiteral("sorted") : QStringLiteral("not sorted (failed or closed)"),
                       timer.elapsed());
  return ok;
}

static bool runLootNow(QWidget* parent, OrganizerCore& core, bool didUpdateMasterList)
{
  core.savePluginList();

  try {
    OrganizerLootHost host(core);
    Loot loot(host);
    LootDialog dialog(parent, core, loot);

    if (!loot.start(parent, didUpdateMasterList)) {
      QFile::remove(lootSortedLoadOrderPath(host));
      return false;
    }

    dialog.exec();

    return finishLootRun(host, dialog.result());
  } catch (const UsvfsConnectorException& e) {
    log::debug("{}", e.what());
    return false;
  } catch (const std::exception& e) {
    reportError(QObject::tr("failed to run loot: %1").arg(e.what()));
    return false;
  }
}
