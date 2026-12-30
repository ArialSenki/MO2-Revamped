// MO2 Revamped: tests for what a collection's collection.json says (not
// shipped): CollectionManifest::parse, findMod, the install order, the rule
// sorts (stableTopologicalSort, sortModsByRules, groupByCategory,
// sortPluginsByRules) and the collection link parser (collectionmanifest.cpp).
// Build and run: run.ps1 in this folder.
#include "collectionmanifest.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <cstdio>
#include <set>
#include <vector>

using namespace Collections;
using Pairs = std::vector<std::pair<int, int>>;
using Ints  = std::vector<int>;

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

const char* kCollection = R"json({
  "info": {
    "author": "Ann", "authorUrl": "https://example.com/ann", "name": "Big Pack",
    "description": "d", "installInstructions": "read me", "domainName": "skyrimspecialedition",
    "gameVersions": ["1.6.1170", "1.5.97"]
  },
  "mods": [
    {
      "name": "  Alpha  ", "version": "1.0", "author": "A", "domainName": "skyrimspecialedition",
      "optional": true, "phase": 1,
      "source": {"type": "nexus", "modId": "11", "fileId": 101, "url": "u", "instructions": "si",
                 "md5": "AA11", "logicalFilename": "alpha.zip", "fileExpression": "alpha.*",
                 "tag": "t0", "updatePolicy": "exact", "fileSize": "2048"},
      "instructions": "do this",
      "details": {"category": " Textures ", "type": " dinput "},
      "choices": {"type": "fomod", "options": [{"name": "a"}]},
      "hashes": [{"path": "a.esp", "md5": "ABCD"}, {"path": "", "md5": "x"}, {"md5": "y"}],
      "patches": {"x.esp": "1234", "": "bad"},
      "fileOverrides": ["a.nif", "", "b.nif"]
    },
    {"source": {"type": "BUNDLE", "logicalFilename": "beta.7z"}, "choices": [1, 2]},
    {"source": {"type": "weird", "fileId": 5.0}, "phase": "2", "choices": {}, "patches": {}, "hashes": []},
    {"name": "Delta", "version": "2.0", "source": {"type": "direct", "modId": 12, "fileId": 102,
     "md5": "bb22", "logicalFilename": "alpha.zip", "fileSize": 7.5e3}, "phase": 0, "choices": "scalar"},
    {"name": "Echo", "source": {"type": "browse"}},
    {"name": "Foxtrot", "source": {"type": "manual"}},
    "not an object"
  ],
  "modRules": [
    {"type": "before", "source": {"fileMD5": "aa11"}, "reference": {"tag": "t0"}},
    {"type": "AFTER", "source": {"logicalFileName": "Delta"}, "reference": {"repo": {"modId": "11", "fileId": 101}}},
    "junk"
  ],
  "plugins": [{"name": "a.esp", "enabled": false}, {"name": "b.esp"}, {"name": ""}, {"enabled": true}],
  "pluginRules": {"plugins": [
    {"name": "b.esp", "after": ["a.esp", {"name": "c.esp", "display": "C"}, "", {}]},
    {"name": "", "after": ["a.esp"]},
    {"name": "d.esp", "after": []}
  ]},
  "collectionConfig": {"recommendNewProfile": true, "excludePluginRules": true}
})json";

