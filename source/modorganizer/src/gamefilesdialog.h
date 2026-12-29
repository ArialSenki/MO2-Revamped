#ifndef GAMEFILESDIALOG_H
#define GAMEFILESDIALOG_H

// MO2 Revamped: "Check the game's files" of the Tools menu: which files of the
// game folder aren't the game's, were changed or are gone, against Steam's own
// list (gamefilecheck.h). It changes nothing: the files are the user's to open,
// and the repair is Steam's.

#include "fluenticons.h"
#include "gamefilecheck.h"

#include <QDialog>

#include <atomic>
#include <memory>

class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QThread;
class QToolButton;

class GameFilesDialog : public QDialog
{
  Q_OBJECT

public:
  // modsInPlace: files of the mods are in the game folder right now
  GameFilesDialog(QWidget* parent, const QString& gameName,
                  const GameFileCheck::Options& options, bool modsInPlace);
  ~GameFilesDialog() override;

  // whether the game is in a Steam library, where the check can work
  static bool availableFor(const QString& gameDir);

  // the list as text, for the clipboard
  static QString asText(const GameFileCheck::Report& report);

protected:
  void done(int result) override;

private:
  GameFileCheck::Options m_options;
  GameFileCheck::Report m_report;
  QString m_gameName;
  bool m_modsInPlace;

  QLabel* m_title        = nullptr;
  QLabel* m_text         = nullptr;
  QProgressBar* m_bar    = nullptr;
  QListWidget* m_list    = nullptr;
  QLabel* m_empty        = nullptr;
  QToolButton* m_full    = nullptr;
  QToolButton* m_copy    = nullptr;
  QPushButton* m_repair  = nullptr;
  QPushButton* m_open    = nullptr;

  std::unique_ptr<QThread> m_worker;
  std::atomic_bool m_cancel = false;

  void start(bool everything);
  void stop();
  void showReport(const GameFileCheck::Report& report);
  void showEmpty(char16_t glyph, FluentIcons::Tone tone);
  void openSelected();
  static QString guessText(GameFileCheck::Guess guess);
};

#endif  // GAMEFILESDIALOG_H
