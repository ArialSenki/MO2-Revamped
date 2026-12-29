#ifndef MODORGANIZER_LOOTDIALOG_H
#define MODORGANIZER_LOOTDIALOG_H

#include <expanderwidget.h>
#include <log.h>
#include <lootcli/lootcli.h>

namespace Ui
{
class LootDialog;
}

class OrganizerCore;
class Loot;

class LootDialog : public QDialog
{
  Q_OBJECT;

public:
  LootDialog(QWidget* parent, OrganizerCore& core, Loot& loot);
  ~LootDialog();

  void setText(const QString& s);
  void setProgress(lootcli::Progress p);

  void addOutput(const QString& s);
  bool result() const;
  void cancel();
  void openReport();

  int exec() override;
  void accept() override;
  void reject() override;

private:
  std::unique_ptr<Ui::LootDialog> ui;
  MOBase::ExpanderWidget m_expander;
  OrganizerCore& m_core;
  Loot& m_loot;
  bool m_finished;
  bool m_cancelling;
  void showReport(const QString& text);

  void createUI();
  void closeEvent(QCloseEvent* e) override;
  void addLineOutput(const QString& line);
  void onFinished();
  void log(MOBase::log::Levels lv, const QString& s);
  void showReport();
};

#endif  // MODORGANIZER_LOOTDIALOG_H
