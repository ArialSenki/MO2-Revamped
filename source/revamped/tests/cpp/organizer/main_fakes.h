// MO2 Revamped: stand-ins for everything main.cpp starts (not shipped): the application,
// the command line, the single-instance lock, the instances, the core, the settings, the
// environment and the "already open" window. main_test.cpp includes this before main.cpp:
// the include guards below keep the real headers out of that translation unit. What they
// are asked is written to start_fakes::calls.
#pragma once

#define MODORGANIZER_COMMANDLINE_INCLUDED
#define ENV_ENV_H
#define MODORGANIZER_INSTANCEMANAGER_INCLUDED
#define LOGBUFFER_H
#define MOAPPLICATION_H
#define MODORGANIZER_MOMULTIPROCESS_INCLUDED
#define ORGANIZERCORE_H
#define FLUENTDIALOGS_H

#include <utility.h>

#include <QApplication>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace start_fakes
{
inline QStringList calls;
inline void note(const QString& what)
{
  calls << what;
}

// env
inline bool wine         = false;
inline bool dumpWorks    = true;
inline int dumps         = 0;
inline std::wstring dumpPath;

// the command line
inline std::optional<int> early, postApplication, postMultiProcess, postOrganizer;
inline bool multiple = false;
inline bool pick     = false;
inline bool forwards = false;
inline std::optional<QString> instance, profile;

// the lock
inline bool lockFails = false;
inline bool ephemeral = false;

// the application: what setup() and run() give, in turn; empty: 0
inline std::deque<int> setups;
inline std::optional<int> runResult;
inline int setupThrows = 0;  // 1: a std::exception, 2: something else
inline std::function<void()> onApplication, onApplicationEnd;
inline QString scaleSeen;
inline int fontStrategy = 0;

// the instances
inline std::optional<QString> overridden;
inline bool eldenRingOnly = false;

// the settings
inline int scale       = 100;
inline bool greyscale  = false;
inline QString language;
}  // namespace start_fakes

namespace env
{
enum class CoreDumpTypes
{
  None,
  Mini,
  Data,
  Full
};

inline bool runningUnderWine()
{
  return start_fakes::wine;
}

inline QString wineVersion()
{
  return "9.0-test";
}

// main.cpp fills Wine's missing pieces (mscms colour profile) before Qt starts
inline int wineGapsFilled = 0;
inline void fillWineGaps()
{
  ++wineGapsFilled;
}

inline bool coredump(const wchar_t* dir, CoreDumpTypes, _EXCEPTION_POINTERS*)
{
  ++start_fakes::dumps;
  start_fakes::dumpPath = dir ? dir : L"";
  return start_fakes::dumpWorks;
}
}  // namespace env

class MOMultiProcess
{
public:
  explicit MOMultiProcess(bool allowMultiple)
  {
    start_fakes::note(QString("lock %1").arg(allowMultiple));
    if (start_fakes::lockFails) {
      throw std::runtime_error("no shared memory");
    }
  }
  bool ephemeral() const { return start_fakes::ephemeral; }
};

class OrganizerCore
{
public:
  static std::wstring getGlobalCoreDumpPath() { return s_path; }
  static env::CoreDumpTypes getGlobalCoreDumpType()
  {
    return env::CoreDumpTypes::Mini;
  }
  static inline std::wstring s_path;
};

class InstanceManager
{
public:
  static InstanceManager& singleton()
  {
    static InstanceManager manager;
    return manager;
  }
  std::optional<QString> overriddenInstance() const { return start_fakes::overridden; }
  void overrideInstance(const QString& name)
  {
    start_fakes::note("override.instance " + name);
  }
  void overrideProfile(const QString& name)
  {
    start_fakes::note("override.profile " + name);
  }
  bool isEldenRingOnlyPortableMode() const { return start_fakes::eldenRingOnly; }
};

class Settings
{
public:
  static QString defaultInterfaceStyleName() { return "dark.qss"; }
};

