// MO2 Revamped: tests for lootrun.cpp (not shipped): the plugin list is saved first, a sort
// that doesn't start leaves no sorted load order behind, the window's answer decides how it
// ends, errors are reported, and Tester mode notes the sort.
//
// lootrun.cpp is part of this translation unit: the core, LOOT, its window and its host are
// stand-ins made here; testerevents.cpp and uibase are real. Message boxes only (private
// desktop).
// Build and run: coverage.ps1 -Only organizer -OnlyTests lootrun_test
#define ORGANIZERCORE_H
#define MODORGANIZER_LOOTDIALOG_H

#include "loot.h"
#include "organizerloothost.h"
#include "usvfsconnector.h"

#include <QFile>
#include <QStringList>

#include <stdexcept>

namespace fake
{
inline QStringList calls;
inline int start      = 1;  // 0: doesn't start, 1: starts, 2: usvfs fails, 3: fails
inline int answer     = 1;
inline bool finished  = true;
inline QString sorted;
}  // namespace fake

class OrganizerCore
{
public:
  void savePluginList() { fake::calls << "save"; }
};

class LootDialog
{
public:
  LootDialog(QWidget*, OrganizerCore&, Loot&) { fake::calls << "dialog"; }
  void exec() { fake::calls << "exec"; }
  int result() const { return fake::answer; }
};

#include "lootrun.cpp"

#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include <QApplication>

void setExceptionHandlers() {}

// ---------------------------------------------------------------- stand-ins

class AsyncPipe
{};

Loot::Loot(ILootHost& host) : m_host(host), m_cancel(false), m_result(false)
{
  fake::calls << "loot";
}

Loot::~Loot()
{
  fake::calls << "loot.end";
}

bool Loot::start(QWidget*, bool didUpdateMasterList)
{
  fake::calls << QString("start %1").arg(didUpdateMasterList);
  if (fake::start == 2) {
    throw UsvfsConnectorException("usvfs said no");
  }
  if (fake::start == 3) {
    throw std::runtime_error("no lootcli");
  }
  return fake::start == 1;
}

QString lootSortedLoadOrderPath(const ILootHost&)
{
  return fake::sorted;
}

bool finishLootRun(ILootHost&, bool lootSucceeded)
{
  fake::calls << QString("finish %1").arg(lootSucceeded);
  return fake::finished;
}

OrganizerLootHost::OrganizerLootHost(OrganizerCore& core) : m_core(core) {}
QString OrganizerLootHost::profilePath() const
{
  return {};
}
QString OrganizerLootHost::reportPath() const
{
  return {};
}
void OrganizerLootHost::prepareVFS() {}
std::vector<QString> OrganizerLootHost::enabledPlugins() const
{
  return {};
}
lootcli::LogLevels OrganizerLootHost::lootLogLevel() const
{
  return lootcli::LogLevels::Info;
}
QString OrganizerLootHost::language() const
{
  return {};
}
QString OrganizerLootHost::lootGameName() const
{
  return {};
}
QString OrganizerLootHost::gameDirectory() const
{
  return {};
}
HANDLE OrganizerLootHost::startLootcli(QWidget*, const spawn::SpawnParameters&)
{
  return nullptr;
}

int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  kit::redirect(argc, argv);
  const QString root = kit::scratch("lootrun");
  kit::captureLog("lootrun_test");
  TesterEvents::setDirectory(root + "/tester");
  TesterEvents::setActive(true);
  fake::sorted = root + "/sorted.txt";
  OrganizerCore core;
  const auto run = [&](int start, bool updated) {
    fake::calls.clear();
    fake::start = start;
    TesterEvents::resetCountsForTest();
    return runLoot(nullptr, core, updated);
  };
  const auto events = [&] {
    return kit::read(TesterEvents::eventsFile());
  };

  // sorted
  CHECK(run(1, true));
  CHECK(fake::calls == (QStringList{"save", "loot", "dialog", "start 1", "exec",
                                    "finish 1", "loot.end"}));
  CHECK(events().contains("plugins.loot_sort") && events().contains("\"sorted\""));

  // closed, or the end of it fails
  fake::answer   = 0;
  fake::finished = false;
  CHECK(!run(1, false));
  CHECK(fake::calls.contains("start 0") && fake::calls.contains("finish 0"));
  CHECK(events().contains("not sorted (failed or closed)"));

  // it doesn't start: no sorted load order stays
  kit::write(fake::sorted);
  CHECK(!run(0, false));
  CHECK(!QFile::exists(fake::sorted));
  CHECK(!fake::calls.contains("exec"));

  kit::DialogCloser dialogs;
  CHECK(!run(2, false));
  CHECK(kit::logHas("usvfs said no"));
  CHECK(dialogs.texts.empty());
  CHECK(!run(3, false));
  CHECK(dialogs.texts.size() == 1 && dialogs.texts[0].contains("failed to run loot: no lootcli"));

  TesterEvents::setActive(false);
  return kit::finish("lootrun_test");
}
