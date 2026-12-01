// MO2 Revamped: tests for renaming files with the user's say (filerenamer.cpp, not
// shipped): a target that is free, one that has to be replaced (silently, never, or
// asking: yes, no, yes to all, no to all, cancel), a replacement that can't be removed
// and a rename that fails. The boxes are answered by a timer. Build and run: run.ps1 in
// this folder.
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "filerenamer.h"

#include <QApplication>
#include <QWidget>

#include <functional>

namespace
{
QString g_dir;
int g_n = 0;

// run for each line the renamer logs: the moment between two of its steps
std::function<void(const std::string&)> g_onLine;

void watchLog(MOBase::log::Entry e)
{
  kit::onLog(e);
  if (g_onLine) {
    g_onLine(e.message);
  }
}

// a pair of files: the one to rename, and the one in its way (or not)
struct Pair
{
  QString from, to;
};

Pair make(bool targetExists)
{
  const QString base = g_dir + "/p" + QString::number(++g_n);
  Pair p{base + "-from.txt", base + "-to.txt"};
  kit::write(p.from, "from");
  if (targetExists) {
    kit::write(p.to, "old");
  }
  return p;
}

using R = FileRenamer;

QFlags<FileRenamer::RenameFlags> fl(int v)
{
  return QFlags<FileRenamer::RenameFlags>(QFlag(v));
}
using B = QMessageBox;
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("filerenamer_test");
  kit::DialogCloser closer;
  QWidget parent;
  g_dir = kit::scratch("filerenamer");

  // a renamer that isn't told what it does falls back to hiding
  {
    R r(&parent, fl(0));
    CHECK(kit::logHas("missing hide flag"));
    auto p = make(false);
    CHECK(r.rename(p.from, p.to) == R::RESULT_OK);
    CHECK(kit::read(p.to) == "from");
    CHECK(!QFileInfo::exists(p.from));
  }

  // the target is free
  {
    R r(&parent, fl(R::HIDE));
    auto p = make(false);
    CHECK(r.rename(p.from, p.to) == R::RESULT_OK);
    CHECK(closer.closed == 0);
  }

  // replace all and replace none: no question
  {
    R all(&parent, fl(R::HIDE | R::REPLACE_ALL));
    auto p = make(true);
    CHECK(all.rename(p.from, p.to) == R::RESULT_OK);
    CHECK(kit::read(p.to) == "from");
    R none(&parent, fl(R::UNHIDE | R::REPLACE_NONE));
    p = make(true);
    CHECK(none.rename(p.from, p.to) == R::RESULT_SKIP);
    CHECK(kit::read(p.to) == "old");
    CHECK(QFileInfo::exists(p.from));
    CHECK(closer.closed == 0);
  }

  // asking, one file: the text says whether the file is hidden or visible
  {
    R hide(&parent, fl(R::HIDE));
    closer.answers = {B::Yes};
    auto p         = make(true);
    CHECK(hide.rename(p.from, p.to) == R::RESULT_OK);
    CHECK(kit::read(p.to) == "from");
    CHECK(closer.texts.back().contains("hidden file"));

    R unhide(&parent, fl(R::UNHIDE));
    closer.answers = {B::No};
    p              = make(true);
    CHECK(unhide.rename(p.from, p.to) == R::RESULT_SKIP);
    CHECK(kit::read(p.to) == "old");
    CHECK(closer.texts.back().contains("visible file"));
  }

  // several files: yes to all, then the next ones don't ask
  {
    R r(&parent, fl(R::HIDE | R::MULTIPLE));
    closer.answers = {B::YesToAll};
    auto p         = make(true);
    CHECK(r.rename(p.from, p.to) == R::RESULT_OK);
    const int asked = closer.closed;
    p               = make(true);
    CHECK(r.rename(p.from, p.to) == R::RESULT_OK);
    CHECK(closer.closed == asked);
  }