void testParse()
{
  QString err;
  auto c = CollectionManifest::parse(kCollection, &err);
  CHECK(c.has_value());
  if (!c) {
    std::printf("  %s\n", qPrintable(err));
    return;
  }
  CHECK(c->author == "Ann" && c->authorUrl == "https://example.com/ann");
  CHECK(c->name == "Big Pack" && c->description == "d" && c->installInstructions == "read me");
  CHECK(c->domainName == "skyrimspecialedition");
  CHECK(c->gameVersions == QStringList({"1.6.1170", "1.5.97"}));
  CHECK(c->recommendNewProfile && c->excludePluginRules);
  CHECK(c->mods.size() == 7);

  const auto& a = c->mods[0];
  CHECK(a.index == 0 && a.name == "Alpha" && a.version == "1.0" && a.author == "A");
  CHECK(a.optional && a.phase == 1 && a.type == SourceType::Nexus);
  CHECK(a.modId == 11 && a.fileId == 101);  // a number written as a string
  CHECK(a.url == "u" && a.sourceInstructions == "si" && a.md5 == "AA11");
  CHECK(a.logicalFilename == "alpha.zip" && a.fileExpression == "alpha.*");
  CHECK(a.tag == "t0" && a.updatePolicy == "exact" && a.fileSize == 2048);
  CHECK(a.instructions == "do this" && a.category == "Textures" && a.deployType == "dinput");
  CHECK(a.hasHashes && a.hashes.size() == 1 && a.hashes[0].path == "a.esp" && a.hashes[0].md5 == "abcd");
  CHECK(a.hasPatches && a.patches.size() == 1 && a.patches[0].first == "x.esp" &&
        a.patches[0].second == "1234");
  CHECK(a.hasFileOverrides && a.fileOverrides == QStringList({"a.nif", "b.nif"}));
  CHECK(a.choicesJson() == R"({"options":[{"name":"a"}],"type":"fomod"})");

  const auto& b = c->mods[1];
  CHECK(b.name == "beta.7z" && b.type == SourceType::Bundle);  // named after its file
  CHECK(b.choicesJson() == "[1,2]");
  CHECK(!b.hasPatches && !b.hasHashes && !b.hasFileOverrides);

  const auto& m2 = c->mods[2];
  CHECK(m2.name == "Mod 3" && m2.type == SourceType::Unknown && m2.fileId == 5 && m2.phase == 2);
  CHECK(m2.choicesJson().isEmpty() && !m2.hasPatches && !m2.hasHashes);

  const auto& d = c->mods[3];
  CHECK(d.type == SourceType::Direct && d.fileSize == 7500 && d.choicesJson().isEmpty());
  CHECK(c->mods[4].type == SourceType::Browse && c->mods[5].type == SourceType::Manual);
  // an entry that isn't an object is an empty mod
  CHECK(c->mods[6].name == "Mod 7" && c->mods[6].type == SourceType::Unknown);

  CHECK(c->modRules.size() == 3);  // an entry that isn't an object is a rule of no type
  CHECK(c->modRules[0].type == "before" && c->modRules[0].source.md5 == "aa11" &&
        c->modRules[0].reference.tag == "t0");
  CHECK(c->modRules[1].reference.modId == 11 && c->modRules[1].reference.fileId == 101);
  CHECK(c->modRules[1].source.logicalFileName == "Delta");

  CHECK(c->hasPlugins && c->plugins.size() == 2);
  CHECK(c->plugins[0].name == "a.esp" && !c->plugins[0].enabled);
  CHECK(c->plugins[1].name == "b.esp" && c->plugins[1].enabled);
  CHECK(c->pluginRules.size() == 1 && c->pluginRules[0].name == "b.esp" &&
        c->pluginRules[0].after == QStringList({"a.esp", "c.esp"}));

  // install order: by phase, then as listed
  CHECK(c->installOrder() == (Ints{1, 3, 4, 5, 6, 0, 2}));
}

void testParseErrors()
{
  QString err;
  CHECK(!CollectionManifest::parse("{", &err).has_value() && !err.isEmpty());
  CHECK(!CollectionManifest::parse("[]", &err).has_value() && err == "not an object");
  CHECK(!CollectionManifest::parse("{\"info\":{}}", &err).has_value() && err == "no info or mods");
  CHECK(!CollectionManifest::parse("{\"mods\":[]}", &err).has_value());
  CHECK(!CollectionManifest::parse("{\"info\":[],\"mods\":[]}", &err).has_value());
  CHECK(!CollectionManifest::parse("", nullptr).has_value());
  CHECK(!CollectionManifest::parse("[]", nullptr).has_value());
  CHECK(!CollectionManifest::parse("{}", nullptr).has_value());

  // the smallest collection: no plugins list
  auto c = CollectionManifest::parse(R"({"info":{},"mods":[]})", nullptr);
  CHECK(c && c->mods.empty() && !c->hasPlugins && c->plugins.empty() && c->pluginRules.empty());
  CHECK(c && c->installOrder().empty() && c->findMod(ModReference()) == -1);
}

