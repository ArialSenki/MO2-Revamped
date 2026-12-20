/*
Userspace Virtual Filesystem

Copyright (C) 2015 Sebastian Herbord. All rights reserved.

This file is part of usvfs.

usvfs is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

usvfs is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with usvfs. If not, see <http://www.gnu.org/licenses/>.
*/
#include "hookcallcontext.h"
#include "hookcontext.h"
#include <logging.h>

#include <climits>
#include <cstdint>

namespace usvfs
{

// the hook groups active on each thread, the bits of a Win32 TLS slot's value. They
// were Boost thread data: at a thread's exit, Boost freed it with a CloseHandle that
// went through the hooked NtClose, which made it again, with an event nothing ever
// closed (a handle per exited thread, usvfs issue 100). Nothing is allocated now
class HookStack
{
public:
  // false if the group or ALL_GROUPS already is active on the thread (or no TLS slot
  // was left: then no hook becomes active)
  static bool setGroup(MutExHookGroup group)
  {
    if (s_Slot == TLS_OUT_OF_INDEXES) {
      return false;  // cov-exclude: every TLS slot of the process taken
    }
    const uintptr_t groups = activeGroups();
    if ((groups & (bitOf(group) | bitOf(MutExHookGroup::ALL_GROUPS))) != 0) {
      return false;
    }
    ::TlsSetValue(s_Slot, reinterpret_cast<LPVOID>(groups | bitOf(group)));
    return true;
  }

  static bool isSet(MutExHookGroup group) { return (activeGroups() & bitOf(group)) != 0; }

  static void unsetGroup(MutExHookGroup group)
  {
    ::TlsSetValue(s_Slot, reinterpret_cast<LPVOID>(activeGroups() & ~bitOf(group)));
  }

private:
  static_assert(static_cast<size_t>(MutExHookGroup::LAST) < sizeof(uintptr_t) * CHAR_BIT,
                "the hook groups must fit in the value of a TLS slot");

  static uintptr_t bitOf(MutExHookGroup group)
  {
    return uintptr_t{1} << static_cast<int>(group);
  }

  static uintptr_t activeGroups()
  {
    if (s_Slot == TLS_OUT_OF_INDEXES) {
      return 0;  // cov-exclude: every TLS slot of the process taken
    }
    PreserveGetLastError tlsGetValueClearsLastError;
    return reinterpret_cast<uintptr_t>(::TlsGetValue(s_Slot));
  }

  static const DWORD s_Slot;
};

const DWORD HookStack::s_Slot = ::TlsAlloc();

HookCallContext::HookCallContext() : m_Active(true), m_Group(MutExHookGroup::NO_GROUP)
{
  updateLastError();
}

HookCallContext::HookCallContext(MutExHookGroup group)
    : m_Active(HookStack::setGroup(group)), m_Group(group)
{
  updateLastError();
}

HookCallContext::~HookCallContext()
{
  if (m_Active && (m_Group != MutExHookGroup::NO_GROUP)) {
    HookStack::unsetGroup(m_Group);
  }
  SetLastError(m_LastError);
}

void HookCallContext::restoreLastError()
{
  SetLastError(m_LastError);
}

void HookCallContext::updateLastError(DWORD lastError)
{
  m_LastError = lastError;
}

bool HookCallContext::active() const
{
  return m_Active;
}

bool HookCallContext::isGroupActive(MutExHookGroup group)
{
  return HookStack::isSet(group);
}

FunctionGroupLock::FunctionGroupLock(MutExHookGroup group) : m_Group(group)
{
  m_Active = HookStack::setGroup(m_Group);
}

FunctionGroupLock::~FunctionGroupLock()
{
  if (m_Active) {
    HookStack::unsetGroup(m_Group);
  }
}

}  // namespace usvfs
