// MO2 Revamped: the Wabbajack download queue's host (wabbajackdownloadhost.h) for the running
// program: the queue's own network access manager, Nexus' interface and the system's browser.
#pragma once

#include "wabbajackdownloadhost.h"

#include <QNetworkAccessManager>

class OrganizerWabbajackDownloadHost : public IWabbajackDownloadHost
{
public:
  OrganizerWabbajackDownloadHost();

  QNetworkReply* get(const QNetworkRequest& request) override;
  void connectApi(QObject* context, ApiResult result, ApiFailed failed) override;
  Account account() const override;
  int requestApiPath(const QString& path, const QVariant& userData,
                     const QString& subModule) override;
  void openUrl(const QUrl& url) override;

private:
  QNetworkAccessManager m_network;
};
