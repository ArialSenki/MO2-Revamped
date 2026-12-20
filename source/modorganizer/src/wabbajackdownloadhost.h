// MO2 Revamped: what the Wabbajack download queue (wabbajackdownloads.cpp) asks of the rest of
// the program (the network, Nexus' interface and its account, the system's browser), as one
// interface. OrganizerWabbajackDownloadHost implements it for the running program; the tests of
// the queue implement it with a fake that answers from a server on this computer.
#pragma once

#include <QStorageInfo>
#include <QString>
#include <QUrl>
#include <QVariant>

#include <functional>

class QNetworkReply;
class QNetworkRequest;
class QObject;

class IWabbajackDownloadHost
{
public:
  // what is known of the user's Nexus account
  enum class Account
  {
    Unknown,  // the sign-in hasn't finished
    Free,
    Premium
  };

  // the answer to a request of Nexus' API (user data, result, request id)
  using ApiResult = std::function<void(QVariant, QVariant, int)>;
  // a request that failed or was dropped (game, mod, file, user data, request id, error
  // code, error text)
  using ApiFailed =
      std::function<void(QString, int, int, QVariant, int, int, const QString&)>;

  virtual ~IWabbajackDownloadHost() = default;

  // the network: a GET that follows no redirect without asking (the queue decides)
  virtual QNetworkReply* get(const QNetworkRequest& request) = 0;

  // Nexus' API: the answers of requestApiPath() and the failures come to these functions
  // for as long as the context object lives
  virtual void connectApi(QObject* context, ApiResult result, ApiFailed failed) = 0;
  virtual Account account() const = 0;
  // the id of the request, or -1 when the request limit was reached
  virtual int requestApiPath(const QString& path, const QVariant& userData,
                             const QString& subModule) = 0;

  // opens an address in the system's browser
  virtual void openUrl(const QUrl& url) = 0;

  // what is free in the drive of a folder that exists, -1 when not known
  virtual qint64 freeSpace(const QString& folder) const
  {
    const QStorageInfo info(folder);
    return info.isValid() ? info.bytesAvailable() : -1;
  }

  // the waits of the queue (retries, timers, answers) are multiplied by this: the tests
  // shorten them
  virtual double timeScale() const { return 1.0; }
};
