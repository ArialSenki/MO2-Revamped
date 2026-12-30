// MO2 Revamped: what installationmanager_test builds its installs from (not shipped): small zip
// archives written by the test (stored entries, with or without ZipCrypto), an Archive that
// stands between the manager and the real archive library to make it slow, cancel or fail,
// fake installer plugins and a fake host (installhost.h).
#pragma once

#include "installhost.h"

#include <archive.h>
#include <iplugininstallercustom.h>
#include <iplugininstallersimple.h>
#include <scriptextender.h>

#include <QDir>
#include <QFile>
#include <QApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QAbstractButton>
#include <QTimer>
#include <QRegularExpression>

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

namespace insttest
{
// ---- message boxes -----------------------------------------------------------------------
// presses the next queued button of every message box (the default one when none is queued) and keeps
// what it said; other windows (the extraction's progress window) are left alone
class BoxCloser : public QObject
{
public:
  std::deque<QMessageBox::StandardButton> answers;
  std::vector<QString> texts;

  BoxCloser()
  {
    m_timer.setInterval(15);
    QObject::connect(&m_timer, &QTimer::timeout, this, [this] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      if (box == nullptr) {
        return;
      }
      texts.push_back(box->text());
      QAbstractButton* target = nullptr;
      if (!answers.empty()) {
        target = box->button(answers.front());
        answers.pop_front();
      }
      if (target == nullptr) {
        target = box->defaultButton();
      }
      if (target == nullptr && !box->buttons().isEmpty()) {
        target = box->buttons().first();
      }
      if (target != nullptr) {
        target->click();
      } else {
        box->close();
      }
    });
    m_timer.start();
  }
  ~BoxCloser() { m_timer.stop(); }

private:
  QTimer m_timer;
};

// ---- zip archives ------------------------------------------------------------------------
struct ZipFile
{
  QString name;  // ends with "/" for a folder
  QByteArray data;
};

inline quint32 crc32Of(const QByteArray& data, quint32 crc = 0)
{
  static quint32 table[256];
  static bool ready = false;
  if (!ready) {
    for (quint32 i = 0; i < 256; ++i) {
      quint32 c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      table[i] = c;
    }
    ready = true;
  }
  crc = ~crc;
  for (char b : data) {
    crc = table[(crc ^ static_cast<quint8>(b)) & 0xff] ^ (crc >> 8);
  }
  return ~crc;
}

namespace detail
{
inline void put16(QByteArray& out, quint16 v)
{
  out.append(static_cast<char>(v & 0xff));
  out.append(static_cast<char>(v >> 8));
}
inline void put32(QByteArray& out, quint32 v)
{
  put16(out, v & 0xffff);
  put16(out, v >> 16);
}

}  // namespace detail

// the CRC step of ZipCrypto: crc32 without the final complement, one byte at a time
inline quint32 crcStep(quint32 crc, quint8 b)
{
  static quint32 table[256];
  static bool ready = false;
  if (!ready) {
    for (quint32 i = 0; i < 256; ++i) {
      quint32 c = i;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      }
      table[i] = c;
    }
    ready = true;
  }
  return table[(crc ^ b) & 0xff] ^ (crc >> 8);
}

struct Crypto
{
  quint32 k0 = 0x12345678, k1 = 0x23456789, k2 = 0x34567890;
  void update(quint8 c)
  {
    k0 = crcStep(k0, c);
    k1 = (k1 + (k0 & 0xff)) * 134775813u + 1;
    k2 = crcStep(k2, static_cast<quint8>(k1 >> 24));
  }
  quint8 stream() const
  {
    const quint32 t = (k2 & 0xffff) | 2;
    return static_cast<quint8>((t * (t ^ 1)) >> 8);
  }
  quint8 encrypt(quint8 plain)
  {
    const quint8 c = plain ^ stream();
    update(plain);
    return c;
  }
};

