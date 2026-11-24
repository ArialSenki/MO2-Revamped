#ifndef MODORGANIZER_DOWNLOADDROP_H
#define MODORGANIZER_DOWNLOADDROP_H

#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>

#include <functional>

// MO2 Revamped: where downloads dragged inside the downloads list go, kept
// apart from the view so it can be tested without widgets
namespace DownloadDrop
{

// the group a drop is over: a category of the user's, or one of the automatic
// groups (a collection or list, Nexus Mods, other sites)
struct Group
{
  bool category = false;
  QString name;  // a category's name
  QString key;   // an automatic group's key ("nexus", "other", "list:<name>")
};

using FileLookup = std::function<QString(const QString& file)>;

// whether those downloads, dropped on that group, go there: a category takes
// them when any isn't in it yet; an automatic group only takes back those that
// come from it (out of their category), the same as "Back to where it came
// from" in the menu. Dropped on another automatic group they would land
// somewhere else than where they were dropped, so that is refused.
//   categoryOf: the category a download is in, empty when none
//   originOf:   the key of the automatic group a download comes from
bool accepts(const Group& group, const QStringList& files, const FileLookup& categoryOf,
             const FileLookup& originOf);

// the category the downloads are set to: the group's own for a category;
// empty (out of their category, back to where they came from) for the rest
QString destination(const Group& group);

// the mouse gesture of a drag that stays inside the list: it moves downloads
// between groups by itself, without a system drag (Windows' drag needs a real
// held button to keep going, and in-list drops got lost on the way). Only
// when it leaves the list does it hand over to a system drag, which the mod
// list installs from.
class Gesture
{
public:
  enum class Step
  {
    None,      // nothing to do: not a drag (yet)
    Started,   // the drag begins inside the list
    Moving,    // still inside the list, over another place
    LeftList,  // left the list: the caller starts a system drag instead
  };

  // a press of the left button; only one on a download can start a drag
  void press(const QPoint& pos, bool onDownload);

  // a mouse move; list is the area the in-list drag stays in
  Step move(const QPoint& pos, bool buttonHeld, const QRect& list, int startDistance);

  // a press that may still turn into a drag, or a drag that runs
  bool armed() const { return m_armed; }
  bool active() const { return m_active; }

  void reset();

private:
  QPoint m_press;
  bool m_armed  = false;
  bool m_active = false;
};

}  // namespace DownloadDrop

#endif  // MODORGANIZER_DOWNLOADDROP_H
