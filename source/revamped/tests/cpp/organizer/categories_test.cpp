// MO2 Revamped: tests for the mod categories (categories.cpp, not shipped): the default
// list, categories.dat and nexuscatmap.dat read from and written to a scratch data
// folder (damaged lines, the repair of Nexus mappings an old drag and drop saved
// cut short), refreshing the mapping from a Nexus answer, ids against indexes, parents
// and cycles. The message boxes the save failures open are answered by a timer.
// Build and run: run.ps1 in this folder.
#include "testdialogs.h"
#include "testkit.h"
#include "testlog.h"

#include "categories.h"
#include "nexusgamecategories.h"

#include "../fault_seam.h"

#include <QTranslator>
#include <QApplication>
#include <QFile>
#include <set>

using Nexus = CategoryFactory::NexusCategory;

namespace
{
QString g_dir;

void data(const char* categories, const char* nexus = nullptr)
{
  QFile::remove(g_dir + "/categories.dat");
  QFile::remove(g_dir + "/nexuscatmap.dat");
  if (categories) {
    kit::write(g_dir + "/categories.dat", categories);
  }
  if (nexus) {
    kit::write(g_dir + "/nexuscatmap.dat", nexus);
  }
}

bool throwsInvalid(const std::function<void()>& f)
{
  try {
    f();
  } catch (const std::exception&) {
    return true;
  }
  return false;
}

// answers one message, as a loaded translation does
class OneWord : public QTranslator
{
public:
  OneWord(const char* context, const char* source, const QString& word)
      : m_context(context), m_source(source), m_word(word)
  {
    QCoreApplication::installTranslator(this);
  }
  ~OneWord() override { QCoreApplication::removeTranslator(this); }
  bool isEmpty() const override { return false; }
  QString translate(const char* context, const char* source, const char*,
                    int) const override
  {
    return qstrcmp(context, m_context) == 0 && qstrcmp(source, m_source) == 0
               ? m_word
               : QString();
  }

private:
  const char* m_context;
  const char* m_source;
  QString m_word;
};

#include "oldcategories_fixture.h"

void defaults(CategoryFactory& cf)
{
  data(nullptr);
  cf.loadCategories();
  CHECK(cf.numCategories() == 1 && cf.getCategoryName(0) == "None");
  data(oldTemplate);
  cf.loadCategories();
  CHECK(cf.numCategories() > 50);
  CHECK(cf.getCategoryName(0) == "None");
  // shown in the interface's language; the name itself stays as it is
  {
    OneWord spanish("CategoryFactory", "None", "Ninguna");
    CHECK(cf.getCategoryDisplayName(0) == "Ninguna");
    CHECK(cf.getCategoryName(0) == "None");
    CHECK(cf.getCategoryDisplayName(cf.getCategoryIndex(2)) == "Armour");
  }
  CHECK(cf.getCategoryID("Armour") == 2);
  CHECK(cf.getCategoryID("No such category") == -1);
  CHECK(cf.getCategoryNameByID(2) == "Armour");
  // every default category has a number of its own
  CHECK(cf.getCategoryNameByID(39) == "Voice");
  CHECK(cf.getCategoryNameByID(59) == "Tattoos");
  {
    std::set<int> ids;
    for (unsigned int i = 0; i < cf.numCategories(); ++i) {
      CHECK(ids.insert(cf.getCategoryID(i)).second);
    }
  }
  CHECK(cf.categoryExists(2));
  CHECK(!cf.categoryExists(9999));
  CHECK(cf.getCategoryIndex(2) == 4 || cf.getCategoryIndex(2) > 0);
  // Poses (52) is a child of Animations (1), which therefore has children
  CHECK(cf.getParentID(cf.getCategoryIndex(52)) == 1);
  CHECK(cf.hasChildren(cf.getCategoryIndex(1)));
  CHECK(!cf.hasChildren(cf.getCategoryIndex(52)));
  // a child of a child: Equipment (44) under Crafting (43) under Gameplay (9)
  CHECK(cf.isDescendantOf(44, 43));
  CHECK(cf.isDescendantOf(44, 9));
  CHECK(!cf.isDescendantOf(9, 44));
  CHECK(!cf.isDescendantOf(2, 9));
  CHECK(!cf.isDescendantOf(31, 9));  // a top level category
  // an id that isn't one
  CHECK(!cf.isDescendantOf(12345, 9));
  CHECK(kit::logHas("no valid category id"));

  CHECK(cf.getCategoryID(static_cast<unsigned>(cf.getCategoryIndex(2))) == 2);
  CHECK(throwsInvalid([&] {
    cf.getCategoryID(static_cast<unsigned>(cf.numCategories()));
  }));
  CHECK(throwsInvalid([&] {
    cf.getCategoryName(static_cast<unsigned>(cf.numCategories()));
  }));
  CHECK(throwsInvalid([&] {
    cf.getParentID(static_cast<unsigned>(cf.numCategories()));
  }));
  CHECK(throwsInvalid([&] {
    cf.hasChildren(static_cast<unsigned>(cf.numCategories()));
  }));
  CHECK(throwsInvalid([&] {
    cf.getCategoryIndex(424242);
  }));

  // the special categories are named by their ids
  using C = CategoryFactory;
  for (auto type : {C::Checked, C::UpdateAvailable, C::HasCategory, C::Conflict,
                    C::HasHiddenFiles, C::Endorsed, C::Backup, C::Managed, C::HasGameData,
                    C::HasNexusID, C::Tracked}) {
    CHECK(!cf.getSpecialCategoryName(type).isEmpty());
    CHECK(cf.getCategoryNameByID(type) == cf.getSpecialCategoryName(type));
  }
  CHECK(cf.getSpecialCategoryName(static_cast<C::SpecialCategories>(31337)).isEmpty());
  CHECK(cf.getCategoryNameByID(31337).isEmpty());
  CHECK(cf.getSpecialCategoryName(C::Checked) != cf.getSpecialCategoryName(C::Tracked));
}

void loadFiles(CategoryFactory& cf)
{
  data("1|Alpha|5,6|0\n"
       "2|Beta||1\n"
       "3|Gamma|2\n"
       "4|Bad|x,7|0\n"
       "z|BadId|0\n"
       "y|BadFour|3|0\n"
       "one|two\n"
       "8|Pipe|Name|9|0\n",
       "1|Alpha Nexus|5\n"
       "2|Beta Nexus|bad\n"
       "x|Gamma Nexus|9\n"
       "only|two\n");
  cf.loadCategories();
  CHECK(kit::logHas("invalid category id", false));
  CHECK(kit::logHas("invalid category line", false));
  CHECK(kit::logHas("cells", false));
  CHECK(kit::logHas("invalid nexus ID", false));
  CHECK(kit::logHas("invalid nexus category line"));
  CHECK(cf.getCategoryNameByID(1) == "Alpha");
  CHECK(cf.getCategoryNameByID(2) == "Beta");
  CHECK(cf.getCategoryNameByID(3) == "Gamma");
  CHECK(cf.getParentID(cf.getCategoryIndex(2)) == 1);
  CHECK(cf.getParentID(cf.getCategoryIndex(3)) == 2);
  CHECK(cf.hasChildren(cf.getCategoryIndex(1)));
  CHECK(cf.hasChildren(cf.getCategoryIndex(2)));
  CHECK(!cf.hasChildren(cf.getCategoryIndex(3)));
  // the Nexus ids Alpha listed (5 and 6) map to it
  CHECK(cf.resolveNexusID(5) == static_cast<unsigned>(cf.getCategoryIndex(1)));
  CHECK(cf.resolveNexusID(6) == static_cast<unsigned>(cf.getCategoryIndex(1)));
  CHECK(cf.resolveNexusID(777) == 0);  // not mapped
  // Neither side of a malformed mapping can stand for zero or replace "None".
  CHECK(cf.resolveNexusID(0) == 0);
  CHECK(cf.resolveNexusID(9) == 0);
  CHECK(cf.getCategoryIndex(0) == 0 && cf.getCategoryNameByID(0) == "None");
  CHECK(cf.resolveNexusID(7) == static_cast<unsigned>(cf.getCategoryIndex(4)));
  CHECK(cf.getCategoryID("BadId") < 0 && cf.getCategoryID("BadFour") < 0);

  // a damaged parent leaves the file's category as it is
  CHECK(cf.getCategoryID("Pipe") == -1);  // the line has five cells, so it is refused
  CHECK(cf.numCategories() >= 5);

  // categories but no mapping file (an instance from before 2.5): only the user's
  // categories, never the defaults on top; the mappings in the old four-cell lines
  // still come in, and a save writes the same categories back
  data("1|Alpha|5|0\n"
       "7|Child||1\n");
  cf.loadCategories();
  CHECK(cf.numCategories() == 3);  // None, Alpha and Child
  CHECK(cf.getCategoryNameByID(1) == "Alpha");
  CHECK(cf.getCategoryID("Animations") == -1);
  CHECK(cf.getCategoryID("Armour") == -1);
  CHECK(cf.getParentID(cf.getCategoryIndex(7)) == 1);
  CHECK(cf.hasChildren(cf.getCategoryIndex(1)));
  CHECK(cf.resolveNexusID(5) == static_cast<unsigned>(cf.getCategoryIndex(1)));
  cf.saveCategories();
  CHECK(kit::read(g_dir + "/categories.dat") == "1|Alpha|0\n7|Child|1\n");
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("1|"));
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("|5\n"));

  // an empty categories.dat without a mapping file stays empty
  data("");
  cf.loadCategories();
  CHECK(cf.numCategories() == 1);

  // a mapping file but no categories
  data(nullptr, "1|Alpha Nexus|5\n");
  cf.loadCategories();
  CHECK(cf.numCategories() == 1);
  CHECK(cf.resolveNexusID(5) == 0);
  cf.saveCategories();
  CHECK(kit::read(g_dir + "/nexuscatmap.dat") == "-1|Alpha Nexus|5\n");
}