// a zip of stored entries; a password encrypts every file (not the folders)
inline QByteArray zipOf(const std::vector<ZipFile>& files, const QByteArray& password = {})
{
  QByteArray out;
  QByteArray central;
  for (const ZipFile& f : files) {
    const bool folder     = f.name.endsWith('/');
    const bool encrypted  = !password.isEmpty() && !folder;
    const QByteArray name = f.name.toUtf8();
    const quint32 crc     = folder ? 0 : crc32Of(f.data);
    QByteArray body = f.data;
    if (encrypted) {
      Crypto c;
      for (char b : password) {
        c.update(static_cast<quint8>(b));
      }
      QByteArray header(12, 'x');
      header[11] = static_cast<char>(crc >> 24);
      QByteArray sealed;
      for (char b : header) {
        sealed.append(static_cast<char>(c.encrypt(static_cast<quint8>(b))));
      }
      for (char b : body) {
        sealed.append(static_cast<char>(c.encrypt(static_cast<quint8>(b))));
      }
      body = sealed;
    }
    const quint16 flags = (encrypted ? 1 : 0) | 0x800;
    const quint32 offset = static_cast<quint32>(out.size());
    detail::put32(out, 0x04034b50);
    detail::put16(out, 20);
    detail::put16(out, flags);
    detail::put16(out, 0);       // stored
    detail::put16(out, 0x6000);  // time
    detail::put16(out, 0x5821);  // date
    detail::put32(out, crc);
    detail::put32(out, static_cast<quint32>(body.size()));
    detail::put32(out, static_cast<quint32>(f.data.size()));
    detail::put16(out, static_cast<quint16>(name.size()));
    detail::put16(out, 0);
    out.append(name);
    out.append(body);

    detail::put32(central, 0x02014b50);
    detail::put16(central, 20);
    detail::put16(central, 20);
    detail::put16(central, flags);
    detail::put16(central, 0);
    detail::put16(central, 0x6000);
    detail::put16(central, 0x5821);
    detail::put32(central, crc);
    detail::put32(central, static_cast<quint32>(body.size()));
    detail::put32(central, static_cast<quint32>(f.data.size()));
    detail::put16(central, static_cast<quint16>(name.size()));
    detail::put16(central, 0);
    detail::put16(central, 0);
    detail::put16(central, 0);
    detail::put16(central, 0);
    detail::put32(central, folder ? 0x10 : 0);
    detail::put32(central, offset);
    central.append(name);
  }
  const quint32 centralOffset = static_cast<quint32>(out.size());
  out.append(central);
  detail::put32(out, 0x06054b50);
  detail::put16(out, 0);
  detail::put16(out, 0);
  detail::put16(out, static_cast<quint16>(files.size()));
  detail::put16(out, static_cast<quint16>(files.size()));
  detail::put32(out, static_cast<quint32>(central.size()));
  detail::put32(out, centralOffset);
  detail::put16(out, 0);
  return out;
}

// ---- the archive handler -----------------------------------------------------------------
// what the test wants the handler between the manager and the archive library to do
struct ArchiveScript
{
  bool invalid = false;
  // open() fails with this (when set) instead of opening
  bool failOpen                 = false;
  Archive::Error openError      = Archive::Error::ERROR_FAILED_TO_OPEN_ARCHIVE;
  // the archive opens only with this password, asked for at open() (as an archive with
  // encrypted headers does); the tries it allows
  std::wstring openPassword;
  int passwordAsks = 0;
  // how many times open() asks for it (an archive can ask again after a cancel)
  int passwordCalls = 1;
  // extract(): runs this long, calling the callbacks, and gives up when cancelled
  int extractMs = 0;
  enum class Outcome
  {
    Normal,
    // the error callback gets a message and extract() returns false
    FailWithMessage,
    // extract() returns false and the last error is set
    FailSilently,
    // the error callback gets a message and extract() returns true
    MessageButOk
  };
  Outcome outcome = Outcome::Normal;
  QString message;
  Archive::Error extractError = Archive::Error::ERROR_LIBRARY_ERROR;
  // runs after a real extraction (in the thread of extract()), with the folder
  std::function<void(const QString& dir)> afterExtract;
  // the thread extract() ran in
  std::thread::id extractThread;
  int extracts = 0;
  Archive::LogCallback log;
};

class ScriptedArchive : public Archive
{
public:
  ScriptedArchive(ArchiveScript* script) : m_Script(script), m_Inner(CreateArchive()) {}

