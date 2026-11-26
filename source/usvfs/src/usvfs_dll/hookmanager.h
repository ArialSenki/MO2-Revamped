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
#pragma once

#include "hookcontext.h"
#include <hooklib.h>
#include <usvfsparameters.h>

namespace usvfs
{

class HookManager
{
public:
  HookManager(const usvfsParameters& params, HMODULE module);
  ~HookManager();

  HookManager(const HookManager& reference) = delete;

  HookManager& operator=(const HookManager& reference) = delete;

  static HookManager& instance();

  HookContext* context() { return &m_Context; }

  ///
  /// \brief remove every hook while the process ends, once no other thread is left
  /// (DLL_PROCESS_DETACH at process exit); the context is not touched
  ///
  void removeHooksAtProcessEnd() { removeHooks(); }

private:
  void installHook(HMODULE module1, HMODULE module2, const std::string& functionName,
                   LPVOID hook, LPVOID* fillFuncAddr);
  void initHooks();
  void removeHooks();

private:
  static HookManager* s_Instance;

  std::map<std::string, HookLib::HOOKHANDLE> m_Hooks;

  HookContext m_Context;
};

}  // namespace usvfs