void localIDs(CategoryFactory& cf)
{
  data("1|Shared|0\n2|Other|0\n3|Shared|2\n", "");
  cf.loadCategories();
  CHECK(!cf.uniqueCategoryID("Shared").has_value());
  CHECK(cf.getCategoryID("Shared") == -1);
  CHECK(cf.uniqueCategoryID("Other") == 2);
  CHECK(cf.uniqueCategoryID("New category") == -1);
  CHECK(cf.uniqueCategoryID("None") == 0);

  // Two legacy entries sharing a number, a repeated identical row and a
  // later row with a lower ID. The first valid definition keeps its ID.
  data("\xEF\xBB\xBF" "39|Voice|101|0\r\n39|Tattoos|102|10\r\n"
       "39|Voice|103|0\n1|Animation|0\n10|Body|0\n0|Fake|0\n-2|Negative|0\n",
       "\xEF\xBB\xBF" "39|Speech|201\r\n2|Deleted|202\n1|Broken|-1\n");
  cf.loadCategories();
  CHECK(cf.numCategories() == 5);
  CHECK(cf.getCategoryIndex(0) == 0 && cf.getCategoryNameByID(0) == "None");
  CHECK(cf.getCategoryID("Voice") == 39 && cf.getCategoryID("Animation") == 1);
  CHECK(cf.getCategoryID("Tattoos") == 2 && cf.getParentID(cf.getCategoryIndex(2)) == 10);
  CHECK(!cf.categoryExists(-2) && cf.resolveNexusID(-1) == 0);
  CHECK(cf.isDescendantOf(2, 10) && cf.hasChildren(cf.getCategoryIndex(10)));
  cf.saveCategories();
  cf.loadCategories();
  CHECK(cf.numCategories() == 5);
  for (int id : {101, 103, 201}) {
    CHECK(cf.getCategoryID(cf.resolveNexusID(id)) == 39);
  }
  CHECK(cf.getCategoryID(cf.resolveNexusID(102)) == 2);
  CHECK(cf.resolveNexusID(202) == 0);

  // Reusing the first free number must not resurrect stale links or parents.
  data("1|Parent|0\n3|Orphan|2\n4|Self|4\n", "2|Missing|42\n");
  cf.loadCategories();
  CHECK(!cf.hasChildren(cf.getCategoryIndex(1)));
  CHECK(!cf.isDescendantOf(4, 4) && !cf.hasChildren(cf.getCategoryIndex(4)));
  CHECK(cf.addCategory("New", {}, 1) == 2);
  CHECK(cf.hasChildren(cf.getCategoryIndex(1)) && cf.isDescendantOf(2, 1));
  CHECK(!cf.isDescendantOf(3, 2) && !cf.hasChildren(cf.getCategoryIndex(2)));
  CHECK(cf.resolveNexusID(42) == 0);
  cf.loadCategories();
  CHECK(cf.getParentID(cf.getCategoryIndex(3)) == 0 && cf.resolveNexusID(42) == 0);
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("-1|Missing|42\n"));
}

