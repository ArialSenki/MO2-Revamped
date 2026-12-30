#ifndef MODORGANIZER_WINRARFALLBACK_H
#define MODORGANIZER_WINRARFALLBACK_H

// MO2 Revamped: when 7-Zip can't open an archive and the user has WinRAR, MO2
// can extract the archive with the user's own WinRAR (nothing of WinRAR is
// shipped) and install from the extracted folder. FolderArchive presents that
// folder to the installers as if it were the archive.

#include <archive.h>

#include <QString>
#include <QStringList>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

class QWidget;

namespace WinRARFallback
{

// WinRAR.exe of the user's WinRAR installation, or empty
QString findWinRAR();

// the registry keys findWinRAR() reads, instead of WinRAR's own (empty: WinRAR's own);
// only the tests set them
void setRegistryKeysForTest(const QStringList& keys);

// whether the file is a format WinRAR extracts (by its extension)
bool canHandle(const QString& archivePath);

// WinRAR.exe's version ("7.13"), empty when it can't be read; and whether it
// is 7.13 or later, which fixed the path traversal flaws CVE-2025-6218 and
// CVE-2025-8088 (an archive writing outside the folder it is extracted to)
QString version(const QString& winrar);
bool isPatched(const QString& winrar);

namespace detail
{
// The selected archive and its consecutive local volumes, in staging order.
QStringList archiveInputs(const QString& archive);
}

// Use a one-process job with a private AppContainer for signed WinRAR or a
// write-restricted token for the console and legacy paths. Never reuse an
// existing destination or retry outside the chosen isolation mode.
// Only verified WinRAR versions >= 7.13 are allowed. On failure the extractor
// removes its own partial tree and sets error (empty for user cancellation).
// On success the caller owns the folder. incomplete indicates non-fatal errors.
bool extract(QWidget* parent, const QString& winrar, const QString& archivePath,
             const QString& destination, QString& error, bool& incomplete);

// the folders it extracts to, under the system's temporary folder
QString folderPrefix();

// removes extraction folders a crash or a killed MO2 left behind
void removeLeftovers();

}  // namespace WinRARFallback

// a folder on disk behind the Archive interface: open() lists it, extract()
// copies the entries to the output paths the installers chose
class FolderArchive : public Archive
{
public:
  FolderArchive();
  ~FolderArchive() override;

  bool isValid() const override { return true; }
  Error getLastError() const override { return m_LastError; }
  void setLogCallback(LogCallback logCallback) override { m_Log = logCallback; }

  bool open(std::wstring const& folderPath, PasswordCallback passwordCallback) override;
  void close() override;
  const std::vector<FileData*>& getFileList() const override { return m_Files; }

  bool extract(std::wstring const& outputDirectory, ProgressCallback progressCallback,
               FileChangeCallback fileChangeCallback,
               ErrorCallback errorCallback) override;
  void cancel() override { m_Cancel = true; }

private:
  std::wstring m_Root;
  std::vector<FileData*> m_Files;
  Error m_LastError = Error::ERROR_NONE;
  LogCallback m_Log;
  std::atomic<bool> m_Cancel{false};
};

#endif  // MODORGANIZER_WINRARFALLBACK_H