  bool isValid() const override { return !m_Script->invalid && m_Inner->isValid(); }
  Error getLastError() const override
  {
    return m_Override ? *m_Override : m_Inner->getLastError();
  }
  void setLogCallback(LogCallback cb) override
  {
    m_Script->log = cb;
    m_Inner->setLogCallback(cb);
  }
  bool open(std::wstring const& path, PasswordCallback password) override
  {
    m_Override.reset();
    m_Cancelled = false;
    if (!m_Script->openPassword.empty()) {
      ++m_Script->passwordAsks;
      const std::wstring typed = password ? password() : std::wstring();
      for (int i = 1; i < m_Script->passwordCalls && password; ++i) {
        password();
      }
      if (typed == m_Script->openPassword) {
        return m_Inner->open(path, password);
      }
      m_Override = Error::ERROR_FAILED_TO_OPEN_ARCHIVE;
      return false;
    }
    if (m_Script->failOpen) {
      m_Override = m_Script->openError;
      return false;
    }
    return m_Inner->open(path, password);
  }
  void close() override { m_Inner->close(); }
  const std::vector<FileData*>& getFileList() const override { return m_Inner->getFileList(); }
  bool extract(std::wstring const& dir, ProgressCallback progress, FileChangeCallback change,
               ErrorCallback error) override
  {
    m_RanInner      = false;
    const bool done = run(dir, progress, change, error);
    if (!m_RanInner) {
      // the library forgets the output paths of an extraction that ends; so does this one
      for (FileData* file : m_Inner->getFileList()) {
        file->clearOutputFilePaths();
      }
    }
    return done;
  }
  bool run(std::wstring const& dir, ProgressCallback progress, FileChangeCallback change,
           ErrorCallback error)
  {
    using Outcome = ArchiveScript::Outcome;
    ++m_Script->extracts;
    m_Script->extractThread = std::this_thread::get_id();
    m_Override.reset();
    m_Cancelled = false;
    if (m_Script->extractMs > 0) {
      const auto end =
          std::chrono::steady_clock::now() + std::chrono::milliseconds(m_Script->extractMs);
      int step = 0;
      while (std::chrono::steady_clock::now() < end) {
        if (m_Cancelled) {
          m_Override = Error::ERROR_EXTRACT_CANCELLED;
          return false;
        }
        if (change) {
          change(FileChangeType::EXTRACTION_START, L"folder/file" + std::to_wstring(step) + L".txt");
        }
        if (progress) {
          progress(ProgressType::ARCHIVE, 10, 10);
          progress(ProgressType::EXTRACTION, 0, 0);
          progress(ProgressType::EXTRACTION, static_cast<uint64_t>(step % 10), 10);
        }
        ++step;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
      }
    }
    if (m_Cancelled) {
      m_Override = Error::ERROR_EXTRACT_CANCELLED;
      return false;
    }
    switch (m_Script->outcome) {
    case Outcome::FailWithMessage:
      if (error) {
        error(m_Script->message.toStdWString());
      }
      return false;
    case Outcome::FailSilently:
      m_Override = m_Script->extractError;
      return false;
    case Outcome::MessageButOk:
      if (error) {
        error(m_Script->message.toStdWString());
      }
      return true;
    default:
      break;
    }
    m_InInner       = true;
    m_RanInner      = true;
    const bool done = m_Inner->extract(dir, progress, change, error);
    m_InInner       = false;
    if (done && m_Script->afterExtract) {
      m_Script->afterExtract(QString::fromStdWString(dir));
    }
    return done;
  }
  void cancel() override
  {
    m_Cancelled = true;
    if (m_InInner) {
      m_Inner->cancel();
    }
  }

private:
  ArchiveScript* m_Script;
  std::unique_ptr<Archive> m_Inner;
  std::optional<Error> m_Override;
  std::atomic<bool> m_Cancelled{false};
  std::atomic<bool> m_InInner{false};
  bool m_RanInner = false;
};

