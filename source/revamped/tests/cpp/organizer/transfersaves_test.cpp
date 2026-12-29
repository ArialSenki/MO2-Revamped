// MO2 Revamped: tests for transfersavesdialog.cpp (not shipped), the window that copies and
// moves a character's saves between the game's folder and a profile: real files in the temp
// folder, a fake game that lists them and a profile stand-in (transfersaves_fakes.h).
// transfersavesdialog.cpp is part of this source: the shell's copy and move are stand-ins
// that can fail the ways Windows does, and nothing is opened in Explorer.
// Build and run: coverage.ps1 -Only organizer -OnlyTests transfersaves_test
#include "modinfo_testgame.h"
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "fluentpanels.h"
#include "isavegame.h"
#include "savegameinfo.h"
#include "tutorabledialog.h"

#include <log.h>
#include <tutorialmanager.h>
#include <utility.h>

#include <QDateTime>
#include <QListWidget>
#include <QPushButton>
#include <QToolButton>

#include <functional>

namespace
{
// what the stand-in copy or move does next
enum class Shell
{
  Works,
  Fails,    // returns false, nothing done
  Skips,    // says yes without doing anything (a file the user skipped)
  Partial,  // leaves a part of the file and fails
  Short     // leaves a part of the file and says yes
};

Shell g_shell = Shell::Works;
// run before the stand-in works, with (source, destination)
std::function<void(const QString&, const QString&)> g_before;
QStringList g_calls;
QStringList g_explored;

bool transfer(bool move, const QString& source, const QString& destination)
{
  g_calls << QString("%1 %2")
                 .arg(move ? "move" : "copy")
                 .arg(QFileInfo(source).fileName());
  if (g_before) {
    g_before(source, destination);
  }
  switch (g_shell) {
  case Shell::Fails:
    return false;
  case Shell::Skips:
    return true;
  case Shell::Partial:
    kit::write(destination, kit::read(source).left(1));
    return false;
  case Shell::Short:
    kit::write(destination, kit::read(source).left(1));
    return true;
  case Shell::Works:
    break;
  }
  QDir().mkpath(QFileInfo(destination).absolutePath());
  return move ? QFile::rename(source, destination) : QFile::copy(source, destination);
}
}  // namespace

bool testShellCopy(const QString& source, const QString& destination, bool, QWidget*)
{
  return transfer(false, source, destination);
}

bool testShellMove(const QString& source, const QString& destination, bool, QWidget*)
{
  return transfer(true, source, destination);
}

namespace testshell
{
void Explore(const QString& path)
{
  g_explored << path;
}
}  // namespace testshell

// the source uses this namespace, which its other includes declare in the program
namespace MOShared
{
}

#define shellCopy ::testShellCopy
#define shellMove ::testShellMove
#define shell testshell
#include "transfersavesdialog.cpp"
#undef shell
#undef shellMove
#undef shellCopy

#include <QApplication>

void setExceptionHandlers() {}

namespace
{
QString g_root;

QString game(const QString& file = {})
{
  return file.isEmpty() ? g_root + "/game" : g_root + "/game/" + file;
}

QString local(const QString& file = {})
{
  return file.isEmpty() ? g_root + "/profile" : g_root + "/profile/" + file;
}

// "<character>_<number>.ess", with a script extender's file beside it when there is one
class Save : public MOBase::ISaveGame
{
public:
  explicit Save(const QString& path) : m_path(path) {}

  QString getFilepath() const override { return m_path; }
  QDateTime getCreationTime() const override
  {
    // the number in the name is the day
    const int day = QFileInfo(m_path).completeBaseName().section('_', 1).toInt();
    return QDateTime(QDate(2026, 3, day), QTime(12, 0), QTimeZone::UTC);
  }
  QString getName() const override { return QFileInfo(m_path).completeBaseName(); }
  QString getSaveGroupIdentifier() const override
  {
    return QFileInfo(m_path).completeBaseName().section('_', 0, 0);
  }
  QStringList allFiles() const override
  {
    QStringList files{m_path};
    const QString extra =
        QFileInfo(m_path).absolutePath() + "/" + getName() + ".skse";
    if (QFile::exists(extra)) {
      files << extra;
    }
    return files;
  }

private:
  QString m_path;
};

// Black & White 2 lists the save's contents followed by the folder itself.
class FolderSave : public Save
{
public:
  using Save::Save;
  QStringList allFiles() const override
  {
    return {getFilepath() + "/SaveGame.inf", getFilepath()};
  }
};

class SaveGame : public Game
{
public:
  QDir savesDirectory() const override { return QDir(game()); }
  std::vector<std::shared_ptr<const MOBase::ISaveGame>>
  listSaves(QDir folder) const override
  {
    std::vector<std::shared_ptr<const MOBase::ISaveGame>> result;
    for (const QString& name : folder.entryList({"*.ess"}, QDir::Files, QDir::Name)) {
      result.push_back(std::make_shared<Save>(folder.absoluteFilePath(name)));
    }
    if (folder.exists("Player/Saved Games/Ann_1/SaveGame.inf")) {
      result.push_back(std::make_shared<FolderSave>(
          folder.absoluteFilePath("Player/Saved Games/Ann_1")));
    }
    return result;
  }
};

struct Rig
{
  SaveGame plugin;
  Profile profile;
  std::unique_ptr<TransferSavesDialog> dialog;

