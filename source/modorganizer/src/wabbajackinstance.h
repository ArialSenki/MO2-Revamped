#ifndef WABBAJACKINSTANCE_H
#define WABBAJACKINSTANCE_H

// What an instance made from a Wabbajack list keeps of the list, in its
// ModOrganizer.ini ([Wabbajack]): the list's name, the game version it was
// made for, its guide and the folders its guide has you copy by hand. Read
// when the instance first opens (what the guide still asks of you) and before
// a program in the game's folder starts (a game updated since).

#include <QFileInfo>
#include <QString>
#include <QStringList>

class IWabbajackInstanceHost;
class OrganizerCore;
class QWidget;

namespace Wabbajack
{

struct InstanceInfo
{
  QString list;
  QString gameVersion;
  QString readme;
  QStringList manualFolders;
  // the install question's "copy the files for the game's folder": done when
  // the instance first opens, only when nothing there would be replaced
  bool copyGameFiles = false;
};

// what the list's files for the game's folder lack there (its readmes and
// other documents left out)
struct GameFilesState
{
  int listed = 0;
  QStringList missing;    // relative to the game's folder
  QStringList different;  // programs and DLLs that aren't the list's
  bool pending() const { return !missing.isEmpty() || !different.isEmpty(); }
};

// what the first opening's copy did
struct AutoCopyResult
{
  QStringList copied;    // relative to the game's folder
  QStringList replaced;  // files there that aren't the list's: nothing copied
  QString error;         // the copy failed: nothing copied
};

// written when the instance is made; the notice shows on its first opening
void writeInstanceInfo(const QString& iniPath, const InstanceInfo& info);

// once, the first time the instance opens: the guide's manual steps and the
// game version
void showListNotice(QWidget* parent, OrganizerCore& core);

// before a program in the game's folder starts: when the game isn't the
// version the list was made for, asks whether to start it anyway (once per
// session); false when the user cancels
bool confirmGameVersion(QWidget* parent, OrganizerCore& core, const QFileInfo& binary);

// an instance whose install left folders for the guide's manual steps
bool hasManualSteps(OrganizerCore& core);

// the folders of the guide's manual steps, what each needs, with the files
// for the game's folder to copy (what they replace backed up) and the list's
// patchers to run (each only when the user asks, with a question first)
void showManualSteps(QWidget* parent, OrganizerCore& core);

// the notification while files for the game's folder are missing: how many
// (0 when none, or when it was turned off in the manual steps), and its text
int manualFilesReminder(OrganizerCore& core);
QString manualFilesDescription(OrganizerCore& core);

// the same on a host: what the functions above do with the running program's
void showListNotice(QWidget* parent, IWabbajackInstanceHost& host);
// also asks, before a program of the game's folder starts, when files of the
// manual steps aren't there (Copy now, Start anyway, Cancel)
bool confirmGameVersion(QWidget* parent, IWabbajackInstanceHost& host,
                        const QFileInfo& binary);
bool hasManualSteps(IWabbajackInstanceHost& host);
void showManualSteps(QWidget* parent, IWabbajackInstanceHost& host);
int manualFilesReminder(IWabbajackInstanceHost& host);
QString manualFilesDescription(IWabbajackInstanceHost& host);

// the pieces of the above, for the tests
GameFilesState gameFilesState(IWabbajackInstanceHost& host);
AutoCopyResult copyGameFilesIfSafe(IWabbajackInstanceHost& host);
bool confirmManualFiles(QWidget* parent, IWabbajackInstanceHost& host,
                        const QFileInfo& binary);
// a program of that folder running (the game): its file name, or empty
QString programRunningIn(const QString& folder);

}  // namespace Wabbajack

#endif  // WABBAJACKINSTANCE_H