void repairs(CategoryFactory& cf)
{
  // saved by an old version: the Nexus name cut to its first letter, the id the second
  // letter's code point ('l' is 108); the full category is also in the file
  data("5|Clothing||0\n"
       "6|Dog||0\n"
       "7|Eel||0\n",
       "5|C|108\n"
       "5|Clothing|400\n"
       "0|X|120\n"          // no local category
       "77|X|121\n"         // a local category that doesn't exist
       "5|Clo|122\n"        // a name of more than one letter
       "5|C|70000\n"        // an id that is no code point
       "5|C|-3\n"
       "5|C|32\n"           // the second letter is a space
       "6|D|111\n"          // 'o': Dog and Dogs, but only one is named like the category
       "6|Dog|401\n"
       "9|Dogs|403\n"
       "6|Dog|404\n"        // a second one: no way to tell them apart
       "7|E|101\n"          // 'e'
       "7|Eel|410\n"
       "7|Eel|411\n"
       "8|Eel|412\n");
  cf.loadCategories();
  CHECK(kit::logHas("Repaired"));
  const QByteArray saved = kit::read(g_dir + "/nexuscatmap.dat");
  CHECK(saved.contains("5|Clothing|400"));
  CHECK(!saved.contains("|108"));      // repaired away
  CHECK(saved.contains("|111"));       // two ways to match: left as it was
  CHECK(saved.contains("|101"));
  CHECK(saved.contains("|122"));
  CHECK(cf.resolveNexusID(400) == static_cast<unsigned>(cf.getCategoryIndex(5)));
  const QByteArray categories = kit::read(g_dir + "/categories.dat");
  CHECK(categories.contains("5|Clothing|0"));
  CHECK(!categories.contains("None"));
}

void refresh(CategoryFactory& cf)
{
  data("5|Clothing||0\n6|Dog||0\n",
       "5|C|108\n"
       "6|Dog|300\n"
       "5|Gone|999\n"
       "-1|Unmapped|998\n");
  cf.loadCategories();
  int saved = 0;
  const auto savedConn = QObject::connect(&cf, &CategoryFactory::categoriesSaved, [&] {
    ++saved;
  });

  // the answer names Clothing in full (the cut one is dropped), Dog under another id,
  // and a category that has no local one; "Gone" isn't in it but keeps its mapping
  cf.setNexusCategories({Nexus("Clothing", 400), Nexus("Dog", 301), Nexus("Fresh", 500)});
  CHECK(saved == 1);
  const QByteArray map = kit::read(g_dir + "/nexuscatmap.dat");
  CHECK(map.contains("5|Clothing|400"));
  CHECK(map.contains("6|Dog|301"));
  CHECK(map.contains("-1|Fresh|500"));
  CHECK(map.contains("5|Gone|999"));      // kept
  CHECK(!map.contains("|108"));           // repaired
  CHECK(!map.contains("Unmapped"));       // no local category, not in the answer
  // 300 was Dog's: the answer didn't list it, so it stays too
  CHECK(map.contains("6|Dog|300"));

  // an empty answer never erases what the user mapped
  cf.setNexusCategories({});
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("5|Clothing|400"));

  // an answer for a category the user already mapped keeps the mapping when the name
  // doesn't match any local one
  cf.setNexusCategories({Nexus("Something else", 400)});
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("5|Something else|400"));

  // a legacy entry whose second letter isn't one is left alone
  data("5|Clothing||0\n", "5|C|32\n");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("Clothing", 400)});

  // a new category takes the first free id and is saved
  data("1|One||0\n2|Two||0\n4|Four||0\n", "");
  cf.loadCategories();
  saved = 0;
  const int id = cf.addCategory("Three | with\r\nbreaks", {Nexus("N", 7)}, 1);
  CHECK(id == 3);
  CHECK(saved == 1);
  CHECK(cf.getCategoryNameByID(3) == "Three  with  breaks");
  CHECK(cf.getParentID(cf.getCategoryIndex(3)) == 1);
  CHECK(kit::read(g_dir + "/categories.dat").contains("3|Three  with  breaks|1"));
  CHECK(cf.resolveNexusID(7) == static_cast<unsigned>(cf.getCategoryIndex(3)));

  // asking to refresh from Nexus is a signal
  int refreshed = 0;
  QObject::connect(&cf, &CategoryFactory::nexusCategoryRefresh, [&](CategoriesDialog* d) {
    CHECK(d == nullptr);
    ++refreshed;
  });
  cf.refreshNexusCategories(nullptr);
  CHECK(refreshed == 1);
  QObject::disconnect(savedConn);
  QObject::disconnect(&cf, &CategoryFactory::nexusCategoryRefresh, nullptr, nullptr);
  cf.reset();
  CHECK(cf.numCategories() == 1);
}

void interfaceMappings(CategoryFactory& cf)
{
  const auto localID = [&](int id) { return cf.getCategoryID(cf.resolveNexusID(id)); };
  // Skyrim SE's User Interface, and a different numeric ID for the same
  // name. Neither value has any relationship to MO2's local category ID.
  data(oldTemplate);
  cf.loadCategories();
  CHECK(cf.resolveNexusID(42) == 0);
  cf.setNexusCategories({Nexus("User Interface", 42)});
  CHECK(localID(42) == 17);
  cf.loadCategories();
  CHECK(localID(42) == 17);
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("17|User Interface|42\n"));

  data("91| ui |0\n", "");
  cf.loadCategories();
  cf.setNexusCategories({Nexus(" USER INTERFACE ", 704)});
  CHECK(localID(704) == 91);

  // Exact names come first, and a valid manual choice takes precedence.
  const char* all = "17|UI|0\n78|User Interface|0\n91|HUD|0\n";
  data(all, "");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("User Interface", 42)});
  CHECK(localID(42) == 78);
  data(all, "91|User Interface|42\n");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("User Interface", 42)});
  cf.loadCategories();
  CHECK(localID(42) == 91);

  // Avoid guessing between namesakes on either side or taking a literal UI
  // category from the same game.
  data("47|UI|0\n62|ui|0\n", "");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("User Interface", 42)});
  CHECK(cf.resolveNexusID(42) == 0);
  data("47|UI|0\n", "");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("User Interface", 42), Nexus("User Interface", 43)});
  CHECK(cf.resolveNexusID(42) == 0 && cf.resolveNexusID(43) == 0);
  cf.setNexusCategories({Nexus("User Interface", 42), Nexus("UI", 43)});
  CHECK(cf.resolveNexusID(42) == 0 && localID(43) == 47);

  // A deliberately unlinked row stays unlinked through a save and reload.
  data("17|UI|0\n", "");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("User Interface", 42)}, false);
  cf.loadCategories();
  CHECK(cf.resolveNexusID(42) == 0);
}