void testParseLimits()
{
  auto rejects = [](const QByteArray& data, const ManifestLimits& limits) {
    bool overLimit = false;
    QString error;
    CHECK(!CollectionManifest::parse(data, &error, limits, &overLimit));
    CHECK(overLimit && error == "collection.json is too large");
  };

  // Two keys, two arrays/objects at the root and two empty records. All the
  // limits are inclusive, and lowering any one of them rejects the input.
  const QByteArray data = R"({"info":{},"mods":[{},{}]})";
  ManifestLimits exact;
  exact.bytes = data.size();
  exact.values = 4;
  exact.members = 2;
  exact.stringBytes = 4;
  exact.textBytes = 8;
  exact.mods = exact.records = 2;
  bool overLimit = true;
  CHECK(CollectionManifest::parse(data, nullptr, exact, &overLimit).has_value());
  CHECK(!overLimit);
  for (auto field : {&ManifestLimits::bytes, &ManifestLimits::values, &ManifestLimits::members,
                     &ManifestLimits::stringBytes, &ManifestLimits::textBytes,
                     &ManifestLimits::mods, &ManifestLimits::records}) {
    auto smaller = exact;
    --(smaller.*field);
    rejects(data, smaller);
  }
  CHECK(!CollectionManifest::parse("}", nullptr, {}, &overLimit) && !overLimit);

  // The byte scan includes unused fields, duplicate object members, scalars
  // and nested choices. Punctuation inside strings is just text.
  ManifestLimits tree;
  tree.members = 2;
  rejects(R"({"info":{},"mods":[{"choices":{"a":1,"a":2,"a":3}}]})", tree);
  rejects(R"({"info":{},"mods":[{"unknown":[1,2,null]}]})", tree);
  const QByteArray punctuation =
      R"({"info":{"name":"\\\",[}{,,"},"mods":[{"choices":[true,false]}]})";
  CHECK(CollectionManifest::parse(punctuation, nullptr, tree).has_value());
  tree.values = 5;
  rejects(R"({"info":{},"mods":[{"choices":[[0]]}]})", tree);
  tree = {};
  tree.stringBytes = 7;
  rejects(R"({"info":{},"mods":[{"choices":{"name":"\u0041BC"}}]})", tree);
  rejects(R"({"info":{},"mods":[{"choices":{"toolong!":0}}]})", tree);
  auto nested = [](int levels) {
    return QByteArray(R"({"info":{},"mods":[],"other":)") + QByteArray(levels, '[') +
           "0" + QByteArray(levels, ']') + "}";
  };
  CHECK(CollectionManifest::parse(nested(63)).has_value());  // plus the root
  rejects(nested(64), {});

  // Field-specific limits apply to the decoded names, before filtering
  // empty records or populating any of the lists.
  ManifestLimits one;
  one.mods = one.gameVersions = one.plugins = one.rules = one.filesPerMod = 1;
  rejects(R"({"info":{},"m\u006fds":[0,0]})", one);
  rejects(R"({"info":{"gameVersions":["a","a"]},"mods":[]})", one);
  rejects(R"({"info":{},"mods":[],"modRules":[{},{}]})", one);
  rejects(R"({"info":{},"mods":[],"plugins":[{},{}]})", one);
  rejects(R"({"info":{},"mods":[],"pluginRules":{"plugins":[{},{}]}})", one);
  rejects(R"({"info":{},"mods":[],"pluginRules":{"plugins":[{"after":["a","b"]}]}})", one);
  rejects(R"({"info":{},"mods":[{"hashes":[{},{}]}]})", one);
  rejects(R"({"info":{},"mods":[{"fileOverrides":["a","b"]}]})", one);
  rejects(R"({"info":{},"mods":[{"patches":{"a":"1","b":"2"}}]})", one);
  const QByteArray combined = R"({
    "info":{}, "mods":[{"hashes":[{}]},{"patches":{"a":"1"},"fileOverrides":["b"]}],
    "pluginRules":{"plugins":[{"name":"b","after":["a"]}]}
  })";
  ManifestLimits all;
  all.records = 7;
  CHECK(CollectionManifest::parse(combined, nullptr, all).has_value());
  --all.records;
  rejects(combined, all);
  CHECK(!CollectionManifest::parse(combined, nullptr, all));
}

