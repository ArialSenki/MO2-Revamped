// MO2 Revamped: what the Nexus tab of the mod information window (modinfodialognexus.cpp)
// sees of Qt WebEngine and of the program, for nexustab_test (not shipped): a web view and page
// that keep what they are given (no Chromium is started), a mod that records what it is asked,
// the core, the games, Nexus' addresses and the Fluent content dialog. Force-included by
// coverage.ps1; the include guards keep the real headers out.
#pragma once

#define QWEBENGINEPAGE_H
#define QWEBENGINEVIEW_H
#define QWEBENGINESETTINGS_H
#define MODINFO_H
#define ORGANIZERCORE_H
#define PLUGINCONTAINER_H
#define NEXUSINTERFACE_H
#define MAINWINDOW_H
#define SETTINGS_H
#define FLUENTDIALOGS_H
#define IPLUGINGAME_H
#define MO_REGISTER_FILESORIGIN_INCLUDED

#include <imodinterface.h>
#include <versioninfo.h>

#include <QColor>
#include <QColorDialog>
#include <QDateTime>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QObject>
#include <QPointer>
#include <QPushButton>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>
#include <vector>

namespace fake
{
inline int webEnginePrepared = 0;
inline QWidget* rhiKeptIn    = nullptr;
// what the mods were asked, in order
inline QStringList calls;
}  // namespace fake

class QWebEngineSettings
{
public:
  enum WebAttribute { JavascriptEnabled };
  void setAttribute(WebAttribute, bool enabled) { javascriptEnabled = enabled; }
  bool javascriptEnabled = true;
};

class QWebEnginePage : public QObject
{
  Q_OBJECT
public:
  enum NavigationType
  {
    NavigationTypeLinkClicked,
    NavigationTypeTyped
  };
  explicit QWebEnginePage(QObject* parent = nullptr) : QObject(parent) {}
  QString html;
  QColor background;
  QWebEngineSettings pageSettings;
  QWebEngineSettings* settings() { return &pageSettings; }
  void setHtml(const QString& text) { html = text; }
  void setBackgroundColor(const QColor& color) { background = color; }
  // as the engine asks before it goes anywhere
  bool navigate(const QUrl& url, NavigationType type = NavigationTypeLinkClicked)
  {
    return acceptNavigationRequest(url, type, true);
  }

protected:
  virtual bool acceptNavigationRequest(const QUrl&, NavigationType, bool) { return true; }
};

class QWebEngineView : public QWidget
{
public:
  using QWidget::QWidget;
  QPointer<QWebEnginePage> shownPage;
  int pagesSet = 0;
  void setPage(QWebEnginePage* page)
  {
    delete shownPage.data();
    shownPage = page;
    ++pagesSet;
  }
  QWebEnginePage* page() const { return shownPage; }
  void setHtml(const QString& text)
  {
    if (shownPage) {
      shownPage->setHtml(text);
    }
  }
};

class ModInfo : public QObject
{
  Q_OBJECT
public:
  using Ptr = QSharedPointer<ModInfo>;

  QString m_name = "A mod";
  QString m_game = "SkyrimSE";
  int m_nexus    = -1;
  QString m_version, m_newest, m_description, m_url;
  bool m_hasUrl = false;
  int m_category = 0;
  QDateTime m_lastQuery;
  MOBase::TrackedState m_tracked   = MOBase::TrackedState::TRACKED_FALSE;
  MOBase::EndorsedState m_endorsed = MOBase::EndorsedState::ENDORSED_FALSE;

  void note(const QString& what) const { fake::calls << m_name + ": " + what; }

