// MO2 Revamped: the window of a Wabbajack list (wabbajackdialog.cpp, not shipped):
// closing it. The real window over a list that can't be read, so nothing is
// downloaded or installed. The core gives its settings and no download manager;
// every other stand-in is never reached, and says so if it is.
// Build and run: coverage.ps1 -Only organizer -OnlyTests wabbajackdialog_test
#include "wabbajackdialog.h"

#include "createinstancedialog.h"
#include "instancemanager.h"
#include "organizercore.h"
#include "plugincontainer.h"
#include "selfupdater.h"
#include "settings.h"
#include "shared/util.h"
#include "testkit.h"
#include "testlog.h"
#include "wabbajackinstance.h"

#include <QApplication>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QTest>

#include <cstdlib>

namespace
{
Settings* g_settings = nullptr;

// a stand-in that was reached after all: said, as the test ends there
[[noreturn]] void unreached(const char* what)
{
  std::printf("FAIL unreached stand-in called: %s\n", what);
  std::fflush(stdout);
  std::abort();
}
}

void setExceptionHandlers() {}

Settings& OrganizerCore::settings()
{
  return *g_settings;
}

// the window asks for the instance's downloads folder: there is no manager here
DownloadManager* OrganizerCore::downloadManager()
{
  return nullptr;
}
// never reached: they belong to a list that was read and to its install
MOBase::IPluginGame const* OrganizerCore::managedGame() const
{
  unreached(__FUNCTION__);
}
PluginContainer& OrganizerCore::pluginContainer() const
{
  unreached(__FUNCTION__);
}
bool PluginContainer::isEnabled(MOBase::IPlugin*) const
{
  unreached(__FUNCTION__);
}
bool PluginContainer::isEnabled(QString const&) const
{
  unreached(__FUNCTION__);
}
UpdateChannel SelfUpdater::buildChannel()
{
  unreached(__FUNCTION__);
}
bool ExitModOrganizer(ExitFlags)
{
  unreached(__FUNCTION__);
}
bool ModOrganizerExiting()
{
  unreached(__FUNCTION__);
}
bool ModOrganizerCanCloseNow()
{
  unreached(__FUNCTION__);
}
// the queue's constructor for the running MO2 (it makes the real host, which needs
// the organizer): defining it here would need the queue's private types
extern "C" void unreachedDownloadQueue()
{
  unreached(__FUNCTION__);
}
#pragma comment(linker, "/alternatename:??0DownloadQueue@Wabbajack@@QEAA@V?$shared_ptr@$$CBUModList@Wabbajack@@@std@@VQString@@PEAVQObject@@@Z=unreachedDownloadQueue")
QString InstanceManager::globalInstancesRootPath() const
{
  unreached(__FUNCTION__);
}
InstanceManager& InstanceManager::singleton()
{
  unreached(__FUNCTION__);
}
QString InstanceManager::instancePath(const QString&) const
{
  unreached(__FUNCTION__);
}
std::vector<QString> InstanceManager::globalInstancePaths() const
{
  unreached(__FUNCTION__);
}
std::vector<QString> InstanceManager::portableInstancePaths() const
{
  unreached(__FUNCTION__);
}
void InstanceManager::setCurrentInstance(const Instance&)
{
  unreached(__FUNCTION__);
}

#include "no_current_instance.inc"

Instance::Instance(QString, bool, QString)
{
  unreached(__FUNCTION__);
}
bool CreateInstanceDialog::createInstance(const CreationInfo&,
                                          const std::function<void(QString)>&)
{
  unreached(__FUNCTION__);
}
CreateInstanceDialog::CreationInfo
CreateInstanceDialog::globalCreationInfo(const QString&, MOBase::IPluginGame*,
                                         const QString&, const QString&,
                                         const ProfileSettings&)
{
  unreached(__FUNCTION__);
}
void Wabbajack::writeInstanceInfo(const QString&, const InstanceInfo&)
{
  unreached(__FUNCTION__);
}

namespace
{
QString g_list;

// the window, shown, once it has read (and refused) its list
QPointer<WabbajackDialog> openWindow(OrganizerCore& core)
{
  QPointer<WabbajackDialog> window = new WabbajackDialog(core, g_list);
  window->show();
  kit::logLines().clear();
  CHECK(QTest::qWaitFor(
      [] {
        return kit::logHas("can't be read");
      },
      15000));
  CHECK(window != nullptr && window->isVisible());
  CHECK(window != nullptr && !window->isRunning());
  return window;
}

// closed windows delete themselves (WA_DeleteOnClose)
bool gone(const QPointer<WabbajackDialog>& window)
{
  return QTest::qWaitFor(
      [&] {
        return window.isNull();
      },
      3000);
}

void closing(OrganizerCore& core)
{
  // the Close button
  auto window = openWindow(core);
  auto* button =
      window->findChild<QPushButton*>(QStringLiteral("wabbajackClose"));
  CHECK(button != nullptr);
  button->click();
  CHECK(gone(window));
  delete window.data();

  // Escape
  window = openWindow(core);
  QTest::keyClick(window.data(), Qt::Key_Escape);
  CHECK(gone(window));
  delete window.data();

  // close(), as MO2 calls it when it quits
  window = openWindow(core);
  window->close();
  CHECK(gone(window));
  delete window.data();

  // reject(), as a dialog's own keys and buttons call it
  window = openWindow(core);
  static_cast<QDialog*>(window.data())->reject();
  CHECK(gone(window));
  delete window.data();
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QStandardPaths::setTestModeEnabled(true);
  kit::captureLog("wabbajackdialog_test");
  // the test goes on after its last window closes
  app.setQuitOnLastWindowClosed(false);

  const QString root = kit::scratch("wabbajackdialog");
  Settings settings(root + "/ModOrganizer.ini", true);
  g_settings = &settings;
  g_list     = root + "/not-a-list.wabbajack";
  kit::write(g_list, "this is no zip");

  // only the stand-ins above are called on the core: nothing of it is made
  alignas(16) static char memory[64];
  closing(*reinterpret_cast<OrganizerCore*>(memory));

  return kit::finish("wabbajackdialog_test");
}