void testSourceTypes()
{
  CHECK(sourceTypeFromString("nexus") == SourceType::Nexus);
  CHECK(sourceTypeFromString("Bundle") == SourceType::Bundle);
  CHECK(sourceTypeFromString("DIRECT") == SourceType::Direct);
  CHECK(sourceTypeFromString("browse") == SourceType::Browse);
  CHECK(sourceTypeFromString("manual") == SourceType::Manual);
  CHECK(sourceTypeFromString("") == SourceType::Unknown);
  CHECK(sourceTypeFromString("ftp") == SourceType::Unknown);
}

void testLinks()
{
  CHECK(isValidSlug("abc_DEF-123") && !isValidSlug("") && !isValidSlug("a b") &&
        !isValidSlug("a/b") && !isValidSlug("..") && !isValidSlug(QString(65, 'a')) &&
        isValidSlug(QString(64, 'a')));

  CHECK(isCollectionNxmLink("nxm://skyrim/collections/abc123/revisions/4"));
  CHECK(isCollectionNxmLink("  NXM://skyrim/collections/abc123/revisions/4?key=1  "));
  CHECK(!isCollectionNxmLink("nxm://skyrim/mods/1/files/2"));
  CHECK(!isCollectionNxmLink(""));

  auto l = parseCollectionLink("nxm://skyrim/collections/abc123/revisions/4?key=1&expires=2");
  CHECK(l && l->game == "skyrim" && l->slug == "abc123" && l->revision == 4);
  CHECK(!parseCollectionLink("nxm://skyrim/collections/abc123/revisions/0"));
  CHECK(!parseCollectionLink("nxm://skyrim/collections/abc123/revisions/99999999999"));

  l = parseCollectionLink("https://www.nexusmods.com/games/skyrim/collections/abc123");
  CHECK(l && l->game == "skyrim" && l->slug == "abc123" && l->revision == -1);
  l = parseCollectionLink("https://next.nexusmods.com/skyrim/collections/abc123/revisions/7#top");
  CHECK(l && l->revision == 7);
  l = parseCollectionLink("nexusmods.com/games/fallout4/collections/xyz789?tab=mods");
  CHECK(l && l->game == "fallout4" && l->slug == "xyz789");
  CHECK(!parseCollectionLink("https://www.nexusmods.com/games/skyrim/collections/abc123/revisions/0"));
  CHECK(!parseCollectionLink("https://www.nexusmods.com/games/skyrim/collections/abc123/revisions/99999999999"));
  const QString page = "https://www.nexusmods.com/games/skyrim/collections/abc123";
  CHECK(!parseCollectionLink(page + "/revisions/abc"));
  CHECK(!parseCollectionLink(page + "/revisions/-1"));
  CHECK(!parseCollectionLink(page + "/Revisions/3abc?tab=mods"));
  CHECK(!parseCollectionLink(page + "/revisions/0foo#top"));
  CHECK(!parseCollectionLink(page + "/revisions//3"));
  l = parseCollectionLink(page + "/revisions/3/?tab=mods");
  CHECK(l && l->revision == 3);
  l = parseCollectionLink(page + "/revisions");
  CHECK(l && l->revision == -1);
  l = parseCollectionLink(page + "/bugs?tab=comments");
  CHECK(l && l->revision == -1);

  l = parseCollectionLink("  abc123  ");
  CHECK(l && l->game.isEmpty() && l->slug == "abc123" && l->revision == -1);
  CHECK(!parseCollectionLink(""));
  CHECK(!parseCollectionLink("   "));
  CHECK(!parseCollectionLink("abc"));
  CHECK(!parseCollectionLink("a-bcdef"));
  CHECK(!parseCollectionLink("https://example.com/games/skyrim/collections/abc123"));
}

