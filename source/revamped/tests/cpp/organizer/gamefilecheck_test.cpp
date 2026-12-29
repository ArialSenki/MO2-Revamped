// MO2 Revamped: tests for "Check the game's files" (not shipped): gamefilecheck.cpp reads the
// lists Steam keeps of a game's files and compares the game folder with them, and
// gamefilesdialog.cpp shows what differs. A made-up Steam library in the temp folder, with
// manifests written here byte by byte; Steam and Explorer are never opened. Offscreen platform.
// Build and run: coverage.ps1 -Only organizer -OnlyTests gamefilecheck_test
#include "fluentpanels.h"
#include "gamefilecheck.h"
#include "gamefilesdialog.h"
#include "testkit.h"
#include "testlog.h"
#include "gamefilecheck_links.h"
#include "../shell_seam.h"

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTest>
#include <QToolButton>

#include <atomic>

#include <Windows.h>

using namespace GameFileCheck;

namespace
{

QString g_root;

QByteArray varint(quint64 v)
{
  QByteArray b;
  do {
    const char c = char(v & 0x7F);
    v >>= 7;
    b.append(char(v != 0 ? c | 0x80 : c));
  } while (v != 0);
  return b;
}

QByteArray number(int field, quint64 v) { return varint(quint64(field) << 3) + varint(v); }

QByteArray bytes(int field, const QByteArray& v)
{
  return varint(quint64(field) << 3 | 2) + varint(v.size()) + v;
}

QByteArray section(quint32 magic, const QByteArray& body)
{
  const quint32 head[2] = {magic, quint32(body.size())};
  return QByteArray(reinterpret_cast<const char*>(head), 8) + body;
}

struct Entry
{
  QByteArray path;
  QByteArray content;
  quint64 flags = 0;
  bool sum      = true;
};

QByteArray fileEntry(const Entry& e)
{
  QByteArray b = bytes(1, e.path) + number(2, e.content.size());
  if (e.flags != 0) {
    b += number(3, e.flags);
  }
  if (e.sum) {
    b += bytes(5, QCryptographicHash::hash(e.content, QCryptographicHash::Sha1));
  }
  // a chunk, which isn't read
  return b + bytes(6, number(1, 7));
}

QByteArray manifest(const QList<Entry>& files, bool encrypted = false)
{
  QByteArray payload;
  for (const Entry& e : files) {
    payload += bytes(1, fileEntry(e));
  }
  return section(0x71F617D0, payload) +
         section(0x1F4812BE, number(1, 100) + number(4, encrypted ? 1 : 0)) +
         section(0x1B81B817, {}) + QByteArray::fromHex("ab8ac432");
}

QString acf(const QString& dir, const QString& state, const QStringList& depots)
{
  QString text = QStringLiteral("\"AppState\"\n{\n\t\"appid\"\t\t\"22380\"\n\t\"name\"\t\t\"New \\\"Vegas\\\"\"\n"
                                "\t\"StateFlags\"\t\t\"%1\"\n\t\"installdir\"\t\t\"%2\"\n"
                                "\t\"InstalledDepots\"\n\t{\n")
                     .arg(state, dir);
  for (const QString& d : depots) {
    text += QStringLiteral("\t\t\"%1\"\n\t\t{\n\t\t\t\"manifest\"\t\t\"9%1\"\n\t\t\t\"size\"\t\t\"5\"\n"
                           "\t\t\t\"dlcappid\"\t\t\"1\"\n\t\t}\n")
                .arg(d);
  }
  return text + QStringLiteral("\t}\n\t\"SharedDepots\"\n\t{\n\t\t\"228990\"\t\t\"228980\"\n\t}\n}\n");
}

// a Steam folder with the game as it was installed
struct Library
{
  QString root, steam, game;
  QList<Entry> files = {
      {"Game.exe", "the game"},
      {"Data", {}, 0x40},
      {"Data\\Base.esm", "base"},
      {"Data\\Textures.bsa", QByteArray(5 * 1024 * 1024, 't')},
      {"InstallScript.vdf", "as Steam has it"},
      {"user.cfg", "default", 0x1},
      {"link", {}, 0x200},
      {"NoSum.txt", "12345", 0, false},
  };