class GlobalSettings
{
public:
  static int interfaceScaleBeforeApplication() { return start_fakes::scale; }
  static bool greyscaleText() { return start_fakes::greyscale; }
  static QString language() { return start_fakes::language; }
  static QString systemLanguage() { return "xx_SYSTEM"; }
};

void initLogging();

class MOApplication : public QApplication
{
public:
  MOApplication(int& argc, char** argv) : QApplication(argc, argv)
  {
    start_fakes::note("app.make");
    start_fakes::scaleSeen = qEnvironmentVariable("QT_SCALE_FACTOR");
    if (start_fakes::onApplication) {
      start_fakes::onApplication();
    }
  }
  ~MOApplication() override
  {
    start_fakes::fontStrategy = QApplication::font().styleStrategy();
    if (start_fakes::onApplicationEnd) {
      start_fakes::onApplicationEnd();
    }
    start_fakes::note("app.destroy");
  }
  void firstTimeSetup(MOMultiProcess&) { start_fakes::note("app.firstTimeSetup"); }
  int setup(MOMultiProcess&, bool forceSelect)
  {
    start_fakes::note(QString("app.setup %1").arg(forceSelect));
    if (start_fakes::setupThrows == 1) {
      throw std::runtime_error("setup broke");
    }
    if (start_fakes::setupThrows == 2) {
      throw 42;
    }
    if (start_fakes::setups.empty()) {
      return 0;
    }
    const int r = start_fakes::setups.front();
    start_fakes::setups.pop_front();
    return r;
  }
  int run(MOMultiProcess&)
  {
    start_fakes::note("app.run");
    return start_fakes::runResult.value_or(0);
  }
  void resetForRestart() { start_fakes::note("app.reset"); }
  OrganizerCore& core() { return m_core; }
  bool setStyleFile(const QString& style)
  {
    start_fakes::note("app.style " + style);
    return true;
  }

private:
  OrganizerCore m_core;
};

namespace cl
{
class CommandLine
{
public:
  std::optional<int> process(const std::wstring&)
  {
    start_fakes::note("cl.process");
    return start_fakes::early;
  }
  bool multiple() const { return start_fakes::multiple; }
  bool pick() const { return start_fakes::pick; }
  std::optional<QString> instance() const
  {
    return m_cleared ? std::nullopt : start_fakes::instance;
  }
  std::optional<QString> profile() const
  {
    return m_cleared ? std::nullopt : start_fakes::profile;
  }
  std::optional<int> runPostApplication(MOApplication&)
  {
    start_fakes::note("cl.postApplication");
    return start_fakes::postApplication;
  }
  bool forwardToPrimary(MOMultiProcess&)
  {
    start_fakes::note("cl.forward");
    return start_fakes::forwards;
  }
  std::optional<int> runPostMultiProcess(MOMultiProcess&)
  {
    start_fakes::note("cl.postMultiProcess");
    return start_fakes::postMultiProcess;
  }
  std::optional<int> runPostOrganizer(OrganizerCore&)
  {
    start_fakes::note("cl.postOrganizer");
    return start_fakes::postOrganizer;
  }
  void clear()
  {
    start_fakes::note("cl.clear");
    m_cleared = true;
  }

private:
  bool m_cleared = false;
};
}  // namespace cl

class FluentContentDialog : public QDialog
{
public:
  FluentContentDialog(QWidget* parent, const QString& objectName, const QString& title,
                      const QString& text)
      : QDialog(parent)
  {
    setObjectName(objectName);
    setWindowTitle(title);
    m_layout = new QVBoxLayout(this);
    m_layout->addWidget(new QLabel(text, this));
  }
  QPushButton* addButton(const QString& text, bool primary)
  {
    auto* button = new QPushButton(text, this);
    button->setDefault(primary);
    m_layout->addWidget(button);
    return button;
  }

private:
  QVBoxLayout* m_layout;
};
