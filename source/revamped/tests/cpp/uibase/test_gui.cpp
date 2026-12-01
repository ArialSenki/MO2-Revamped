// MO2 Revamped: tests for the parts of uibase's logic that need a QApplication (not shipped),
// on the private desktop: the taskbar progress (its state is reached through a
// "#define private public" of the header; the layout is the same), which window the shell
// file operations belong to, deleteChildWidgets, iconForExecutable, and the "INI file is
// read-only" question of WriteRegistryValue answered through its buttons by a timer.
// Build and run: powershell -File run.ps1 -Only gui   (from this folder)
#include "test_common.h"

#include <QApplication>
#include <QCommandLinkButton>
#include <QDialog>
#include <QFile>
#include <QLabel>
#include <QMainWindow>
#include <QMutexLocker>
#include <QObject>
#include <QPointer>
#include <QPushButton>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

#include <Windows.h>
#include <map>
#include <shobjidl.h>

// the progress manager's members, to put a stale entry in
#define private public
#include <taskprogressmanager.h>
#undef private

#include <log.h>
#include <registry.h>
#include <utility.h>

using namespace MOBase;

static bool write(const QString& path, const QByteArray& data)
{
  QFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static void taskProgress()
{
  std::printf("== taskProgress\n");
  TaskProgressManager& tp = TaskProgressManager::instance();
  CHECK(&tp == &TaskProgressManager::instance());

  // ids count up
  const quint32 a = tp.getId();
  const quint32 b = tp.getId();
  CHECK(b == a + 1);

  // with no main window yet there is no taskbar: updates do nothing
  CHECK(tp.m_Taskbar == nullptr);
  CHECK(!tp.tryCreateTaskbar());
  CHECK(tp.m_CreateTries == 9);
  tp.updateProgress(a, 5, 10);
  CHECK(tp.m_Percentages.empty());
  tp.forgetMe(a);
  // out of tries it says so (once per call) and stops retrying
  tp.m_CreateTries = 0;
  CHECK(!tp.tryCreateTaskbar());
  CHECK(tp.m_CreateTries == -1);

  // a main window: the taskbar button is made
  QMainWindow window;
  window.winId();
  const bool created = tp.tryCreateTaskbar();
  CHECK(created);
  if (!created) {
    std::printf("SKIP: no taskbar interface here\n");
    return;
  }
  CHECK(tp.m_Taskbar != nullptr);
  CHECK(tp.m_WinId != nullptr);

  // progress of several tasks: the sum of the percentages over the tasks
  tp.updateProgress(a, 50, 100);
  tp.updateProgress(b, 30, 60);
  CHECK(tp.m_Percentages.size() == 2);
  CHECK(tp.m_Percentages[a].second == 50);
  CHECK(tp.m_Percentages[b].second == 50);
  tp.updateProgress(a, 100, 100);  // done: gone
  CHECK(tp.m_Percentages.size() == 1);
  tp.updateProgress(a, 1, 3);
  CHECK(tp.m_Percentages[a].second == 33);
  // more than the whole, and a task of no size: done
  tp.updateProgress(a, 7, 5);
  CHECK(tp.m_Percentages.count(a) == 0);
  tp.updateProgress(b, 4, 0);
  CHECK(tp.m_Percentages.empty());
  tp.updateProgress(a, 0, 0);  // nothing to erase
  CHECK(tp.m_Percentages.empty());
  tp.updateProgress(a, 10, 100);
  tp.forgetMe(a);
  CHECK(tp.m_Percentages.empty());
  tp.forgetMe(a);  // already gone

  // a task that hasn't moved for 15 seconds is dropped when the total is shown
  if (QTime::currentTime() > QTime(0, 1)) {
    tp.m_Percentages[999] = std::make_pair(QTime::currentTime().addSecs(-60), qint64(40));
    tp.updateProgress(a, 20, 100);
    CHECK(tp.m_Percentages.count(999) == 0);
    CHECK(tp.m_Percentages.count(a) == 1);
    tp.forgetMe(a);
  }
  // the last of them: no progress shown
  tp.updateProgress(b, 1, 2);
  tp.updateProgress(b, 2, 2);
  CHECK(tp.m_Percentages.empty());
}

static void shellOwners()
{
  std::printf("== shellOwners\n");
  const QString dir = uitest::scratchDir("gui1");
  CHECK(write(dir + "/a.txt", "a"));

  // the main window owns the file operation
  QMainWindow window;
  window.show();
  QApplication::processEvents();
  CHECK(shellCopy(dir + "/a.txt", dir + "/b.txt", true));
  CHECK(QFile::exists(dir + "/b.txt"));

  // a modal dialog on top of it does
  QDialog modal(&window);
  modal.setModal(true);
  modal.show();
  QApplication::processEvents();
  CHECK(QApplication::activeModalWidget() == &modal);
  CHECK(shellCopy(dir + "/a.txt", dir + "/c.txt", true));
  CHECK(QFile::exists(dir + "/c.txt"));
  // a widget given by the caller does
  QDialog given;
  CHECK(shellCopy(QStringList{dir + "/a.txt"}, QStringList{dir + "/d.txt"}, &given));
  CHECK(QFile::exists(dir + "/d.txt"));
  // a hidden modal widget doesn't count: back to the main window
  modal.hide();
  QApplication::processEvents();
  CHECK(shellCopy(dir + "/a.txt", dir + "/e.txt", true));
  CHECK(QFile::exists(dir + "/e.txt"));
  // no window shown at all
  window.hide();
  QApplication::processEvents();
  CHECK(shellCopy(dir + "/a.txt", dir + "/f.txt", true));
  CHECK(QFile::exists(dir + "/f.txt"));
}

static void widgetsAndIcons()
{
  std::printf("== widgetsAndIcons\n");
  QWidget w;
  auto* layout = new QVBoxLayout(&w);
  auto* label  = new QLabel("a", &w);
  layout->addWidget(label);
  layout->addSpacing(8);
  layout->addWidget(new QPushButton("b", &w));
  layout->addLayout(new QVBoxLayout);
  CHECK(layout->count() == 4);
  QPointer<QLabel> guard(label);
  deleteChildWidgets(&w);
  CHECK(layout->count() == 0);
  CHECK(guard.isNull());

  QWidget bare;  // no layout: nothing to do
  deleteChildWidgets(&bare);
  QWidget empty;
  new QVBoxLayout(&empty);
  deleteChildWidgets(&empty);

  // an executable's own icon, and the stand-in for what has none
  CHECK(!iconForExecutable("C:/Windows/System32/notepad.exe").isNull());
  const QString dir = uitest::scratchDir("gui2");
  CHECK(write(dir + "/plain.txt", "text"));
  (void)iconForExecutable(dir + "/plain.txt");
  (void)iconForExecutable(dir + "/missing.exe");
}

// clicks the button with this text in the dialog that is open, when there is one
class Clicker : public QObject
{
public:
  Clicker(QString text, bool reject = false) : m_text(std::move(text)), m_reject(reject)
  {
    m_timer.setInterval(20);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    m_timer.start();
  }
  bool clicked = false;
  QString seenTitle;

private:
  void tick()
  {
    QWidget* m = QApplication::activeModalWidget();
    auto* dialog = qobject_cast<QDialog*>(m);
    if (dialog == nullptr || clicked) {
      return;
    }
    seenTitle = dialog->windowTitle();
    if (m_reject) {
      clicked = true;
      dialog->reject();
      return;
    }
    for (auto* b : dialog->findChildren<QAbstractButton*>()) {
      if (b->text().remove('&') == m_text) {
        clicked = true;
        b->click();
        return;
      }
    }
  }

  QString m_text;
  bool m_reject;
  QTimer m_timer;
};

static DWORD attrs(const QString& path)
{
  return ::GetFileAttributesW(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(path).utf16()));
}

