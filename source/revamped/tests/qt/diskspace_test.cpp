// Build with Qt Core and Qt Network. Run inside a disposable Proton prefix.
// Pass an existing directory with >2 GiB free and one on a <512 MiB tmpfs.
// Both paths must point at existing writable directories on different mounts.
#include "../../../modorganizer/src/archivebudget.h"
#include "../../../modorganizer/src/downloadbudget.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
  const auto args = app.arguments();
  if (args.size() != 3) {
    std::fputs("usage: diskspace_test LARGE_DIRECTORY SMALL_DIRECTORY\n", stderr);
    return 2;
  }
  for (int i = 1; i < 3; ++i) {
    QTemporaryDir directory(QDir(args[i]).filePath("space-XXXXXX"));
    if (!directory.isValid()) return 3;
    const auto path = directory.path();
    const auto available = mo2r::wine::bytesAvailable(path, QStorageInfo(path));
    const auto download = Revamped::DownloadBudget::available(
        QFile(directory.filePath("archive.zip")));
    const bool enough = (i == 1);
    // A failed measurement must not count as a successful low-space test.
    if (available < 0 || download < 0) return 4;
    if (Revamped::ExtractionBudget(available).admit(1000, 1) != enough) return 5;
    if (Revamped::DownloadBudget{}.fits(0, 1000, download) != enough) return 6;
  }
  std::puts("Download and extraction budgets distinguish separate mounts");
}
