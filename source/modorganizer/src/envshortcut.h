#ifndef ENV_SHORTCUT_H
#define ENV_SHORTCUT_H

#include <QString>
#include <QStringList>

#include <functional>

class Executable;
class Instance;

namespace env
{

// an application shortcut that can be either on the desktop or the start menu
//
class Shortcut
{
public:
  // location of a shortcut
  //
  enum Locations
  {
    None = 0,

    // on the desktop
    Desktop,

    // in the start menu
    StartMenu
  };

  // empty shortcut
  //
  Shortcut();

  // shortcut from an executable
  //
  explicit Shortcut(const Executable& exe);

  // sets the name of the shortcut, shown on icons and start menu entries
  //
  Shortcut& name(const QString& s);

  // the program to start
  //
  Shortcut& target(const QString& s);

  // arguments to pass
  //
  Shortcut& arguments(const QString& s);

  // shows in the status bar of explorer, for example
  //
  Shortcut& description(const QString& s);

  // path to a binary that contains the icon and its index
  //
  Shortcut& icon(const QString& s, int index = 0);

  // "start in" option for this shortcut
  //
  Shortcut& workingDirectory(const QString& s);

  // returns whether this shortcut already exists at the given location; this
  // does not check whether the shortcut parameters are different, it merely if
  // the .lnk file exists
  //
  bool exists(Locations loc) const;

  // calls remove() if exists(), or add()
  //
  bool toggle(Locations loc);

  // adds the shortcut to the given location
  //
  bool add(Locations loc);

  // removes the shortcut from the given location
  //
  bool remove(Locations loc);

private:
  QString m_name;
  // MO2 Revamped: "<title> (<instance>)", used where another instance's
  // shortcut already has the plain name; and what marks this instance's links
  QString m_otherName;
  QString m_ours;
  QString m_target;
  QString m_arguments;
  QString m_description;
  QString m_icon;
  int m_iconIndex;
  QString m_workingDirectory;

  // returns the path where the shortcut file should be saved
  //
  QString shortcutPath(Locations loc) const;

  // returns the directory where the shortcut file should be saved
  //
  QString shortcutDirectory(Locations loc) const;

  // returns the filename of the shortcut file that should be used when saving
  //
  QString shortcutFilename() const;
};

// returns a string representation of the given location
//
QString toString(Shortcut::Locations loc);

// MO2 Revamped: what gives the Desktop and Start menu folders instead of Windows;
// only the tests set them, so no real shortcut is touched (empty ones restore
// Windows')
void setShortcutFolders(std::function<QString()> desktop,
                        std::function<QString()> startMenu);

// a shortcut that starts Mod Organizer with the given instance; the portable
// instance in the Mod Organizer folder opens without arguments
//
Shortcut instanceShortcut(const Instance& i);

// MO2 Revamped: what renameProfileInShortcuts() found, as .lnk paths
//
struct ProfileShortcuts
{
  // now open the new name
  QStringList updated;

  // this instance's, but the file couldn't be saved
  QStringList failed;

  // name the profile but no instance, so they may belong to another one; left
  // as they are
  QStringList unsure;
};

// MO2 Revamped: after a profile of `i` was renamed, the shortcuts on the desktop
// and in the Start menu that start Mod Organizer with -p "<oldName>" for this
// instance are changed to the new name
//
ProfileShortcuts renameProfileInShortcuts(const Instance& i, const QString& oldName,
                                          const QString& newName);

}  // namespace env

#endif  // ENV_SHORTCUT_H
