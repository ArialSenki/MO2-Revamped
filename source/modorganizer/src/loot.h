#ifndef MODORGANIZER_LOOT_H
#define MODORGANIZER_LOOT_H

#include "envmodule.h"
#include "loothost.h"
#include <QSet>
#include <QWidget>
#include <log.h>
#include <lootcli/lootcli.h>
#include <windows.h>

Q_DECLARE_METATYPE(lootcli::Progress);
Q_DECLARE_METATYPE(MOBase::log::Levels);

class OrganizerCore;
class AsyncPipe;

class Loot : public QObject
{
  Q_OBJECT;

public:
  struct Message
  {
    MOBase::log::Levels type;
    QString text;

    QString toMarkdown() const;
  };

  struct File
  {
    QString name;
    QString displayName;
  };

  struct Dirty
  {
    qint64 crc               = 0;
    qint64 itm               = 0;
    qint64 deletedReferences = 0;
    qint64 deletedNavmesh    = 0;
    QString cleaningUtility;
    QString info;

    QString toString(bool isClean) const;
    QString toMarkdown(bool isClean) const;
    QString cleaningString() const;
  };

  struct Plugin
  {
    QString name;
    std::vector<File> incompatibilities;
    std::vector<Message> messages;
    std::vector<Dirty> dirty, clean;
    std::vector<QString> missingMasters;
    bool loadsArchive  = false;
    bool isMaster      = false;
    bool isLightMaster = false;

    QString toMarkdown() const;
  };

  struct Stats
  {
    qint64 time = 0;
    QString lootcliVersion;
    QString lootVersion;

    QString toMarkdown() const;
  };

  struct Report
  {
    bool okay = false;
    std::vector<QString> errors, warnings;
    std::vector<Message> messages;
    std::vector<Plugin> plugins;
    Stats stats;

    QString toMarkdown() const;

  private:
    QString successMarkdown() const;
    QString errorsMarkdown() const;
  };

  // works on the running program's OrganizerCore (organizerloothost.cpp)
  Loot(OrganizerCore& core);
  Loot(std::unique_ptr<ILootHost> host);
  Loot(ILootHost& host);
  ~Loot();

  bool start(QWidget* parent, bool didUpdateMasterList);
  void cancel();
  bool result() const;

  const QString& outPath() const;
  const Report& report() const;
  const std::vector<QString>& errors() const;
  const std::vector<QString>& warnings() const;

signals:
  void output(const QString& s);
  void progress(const lootcli::Progress p);
  void log(MOBase::log::Levels level, const QString& s) const;
  void finished();

private:
  std::unique_ptr<ILootHost> m_ownedHost;
  ILootHost& m_host;
  std::unique_ptr<QThread> m_thread;
  std::atomic<bool> m_cancel;
  std::atomic<bool> m_result;
  env::HandlePtr m_lootProcess;
  std::unique_ptr<AsyncPipe> m_pipe;
  std::string m_outputBuffer;
  std::vector<QString> m_errors, m_warnings;
  Report m_report;
  QString m_reportPath;

  // MO2 Revamped: the enabled plugins (lower case), read on the GUI thread
  // before lootcli starts; the report is built on the LOOT thread, which
  // mustn't use the plugin list
  QSet<QString> m_enabledPlugins;

  bool spawnLootcli(QWidget* parent, bool didUpdateMasterList,
                    env::HandlePtr stdoutHandle);

  void lootThread();
  bool waitForCompletion();

  void processStdout(const std::string& lootOut);
  void processMessage(const lootcli::Message& m);

  Report createReport() const;
  void processOutputFile(Report& r) const;
  void deleteReportFile();

  std::vector<Plugin> reportPlugins(const QJsonArray& plugins) const;
  Loot::Plugin reportPlugin(const QJsonObject& plugin) const;
  Loot::Stats reportStats(const QJsonObject& stats) const;

  std::vector<Message> reportMessages(const QJsonArray& array) const;
  std::vector<Loot::File> reportFiles(const QJsonArray& array) const;
  std::vector<Loot::Dirty> reportDirty(const QJsonArray& array) const;
  std::vector<QString> reportStringArray(const QJsonArray& array) const;
};

// where lootcli writes the sorted load order before MO2 puts it in place
QString lootSortedLoadOrderPath(const ILootHost& host);

// once LOOT's window closed: the sorted order replaces loadorder.txt when LOOT
// succeeded, and the temporary file goes either way; false when LOOT failed or
// the order couldn't be put in place
bool finishLootRun(ILootHost& host, bool lootSucceeded);

bool runLoot(QWidget* parent, OrganizerCore& core, bool didUpdateMasterList);

#endif  // MODORGANIZER_LOOT_H