CollectionManifest manifestOf(const std::vector<CollectionMod>& mods)
{
  CollectionManifest c;
  c.mods = mods;
  for (size_t i = 0; i < c.mods.size(); ++i) {
    c.mods[i].index = static_cast<int>(i);
  }
  return c;
}

CollectionMod mod(const QString& name, int modId, int fileId, const QString& md5 = {},
                  const QString& tag = {}, const QString& logical = {},
                  const QString& expr = {}, const QString& version = {})
{
  CollectionMod m;
  m.name            = name;
  m.modId           = modId;
  m.fileId          = fileId;
  m.md5             = md5;
  m.tag             = tag;
  m.logicalFilename = logical;
  m.fileExpression  = expr;
  m.version         = version;
  return m;
}

void testFindMod()
{
  CollectionManifest c = manifestOf({
      mod("A", 1, 10, "aaaa", "tagA", "a.zip", "a.*", "1.0"),   // 0
      mod("B", 2, 20, "bbbb", "tagB", "b.zip", "b.*", "1.0"),   // 1
      mod("B2", 2, 21, "cccc", "tagC", "b.zip", "", "2.0"),     // 2
      mod("Bundled", 0, 0, "", "", "", "", ""),                 // 3
      mod("Twin", 3, 30, "", "", "", "", ""),                   // 4
      mod("Twin again", 4, 30, "", "", "", "", ""),             // 5
  });
  ModReference r;
  r.fileId = 20;
  CHECK(c.findMod(r) == 1);
  r.modId = 2;
  CHECK(c.findMod(r) == 1);
  r.modId = 99;  // the file id with another mod id, no other key
  CHECK(c.findMod(r) == -1);
  r = {};
  r.fileId = 30;
  CHECK(c.findMod(r) == 4);
  r.modId = 4;
  CHECK(c.findMod(r) == 5);

  r = {};
  r.tag = "tagB";
  CHECK(c.findMod(r) == 1);
  r.tag = "nope";
  CHECK(c.findMod(r) == -1);

  r = {};
  r.md5 = "CCCC";
  CHECK(c.findMod(r) == 2);
  r.md5 = "zzzz";
  CHECK(c.findMod(r) == -1);

  r = {};
  r.fileExpression = "B.*";
  CHECK(c.findMod(r) == 1);

  // another version of the same file: the version asked for, else the first
  r = {};
  r.logicalFileName = "B.ZIP";
  CHECK(c.findMod(r) == 1);
  r.versionMatch = "2.0";
  CHECK(c.findMod(r) == 2);
  r.versionMatch = "9.9";
  CHECK(c.findMod(r) == 1);

  // a bundled mod by its name
  r = {};
  r.logicalFileName = "bundled";
  CHECK(c.findMod(r) == 3);
  r.logicalFileName = "unknown";
  CHECK(c.findMod(r) == -1);

  // the first key that matches wins
  r          = {};
  r.fileId   = 10;
  r.tag      = "tagB";
  CHECK(c.findMod(r) == 0);
  r.fileId = 999;
  CHECK(c.findMod(r) == 1);

  CHECK(c.findMod(ModReference()) == -1);

  // the lookup tables follow the mods when they change
  c.mods.push_back(mod("New", 7, 70, "dddd", "tagNew", "new.zip"));
  c.mods.back().index = 6;
  r                   = {};
  r.tag               = "tagNew";
  CHECK(c.findMod(r) == 6);
}

void testInstallOrder()
{
  CollectionManifest c = manifestOf({mod("a", 0, 0), mod("b", 0, 0), mod("c", 0, 0), mod("d", 0, 0)});
  c.mods[0].phase = 1;
  c.mods[1].phase = 0;
  c.mods[2].phase = 0;
  c.mods[3].phase = 2;
  CHECK(c.installOrder() == (Ints{1, 2, 0, 3}));
}