void bugfixMappings(CategoryFactory& cf)
{
  const auto localID = [&](int id) { return cf.getCategoryID(cf.resolveNexusID(id)); };
  data(oldTemplate);
  cf.loadCategories();
  const auto count = cf.numCategories();
  CHECK(cf.setNexusCategories({Nexus("Bug Fixes", 815), Nexus("User Interface", 42)},
                              true, true));
  CHECK(cf.numCategories() == count && cf.getCategoryID("Bug Fixes") == -1);
  CHECK(localID(815) == 24 && localID(42) == 17);
  cf.loadCategories();
  CHECK(localID(815) == 24 && cf.isDescendantOf(14, 24));
  CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("24|Bug Fixes|815\n"));

  // Match by name, never by the local or remote number.
  data("91| bugFIXES |0\n", "");
  cf.loadCategories();
  CHECK(cf.setNexusCategories({Nexus(" BUG fixes ", 702), Nexus("Unrelated", 815)}));
  CHECK(localID(702) == 91 && localID(815) == 0);

  const char* all = "24|Bugfixes|0\n61|Bug Fixes|0\n74|Custom|0\n";
  data(all, "");
  cf.loadCategories();
  CHECK(cf.setNexusCategories({Nexus("Bug Fixes", 815)}));
  CHECK(localID(815) == 61);
  data(all, "74|Bug Fixes|815\n");
  cf.loadCategories();
  CHECK(cf.setNexusCategories({Nexus("Bug Fixes", 815)}, true, true));
  cf.loadCategories();
  CHECK(localID(815) == 74);

  // An ambiguous alias must not create yet another row on import.
  data("24|Bugfixes|0\n51|BUGFIXES|0\n", "");
  cf.loadCategories();
  CHECK(cf.setNexusCategories({Nexus("Bug Fixes", 815)}, true, true));
  CHECK(localID(815) == 0 && cf.numCategories() == 3);
  data("24|Bugfixes|0\n", "");
  cf.loadCategories();
  CHECK(cf.setNexusCategories({Nexus("Bug Fixes", 815), Nexus("Bug Fixes", 816)},
                              true, true));
  CHECK(localID(815) == 0 && localID(816) == 0 && cf.numCategories() == 2);
  CHECK(cf.setNexusCategories({Nexus("Bug Fixes", 815), Nexus("Bugfixes", 816)}));
  CHECK(localID(815) == 0 && localID(816) == 24);
}

void offlineGameCatalog(CategoryFactory& cf)
{
  data(nullptr);
  const auto localID = [&](int id) { return cf.getCategoryID(cf.resolveNexusID(id)); };
  std::set<QString> domains;
  for (const auto& game : NexusGameCategories::games) {
    const auto domain = QString::fromUtf8(game.domain);
    CHECK(domains.insert(domain).second);
    cf.loadCategories(domain);
    CHECK(game.count > 0 && cf.numCategories() == game.count + 1);
    std::set<int> ids;
    for (int i = 0; i < game.count; ++i) {
      const auto& row = game.entries[i];
      CHECK(row.id > 0 && (row.id < CategoryFactory::Checked ||
                           row.id > CategoryFactory::Tracked) &&
            ids.insert(row.id).second && localID(row.id) == row.id &&
            !QString::fromUtf8(row.name).trimmed().isEmpty() &&
            cf.getCategoryNameByID(row.id) == QString::fromUtf8(row.name));
    }
  }
  CHECK(!QFile::exists(g_dir + "/categories.dat"));
  CHECK(!QFile::exists(g_dir + "/nexuscatmap.dat"));
  for (const auto& domain : {"skyrimspecialedition", "SkyrimSE", "SkyrimVR"}) {
    cf.loadCategories(domain);
    CHECK(cf.numCategories() == 49);
    CHECK(localID(95) == 95 && cf.getCategoryID("Bug Fixes") == 95);
    CHECK(localID(42) == 42 && cf.getCategoryID("User Interface") == 42);
    CHECK(cf.getCategoryID("Overhauls") == 79);
    CHECK(cf.getCategoryID("UI") == -1 && cf.getCategoryID("Bugfixes") == -1);
    CHECK(cf.getCategoryID("Backpacks") == -1);
  }
  cf.loadCategories("Fallout4VR");
  CHECK(localID(37) == 37 && cf.getCategoryID("User Interface") == 37);
  cf.loadCategories("TTW");
  CHECK(localID(63) == 63 && cf.getCategoryID("User Interfaces") == 63);
  cf.loadCategories("unregistered-game");
  CHECK(cf.numCategories() == 1 && localID(42) == 0);

  // A customised list has priority, including deliberately empty files.
  data("95|My group|0\n", "95|Another category|13\n");
  cf.loadCategories("SkyrimSE");
  CHECK(cf.numCategories() == 2 && localID(95) == 0 && localID(13) == 95);
  CHECK(!cf.migrateBundledCategories({95}));
  data("", "");
  cf.loadCategories("SkyrimSE");
  CHECK(cf.numCategories() == 1);

  // 2.0.1 recorded -1 for unmatched names even on an untouched template.
  data(oldTemplate, "-1|Bug Fixes|95\n-1|User Interface|42\n-1|Overhauls|79\n");
  cf.loadCategories("SkyrimSE");
  CHECK(cf.migrateBundledCategories({42, 44}));
  CHECK(localID(95) == 24 && cf.getCategoryNameByID(24) == "Bug Fixes");
  CHECK(localID(42) == 17 && cf.getCategoryNameByID(17) == "User Interface");
  CHECK(cf.getCategoryNameByID(42) == "Backpacks" && cf.isDescendantOf(42, 5));
  CHECK(cf.isDescendantOf(44, 9));
  CHECK(!cf.categoryExists(50) || cf.getCategoryNameByID(50) != "Pip-Boy");
  for (int i = 0; i < 2; ++i) {
    cf.loadCategories("SkyrimSE");
    CHECK(!cf.migrateBundledCategories({42, 44}));
    CHECK(localID(95) == 24 && localID(42) == 17 && localID(79) == 48);
    CHECK(cf.getCategoryNameByID(42) == "Backpacks");
  }
  // The original MO2 and early Revamped builds wrote two rows numbered 39.
  // Their repaired list can use 56 or 57, with 59 already taken by the user.
  for (const int repaired : {56, 57}) {
    QByteArray original(oldTemplate);
    original.replace("59|Tattoos|10", "39|Tattoos|10");
    original += "59|My group|0\n";
    if (repaired == 57) {
      original += "56|Another group|0\n";
    }
    data(original.constData(), "-1|Bug Fixes|95\n");
    cf.loadCategories("SkyrimSE");
    CHECK(cf.getCategoryID("Tattoos") == repaired);
    CHECK(cf.migrateBundledCategories({39, 42}));
    CHECK(localID(95) == 24 && localID(42) == 17);
    CHECK(cf.getCategoryID("Voice") == 39 && cf.getCategoryID("Backpacks") == 42);
    CHECK(cf.getCategoryID("My group") == 59 && cf.getCategoryID("Tattoos") == -1);
    CHECK(repaired == 56 || cf.getCategoryID("Another group") == 56);
    cf.loadCategories("SkyrimSE");
    CHECK(!cf.migrateBundledCategories({39, 42}) && localID(95) == 24);
    CHECK(cf.getCategoryID("My group") == 59);
  }
  QByteArray customised(oldTemplate);
  customised.replace("59|Tattoos|10", "39|My row|10");
  data(customised.constData(), "");
  cf.loadCategories("SkyrimSE");
  CHECK(!cf.migrateBundledCategories({}) && cf.getCategoryID("My row") == 56);
}

