// Native console regression for FOMOD condition ownership. Use the same MSVC,
// uibase and Qt options as fomod_native/Build-FomodProbe.ps1. No GUI or plugin
// loading is needed. The same test builds with raw and owning node storage.
#include <cstdio>
#include <map>
#include <Windows.h>
#include <winternl.h>
#include <QVariant>
#include "../../../upstream/modorganizer_super/installer_fomod/src/fomodinstallerdialog.h"

namespace
{
struct TrackedValue final : ValueCondition
{
  static inline int live = 0;
  TrackedValue() : ValueCondition(QStringLiteral("color1"), QStringLiteral("Red"))
  {
    ++live;
  }
  ~TrackedValue() { --live; }
};
}

int main()
{
  for (int cycle = 0; cycle != 2; ++cycle) {
    QVariant page;
    {
      SubCondition root{};
      // emplace_back accepts either type of storage, including the original
      // pointer vector, so an old build fails at runtime on the leaked leaf.
      auto* nested = new SubCondition{};
      root.m_Conditions.emplace_back(nested);
      nested->m_Conditions.emplace_back(new TrackedValue);
      page = QVariant::fromValue(root);
    }
    {
      // Model testVisible() and remove the page while the copy still exists.
      auto copy = page.value<SubCondition>();
      page.clear();
      if (copy.m_Conditions.size() != 1 || TrackedValue::live != 1) {
        std::puts("FAIL: the page copy lost its dependency");
        return 1;
      }
    }
    if (TrackedValue::live != 0) {
      std::puts("FAIL: dependency survived the last page copy");
      return 2;
    }
  }
  std::puts("PASS: copied FOMOD conditions released");
  return 0;
}