// a file tree that isn't made from an archive
class PlainTree : public MOBase::IFileTree
{
public:
  PlainTree(std::shared_ptr<const MOBase::IFileTree> parent, QString name)
      : MOBase::FileTreeEntry(parent, name), MOBase::IFileTree()
  {}

protected:
  std::shared_ptr<MOBase::IFileTree>
  makeDirectory(std::shared_ptr<const MOBase::IFileTree> parent, QString name) const override
  {
    return std::make_shared<PlainTree>(parent, name);
  }
  bool doPopulate(std::shared_ptr<const MOBase::IFileTree>,
                  std::vector<std::shared_ptr<MOBase::FileTreeEntry>>&) const override
  {
    return true;
  }
  std::shared_ptr<MOBase::IFileTree> doClone() const override
  {
    return std::make_shared<PlainTree>(nullptr, name());
  }
};

// ---- installer plugins ---------------------------------------------------------------------
class SimpleInstaller : public MOBase::IPluginInstallerSimple
{
public:
  using Result = MOBase::IPluginInstaller::EInstallResult;

  QString m_Name = "Simple";
  unsigned int m_Priority = 10;
  bool m_Manual           = false;
  bool m_Supports         = true;
  Result m_Result         = Result::RESULT_SUCCESS;
  // runs inside install() (extract files, change the tree, throw...)
  std::function<void(MOBase::GuessedValue<QString>&, std::shared_ptr<MOBase::IFileTree>&)> m_Do;
  int m_Installs = 0;
  std::vector<QString> m_Starts, m_Ends;
  std::vector<bool> m_StartMods;
  std::vector<int> m_EndResults;
  bool m_ThrowOnEnd = false;

  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_Name; }
  QString author() const override { return "test"; }
  QString description() const override { return "test"; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  unsigned int priority() const override { return m_Priority; }
  bool isManualInstaller() const override { return m_Manual; }
  bool isArchiveSupported(std::shared_ptr<const MOBase::IFileTree>) const override
  {
    return m_Supports;
  }
  void onInstallationStart(QString const& archive, bool, MOBase::IModInterface* mod) override
  {
    m_Starts.push_back(archive);
    m_StartMods.push_back(mod != nullptr);
  }
  void onInstallationEnd(Result result, MOBase::IModInterface*) override
  {
    m_EndResults.push_back(static_cast<int>(result));
    if (m_ThrowOnEnd) {
      throw std::runtime_error("the list stayed");
    }
  }
  Result install(MOBase::GuessedValue<QString>& modName, std::shared_ptr<MOBase::IFileTree>& tree,
                 QString&, int&) override
  {
    ++m_Installs;
    if (m_Do) {
      m_Do(modName, tree);
    }
    return m_Result;
  }
  using MOBase::IPluginInstaller::manager;
};

class CustomInstaller : public MOBase::IPluginInstallerCustom
{
public:
  using Result = MOBase::IPluginInstaller::EInstallResult;

  QString m_Name = "Custom";
  unsigned int m_Priority = 20;
  bool m_Manual           = false;
  // the tree is supported / the file name alone is
  bool m_SupportsTree = false;
  bool m_SupportsName = true;
  std::set<QString> m_Extensions{"zip"};
  Result m_Result = Result::RESULT_SUCCESS;
  // runs inside install(): can set aside the mod through the host's testOverwrite
  std::function<void()> m_Do;
  int m_Installs = 0;
  QString m_LastArchive;

  bool init(MOBase::IOrganizer*) override { return true; }
  QString name() const override { return m_Name; }
  QString author() const override { return "test"; }
  QString description() const override { return "test"; }
  MOBase::VersionInfo version() const override { return {}; }
  QList<MOBase::PluginSetting> settings() const override { return {}; }
  unsigned int priority() const override { return m_Priority; }
  bool isManualInstaller() const override { return m_Manual; }
  bool isArchiveSupported(std::shared_ptr<const MOBase::IFileTree>) const override
  {
    return m_SupportsTree;
  }
  bool isArchiveSupported(const QString&) const override { return m_SupportsName; }
  std::set<QString> supportedExtensions() const override { return m_Extensions; }
  Result install(MOBase::GuessedValue<QString>&, QString, const QString& archive, const QString&,
                 int) override
  {
    ++m_Installs;
    m_LastArchive = archive;
    if (m_Do) {
      m_Do();
    }
    return m_Result;
  }
};