  Rig()
  {
    g_shell = Shell::Works;
    g_before = nullptr;
    g_calls.clear();
    g_explored.clear();
    kit::logLines().clear();
    profile.m_name     = "Test profile";
    profile.m_savePath = local();
  }

  void open() { dialog = std::make_unique<TransferSavesDialog>(profile, &plugin); }

  QListWidget* list(const char* name)
  {
    return dialog->findChild<QListWidget*>(name);
  }

  QStringList items(const char* name)
  {
    QStringList result;
    for (int i = 0; i < list(name)->count(); ++i) {
      result << list(name)->item(i)->text();
    }
    return result;
  }

  QString caption(const char* name, int row)
  {
    return list(name)->item(row)->data(FluentPanels::CaptionRole).toString();
  }

  void pick(const char* name, const QString& character)
  {
    const auto found = list(name)->findItems(character, Qt::MatchExactly);
    CHECK(found.size() == 1);
    if (!found.isEmpty()) {
      list(name)->setCurrentItem(found[0]);
    }
  }

  QPushButton* button(const char* name)
  {
    return dialog->findChild<QPushButton*>(name);
  }

  void click(const char* name) { button(name)->click(); }
};

using N = QStringList;

void fresh()
{
  g_root = kit::scratch("transfersaves");
  QDir().mkpath(game());
  QDir().mkpath(local());
}

QStringList files(const QString& folder)
{
  return QDir(folder).entryList(QDir::Files, QDir::Name);
}

void testLists()
{
  fresh();
  kit::write(game("Ann_1.ess"), "a1");
  kit::write(game("Ann_5.ess"), "a5");
  kit::write(game("Ann_5.skse"), "a5x");
  kit::write(game("Bob_2.ess"), "b2");
  Rig r;
  r.open();

  CHECK(r.items("globalCharacterList") == N{"Ann", "Bob"});
  r.dialog->setMinimumSize(747, 419);
  r.dialog->resize(747, 419);
  r.dialog->show();
  QApplication::processEvents();
  for (auto* list : {r.list("globalCharacterList"), r.list("globalSavesList")}) {
    for (auto* label : list->parentWidget()->findChildren<QLabel*>()) {
      if (label->parentWidget() == list->parentWidget() && label->isVisible()) {
        CHECK(!list->geometry().intersects(label->geometry()));
      }
    }
  }
  CHECK(r.caption("globalCharacterList", 0).startsWith("2 saves"));
  CHECK(r.caption("globalCharacterList", 1).startsWith("1 save "));
  // the newest one's date
  CHECK(r.caption("globalCharacterList", 0)
            .contains(QLocale().toString(
                QDateTime(QDate(2026, 3, 5), QTime(12, 0), QTimeZone::UTC).toLocalTime(),
                QLocale::ShortFormat)));
  // the first character is chosen and its saves listed, newest first
  CHECK(r.items("globalSavesList") == N{"Ann_5.ess", "Ann_1.ess"});
  r.pick("globalCharacterList", "Bob");
  CHECK(r.items("globalSavesList") == N{"Bob_2.ess"});
  CHECK(r.button("copyToLocalBtn")->isEnabled());
  CHECK(r.button("moveToLocalBtn")->isEnabled());
  // nothing in the profile: nothing to send back
  CHECK(r.items("localCharacterList").isEmpty());
  CHECK(r.items("localSavesList").isEmpty());
  CHECK(!r.button("copyToGlobalBtn")->isEnabled());
  CHECK(!r.button("moveToGlobalBtn")->isEnabled());
  CHECK(r.dialog->findChild<QLabel*>("label_2")->text().contains("Test profile"));

  // each card's folder button
  for (auto* b : r.dialog->findChildren<QToolButton*>()) {
    if (b->toolTip().contains("save folder")) {
      b->click();
    }
  }
  g_explored.sort();
  CHECK(g_explored ==
        N{QDir(game()).absolutePath(), local()});
  r.click("doneButton");
}

void testCopyAndMove()
{
  fresh();
  kit::write(game("Ann_1.ess"), "a1");
  kit::write(game("Ann_5.ess"), "a5");
  kit::write(game("Ann_5.skse"), "a5x");
  kit::write(game("Bob_2.ess"), "b2");
  Rig r;
  r.open();

  {
    // not confirmed: nothing happens
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::No};
    r.click("copyToLocalBtn");
    CHECK(boxes.texts.size() == 1);
    CHECK(!boxes.texts.empty() && boxes.texts[0].contains("Ann"));
    CHECK(g_calls.isEmpty());
    CHECK(files(local()).isEmpty());
  }
  {
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(boxes.texts.size() == 1);
    CHECK(files(local()) == N{"Ann_1.ess", "Ann_5.ess", "Ann_5.skse"});
    CHECK(files(game()) == N{"Ann_1.ess", "Ann_5.ess", "Ann_5.skse", "Bob_2.ess"});
    CHECK(kit::read(local("Ann_5.skse")) == "a5x");
    CHECK(r.items("localCharacterList") == N{"Ann"});
    CHECK(r.button("moveToGlobalBtn")->isEnabled());
  }
  {
    r.pick("globalCharacterList", "Bob");
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.click("moveToLocalBtn");
    CHECK(boxes.texts.size() == 1);
    CHECK(files(local()) == N{"Ann_1.ess", "Ann_5.ess", "Ann_5.skse", "Bob_2.ess"});
    CHECK(files(game()) == N{"Ann_1.ess", "Ann_5.ess", "Ann_5.skse"});
    CHECK(r.items("globalCharacterList") == N{"Ann"});
    CHECK(r.items("localCharacterList") == N{"Ann", "Bob"});
  }
  {
    r.pick("localCharacterList", "Bob");
    CHECK(r.items("localSavesList") == N{"Bob_2.ess"});
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.click("copyToGlobalBtn");
    CHECK(boxes.texts.size() == 1);
    CHECK(files(game()) == N{"Ann_1.ess", "Ann_5.ess", "Ann_5.skse", "Bob_2.ess"});
    CHECK(QFile::exists(local("Bob_2.ess")));
    CHECK(r.items("globalCharacterList") == N{"Ann", "Bob"});
  }
  {
    QFile::remove(game("Bob_2.ess"));
    r.pick("localCharacterList", "Bob");
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.click("moveToGlobalBtn");
    CHECK(boxes.texts.size() == 1);
    CHECK(kit::read(game("Bob_2.ess")) == "b2");
    CHECK(!QFile::exists(local("Bob_2.ess")));
    CHECK(r.items("localCharacterList") == N{"Ann"});
    CHECK(r.items("globalCharacterList") == N{"Ann", "Bob"});
  }
  {
    // the four commands do nothing without a yes
    g_calls.clear();
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::No, QMessageBox::No, QMessageBox::No};
    r.click("moveToLocalBtn");
    r.click("copyToGlobalBtn");
    r.click("moveToGlobalBtn");
    CHECK(boxes.texts.size() == 3);
    CHECK(g_calls.isEmpty());
  }
}

