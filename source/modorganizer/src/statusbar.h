#ifndef MO_STATUSBAR_H
#define MO_STATUSBAR_H

#include <QProgressBar>
#include <QStatusBar>

struct APIStats;
class APIUserAccount;
class Settings;
class OrganizerCore;

namespace Ui
{
class MainWindow;
}

namespace FluentPanels
{
class ElidedLabel;
}

class StatusBarAction : public QWidget
{
  // its class name gives screen readers a button (see statusbar.cpp)
  Q_OBJECT

public:
  StatusBarAction(QAction* action);

  void set(bool visible);

  // runs the action, as a click or Enter does
  void trigger();

protected:
  bool event(QEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  void paintEvent(QPaintEvent* e) override;

private:
  QAction* m_action;
  QLabel* m_icon;
  QLabel* m_text;

  QString cleanupActionText(const QString& s) const;
};

class StatusBar : public QStatusBar
{
  Q_OBJECT;

public:
  StatusBar(QWidget* parent = nullptr);

  void setup(Ui::MainWindow* ui, const Settings& settings);

  void setProgress(int percent);
  void setNotifications(bool hasNotifications);
  void setAPI(const APIStats& stats, const APIUserAccount& user);
  void setUpdateAvailable(bool b);
  // MO2 Revamped: while a real deployment is in place, "Deployed" with a
  // click that gives it back now (giveBackAction())
  void setDeployed(bool deployed);
  QAction* giveBackAction() const { return m_giveBackAction; }
  void checkSettings(const Settings& settings);
  void updateNormalMessage(OrganizerCore& core);

protected:
  void showEvent(QShowEvent* e);
  void hideEvent(QHideEvent* e);

private:
  Ui::MainWindow* ui;
  FluentPanels::ElidedLabel* m_normal;
  QProgressBar* m_progress;
  // MO2 Revamped: "Loading files… 42%" and the thin bar right after it, in
  // place of the normal text while the files load
  QWidget* m_loading;
  QLabel* m_loadingText;
  StatusBarAction* m_notifications;
  StatusBarAction* m_update;
  QAction* m_giveBackAction;
  StatusBarAction* m_deployed;
  QLabel* m_api;

  void visibilityChanged(bool visible);
};

#endif  // MO_STATUSBAR_H