class FakeExtender : public MOBase::ScriptExtender
{
public:
  QString m_Dir;
  QString BinaryName() const override { return "skse64"; }
  QString PluginPath() const override { return "skse/plugins"; }
  QString loaderName() const override { return "skse64_loader.exe"; }
  QString loaderPath() const override { return m_Dir + "/skse64_loader.exe"; }
  QString savegameExtension() const override { return "skse"; }
  bool isInstalled() const override { return true; }
  QString getExtenderVersion() const override { return "2.2.6"; }
  WORD getArch() const override { return 0; }
};

// ---- the host --------------------------------------------------------------------------------
struct AskedText
{
  QString title, text, label, value;
  bool password = false;
  QString problem;  // what the problem callback said about the answer (or the value)
};

class FakeHost : public IInstallHost
{
public:
  using Layout = ScriptExtenderSetup::Layout;
  using Choice = ScriptExtenderSetup::Choice;

  ArchiveScript script;
  std::vector<MOBase::IPluginInstaller*> plugins;
  std::set<MOBase::IPluginInstaller*> disabled;

  bool keepBackup = false;
  std::vector<bool> keepBackupSet;
  // runs when the setting is saved: between the user's answer and the copy of the backup
  std::function<void()> onKeepBackupSet;
  std::map<int, int> categories;
  mutable std::vector<int> categoryAsks;
  mutable QStringList categoryGames;
  std::map<QString, QString> installFiles;  // installed mod -> its archive
  std::vector<std::pair<QString, QString>> repositories;
  // runs when installationFileOf() is asked for: the manager's step between setting a
  // mod aside and making the folder for the new version
  std::function<void(const QString&)> onInstallFileAsked;

  std::deque<std::optional<QString>> texts;
  std::vector<AskedText> asked;
  // what the problem callback is shown for each question
  QString probe;
  // the question throws instead of being asked
  bool askFails = false;
  std::deque<std::optional<OverwriteAnswer>> overwrites;
  std::vector<QString> overwriteMods;
  std::vector<std::pair<QString, QString>> notices;
  bool recycleFails = false;
  // runs when something is sent to the Recycle Bin, before the answer
  std::function<void(const QStringList&)> onRecycle;
  std::vector<QStringList> recycled;

  QString winrar;
  QString winrarVer = "7.13";
  bool winrarOk     = true;
  std::function<bool(const QString& archive, const QString& destination, QString& error,
                     bool& incomplete)>
      winrarRun;
  std::vector<QString> winrarArchives;

  std::shared_ptr<FakeExtender> extender;
  std::function<std::optional<Layout>(std::shared_ptr<MOBase::IFileTree>)> detect;
  std::deque<Choice> extenderChoices;
  QString extenderDir;
  QString copyError;
  QStringList copyRetired;
  std::vector<QString> steps;  // the problem each showScriptExtenderSteps() got
  std::vector<QStringList> records;
  QStringList copied;