void testTopological()
{
  // nothing to move
  {
    auto r = stableTopologicalSort({5, 6, 7}, {});
    CHECK(r.order == (Ints{5, 6, 7}) && r.broken.empty() && r.kept.empty());
  }
  // a before b moves b's predecessor first; the rest stays
  {
    auto r = stableTopologicalSort({0, 1, 2}, {{2, 0}});
    CHECK(r.order == (Ints{1, 2, 0}));
    CHECK(r.kept == (Pairs{{2, 0}}));
  }
  // edges to nodes that aren't there, from a node to itself and repeated ones
  {
    auto r = stableTopologicalSort({0, 1, 2}, {{0, 9}, {9, 0}, {1, 1}, {2, 0}, {2, 0}});
    CHECK(r.order == (Ints{1, 2, 0}) && r.kept == (Pairs{{2, 0}}) && r.broken.empty());
  }
  // a cycle is broken at the component's earliest node
  {
    auto r = stableTopologicalSort({0, 1}, {{0, 1}, {1, 0}});
    CHECK(r.order == (Ints{0, 1}));
    CHECK(r.broken == (Pairs{{1, 0}}));
    CHECK(r.kept == (Pairs{{0, 1}}));
  }
  // a three-node cycle with a tail: only the cycle's edge into node 0 goes
  {
    auto r = stableTopologicalSort({0, 1, 2, 3}, {{0, 1}, {1, 2}, {2, 0}, {2, 3}});
    CHECK(r.order == (Ints{0, 1, 2, 3}));
    CHECK(r.broken == (Pairs{{2, 0}}));
    CHECK(r.kept.size() == 3);
  }
  // two cycles in one component: broken in several passes
  {
    auto r = stableTopologicalSort({0, 1, 2}, {{0, 1}, {1, 0}, {1, 2}, {2, 1}});
    CHECK(r.order.size() == 3 && !r.broken.empty());
    std::set<int> seen(r.order.begin(), r.order.end());
    CHECK(seen.size() == 3);
    for (const auto& e : r.kept) {
      const auto a = std::find(r.order.begin(), r.order.end(), e.first);
      const auto b = std::find(r.order.begin(), r.order.end(), e.second);
      CHECK(a < b);
    }
  }
  // two separate cycles
  {
    auto r = stableTopologicalSort({0, 1, 2, 3}, {{0, 1}, {1, 0}, {2, 3}, {3, 2}});
    CHECK(r.broken == (Pairs{{1, 0}, {3, 2}}) && r.order == (Ints{0, 1, 2, 3}));
  }
  // a long chain, as a plugin list can be
  {
    Ints nodes;
    Pairs edges;
    for (int i = 0; i < 5000; ++i) {
      nodes.push_back(i);
      if (i > 0) {
        edges.emplace_back(4999 - i + 1, 4999 - i);  // each one after the next
      }
    }
    auto r = stableTopologicalSort(nodes, edges);
    CHECK(r.order.size() == 5000 && r.order.front() == 4999 && r.order.back() == 0);
  }
}

void testSortModsByRules()
{
  CollectionManifest c = manifestOf({mod("A", 1, 10, "", "a"), mod("B", 2, 20, "", "b"),
                                     mod("C", 3, 30, "", "c")});
  auto rule = [&](const QString& type, const char* source, const char* reference) {
    ModRule r;
    r.type             = type;
    r.source.tag       = source;
    r.reference.tag    = reference;
    c.modRules.push_back(r);
  };
  const Ints all = {0, 1, 2};

  CHECK(sortModsByRules(c, all).order == all);

  rule("before", "a", "c");          // A before C: already so
  rule("AFTER", "a", "c");           // A after C: C's edge to A
  rule("requires", "b", "a");        // not an order
  rule("before", "b", "b");          // itself
  rule("before", "zz", "a");         // not in the collection
  rule("before", "a", "zz");
  auto r = sortModsByRules(c, all);
  // A before C and C before A: a cycle, broken at A
  CHECK(r.broken == (Pairs{{2, 0}}));
  CHECK(r.order == (Ints{0, 1, 2}));

  c.modRules.clear();
  rule("after", "a", "c");
  rule("after", "a", "c");  // repeated: counts once
  r = sortModsByRules(c, all);
  CHECK(r.order == (Ints{1, 2, 0}) && r.kept == (Pairs{{2, 0}}));

  // only the mods given are ordered
  r = sortModsByRules(c, {0, 1});
  CHECK(r.order == (Ints{0, 1}) && r.kept.empty());
}