// three saves in both places, the game's newer
void both()
{
  fresh();
  for (const char* n : {"Ann_1.ess", "Ann_2.ess", "Ann_3.ess"}) {
    kit::write(game(n), QByteArray("game ") + n);
    kit::write(local(n), QByteArray("old ") + n);
  }
}

// which of the three the profile got from the game
QString taken()
{
  QString result;
  for (const char* n : {"Ann_1.ess", "Ann_2.ess", "Ann_3.ess"}) {
    result += kit::read(local(n)).startsWith("game ") ? "g" : "o";
  }
  return result;
}

void testOverwrite()
{
  const auto run = [](std::deque<QMessageBox::StandardButton> answers,
                      const QString& expected, size_t boxCount) {
    both();
    Rig r;
    r.open();
    kit::DialogCloser boxes;
    boxes.answers = std::move(answers);
    r.click("copyToLocalBtn");
    CHECK(taken() == expected);
    CHECK(boxes.texts.size() == boxCount);
    // no backup is left behind
    CHECK(files(local()) == N{"Ann_1.ess", "Ann_2.ess", "Ann_3.ess"});
  };
  using B = QMessageBox;
  // asked newest first, one by one
  run({B::Yes, B::No, B::Yes, B::No}, "ogo", 4);
  run({B::Yes, B::Yes, B::No, B::Yes}, "gog", 4);
  run({B::Yes, B::YesToAll}, "ggg", 2);
  run({B::Yes, B::NoToAll}, "ooo", 2);
  run({B::Yes, B::No, B::YesToAll}, "ggo", 3);
  run({B::Yes, B::Yes, B::NoToAll}, "oog", 3);
}

