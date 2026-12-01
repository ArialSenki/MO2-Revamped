// MO2 Revamped: stand-ins for settingsdialog_test (not shipped), force-included before any
// source of it: the plugin container and its game features, the Nexus interface, its sign-ins
// and key check, the core (only where its dumps go), the mod list (only its column numbers),
// the categories window, the notices and the Theme page's color table. Nothing here reaches
// the network, the browser or the user's own files.
#pragma once

#include <QDialog>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QWidget>

#include <iplugin.h>
#include <iplugingame.h>
#include <pluginrequirements.h>

#include "apiuseraccount.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <typeindex>
#include <vector>

#define PLUGINCONTAINER_H
#define ORGANIZERCORE_H
#define NEXUSINTERFACE_H
#define NXMACCESSMANAGER_H
#define NEXUSOAUTH_H
#define CATEGORIESDIALOG_H
#define MODLIST_H
#define MESSAGEDIALOG_H
#define COLORTABLE_H

class Settings;

// ---- the plugins

// which features the managed game has
class FakeFeatures
{
public:
  std::set<std::type_index> have;

  template <class T>
  const void* gameFeature() const
  {
    return have.count(std::type_index(typeid(T))) != 0 ? this : nullptr;
  }
};

struct FakeRequirements
{
  MOBase::IPlugin* m_master = nullptr;
  std::vector<MOBase::IPlugin*> m_children;
  std::vector<MOBase::IPluginRequirement::Problem> m_problems;
  MOBase::IPlugin* m_proxy = nullptr;
  std::vector<MOBase::IPlugin*> m_proxied;
  // the plugins that need this one; as the real one, only the enabled ones are given
  std::vector<MOBase::IPlugin*> m_dependents;
  bool m_core = false;
  const std::set<MOBase::IPlugin*>* m_disabled = nullptr;

  MOBase::IPlugin* master() const { return m_master; }
  std::vector<MOBase::IPlugin*> children() const { return m_children; }
  std::vector<MOBase::IPluginRequirement::Problem> problems() const
  {
    return m_problems;
  }
  MOBase::IPlugin* proxy() const { return m_proxy; }
  std::vector<MOBase::IPlugin*> proxied() const { return m_proxied; }
  bool isCorePlugin() const { return m_core; }
  std::vector<MOBase::IPlugin*> requiredFor() const
  {
    std::vector<MOBase::IPlugin*> out;
    for (auto* p : m_dependents) {
      if (m_disabled == nullptr || m_disabled->count(p) == 0) {
        out.push_back(p);
      }
    }
    return out;
  }
};

class PluginContainer
{
public:
  FakeFeatures features;
  std::set<MOBase::IPlugin*> disabled;
  std::set<MOBase::IPlugin*> proxies;
  std::map<MOBase::IPlugin*, QString> interfaces;
  mutable std::map<MOBase::IPlugin*, FakeRequirements> required;
  MOBase::IPluginGame* managed = nullptr;
  // every setEnabled(), as "name on" or "name off"
  QStringList changes;

  FakeFeatures& gameFeatures() { return features; }
  // instancemanager.cpp asks for the games
  std::vector<MOBase::IPluginGame*> games;
  template <class T>
  const std::vector<T*>& plugins() const
  {
    return games;
  }
  static QStringList pluginInterfaces()
  {
    return {"Game", "Tool", "Installer", "Proxy", "Diagnose"};
  }
  FakeRequirements& requirements(MOBase::IPlugin* p) const
  {
    FakeRequirements& r = required[p];
    r.m_disabled        = &disabled;
    return r;
  }
  QString topImplementedInterface(MOBase::IPlugin* p) const
  {
    const auto it = interfaces.find(p);
    return it != interfaces.end() ? it->second : QStringLiteral("Tool");
  }
  template <class T>
  bool implementInterface(MOBase::IPlugin* p) const
  {
    if constexpr (std::is_same_v<T, MOBase::IPluginGame>) {
      return dynamic_cast<MOBase::IPluginGame*>(p) != nullptr;
    } else {
      return proxies.count(p) != 0;
    }
  }
  MOBase::IPluginGame* managedGame() const { return managed; }
  bool isEnabled(MOBase::IPlugin* p) const { return disabled.count(p) == 0; }
  // as the real one: turning off turns off what needs it first, when asked
  void setEnabled(MOBase::IPlugin* p, bool enable, bool dependencies = true)
  {
    if (!enable && dependencies) {
      for (auto* d : requirements(p).requiredFor()) {
        setEnabled(d, false, false);
      }
    }
    if (enable) {
      disabled.erase(p);
    } else {
      disabled.insert(p);
    }
    changes << p->name() + (enable ? " on" : " off");
  }
};

// ---- the core, the mod list

class OrganizerCore
{
public:
  static std::wstring getGlobalCoreDumpPath() { return L"C:/mo2r-test/crashDumps"; }
};