  explicit Library(const QString& name) : root(g_root + "/" + name)
  {
    steam = root + "/steam";
    game  = steam + "/steamapps/common/Fallout New Vegas";
    for (const Entry& e : files) {
      if ((e.flags & 0x240) == 0) {
        kit::write(game + "/" + QString(e.path).replace('\\', '/'), e.content);
      }
    }
    write("4", {"1"});
    list("1", manifest(files));
  }
  void write(const QString& state, const QStringList& depots) const
  {
    kit::write(steam + "/steamapps/appmanifest_22380.acf",
               acf("fallout new vegas", state, depots).toUtf8());
  }
  void list(const QString& depot, const QByteArray& data) const
  {
    kit::write(steam + "/depotcache/" + depot + "_9" + depot + ".manifest", data);
  }
  Options options(bool everything = false) const
  {
    return {game, "Data", steam, everything};
  }
  Report check(bool everything = false) const
  {
    const std::atomic_bool cancel = false;
    return GameFileCheck::check(options(everything), cancel);
  }
};

QStringList paths(const Report& r, Kind kind)
{
  QStringList l;
  for (const Finding& f : r.findings) {
    if (f.kind == kind) {
      l << f.path;
    }
  }
  return l;
}

void manifests()
{
  const auto files = parseManifest(manifest({{QByteArray("A\\b.txt\0", 8), "x"}, {"d", {}, 0x40}}));
  CHECK(files.has_value() && files->size() == 1);
  CHECK(files->first().path == "A/b.txt" && files->first().size == 1 && !files->first().changes);
  CHECK(files->first().sha1 == QCryptographicHash::hash("x", QCryptographicHash::Sha1));
  // fixed-size fields are stepped over
  const QByteArray meta = section(0x1F4812BE, {number(1, 1)});
  const QByteArray odd  = varint(9 << 3 | 1) + QByteArray(8, 'x') + varint(10 << 3 | 5) +
                         QByteArray(4, 'x');
  const auto more = parseManifest(section(0x71F617D0, odd + bytes(1, fileEntry({"a", "b"}) + odd)) + meta);
  CHECK(more.has_value() && more->size() == 1);
  // one without a name
  CHECK(parseManifest(section(0x71F617D0, bytes(1, number(2, 3))) + meta)->isEmpty());

  CHECK(!parseManifest({}) && !parseManifest("not a manifest at all"));
  CHECK(!parseManifest(manifest({{"a", "b"}}, true)));                    // encrypted names
  CHECK(!parseManifest(manifest({{"a", "b"}}).left(20)));                 // cut short
  CHECK(!parseManifest(section(0x71F617D0, bytes(1, fileEntry({"a", "b"})))));  // no metadata
  // lengths past the end, an unknown wire type, a number that never ends
  CHECK(!parseManifest(section(0x71F617D0, varint(1 << 3 | 2) + varint(500)) + meta));
  CHECK(!parseManifest(section(0x71F617D0, bytes(1, varint(1 << 3 | 2) + varint(500))) + meta));
  CHECK(!parseManifest(section(0x71F617D0, varint(1 << 3 | 3)) + meta));
  CHECK(!parseManifest(section(0x71F617D0, varint(2 << 3) + QByteArray(12, '\xff')) + meta));
  CHECK(!parseManifest(section(0x71F617D0, QByteArray("\x80", 1)) + meta));

  QString dir;
  const auto app = parseAppManifest(acf("Some Game", "4", {"11", "12"}), &dir);
  CHECK(app.has_value() && app->appId == "22380" && app->ready && dir == "Some Game");
  CHECK((app->depots == QList<QPair<QString, QString>>{{"11", "911"}, {"12", "912"}}));
  CHECK(!parseAppManifest(acf("x", "1026", {}))->ready);
  CHECK(!parseAppManifest("}} {\"a\" \"b\"}") && !parseAppManifest({}));
}

void comparing()
{
  Library lib("compare");
  Report r = lib.check();
  CHECK(r.status == Status::Done && r.findings.isEmpty() && r.appId == "22380");
  CHECK(r.checked == 6 && !r.everything);

  // an empty file, whose sum Steam gives as zeros
  {
    Library empty("empty");
    QByteArray all;
    for (const Entry& e : empty.files) {
      all += bytes(1, fileEntry(e));
    }
    all += bytes(1, bytes(1, "Empty.txt") + number(2, 0) + bytes(5, QByteArray(20, '\0')));
    empty.list("1", section(0x71F617D0, all) + section(0x1F4812BE, number(1, 100)));
    kit::write(empty.game + "/Empty.txt", "");
    const Report e = empty.check();
    CHECK(e.status == Status::Done && e.findings.isEmpty() && e.checked == 7);
  }

  // files of its own, changed and missing ones; what Steam lets change isn't told
  kit::write(lib.game + "/InstallScript.vdf", "rewritten by Steam");
  QFile::remove(lib.game + "/user.cfg");
  kit::write(lib.game + "/nvse_loader.exe", "x");
  kit::write(lib.game + "/d3d9.dll", "x");
  kit::write(lib.game + "/Data/Mod.esp", "x");
  kit::write(lib.game + "/Data/textures/a.dds", "x");
  kit::write(lib.game + "/Game.exe", "THE GAME");        // the same size
  kit::write(lib.game + "/Data/Base.esm", "cleaned!");   // another one
  QFile::remove(lib.game + "/NoSum.txt");
  r = lib.check();
  CHECK(paths(r, Kind::Extra) == QStringList({"d3d9.dll", "Data/Mod.esp", "Data/textures/a.dds",
                                              "nvse_loader.exe"}));
  CHECK(paths(r, Kind::Changed) == QStringList({"Data/Base.esm", "Game.exe"}));
  CHECK(paths(r, Kind::Missing) == QStringList({"NoSum.txt"}));
  CHECK(r.count(Kind::Extra) == 4);

  // a large archive of the same size: only when everything is read
  Library big("big");
  QByteArray other(5 * 1024 * 1024, 't');
  other[100] = 'u';
  kit::write(big.game + "/Data/Textures.bsa", other);
  kit::write(big.game + "/NoSum.txt", "54321");
  CHECK(big.check().findings.isEmpty());
  qint64 last = 0, all = 0;
  const std::atomic_bool go = false;
  r = GameFileCheck::check(big.options(true), go, [&](qint64 done, qint64 total) {
    last = done;
    all  = total;
  });
  CHECK(r.everything && paths(r, Kind::Changed) == QStringList({"Data/Textures.bsa"}));
  CHECK(last == all && all > other.size());
  // cancelled, before and while a file is read
  std::atomic_bool stop = true;
  CHECK(GameFileCheck::check(big.options(), stop).status == Status::Cancelled);
  stop = false;
  CHECK(GameFileCheck::check(big.options(true), stop, [&](qint64, qint64) {
          stop = true;
        }).status == Status::Cancelled);

  // a file that can't be opened says nothing
  Library held("held");
  kit::write(held.game + "/Game.exe", "THE GAME");
  HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>((held.game + "/Game.exe").utf16()),
                            GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(lock != INVALID_HANDLE_VALUE && held.check().findings.isEmpty());
  CloseHandle(lock);

  // two depots with the same file: either one is the game's
  Library two("two");
  two.write("4", {"1", "2"});
  two.list("2", manifest({{"game.EXE", "el juego"}}));
  CHECK(two.check().findings.isEmpty());
  kit::write(two.game + "/Game.exe", "el juego");
  CHECK(two.check().findings.isEmpty());
}

void unavailable()
{
  const std::atomic_bool cancel = false;
  Library lib("unavailable");
  // Steam's list missing, broken, or with nothing in it
  lib.write("4", {"1", "2"});
  CHECK(lib.check().status == Status::NoFileList && lib.check().appId == "22380");
  lib.list("2", "broken");
  CHECK(lib.check().status == Status::NoFileList);
  lib.write("4", {"2"});
  lib.list("2", manifest({}));
  CHECK(lib.check().status == Status::NoFileList);
  // Steam's folder not given: where Windows says it is (it has no list of this game)
  {
    Options found = lib.options();
    found.steamDir.clear();
    lib.write("4", {"7777777"});
    CHECK(GameFileCheck::check(found, cancel).status == Status::NoFileList);
  }
  // Steam holds the game's own file, so it can't be read: as if it wasn't there
  {
    lib.write("4", {"1"});
    const QString acfPath = lib.steam + "/steamapps/appmanifest_22380.acf";
    HANDLE held = ::CreateFileW(reinterpret_cast<LPCWSTR>(acfPath.utf16()), GENERIC_READ, 0,
                                nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(lib.check().status == Status::NotSteam);
    ::CloseHandle(held);
  }
  // updating
  lib.write("1026", {"1"});
  CHECK(lib.check().status == Status::NotReady);
  // in a library of its own, the lists in Steam's folder
  lib.write("4", {"1"});
  Options o  = lib.options();
  o.steamDir = g_root + "/elsewhere";
  CHECK(GameFileCheck::check(o, cancel).status == Status::Done);
  // not Steam's: no manifest for the folder, or no library
  QFile::remove(lib.steam + "/steamapps/appmanifest_22380.acf");
  kit::write(lib.steam + "/steamapps/appmanifest_1.acf", acf("Other", "4", {}).toUtf8());
  CHECK(lib.check().status == Status::NotSteam);
  o.gameDir = g_root + "/plain/Game";
  QDir().mkpath(o.gameDir);
  CHECK(GameFileCheck::check(o, cancel).status == Status::NotSteam);
  o.gameDir = "C:/";
  CHECK(GameFileCheck::check(o, cancel).status == Status::NotSteam);

  CHECK(GameFilesDialog::availableFor(lib.game) && GameFilesDialog::availableFor(lib.game + "/"));
  CHECK(!GameFilesDialog::availableFor("C:/GOG Games/Fallout 3"));
}

void guesses()
{
  const auto extra = [](const QString& path, const QString& data = "Data") {
    return guessOf(Kind::Extra, path, data);
  };
  for (const char* p : {"skse64_loader.exe", "f4se_1_10_163.dll", "NVSE_1_4.dll", "fose_loader.exe"}) {
    CHECK(extra(p) == Guess::Extender);
  }
  for (const char* p : {"d3d11.dll", "enblocal.ini", "ReShade.ini", "enbseries/x.fx",
                        "reshade-shaders/a.fx", "dxvk.conf"}) {
    CHECK(extra(p) == Guess::Graphics);
  }
  CHECK(extra("Data/ccBGSSSE001-Fish.esm") == Guess::CreationClub);
  CHECK(extra("Data/ccbgsfo4001-pipboy(black) - main.ba2") == Guess::CreationClub);
  CHECK(extra("Data/sub/ccBGSSSE001-Fish.esm") == Guess::Mod);
  CHECK(extra("data/Fallout - Invalidation.bsa") == Guess::Mo2);
  CHECK(extra("Data/Meshes/a.nif") == Guess::Mod);
  CHECK(extra("Data/Meshes/a.nif", {}) == Guess::None);
  CHECK(extra("d3dx9_42.log") == Guess::Log && extra("d3d9.log") == Guess::Graphics);
  CHECK(extra("notes.txt") == Guess::None);
  CHECK(guessOf(Kind::Changed, "FalloutNV.exe", "Data") == Guess::Program);
  CHECK(guessOf(Kind::Changed, "Data/Update.esm", "Data") == Guess::Plugin);
  CHECK(guessOf(Kind::Changed, "a.ini", "Data") == Guess::None);
  CHECK(guessOf(Kind::Missing, "Game.exe", "Data") == Guess::None);
}

struct Window
{
  GameFilesDialog dialog;
  explicit Window(const Options& o, bool inPlace = false)
      : dialog(nullptr, "New Vegas", o, inPlace)
  {
    dialog.show();
    wait();
  }
  void wait()
  {
    CHECK(QTest::qWaitFor([&] { return !title().startsWith("Checking"); }, 20000));
  }
  QString title() const { return label("instanceDetailName"); }
  QString text() const { return label("fluentSettingDescription"); }
  QString label(const char* name) const
  {
    return dialog.findChild<QLabel*>(QString::fromLatin1(name))->text();
  }
  QToolButton* tool(const QString& text) const
  {
    for (auto* b : dialog.findChildren<QToolButton*>()) {
      if (b->text() == text) {
        return b;
      }
    }
    return nullptr;
  }
  QListWidget* list() const { return dialog.findChild<QListWidget*>("instanceList"); }
  QPushButton* repair() const { return dialog.findChild<QPushButton*>("gameFilesRepair"); }
};

QStringList shown;  // what Explorer was asked to show

BOOL WINAPI noteShell(SHELLEXECUTEINFOW* info)
{
  shown << QString::fromWCharArray(info->lpFile ? info->lpFile : L"") + " " +
               QString::fromWCharArray(info->lpParameters ? info->lpParameters : L"");
  info->hProcess = nullptr;
  return TRUE;
}

void guessTexts()
{
  Library lib("guesses");
  // one of each kind the list explains
  kit::write(lib.game + "/nvse_1_4.dll", "x");
  kit::write(lib.game + "/d3d9.dll", "x");
  kit::write(lib.game + "/Data/mod.nif", "x");
  kit::write(lib.game + "/Data/ccBGSSSE001-Fish.esm", "x");
  kit::write(lib.game + "/Data/Fallout - Invalidation.bsa", "x");
  kit::write(lib.game + "/run.log", "x");
  kit::write(lib.game + "/Game.exe", "patched!!");
  kit::write(lib.game + "/Data/Base.esm", "cleaned");
  kit::write(lib.game + "/other.txt", "x");
  Window w(lib.options());
  QStringList captions;
  for (int i = 0; i < w.list()->count(); ++i) {
    captions << w.list()->item(i)->data(FluentPanels::CaptionRole).toString();
  }
  const QString all = captions.join("\n");
  for (const char* text :
       {"script extender", "ENB, ReShade or DXVK", "looks like a mod",
        "Creation Club, downloaded by the game", "made by MO2, harmless", "log file, harmless",
        "patched or replaced program", "changed by a tool, such as xEdit's cleaning"}) {
    CHECK(all.contains(text));
  }
}

void window()
{
  Library lib("window");
  {
    Window w(lib.options());
    CHECK(w.title() == "The game folder is clean" && w.text().contains("Its 6 files"));
    CHECK(w.list()->count() == 0 && !w.repair()->isEnabled() && !w.list()->isVisible());
    CHECK(!w.tool("Copy the list")->isEnabled());
    // the whole content now
    w.tool("Check everything")->click();
    w.wait();
    CHECK(w.text().startsWith("All of its 6 files") && !w.tool("Check everything")->isEnabled());
  }
  kit::write(lib.game + "/nvse_loader.exe", "x");
  kit::write(lib.game + "/Data/d3d9.log", "x");
  kit::write(lib.game + "/Game.exe", "patched!!");
  QFile::remove(lib.game + "/NoSum.txt");
  {
    Window w(lib.options(), true);
    CHECK(w.title() == "2 added, 1 changed, 1 missing");
    CHECK(w.text().contains("because a program is running"));
    QStringList rows;
    for (int i = 0; i < w.list()->count(); ++i) {
      rows << w.list()->item(i)->text();
    }
    CHECK(rows == QStringList({"Changed (1)", "Game.exe", "Missing (1)", "NoSum.txt",
                               "Not the game's (2)", "d3d9.log", "nvse_loader.exe"}));
    CHECK(w.repair()->isEnabled() && w.tool("Copy the list")->isEnabled());
    CHECK(w.list()->isVisible() && !w.list()->grab().isNull());
  }
  Report r = lib.check();
  CHECK(GameFilesDialog::asText(r) ==
        "Changed:\n  Game.exe\nMissing:\n  NoSum.txt\nNot the game's:\n  Data\\d3d9.log\n"
        "  nvse_loader.exe");
  r.findings.removeIf([](const Finding& f) { return f.kind != Kind::Missing; });
  CHECK(GameFilesDialog::asText(r) == "Missing:\n  NoSum.txt");
  r = lib.check();
  // the buttons: the list copied, Steam asked to verify, Explorer on what is selected
  {
    Window w(lib.options());
    w.tool("Copy the list")->click();
    CHECK(QGuiApplication::clipboard()->text() == GameFilesDialog::asText(r));
    Links links;
    QDesktopServices::setUrlHandler("steam", &links, "open");
    w.repair()->click();
    QDesktopServices::unsetUrlHandler("steam");
    CHECK(links.opened == QStringList({"steam://validate/22380"}));
    shown.clear();
    auto previous = shellseam::setShellExecute(&noteShell);
    auto* open    = w.dialog.findChild<QPushButton*>("gameFilesOpen");
    const auto openRow = [&](const QString& name) {
      for (int i = 0; i < w.list()->count(); ++i) {
        if (w.list()->item(i)->text() == name) {
          w.list()->setCurrentRow(i);
        }
      }
      open->click();
    };
    open->click();
    openRow("NoSum.txt");
    openRow("nvse_loader.exe");
    shellseam::setShellExecute(previous);
    CHECK(shown.size() == 3 && shown.value(0) == shown.value(1) &&
          !shown.value(0).contains("nvse_loader") && shown.value(2).contains("nvse_loader.exe"));
  }
  // thousands of files: the first ones, and how many more
  for (int i = 0; i < 2005; ++i) {
    kit::write(lib.game + QString("/Data/f%1.nif").arg(i, 4, 10, QChar('0')), "x");
  }
  {
    Window w(lib.options());
    CHECK(w.list()->item(w.list()->count() - 1)->text().contains("7 more"));
  }
  // closed while it checks
  {
    GameFilesDialog quick(nullptr, "x", lib.options(true), false);
    quick.show();
    quick.reject();
    CHECK(!quick.isVisible());
    // what the cut check sends afterwards changes nothing
    const QString before = quick.findChild<QLabel*>("instanceDetailName")->text();
    QTest::qWait(50);
    CHECK(quick.findChild<QLabel*>("instanceDetailName")->text() == before);
  }
  lib.write("1026", {"1"});
  CHECK(Window(lib.options()).title() == "Steam is updating the game");
  lib.write("4", {"3"});
  {
    Window w(lib.options());
    CHECK(w.title() == "This game can't be checked yet" && w.repair()->isEnabled());
  }
  QFile::remove(lib.steam + "/steamapps/appmanifest_22380.acf");
  {
    Window w(lib.options());
    CHECK(w.title() == "This game can't be checked" && !w.repair()->isEnabled());
  }
}

}  // namespace

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  kit::captureLog("gamefilecheck_test");
  g_root = kit::scratch("gamefilecheck");
  manifests();
  comparing();
  unavailable();
  guesses();
  guessTexts();
  window();
  return kit::finish("gamefilecheck_test");
}