QString byLetter(int i)
{
  static const char* names[] = {"A", "B", "a", "b", "", "", "C"};
  return QString::fromLatin1(i >= 0 && i < 7 ? names[i] : "Z");
}

void testGroupByCategory()
{
  // no rules: the categories gather, each where its first mod is
  {
    SortResult s;
    s.order = {0, 1, 2, 3};
    auto g  = groupByCategory(s, byLetter);
    CHECK(g.grouped && g.groups.size() == 2 && g.overflow.empty());
    CHECK(g.groups[0].first == "A" && g.groups[0].second == (Ints{0, 2}));
    CHECK(g.groups[1].first == "B" && g.groups[1].second == (Ints{1, 3}));
    CHECK(g.order == (Ints{0, 2, 1, 3}));
  }
  // a rule that crosses groups moves one mod to the end
  {
    SortResult s;
    s.order = {0, 1, 2};
    s.kept  = {{1, 2}};
    auto g  = groupByCategory(s, byLetter);
    CHECK(g.grouped && g.overflow == (Ints{2}) && g.order == (Ints{0, 1, 2}));
    CHECK(g.groups.size() == 2 && g.groups[0].second == (Ints{0}) && g.groups[1].second == (Ints{1}));
  }
  // with the files the mods share: a rule between mods that share none goes
  {
    SortResult s;
    s.order = {0, 1, 2};
    s.kept  = {{1, 2}};
    Pairs none;
    auto g = groupByCategory(s, byLetter, {}, &none);
    CHECK(g.grouped && g.overflow.empty() && g.order == (Ints{0, 2, 1}));
    Pairs shared = {{1, 2}, {1, 9}, {2, 2}};  // an unknown node and a node with itself too
    g            = groupByCategory(s, byLetter, {}, &shared);
    CHECK(g.overflow == (Ints{2}) && g.order == (Ints{0, 1, 2}));
    // given the other way round
    Pairs reversed = {{2, 1}};
    g              = groupByCategory(s, byLetter, {}, &reversed);
    CHECK(g.overflow == (Ints{2}));
  }
  // a path A, B, C with the ends sharing a file keeps both rules
  {
    SortResult s;
    s.order = {0, 1, 2};
    s.kept  = {{0, 1}, {1, 2}};
    Pairs ends = {{0, 2}};
    auto cat   = [](int i) { return i == 1 ? QString("Z") : QString("Y"); };
    auto g     = groupByCategory(s, cat, {}, &ends);
    CHECK(g.grouped && g.overflow.size() == 1);
    Pairs none;
    g = groupByCategory(s, cat, {}, &none);
    CHECK(g.overflow.empty() && g.order == (Ints{0, 2, 1}));
  }
  // the collection's own order inside a group
  {
    SortResult s;
    s.order = {0, 1, 2, 3};
    auto g  = groupByCategory(s, [](int) { return QString("same"); },
                              [](int i) { return 10 - i; });
    CHECK(g.groups.size() == 1 && g.groups[0].second == (Ints{3, 2, 1, 0}));
  }
  // names compare without case; an empty name is a group of its own
  {
    SortResult s;
    s.order = {0, 4, 2, 5, 6};
    auto g  = groupByCategory(s, byLetter);
    CHECK(g.groups.size() == 3);
    CHECK(g.groups[0].first == "A" && g.groups[0].second == (Ints{0, 2}));
    CHECK(g.groups[1].first.isEmpty() && g.groups[1].second == (Ints{4, 5}));
    CHECK(g.groups[2].first == "C");
  }
  // past the limit: the flat order
  {
    SortResult s;
    for (int i = 0; i <= MaxGroupedMods; ++i) {
      s.order.push_back(i);
    }
    auto g = groupByCategory(s, byLetter);
    CHECK(!g.grouped && g.groups.empty() && g.order == s.order);
  }
  // nothing
  {
    SortResult s;
    auto g = groupByCategory(s, byLetter);
    CHECK(g.grouped && g.groups.empty() && g.order.empty());
  }
  // random graphs: a permutation, groups together, and every rule kept
  {
    unsigned seed = 12345;
    auto next     = [&seed](unsigned n) {
      seed = seed * 1664525u + 1013904223u;
      return (seed >> 8) % n;
    };
    for (int round = 0; round < 60; ++round) {
      const int n = 2 + int(next(40));
      Ints nodes;
      for (int i = 0; i < n; ++i) {
        nodes.push_back(i);
      }
      Pairs edges, shared;
      const int count = int(next(unsigned(n * 2)));
      for (int e = 0; e < count; ++e) {
        edges.emplace_back(int(next(unsigned(n))), int(next(unsigned(n))));
      }
      for (int e = 0; e < n; ++e) {
        shared.emplace_back(int(next(unsigned(n))), int(next(unsigned(n))));
      }
      const unsigned cats = 1 + next(5);
      auto cat            = [&](int i) { return QString::number(unsigned(i * 7 + 3) % cats); };
      const SortResult s  = stableTopologicalSort(nodes, edges);
      for (int mode = 0; mode < 2; ++mode) {
        const GroupResult g = groupByCategory(s, cat, {}, mode ? &shared : nullptr);
        CHECK(g.grouped);
        Ints sorted = g.order;
        std::sort(sorted.begin(), sorted.end());
        CHECK(sorted == nodes);
        // groups are contiguous in the order
        size_t at = 0;
        bool same = true;
        for (const auto& grp : g.groups) {
          for (int node : grp.second) {
            same = same && at < g.order.size() && g.order[at++] == node;
          }
        }
        CHECK(same);
        if (mode == 0) {
          for (const auto& e : s.kept) {
            const auto a = std::find(g.order.begin(), g.order.end(), e.first);
            const auto b = std::find(g.order.begin(), g.order.end(), e.second);
            CHECK(a < b);
          }
        }
      }
    }
  }
}