void gameCatalog(CategoryFactory& cf)
{
  const auto localID = [&](int id) { return cf.getCategoryID(cf.resolveNexusID(id)); };
  const std::vector<Nexus> game{Nexus("Bug Fixes", 815), Nexus("User Interface", 42),
                                 Nexus("New for this game", 24), Nexus("Overhauls", 68)};
  data(nullptr);
  cf.loadCategories();
  int saved = 0;
  const auto conn = QObject::connect(&cf, &CategoryFactory::categoriesSaved,
                                     [&] { ++saved; });
  CHECK(!cf.syncNexusCategories({}, {}, true));
  CHECK(!cf.syncNexusCategories({Nexus("X", 1), Nexus("Y", 1)}, {}, true));
  CHECK(cf.numCategories() == 1 && saved == 0);
  CHECK(cf.syncNexusCategories(game, {}, true));
  CHECK(cf.numCategories() == 5 && saved == 1);
  for (const auto& entry : game) {
    CHECK(localID(entry.ID()) == entry.ID());
    CHECK(cf.getCategoryNameByID(entry.ID()) == entry.name());
  }
  CHECK(cf.getCategoryID("UI") == -1 && cf.getCategoryID("Bugfixes") == -1);
  cf.loadCategories();  // A later offline launch uses only the saved catalogue.
  CHECK(localID(815) == 815 && cf.getCategoryID("User Interface") == 42);
  CHECK(cf.syncNexusCategories(game, {}, true));
  CHECK(saved == 1 && cf.numCategories() == 5);
  CHECK(cf.syncNexusCategories({Nexus("Renamed on Nexus", 815)}, {}, true));
  CHECK(cf.getCategoryNameByID(815) == "Renamed on Nexus" && localID(815) == 815);
  CHECK(localID(24) == 24 && localID(42) == 42);
  CHECK(saved == 2 && cf.numCategories() == 5);
  QObject::disconnect(conn);

  // The old template is retired only when it is recognisable. Preserve
  // existing IDs, ancestors in use and additions underneath the template.
  data(oldTemplate);
  cf.loadCategories();
  const auto custom = cf.addCategory("My subcategory", {}, 5);
  CHECK(cf.syncNexusCategories(game, {44, 14}, true));
  CHECK(localID(815) == 24 && cf.getCategoryNameByID(24) == "Bug Fixes");
  CHECK(localID(42) == 17 && cf.getCategoryNameByID(17) == "User Interface");
  CHECK(localID(24) > 0 && localID(24) != 24);
  CHECK(cf.getCategoryNameByID(localID(24)) == "New for this game");
  CHECK(!cf.categoryExists(50) && !cf.categoryExists(54));
  CHECK(cf.isDescendantOf(44, 43) && cf.isDescendantOf(44, 9));
  CHECK(cf.isDescendantOf(14, 24) && cf.isDescendantOf(custom, 5));
  CHECK(cf.hasChildren(cf.getCategoryIndex(24)));
  cf.loadCategories();
  CHECK(cf.isDescendantOf(custom, 5) && cf.isDescendantOf(44, 9));
  CHECK(localID(815) == 24 && cf.getCategoryNameByID(24) == "Bug Fixes");
  CHECK(localID(68) == 48 && cf.isDescendantOf(48, 9));

  data("17|UI|0\n24|Bugfixes|0\n815|My catalogue|0\n99|Manual|815\n",
       "99|Bug Fixes|815\n-1|User Interface|42\n24|Another|333\n");
  cf.loadCategories();
  CHECK(cf.syncNexusCategories(game, {99}, true));
  CHECK(localID(815) == 99 && localID(42) == 0 && localID(333) == 24);
  CHECK(cf.getCategoryNameByID(815) == "My catalogue" && cf.isDescendantOf(99, 815));
  CHECK(cf.getCategoryNameByID(24) == "Bugfixes");
  CHECK(cf.syncNexusCategories(game, {99}, false));
  CHECK(localID(42) == 17 && cf.getCategoryNameByID(17) == "User Interface");
  CHECK(localID(815) == 99 && cf.getCategoryNameByID(99) == "Manual");
  CHECK(cf.syncNexusCategories({Nexus("Another name", 815)}, {99}, true));
  CHECK(cf.getCategoryNameByID(99) == "Manual" && localID(815) == 99);

  // Distinct IDs can share a name on Nexus. Never confuse them with a
  // local custom category, a special filter or an already occupied ID.
  data("24|Something else|0\n", "");
  cf.loadCategories();
  CHECK(cf.syncNexusCategories({Nexus("Twin", 24), Nexus("Twin", 2),
                                Nexus("Status", 10000), Nexus("One", 1)}, {3}, true));
  CHECK(localID(2) == 2 && localID(1) == 1);
  CHECK(localID(24) > 3 && localID(24) != 24 && localID(24) != localID(2));
  CHECK(localID(10000) > 3 && localID(10000) != 10000);
  CHECK(cf.getCategoryNameByID(24) == "Something else");
  CHECK(cf.numCategories() == 6);
  cf.loadCategories();
  CHECK(cf.getCategoryNameByID(localID(24)) == "Twin");
  CHECK(cf.getCategoryNameByID(localID(2)) == "Twin");
}