static void makeReadOnly(const QString& path, bool on)
{
  const auto w = QDir::toNativeSeparators(path).toStdWString();
  DWORD a      = ::GetFileAttributesW(w.c_str());
  a            = on ? (a | FILE_ATTRIBUTE_READONLY) : (a & ~FILE_ATTRIBUTE_READONLY);
  ::SetFileAttributesW(w.c_str(), a);
}

static QByteArray content(const QString& path)
{
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static void readOnlyQuestions()
{
  std::printf("== readOnlyQuestions\n");
  const QString dir = uitest::scratchDir("gui3");
  auto native       = [](const QString& p) { return QDir::toNativeSeparators(p).toStdWString(); };

  // "Clear the read-only flag": written, the flag stays off, and the same file isn't asked about again
  const QString one = dir + "/one.ini";
  CHECK(write(one, "[S]\r\nK=old\r\n"));
  makeReadOnly(one, true);
  {
    Clicker c("Clear the read-only flag");
    const auto w = native(one);
    CHECK(WriteRegistryValue(L"S", L"K", L"new", w.c_str()));
    CHECK(c.clicked);
    CHECK_STR(c.seenTitle, "INI file is read-only");
  }
  CHECK(content(one).contains("K=new"));
  CHECK(!(attrs(one) & FILE_ATTRIBUTE_READONLY));
  // read-only again: the answer for this file is remembered for the session, no question
  makeReadOnly(one, true);
  {
    Clicker c("never needed");
    const auto w = native(one);
    CHECK(WriteRegistryValue(L"S", L"K", L"again", w.c_str()));
    CHECK(!c.clicked);
  }
  CHECK(content(one).contains("K=again"));

  // "Allow the write once": written, and the flag is put back
  const QString two = dir + "/two.ini";
  CHECK(write(two, "[S]\r\nK=old\r\n"));
  makeReadOnly(two, true);
  {
    Clicker c("Allow the write once");
    const auto w = native(two);
    CHECK(WriteRegistryValue(L"S", L"K", L"once", w.c_str()));
    CHECK(c.clicked);
  }
  CHECK(content(two).contains("K=once"));
  CHECK(attrs(two) & FILE_ATTRIBUTE_READONLY);

  // "Skip this file": not written, still read-only, and not asked again
  const QString three = dir + "/three.ini";
  CHECK(write(three, "[S]\r\nK=old\r\n"));
  makeReadOnly(three, true);
  {
    Clicker c("Skip this file");
    const auto w = native(three);
    CHECK(!WriteRegistryValue(L"S", L"K", L"skipped", w.c_str()));
    CHECK(c.clicked);
  }
  CHECK(content(three).contains("K=old"));
  CHECK(attrs(three) & FILE_ATTRIBUTE_READONLY);
  {
    Clicker c("never needed");
    const auto w = native(three);
    CHECK(!WriteRegistryValue(L"S", L"K", L"skipped again", w.c_str()));
    CHECK(!c.clicked);
  }

  // the question closed without an answer: the same as skipping
  const QString four = dir + "/four.ini";
  CHECK(write(four, "[S]\r\nK=old\r\n"));
  makeReadOnly(four, true);
  {
    Clicker c("", true);
    const auto w = native(four);
    CHECK(!WriteRegistryValue(L"S", L"K", L"closed", w.c_str()));
    CHECK(c.clicked);
  }
  CHECK(content(four).contains("K=old"));
  CHECK(attrs(four) & FILE_ATTRIBUTE_READONLY);

  for (const QString& f : {one, two, three, four}) {
    makeReadOnly(f, false);
  }
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  QApplication app(argc, argv);
  // the taskbar button is a COM object; the Windows platform initializes COM for the
  // program, the offscreen one doesn't
  const HRESULT com = ::OleInitialize(nullptr);
  CHECK(SUCCEEDED(com));
  taskProgress();
  shellOwners();
  widgetsAndIcons();
  readOnlyQuestions();
  return uitest::finish("test_gui");
}
