// MO2 Revamped: tests for the file work of Nexus collections (not shipped):
// CRC-32, bzip2 and BSDIFF40 (bunzip2, bspatch), the replicate file list,
// game-root mods, INI tweaks and the revision diff (collectionfiles.cpp).
// The compressed fixtures come from fixtures/make_collection_fixtures.py.
// Build and run: run.ps1 in this folder.
#include "collectionfiles.h"

#include <QByteArray>
#include <QHash>
#include <QString>

#include <cstdio>
#include <vector>

#include "collection_fixtures.inc"

using namespace Collections;
using Pairs = std::vector<std::pair<int, int>>;

namespace
{
int passed = 0;
int failed = 0;

void check(bool ok, const char* what, int line)
{
  if (ok) {
    ++passed;
  } else {
    ++failed;
    std::printf("FAIL line %d: %s\n", line, what);
  }
}

#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

QByteArray hex(const char* h)
{
  return QByteArray::fromHex(h);
}

QByteArray oldBytes(int n)
{
  QByteArray b(n, '\0');
  for (int i = 0; i < n; ++i) {
    b[i] = static_cast<char>((i * 7 + 3) & 0xFF);
  }
  return b;
}

// writes bits from the most significant one, as bzip2 does
struct BitWriter
{
  QByteArray bytes;
  int used = 0;
  void bits(quint32 value, int n)
  {
    for (int i = n - 1; i >= 0; --i) {
      if (used == 0) {
        bytes.append('\0');
      }
      if ((value >> i) & 1) {
        bytes[bytes.size() - 1] = static_cast<char>(bytes.back() | (0x80 >> used));
      }
      used = (used + 1) & 7;
    }
  }
};

// "BZh9", a block's magic, its CRC, the randomised bit and the origin pointer
BitWriter blockStart(bool randomised = false)
{
  BitWriter w;
  w.bits('B', 8);
  w.bits('Z', 8);
  w.bits('h', 8);
  w.bits('9', 8);
  w.bits(0x314159, 24);
  w.bits(0x265359, 24);
  w.bits(0, 32);
  w.bits(randomised ? 1 : 0, 1);
  w.bits(0, 24);
  return w;
}

void testCrc()
{
  CHECK(crc32(QByteArray()) == 0u);
  CHECK(crc32("123456789") == 0xCBF43926u);
  CHECK(crc32(QByteArray("a")) == 0xE8B7BE43u);

  CHECK(parseCrc("75737292") == std::optional<quint32>(0x75737292u));
  CHECK(parseCrc("0000ABCD") == std::optional<quint32>(0xABCDu));
  CHECK(parseCrc("  abcd  ") == std::optional<quint32>(0xABCDu));
  CHECK(parseCrc("FFFFFFFF") == std::optional<quint32>(0xFFFFFFFFu));
  CHECK(!parseCrc("").has_value());
  CHECK(!parseCrc("   ").has_value());
  CHECK(!parseCrc("123456789").has_value());
  CHECK(!parseCrc("xyz").has_value());
  CHECK(!parseCrc("-1").has_value());
}

void testBunzip2()
{
  QByteArray out;
  QString err;

  // several blocks of repeated text
  CHECK(bunzip2(hex(kBz_hello), out, &err));
  CHECK(out.size() == 360000);
  CHECK(crc32(out) == kBz_hello_crc);
  CHECK(out.startsWith("hello world hello world "));

  // runs of one byte (the first run-length stage), a symbol that repeats four
  // times and the bytes after it
  CHECK(bunzip2(hex(kBz_runs), out, &err));
  CHECK(out.size() == kBz_runs_size);
  CHECK(crc32(out) == kBz_runs_crc);
  CHECK(out.left(300) == QByteArray(300, 'a'));

  CHECK(bunzip2(hex(kBz_empty_text), out));
  CHECK(out == "x");
  CHECK(bunzip2(hex(kBz_two_symbols), out));
  CHECK(out.size() == 1000 && out.startsWith("abab"));

  // no error pointer is fine
  CHECK(bunzip2(hex(kBz_runs), out, nullptr));

  // the empty stream: "BZh9", the end magic and a combined CRC
  CHECK(bunzip2(QByteArray("BZh9\x17\x72\x45\x38\x50\x90\0\0\0\0", 14), out, &err));
  CHECK(out.isEmpty());

  // not a stream
  CHECK(!bunzip2(QByteArray(), out, &err) && err == "not a bzip2 stream");
  CHECK(!bunzip2("BZh", out, &err) && err == "not a bzip2 stream");
  CHECK(!bunzip2("XZh9abcdefgh", out, &err) && err == "not a bzip2 stream");
  CHECK(!bunzip2("BZh0abcdefgh", out, &err) && err == "not a bzip2 stream");
  CHECK(!bunzip2("BZha", out, nullptr));

  // cut short
  CHECK(!bunzip2("BZh9\x17\x72", out, &err) && err == "truncated");
  const QByteArray whole = hex(kBz_runs);
  CHECK(!bunzip2(whole.left(whole.size() / 2), out, &err));
  CHECK(!bunzip2(whole.left(12), out, &err) && err == "truncated");
  CHECK(!bunzip2(whole.left(40), out, &err));

  // damaged: each byte after the header changed in turn
  int rejected = 0;
  for (int i = 10; i < whole.size() - 10; ++i) {
    QByteArray bad = whole;
    bad[i]         = static_cast<char>(bad[i] ^ 0x55);
    if (!bunzip2(bad, out, &err)) {
      ++rejected;
    }
  }
  CHECK(rejected > whole.size() - 40);

  // a block header that isn't one
  CHECK(!bunzip2(QByteArray("BZh9\x11\x11\x11\x11\x11\x11\0\0\0\0\0\0\0\0", 18), out, &err) &&
        err == "bad block header");

  // the size limit
  CHECK(!bunzip2(hex(kBz_hello), out, &err, 1000) && err == "larger than allowed");
  CHECK(!bunzip2(hex(kBz_runs), out, &err, 50) && err == "larger than allowed");
  CHECK(bunzip2(hex(kBz_runs), out, &err, kBz_runs_size));

  // the fields of a block that can't be right
  {
    BitWriter w = blockStart(true);
    w.bits(0, 32);
    CHECK(!bunzip2(w.bytes, out, &err) && err.contains("randomised"));
  }
  {
    BitWriter w = blockStart();
    w.bits(0, 16);  // no symbols in use
    w.bits(0, 40);
    CHECK(!bunzip2(w.bytes, out, &err) && err == "no symbols");
  }
  {
    BitWriter w = blockStart();
    w.bits(0x8000, 16);  // one group of 16
    w.bits(0x8000, 16);  // its first symbol
    w.bits(1, 3);        // one Huffman group: too few
    w.bits(1, 15);
    w.bits(0, 16);
    CHECK(!bunzip2(w.bytes, out, &err) && err == "bad Huffman groups");
  }
  {
    BitWriter w = blockStart();
    w.bits(0x8000, 16);
    w.bits(0x8000, 16);
    w.bits(2, 3);
    w.bits(0, 15);  // no selectors
    w.bits(0, 16);
    CHECK(!bunzip2(w.bytes, out, &err) && err == "bad Huffman groups");
  }
  {
    BitWriter w = blockStart();
    w.bits(0x8000, 16);
    w.bits(0x8000, 16);
    w.bits(2, 3);
    w.bits(1, 15);
    w.bits(3, 2);  // a selector past the groups
    w.bits(0, 16);
    CHECK(!bunzip2(w.bytes, out, &err) && err == "bad selector");
  }
  {
    BitWriter w = blockStart();
    w.bits(0x8000, 16);
    w.bits(0x8000, 16);
    w.bits(2, 3);
    w.bits(1, 15);
    w.bits(0, 1);   // selector 0
    w.bits(0, 5);   // a code length of 0
    w.bits(0, 16);
    CHECK(!bunzip2(w.bytes, out, &err) && err == "bad code length");
  }
  {
    BitWriter w = blockStart();
    w.bits(0x8000, 16);
    w.bits(0x8000, 16);
    w.bits(2, 3);
    w.bits(1, 15);
    w.bits(0, 1);
    w.bits(1, 5);  // length 1, then nothing more
    CHECK(!bunzip2(w.bytes, out, &err) && err == "truncated");
  }
}

void testPatchSize()
{
  CHECK(patchSizeAllowed(0, 0));
  CHECK(patchSizeAllowed(130, 0));
  CHECK(!patchSizeAllowed(131, 0));
  CHECK(patchSizeAllowed(330, 1000));
  CHECK(!patchSizeAllowed(331, 1000));
  CHECK(!patchSizeAllowed(-1, 1000));
  CHECK(!patchSizeAllowed(10, -1));
}

void testBspatch()
{
  const QByteArray old = oldBytes(1024);
  QByteArray out;
  QString err;

  CHECK(bspatch(old, hex(kPatch_ok), out, &err));
  CHECK(out.size() == kPatch_ok_size);
  CHECK(crc32(out) == kPatch_ok_crc);
  CHECK(bspatch(old, hex(kPatch_ok), out, nullptr));

  // an add that runs past the old file's end: the patch's bytes as they are
  CHECK(bspatch(old, hex(kPatch_pastend), out, &err));
  CHECK(out.size() == kPatch_pastend_size);
  CHECK(crc32(out) == kPatch_pastend_crc);

  // the old position before the file's start
  CHECK(bspatch(old, hex(kPatch_negpos), out, &err));
  CHECK(out.size() == kPatch_negpos_size);
  CHECK(crc32(out) == kPatch_negpos_crc);

  // not patches
  CHECK(!bspatch(old, QByteArray(), out, &err) && err.contains("BSDIFF40"));
  CHECK(!bspatch(old, QByteArray(40, 'x'), out, &err) && err.contains("BSDIFF40"));
  CHECK(!bspatch(old, QByteArray("BSDIFF40") + QByteArray(10, '\0'), out, &err));
  CHECK(!bspatch(old, QByteArray("BSDIFF40") + QByteArray(10, '\0'), out, nullptr));

  // a patch that is most of a small file
  CHECK(!bspatch(QByteArray(100, 'a'), hex(kPatch_ok), out, &err) &&
        err.contains("too large for its file"));

  // headers that can't be right: a length over what the patch holds, negative
  const QByteArray good = hex(kPatch_ok);
  {
    QByteArray bad = good;
    bad[15] = static_cast<char>(0x80);  // a negative control length
    CHECK(!bspatch(old, bad, out, &err) && err == "bad patch header");
    bad = good;
    bad[9] = 0x7f;  // a control stream longer than the patch
    CHECK(!bspatch(old, bad, out, &err) && err == "bad patch header");
    bad = good;
    bad[17] = 0x7f;  // a diff stream longer than what is left
    CHECK(!bspatch(old, bad, out, &err) && err == "bad patch header");
    bad = good;
    bad[31] = static_cast<char>(0x80);  // a negative new size
    CHECK(!bspatch(old, bad, out, &err) && err == "bad patch header");
    bad = good;
    bad[27] = 0x7f;  // a new size of gigabytes
    CHECK(!bspatch(old, bad, out, &err) && err.contains("too large"));
  }

  // streams and control data that are damaged
  struct Case
  {
    const char* data;
    const char* error;
  };
  const Case cases[] = {
      {kPatch_shortctrl, "control data"},
      {kPatch_addneg, "diff data"},
      {kPatch_addbig, "diff data"},
      {kPatch_adddiff, "diff data"},
      {kPatch_copybig, "extra data"},
      {kPatch_copyneg, "diff data"},
      {kPatch_seekbig, "seek"},
      {kPatch_seeksmall, "seek"},
      {kPatch_seekwrap, "seek"},
      {kPatch_junkdiff, "damaged patch"},
  };
  for (const Case& c : cases) {
    const bool ok = bspatch(old, hex(c.data), out, &err);
    if (ok || !err.contains(c.error)) {
      std::printf("   case %s: ok=%d error=%s\n", c.error, ok, qPrintable(err));
    }
    CHECK(!ok && err.contains(c.error));
  }
}

void testPaths()
{
  CHECK(normalizedPath("Data\\Textures/A.DDS") == "data/textures/a.dds");
  CHECK(normalizedPath("//a/b") == "a/b");
  CHECK(normalizedPath("") == "");
}

QString md5Table(const QString& path)
{
  static const QHash<QString, QString> t = {
      {"a.esp", "AAAA"}, {"b.esp", "bbbb"}, {"bin/DWrite.dll", "CAFE"},
      {"bin/x.dll", "1111"}, {"lib/x.dll", "1111"}, {"Data/Public/m.pak", "ABAB"}};
  return t.value(path);
}

void testCompareFileList()
{
  const auto md5 = [](const QString& p) { return md5Table(p); };

  // everything as listed
  {
    const auto r = compareFileList({{"A.esp", "aaaa"}, {"b.esp", ""}}, {"a.esp", "B.ESP"}, md5);
    CHECK(r.missing.isEmpty() && r.extra.isEmpty() && r.mismatched.isEmpty());
  }
  // missing, extra and a wrong hash
  {
    const auto r = compareFileList({{"a.esp", "ffff"}, {"gone.esp", ""}}, {"a.esp", "more.esp"}, md5);
    CHECK(r.missing == QStringList{"gone.esp"});
    CHECK(r.extra == QStringList{"more.esp"});
    CHECK(r.mismatched == QStringList{"a.esp"});
  }
  // without a hash function a listed hash can't mismatch
  {
    const auto r = compareFileList({{"a.esp", "ffff"}}, {"a.esp"}, {});
    CHECK(r.mismatched.isEmpty() && r.missing.isEmpty());
  }
  // a file the installer moved into a folder counts as the listed one
  {
    const auto r = compareFileList({{"DWrite.dll", ""}}, {"bin/DWrite.dll"}, md5);
    CHECK(r.missing.isEmpty() && r.extra.isEmpty());
  }
  {
    const auto r = compareFileList({{"DWrite.dll", "cafe"}}, {"bin/DWrite.dll"}, md5);
    CHECK(r.missing.isEmpty() && r.extra.isEmpty());
  }
  // ...unless its hash is another one, or can't be told
  {
    const auto r = compareFileList({{"DWrite.dll", "beef"}}, {"bin/DWrite.dll"}, md5);
    CHECK(r.missing == QStringList{"DWrite.dll"} && r.extra == QStringList{"bin/DWrite.dll"});
    const auto r2 = compareFileList({{"DWrite.dll", "cafe"}}, {"bin/DWrite.dll"}, {});
    CHECK(r2.missing.size() == 1 && r2.extra.size() == 1);
  }
  // ...or two files could be it
  {
    const auto r = compareFileList({{"x.dll", ""}}, {"bin/x.dll", "lib/x.dll"}, md5);
    CHECK(r.missing == QStringList{"x.dll"} && r.extra.size() == 2);
  }
  // ...or one file could be two listed ones
  {
    const auto r = compareFileList({{"m.pak", ""}, {"Public/m.pak", ""}}, {"Data/Public/m.pak"}, md5);
    CHECK(r.missing.size() == 2 && r.extra.size() == 1);
  }
  // Data/Public/ for Public/
  {
    const auto r = compareFileList({{"Public/m.pak", "abab"}}, {"Data/Public/m.pak"}, md5);
    CHECK(r.missing.isEmpty() && r.extra.isEmpty());
  }
}

void testRootLayout()
{
  CHECK(isGameRootType("dinput") && isGameRootType("ENB") && isGameRootType("Enb"));
  CHECK(!isGameRootType("") && !isGameRootType("dinput8") && !isGameRootType("collection"));

  CHECK(rootLayoutPath("skse64_loader.exe", "Data") == "Root/skse64_loader.exe");
  CHECK(rootLayoutPath("Data/Scripts/a.pex", "Data") == "Scripts/a.pex");
  CHECK(rootLayoutPath("data\\Scripts\\a.pex", "Data") == "Scripts/a.pex");
  CHECK(rootLayoutPath("/DATA/x.esp", "Data") == "x.esp");
  CHECK(rootLayoutPath("Data/x.esp", "") == "Root/Data/x.esp");
  CHECK(rootLayoutPath("Data", "Data") == "Root/Data");
  CHECK(rootLayoutPath("bin/x.dll", "Data") == "Root/bin/x.dll");
}

void testGameRootBase()
{
  const std::vector<FileHash> none;

  // the collection's list names the folder
  {
    const QStringList files = {"skse64_2_02_06/skse64_loader.exe",
                               "skse64_2_02_06/Data/Scripts/a.pex", "readme.txt"};
    const std::vector<FileHash> listed = {{"skse64_loader.exe", ""}, {"Data/Scripts/a.pex", ""}};
    CHECK(gameRootBase(files, "dinput", listed) == "skse64_2_02_06/");
  }
  // the archive's top, as an empty string and not a null one
  {
    const auto b = gameRootBase({"a.dll", "b.dll"}, "dinput", {{"a.dll", ""}});
    CHECK(!b.isNull() && b.isEmpty());
  }
  // the shallowest of two folders that fit equally
  {
    const auto b = gameRootBase({"x/a.dll", "x/y/a.dll"}, "dinput", {{"a.dll", ""}});
    CHECK(b == "x/");
  }
  // a list that isn't how the archive is laid out: found as Vortex does
  {
    const auto b = gameRootBase({"pkg/skse_loader.exe", "pkg/other.txt"}, "dinput",
                                {{"nothing.dll", ""}, {"nothing2.dll", ""}});
    CHECK(b == "pkg/");
  }
  // without a list: the script extender's loader, dinput8.dll, then any exe or dll
  CHECK(gameRootBase({"skse/skse64_loader.exe", "skse/Data/x.pex"}, "dinput", none) == "skse/");
  CHECK(gameRootBase({"a/b/dinput8.dll", "a/readme.txt"}, "dinput", none) == "a/b/");
  CHECK(gameRootBase({"Data/SKSE/Plugins/p.dll", "game/foo.exe"}, "dinput", none) == "game/");
  CHECK(gameRootBase({"Data\\SKSE\\Plugins\\p.dll", "\\game\\foo.exe"}, "dinput", none) == "game/");
  CHECK(gameRootBase({"Data/SKSE/Plugins/p.dll"}, "dinput", none).isNull());
  CHECK(gameRootBase({}, "dinput", none).isNull());
  CHECK(gameRootBase({"x.dll"}, "dinput-any", none) == "");
  CHECK(!gameRootBase({"x.dll"}, "dinput-any", none).isNull());
  CHECK(gameRootBase({"a/b/x.dll", "y/z.exe"}, "dinput-any", none) == "y/");
  CHECK(gameRootBase({"Game/Data/x.dll", "Game/y.dll"}, "dinput", none, "data") == "Game/");

  // ENB
  CHECK(gameRootBase({"enb/enbseries.ini", "enb/d3d11.dll"}, "enb", none) == "enb/");
  CHECK(gameRootBase({"a/b/ENBSeries.ini", "enbseries.ini"}, "ENB", none) == "");
  CHECK(!gameRootBase({"enbseries.ini"}, "enb", none).isNull());
  CHECK(gameRootBase({"enb/other.ini"}, "enb", none).isNull());
}

void testIniNames()
{
  CHECK(iniTweakTarget("High [Skyrim.ini].ini") == "Skyrim.ini");
  CHECK(iniTweakTarget("(optional).Low [SkyrimPrefs.ini].ini") == "SkyrimPrefs.ini");
  CHECK(iniTweakTarget("  x [a.INI].INI ") == "a.INI");
  CHECK(iniTweakTarget("nothing.ini").isEmpty());
  CHECK(iniTweakTarget("x [a.txt].ini").isEmpty());
  CHECK(iniTweakTarget("").isEmpty());
  CHECK(iniTweakOptional("(optional).Low [SkyrimPrefs.ini].ini"));
  CHECK(iniTweakOptional("(OPTIONAL).Low [a.ini].ini"));
  CHECK(!iniTweakOptional("High [Skyrim.ini].ini"));
  CHECK(!iniTweakOptional("plain.ini"));
}

void testMergeIni()
{
  // an existing key takes the value, the target's spelling stays
  CHECK(mergeIni("[General]\nfoo=1\nBar=2\n", "[General]\nbar=9") ==
        "[General]\nfoo=1\nBar=9\n");
  // a new key goes after the section's last setting, before its blank lines
  CHECK(mergeIni("[A]\nx=1\n\n[B]\ny=2\n", "[A]\nz=3") == "[A]\nx=1\nz=3\n\n[B]\ny=2\n");
  // a new section at the end, after a blank line
  CHECK(mergeIni("[A]\nx=1\n", "[N]\nk=v") == "[A]\nx=1\n\n[N]\nk=v\n");
  CHECK(mergeIni("[A]\nx=1\n\n", "[N]\nk=v") == "[A]\nx=1\n\n[N]\nk=v\n");
  // nothing in the target
  CHECK(mergeIni("", "[N]\nk=v") == "[N]\nk=v\n");
  // the target's line ends stay
  CHECK(mergeIni("[A]\r\nx=1\r\n", "[A]\nx=2\ny=3") == "[A]\r\nx=2\r\ny=3\r\n");
  // the section found without case and with spaces
  CHECK(mergeIni("[ Display ]\nA=1\n", "[display]\nb=2") == "[ Display ]\nA=1\nb=2\n");
  // comments, blank lines, settings with no section and lines with no "=" in the tweak
  CHECK(mergeIni("[A]\nx=1\n", "; c\n# d\n\nstray=1\n[A]\nnoequals\n=novalue\nx = 5\n") ==
        "[A]\nx=5\n");
  // a commented key in the target isn't the key
  CHECK(mergeIni("[A]\n;k=1\n", "[A]\nk=2") == "[A]\n;k=1\nk=2\n");
  CHECK(mergeIni("[A]\n#k=1\nk=0\n", "[A]\nk=2") == "[A]\n#k=1\nk=2\n");
  // a section header with nothing under it
  CHECK(mergeIni("[A]", "[A]\nk=v") == "[A]\nk=v\n");
  // two sections, and a section named twice in the tweak
  CHECK(mergeIni("[A]\na=1\n[B]\nb=1\n", "[B]\nb=2\n[A]\na=2\n[B]\nc=3\n") ==
        "[A]\na=2\n[B]\nb=2\nc=3\n");
  // a key of another section isn't touched
  CHECK(mergeIni("[A]\nk=1\n[B]\nk=1\n", "[B]\nk=2") == "[A]\nk=1\n[B]\nk=2\n");
  // a tweak with nothing in it changes nothing
  CHECK(mergeIni("[A]\nk=1\n", "") == "[A]\nk=1\n");
  // values with "=" in them
  CHECK(mergeIni("[A]\nk=1\n", "[A]\nk=a=b") == "[A]\nk=a=b\n");
}

void testIniEncoding()
{
  IniEncoding e;
  QString t = decodeIni("[A]\nk=\xC3\xA9\n", &e);
  CHECK(e.utf8 && !e.bom && t == QString::fromUtf8("[A]\nk=\xC3\xA9\n"));
  CHECK(encodeIni(t, e) == "[A]\nk=\xC3\xA9\n");

  t = decodeIni("\xEF\xBB\xBF[A]\n", &e);
  CHECK(e.utf8 && e.bom && t == "[A]\n");
  CHECK(encodeIni(t, e) == "\xEF\xBB\xBF[A]\n");

  // the ANSI code page: each byte stays one character, and comes back the same
  const QByteArray ansi = "[A]\nname=Jos\xE9\n";
  t = decodeIni(ansi, &e);
  CHECK(!e.utf8 && !e.bom && t == QString::fromLatin1(ansi));
  CHECK(encodeIni(t, e) == ansi);

  CHECK(decodeIni("plain", nullptr) == "plain");
  CHECK(decodeIni(QByteArray(), &e).isEmpty() && e.utf8);
}

void testDiffRevisions()
{
  {
    const auto d = diffRevisions({{1, 10}, {2, 20}, {3, 30}}, {{1, 10}, {2, 21}, {4, 40}});
    CHECK(d.same == Pairs{{0, 0}});
    CHECK(d.changed == Pairs{{1, 1}});
    CHECK(d.added == std::vector<int>{2});
    CHECK(d.removed == std::vector<int>{2});
  }
  {
    // a file listed twice matches twice, in order
    const auto d = diffRevisions({{1, 10}, {1, 10}}, {{1, 10}, {1, 10}, {1, 10}});
    CHECK(d.same.size() == 2 && d.added == std::vector<int>{2} && d.removed.empty());
  }
  {
    // ids of 0 or less never match
    const auto d = diffRevisions({{0, 0}, {-1, -1}}, {{0, 0}, {-1, -1}});
    CHECK(d.same.empty() && d.changed.empty());
    CHECK(d.added.size() == 2 && d.removed.size() == 2);
  }
  {
    // two updates of one mod: each takes one earlier file
    const auto d = diffRevisions({{5, 1}, {5, 2}}, {{5, 3}, {5, 4}, {5, 5}});
    CHECK(d.changed == (Pairs{{0, 0}, {1, 1}}));
    CHECK(d.added == std::vector<int>{2});
  }
  {
    const auto d = diffRevisions({}, {});
    CHECK(d.same.empty() && d.changed.empty() && d.added.empty() && d.removed.empty());
    const auto e = diffRevisions({}, {{1, 1}});
    CHECK(e.added == std::vector<int>{0});
    const auto f = diffRevisions({{1, 1}}, {});
    CHECK(f.removed == std::vector<int>{0});
  }
}
// a bzip2 block made of symbols given directly (0 RUNA, 1 RUNB, 2.. a move-to-front position + 1,
// then the end of block), with the code length of every symbol free. The bits are kept, so the
// stream can be cut at any one of them
struct Crafted
{
  std::vector<bool> bits;
  size_t endOfStream = 0;  // the bit after the end-of-stream magic
  size_t firstDeltaBit = 0;  // the first bit of a code length's delta coding
  size_t firstDataBit  = 0;  // the first bit of the symbols' codes
  size_t selectorsEndBit = 0;  // the bit after the selectors