void importCategories(CategoryFactory& cf)
{
  const auto localID = [&](int id) { return cf.getCategoryID(cf.resolveNexusID(id)); };
  data("17|UI|0\n9|Gameplay|0\n48|Overhauls|9\n33|Custom|0\n"
       "56|Ambiguous|0\n57|ambiguous|0\n",
       "33|Old name|70\n33|Legacy|90\n");
  cf.loadCategories();
  const auto count = cf.numCategories();
  int saved = 0;
  const auto conn = QObject::connect(&cf, &CategoryFactory::categoriesSaved,
                                     [&] { ++saved; });
  cf.setNexusCategories({Nexus("User Interface", 42), Nexus("User Interface", 42),
                         Nexus("Overhauls", 70), Nexus("New entry", 81),
                         Nexus("New entry", 81), Nexus("Ambiguous", 82),
                         Nexus("Duplicated", 83), Nexus("Duplicated", 84),
                         Nexus("Unknown", 90), Nexus("Another", 90),
                         Nexus("Broken", 0), Nexus("   ", 99)},
                        true, true);
  QObject::disconnect(conn);
  CHECK(saved == 1);
  CHECK(cf.numCategories() == count + 1);
  CHECK(localID(42) == 17 && cf.getCategoryID("User Interface") == -1);
  CHECK(localID(70) == 33 && localID(90) == 33);
  CHECK(cf.getCategoryID("Overhauls") == 48 && cf.isDescendantOf(48, 9));
  CHECK(localID(81) == 1 && cf.getCategoryNameByID(1) == "New entry");
  CHECK(localID(82) == 0 && localID(83) == 0 && localID(84) == 0);
  CHECK(cf.getCategoryID("Duplicated") == -1 && cf.getCategoryID("Broken") == -1);
  cf.loadCategories();
  CHECK(cf.numCategories() == count + 1);
  CHECK(localID(42) == 17 && localID(70) == 33 && localID(81) == 1 && localID(90) == 33);
  CHECK(cf.isDescendantOf(48, 9) && cf.hasChildren(cf.getCategoryIndex(9)));
  cf.setNexusCategories({Nexus("New entry", 81)}, true, true);
  CHECK(cf.numCategories() == count + 1 && localID(42) == 17);
  const auto incoming = CategoryFactory::uniqueNexusCategories(
      {Nexus(" Ready ", 1), Nexus("READY", 1), Nexus("Other", 2),
       Nexus("Conflict", 2), Nexus("No id", -1), Nexus(" | ", 3)});
  CHECK(incoming.size() == 1 && incoming.front().name() == "Ready" &&
        incoming.front().ID() == 1);
  data("17|UI|0\n18|ui|0\n", "");
  cf.loadCategories();
  cf.setNexusCategories({Nexus("User Interface", 42)}, true, true);
  CHECK(cf.numCategories() == 3 && cf.resolveNexusID(42) == 0);
}

void cycles(CategoryFactory& cf)
{
  data("1|A||2\n2|B||1\n3|C||1\n", "");
  cf.loadCategories();
  // A and B form a cycle. The lowest ID becomes visible at the root.
  CHECK(!cf.isDescendantOf(1, 99));
  CHECK(kit::logHas("cycle in category"));
  CHECK(cf.isDescendantOf(3, 1));
  CHECK(!cf.isDescendantOf(1, 2) && cf.isDescendantOf(2, 1));
  CHECK(cf.getParentID(cf.getCategoryIndex(1)) == 0);
  CHECK(!cf.isDescendantOf(1, 1));

  // The first and smallest ID leads into the cycle, but is not part of it.
  data("1|Leaf|30\n30|Child|20\n20|Middle|10\n10|Root|30\n"
       "9|Gameplay|0\n48|Overhauls|9\n", "30|Child|150\n");
  cf.loadCategories();
  CHECK(cf.numCategories() == 7);
  CHECK(cf.getParentID(cf.getCategoryIndex(10)) == 0);
  CHECK(cf.getParentID(cf.getCategoryIndex(1)) == 30);
  CHECK(cf.isDescendantOf(1, 10) && cf.isDescendantOf(30, 20));
  CHECK(cf.hasChildren(cf.getCategoryIndex(10)) && cf.hasChildren(cf.getCategoryIndex(30)));
  CHECK(cf.isDescendantOf(48, 9));
  cf.saveCategories();
  cf.loadCategories();
  CHECK(cf.getParentID(cf.getCategoryIndex(10)) == 0 && cf.isDescendantOf(1, 10));
  CHECK(cf.getCategoryID(cf.resolveNexusID(150)) == 30);
  CHECK(cf.isDescendantOf(48, 9));

  // A long custom hierarchy must not need a stack frame per ancestor.
  QByteArray hierarchy;
  for (int i = 1; i <= 4096; ++i) {
    hierarchy += QByteArray::number(i) + "|Node|" + QByteArray::number(i - 1) + "\n";
  }
  data(hierarchy.constData(), "");
  cf.loadCategories();
  CHECK(cf.isDescendantOf(4096, 1));
  CHECK(!cf.isDescendantOf(4096, 4097));
}

void gameRoots()
{
  using C = CategoryFactory;
  const QStringList games = {"Skyrim Special Edition", "Fallout 4"};
  CHECK(C::isNexusGameRootCategory("Anything", 0, games));
  CHECK(C::isNexusGameRootCategory("Anything", -5, games));
  CHECK(C::isNexusGameRootCategory("!!!", 5, games));  // nothing left once punctuation goes
  CHECK(C::isNexusGameRootCategory("skyrim special edition", 5, games));
  CHECK(C::isNexusGameRootCategory("FALLOUT-4", 5, games));
  CHECK(!C::isNexusGameRootCategory("Armour", 5, games));
  CHECK(!C::isNexusGameRootCategory("Armour", 5, {}));
  CHECK(!C::isNexusGameRootCategory("Armour", 5, {"", "!!"}));  // names that normalise to nothing
}

