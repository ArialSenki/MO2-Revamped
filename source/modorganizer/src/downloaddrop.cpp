#include "downloaddrop.h"

namespace DownloadDrop
{

bool accepts(const Group& group, const QStringList& files, const FileLookup& categoryOf,
             const FileLookup& originOf)
{
  if (files.isEmpty()) {
    return false;
  }

  // into a category: when it changes something for any of them
  if (group.category) {
    if (group.name.isEmpty()) {
      return false;
    }
    for (const QString& file : files) {
      if (categoryOf(file) != group.name) {
        return true;
      }
    }
    return false;
  }

  // out of their categories, only back to the group each of them comes from
  bool any = false;
  for (const QString& file : files) {
    if (categoryOf(file).isEmpty()) {
      continue;  // already there; nothing to move
    }
    if (originOf(file) != group.key) {
      return false;
    }
    any = true;
  }
  return any;
}

QString destination(const Group& group)
{
  return group.category ? group.name : QString();
}

void Gesture::press(const QPoint& pos, bool onDownload)
{
  m_press  = pos;
  m_armed  = onDownload;
  m_active = false;
}

Gesture::Step Gesture::move(const QPoint& pos, bool buttonHeld, const QRect& list,
                            int startDistance)
{
  if (!buttonHeld) {
    // the release went elsewhere (a menu, another window)
    reset();
    return Step::None;
  }
  if (!m_armed) {
    return Step::None;
  }
  if (!m_active) {
    if ((pos - m_press).manhattanLength() < startDistance) {
      return Step::None;
    }
    if (!list.contains(pos)) {
      reset();
      return Step::LeftList;
    }
    m_active = true;
    return Step::Started;
  }
  if (!list.contains(pos)) {
    reset();
    return Step::LeftList;
  }
  return Step::Moving;
}

void Gesture::reset()
{
  m_armed  = false;
  m_active = false;
}

}  // namespace DownloadDrop
