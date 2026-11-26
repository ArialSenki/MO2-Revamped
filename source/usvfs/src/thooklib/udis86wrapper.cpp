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
#include "udis86wrapper.h"
#include "pch.h"
#include <boost/predef.h>
#include <shmlogger.h>
#include <stdexcept>

namespace HookLib
{

UDis86Wrapper::UDis86Wrapper()
{
  ud_init(&m_Obj);
  ud_set_syntax(&m_Obj, UD_SYN_INTEL);
#if BOOST_ARCH_X86_64
  ud_set_mode(&m_Obj, 64);
#else
  ud_set_mode(&m_Obj, 32);
#endif
}

void UDis86Wrapper::setInputBuffer(const uint8_t* buffer, size_t size)
{
  m_Buffer = buffer;
  ud_set_input_buffer(&m_Obj, buffer, size);
  ud_set_pc(&m_Obj, reinterpret_cast<uint64_t>(m_Buffer));
}

ud_t& UDis86Wrapper::obj()
{
  return m_Obj;
}

intptr_t UDis86Wrapper::jumpOffset()
{
  const ud_operand_t* op = ud_insn_opr(&m_Obj, 0);
  switch (op->size) {
  case 8:
    return static_cast<intptr_t>(op->lval.sbyte);
  case 16:
    return static_cast<intptr_t>(op->lval.sword);  // cov-exclude: a jump with a 16-bit offset does not exist in 64-bit code
  case 32:
    return static_cast<intptr_t>(op->lval.sdword);
  case 64:
    return static_cast<intptr_t>(op->lval.sqword);
  default:
    throw std::runtime_error("unsupported jump size");  // cov-exclude: a jump operand is always 8, 16, 32 or 64 bits
  }
}

uint64_t UDis86Wrapper::jumpTarget()
{
  // TODO: assert we're actually on a jump

  uint64_t res = ud_insn_off(&m_Obj) + ud_insn_len(&m_Obj);

  res += jumpOffset();

  if (ud_insn_opr(&m_Obj, 0)->type == UD_OP_MEM && ud_insn_opr(&m_Obj, 0)->base == UD_R_RIP) {
    res = *reinterpret_cast<uintptr_t*>(res);
  }

  return res;
}

}  // namespace HookLib