// categories.dat or the mapping file opens and can't be read (another program holds
// part of it), or can't be opened at all: loading comes back, and nothing is saved
// over a file that wasn't read until it is loaded again
void unreadable(CategoryFactory& cf, kit::DialogCloser& closer, const int& saved)
{
  const char* cats = "1|One||0\n2|Two||1\n";
  const char* map  = "1|Nexus One|5\n";
  for (const QString name : {QStringLiteral("categories.dat"), QStringLiteral("nexuscatmap.dat"),
                             QStringLiteral("categories.dat (no sharing)")}) {
    data(cats, map);
    const bool noShare = name.contains("no sharing");
    const QString path = g_dir + "/" + name.section(' ', 0, 0);
    const int savedBefore = saved;
    {
      faultseam::HangGuard guard("loading categories that can't be read");
      std::unique_ptr<faultseam::LockedBytes> held;
      HANDLE whole = INVALID_HANDLE_VALUE;
      if (noShare) {
        whole = ::CreateFileW(QDir::toNativeSeparators(path).toStdWString().c_str(),
                              GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(whole != INVALID_HANDLE_VALUE);
      } else {
        held = std::make_unique<faultseam::LockedBytes>(path.toStdWString());
        CHECK(held->locked());
      }
      cf.loadCategories();
      CHECK(!cf.categoriesReadable());
      if (name == "nexuscatmap.dat") {
        CHECK(cf.getCategoryNameByID(2) == "Two");  // what could be read is there
      } else {
        CHECK(cf.numCategories() == 1);  // no unrelated defaults on a read error
      }
      CHECK(kit::logHas("can't be read"));
      const int closed = closer.closed;
      CHECK(cf.addCategory("Three", {}, 0) == -1);
      CHECK(cf.getCategoryID("Three") == -1);
      CHECK(closer.closed == closed + 1);
      CHECK(closer.texts.back().contains("can't be read"));
      const auto count = cf.numCategories();
      CHECK(!cf.setNexusCategories({Nexus("Unsaved", 100)}, true, true));
      CHECK(cf.numCategories() == count && cf.resolveNexusID(100) == 0);
      CHECK(closer.closed == closed + 1);
      if (whole != INVALID_HANDLE_VALUE) {
        ::CloseHandle(whole);
      }
    }
    // free again, but what was read is still a part: a save is still refused, and not
    // said again at every change
    const int told = closer.closed;
    CHECK(!cf.saveCategories());
    CHECK(cf.addCategory("Four", {}, 0) == -1);
    CHECK(cf.getCategoryID("Four") == -1);
    CHECK(closer.closed == told);
    CHECK(saved == savedBefore);
    CHECK(kit::read(g_dir + "/categories.dat") == cats);
    CHECK(kit::read(g_dir + "/nexuscatmap.dat") == map);
    // read again: saved as usual
    cf.loadCategories();
    CHECK(cf.categoriesReadable());
    CHECK(cf.addCategory("Three", {}, 0) == 3);
    CHECK(saved == savedBefore + 1);
    CHECK(kit::read(g_dir + "/categories.dat").contains("|Three|"));
    CHECK(kit::read(g_dir + "/categories.dat").contains("2|Two|1"));
    CHECK(kit::read(g_dir + "/nexuscatmap.dat").contains("|5\n"));
  }
}

// the temporary folder's drive fills up while many categories or mappings are written:
// said, both files stay as they were and nothing is announced
void fullDisk(CategoryFactory& cf, kit::DialogCloser& closer, const int& saved)
{
  QByteArray many = "", map = "";
  for (int i = 1; i <= 900; ++i) {
    const QByteArray n = QByteArray::number(i);
    many += n + "|A category with a long enough name " + n + "||0\n";
    map += n + "|A Nexus category " + n + "|" + QByteArray::number(1000 + i) + "\n";
  }
  const QString temp = g_dir + "/full-temp";
  QDir().mkpath(temp);
  for (const bool mappings : {false, true}) {
    if (mappings) {
      data("1|One|0\n", map.constData());  // written back as it is
    } else {
      data(many.constData(), "");
    }
    cf.loadCategories();
    const QByteArray cats = kit::read(g_dir + "/categories.dat");
    const QByteArray maps = kit::read(g_dir + "/nexuscatmap.dat");
    const int closed      = closer.closed;
    const int savedBefore = saved;
    const QByteArray tmp = qgetenv("TMP"), tempVar = qgetenv("TEMP");
    qputenv("TMP", QDir::toNativeSeparators(temp).toLocal8Bit());
    qputenv("TEMP", QDir::toNativeSeparators(temp).toLocal8Bit());
    {
      // the small file written in one go fits; the long one doesn't
      faultseam::FailWrites full(L"Qt6Core.dll", L"full-temp", ERROR_DISK_FULL, 4096);
      CHECK(!cf.saveCategories());
      CHECK(full.failed() > 0);
    }
    qputenv("TMP", tmp);
    qputenv("TEMP", tempVar);
    CHECK(closer.closed == closed + 1);
    CHECK(closer.texts.back().contains(mappings ? "nexus category mappings" : "custom categories"));
    CHECK(saved == savedBefore);
    CHECK(kit::read(g_dir + "/categories.dat") == cats);
    CHECK(kit::read(g_dir + "/nexuscatmap.dat") == maps);
  }

  // a few categories, the temporary folder's drive full: they never reach the disk, and
  // the file isn't replaced by an empty one (SafeWriteFile)
  data("1|One|0\n2|Two|1\n", "1|Nexus One|5\n");
  cf.loadCategories();
  const int closed      = closer.closed;
  const QByteArray tmp = qgetenv("TMP"), tempVar = qgetenv("TEMP");
  qputenv("TMP", QDir::toNativeSeparators(temp).toLocal8Bit());
  qputenv("TEMP", QDir::toNativeSeparators(temp).toLocal8Bit());
  {
    faultseam::FailWrites full(L"Qt6Core.dll", L"full-temp");
    CHECK(!cf.saveCategories());
    CHECK(full.failed() > 0);
  }
  qputenv("TMP", tmp);
  qputenv("TEMP", tempVar);
  CHECK(closer.closed == closed + 1);
  CHECK(kit::read(g_dir + "/categories.dat") == "1|One|0\n2|Two|1\n");
  CHECK(kit::read(g_dir + "/nexuscatmap.dat") == "1|Nexus One|5\n");
}

// A Nexus refresh must not expose new local IDs while the previous mappings
// remain on disk. Retrying after the lock is released needs no reload.
void blockedImport(CategoryFactory& cf, kit::DialogCloser& closer)
{
  data("9|Gameplay|0\n48|Overhauls|9\n17|UI|0\n", "48|Custom|65\n");
  cf.loadCategories();
  const auto originalList = kit::read(g_dir + "/categories.dat");
  const auto originalMap = kit::read(g_dir + "/nexuscatmap.dat");
  const auto count = cf.numCategories();
  const auto localID = [&](int id) { return cf.getCategoryID(cf.resolveNexusID(id)); };
  const std::vector<Nexus> incoming{
      Nexus("User Interface", 42), Nexus("New entry", 81), Nexus("Renamed", 65)};
  int saved = 0;
  const auto conn = QObject::connect(&cf, &CategoryFactory::categoriesSaved, [&] {
    ++saved;
    CHECK(localID(42) == 17 && localID(81) == 1 && localID(65) == 48);
    CHECK(cf.getCategoryID("New entry") == 1);
  });
  const int closed = closer.closed;
  HANDLE held = ::CreateFileW(
      QDir::toNativeSeparators(g_dir + "/nexuscatmap.dat").toStdWString().c_str(),
      GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
      nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  CHECK(!cf.syncNexusCategories(incoming, {48}, true));
  CHECK(closer.closed == closed && saved == 0);
  CHECK(cf.getCategoryNameByID(17) == "UI" && cf.isDescendantOf(48, 9));
  CHECK(!cf.setNexusCategories(incoming, true, true));
  ::CloseHandle(held);
  CHECK(closer.closed == closed + 1 && saved == 0);
  CHECK(cf.categoriesReadable() && cf.numCategories() == count);
  CHECK(cf.getCategoryID("New entry") == -1 && !cf.categoryExists(1));
  CHECK(localID(42) == 0 && localID(81) == 0 && localID(65) == 48);
  CHECK(cf.isDescendantOf(48, 9) && cf.hasChildren(cf.getCategoryIndex(9)));
  CHECK(kit::read(g_dir + "/categories.dat") == originalList);
  CHECK(kit::read(g_dir + "/nexuscatmap.dat") == originalMap);

  CHECK(cf.setNexusCategories(incoming, true, true));
  QObject::disconnect(conn);
  CHECK(saved == 1 && cf.numCategories() == count + 1);
  cf.loadCategories();
  CHECK(localID(42) == 17 && localID(81) == 1 && localID(65) == 48);
  CHECK(cf.isDescendantOf(48, 9) && cf.getCategoryID("New entry") == 1);
}

}  // namespace

#include <windows.h>

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QApplication app(argc, argv);
  kit::captureLog("categories_test");
  kit::DialogCloser closer;

  g_dir = kit::scratch("categories");
  app.setProperty("dataPath", g_dir);
  CHECK(CategoryFactory::categoriesFilePath() == g_dir + "/categories.dat");
  CHECK(CategoryFactory::nexusMappingFilePath() == g_dir + "/nexuscatmap.dat");

  CategoryFactory& cf = CategoryFactory::instance();
  CHECK(&CategoryFactory::instance() == &cf);
  defaults(cf);
  loadFiles(cf);
  localIDs(cf);
  repairs(cf);
  refresh(cf);
  interfaceMappings(cf);
  bugfixMappings(cf);
  offlineGameCatalog(cf);
  gameCatalog(cf);
  importCategories(cf);
  cycles(cf);
  gameRoots();
  blockedImport(cf, closer);

  // saving when the temporary file can't be made: a box says so and nothing is announced
  int saved = 0;
  QObject::connect(&cf, &CategoryFactory::categoriesSaved, [&] {
    ++saved;
  });
  data("1|One||0\n", "");
  cf.loadCategories();
  const QByteArray oldTmp  = qgetenv("TMP");
  const QByteArray oldTemp = qgetenv("TEMP");
  qputenv("TMP", "Q:\\no\\such\\temp");
  qputenv("TEMP", "Q:\\no\\such\\temp");
  CHECK(!cf.saveCategories());
  qputenv("TMP", oldTmp);
  qputenv("TEMP", oldTemp);
  CHECK(closer.closed >= 1);
  CHECK(saved == 0);
  CHECK(cf.saveCategories());
  CHECK(saved == 1);

  // the mappings can't be replaced (another program holds the file and doesn't let it
  // go): both files keep their previous bytes and nothing is announced
  data("1|One||0\n", "1|Nexus One|5\n");
  cf.loadCategories();
  const QByteArray oldCategories = kit::read(g_dir + "/categories.dat");
  const QByteArray oldMap = kit::read(g_dir + "/nexuscatmap.dat");
  const int closed        = closer.closed;
  HANDLE held             = ::CreateFileW(
      QDir::toNativeSeparators(g_dir + "/nexuscatmap.dat").toStdWString().c_str(),
      GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
      nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  CHECK(cf.addCategory("Two", {Nexus("Second", 88)}, 1) == -1);
  ::CloseHandle(held);
  CHECK(closer.closed == closed + 1);
  CHECK(closer.texts.back().contains("nexus category mappings"));
  CHECK(saved == 1);
  CHECK(kit::read(g_dir + "/nexuscatmap.dat") == oldMap);
  CHECK(kit::read(g_dir + "/categories.dat") == oldCategories);
  CHECK(cf.numCategories() == 2 && cf.getCategoryID("Two") == -1);
  CHECK(!cf.categoryExists(2) && !cf.hasChildren(cf.getCategoryIndex(1)));
  CHECK(cf.resolveNexusID(88) == 0);
  CHECK(cf.addCategory("Two", {Nexus("Second", 88)}, 1) == 2);
  CHECK(saved == 2);
  CHECK(cf.hasChildren(cf.getCategoryIndex(1)));
  CHECK(cf.getCategoryID(cf.resolveNexusID(88)) == 2);
  CHECK(kit::read(g_dir + "/categories.dat").contains("|Two|"));
  CHECK(kit::read(g_dir + "/nexuscatmap.dat") == oldMap + "2|Second|88\n");

  // There was no local file to restore on this failed first save.
  data(nullptr, "1|Nexus One|5\n");
  cf.loadCategories();
  held = ::CreateFileW(
      QDir::toNativeSeparators(g_dir + "/nexuscatmap.dat").toStdWString().c_str(),
      GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
      nullptr);
  CHECK(held != INVALID_HANDLE_VALUE);
  CHECK(!cf.saveCategories());
  ::CloseHandle(held);
  CHECK(saved == 2);
  CHECK(!QFile::exists(g_dir + "/categories.dat"));
  CHECK(kit::read(g_dir + "/nexuscatmap.dat") == oldMap);

  unreadable(cf, closer, saved);
  fullDisk(cf, closer, saved);

  return kit::finish("categories_test");
}
