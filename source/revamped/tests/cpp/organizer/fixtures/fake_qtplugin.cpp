// MO2 Revamped: real Qt plugin DLLs for plugincontainer_test (not shipped).
// coverage.ps1 builds a tool, a game and an installer from plugincontainer_plugins.h.
#include "plugincontainer_plugins.h"

#ifdef PLUGIN_GAME
class DllPlugin : public ptest::Game
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID "mo2r.test.game")
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginGame)
public:
  // a test can give it another name, or a master (which no stand-in can describe)
  DllPlugin()
  {
    c.name   = qEnvironmentVariable("MO2R_DLL_GAME_NAME", QStringLiteral("DllGame"));
    c.master = qEnvironmentVariable("MO2R_DLL_GAME_MASTER");
    // and make it refuse to initialize (gamestub_test)
    c.initOk = !qEnvironmentVariableIsSet("MO2R_DLL_GAME_INIT_FAIL");
  }
};
#elif defined(PLUGIN_FOMOD)
// Only the IID and installer interface matter to the recovery path.
class DllPlugin : public ptest::Installer
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID "org.tannin.InstallerFomod")
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginInstaller)
public:
  DllPlugin() { c.name = QStringLiteral("DllFomod"); }
};
#else
class DllPlugin : public ptest::Tool
{
  Q_OBJECT
  Q_PLUGIN_METADATA(IID "mo2r.test.tool")
  Q_INTERFACES(MOBase::IPlugin MOBase::IPluginTool)
public:
  DllPlugin() { c.name = QStringLiteral("DllTool"); }
};
#endif

#include "fake_qtplugin.moc"
