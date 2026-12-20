// MO2 Revamped: a real Qt plugin DLL for plugincontainer_test (not shipped): a tool, or with
// PLUGIN_GAME a game plugin, made of the fake plugin classes of plugincontainer_plugins.h.
// coverage.ps1 builds both (tool_plugin.dll, game_plugin.dll).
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
