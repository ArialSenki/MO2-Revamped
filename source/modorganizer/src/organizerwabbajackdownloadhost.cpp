#include "organizerwabbajackdownloadhost.h"

#include "nexusinterface.h"
#include "wabbajackdownloads.h"

#include <utility.h>

#include <QNetworkReply>

OrganizerWabbajackDownloadHost::OrganizerWabbajackDownloadHost()
{
  m_network.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
  m_network.setTransferTimeout(60000);
}

QNetworkReply* OrganizerWabbajackDownloadHost::get(const QNetworkRequest& request)
{
  return Wabbajack::verifiedGet(m_network, request);
}

void OrganizerWabbajackDownloadHost::connectApi(QObject* context, ApiResult result,
                                                ApiFailed failed)
{
  auto& nexus = NexusInterface::instance();
  QObject::connect(&nexus, &NexusInterface::nxmApiV2Available, context,
                   [result](QVariant userData, QVariant resultData, int requestId) {
                     result(userData, resultData, requestId);
                   });
  const auto fail = [failed](QString game, int mod, int file, QVariant userData,
                             int requestId, int code, const QString& text) {
    failed(game, mod, file, userData, requestId, code, text);
  };
  QObject::connect(&nexus, &NexusInterface::nxmRequestFailed, context, fail);
  // a request dropped at the rate limit never gets an answer of its own
  QObject::connect(&nexus, &NexusInterface::nxmRequestDropped, context, fail);
}

IWabbajackDownloadHost::Account OrganizerWabbajackDownloadHost::account() const
{
  const auto account = NexusInterface::instance().getAPIUserAccount();
  if (!account.isValid()) {
    return Account::Unknown;
  }
  return account.type() == APIUserAccountTypes::Premium ? Account::Premium : Account::Free;
}

int OrganizerWabbajackDownloadHost::requestApiPath(const QString& path,
                                                   const QVariant& userData,
                                                   const QString& subModule)
{
  return NexusInterface::instance().requestApiPath(path, userData, subModule);
}

void OrganizerWabbajackDownloadHost::openUrl(const QUrl& url)
{
  MOBase::shell::Open(url);
}

namespace Wabbajack
{

// the queue of the running program: its own host, with the network it makes
DownloadQueue::DownloadQueue(std::shared_ptr<const ModList> list, QString gameDirectory,
                             QObject* parent)
    : DownloadQueue(std::move(list), std::move(gameDirectory),
                    new OrganizerWabbajackDownloadHost, parent)
{
  m_ownedHost.reset(m_host);
}

}  // namespace Wabbajack
