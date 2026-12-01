// MO2 Revamped: lets a test make QColorDialog answer with no color (not shipped), which
// Qt's own window never does: it rewrites the running test's import of
// QColorDialog::currentColor(), as shell_seam.h does for uibase's shell calls. For sources
// built into the test exe.
#pragma once

#include <windows.h>

#include <QColor>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace colorseam
{
// the member function as x64 calls it: the object, then where the color goes
inline QColor* noColor(const void*, QColor* result)
{
  return new (result) QColor();
}

// the exe's import table entry for QColorDialog::currentColor() const
inline ULONG_PTR* importSlot()
{
  static const char* const name = "?currentColor@QColorDialog@@QEBA?AVQColor@@XZ";
  const auto base = reinterpret_cast<BYTE*>(::GetModuleHandleW(nullptr));
  const auto dos  = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
  const auto nt   = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
  const auto& directory =
      nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  auto import = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
      base + directory.VirtualAddress);
  for (; directory.VirtualAddress != 0 && import->Name != 0; ++import) {
    if (import->OriginalFirstThunk == 0) {
      continue;
    }
    auto names =
        reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
    auto slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
    for (; names->u1.AddressOfData != 0; ++names, ++slot) {
      if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) {
        continue;
      }
      const auto byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
          base + names->u1.AddressOfData);
      if (std::strcmp(reinterpret_cast<const char*>(byName->Name), name) == 0) {
        return reinterpret_cast<ULONG_PTR*>(&slot->u1.Function);
      }
    }
  }
  std::printf("colorseam: the test doesn't import QColorDialog::currentColor\n");
  std::fflush(stdout);
  std::abort();
}

// while one lives, every color window says it has no color
class NoColor
{
public:
  NoColor() : m_slot(importSlot()), m_real(*m_slot)
  {
    put(reinterpret_cast<ULONG_PTR>(&noColor));
  }
  ~NoColor() { put(m_real); }
  NoColor(const NoColor&)            = delete;
  NoColor& operator=(const NoColor&) = delete;

private:
  ULONG_PTR* m_slot;
  ULONG_PTR m_real;

  void put(ULONG_PTR value)
  {
    DWORD protection = 0;
    if (!::VirtualProtect(m_slot, sizeof(*m_slot), PAGE_READWRITE, &protection)) {
      std::printf("colorseam: can't replace the import\n");
      std::fflush(stdout);
      std::abort();
    }
    *m_slot = value;
    ::VirtualProtect(m_slot, sizeof(*m_slot), protection, &protection);
  }
};
}  // namespace colorseam