  void put(quint32 value, int n)
  {
    for (int i = n - 1; i >= 0; --i) {
      bits.push_back((value >> i) & 1);
    }
  }
  QByteArray prefix(size_t n) const
  {
    BitWriter w;
    for (size_t i = 0; i < n && i < bits.size(); ++i) {
      w.bits(bits[i] ? 1 : 0, 1);
    }
    return w.bytes;
  }
  QByteArray whole() const { return prefix(bits.size()); }
};

Crafted crafted(int inUse, const std::vector<int>& lengths, const std::vector<int>& syms,
                int selectorCount = -1, bool endOfBlock = true, int declaredSelectors = -1)
{
  Crafted c;
  c.put('B', 8);
  c.put('Z', 8);
  c.put('h', 8);
  c.put('9', 8);
  c.put(0x314159, 24);
  c.put(0x265359, 24);
  c.put(0, 32);  // the block's CRC
  c.put(0, 1);
  c.put(0, 24);  // the origin pointer
  quint32 used = 0;
  for (int k = 0; k < inUse; ++k) {
    used |= 0x8000u >> (1 + k);  // 'a', 'b', ...
  }
  c.put(0x0200, 16);  // the 16 symbols 0x60-0x6f
  c.put(used, 16);

  std::vector<int> all = syms;
  if (endOfBlock) {
    all.push_back(inUse + 1);
  }
  const int selectors = selectorCount >= 0 ? selectorCount : int((all.size() + 49) / 50);
  c.put(2, 3);
  c.put(declaredSelectors >= 0 ? declaredSelectors : selectors, 15);
  for (int i = 0; i < selectors; ++i) {
    c.put(0, 1);
  }
  c.selectorsEndBit = c.bits.size();
  for (int t = 0; t < 2; ++t) {
    int curr = lengths[0];
    c.put(curr, 5);
    for (int len : lengths) {
      while (curr != len) {
        if (c.firstDeltaBit == 0) {
          c.firstDeltaBit = c.bits.size();
        }
        c.put(1, 1);
        c.put(curr < len ? 0 : 1, 1);
        curr += curr < len ? 1 : -1;
      }
      c.put(0, 1);
    }
  }

  // the codes: by length, then by symbol
  struct Code
  {
    quint32 code = 0;
    int len      = 0;
  };
  std::vector<Code> codes(lengths.size());
  const int minLen = *std::min_element(lengths.begin(), lengths.end());
  const int maxLen = *std::max_element(lengths.begin(), lengths.end());
  quint32 next     = 0;
  for (int len = minLen; len <= maxLen; ++len) {
    for (size_t s = 0; s < lengths.size(); ++s) {
      if (lengths[s] == len) {
        codes[s] = {next++, len};
      }
    }
    next <<= 1;
  }
  c.firstDataBit = c.bits.size();
  for (int s : all) {
    c.put(codes[s].code, codes[s].len);
  }
  c.put(0x177245, 24);
  c.put(0x385090, 24);
  c.endOfStream = c.bits.size();
  c.put(0, 32);
  return c;
}

// the digits (RUNA 0, RUNB 1) of a run of n in bijective base 2
std::vector<int> runDigits(quint32 n)
{
  std::vector<int> digits;
  while (n > 0) {
    if (n & 1) {
      digits.push_back(0);
      n = (n - 1) / 2;
    } else {
      digits.push_back(1);
      n = (n - 2) / 2;
    }
  }
  return digits;
}

void testBunzip2Crafted()
{
  QByteArray out;
  QString err;

  // each stream cut at every bit: always refused, wherever the reader runs out
  const Crafted equal   = crafted(2, {3, 3, 3, 3}, {2, 2, 0, 0});
  const Crafted unequal = crafted(1, {1, 2, 2}, {0, 0});
  for (const Crafted* c : {&equal, &unequal}) {
    int refused = 0;
    for (size_t n = 0; n < c->endOfStream; ++n) {
      if (!bunzip2(c->prefix(n), out, &err)) {
        ++refused;
      }
    }
    CHECK(refused == static_cast<int>(c->endOfStream));
  }

  // selectors that never end: the bits run out among them
  {
    const Crafted c = crafted(2, {3, 3, 3, 3}, {2, 2, 0, 0}, 1, true, 20000);
    CHECK(!bunzip2(c.prefix(c.selectorsEndBit), out, &err) && err == "truncated");
  }
  // the stream ends right after a bit that needs another: one of the selector counts
  // puts that bit last in its byte, so no padding is there to be read
  for (int selectors = 1; selectors <= 24; ++selectors) {
    const Crafted deltas = crafted(1, {1, 2, 2}, {1, 1, 0}, selectors);
    CHECK(!bunzip2(deltas.prefix(deltas.firstDeltaBit + 1), out, &err));
    const Crafted data = crafted(1, {1, 2, 2}, {1, 1, 0}, selectors);
    CHECK(!bunzip2(data.prefix(data.firstDataBit + 1), out, &err));
  }

  // a run longer than a block can hold
  {
    std::vector<int> syms(19, 1);  // RUNB x 19 = 1048574
    const Crafted c = crafted(1, {2, 2, 2}, syms);
    CHECK(!bunzip2(c.whole(), out, &err) && err == "run too long");
  }
  // runs and symbols that together fill more than a block
  {
    std::vector<int> syms = {2};
    syms.insert(syms.end(), 18, 1);  // a run of 524286
    syms.push_back(2);
    syms.insert(syms.end(), 18, 1);  // and again
    const Crafted c = crafted(2, {3, 3, 3, 3}, syms);
    CHECK(!bunzip2(c.whole(), out, &err) && err == "block too long");
  }
  // a block exactly full, then one more symbol
  {
    std::vector<int> syms = runDigits(900000);
    syms.push_back(2);
    const Crafted c = crafted(2, {3, 3, 3, 3}, syms);
    CHECK(!bunzip2(c.whole(), out, &err) && err == "block too long");
  }
  // the limit on the output reached by the last run of the block ("aaaa" and a count of 98)
  {
    const Crafted c = crafted(2, {3, 3, 3, 3}, {2, 2, 0, 0});
    CHECK(!bunzip2(c.whole(), out, &err, 10) && err == "larger than allowed");
  }
}

}  // namespace

int main()
{
  testCrc();
  testBunzip2();
  testPatchSize();
  testBspatch();
  testPaths();
  testCompareFileList();
  testRootLayout();
  testGameRootBase();
  testIniNames();
  testMergeIni();
  testIniEncoding();
  testDiffRevisions();
  testBunzip2Crafted();
  std::printf("collection_files_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