void testSortPlugins()
{
  const QStringList plugins = {"a.esp", "b.esp", "c.esp"};
  CHECK(sortPluginsByRules(plugins, {}) == plugins);

  // a.esp after C.ESP; b.esp after something that isn't there
  QStringList cycles;
  auto out = sortPluginsByRules(plugins, {{"A.esp", {"C.ESP"}}, {"b.esp", {"zzz.esp"}}, {"ghost.esp", {"a.esp"}}},
                                &cycles);
  CHECK(out == QStringList({"b.esp", "c.esp", "a.esp"}) && cycles.isEmpty());

  // two plugins each after the other: the rule into the first one goes
  out = sortPluginsByRules(plugins, {{"a.esp", {"b.esp"}}, {"b.esp", {"a.esp"}}}, &cycles);
  CHECK(out == plugins);
  CHECK(cycles == QStringList({"b.esp > a.esp"}));

  // no list to fill
  out = sortPluginsByRules(plugins, {{"a.esp", {"b.esp"}}, {"b.esp", {"a.esp"}}}, nullptr);
  CHECK(out == plugins);
  CHECK(sortPluginsByRules({}, {{"a.esp", {"b.esp"}}}).isEmpty());
}
}  // namespace

int main()
{
  testParse();
  testParseErrors();
  testParseLimits();
  testSourceTypes();
  testLinks();
  testFindMod();
  testInstallOrder();
  testTopological();
  testSortModsByRules();
  testGroupByCategory();
  testSortPlugins();
  std::printf("collection_manifest_test: %d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}