class ModList
{
public:
  enum EColumn
  {
    COL_NAME,
    COL_CONFLICTFLAGS,
    COL_FLAGS,
    COL_CONTENT,
    COL_CATEGORY,
    COL_VERSION
  };
};

// ---- windows

class CategoriesDialog
{
public:
  static inline int opened    = 0;
  static inline int committed = 0;
  static inline bool accept   = false;

  explicit CategoriesDialog(QWidget*) {}
  int exec()
  {
    ++opened;
    return accept ? QDialog::Accepted : QDialog::Rejected;
  }
  void commitChanges() { ++committed; }
};

class MessageDialog
{
public:
  static inline QStringList shown;
  static void showMessage(const QString& text, QWidget*, bool = false)
  {
    shown << text;
  }
};

class ColorTable : public QTableWidget
{
public:
  static inline int loaded    = 0;
  static inline int reset     = 0;
  static inline int committed = 0;

  ColorTable(QWidget* parent = nullptr) : QTableWidget(8, 1, parent) {}
  void load(Settings&) { ++loaded; }
  void resetColors() { ++reset; }
  void commitColors() { ++committed; }
};

// ---- Nexus

class ValidationAttempt
{
public:
  enum Result
  {
    None,
    Success,
    SoftError,
    HardError,
    Cancelled
  };
};

class NexusSSOLogin
{
public:
  enum States
  {
    ConnectingToSSO,
    Finished
  };

  std::function<void(QString)> keyChanged;
  std::function<void(States, QString)> stateChanged;

  static inline NexusSSOLogin* last = nullptr;
  int starts = 0, cancels = 0;
  bool active = false;

  NexusSSOLogin() { last = this; }
  ~NexusSSOLogin()
  {
    if (last == this) {
      last = nullptr;
    }
  }
  static QString stateToString(States, const QString& e) { return e; }
  void start()
  {
    ++starts;
    active = true;
  }
  void cancel()
  {
    ++cancels;
    active = false;
    stateChanged(Finished, QString());
  }
  bool isActive() const { return active; }
};

class NexusOAuth : public QObject
{
  Q_OBJECT

public:
  static inline bool s_available = false;
  static bool available() { return s_available; }

  bool session = false;
  bool active  = false;
  int starts = 0, cancels = 0, signOuts = 0;

  bool hasSession() const { return session; }
  bool signInActive() const { return active; }
  void signIn()
  {
    ++starts;
    active = true;
  }
  void cancelSignIn()
  {
    ++cancels;
    active = false;
    emit signInFinished(false, "Sign-in cancelled.");
  }
  void signOut()
  {
    ++signOuts;
    session = false;
    active  = false;
    emit sessionChanged();
  }
  // what the browser would end with
  void finish(bool ok, const QString& message)
  {
    active  = false;
    session = ok;
    emit signInFinished(ok, message);
  }

signals:
  void signInProgress(const QString& message);
  void signInFinished(bool ok, const QString& message);
  void sessionChanged();
};

class NXMAccessManager
{
public:
  NexusOAuth m_oauth;
  int keyCleared = 0;
  int storedChecks = 0;
  QStringList linked;  // the names of the accounts applied

  NexusOAuth* oauth() { return &m_oauth; }
  void clearApiKey() { ++keyCleared; }
  bool startStoredCheck(bool = false)
  {
    ++storedChecks;
    return true;
  }
  void setLinkedAccount(const APIUserAccount& user) { linked << user.name(); }
};

class NexusKeyValidator
{
public:
  enum Behaviour
  {
    OneShot = 0,
    Retry
  };

  static inline NexusKeyValidator* last = nullptr;

  std::function<void(ValidationAttempt::Result, const QString&,
                     std::optional<APIUserAccount>)>
      finished;
  QStringList keys;
  int signInChecks = 0;
  bool active      = false;

  NexusKeyValidator(Settings*, NXMAccessManager&) { last = this; }
  ~NexusKeyValidator()
  {
    if (last == this) {
      last = nullptr;
    }
  }
  void start(const QString& key, Behaviour)
  {
    keys << key;
    active = true;
  }
  void startOAuth(Behaviour)
  {
    ++signInChecks;
    active = true;
  }
  void cancel() { answer(ValidationAttempt::Cancelled, "Cancelled", {}); }
  bool isActive() const { return active; }
  void answer(ValidationAttempt::Result r, const QString& message,
              std::optional<APIUserAccount> user)
  {
    active = false;
    finished(r, message, user);
  }
};

class NexusInterface
{
public:
  static inline NexusInterface* current = nullptr;

  NXMAccessManager manager;
  APIUserAccount account;
  int cacheCleared = 0;

  static NexusInterface& instance() { return *current; }
  static bool exists() { return current != nullptr; }
  NXMAccessManager* getAccessManager() { return &manager; }
  APIUserAccount getAPIUserAccount() const { return account; }
  void clearCache() { ++cacheCleared; }
};