  QString name() const { return m_name; }
  QString gameName() const { return m_game; }
  void setGameName(const QString& game)
  {
    note("game " + game);
    m_game = game;
  }
  int nexusId() const { return m_nexus; }
  void setNexusID(int id)
  {
    note(QString("id %1").arg(id));
    // as ModInfoRegular: what the old page said doesn't describe the new one
    if (id != m_nexus) {
      m_newest.clear();
      m_description.clear();
      m_lastQuery = QDateTime();
      m_tracked   = MOBase::TrackedState::TRACKED_FALSE;
      m_endorsed  = MOBase::EndorsedState::ENDORSED_UNKNOWN;
    }
    m_nexus = id;
  }
  MOBase::VersionInfo version() const { return MOBase::VersionInfo(m_version); }
  void setVersion(const MOBase::VersionInfo& v)
  {
    note("version " + v.displayString());
    m_version = v.displayString();
  }
  MOBase::VersionInfo newestVersion() const { return MOBase::VersionInfo(m_newest); }
  bool updateAvailable() const
  {
    return newestVersion().isValid() && version() < newestVersion();
  }
  bool downgradeAvailable() const
  {
    return newestVersion().isValid() && newestVersion() < version();
  }
  MOBase::TrackedState trackedState() const { return m_tracked; }
  MOBase::EndorsedState endorsedState() const { return m_endorsed; }
  QString getNexusDescription() const { return m_description; }
  void setLastNexusQuery(QDateTime time)
  {
    note("query time");
    m_lastQuery = time;
  }
  // as ModInfoRegular: asked once a day
  bool updateNXMInfo()
  {
    if (m_nexus > 0 && (!m_lastQuery.isValid() ||
                        QDateTime::currentDateTimeUtc() >= m_lastQuery.addDays(1))) {
      note(QString("request %1 %2").arg(m_game).arg(m_nexus));
      return true;
    }
    return false;
  }
  int getNexusCategory() const { return m_category; }
  void setNexusCategory(int c)
  {
    note(QString("category %1").arg(c));
    m_category = c;
  }
  bool hasCustomURL() const { return m_hasUrl; }
  void setHasCustomURL(bool b)
  {
    note(b ? "custom on" : "custom off");
    m_hasUrl = b;
  }
  QString url() const { return m_url; }
  void setCustomURL(const QString& url)
  {
    note("url " + url);
    m_url = url;
  }
  // as ModInfo: a web page only
  QUrl parseCustomURL() const
  {
    if (!m_hasUrl || m_url.isEmpty()) {
      return {};
    }
    const QUrl url = QUrl::fromUserInput(m_url);
    const QString scheme = url.scheme();
    if ((scheme != "http" && scheme != "https") || url.host().isEmpty()) {
      return {};
    }
    return url;
  }
  void endorse(bool b) { note(b ? "endorse" : "withdraw"); }
  void track(bool b) { note(b ? "track" : "untrack"); }

  // the Notes page, which shares the tabs' source file
  QString comments() const { return {}; }
  void setComments(const QString&) {}
  QString notes() const { return {}; }
  void setNotes(const QString&) {}
  QColor color() const { return {}; }
  void setColor(const QColor&) {}

signals:
  void modDetailsUpdated(bool success);
};

class ColorSettings
{
public:
  static QColor idealTextColor(const QColor&) { return Qt::black; }
};

class NexusSettings
{
public:
  bool endorsement = true;
  bool tracked     = true;
  bool endorsementIntegration() const { return endorsement; }
  bool trackedIntegration() const { return tracked; }
};

class Settings
{
public:
  NexusSettings m_nexus;
  NexusSettings& nexus() { return m_nexus; }
};

namespace MOBase
{
class IPluginGame
{
public:
  QString m_name, m_short;
  QStringList m_valid;
  IPluginGame(QString name, QString shortName, QStringList valid = {})
      : m_name(std::move(name)), m_short(std::move(shortName)), m_valid(std::move(valid))
  {}
  QString gameName() const { return m_name; }
  QString gameShortName() const { return m_short; }
  QStringList validShortNames() const { return m_valid; }
};
}  // namespace MOBase

class PluginContainer
{
public:
  std::vector<MOBase::IPluginGame*> games;
  template <class T>
  std::vector<T*> plugins() const
  {
    return games;
  }
};

class OrganizerCore
{
public:
  Settings m_settings;
  MOBase::IPluginGame* game = nullptr;
  bool loggedIn             = true;
  QWidget* askedFrom        = nullptr;
  // what waits for the sign-in
  std::vector<std::function<void()>> waiting;

  Settings& settings() { return m_settings; }
  MOBase::IPluginGame* managedGame() { return game; }
  void loggedInAction(QWidget* parent, std::function<void()> f)
  {
    askedFrom = parent;
    if (loggedIn) {
      f();
    } else {
      waiting.push_back(std::move(f));
    }
  }
};

class NexusInterface
{
public:
  static NexusInterface& instance()
  {
    static NexusInterface nexus;
    return nexus;
  }
  QString getModURL(int id, const QString& game) const
  {
    return QString("https://nexus.invalid/%1/mods/%2").arg(game.toLower()).arg(id);
  }
};

class MainWindow
{
public:
  static void prepareWebEngine() { ++fake::webEnginePrepared; }
};

class FluentContentDialog : public QDialog
{
public:
  FluentContentDialog(QWidget* parent, const QString& objectName, const QString& title,
                      const QString& = {})
      : QDialog(parent), m_body(new QVBoxLayout), m_buttons(new QHBoxLayout)
  {
    setObjectName(objectName);
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    auto* label  = new QLabel(title, this);
    label->setObjectName("fluentDialogTitle");
    layout->addWidget(label);
    layout->addLayout(m_body);
    layout->addLayout(m_buttons);
  }
  QVBoxLayout* body() const { return m_body; }
  QPushButton* addButton(const QString& text, bool = false)
  {
    auto* button = new QPushButton(text, this);
    m_buttons->addWidget(button);
    return button;
  }

private:
  QVBoxLayout* m_body;
  QHBoxLayout* m_buttons;
};

namespace FluentDialogs
{
inline void keepRhiContentInside(QWidget* window)
{
  fake::rhiKeptIn = window;
}
}  // namespace FluentDialogs

namespace MOShared
{
class FilesOrigin
{
public:
  int getID() const { return 1; }
};
}  // namespace MOShared
