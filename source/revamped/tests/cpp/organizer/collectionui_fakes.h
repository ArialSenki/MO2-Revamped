// MO2 Revamped: stand-ins for the tests of the collections' windows (collectiondialog_test,
// collectionbrowser_test; not shipped), force-included before any source: Nexus' interface (the
// queries are kept, the test sends the answers), the core and its profile, the settings and the
// program's version. Every network manager is one whose requests go to the test, so nothing
// ever reaches the network.
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QVariant>

#include <functional>
#include <vector>

#define NEXUSINTERFACE_H
#define ORGANIZERCORE_H
#define PROFILE_H
#define SETTINGS_H
#define SELFUPDATER_H

// what answers a request; the test sets it
inline std::function<QNetworkReply*(const QNetworkRequest&)>& testNetwork()
{
  static std::function<QNetworkReply*(const QNetworkRequest&)> f;
  return f;
}

class TestNetworkManager : public QNetworkAccessManager
{
public:
  using QNetworkAccessManager::QNetworkAccessManager;

protected:
  QNetworkReply* createRequest(Operation, const QNetworkRequest& request,
                               QIODevice*) override
  {
    return testNetwork()(request);
  }
};

class APIUserAccount
{
public:
  bool valid = true;
  bool isValid() const { return valid; }
};

class NexusInterface : public QObject
{
  Q_OBJECT

public:
  struct Request
  {
    QString query;
    QJsonObject variables;
    QString module;
    int id;
  };

  std::vector<Request> requests;
  int nextId  = 1000;
  bool refuse = false;  // the request limit was reached
  QDateTime pause;
  APIUserAccount account;

  static NexusInterface& instance()
  {
    static NexusInterface nexus;
    return nexus;
  }

  int requestGraphQL(const QString& query, const QJsonObject& variables, QVariant,
                     const QString& module)
  {
    if (refuse) {
      return -1;
    }
    requests.push_back({query, variables, module, nextId});
    return nextId++;
  }
  QDateTime pausedUntil() const { return pause; }
  APIUserAccount getAPIUserAccount() const { return account; }

signals:
  void nxmApiV2Available(QVariant userData, QVariant resultData, int requestID);
  void nxmRequestFailed(QString gameName, int modID, int fileID, QVariant userData,
                        int requestID, int errorCode, const QString& errorString);
  void requestsPaused(const QDateTime& until);
};

class Profile
{
public:
  QString m_name = "Default";
  QString name() const { return m_name; }
};

class OrganizerCore
{
public:
  Profile profile;
  Profile* currentProfile() const { return const_cast<Profile*>(&profile); }
};

// the instance's settings file, which keeps the windows' places, and its values
class Settings
{
public:
  QString file;
  QMap<QString, QVariant> kept;
  // Settings > Workarounds' offline mode
  struct Network
  {
    bool offline = false;
    bool offlineMode() const { return offline; }
  } net;
  const Network& network() const { return net; }
  static Settings*& current()
  {
    static Settings* s = nullptr;
    return s;
  }
  static Settings* maybeInstance() { return current(); }
  static Settings& instance() { return *current(); }
  QString filename() const { return file; }
  QVariant instanceValue(const QString& iniKey, const QString& globalKey);
  void setInstanceValue(const QString& iniKey, const QVariant& value)
  {
    kept.insert(iniKey, value);
  }
};

class GlobalSettings
{
public:
  static QString& folder()
  {
    static QString f;
    return f;
  }
  static QString directory() { return folder(); }
  static QMap<QString, QVariant>& values()
  {
    static QMap<QString, QVariant> v;
    return v;
  }
  static QVariant value(const QString& key, const QVariant& fallback = {})
  {
    return values().value(key, fallback);
  }
  static void setValue(const QString& key, const QVariant& value)
  {
    values().insert(key, value);
  }
};

inline QVariant Settings::instanceValue(const QString& iniKey, const QString& globalKey)
{
  return kept.contains(iniKey) ? kept.value(iniKey) : GlobalSettings::value(globalKey);
}

class SelfUpdater
{
public:
  static QString revampedVersionString() { return "0.0.0-test"; }
};

#define QNetworkAccessManager TestNetworkManager
