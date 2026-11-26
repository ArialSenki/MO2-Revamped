#include "profilehost.h"

#include "fluentdialogs.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QObject>
#include <QPushButton>

namespace
{
class DefaultProfileHost : public IProfileHost
{
public:
  MOShared::ShellRemoveResult removeToRecycleBin(const QStringList& paths) override
  {
    return MOShared::shellRemove(paths, true, QApplication::activeModalWidget());
  }

  void showIniRestoredNotice(const QString& title, const QString& text) override
  {
    QWidget* parent = QApplication::activeModalWidget() != nullptr
                          ? QApplication::activeModalWidget()
                          : QApplication::activeWindow();
    FluentContentDialog notice(parent, QStringLiteral("ProfileIniRestoredDialog"), title,
                               text);
    auto* ok = notice.addButton(QCoreApplication::translate("Profile", "OK"), true);
    QObject::connect(ok, &QPushButton::clicked, &notice, &QDialog::accept);
    notice.exec();
  }
};
}  // namespace

IProfileHost& profileHost()
{
  static DefaultProfileHost host;
  return host;
}