void testFolderSaves()
{
  const QString folder = "Player/Saved Games/Ann_1";
  const QString file   = folder + "/SaveGame.inf";
  for (const bool move : {false, true}) {
    for (const bool existing : {false, true}) {
      fresh();
      CHECK(QDir().mkpath(game(folder)));
      kit::write(game(file), "new");
      if (existing) {
        CHECK(QDir().mkpath(local(folder)));
        kit::write(local(file), "old");
        kit::write(local(folder + "/keep.txt"), "keep");
      }
      Rig r;
      r.open();
      kit::DialogCloser boxes;
      boxes.answers = {QMessageBox::Yes, QMessageBox::YesToAll};
      r.click(move ? "moveToLocalBtn" : "copyToLocalBtn");
      CHECK(g_calls.size() == 1);
      CHECK(kit::read(local(file)) == "new");
      CHECK(QFile::exists(game(folder)) == !move);
      if (existing) {
        CHECK(kit::read(local(folder + "/keep.txt")) == "keep");
      }
    }
  }
}

// A save and its script extender file stay together in both directions.
void testCompanions()
{
  for (const bool move : {false, true}) {
    const char* action = move ? "moveToLocalBtn" : "copyToLocalBtn";
    for (const char* conflict : {"Ann_1.ess", "Ann_1.skse"}) {
      fresh();
      kit::write(game("Ann_1.ess"), "new save");
      kit::write(game("Ann_1.skse"), "new companion");
      kit::write(local(conflict), "old");
      Rig r;
      r.open();
      kit::DialogCloser boxes;
      boxes.answers = {QMessageBox::Yes, QMessageBox::No};
      r.click(action);
      CHECK(g_calls.isEmpty());
      CHECK(files(local()) == N{QString::fromLatin1(conflict)});
      CHECK(kit::read(local(conflict)) == "old");
      CHECK(files(game()) == N{"Ann_1.ess", "Ann_1.skse"});
    }
    // A failure after the main file arrived restores both versions in place.
    fresh();
    kit::write(game("Ann_1.ess"), "new save");
    kit::write(game("Ann_1.skse"), "new companion");
    kit::write(local("Ann_1.ess"), "old save");
    kit::write(local("Ann_1.skse"), "old companion");
    Rig r;
    r.open();
    g_before = [](const QString& source, const QString&) {
      if (source.endsWith(".skse")) {
        g_shell = Shell::Partial;
      }
    };
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes, QMessageBox::YesToAll};
    r.click(action);
    CHECK(g_calls.size() == 2);
    CHECK(boxes.texts.size() == 3);
    CHECK(files(local()) == N{"Ann_1.ess", "Ann_1.skse"});
    CHECK(kit::read(local("Ann_1.ess")) == "old save");
    CHECK(kit::read(local("Ann_1.skse")) == "old companion");
    CHECK(kit::read(game("Ann_1.ess")) == "new save");
    CHECK(kit::read(game("Ann_1.skse")) == "new companion");
  }
}

