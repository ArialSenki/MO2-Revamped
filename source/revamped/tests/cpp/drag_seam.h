// MO2 Revamped: a drag that is "going on" without the mouse (not shipped). A drop's
// source is only known while Qt runs a drag, whose loop needs a mouse button held down;
// while a DragFrom lives, Qt takes one from `source` to be running, so a test can hand
// a widget the drop event it would get. Needs Qt Gui's private headers.
#pragma once

#include "organizer/reachprivate.h"

#include <QDrag>
#include <private/qdnd_p.h>

// at global scope: Reach defines the friend there (reachprivate.h)
struct DragCurrent
{
  using type = QPointer<QDrag> QDragManager::*;
  friend type reach(DragCurrent);
};
template struct Reach<DragCurrent, &QDragManager::m_object>;

namespace dragseam
{
class DragFrom
{
public:
  explicit DragFrom(QObject* source) : m_drag(new QDrag(source))
  {
    QDragManager::self()->*reach(DragCurrent{}) = m_drag;
  }

  ~DragFrom()
  {
    QDragManager::self()->*reach(DragCurrent{}) = nullptr;
    delete m_drag;
  }

  DragFrom(const DragFrom&)            = delete;
  DragFrom& operator=(const DragFrom&) = delete;

private:
  QDrag* m_drag;
};
}  // namespace dragseam
