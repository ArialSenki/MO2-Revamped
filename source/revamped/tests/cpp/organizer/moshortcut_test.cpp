// MO2 Revamped: tests for the moshortcut:// links (moshortcut.cpp, not shipped): which
// parts a link has, the names shown, matching an instance, and writing it back.
// Build and run: run.ps1 in this folder.
#include "testkit.h"

#include "moshortcut.h"

#include <QCoreApplication>

// moshortcut.cpp asks an Instance for its identifier; the real one (instancemanager.cpp)
// reads the instance manager, which this test doesn't link, so a plain one stands in:
// the identifier of an instance is the name of its folder
Instance::Instance(QString dir, bool portable, QString profileName)
    : m_dir(std::move(dir)), m_portable(portable), m_plugin(nullptr),
      m_profile(std::move(profileName))
{}

QString Instance::instanceIdentifier() const
{
  return QDir(m_dir).dirName();
}

int main(int argc, char** argv)
{
  kit::redirect(argc, argv);
  QCoreApplication app(argc, argv);

  // nothing given: not a shortcut
  MOShortcut none;
  CHECK(!none.isValid());
  CHECK(!none.hasInstance());
  CHECK(!none.hasExecutable());
  CHECK(none.instanceName().isEmpty());
  CHECK(none.executableName().isEmpty());
  CHECK(none.toString() == "moshortcut://");
  MOShortcut notALink("https://example.com");
  CHECK(!notALink.isValid());
  CHECK(!notALink.hasExecutable());

  // an instance and an executable
  MOShortcut both("moshortcut://Skyrim:SKSE");
  CHECK(both.isValid());
  CHECK(both.hasInstance());
  CHECK(both.hasExecutable());
  CHECK(both.instanceName() == "Skyrim");
  CHECK(both.instanceDisplayName() == "Skyrim");
  CHECK(both.executableName() == "SKSE");
  CHECK(both.toString() == "moshortcut://Skyrim:SKSE");

  // only an executable
  MOShortcut exeOnly("moshortcut://SKSE");
  CHECK(exeOnly.isValid());
  CHECK(!exeOnly.hasInstance());
  CHECK(exeOnly.hasExecutable());
  CHECK(exeOnly.executableName() == "SKSE");
  CHECK(exeOnly.toString() == "moshortcut://SKSE");

  // nothing after the scheme
  MOShortcut empty("moshortcut://");
  CHECK(empty.isValid());
  CHECK(!empty.hasInstance());
  CHECK(!empty.hasExecutable());

  // an instance with no executable
  MOShortcut instanceOnly("moshortcut://Skyrim:");
  CHECK(instanceOnly.isValid());
  CHECK(instanceOnly.hasInstance());
  CHECK(!instanceOnly.hasExecutable());

  // the portable instance has an empty name; a named portable one says so
  MOShortcut portable("moshortcut://:SKSE");
  CHECK(portable.hasInstance());
  CHECK(portable.instanceName().isEmpty());
  CHECK(portable.instanceDisplayName() == "Portable");
  CHECK(portable.toString() == "moshortcut://:SKSE");
  MOShortcut namedPortable("moshortcut://portable/Fallout:Launch");
  CHECK(namedPortable.instanceDisplayName() == "Portable - Fallout");
  CHECK(namedPortable.executableName() == "Launch");

  // matching an instance
  const Instance skyrim("C:/Instances/Skyrim", false);
  const Instance fallout("C:/Instances/Fallout", false);
  CHECK(both.isForInstance(skyrim));
  CHECK(!both.isForInstance(fallout));
  CHECK(exeOnly.isForInstance(fallout));  // no instance given: the current one will do
  CHECK(exeOnly.isForInstance(skyrim));

  return kit::finish("moshortcut_test");
}