  // no to all
  {
    R r(&parent, fl(R::HIDE | R::MULTIPLE));
    closer.answers = {B::NoToAll};
    auto p         = make(true);
    CHECK(r.rename(p.from, p.to) == R::RESULT_SKIP);
    const int asked = closer.closed;
    p               = make(true);
    CHECK(r.rename(p.from, p.to) == R::RESULT_SKIP);
    CHECK(closer.closed == asked);
  }

  // cancel
  {
    R r(&parent, fl(R::UNHIDE | R::MULTIPLE));
    closer.answers = {B::Cancel};
    auto p         = make(true);
    CHECK(r.rename(p.from, p.to) == R::RESULT_CANCEL);
    CHECK(kit::read(p.to) == "old");
  }

  // the file in the way can't be removed: another program holds it open
  {
    R single(&parent, fl(R::HIDE));
    auto p   = make(true);
    HANDLE h = ::CreateFileW(p.to.toStdWString().c_str(), GENERIC_READ, 0, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    closer.answers = {B::Yes, B::Ok};  // replace it; then the box that says it failed
    CHECK(single.rename(p.from, p.to) == R::RESULT_SKIP);
    CHECK(kit::logHas("failed to remove"));
    CHECK(closer.texts.back().contains("Failed to remove"));
    ::CloseHandle(h);

    // with several files the box can cancel the rest
    R multi(&parent, fl(R::HIDE | R::MULTIPLE));
    p = make(true);
    h = ::CreateFileW(p.to.toStdWString().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL, nullptr);
    closer.answers = {B::Yes, B::Cancel};
    CHECK(multi.rename(p.from, p.to) == R::RESULT_CANCEL);
    ::CloseHandle(h);

    // ... or go on to the next one
    p = make(true);
    h = ::CreateFileW(p.to.toStdWString().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL, nullptr);
    closer.answers = {B::Yes, B::Ok};
    CHECK(multi.rename(p.from, p.to) == R::RESULT_SKIP);
    ::CloseHandle(h);
  }

  // the rename itself fails: the source isn't there
  {
    R single(&parent, fl(R::HIDE));
    closer.answers = {B::Ok};
    CHECK(single.rename(g_dir + "/not-there.txt", g_dir + "/target.txt") == R::RESULT_SKIP);
    CHECK(kit::logHas("failed to rename"));
    CHECK(closer.texts.back().contains("Failed to rename file"));

    R multi(&parent, fl(R::UNHIDE | R::MULTIPLE));
    closer.answers = {B::Cancel};
    CHECK(multi.rename(g_dir + "/not-there.txt", g_dir + "/target.txt") == R::RESULT_CANCEL);
    closer.answers = {B::Ok};
    CHECK(multi.rename(g_dir + "/not-there.txt", g_dir + "/target.txt") == R::RESULT_SKIP);
  }

  // replacing, and the rename then fails: the file that was in the way is still there.
  // The names in the folder show that nothing is left under a temporary one
  const auto names = [](const QString& dir) {
    return QDir(dir).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                               QDir::Name);
  };
  {
    const QString dir = kit::scratch("filerenamer-busy");
    kit::write(dir + "/a.txt", "new");
    kit::write(dir + "/a.txt.mohidden", "old");
    // another program holds the source: it can be read, not renamed
    HANDLE h = ::CreateFileW((dir + "/a.txt").toStdWString().c_str(), GENERIC_READ,
                             FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    R single(&parent, fl(R::HIDE));
    closer.answers = {B::Yes, B::Ok};
    CHECK(single.rename(dir + "/a.txt", dir + "/a.txt.mohidden") == R::RESULT_SKIP);
    CHECK(closer.texts.back().contains("Failed to rename file"));
    CHECK(kit::read(dir + "/a.txt.mohidden") == "old");
    CHECK((names(dir) == QStringList{"a.txt", "a.txt.mohidden"}));

    R all(&parent, fl(R::HIDE | R::MULTIPLE | R::REPLACE_ALL));
    closer.answers = {B::Cancel};
    CHECK(all.rename(dir + "/a.txt", dir + "/a.txt.mohidden") == R::RESULT_CANCEL);
    CHECK(kit::read(dir + "/a.txt.mohidden") == "old");
    ::CloseHandle(h);
    CHECK(kit::read(dir + "/a.txt") == "new");

    // free again: replaced, and only the new one is left
    CHECK(all.rename(dir + "/a.txt", dir + "/a.txt.mohidden") == R::RESULT_OK);
    CHECK(kit::read(dir + "/a.txt.mohidden") == "new");
    CHECK((names(dir) == QStringList{"a.txt.mohidden"}));
  }

  // the source vanished between the list and the click
  {
    const QString dir = kit::scratch("filerenamer-gone");
    kit::write(dir + "/b.txt", "old");
    R r(&parent, fl(R::UNHIDE | R::REPLACE_ALL));
    closer.answers = {B::Ok};
    CHECK(r.rename(dir + "/b.txt.mohidden", dir + "/b.txt") == R::RESULT_SKIP);
    CHECK(kit::read(dir + "/b.txt") == "old");
    CHECK((names(dir) == QStringList{"b.txt"}));
  }

  // a file that has the temporary name is nobody's to touch; a name of 250 characters
  // can still be replaced
  {
    const QString dir  = kit::scratch("filerenamer-names");
    const QString longName = QString(246, 'n') + ".txt";
    for (const QString& name : {QString("c.txt"), longName}) {
      kit::write(dir + "/" + name, "old");
      kit::write(dir + "/" + name.left(200) + ".mo2tmp", "someone's");
      kit::write(dir + "/src", "new");
      R r(&parent, fl(R::HIDE | R::REPLACE_ALL));
      CHECK(r.rename(dir + "/src", dir + "/" + name) == R::RESULT_OK);
      CHECK(kit::read(dir + "/" + name) == "new");
      CHECK(kit::read(dir + "/" + name.left(200) + ".mo2tmp") == "someone's");
      CHECK(names(dir).size() == 2);
      QFile::remove(dir + "/" + name);
      QFile::remove(dir + "/" + name.left(200) + ".mo2tmp");
    }
  }

  // what can't be removed (read-only, a folder) is left as it was, the source too
  {
    const QString dir = kit::scratch("filerenamer-readonly");
    kit::write(dir + "/d.txt", "new");
    kit::write(dir + "/d.txt.mohidden", "old");
    CHECK(QFile::setPermissions(dir + "/d.txt.mohidden",
                                QFile::ReadOwner | QFile::ReadUser));
    R r(&parent, fl(R::HIDE));
    closer.answers = {B::Yes, B::Ok};
    CHECK(r.rename(dir + "/d.txt", dir + "/d.txt.mohidden") == R::RESULT_SKIP);
    CHECK(closer.texts.back().contains("Failed to remove"));
    CHECK(kit::read(dir + "/d.txt") == "new");
    CHECK(kit::read(dir + "/d.txt.mohidden") == "old");
    CHECK((names(dir) == QStringList{"d.txt", "d.txt.mohidden"}));
    QFile::setPermissions(dir + "/d.txt.mohidden", QFile::ReadOwner | QFile::WriteOwner);

    kit::write(dir + "/e", "new");
    kit::write(dir + "/e.mohidden/inside.txt", "inside");
    closer.answers = {B::Yes, B::Ok};
    CHECK(r.rename(dir + "/e", dir + "/e.mohidden") == R::RESULT_SKIP);
    CHECK(closer.texts.back().contains("Failed to remove"));
    CHECK(kit::read(dir + "/e") == "new");
    CHECK(kit::read(dir + "/e.mohidden/inside.txt") == "inside");
    CHECK(names(dir).size() == 4);
  }

  // what can't be removed, with several files: Cancel stops there, everything as it was
  {
    const QString dir = kit::scratch("filerenamer-cancel");
    kit::write(dir + "/f.txt", "new");
    kit::write(dir + "/f.txt.mohidden", "old");
    CHECK(QFile::setPermissions(dir + "/f.txt.mohidden",
                                QFile::ReadOwner | QFile::ReadUser));
    R r(&parent, fl(R::HIDE | R::MULTIPLE));
    closer.answers = {B::Yes, B::Cancel};
    CHECK(r.rename(dir + "/f.txt", dir + "/f.txt.mohidden") == R::RESULT_CANCEL);
    CHECK(kit::read(dir + "/f.txt") == "new");
    CHECK(kit::read(dir + "/f.txt.mohidden") == "old");
    CHECK((names(dir) == QStringList{"f.txt", "f.txt.mohidden"}));
    QFile::setPermissions(dir + "/f.txt.mohidden", QFile::ReadOwner | QFile::WriteOwner);
  }

  MOBase::log::getDefault().setCallback(watchLog);

  // the rename fails and a new file takes the target's name before the old one is back:
  // the old one stays under its temporary name, said in the log, and nothing is lost
  {
    const QString dir = kit::scratch("filerenamer-putback");
    kit::write(dir + "/g.txt", "new");
    kit::write(dir + "/g.txt.mohidden", "old");
    HANDLE h = ::CreateFileW((dir + "/g.txt").toStdWString().c_str(), GENERIC_READ,
                             FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    g_onLine = [&](const std::string& line) {
      if (line.find("failed to rename") != std::string::npos) {
        kit::write(dir + "/g.txt.mohidden", "newcomer");
      }
    };
    R r(&parent, fl(R::HIDE | R::REPLACE_ALL));
    kit::logLines().clear();
    closer.answers = {B::Ok};
    CHECK(r.rename(dir + "/g.txt", dir + "/g.txt.mohidden") == R::RESULT_SKIP);
    g_onLine = nullptr;
    ::CloseHandle(h);
    CHECK(kit::logHas("failed to put"));
    CHECK(kit::read(dir + "/g.txt") == "new");
    CHECK(kit::read(dir + "/g.txt.mohidden") == "newcomer");
    CHECK(kit::read(dir + "/g.txt.mohidden.mo2tmp") == "old");
  }

  // the replaced file can't be removed and the rename can't be undone: both are kept,
  // the old one under its temporary name
  {
    const QString dir = kit::scratch("filerenamer-undo");
    kit::write(dir + "/h.txt", "new");
    kit::write(dir + "/h.txt.mohidden", "old");
    CHECK(QFile::setPermissions(dir + "/h.txt.mohidden",
                                QFile::ReadOwner | QFile::ReadUser));
    g_onLine = [&](const std::string& line) {
      if (line.find("failed to remove") != std::string::npos) {
        kit::write(dir + "/h.txt", "newcomer");
      }
    };
    R r(&parent, fl(R::HIDE | R::REPLACE_ALL));
    kit::logLines().clear();
    const int boxes = closer.closed;
    CHECK(r.rename(dir + "/h.txt", dir + "/h.txt.mohidden") == R::RESULT_OK);
    g_onLine = nullptr;
    CHECK(kit::logHas("failed to undo the rename"));
    CHECK(closer.closed == boxes);
    CHECK(kit::read(dir + "/h.txt") == "newcomer");
    CHECK(kit::read(dir + "/h.txt.mohidden") == "new");
    CHECK(kit::read(dir + "/h.txt.mohidden.mo2tmp") == "old");
    QFile::setPermissions(dir + "/h.txt.mohidden.mo2tmp",
                          QFile::ReadOwner | QFile::WriteOwner);
  }
  MOBase::log::getDefault().setCallback(kit::onLog);

  return kit::finish("filerenamer_test");
}
