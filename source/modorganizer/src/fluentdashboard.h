#ifndef FLUENTDASHBOARD_H
#define FLUENTDASHBOARD_H

// Fluent v4 "game first" header of the main window: a bar with the game,
// the profile and program pickers and the Run button, and a
// row of summary tiles (active mods, conflicts, Overwrite, updates) above the
// cards. The pickers and Run are the existing widgets, moved here, so code
// and plugins that look them up by name keep working.

#include <QDir>
#include <QFrame>
#include <QPixmap>
#include <QPointer>
#include <QTimer>

#include <functional>

namespace FluentPanels
{
class ElidedLabel;
}

class OrganizerCore;
class ModListView;
class QBoxLayout;
class QComboBox;
class QLabel;
class QPushButton;
class SummaryQuickBridge;

namespace Ui
{
class MainWindow;
}

// the game bar above the summary row
class FluentHeroBanner : public QFrame
{
public:
  explicit FluentHeroBanner(QWidget* parent = nullptr);
};

class FluentStatTile : public QFrame
{
public:
  FluentStatTile(char16_t glyph, const QString& caption, QWidget* parent = nullptr);

  // tone is "accent", "caution", "critical" or "neutral"; the stylesheet
  // colors the glyph badge from it
  void setValue(const QString& value, const QString& tone);
  void setCaption(const QString& caption);
  QPushButton* addAction(const QString& text);

  // a narrow tile drops its badge, so the caption and value keep their words
  void setCompact(bool compact);
  bool isCompact() const;

  // what the tile shows, for its Qt Quick version (SummaryQuickBridge)
  char16_t glyph() const { return m_glyph; }
  QString caption() const;
  QString value() const;
  QString tone() const;
  QPushButton* action() const { return m_action; }

private:
  char16_t m_glyph;
  QPushButton* m_action = nullptr;
  QLabel* m_badge;
  QLabel* m_caption;
  QLabel* m_value;
  QBoxLayout* m_layout;
};

class FluentDashboard : public QObject
{
  Q_OBJECT

public:
  FluentDashboard(Ui::MainWindow* ui, OrganizerCore& core, QWidget* window);

  // reloads the artwork and title for the managed game
  void refreshGame();

  // recounts the summary tiles soon (calls are coalesced)
  void scheduleRefresh();

  // where the current profile keeps its saves, for "last played"
  void setSavesDirectory(std::function<QDir()> provider);

  // the texts again after a language change, and the main window's own that
  // retranslateUi() put back
  void retranslate();

  // "Deployed" next to Run while a real deployment is in place: at the top,
  // where a taskbar that hides itself doesn't cover it as it does the status
  // bar; a click gives the deployment back now
  void setDeployed(bool inPlace);
  QPushButton* deployedButton() const { return m_deployed; }

protected:
  // the banner and the summary row make room in a narrow window
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  Ui::MainWindow* ui;
  OrganizerCore& m_core;
  FluentHeroBanner* m_banner;
  QLabel* m_logo;
  QLabel* m_title;
  FluentPanels::ElidedLabel* m_lastPlayed;
  QPushButton* m_deployed = nullptr;
  void applyDeployedTexts();
  std::function<QDir()> m_savesDirectory;
  FluentStatTile* m_active;
  FluentStatTile* m_conflicts;
  FluentStatTile* m_overwrite;
  FluentStatTile* m_updates;
  QWidget* m_stats = nullptr;
  void fitBanner();
  void fitStats();
  QPushButton* m_overwriteAction;
  QPushButton* m_conflictsAction;
  QPushButton* m_updatesAction;
  QList<QPushButton*> m_chips;
  QLabel* m_profileLabel = nullptr;
  QLabel* m_programLabel = nullptr;
  QLabel* m_modsTitle    = nullptr;
  // the summary row drawn in Qt Quick (the tiles are then kept out of sight
  // and the view mirrors them), or null
  QPointer<SummaryQuickBridge> m_quick;
  void quickChanged();
  QTimer m_refreshTimer;
  // the disk walks run off the UI thread; a result older than the last
  // request is dropped
  int m_diskScan  = 0;
  int m_savesScan = 0;
  void showLastPlayed(const QDateTime& newest);

  // the mod counts are worked out a little at a time, as asking each mod for
  // its conflicts on the UI thread stalls the window with many mods
  QTimer m_countSlice;
  struct ModCounts
  {
    unsigned int next = 0;
    int total = 0, active = 0, conflicts = 0, updates = 0;
  } m_counts;

  void countMods();

  void setupBanner(QWidget* central);
  void setupStats(QWidget* central);
  void setupModsHeader();
  void applyTabTexts();
  void refreshStats();
  void refreshLastPlayed();
  void refreshDisk();
  void onQuickFilterChanged(int specialCategory);
};

#endif  // FLUENTDASHBOARD_H