  std::unique_ptr<Archive> createArchive() override
  {
    return std::make_unique<ScriptedArchive>(&script);
  }
  std::vector<MOBase::IPluginInstaller*> installers() const override { return plugins; }
  bool isInstallerEnabled(MOBase::IPluginInstaller* i) const override
  {
    return disabled.count(i) == 0;
  }
  bool keepBackupOnInstall() const override { return keepBackup; }
  void setKeepBackupOnInstall(bool keep) override
  {
    keepBackupSet.push_back(keep);
    keepBackup = keep;
    if (onKeepBackupSet) {
      onKeepBackupSet();
    }
  }
  std::optional<int> categoryFor(int nexusCategory, const QString& gameName) const override
  {
    categoryAsks.push_back(nexusCategory);
    categoryGames.push_back(gameName);
    const auto it = categories.find(nexusCategory);
    if (it == categories.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  // "Name-541-1-2.zip": the name, the mod id and the version of the file
  static bool splitName(const QString& fileName, QString& name, int& id, QString& version)
  {
    static const QRegularExpression re(R"(^(.+?)-(\d+)-(\d+(?:-\d+)*)\.\w+$)");
    const auto m = re.match(fileName);
    if (!m.hasMatch()) {
      return false;
    }
    name    = m.captured(1);
    id      = m.captured(2).toInt();
    version = m.captured(3).replace('-', '.');
    return true;
  }
  void parseNexusFileName(const QString& fileName, QString& modName, int& modID,
                          QString& version) const override
  {
    QString n, v;
    int id = 0;
    if (splitName(fileName, n, id, v)) {
      modName = n;
      modID   = id;
      version = v;
    }
  }
  void interpretNexusFileName(const QString& fileName, QString& modName,
                              int& modID) const override
  {
    QString n, v;
    int id = 0;
    if (splitName(fileName, n, id, v)) {
      modName = n;
      modID   = id;
    }
  }
  std::optional<QString> installationFileOf(const QString& modName) const override
  {
    if (onInstallFileAsked) {
      onInstallFileAsked(modName);
    }
    const auto it = installFiles.find(modName);
    if (it == installFiles.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  void setRepository(const QString& modName, const QString& repository) override
  {
    repositories.emplace_back(modName, repository);
  }

  std::optional<QString> askText(QWidget*, const QString& title, const QString& text,
                                 const QString& label, const QString& value, bool password,
                                 std::function<QString(const QString&)> problem) override
  {
    AskedText a{title, text, label, value, password, {}};
    if (askFails) {
      throw std::runtime_error("no one to ask");
    }
    std::optional<QString> answer;
    if (!texts.empty()) {
      answer = texts.front();
      texts.pop_front();
    }
    if (problem) {
      a.problem = problem(probe.isEmpty() ? value : probe);
    }
    asked.push_back(a);
    return answer;
  }
  std::optional<OverwriteAnswer> askOverwrite(QWidget*, const QString& modName, bool) override
  {
    overwriteMods.push_back(modName);
    std::optional<OverwriteAnswer> answer;
    if (!overwrites.empty()) {
      answer = overwrites.front();
      overwrites.pop_front();
    }
    return answer;
  }
  void notify(QWidget*, const QString& title, const QString& text) override
  {
    notices.emplace_back(title, text);
  }
  bool moveToRecycleBin(const QStringList& paths, QWidget*) override
  {
    recycled.push_back(paths);
    if (onRecycle) {
      onRecycle(paths);
    }
    if (recycleFails) {
      return false;
    }
    for (const QString& p : paths) {
      QDir(p).removeRecursively();
    }
    return true;
  }

  QString findWinRAR() override { return winrar; }
  QString winrarVersion(const QString&) override { return winrarVer; }
  bool winrarPatched(const QString&) override { return winrarOk; }
  bool winrarExtract(QWidget*, const QString&, const QString& archivePath,
                     const QString& destination, QString& error, bool& incomplete) override
  {
    winrarArchives.push_back(archivePath);
    if (winrarRun) {
      return winrarRun(archivePath, destination, error, incomplete);
    }
    return false;
  }

  std::shared_ptr<const MOBase::ScriptExtender> scriptExtender() override { return extender; }
  QString scriptExtenderName(const MOBase::ScriptExtender&) override { return "SKSE64"; }
  QString scriptExtenderPrefix(const MOBase::ScriptExtender&) override { return "skse64_"; }
  QDir scriptExtenderDir(const MOBase::ScriptExtender&) override { return QDir(extenderDir); }
  std::optional<Layout> detectScriptExtender(std::shared_ptr<MOBase::IFileTree> tree,
                                             const MOBase::ScriptExtender&) override
  {
    return detect ? detect(tree) : std::nullopt;
  }
  Choice askScriptExtender(QWidget*, const MOBase::ScriptExtender&, const Layout&) override
  {
    if (extenderChoices.empty()) {
      return Choice::Cancel;
    }
    const Choice c = extenderChoices.front();
    extenderChoices.pop_front();
    return c;
  }
  QString copyScriptExtender(const QList<QPair<QString, QString>>& files, const QDir&,
                             const QString&, QStringList* removed) override
  {
    for (const auto& f : files) {
      copied << f.first + "=" + QString::number(QFileInfo::exists(f.second));
    }
    if (removed) {
      *removed = copyRetired;
    }
    return copyError;
  }
  void showScriptExtenderSteps(QWidget*, const MOBase::ScriptExtender&, const QDir&,
                               const QStringList&, const QString& problem) override
  {
    steps.push_back(problem);
  }
  void recordScriptExtender(const QString&, const QDir&, const QStringList& names) override
  {
    records.push_back(names);
  }
};
}  // namespace insttest