// a failed transfer keeps the save that was there, and the user is told how many failed
void testFailures()
{
  for (const Shell how : {Shell::Fails, Shell::Skips, Shell::Partial, Shell::Short}) {
    for (const bool move : {false, true}) {
      // over a save that is there
      both();
      Rig r;
      r.open();
      g_shell = how;
      kit::DialogCloser boxes;
      boxes.answers = {QMessageBox::Yes, QMessageBox::YesToAll};
      r.click(move ? "moveToLocalBtn" : "copyToLocalBtn");
      CHECK(boxes.texts.size() == 3);
      CHECK(boxes.texts.size() == 3 && boxes.texts[2].contains("3 file(s)"));
      CHECK(taken() == "ooo");
      CHECK(kit::read(local("Ann_2.ess")) == "old Ann_2.ess");
      CHECK(files(local()) == N{"Ann_1.ess", "Ann_2.ess", "Ann_3.ess"});
      CHECK(files(game()) == N{"Ann_1.ess", "Ann_2.ess", "Ann_3.ess"});
      CHECK(kit::logHas(move ? "Failed to move" : "Failed to copy"));
    }
    // into an empty profile: no part of a file is left
    fresh();
    kit::write(game("Ann_1.ess"), "a long save");
    Rig r;
    r.open();
    g_shell = how;
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(boxes.texts.size() == 2);
    CHECK(files(local()).isEmpty());
    CHECK(kit::read(game("Ann_1.ess")) == "a long save");
  }
}

// a handle that stops others from renaming or deleting the file
struct Held
{
  HANDLE handle = INVALID_HANDLE_VALUE;

  void take(const QString& path)
  {
    handle = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                           GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(handle != INVALID_HANDLE_VALUE);
  }

  ~Held()
  {
    if (handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(handle);
    }
  }
};

QString backupOf(const QString& name)
{
  const auto found =
      QDir(local()).entryList({name + ".mo2-transfer-backup-*"}, QDir::Files);
  return found.size() == 1 ? local(found[0]) : QString();
}

void testFilesInUse()
{
  // the save that is there can't be set aside: it isn't touched
  {
    fresh();
    kit::write(game("Ann_1.ess"), "new");
    kit::write(local("Ann_1.ess"), "old");
    Rig r;
    r.open();
    Held held;
    held.take(local("Ann_1.ess"));
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes, QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(g_calls.isEmpty());
    CHECK(kit::read(local("Ann_1.ess")) == "old");
    CHECK(boxes.texts.size() == 3);
    CHECK(kit::logHas("Failed to preserve existing save"));
  }
  // the old save can't go back: it stays in its backup, and the log says where
  {
    fresh();
    kit::write(game("Ann_1.ess"), "new");
    kit::write(local("Ann_1.ess"), "old");
    Rig r;
    r.open();
    Held held;
    g_shell  = Shell::Fails;
    g_before = [&](const QString&, const QString&) {
      held.take(backupOf("Ann_1.ess"));
    };
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes, QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(kit::read(backupOf("Ann_1.ess")) == "old");
    CHECK(kit::logHas("Failed to restore previous save"));
  }
  // the part of a file that arrived can't be removed: the old save stays in its backup
  {
    fresh();
    kit::write(game("Ann_1.ess"), "new");
    kit::write(local("Ann_1.ess"), "old");
    Rig r;
    r.open();
    Held held;
    g_shell  = Shell::Skips;
    g_before = [&](const QString&, const QString& destination) {
      kit::write(destination, "n");
      held.take(destination);
    };
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes, QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(kit::read(backupOf("Ann_1.ess")) == "old");
    CHECK(kit::logHas("Failed to remove incomplete transfer"));
  }
  // the same without an old save
  {
    fresh();
    kit::write(game("Ann_1.ess"), "new");
    Rig r;
    r.open();
    Held held;
    g_shell  = Shell::Skips;
    g_before = [&](const QString&, const QString& destination) {
      kit::write(destination, "n");
      held.take(destination);
    };
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(kit::logHas("Failed to remove incomplete transfer"));
    CHECK(boxes.texts.size() == 2);
  }
  // it arrived but the backup can't be removed: no failure, the log names it
  {
    fresh();
    kit::write(game("Ann_1.ess"), "new");
    kit::write(local("Ann_1.ess"), "old");
    Rig r;
    r.open();
    Held held;
    g_before = [&](const QString&, const QString&) {
      held.take(backupOf("Ann_1.ess"));
    };
    kit::DialogCloser boxes;
    boxes.answers = {QMessageBox::Yes, QMessageBox::Yes};
    r.click("copyToLocalBtn");
    CHECK(kit::read(local("Ann_1.ess")) == "new");
    CHECK(boxes.texts.size() == 2);
    CHECK(kit::logHas("could not remove save backup"));
  }
}
}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("transfersaves_test");
  // the dialog is a tutorable one
  MOBase::TutorialManager::init(QString(), nullptr);

  testLists();
  testCopyAndMove();
  testOverwrite();
  testFolderSaves();
  testCompanions();
  testFailures();
  testFilesInUse();

  return kit::finish("transfersaves_test");
}
