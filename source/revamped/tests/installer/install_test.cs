// MO2 Revamped: the installer's install, update and restore (not shipped). The
// package and its list, the atomic copies, the data a migration copies and the
// portable ModOrganizer.ini it writes, what a failed or cut-short run puts back,
// the install folder's permissions, and whole installations, updates (from an
// earlier release's record, a legacy one or none), reinstalls over kept data and
// migrations through SetupEngine.Execute.
//
// Built with uninstall_test.cs (its seams, guard and helpers) and INSTALL_TEST:
// coverage.ps1 -Only own in ..\cpp. The package is the test's own (the
// PayloadResource seam), Visual C++ is answered by the test (EnsureVcRuntime),
// and every change outside the test's folder and key ends the run.
using System;
using System.Collections;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;
using Microsoft.Win32;

internal static partial class UninstallTest
{
    private const string ZipName = "Mo2RevampedSetup.payload.zip", ListName = "Mo2RevampedSetup.payload-manifest.json";
    private const string ErZipName = "Mo2RevampedSetup.eldenring-payload.zip", ErListName = "Mo2RevampedSetup.eldenring-payload-manifest.json";
    private static readonly List<string> progress = new List<string>();
    // runs at each progress message: a stage that fails, or holds a file, on purpose
    private static Action<string> atProgress;

    static partial void ResetInstall()
    {
        atProgress = null;
        progress.Clear();
        SetWine(false);
    }

    private static void InstallGroups()
    {
        Run("payload", Payload);
        Run("copies", Copies);
        Run("migration data", MigrationData);
        Run("migration approvals", MigrationApprovals);
        Run("restore files", RestoreFilesGroup);
        Run("permissions", Permissions);
        Run("records", Records);
        Run("fresh", Fresh);
        Run("fresh failures", FreshFailures);
        Run("migrate", Migrate);
        Run("migrate mods in place", MigrateModsInPlace);
        Run("update", Update);
        Run("restore preflight", RestorePreflight);
        Run("restore locked files", RestoreLocked);
        Run("long backup restore", LongBackupRestore);
        Run("long backup directory", LongBackupDirectory);
        Run("long inventory", LongInventory);
        Run("long backup saves", LongBackupSaves);
        Run("restore without registry entry", RestoreWithoutEntry);
        Run("restore a copy without version metadata", RestoreCopiedVersion);
        Run("restore a completed record despite a stale entry", RestoreCompletedVersion);
        Run("update failures", UpdateFailures);
        Run("changed program files", ChangedProgramFiles);
        Run("replaced edits across updates", ReplacedEditsAcrossUpdates);
        Run("file changed while closing", ChangedWhileClosing);
        Run("local file at a new package path", ReplacedUntrackedFile);
        Run("local file at a retired package path", ReintroducedPlugin);
        Run("local PyQt type stub", LocalPyQtStub);
        Run("local obsolete binaries", ObsoleteLocalBinaries);
        Run("uninstall with a replaced edit", UninstallReplacedEdits);
        Run("cleanup with a replaced edit", GoneReplacedEdits);
        Run("stale Windows entry without a readable inventory", RegisteredGoneInventory);
        Run("older installations", OlderInstallations);
        Run("reinstall", Reinstall);
        Run("results", Results);
        Run("wine", Wine);
        Run("execute", ExecuteGroup);
        Run("record writes", RecordWrites);
        Run("recovery records", RecoveryRecords);
        Run("existing deep installations", ExistingDeepInstallations);
        Run("backups", Backup);
        Run("uninstall entry", UninstallEntry);
        Run("unreadable record", UnreadableRecord);
        Run("missing factory hashes", MissingFactoryHashes);
        Run("entries before", EntriesBefore);
        Run("gone installations", GoneInstallations);
        Run("long paths", LongPaths);
        Run("protected targets", ProtectedTargets);
        Run("protected uninstaller", ProtectedUninstaller);
        Run("drive root", DriveRoot);
        BackendGroups();
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool DefineDosDevice(uint flags, string deviceName, string targetPath);

    // an installation that sits in the root of a drive (an earlier setup allowed it): an update
    // is refused, nothing written. The drive is a letter pointing at a folder of the test's
    private static void DriveRoot()
    {
        string folder = P("dr", "root");
        Write(Path.Combine(folder, "ModOrganizer.exe"), "x");
        Write(Path.Combine(folder, "MO2-Revamped.install"), "MO2-REVAMPED-INSTALLATION-MARKER");
        string letter = null;
        for (char c = 'Y'; c >= 'G' && letter == null; c--)
            if (!Directory.Exists(c + ":\\") && !DriveInfo.GetDrives().Any(d => d.Name[0] == c)) letter = c + ":";
        if (letter == null || !DefineDosDevice(0, letter, folder))
        {
            log.WriteLine("note: no free drive letter, the update of a drive's root was not tried");
            return;
        }
        try
        {
            Expect(File.Exists(letter + "\\ModOrganizer.exe"), "the letter points at the folder");
            Exception error = ExecuteThrows(Req(letter + "\\", "Update"));
            Expect(error is InvalidOperationException && Contains(error.Message, "raíz de una unidad") && Directory.GetFileSystemEntries(folder).Length == 2,
                "an update of an installation in a drive's root: refused, nothing written: " + (error == null ? "no error" : error.Message));
        }
        finally { DefineDosDevice(2, letter, folder); }
    }

    // ---- the uninstaller Windows' entry runs as administrator: a copy below
    // Program Files that only administrators can change, gone with the entry
    private static string Protected(string target) { return (string)Call("ProtectedUninstallerPath", target); }

    private static string EntryValue(string target, string name)
    {
        using (RegistryKey machine = Machine())
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            return entry == null ? null : (string)entry.GetValue(name);
    }

    private static void UserOwnedFolder(string folder)
    {
        if (!Inside(folder)) Abort("user-owned fixture outside the test folder");
        Directory.CreateDirectory(folder);
        // An elevated process may otherwise create the fixture with the
        // Administrators group as owner and a different writable SID.
        DirectorySecurity security = Directory.GetAccessControl(folder);
        SecurityIdentifier user = WindowsIdentity.GetCurrent().User;
        if (user.Equals(security.GetOwner(typeof(SecurityIdentifier)))) return;
        security.SetOwner(user);
        Directory.SetAccessControl(folder, security);
    }

    private static string OwnerAndAccess(string folder)
    {
        return Directory.GetAccessControl(folder).GetSecurityDescriptorSddlForm(AccessControlSections.Access | AccessControlSections.Owner);
    }

    private static void ProtectedUninstaller()
    {
        string programFiles = FolderFor(Environment.SpecialFolder.ProgramFiles);
        string uninstallers = Path.Combine(programFiles, "MO2 Revamped Setup", "Uninstallers");
        string me = WindowsIdentity.GetCurrent().User.Value;
        Func<string, string> others = path => (string)Call("ChangeableByOthers", path);
        Func<string, string> prepare = folder => (string)Call("PrepareProtectedFolder", folder);

        // what is checked: owner and permissions, links, Program Files itself
        Expect(others(programFiles) == null, "Program Files as Windows has it: only administrators may change it");
        string open = P("pu", "open");
        UserOwnedFolder(open);
        Expect(Contains(others(open), me), "a folder of the user's: the user may change it: " + others(open));
        Expect(Contains(prepare(Path.Combine(open, "x")), "is not in"), "a folder outside Program Files: refused");
        string made = Path.Combine(uninstallers, "check");
        Expect(prepare(made) == null && Directory.Exists(made) && Limited(made) && others(made) == null && others(uninstallers) == null && others(Path.GetDirectoryName(uninstallers)) == null,
            "made below Program Files, every folder on the way only for administrators");
        string original = OwnerAndAccess(made);
        Expect(prepare(made) == null && OwnerAndAccess(made) == original, "a protected folder can be reused as it is");
        DirectorySecurity loose = Directory.GetAccessControl(made);
        loose.AddAccessRule(new FileSystemAccessRule(WindowsIdentity.GetCurrent().User, FileSystemRights.Modify, AccessControlType.Allow));
        Directory.SetAccessControl(made, loose);
        string changed = OwnerAndAccess(made);
        Expect(Contains(others(made), me) && Contains(prepare(made), me) && OwnerAndAccess(made) == changed,
            "an existing writable folder is refused without replacing its permissions");
        string below = Path.Combine(made, "child");
        Expect(Contains(prepare(below), me) && !Directory.Exists(below) && OwnerAndAccess(made) == changed,
            "no folder created below an untrusted parent");
        Directory.Delete(made);
        string linked = Path.Combine(uninstallers, "linked");
        Directory.CreateDirectory(P("pu", "elsewhere"));
        Junction(linked, P("pu", "elsewhere"));
        Expect(Contains(prepare(Path.Combine(linked, "x")), "is a link") && Directory.GetFileSystemEntries(P("pu", "elsewhere")).Length == 0, "a link on the way: refused, nothing made through it");
        Directory.Delete(linked);
        Write(Path.Combine(uninstallers, "afile"), "x");
        Expect(Contains(prepare(Path.Combine(uninstallers, "afile")), "is a file"), "a file where the folder goes: refused");
        File.Delete(Path.Combine(uninstallers, "afile"));
        folderOverride[Environment.SpecialFolder.ProgramFiles] = open;
        Expect(Contains(prepare(Path.Combine(open, @"MO2 Revamped Setup\Uninstallers\x")), me) && !Directory.Exists(Path.Combine(open, "MO2 Revamped Setup")),
            "a Program Files the user can change: refused, nothing made in it");
        folderOverride[Environment.SpecialFolder.ProgramFiles] = P("pu", "no such");
        Expect(Contains(prepare(Path.Combine(P("pu", "no such"), "x")), "is missing"), "a Program Files that isn't there: refused");
        folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);

        // an installation: Windows' entry runs the copy, for its folder
        Package(false, "2.0.0", Release2);
        string target = P("pu", "MO2 Revamped");
        object result = Execute(Fresh(target, "Portable"));
        string copy = Protected(target);
        Expect((bool)Get(result, "Success") && !Contains((string)Get(result, "Message"), "sin entrada") && Text(copy) == Content("2.0.0", "unins000.exe") && others(copy) == null &&
            !File.Exists(copy + ".mo2setup.tmp"), "installed: the uninstaller's copy below Program Files, only administrators may change it: " + Get(result, "Details"));
        string command = "\"" + copy + "\" --uninstall \"" + target + "\"";
        Expect(EntryValue(target, "UninstallString") == command && EntryValue(target, "QuietUninstallString") == command + " /S",
            "Windows' entry runs that copy for this folder: " + EntryValue(target, "UninstallString"));
        Package(false, "2.1.0", Release2);
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && Text(copy) == Content("2.1.0", "unins000.exe") && EntryValue(target, "UninstallString") == command, "an update puts its own uninstaller there");
        // the update undone: the entry stays, on the same copy
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, "unins000.exe")) == Content("2.0.0", "unins000.exe") && File.Exists(copy) &&
            EntryValue(target, "UninstallString") == command && EntryValue(target, "DisplayVersion") == "2.0.0", "restored: Windows' entry still runs the protected copy: " + Get(result, "Details"));

        // what the user put in the installation is never copied
        Write(Path.Combine(target, "unins000.exe"), "replaced by the user");
        Exception error = Throws("InstallProtectedUninstaller", target, Call("ReadManifest", false));
        Expect(error != null && Contains(error.Message, "copia protegida") && Contains(error.Message, "not the package's") && Text(copy) == Content("2.1.0", "unins000.exe") &&
            !File.Exists(copy + ".mo2setup.tmp"), "an uninstaller in the folder that isn't the package's: refused, the copy as it was: " + (error == null ? "no error" : error.Message));
        Write(Path.Combine(target, "unins000.exe"), Content("2.0.0", "unins000.exe"));
        error = Throws("InstallProtectedUninstaller", target, Manifest(1, "ModOrganizer.exe", 1, Hash64("x")));
        Expect(error != null && Contains(error.Message, "is not in the package"), "a package without one: refused");

        // an uninstall that can't finish keeps both, to be repeated from Windows
        using (Lock(Path.Combine(target, "uibase.dll")))
            result = Execute(UninstallOf(target, false));
        Expect(!(bool)Get(result, "Success") && File.Exists(copy) && EntryValue(target, "UninstallString") == command && File.Exists(Path.Combine(target, "ModOrganizer.exe")),
            "an uninstall that couldn't finish: the entry and its protected copy stay: " + Get(result, "Details"));
        // repeated by the copy itself (a silent run of the entry): its file goes once it ends
        Call("HoldUninstaller", copy, Process.GetCurrentProcess().Id);
        result = Execute(UninstallOf(target, false));
        Call("HoldUninstaller", null, 0);
        Expect((bool)Get(result, "Success") && EntryValue(target, "UninstallString") == null && scheduled.Contains(copy) && File.Exists(copy) && !File.Exists(Path.Combine(target, "ModOrganizer.exe")),
            "repeated from the protected copy: done, the entry gone, the copy left to a helper: " + Get(result, "Details"));
        scheduled.Clear();
        Call("RemoveOrphanUninstallEntries");
        Expect(!Directory.Exists(Path.GetDirectoryName(copy)), "with nothing running it, the next setup removes it");

        // a plain uninstall, and an installation deleted by hand
        Package(false, "2.0.0", Release2);
        string second = P("pu", "second"), third = P("pu", "third");
        Expect((bool)Get(Execute(Fresh(second, "Portable")), "Success") && (bool)Get(Execute(Fresh(third, "Portable")), "Success") && File.Exists(Protected(second)) && File.Exists(Protected(third)),
            "two more installations, each with its copy");
        result = Execute(UninstallOf(second, false));
        Expect((bool)Get(result, "Success") && !Directory.Exists(Path.GetDirectoryName(Protected(second))) && !Directory.Exists(second) && File.Exists(Protected(third)),
            "uninstalled: its copy goes with its entry, the other's stays: " + Get(result, "Details"));
        RemoveTree(third);
        List<string> removed = (List<string>)Call("RemoveOrphanUninstallEntries");
        Expect(removed.Contains(third) && !Directory.Exists(Path.GetDirectoryName(Protected(third))), "deleted by hand: its entry and its copy go");

        // copies no entry names: removed, except one whose installation a setup works on
        string listedTarget = P("pu", "listed");
        Write(Path.Combine(listedTarget, "ModOrganizer.exe"), "x");
        string unlisted = Path.Combine(uninstallers, "00112233445566778899AABBCCDDEEFF"), busy = Path.Combine(uninstallers, "FFEEDDCCBBAA99887766554433221100");
        string listed = Path.GetDirectoryName(Protected(listedTarget)), odd = Path.Combine(uninstallers, "not a key"), link = Path.Combine(uninstallers, "00000000000000000000000000000001");
        foreach (string folder in new[] { unlisted, busy, listed, odd }) Write(Path.Combine(folder, "unins000.exe"), "x");
        File.SetAttributes(Path.Combine(unlisted, "unins000.exe"), FileAttributes.ReadOnly);
        Write(Path.Combine(unlisted, @"sub\x.txt"), "x");
        Write(P("pu", "behind the link", "keep.txt"), "the user's");
        Junction(Path.Combine(unlisted, "inner link"), P("pu", "behind the link"));
        string stuck = Path.Combine(uninstallers, "00000000000000000000000000000003");
        Write(Path.Combine(stuck, "unins000.exe"), "x");
        Junction(link, P("pu", "behind the link"));
        EntryValues("MO2Revamped-" + Path.GetFileName(listed), "InstallLocation", listedTarget, "DisplayName", "MO2 Revamped");
        using (ManualResetEvent taken = new ManualResetEvent(false))
        using (ManualResetEvent release = new ManualResetEvent(false))
        {
            Thread holder = new Thread(() =>
            {
                using (Mutex gate = new Mutex(false, "Global\\MO2RevampedSetup-" + Path.GetFileName(busy)))
                {
                    gate.WaitOne();
                    taken.Set();
                    release.WaitOne();
                    gate.ReleaseMutex();
                }
            });
            holder.Start();
            taken.WaitOne();
            using (Lock(Path.Combine(stuck, "unins000.exe")))
                Call("RemoveOrphanUninstallEntries");
            release.Set();
            holder.Join();
        }
        Expect(Directory.Exists(stuck) && File.Exists(Path.Combine(stuck, "unins000.exe")), "a copy that can't be removed (in use): logged, left, the others still go");
        Expect(!Directory.Exists(unlisted) && Directory.Exists(busy) && File.Exists(Path.Combine(listed, "unins000.exe")) && Directory.Exists(odd),
            "an unlisted copy goes (read-only too); a listed one, one being worked on and a folder that isn't a copy stay");
        Expect(!Directory.Exists(link) && File.Exists(P("pu", "behind the link", "keep.txt")), "a link among them goes as a link, nothing behind it touched");
        Call("RemoveOrphanUninstallEntries");
        Expect(!Directory.Exists(busy) && !Directory.Exists(stuck), "once nothing works on it, it goes too");

        // Windows can't say where Program Files is, or the folder of the copies can't be listed
        folderOverride[Environment.SpecialFolder.ProgramFiles] = "throw";
        Expect(Call("ProtectedUninstallersRoot") == null, "no Program Files: no folder for the copies");
        folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);
        Directory.CreateDirectory(uninstallers);
        Deny(uninstallers);
        Expect(Throws("RemoveUnlistedProtectedUninstallers") == null, "a folder of copies that can't be listed: logged, nothing thrown");
        Allow(uninstallers);
        // a copy of an installation whose entry can't be looked for: logged, left
        string unreadableTarget = P("pu", "registry-less");
        string unreadableCopy = Protected(unreadableTarget);
        Write(unreadableCopy, "x");
        registryThrows = true;
        Expect(Throws("RemoveProtectedUninstallerIfUnlisted", unreadableTarget) == null && File.Exists(unreadableCopy), "no registry: the copy stays, logged");
        registryThrows = false;
        Directory.Delete(Path.GetDirectoryName(unreadableCopy), true);
        // the copy this uninstall runs from, when its removal can't be queued: said, the next setup removes it
        string runningFolder = Path.Combine(uninstallers, "00000000000000000000000000000002");
        Write(Path.Combine(runningFolder, "unins000.exe"), "x");
        Call("HoldUninstaller", Path.Combine(runningFolder, "unins000.exe"), 1);
        scheduleResult = false;
        scheduled.Clear();
        Call("RemoveProtectedUninstallerFolder", runningFolder);
        scheduleResult = true;
        Call("HoldUninstaller", null, 0);
        Expect(scheduled.Count == 1 && File.Exists(Path.Combine(runningFolder, "unins000.exe")), "its removal couldn't be queued: left, said");
        scheduled.Clear();
        Directory.Delete(runningFolder, true);

        // a Program Files others can change: installed, no entry (an earlier one goes), said
        string fourth = P("pu", "fourth");
        Expect((bool)Get(Execute(Fresh(fourth, "Portable")), "Success"), "a fourth installation");
        string inside = "\"" + Path.Combine(fourth, "unins000.exe") + "\" --uninstall \"" + fourth + "\"";
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", fourth), "UninstallString", inside);
        folderOverride[Environment.SpecialFolder.ProgramFiles] = open;
        Package(false, "2.0.1", Release2);
        result = Execute(UpdateOf(fourth));
        folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);
        Expect((bool)Get(result, "Success") && (string)Get(result, "Message") == "La instalación terminó, pero no se pudo crear la entrada de desinstalación." &&
            Contains((string)Get(result, "Details"), "restaurar esta operación") &&
            Contains((string)Get(result, "Details"), "copia protegida") && EntryValue(fourth, "UninstallString") == null && !Directory.Exists(Path.Combine(open, "MO2 Revamped Setup")),
            "Program Files the user can change: updated, the entry that ran the folder's uninstaller removed, said: " + Get(result, "Details"));
        Package(false, "2.0.2", Release2);
        result = Execute(UpdateOf(fourth));
        Expect((bool)Get(result, "Success") && EntryValue(fourth, "UninstallString") == "\"" + Protected(fourth) + "\" --uninstall \"" + fourth + "\"", "the next update registers it on its protected copy");

        // a record names the shortcuts to remove; only shortcuts where the setup makes them
        string desktop = FolderFor(Environment.SpecialFolder.DesktopDirectory);
        Func<string, bool> place = path => (bool)Call("IsShortcutPlace", path);
        Expect(place(Path.Combine(desktop, "MO2 Revamped.lnk")) && place(Path.Combine(FolderFor(Environment.SpecialFolder.StartMenu), @"Programs\MO2 Revamped\MO2 Revamped.lnk")) &&
            place(Path.Combine(FolderFor(Environment.SpecialFolder.CommonDesktopDirectory), "MO2 Revamped.lnk")), "the desktops and the Start menus");
        Expect(!place(Path.Combine(desktop, "MO2 Revamped.dll")) && !place(P("pu", "x.lnk")) && !place("x.lnk") && !place(null) && !place("a|b.lnk"), "not another file, another folder, a relative path or none");
        Junction(Path.Combine(desktop, "through"), P("pu", "elsewhere"));
        Expect(!place(Path.Combine(desktop, @"through\x.lnk")), "nor one reached through a link");
        Directory.Delete(Path.Combine(desktop, "through"));
        string outsideLink = P("pu", "outside", "MO2 Revamped.lnk");
        Shortcut(outsideLink, Path.Combine(fourth, "ModOrganizer.exe"));
        object record = Call("LoadState", fourth);
        ((List<string>)Get(record, "ShortcutPaths")).Add(outsideLink);
        Call("SaveState", record);
        result = Execute(UninstallOf(fourth, false));
        Expect((bool)Get(result, "Success") && File.Exists(outsideLink) && !Directory.Exists(Path.GetDirectoryName(Protected(fourth))),
            "a record naming a shortcut elsewhere: uninstalled, that file never deleted: " + Get(result, "Details"));
    }

    // ---- an installation whose files' paths are longer than 300 characters
    private static void LongPaths()
    {
        // Windows only allows them with LongPathsEnabled, off on a new Windows
        // (the setup warns about such a path: see ProtectedTargets)
        object enabled = Registry.GetValue(@"HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\FileSystem", "LongPathsEnabled", 0);
        if (!(enabled is int) || (int)enabled != 1)
        {
            log.WriteLine("note: long paths not tried, LongPathsEnabled is off in this Windows");
            return;
        }
        Package(false, "2.0.0", Release2.Concat(new[] { @"plugins\basic_games\games\eldenring\__pycache__\saves.cpython-312.opt-2.pyc" }).ToArray());
        string target = P("lp", new string('l', 110), new string('m', 110));
        string deepest = Path.Combine(target, @"plugins\basic_games\games\eldenring\__pycache__\saves.cpython-312.opt-2.pyc");
        Expect(deepest.Length > 300, "a path of " + deepest.Length + " characters");
        object result = Execute(Fresh(target, "Portable"));
        Expect((bool)Get(result, "Success") && File.Exists(deepest) && File.Exists(Path.Combine(target, "ModOrganizer.exe")), "installed: " + Get(result, "Details"));
        Package(false, "2.0.0", Release2);
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && !File.Exists(deepest), "updated: the file the release dropped went: " + Get(result, "Details"));
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && File.Exists(deepest), "restored from the backup: " + Get(result, "Details"));
        result = Execute(UninstallOf(target, false));
        Expect((bool)Get(result, "Success") && !File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !File.Exists(deepest), "uninstalled: " + Get(result, "Details"));
    }

    // ---- the folders a new installation refuses or warns about, what counts
    // as kept data, and "Remove everything" on a folder that became protected
    private static void ProtectedTargets()
    {
        Package(false, "2.0.0", Release2);
        Func<string, string> problem = target => (string)Call("InstallTargetProblem", target);
        Func<string, List<string>> warnings = target => (List<string>)Call("InstallTargetWarnings", target);
        string windows = P("sys", "Windows"), profile = P("known", "5e6c858f"), users = P("known", "0762d272");
        foreach (string bad in new[] { @"D:\PruebaMO2R\a|b", @"C:\x\a?b", @"C:\x\a<b", "C:\\x\\a\"b", @"C:\x\a*b", @"C:\x\a:b", "C:\\x\\a\tb", @"C:\x\CON", @"C:\x\nul.txt",
            @"C:\x\com1\y", @"C:\x\name.", @"C:\x\name \y" })
            Expect(Contains(problem(bad), "caracteres o nombres"), "a name Windows doesn't allow: " + bad);
        Expect(problem(@"C:\x\Console") == null || !Contains(problem(@"C:\x\Console"), "caracteres"), "a name that only starts like one is fine");
        foreach (string network in new[] { @"\\localhost\C$\PruebaRed", "//localhost/C$/x" })
            Expect(Contains(problem(network), "ruta de red"), "a network path: " + network);
        Expect(problem("") == "Indica una carpeta válida." && problem("relative\\x") == "Indica una carpeta válida." && problem("C:x") == "Indica una carpeta válida.", "nothing, or not a full path");
        string missing = null;
        for (char letter = 'Z'; letter >= 'D' && missing == null; letter--)
            if (!Directory.Exists(letter + ":\\")) missing = letter + ":";
        if (missing != null)
            Expect(Contains(problem(missing + "\\MO2"), "La unidad " + missing + " no existe") && Contains(problem(missing + "\\MO2"), "asignada"), "a drive that isn't there: its own message");
        Expect(Contains(problem(Path.GetPathRoot(root)), "raíz"), "a drive's root");
        Expect(Contains(problem(windows), "carpeta de Windows") && Contains(problem(Path.Combine(windows, @"System32\MO2")), "carpeta de Windows"), "the Windows folder and inside it");
        foreach (string own in new[] { profile, P("known", "374de290"), P("known", "fdd39ad0"), P("known", "b4bfcc3a"), P("sys", "ApplicationData"), P("sys", "LocalApplicationData"),
            P("sys", "UserProfile"), users, Path.Combine(users, "Other") })
            Expect(Contains(problem(own), "directamente en una carpeta del sistema o del usuario"), "a user's or the system's own folder: " + own);
        Expect(Contains(problem(P("known")), "contiene carpetas del sistema"), "a folder holding them");
        Expect(problem(Path.Combine(profile, "MO2")) == null && problem(P("pt", "ok")) == null, "a folder of its own inside them, or anywhere else: fine");

        List<string> said = warnings(P("pt", "ok"));
        Expect(said.Count == 1 && Contains(said[0], "temporal de Windows (TEMP)"), "TEMP: a warning");
        said = warnings(Path.Combine(Path.GetTempPath(), "x"));
        Expect(said.Count == 1 && Contains(said[0], "TEMP"), "%TEMP%\\x: the same");
        said = warnings(P("pt", new string('w', 130)));
        Expect(said.Count == 2 && Contains(said[1], "muy larga") && Contains(said[1], P("pt", new string('w', 130)).Length.ToString()), "a long path: a warning with its length");
        Expect(warnings(@"C:\MO2 Revamped").Count == 0 && warnings("").Count == 0, "a plain folder, or none: no warning");
        FieldInfo networkSeam = engine.GetField("NetworkDrive", BindingFlags.NonPublic | BindingFlags.Static);
        object realNetwork = networkSeam.GetValue(null);
        try
        {
            networkSeam.SetValue(null, new Func<string, bool>(drive => true));
            Expect(Contains(warnings(@"C:\MO2 Revamped")[0], "unidad de red"), "a network drive: a warning");
        }
        finally { networkSeam.SetValue(null, realNetwork); }
        Expect(!(bool)((Func<string, bool>)realNetwork)(Path.GetPathRoot(root)), "the test's drive is no network drive");
        Expect(!(bool)Call("WindowsNetworkDrive", "1:\\"), "a drive name that is none: no network drive");
        Expect(problem(@"C:\" + new string('a', 40000)) == "Indica una carpeta válida.", "a path too long for Windows: no folder");
        usersThrows = true;
        Expect(problem(P("pt", "ok")) == null, "Windows can't say where Users is: nothing is a profile then");
        usersThrows = false;

        // refused by Execute itself, before anything is written
        Exception error = ExecuteThrows(Fresh(@"D:\PruebaMO2R\a|b", "Portable"));
        Expect(error is InvalidOperationException && Contains(error.Message, "caracteres"), "Execute refuses a bad name with the message: " + error.Message);
        Write(Path.Combine(profile, @"Downloads\setup.zip"), "the user's");
        Write(Path.Combine(profile, @"Documents\a.txt"), "the user's");
        object request = Fresh(profile, "Portable");
        Set(request, "ReinstallOverKeptData", true);
        error = ExecuteThrows(request);
        Expect(Contains(error.Message, "directamente") && !File.Exists(Path.Combine(profile, "ModOrganizer.exe")) && Directory.GetFileSystemEntries(profile).Length == 2,
            "the user's profile: refused even as a reinstall, nothing written: " + error.Message);
        error = ExecuteThrows(Fresh(Path.Combine(windows, @"System32\MO2"), "Standard"));
        Expect(Contains(error.Message, "Windows") && !Directory.Exists(Path.Combine(windows, @"System32\MO2")), "the Windows folder: refused, nothing created");
        request = Migration(P("pt", "nothing"), false);
        Set(request, "TargetDirectory", users + "\\Other");
        error = ExecuteThrows(request);
        Expect(Contains(error.Message, "directamente"), "a migration too");

        // kept data is something of MO2's own: not any "downloads" folder
        string kept = P("pt", "kept");
        Write(Path.Combine(kept, @"Downloads\setup.zip"), "x");
        Write(Path.Combine(kept, @"mods\m\m.esp"), "x");
        Write(Path.Combine(kept, @"profiles\notes\a.txt"), "x");
        Write(Path.Combine(kept, @"overwrite\x.txt"), "x");
        Write(Path.Combine(kept, @"cache\x.d"), "x");
        Expect(!(bool)Call("HasKeptData", kept), "folders with common names and nothing of MO2's in them: no kept data");
        foreach (string own in new[] { @"Downloads\setup.zip.meta", @"mods\m\meta.ini", @"profiles\Default\modlist.txt", "portable.txt", "ModOrganizer.ini", @"Elden Ring Shared Saves\ER0000.sl2" })
        {
            string file = Path.Combine(kept, own);
            Write(file, "x");
            Expect((bool)Call("HasKeptData", kept), "MO2's own: " + own);
            File.Delete(file);
            Expect(!(bool)Call("HasKeptData", kept), "and without it, none again: " + own);
        }
        request = Fresh(kept, "Portable");
        Set(request, "ReinstallOverKeptData", true);
        error = ExecuteThrows(request);
        Expect(error != null && Contains(error.Message, "dejó de estar vacía"), "a reinstall over it is refused by the engine too: " + (error == null ? "no error" : error.Message));

        // "Remove everything" in a folder with a record that is now one of the
        // user's own folders: refused, nothing deleted
        string old = P("pt", "old");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(Fresh(old, "Portable")), "Success"), "an installation");
        Write(Path.Combine(old, @"mine\notes.txt"), "the user's");
        folderOverride[Environment.SpecialFolder.MyDocuments] = old;
        request = UninstallOf(old, true);
        Set(request, "RemoveAllRemainingContents", true);
        error = ExecuteThrows(request);
        folderOverride.Remove(Environment.SpecialFolder.MyDocuments);
        Expect(error != null && Contains(error.Message, "protegida") && File.Exists(Path.Combine(old, @"mine\notes.txt")) && File.Exists(Path.Combine(old, "ModOrganizer.exe")),
            "\"Remove everything\" on a protected folder: refused, all of it kept: " + (error == null ? "no error" : error.Message));
        folderOverride[Environment.SpecialFolder.MyDocuments] = Path.Combine(old, "mine");
        error = ExecuteThrows(request);
        folderOverride.Remove(Environment.SpecialFolder.MyDocuments);
        Expect(error != null && Contains(error.Message, "contiene una ubicación protegida") && File.Exists(Path.Combine(old, @"mine\notes.txt")),
            "nor a folder holding one: " + (error == null ? "no error" : error.Message));
        Expect((bool)Get(Execute(request), "Success") && !Directory.Exists(old), "once it isn't protected: removed");
    }

    private static void SetWine(bool running)
    {
        setup.GetType("Mo2RevampedSetup.WineHost", true).GetField("running", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, (bool?)running);
    }

    // ---- packages
    private static string Content(string version, string path)
    {
        return path == "MO2-Revamped.install" ? "MO2-REVAMPED-INSTALLATION-MARKER" : version + " " + path;
    }

    private static string HashOf(byte[] bytes)
    {
        using (SHA256 sha = SHA256.Create()) return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "");
    }

    // a package as Build-Release.ps1 makes it: its files and their list
    private static void Package(bool eldenRing, string version, params string[] files)
    {
        StringBuilder list = new StringBuilder();
        long total = 0;
        using (MemoryStream zip = new MemoryStream())
        {
            using (ZipArchive archive = new ZipArchive(zip, ZipArchiveMode.Create, true))
                foreach (string path in files)
                {
                    byte[] bytes = Encoding.UTF8.GetBytes(Content(version, path));
                    using (Stream entry = archive.CreateEntry(path.Replace('\\', '/')).Open()) entry.Write(bytes, 0, bytes.Length);
                    if (list.Length > 0) list.Append(',');
                    list.Append("{\"Path\":\"").Append(path.Replace("\\", "\\\\")).Append("\",\"Length\":").Append(bytes.Length)
                        .Append(",\"Sha256\":\"").Append(HashOf(bytes)).Append("\"}");
                    total += bytes.Length;
                }
            resources[eldenRing ? ErZipName : ZipName] = zip.ToArray();
        }
        resources[eldenRing ? ErListName : ListName] = Encoding.UTF8.GetBytes(
            "{\"Version\":\"" + version + "\",\"TotalBytes\":" + total + ",\"Files\":[" + list + "]}");
    }

    private static byte[] ZipOf(params string[] namesAndTexts)
    {
        using (MemoryStream zip = new MemoryStream())
        {
            using (ZipArchive archive = new ZipArchive(zip, ZipArchiveMode.Create, true))
                for (int i = 0; i < namesAndTexts.Length; i += 2)
                    using (StreamWriter entry = new StreamWriter(archive.CreateEntry(namesAndTexts[i]).Open())) entry.Write(namesAndTexts[i + 1]);
            return zip.ToArray();
        }
    }

    private static object Manifest(long total, params object[] pathLengthHash)
    {
        object manifest = New("PayloadManifest");
        IList files = ListOf("PayloadFile");
        for (int i = 0; i < pathLengthHash.Length; i += 3)
        {
            object file = New("PayloadFile");
            Set(file, "Path", pathLengthHash[i]);
            Set(file, "Length", Convert.ToInt64(pathLengthHash[i + 1]));
            Set(file, "Sha256", pathLengthHash[i + 2]);
            files.Add(file);
        }
        Set(manifest, "Files", files);
        Set(manifest, "TotalBytes", total);
        return manifest;
    }

    private static string Hash64(string text) { return HashOf(Encoding.UTF8.GetBytes(text)); }

    private static readonly string[] Release1 = { "MO2-Revamped.install", "ModOrganizer.exe", "unins000.exe", "nxmhandler.exe", "uibase.dll",
        @"plugins\shipped.dll", @"plugins\old.dll", @"plugins\changed.dll", @"stylesheets\x.qss", "MO2-Revamped.ico" };
    private static readonly string[] Release2 = { @"stylesheets\x.qss", "uibase.dll", @"plugins\shipped.dll", @"plugins\new.dll",
        "nxmhandler.exe", "unins000.exe", "ModOrganizer.exe", "MO2-Revamped.install", "MO2-Revamped.ico" };

    // ---- requests and runs
    private static object Req(string target, string mode)
    {
        return Request(target, mode, false, false, false);
    }

    private static object Kind(string name) { return Enum.Parse(setup.GetType("Mo2RevampedSetup.InstanceKind", true), name); }

    private static BackgroundWorker Worker()
    {
        BackgroundWorker worker = new BackgroundWorker();
        worker.WorkerReportsProgress = true;
        // not running: ReportProgress calls this at once, on the setup's thread
        worker.ProgressChanged += delegate (object sender, ProgressChangedEventArgs e)
        {
            string message = (string)e.UserState;
            progress.Add(message);
            if (atProgress != null) atProgress(message);
        };
        return worker;
    }

    private static object Execute(object request) { return Call("Execute", request, Worker()); }

    private static Exception ExecuteThrows(object request)
    {
        try { Execute(request); }
        catch (Exception error) { return error; }
        return null;
    }

    private static void FailAt(string start)
    {
        atProgress = delegate (string message) { if (message.StartsWith(start, StringComparison.Ordinal)) throw new IOException("test: stopped at " + message); };
    }

    private static Dictionary<string, string> Snapshot(string directory)
    {
        Dictionary<string, string> map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (!Directory.Exists(directory)) return map;
        foreach (string file in Directory.GetFiles(directory, "*", SearchOption.AllDirectories))
            map[file.Substring(directory.Length + 1)] = Hash(file);
        return map;
    }

    // "" when both trees hold the same files, otherwise the first difference
    private static string Differs(Dictionary<string, string> before, Dictionary<string, string> after)
    {
        foreach (KeyValuePair<string, string> file in before)
        {
            string hash;
            if (!after.TryGetValue(file.Key, out hash)) return "missing " + file.Key;
            if (hash != file.Value) return "changed " + file.Key;
        }
        foreach (string file in after.Keys)
            if (!before.ContainsKey(file)) return "added " + file;
        return "";
    }

    private static void CopyTree(string source, string destination)
    {
        Directory.CreateDirectory(destination);
        foreach (string file in Directory.GetFiles(source)) File.Copy(file, Path.Combine(destination, Path.GetFileName(file)), true);
        foreach (string folder in Directory.GetDirectories(source)) CopyTree(folder, Path.Combine(destination, Path.GetFileName(folder)));
    }

    private static string Text(string path) { return File.Exists(path) ? File.ReadAllText(path) : null; }
    private static string Local() { return FolderFor(Environment.SpecialFolder.LocalApplicationData); }
    private static string StateFile(string target) { return Path.Combine(Local(), @"MO2 Revamped Installer\state", (string)Call("TargetKey", target) + ".json"); }
    private static string Backups(string target) { return Path.Combine(Local(), @"MO2 Revamped Installer\backups", (string)Call("TargetKey", target)); }

    private static object FileOf(object state, string path)
    {
        foreach (object file in (IList)Get(state, "Files"))
            if (String.Equals((string)Get(file, "Path"), path, StringComparison.OrdinalIgnoreCase)) return file;
        return null;
    }

    private static string NxmCommand()
    {
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey command = user.OpenSubKey(@"Software\Classes\nxm\shell\open\command"))
            return command == null ? null : (string)command.GetValue("");
    }

    private static void SetNxm(string handler)
    {
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey command = user.CreateSubKey(@"Software\Classes\nxm\shell\open\command"))
            command.SetValue("", "\"" + handler + "\" \"%1\"");
    }

    private static string DisplayVersion(string target)
    {
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            return entry == null ? null : (string)entry.GetValue("DisplayVersion");
    }

    // ---- 1. the package and its list
    private static void Payload()
    {
        Exception error = Throws("ReadManifest", false);
        Expect(error != null && Contains(error.Message, "Falta el manifiesto"), "no package list: said");
        Package(false, "2.0.0", "ModOrganizer.exe", @"plugins\a.dll");
        object list = Call("ReadManifest", false);
        Expect((string)Get(list, "Version") == "2.0.0" && ((IList)Get(list, "Files")).Count == 2, "the package list is read");
        Expect(Throws("ReadManifest", true) != null, "the Elden Ring edition's list is another one");
        Expect(Throws("ValidateManifest", list) == null, "a whole list is accepted");

        string sha = Hash64("x");
        Expect(Contains(Throws("ValidateManifest", new object[] { null }).Message, "vacío"), "no list: refused");
        Expect(Contains(Throws("ValidateManifest", Manifest(0)).Message, "vacío"), "an empty list: refused");
        foreach (string bad in new[] { "", @"..\x.dll", @"C:\x.dll", @"a\\b", @"a\.\b", "a:b" })
            Expect(Contains(Throws("ValidateManifest", Manifest(1, bad, 1, sha)).Message, "ruta no válida"), "a bad path is refused: " + bad);
        Expect(Contains(Throws("ValidateManifest", Manifest(2, "a.dll", 1, sha, "A.DLL", 1, sha)).Message, "duplicada"), "the same path twice is refused");
        Expect(Contains(Throws("ValidateManifest", Manifest(-1, "a.dll", -1, sha)).Message, "datos de archivo"), "a negative size is refused");
        Expect(Contains(Throws("ValidateManifest", Manifest(1, "a.dll", 1, "abc")).Message, "datos de archivo"), "a short hash is refused");
        Expect(Contains(Throws("ValidateManifest", Manifest(1, "a.dll", 1, null)).Message, "datos de archivo"), "no hash is refused");
        Expect(Contains(Throws("ValidateManifest", Manifest(5, "a.dll", 1, sha)).Message, "no coincide"), "a total that doesn't add up is refused");

        // the package against its list
        BackgroundWorker worker = Worker();
        object one = Manifest(1, "a.dll", 1, Hash64("x"));
        resources.Clear();
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "Falta el paquete"), "no package: said");
        resources[ZipName] = ZipOf("../a.dll", "x");
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "no válida"), "a path out of the folder in the package: refused");
        resources[ZipName] = ZipOf("a.dll", "x", "A.dll", "x");
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "duplicada"), "a path twice in the package: refused");
        resources[ZipName] = ZipOf("a.dll", "x", "b.dll", "x");
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "no coinciden"), "more files than listed: refused");
        resources[ZipName] = ZipOf("b.dll", "x");
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "Falta un archivo"), "a listed file missing: refused");
        resources[ZipName] = ZipOf("a.dll", "xy");
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "Falta un archivo"), "a file of another size: refused");
        resources[ZipName] = ZipOf("a.dll", "y");
        Expect(Contains(Throws("ValidatePayload", one, worker, false).Message, "integridad"), "a file with other contents: refused");
        resources[ErZipName] = ZipOf(@"sub/a.dll", "x");
        object sub = Manifest(1, @"sub\a.dll", 1, Hash64("x"));
        ((IDisposable)Call("ValidatePayload", sub, worker, true)).Dispose();
        Expect(true, "the Elden Ring package, with its folders");
        // the Elden Ring edition: its own ZIP holds only what the complete package lacks or has
        // otherwise; the rest of its list comes from the complete package, checked by its own list
        {
            object both = Manifest(2, "unins000.exe", 1, Hash64("e"), @"sub\a.dll", 1, Hash64("x"));
            resources[ErZipName] = ZipOf("unins000.exe", "e");
            resources[ZipName] = ZipOf("unins000.exe", "g", "sub/a.dll", "x", "other.dll", "o");
            object bundle = Call("ValidatePayload", both, worker, true);
            IDictionary entries = (IDictionary)Get(bundle, "Entries");
            string own;
            using (StreamReader reader = new StreamReader(((ZipArchiveEntry)entries["unins000.exe"]).Open())) own = reader.ReadToEnd();
            Expect(own == "e" && entries.Count == 2 && entries.Contains(@"sub\a.dll"), "the edition's own uninstaller, the shared file from the complete package, nothing else");
            ((IDisposable)bundle).Dispose();
            resources[ZipName] = ZipOf("sub/a.dll", "y");
            Expect(Contains(Throws("ValidatePayload", both, worker, true).Message, "integridad"), "a shared file with other contents: refused");
            resources.Remove(ZipName);
            Expect(Contains(Throws("ValidatePayload", both, worker, true).Message, "Falta el paquete"), "no complete package to take the shared files from: said");
            resources[ErZipName] = ZipOf("unins000.exe", "e", "extra.dll", "z");
            resources[ZipName] = ZipOf("sub/a.dll", "x");
            Expect(Contains(Throws("ValidatePayload", both, worker, true).Message, "no coinciden"), "a file of the edition's ZIP its list doesn't name: refused");
            resources[ErZipName] = ZipOf("unins000.exe", "e");
            resources[ZipName] = ZipOf("other.dll", "o");
            Expect(Contains(Throws("ValidatePayload", both, worker, true).Message, "Falta un archivo"), "a listed file in neither package: refused");
            resources.Clear();
        }
        string[] many = new string[300];
        object[] listed = new object[450];
        for (int i = 0; i < 150; i++)
        {
            many[2 * i] = "f" + i + ".txt";
            many[2 * i + 1] = "x";
            listed[3 * i] = "f" + i + ".txt";
            listed[3 * i + 1] = 1;
            listed[3 * i + 2] = Hash64("x");
        }
        resources[ZipName] = ZipOf(many);
        progress.Clear();
        ((IDisposable)Call("ValidatePayload", Manifest(150, listed), worker, false)).Dispose();
        Expect(progress.Contains("Verificando paquete (150 / 150)…"), "a large package says how far its check is");

        Expect(((IList)Call("WineRuntimeCopies", new object[] { null })).Count == 0, "no list: no Wine copies");
        Expect(((IList)Call("WineRuntimeCopies", Manifest(3, @"vcruntime-wine\msvcp140.dll", 1, sha, @"vcruntime-wine\sub\x.dll", 1, sha,
            @"vcruntime-wine\readme.txt", 1, sha))).Count == 2, "a Wine DLL goes beside MO2 and in dlls\\; folders and other files don't");
        Expect(!(bool)Call("ScheduleWithWindows", P("w", "unins000.exe"), null, null, null),
            "never queue a path-based cleanup after exit");
        Expect((int)Call("InstallOrder", "mo2-revamped.install") == 0 && (int)Call("InstallOrder", "ModOrganizer.exe") == 1 &&
            (int)Call("InstallOrder", "uibase.dll") == 2, "the marker first, then the program, then the rest");
    }

    // ---- 2. atomic copies
    private static void Copies()
    {
        string file = P("w", "a", "f.txt");
        Write(file + ".mo2setup.tmp", "what a cut-short run left");
        Call("WriteBytesAtomically", Encoding.UTF8.GetBytes("one"), file);
        Expect(Text(file) == "one" && !File.Exists(file + ".mo2setup.tmp"), "written whole; the half copy of a cut-short run goes");
        string source = Write(P("w", "src.txt"), "two");
        Write(file + ".mo2setup.tmp", "left");
        Call("CopyFileAtomically", source, file, Hash(source), true, false);
        Expect(Text(file) == "two" && Text(file + ".mo2setup.tmp") == "left", "copied over the earlier file");
        Call("CopyFileAtomically", source, P("w", "b", "new.txt"), Hash(source), false, false);
        Expect(Text(P("w", "b", "new.txt")) == "two", "copied into a new folder");
        string edit = Write(P("w", "edit.txt"), "keep this edit");
        Expect(Throws("CopyFileAtomically", source, edit, Hash(source), false, false) != null &&
               Text(edit) == "keep this edit", "exporting a recovered edit never overwrites another edit");
        string badCopy = P("w", "bad-copy.txt");
        Expect(Throws("CopyFileAtomically", source, badCopy, Hash(edit), false, false) != null &&
               !File.Exists(badCopy), "exporting a recovered edit still checks the original hash");
        byte[] zip = ZipOf("e.txt", "three");
        using (ZipArchive archive = new ZipArchive(new MemoryStream(zip), ZipArchiveMode.Read))
        {
            Write(file + ".mo2setup.tmp", "left");
            Expect(Throws("WriteZipEntry", archive.Entries[0], file, Hash(source)) != null, "reject a wrong digest");
            Expect(Text(file) == "two" && !File.Exists(file + ".mo2setup.tmp"), "a failed verification preserves the old file");
            Call("WriteZipEntry", archive.Entries[0], file, Hash(Write(P("w", "expected.txt"), "three")));
            Expect(Text(file) == "three" && !File.Exists(file + ".mo2setup.tmp"), "a package file replaces the earlier one");
            // open by a program that lets it be deleted only: Windows can't swap it, so it is deleted and moved
            using (new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Delete))
                Call("WriteBytesAtomically", Encoding.UTF8.GetBytes("four"), file);
            Expect(Text(file) == "four", "a file Windows won't swap is replaced all the same");
            using (Lock(file))
                Expect(Throws("WriteZipEntry", archive.Entries[0], file, null) != null, "a file in use: the copy fails");
            Expect(Text(file) == "four", "and the file stays as it was");
        }
    }

    // ---- 3. the data a migration copies and the ModOrganizer.ini it writes
    private static object Migration(string data, bool all, params string[] approvedRoots)
    {
        object request = Req(P("m", "unused"), "Migrate");
        Set(request, "SourceDataDirectory", data);
        if (approvedRoots.Length > 0) Set(request, "ApprovedMigrationRoots", approvedRoots);
        foreach (string option in new[] { "CopyProfiles", "CopyMods", "CopyDownloads", "CopyOverwrite", "CopySettings", "CopyCategories" })
            Set(request, option, all);
        return request;
    }

    private static string SourceData(string data)
    {
        string elsewhere = Path.Combine(Path.GetDirectoryName(data), "elsewhere mods");
        Environment.SetEnvironmentVariable("MO2R_TEST_DOWNLOADS", Path.Combine(data, "dl"));
        Write(Path.Combine(data, "ModOrganizer.ini"), "[General]\r\ngameName=Skyrim Special Edition\r\n[Settings]\r\n; a comment\r\n" +
            "mod_directory=\"" + elsewhere.Replace('\\', '/') + "/\"\r\ndownload_directory=%MO2R_TEST_DOWNLOADS%\r\nprofiles_directory=profiles\r\n" +
            "language=es\r\n[Plugins]\r\nmod_directory=not a setting\r\n");
        Write(Path.Combine(elsewhere, @"A\a.esp"), "mod a");
        Write(Path.Combine(elsewhere, @"B\textures\t.dds"), "mod b");
        Write(Path.Combine(data, @"dl\A.7z"), "archive");
        Write(Path.Combine(data, @"profiles\Default\modlist.txt"), "+A");
        Write(Path.Combine(data, @"overwrite\o.txt"), "generated");
        Write(Path.Combine(data, "categories.dat"), "1|x");
        Write(Path.Combine(data, "nexuscatmap.dat"), "1|1");
        Write(Path.Combine(data, @"Elden Ring Shared Saves\ER0000.sl2"), "save");
        Write(Path.Combine(data, "eldenring_mo2_launch_methods.json"), "{}");
        string outside = Path.Combine(Path.GetDirectoryName(data), "outside");
        Write(Path.Combine(outside, "o.esp"), "outside");
        Junction(Path.Combine(elsewhere, "linked"), outside);
        return elsewhere;
    }

    private static void MigrationData()
    {
        string data = P("m", "data");
        string elsewhere = SourceData(data);
        if (!Symlink(P("m", "elsewhere mods", @"A\linked.esp"), P("m", "outside", "o.esp"))) log.WriteLine("note: no file symbolic link (developer mode off)");
        IList copies = (IList)Call("EnumerateMigrationFiles", Migration(data, true, elsewhere));
        List<string> names = new List<string>();
        foreach (object copy in copies) names.Add((string)Get(copy, "RelativePath"));
        string[] expected = { @"profiles\Default\modlist.txt", @"Elden Ring Shared Saves\ER0000.sl2", @"mods\A\a.esp", @"mods\B\textures\t.dds",
            @"downloads\A.7z", @"overwrite\o.txt", "ModOrganizer.ini", "eldenring_mo2_launch_methods.json", "categories.dat", "nexuscatmap.dat" };
        Expect(names.Count == expected.Length && expected.All(name => names.Contains(name)), "every selected file, from where the instance keeps it: " + String.Join(", ", names));
        Expect(!names.Any(name => name.Contains("linked") || name.Contains("o.esp")), "nothing through a link");
        object ini = null;
        foreach (object copy in copies) if ((string)Get(copy, "RelativePath") == "ModOrganizer.ini") ini = copy;
        string text = Encoding.UTF8.GetString((byte[])Get(ini, "Data"));
        Expect(Contains(text, "mod_directory=%BASE_DIR%/mods") && Contains(text, "download_directory=%BASE_DIR%/downloads") &&
            !Contains(text, "elsewhere") && !Contains(text, "MO2R_TEST") && !Contains(text, "profiles_directory=profiles"),
            "the copied settings point at the new folder's data: " + text);
        Expect(Contains(text, "gameName=Skyrim Special Edition") && Contains(text, "language=es") && Contains(text, "; a comment") &&
            Contains(text, "[Plugins]\r\nmod_directory=not a setting"), "everything else stays, other sections too");
        Expect(((IList)Call("EnumerateMigrationFiles", Migration(data, false))).Count == 0, "nothing selected: nothing copied");

        // the mods not copied: the copied settings point at them where they are
        object inPlace = Migration(data, true, elsewhere);
        Set(inPlace, "CopyMods", false);
        names.Clear();
        ini = null;
        foreach (object copy in (IList)Call("EnumerateMigrationFiles", inPlace))
        {
            names.Add((string)Get(copy, "RelativePath"));
            if ((string)Get(copy, "RelativePath") == "ModOrganizer.ini") ini = copy;
        }
        text = Encoding.UTF8.GetString((byte[])Get(ini, "Data"));
        Expect(!names.Any(name => name.StartsWith(@"mods\", StringComparison.Ordinal)) &&
            Contains(text, "\r\nmod_directory=" + P("m", "elsewhere mods").Replace('\\', '/') + "\r\n") &&
            Contains(text, "download_directory=%BASE_DIR%/downloads") && !Contains(text, "MO2R_TEST"),
            "mods not copied: the new instance uses the original mods folder, the rest its own: " + text);
        string noMods = P("m", "no-mods");
        Write(Path.Combine(noMods, "ModOrganizer.ini"), "[Settings]\r\nmod_directory=" + P("m", "gone").Replace('\\', '/') + "\r\n");
        object noModsRequest = Migration(noMods, true);
        Set(noModsRequest, "CopyMods", false);
        foreach (object copy in (IList)Call("EnumerateMigrationFiles", noModsRequest))
            if ((string)Get(copy, "RelativePath") == "ModOrganizer.ini") text = Encoding.UTF8.GetString((byte[])Get(copy, "Data"));
        Expect(Contains(text, "mod_directory=%BASE_DIR%/mods") && !Contains(text, "gone"), "no mods folder at the source: the new instance's own");
        Expect((string)Call("QtIniPath", @"D:\Mods, old\") == "\"D:/Mods, old\"" && (string)Call("QtIniPath", @"D:\a;b") == "\"D:/a;b\"" &&
            (string)Call("QtIniPath", @"D:\a=b") == "\"D:/a=b\"" && (string)Call("QtIniPath", @"D:\") == "D:/" &&
            (string)Call("QtIniPath", @"C:\Juegos\Mods ñ") == "C:/Juegos/Mods ñ", "a path as Qt writes it: quoted when a comma, a semicolon or = would cut it");

        // the shared saves where earlier builds kept them, beside a customised profiles folder
        string legacy = P("m", "legacy");
        Write(Path.Combine(legacy, "ModOrganizer.ini"), "[Settings]\r\nbase_directory=" + legacy.Replace('\\', '/') + "\r\nprofiles_directory=%BASE_DIR%/custom/profiles\r\n");
        Write(Path.Combine(legacy, @"custom\profiles\P\modlist.txt"), "+");
        Write(Path.Combine(legacy, @"custom\Nightreign Shared Saves\NR0000.sl2"), "old save");
        Directory.CreateDirectory(Path.Combine(legacy, "Nightreign Shared Saves"));
        names.Clear();
        foreach (object copy in (IList)Call("EnumerateMigrationFiles", Migration(legacy, true))) names.Add((string)Get(copy, "RelativePath"));
        Expect(names.Contains(@"Nightreign Shared Saves\NR0000.sl2") && names.Contains(@"profiles\P\modlist.txt"), "saves where earlier builds kept them: " + String.Join(", ", names));

        // the window's quick answer
        foreach (string option in new[] { "CopyProfiles", "CopyMods", "CopyDownloads", "CopyOverwrite", "CopySettings", "CopyCategories" })
        {
            object one = Migration(data, false);
            Set(one, option, true);
            Expect((bool)Call("HasSelectedMigrationData", one), "something to copy: " + option);
        }
        string saves = P("m", "saves-only");
        Write(Path.Combine(saves, @"Elden Ring Shared Saves Backups\b.sl2"), "backup");
        object savesOnly = Migration(saves, false);
        Set(savesOnly, "CopyProfiles", true);
        Expect((bool)Call("HasSelectedMigrationData", savesOnly), "only saves: something to copy");
        string nothing = P("m", "nothing");
        Directory.CreateDirectory(Path.Combine(nothing, "mods", "empty"));
        Junction(Path.Combine(nothing, "mods", "link"), P("m", "outside"));
        Write(Path.Combine(nothing, "nexuscatmap.dat"), "1|1");
        object none = Migration(nothing, true);
        Set(none, "CopyCategories", false);
        Expect(!(bool)Call("HasSelectedMigrationData", none), "only empty folders and links: nothing to copy");
        // a downloads folder that is itself a link is used where it is
        Junction(Path.Combine(nothing, "downloads"), P("m", "outside"));
        Expect((bool)Call("HasSelectedMigrationData", none), "a linked downloads folder: used in place, so something");
        Set(none, "CopyDownloads", false);
        Expect(!(bool)Call("HasSelectedMigrationData", none), "unless downloads aren't chosen");
        Set(none, "CopyDownloads", true);
        Set(none, "CopyCategories", true);
        Expect((bool)Call("HasSelectedMigrationData", none), "the categories alone: something to copy");
        Write(Path.Combine(nothing, @"mods\empty\deep\x.esp"), "x");
        Set(none, "CopyCategories", false);
        Expect((bool)Call("HasSelectedMigrationData", none), "a file deep in a folder: something to copy");
        Set(none, "SourceDataDirectory", null);
        Expect(!(bool)Call("HasSelectedMigrationData", none), "no source: nothing");

        // ModOrganizer.ini's shapes
        string iniPath = Write(P("m", "ini", "end.ini"), "[General]\r\nx=1\r\n[Settings]\r\nbase_directory=D:/old\r\ncache_directory = D:/cache\r\n");
        text = Encoding.UTF8.GetString((byte[])Call("MakePortableIni", iniPath, null, null));
        Expect(text == "[General]\r\nx=1\r\n[Settings]\r\nprofiles_directory=%BASE_DIR%/profiles\r\nmod_directory=%BASE_DIR%/mods\r\n" +
            "download_directory=%BASE_DIR%/downloads\r\noverwrite_directory=%BASE_DIR%/overwrite\r\ncache_directory=%BASE_DIR%/cache\r\n",
            "settings last: the folders at its end: " + text);
        iniPath = Write(P("m", "ini", "none.ini"), "[General]\r\nx=1");
        text = Encoding.UTF8.GetString((byte[])Call("MakePortableIni", iniPath, null, null));
        Expect(text.StartsWith("[General]\r\nx=1\r\n[Settings]\r\nprofiles_directory=", StringComparison.Ordinal), "no settings: added");
        Expect(Call("ReadIniSetting", P("m", "ini", "missing.ini"), "x") == null, "no file: no setting");
        iniPath = Write(P("m", "ini", "read.ini"), "x=outside\r\n[Settings]\r\n\r\n#x=comment\r\n=empty\r\nnoequals\r\nx = \"C:/a b\" \r\n");
        Expect((string)Call("ReadIniSetting", iniPath, "x") == "C:/a b" && Call("ReadIniSetting", iniPath, "y") == null, "a setting of the section, quotes off");
        Expect(PathsEqual((string)Call("ResolveIniPath", "sub", P("m"), P("x")), P("m", "sub")) && PathsEqual((string)Call("ResolveIniPath", "sub", "relbase", P("x")), P("x", "relbase", "sub")), "a relative folder is below the base, a relative base below the data");
    }

    // The window asks about the selected folders before the actual copy.
    // Keep every source, including the two external mod roots, in the test.
    private static void MigrationApprovals()
    {
        string data = P("approval", "instance");
        string first = P("approval", "mods 1");
        string next = P("approval", "mods 2");
        string downloads = P("approval", "archives");
        string ini = Path.Combine(data, "ModOrganizer.ini");
        string target = P("approval", "new");
        Expect(PathsEqual((string)Call("CanonicalMigrationPath", @".\profiles", data), Path.Combine(data, "profiles")) &&
            PathsEqual((string)Call("CanonicalMigrationPath", first, null), first), "local migration paths are normalized");
        // Pure path classification, never open these names or look for a server.
        foreach (string unsupported in new[] { "C:mods", @"\mods", @"\\host\share", @"\\?\C:\mods", @"C:\" })
            Expect(Throws("CanonicalMigrationPath", unsupported, data) is InvalidOperationException,
                "migration needs a local folder with an unambiguous base: " + unsupported);
        Expect(Throws("CanonicalMigrationPath", "mods", null) is InvalidOperationException,
            "a relative migration folder needs a base");
        Action<string> configure = folder => Write(ini, "[Settings]\r\nmod_directory=" +
            folder.Replace('\\', '/') + "\r\ndownload_directory=" + downloads.Replace('\\', '/') + "\r\n");
        Write(Path.Combine(first, @"First\one.esp"), "one");
        Write(Path.Combine(next, @"Second\two.esp"), "two");
        Write(Path.Combine(downloads, "archive.7z"), "download");
        Write(Path.Combine(data, @"profiles\Default\modlist.txt"), "+Second");
        configure(first);

        object request = Migration(data, false);
        Set(request, "TargetDirectory", target);
        Set(request, "InstanceKind", Kind("Portable"));
        Set(request, "SourceInstallDirectory", P("approval", "old MO2"));
        Set(request, "CopyProfiles", true);
        Func<string[]> roots = () => (string[])Call("ExternalMigrationRoots", request);
        Expect(roots().Length == 0, "only local profiles selected, no external folders requested");
        Set(request, "CopyMods", true);
        string[] selected = roots();
        Expect(selected.Length == 1 && PathsEqual(selected[0], first),
            "only the selected external mods folder needs approval");
        Expect((bool)Call("HasSelectedMigrationData", request), "selection preview needs no approval");
        Expect(Throws("EnumerateMigrationFiles", request) is UnauthorizedAccessException && !Directory.Exists(target),
            "an external folder awaits approval before the copy");
        Set(request, "ApprovedMigrationRoots", new[] { first });
        IList copies = (IList)Call("EnumerateMigrationFiles", request);
        Expect(copies.Cast<object>().Any(item => (string)Get(item, "RelativePath") == @"mods\First\one.esp"),
            "the explicitly approved mods folder supplies the selected file");

        configure(next);
        selected = roots();
        Expect(selected.Length == 1 && PathsEqual(selected[0], next), "the preview follows a new setting");
        Expect(Throws("EnumerateMigrationFiles", request) is UnauthorizedAccessException && !Directory.Exists(target),
            "a changed setting needs a new approval");
        Set(request, "CopyDownloads", true);
        selected = roots();
        Expect(selected.Length == 2 && selected.Any(path => PathsEqual(path, next)) &&
            selected.Any(path => PathsEqual(path, downloads)), "both selected external folders are named");
        Set(request, "ApprovedMigrationRoots", new[] { next, downloads });
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(request), "Success") &&
            Text(Path.Combine(target, @"mods\Second\two.esp")) == "two" &&
            Text(Path.Combine(target, @"downloads\archive.7z")) == "download" &&
            Text(Path.Combine(target, @"profiles\Default\modlist.txt")) == "+Second" &&
            !Directory.Exists(Path.Combine(target, @"mods\First")), "only the current approved sources were copied");
        Expect(Text(Path.Combine(first, @"First\one.esp")) == "one" &&
            Text(Path.Combine(next, @"Second\two.esp")) == "two" &&
            Text(Path.Combine(downloads, "archive.7z")) == "download", "migration preserves all original files");
    }

    // ---- 4. what goes back after a failed run or a restore
    private static object Entry(string path, bool existedBefore, string installed, string original)
    {
        object file = New("InstallFileState");
        Set(file, "Path", path);
        Set(file, "ExistedBefore", existedBefore);
        Set(file, "InstalledSha256", installed);
        Set(file, "OriginalSha256", original);
        return file;
    }

    private static object Restorable(string target, string backup, params object[] files)
    {
        object state = New("InstallState");
        Set(state, "TargetDirectory", target);
        Set(state, "BackupDirectory", backup);
        Set(state, "Status", "Failed");
        IList list = ListOf("InstallFileState");
        foreach (object file in files) list.Add(file);
        Set(state, "Files", list);
        Set(state, "ShortcutPaths", new List<string>());
        return state;
    }

    private static List<string> Restore(object state, bool preserveUserData, bool uninstallMode, out bool deferred)
    {
        object[] args = { state, false, preserveUserData, false, uninstallMode, null, Worker(), false };
        List<string> notes = (List<string>)Call("RestoreFiles", args);
        deferred = (bool)args[7];
        return notes;
    }

    private static void RestoreFilesGroup()
    {
        bool deferred;
        string target = P("r", "t");
        string backup = P("r", "backup");
        Write(Path.Combine(target, "kept.dll"), "user changed it");
        Write(Path.Combine(target, "same.dll"), "earlier");
        Write(Path.Combine(target, "new.dll"), "installed");
        Write(Path.Combine(target, "folder.dll", "x"), "a folder in its place");
        Write(Path.Combine(target, "held.dll"), "installed");
        Write(Path.Combine(target, "held.dll.mo2setup.tmp"), "half");
        Write(Path.Combine(target, "nocopy.dll"), "installed");
        Write(Path.Combine(target, "badcopy.dll"), "installed");
        Write(Path.Combine(target, "plugins", "deep", "gone.dll"), "installed");
        Write(Path.Combine(backup, "back.dll"), "earlier");
        Write(Path.Combine(backup, "badcopy.dll"), "not the earlier one");
        object state = Restorable(target, backup,
            Entry(@"..\escape.dll", true, null, null),
            Entry("kept.dll", false, Hash64("installed"), null),
            Entry("same.dll", true, Hash64("installed"), Hash64("earlier")),
            Entry("new.dll", false, Hash64("installed"), null),
            Entry("folder.dll", false, Hash64("installed"), null),
            Entry("back.dll", true, Hash64("installed"), Hash64("earlier")),
            Entry("nocopy.dll", true, Hash64("installed"), Hash64("earlier")),
            Entry("badcopy.dll", true, Hash64("installed"), Hash64("earlier")),
            Entry("missing.dll", false, Hash64("installed"), null),
            Entry(@"plugins\deep\gone.dll", false, Hash64("installed"), null),
            Entry("held.dll", false, Hash64("installed"), null));
        List<string> notes;
        string all;
        using (Lock(Path.Combine(target, "held.dll.mo2setup.tmp")))
            notes = Restore(state, false, false, out deferred);
        all = String.Join("; ", notes);
        Expect(Contains(all, "escape.dll") && Contains(all, "kept.dll (modificado") && Contains(all, "folder.dll (hay una carpeta") &&
            Contains(all, "nocopy.dll (copia ausente") && Contains(all, "badcopy.dll (la copia no coincide"), "what can't go back is named: " + all);
        Expect(Text(Path.Combine(target, "kept.dll")) == "user changed it" && Text(Path.Combine(target, "same.dll")) == "earlier" &&
            Text(Path.Combine(target, "back.dll")) == "earlier" && Text(Path.Combine(target, "badcopy.dll")) == "installed", "the user's change stays, the earlier files come back");
        Expect(!File.Exists(Path.Combine(target, "new.dll")) && !Directory.Exists(Path.Combine(target, "plugins")) && !File.Exists(Path.Combine(target, "held.dll")),
            "what the run added goes, with the folders it leaves empty");
        Expect(File.Exists(Path.Combine(target, "held.dll.mo2setup.tmp")), "a half copy in use stays");
        Expect(Directory.Exists(Path.Combine(target, "folder.dll")), "a folder is never removed for a file");

        // Python's caches beside the plugins: Python writes them again by itself, so a changed one isn't the user's
        target = P("r", "py");
        backup = P("r", "py-backup");
        Write(Path.Combine(target, @"plugins\__pycache__\FNISTool.cpython-312.opt-2.pyc"), "Python wrote it again");
        Write(Path.Combine(target, @"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc"), "Python wrote it again");
        Write(Path.Combine(backup, @"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc"), "earlier cache");
        Write(Path.Combine(target, @"plugins\loose.pyc"), "changed");
        state = Restorable(target, backup,
            Entry(@"plugins\__pycache__\FNISTool.cpython-312.opt-2.pyc", false, null, null),
            Entry(@"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc", true, Hash64("installed"), Hash64("earlier cache")),
            Entry(@"plugins\loose.pyc", false, Hash64("installed"), null));
        notes = Restore(state, true, true, out deferred);
        all = String.Join("; ", notes);
        Expect(notes.Count == 1 && Contains(all, @"loose.pyc (modificado") && !File.Exists(Path.Combine(target, @"plugins\__pycache__\FNISTool.cpython-312.opt-2.pyc")) &&
            Text(Path.Combine(target, @"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc")) == "earlier cache",
            "a cache Python wrote again goes (or its earlier copy comes back); a .pyc outside one is still the user's: " + all);
        Expect((bool)Call("IsPythonCache", @"a\__pycache__\b.pyc") && !(bool)Call("IsPythonCache", @"__pycache__\b.py") && !(bool)Call("IsPythonCache", "b.pyc") &&
            !(bool)Call("IsPythonCache", @"mods\m\__pycache__\b.pyc") && !(bool)Call("IsPythonCache", (string)null), "what counts as Python's cache");

        // without a backup; the portable marker of kept data; the data kept
        target = P("r", "p");
        Write(Path.Combine(target, "ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(target, "old.dll"), "installed");
        Write(Path.Combine(target, @"mods\m\m.esp"), "installed");
        object marker = Entry("portable.txt", false, Hash64(""), null);
        Set(marker, "IsPortableMarker", true);
        object data = Entry(@"mods\m\m.esp", false, Hash64("installed"), null);
        object userData = Entry("notes.txt", false, Hash64("installed"), null);
        Set(userData, "IsUserData", true);
        state = Restorable(target, "", marker, data, userData, Entry("old.dll", true, Hash64("installed"), Hash64("earlier")));
        notes = Restore(state, true, false, out deferred);
        Expect(File.Exists(Path.Combine(target, "portable.txt")) && File.Exists(Path.Combine(target, @"mods\m\m.esp")) &&
            Contains(String.Join("; ", notes), "old.dll (sin copia"), "kept data: its marker is put back, its files stay; no backup: said");

        // the running uninstaller's own file (a restore of the uninstaller run from the installation)
        target = P("r", "u");
        backup = P("r", "u-backup");
        Write(Path.Combine(target, "unins000.exe"), "installed");
        Write(Path.Combine(target, "helper.exe"), "installed");
        Write(Path.Combine(backup, "unins000.exe"), "earlier");
        Call("HoldUninstaller", Path.Combine(target, "unins000.exe"), 1);
        state = Restorable(target, backup, Entry("unins000.exe", true, Hash64("installed"), Hash64("earlier")));
        notes = Restore(state, false, false, out deferred);
        Expect(deferred && notes.Count == 0 && scheduled.Count == 1, "its earlier copy goes back once it closes");
        scheduleResult = false;
        notes = Restore(state, false, false, out deferred);
        Expect(!deferred && Contains(String.Join("; ", notes), "no pudo programar su sustitución"), "Windows can't queue it: said");
        state = Restorable(target, backup, Entry("unins000.exe", false, Hash64("installed"), null));
        notes = Restore(state, false, false, out deferred);
        Expect(Contains(String.Join("; ", notes), "no pudo programar su retirada") && File.Exists(Path.Combine(target, "unins000.exe")), "nor its removal: said, it stays");
        scheduleResult = true;
        scheduled.Clear();
        notes = Restore(state, false, false, out deferred);
        Expect(deferred && scheduled.Count == 1, "its removal is queued");

        // an uninstall run from inside: the earlier copy comes back when it closes
        scheduled.Clear();
        object owned = Entry("unins000.exe", true, Hash64("installed"), Hash64("earlier"));
        state = Restorable(target, backup, Entry(@"..\bad.exe", true, null, null), owned, Entry("helper.exe", false, Hash64("installed"), null));
        notes = Restore(state, false, true, out deferred);
        Expect(deferred && scheduled.Count == 1 && !File.Exists(Path.Combine(target, "helper.exe")), "uninstalled; the running uninstaller queued with its earlier copy");
        Write(Path.Combine(target, "helper.exe"), "installed");
        scheduleResult = false;
        notes = Restore(state, false, true, out deferred);
        Expect(Contains(String.Join("; ", notes), "unins000.exe (Windows no pudo programar su retirada"), "and when Windows can't queue it: said");
        scheduleResult = true;
        Call("HoldUninstaller", null, 0);

        // the shortcuts it made
        target = P("r", "s");
        Write(Path.Combine(target, "ModOrganizer.exe"), "x");
        string desktop = FolderFor(Environment.SpecialFolder.DesktopDirectory);
        Shortcut(Path.Combine(desktop, "R1.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Shortcut(Path.Combine(desktop, "R2.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Shortcut(Path.Combine(desktop, "Other.lnk"), P("r", "other.exe"));
        state = Restorable(target, "");
        Set(state, "ShortcutPaths", new List<string> { Path.Combine(desktop, "R1.lnk"), Path.Combine(desktop, "R2.lnk"), Path.Combine(desktop, "Other.lnk"), Path.Combine(desktop, "Gone.lnk") });
        using (Lock(Path.Combine(desktop, "R2.lnk")))
            notes = Restore(state, false, false, out deferred);
        Expect(!File.Exists(Path.Combine(desktop, "R1.lnk")) && File.Exists(Path.Combine(desktop, "Other.lnk")) && Contains(String.Join("; ", notes), "R2.lnk"),
            "its shortcuts go, another program's stays, one in use is named");
        File.Delete(Path.Combine(desktop, "R2.lnk"));
        File.Delete(Path.Combine(desktop, "Other.lnk"));

        // the identity files last
        target = P("r", "id");
        foreach (string name in new[] { "portable.txt", "MO2-Revamped.install", "unins000.exe", "ModOrganizer.exe" })
            Write(Path.Combine(target, name), "x");
        File.SetAttributes(Path.Combine(target, "unins000.exe"), FileAttributes.ReadOnly);
        notes = new List<string>();
        using (Lock(Path.Combine(target, "MO2-Revamped.install")))
            Call("RemoveIdentityFilesLast", target, notes, false, true);
        Expect(notes.Count == 2 && Contains(notes[0], "MO2-Revamped.install") && Contains(notes[1], "para poder repetir") &&
            File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !File.Exists(Path.Combine(target, "portable.txt")), "one in use: the rest stays to repeat it");
        notes.Clear();
        Call("RemoveIdentityFilesLast", target, notes, false, false);
        Expect(notes.Count == 0 && !File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !File.Exists(Path.Combine(target, "unins000.exe")), "then they go, read-only too");

        Expect(!(bool)Call("HasKeptData", P("r", "none")) && !(bool)Call("HasKeptData", " "), "no folder: no kept data");
        target = P("r", "kept");
        Directory.CreateDirectory(Path.Combine(target, "mods"));
        Expect(!(bool)Call("HasKeptData", target), "an empty mods folder isn't data");
        Write(Path.Combine(target, @"Elden Ring Shared Saves\ER0000.sl2"), "save");
        Expect((bool)Call("HasKeptData", target), "a save is");
        string closed = P("r", "closed");
        Write(Path.Combine(closed, @"mods\x\m.esp"), "x");
        Deny(Path.Combine(closed, "mods"));
        Expect(!(bool)Call("HasKeptData", closed) && !(bool)Call("HasEntries", Path.Combine(closed, "mods")), "a data folder that can't be read: none");
        Allow(Path.Combine(closed, "mods"));
        Write(Path.Combine(target, "ModOrganizer.exe"), "x");
        Expect(!(bool)Call("HasKeptData", target), "with MO2 still there it's an installation");
        Expect((bool)Call("IsMigrationDataPath", "/mods/x") && (bool)Call("IsMigrationDataPath", "nexuscatmap.dat") && !(bool)Call("IsMigrationDataPath", " ") &&
            !(bool)Call("IsMigrationDataPath", @"plugins\x"), "what counts as migrated data");
    }

    // ---- 5. the install folder's permissions
    private static readonly SecurityIdentifier Administrators = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
    private static readonly SecurityIdentifier Users = new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null);

    private static bool Limited(string folder)
    {
        DirectorySecurity security = Directory.GetAccessControl(folder);
        return security.AreAccessRulesProtected && Administrators.Equals(security.GetOwner(typeof(SecurityIdentifier)));
    }

    private static void Permissions()
    {
        string target = P("p", "inst");
        Write(Path.Combine(target, @"plugins\a.dll"), "x");
        string outside = P("p", "outside");
        Write(Path.Combine(outside, "mod.esp"), "x");
        Junction(Path.Combine(target, "mods"), outside);
        DirectorySecurity before = Directory.GetAccessControl(outside);
        string outsideRules = before.GetSecurityDescriptorSddlForm(AccessControlSections.Access | AccessControlSections.Owner);
        Call("RestrictInstallFolder", target, Worker());
        Expect(Limited(target), "the folder gets its own rules, Administrators as owner");
        Expect(!Directory.GetAccessControl(Path.Combine(target, "plugins")).AreAccessRulesProtected, "what is inside only inherits them");
        Expect(Directory.GetAccessControl(outside).GetSecurityDescriptorSddlForm(AccessControlSections.Access | AccessControlSections.Owner) == outsideRules,
            "a folder a link inside points to keeps its own permissions");
        bool usersRead = false;
        foreach (FileSystemAccessRule rule in Directory.GetAccessControl(target).GetAccessRules(true, false, typeof(SecurityIdentifier)))
            if (Users.Equals(rule.IdentityReference) && (rule.FileSystemRights & FileSystemRights.Write) == 0) usersRead = true;
        Expect(usersRead, "the other users read and run, nothing more");
        Call("RestrictInstallFolder", target, Worker());
        Expect(Limited(target), "already limited: left as it is");
        // a rule that lets the other users write opens it again
        DirectorySecurity open = Directory.GetAccessControl(target);
        open.AddAccessRule(new FileSystemAccessRule(Users, FileSystemRights.Modify, InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit, PropagationFlags.None, AccessControlType.Allow));
        Directory.SetAccessControl(target, open);
        Call("RestrictInstallFolder", target, Worker());
        bool usersWrite = false;
        foreach (FileSystemAccessRule rule in Directory.GetAccessControl(target).GetAccessRules(true, false, typeof(SecurityIdentifier)))
            if (Users.Equals(rule.IdentityReference) && (rule.FileSystemRights & FileSystemRights.WriteData) != 0) usersWrite = true;
        Expect(!usersWrite, "and is limited again");

        // many files: the count goes to the progress; one it can't change is counted
        string big = P("p", "big");
        for (int i = 0; i < 2001; i++) Write(Path.Combine(big, (i / 500).ToString(), i + ".txt"), "");
        string stuck = Path.Combine(big, "0", "0.txt");
        FileSecurity deny = File.GetAccessControl(stuck);
        deny.AddAccessRule(new FileSystemAccessRule(new SecurityIdentifier(WellKnownSidType.WorldSid, null), FileSystemRights.TakeOwnership | FileSystemRights.ChangePermissions, AccessControlType.Deny));
        File.SetAccessControl(stuck, deny);
        progress.Clear();
        Call("RestrictInstallFolder", big, Worker());
        Expect(progress.Contains("Protegiendo la carpeta de la instalación (2000)…"), "a large folder says how far it is");
        Expect(Limited(big), "and is limited");

        // the ones it leaves as they are
        string plain = P("p", "plain");
        Directory.CreateDirectory(plain);
        Call("RestrictInstallFolder", @"\\server\share\MO2", Worker());
        Call("RestrictInstallFolder", "Q|:\\bad", Worker());
        sessionUser = "SYSTEM";
        sessionDomain = "NT AUTHORITY";
        Call("RestrictInstallFolder", plain, Worker());
        Expect(!Limited(plain), "a silent run as SYSTEM: no account to give it to, left as it is");
        sessionUser = "mo2r-no-such-user-" + Guid.NewGuid().ToString("N").Substring(0, 8);
        sessionDomain = "";
        Call("RestrictInstallFolder", plain, Worker());
        Expect(!Limited(plain), "an account Windows doesn't know: left as it is");
        sessionUser = "";
        sessionDomain = null;
        Call("RestrictInstallFolder", plain, Worker());
        Expect(Limited(plain), "no session user: the account running the setup");
        sessionUser = null;
        Call("RestrictInstallFolder", P("p", "missing"), Worker());
        Expect(!Directory.Exists(P("p", "missing")), "a folder that isn't there: nothing made");
    }

    // ---- 6. records, cut-short runs, the checks before an install
    private static void Records()
    {
        string target = P("s", "inst");
        Directory.CreateDirectory(target);
        Expect(Call("LoadState", " ") == null && Call("LoadState", target) == null, "no record");
        Write(StateFile(target), "{ not json");
        Expect(Call("LoadState", target) == null, "a damaged record: none");
        Write(StateFile(target), "{\"TargetDirectory\":\"" + P("s", "other").Replace("\\", "\\\\") + "\",\"Files\":[]}");
        Expect(Call("LoadState", target) == null, "a record of another folder: none");
        File.Delete(StateFile(target));
        string legacy = Path.Combine(Local(), @"MO2 Fork Installer\state", (string)Call("TargetKey", target) + ".json");
        Write(legacy, "{\"TargetDirectory\":\"" + target.Replace("\\", "\\\\") + "\",\"Status\":\"Completed\",\"Files\":[]}");
        Expect(Call("LoadState", target) != null, "the record of the setup's earlier name");
        Call("DeleteState", target);
        Expect(!File.Exists(legacy), "and it goes with the record");

        // an update that didn't end
        string backup = Path.Combine(Backups(target), "1");
        Write(Path.Combine(backup, "uibase.dll"), "earlier");
        object entry = Entry("uibase.dll", true, null, null);
        object state = Restorable(target, backup, Entry(@"..\bad.dll", true, null, null), Entry("data.txt", true, null, null), Entry("absent.dll", true, null, null), entry);
        Set(FileOf(state, "data.txt"), "IsUserData", true);
        foreach (string status in new[] { "Preparing", "Installing", "RollingBack", "Failed", "Restoring", "RestoreNeedsAttention" })
        {
            Set(state, "Status", status);
            Expect((bool)Call("IsUnfinishedUpdate", state, target), "unfinished: " + status);
        }
        Set(state, "Status", "Completed");
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "a finished one isn't");
        Set(state, "Status", null);
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "nor one without a status");
        Set(state, "Status", "Installing");
        Expect(!(bool)Call("IsUnfinishedUpdate", null, target), "no record isn't");
        Set(state, "BackupDirectory", P("s", "elsewhere"));
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "a backup elsewhere isn't this folder's");
        Set(state, "BackupDirectory", Path.Combine(Backups(target), "2"));
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "a backup that is gone: nothing to restore");
        Set(state, "BackupDirectory", backup);
        Set(entry, "ExistedBefore", false);
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "a backup without the earlier files: nothing to restore");
        Set(state, "BackupDirectory", "");
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "no backup: not an update");

        object marker = Call("MarkerState", target, "portable.txt", true);
        Expect(!(bool)Get(marker, "ExistedBefore") && (bool)Get(marker, "IsPortableMarker"), "a marker that isn't there is the setup's");
        Write(Path.Combine(target, "portable.txt"), "");
        marker = Call("MarkerState", target, "portable.txt", true);
        Expect((bool)Get(marker, "ExistedBefore") && (string)Get(marker, "OriginalSha256") == Hash64(""), "one kept data had stays the data's");
        Expect(!(bool)Get(Call("MarkerState", target, "portable.txt", false), "ExistedBefore"), "on a new installation it is the setup's");

        Expect((bool)Call("IsDriveRoot", @"C:\") && (bool)Call("IsDriveRoot", @"\\server\share") && (bool)Call("IsDriveRoot", "a|b") &&
            !(bool)Call("IsDriveRoot", target), "a drive's root");

        // a failed new installation clears up after itself
        string made = P("s", "made", "a", "b");
        Directory.CreateDirectory(made);
        state = Restorable(made, "", Entry("left.dll", false, null, null), Entry("user.txt", false, null, null), Entry("before.dll", true, null, null));
        Set(FileOf(state, "user.txt"), "IsUserData", true);
        Call("SaveState", state);
        Write(Path.Combine(made, "left.dll"), "x");
        Call("CleanUpFailedNewInstallation", made, P("s", "made"));
        Expect(Call("LoadState", made) != null && File.Exists(Path.Combine(made, "left.dll")), "a file it couldn't take back: the record stays for Uninstall");
        File.Delete(Path.Combine(made, "left.dll"));
        Set(state, "Status", "Preparing");
        Call("SaveState", state);
        Call("CleanUpFailedNewInstallation", made, P("s", "made"));
        Expect(Call("LoadState", made) == null && !Directory.Exists(P("s", "made")), "nothing left: the record and the folders it made go");
        Directory.CreateDirectory(made);
        state = Restorable(made, "", Entry(@"..\bad.dll", false, null, null));
        Call("SaveState", state);
        Call("CleanUpFailedNewInstallation", made, null);
        Expect(Call("LoadState", made) != null && Directory.Exists(made), "a record it can't read whole stays; a folder it didn't make stays");
        Set(state, "Status", "Completed");
        Call("SaveState", state);
        Call("CleanUpFailedNewInstallation", made, null);
        Expect(Call("LoadState", made) != null, "a record that isn't of a failed run stays");
        Set(state, "Status", "Failed");
        Set(state, "Files", ListOf("InstallFileState"));
        Call("SaveState", state);
        using (Lock(StateFile(made)))
        using (HoldFolder(P("s", "made", "a")))
            Call("CleanUpFailedNewInstallation", made, P("s", "made"));
        Expect(Call("LoadState", made) != null && Directory.Exists(P("s", "made", "a")), "a record or folder in use stays (it goes to the log)");
        Call("DeleteState", made);

        // free space
        Call("CheckSpace", target, 1L, 0L);
        Call("CheckSpace", target, 1L, 1L);
        Exception error = Throws("CheckSpace", target, Int64.MaxValue / 2, 0L);
        Expect(error != null && Contains(error.Message, "espacio libre"), "not enough space: said");
        Call("RequireSpace", @"Q:\nowhere", Int64.MaxValue);
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = @"Q:\nowhere";
        Call("CheckSpace", target, 1L, 1L);
        folderOverride.Clear();
        Expect(true, "a drive that can't say: the check is skipped");

        // the oldest installations: an INI and icon pair, no marker
        target = P("s", "v100");
        Write(Path.Combine(target, "ModOrganizer.exe"), "x");
        Expect(!(bool)Call("IsRevampedInstallation", target), "MO2 alone isn't MO2 Revamped");
        Write(Path.Combine(target, "MO2-Revamped.ico"), "x");
        foreach (string ini in new[] { "[General]\nlanguage=es", "[Settings]\n; language=es\n#x\nnoequals\nlanguage= \n", "[Settings]\nother=1" })
        {
            Write(Path.Combine(target, "MO2-Revamped.ini"), ini);
            Expect(!(bool)Call("IsRevampedInstallation", target), "no language in its settings: not it: " + ini.Replace("\n", "|"));
        }
        Write(Path.Combine(target, "MO2-Revamped.ini"), "\r\n[ Settings ]\r\nLanguage=es\r");
        Expect((bool)Call("IsRevampedInstallation", target), "1.0.0's settings with a language: it is");
        Write(Path.Combine(target, "MO2-Revamped.install"), "something else");
        Expect((bool)Call("IsRevampedInstallation", target), "a marker of other contents doesn't stop it");
        using (new FileStream(Path.Combine(target, "MO2-Revamped.install"), FileMode.Open, FileAccess.Read, FileShare.None))
            Expect(!(bool)Call("IsRevampedInstallation", target), "a marker that can't be read: not recognised");
        Expect(!(bool)Call("IsRevampedInstallation", " ") && !(bool)Call("IsRevampedInstallation", P("s", "none")), "no folder");
    }

    // ---- 15. the record and the files are never lost to a replacement that fails
    private static void RecordWrites()
    {
        string target = P("w", "saved");
        Directory.CreateDirectory(target);
        object state = Restorable(target, "", Entry("a.dll", false, null, null));
        Set(state, "Status", "Completed");
        Call("SaveState", state);
        Set(state, "Status", "Installing");
        string temp = Write(StateFile(target) + ".tmp", "x");
        // a program reading the new copy without letting it be renamed (a virus scanner)
        Exception error;
        using (new FileStream(temp, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            error = Throws("SaveState", state);
        object saved = Call("LoadState", target);
        Expect(error != null && saved != null && (string)Get(saved, "Status") == "Completed", "a record that can't take the old one's place leaves the old one: " + error);
        Call("SaveState", state);
        Expect((string)Get(Call("LoadState", target), "Status") == "Installing" && !File.Exists(temp), "and is written once it can");
        Call("DeleteState", target);

        string destination = Write(P("w", "list.ini"), "the user's");
        temp = Write(destination + ".mo2setup.tmp", "new");
        using (new FileStream(temp, FileMode.Open, FileAccess.Read, FileShare.Read))
            error = Throws("ReplaceFile", temp, destination);
        Expect(error != null && Text(destination) == "the user's", "a file whose new copy can't be moved stays: " + error);
        Call("ReplaceFile", temp, destination);
        Expect(Text(destination) == "new" && !File.Exists(temp), "and is replaced once it can");
    }

    private static void ExistingDeepInstallations()
    {
        string parent = P("existing-deep");
        foreach (int length in new[] { 247, 260, 310 })
        {
            // A short TEMP can leave more than 255 characters for a single
            // component. Exercise the total path length with valid names.
            string target = parent;
            while (length - target.Length - 1 > 255)
                target = Path.Combine(target, new string('d', 128));
            target = Path.Combine(target, new string('d', Math.Max(1, length - target.Length - 1)));
            Write(Path.Combine(target, "ModOrganizer.exe"), "program");
            Write(Path.Combine(target, "unins000.exe"), "uninstaller");
            string copy = Write(Path.Combine(Backups(target), "20260101-000000-000", "uibase.dll"), "earlier");
            object state = Restorable(target, "", Entry("uibase.dll", true, null, null));
            Set(state, "Status", "Completed");
            Call("SaveState", state);
            Expect(!(bool)Call("IsGoneInstallation", target), "the installation is present at " + target.Length);
            Call("RemoveGoneInstallationRecords");
            Call("RemoveGoneInstallationData", target);
            Expect(Text(copy) == "earlier" && Call("LoadState", target) != null,
                "the record and backup of an existing installation stay at " + target.Length);
        }
    }

    private static void RecoveryRecords()
    {
        string target = P("recovery-records", "gone");
        string record = StateFile(target);
        string legacy = (string)Call("LegacyStatePathFor", target);
        string old = Write(Path.Combine((string)Call("LegacyBackupRoot", target), "20260101-000000-000", "uibase.dll"), "earlier");
        string newer = Write(Path.Combine(Backups(target), "20261201-000000-000", "uibase.dll"), "local edit");
        Call("SaveState", Restorable(target, Path.GetDirectoryName(old), Entry("uibase.dll", true, null, null)));
        Directory.CreateDirectory(Path.GetDirectoryName(legacy));
        File.Move(record, legacy);
        Write(record, "{ not json");
        Call("RemoveGoneInstallationRecords");
        Expect(File.Exists(record) && File.Exists(legacy) && Text(old) == "earlier",
            "a legacy record cannot authorize cleanup when the active record is unreadable");
        string other = P("recovery-records", "other");
        Call("SaveState", State(other, new Dictionary<string, string>()));
        File.Copy(StateFile(other), record, true);
        File.Delete(StateFile(other));
        Call("RemoveGoneInstallationRecords");
        Expect(Call("LoadState", target) == null && File.Exists(record) && File.Exists(legacy) && Text(old) == "earlier",
            "a record for another installation cannot be bypassed by a legacy inventory");
        File.Delete(record);
        Call("RemoveGoneInstallationRecords");
        Expect(!File.Exists(legacy) && !File.Exists(old), "the valid legacy record permits cleanup of its own backup");
        Expect(Text(newer) == "local edit", "the legacy record cannot retire an unidentified modern backup");

        target = P("recovery-records", "in-use");
        Package(false, "1.1.0", Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "installed before locking its record");
        UserData(target);
        old = Write(Path.Combine(Backups(target), "20260101-000000-000", "uibase.dll"), "earlier");
        Dictionary<string, string> before = Snapshot(target), backups = Snapshot(Backups(target));
        record = StateFile(target);
        string inventory = Text(record);
        Package(false, "2.0.0", Release2);
        Exception error;
        using (Lock(record)) error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Text(record) == inventory && Differs(before, Snapshot(target)) == "" &&
            Differs(backups, Snapshot(Backups(target))) == "" && Text(old) == "earlier",
            "failure to publish Preparing discards only the new backup");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "an update can be retried after releasing the record");
    }

    // ---- 16. backups: only this folder's, and an old one is kept when the record can't say
    private static void Backup()
    {
        string target = P("w", "backed");
        Directory.CreateDirectory(target);
        string legacy = Path.Combine(Local(), @"MO2 Fork Installer\backups", (string)Call("TargetKey", target));
        string older = Write(Path.Combine(legacy, "1", "uibase.dll"), "earlier name");
        Write(Path.Combine(Backups(target), "2", "uibase.dll"), "this name");
        string foreign = Write(P("w", "elsewhere", "1", "uibase.dll"), "not a backup");
        Exception error = Throws("CleanupBackup", Path.GetDirectoryName(foreign), target);
        Expect(error != null && Contains(error.Message, "no pertenece") && File.Exists(foreign) && File.Exists(older), "a folder that isn't this installation's backup: nothing goes");
        Call("CleanupBackup", "", target);
        Expect(File.Exists(older), "no backup named: nothing to do");
        Call("CleanupBackup", Path.GetDirectoryName(older), target);
        Expect(!Directory.Exists(legacy) && !Directory.Exists(Backups(target)) && File.Exists(foreign), "a backup under the setup's earlier name goes with this one's");
        Expect(!(bool)Call("IsBackupPathForTarget", "a|b", target), "a path that is none");

        // an update keeps its own copy; an older one in use stays, and so does all of
        // it when the copies can't be listed
        string keep = Path.GetDirectoryName(Write(Path.Combine(Backups(target), "new", "a.dll"), "new"));
        string held = Write(Path.Combine(Backups(target), "old", "a.dll"), "old");
        using (Lock(held))
            Call("PruneOlderBackups", target, keep);
        Expect(File.Exists(held) && Directory.Exists(keep), "an older copy in use stays");
        Deny(Backups(target));
        Call("PruneOlderBackups", target, keep);
        Allow(Backups(target));
        Expect(File.Exists(held), "copies that can't be listed stay");
        Call("PruneOlderBackups", target, "");
        Expect(File.Exists(held), "without the copy to keep, none goes");
        Call("PruneOlderBackups", target, keep);
        Expect(!File.Exists(held) && Directory.Exists(keep), "then the older one goes");
        Directory.Delete(Backups(target), true);

        string data = Path.Combine(Local(), "MO2 Revamped Installer");
        foreach (string left in Directory.Exists(data) ? Directory.GetFileSystemEntries(data) : new string[0])
            if (Directory.Exists(left)) RemoveTree(left); else File.Delete(left);
        Directory.CreateDirectory(data);
        using (HoldFolder(data))
            Call("CleanupInstallerDataRoot");
        Expect(Directory.Exists(data), "a data folder in use stays");
        Call("CleanupInstallerDataRoot");
        Expect(!Directory.Exists(data), "an empty one goes");

        Directory.CreateDirectory(P("w", "safe"));
        error = Throws("SafeCombine", P("w", "safe"), @".. \outside.txt");
        Expect(error != null && Contains(error.Message, "Ruta de archivo no válida"), "a name Windows would take for the parent: " + error);
        Junction(P("w", "safe", "link"), P("w", "elsewhere"));
        error = Throws("SafeCombine", P("w", "safe"), @"link\1\uibase.dll");
        Expect(error != null && Contains(error.Message, "sale de su carpeta"), "nor through a link: " + error);
        Expect(!(bool)Call("PathsEqual", "a|b", "a|b"), "paths that are none aren't equal");
        Expect(!(bool)Call("IsEldenRingOnlyInstallation", " ") && !(bool)Call("IsEldenRingOnlyInstallation", "a|b") &&
            !(bool)Call("IsEldenRingOnlyInstallation", P("w", "safe")), "not the Elden Ring edition");
        Write(P("w", "er", "ModOrganizer.exe"), "x");
        Write(P("w", "er", "eldenring-only.portable"), "");
        Expect((bool)Call("IsEldenRingOnlyInstallation", P("w", "er")), "the Elden Ring edition");
    }

    // ---- 17. Windows' uninstall entry
    private static RegistryKey Machine() { return RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64); }

    private const string Uninstalls = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\";

    private static void EntryValues(string name, params string[] namesAndValues)
    {
        using (RegistryKey machine = Machine())
        using (RegistryKey key = machine.CreateSubKey(Uninstalls + name))
            for (int i = 0; i < namesAndValues.Length; i += 2) key.SetValue(namesAndValues[i], namesAndValues[i + 1]);
    }

    private static bool HasEntry(string name)
    {
        using (RegistryKey machine = Machine())
            return machine.OpenSubKey(Uninstalls + name) != null;
    }

    // refused (or allowed again) for this user on a key of the test's own
    private static void Refuse(string name, RegistryRights rights, bool refuse)
    {
        using (RegistryKey machine = Machine())
        using (RegistryKey key = machine.OpenSubKey(Uninstalls + name, RegistryKeyPermissionCheck.ReadWriteSubTree, RegistryRights.ChangePermissions))
        {
            RegistrySecurity security = key.GetAccessControl(AccessControlSections.Access);
            RegistryAccessRule rule = new RegistryAccessRule(WindowsIdentity.GetCurrent().User, rights, AccessControlType.Deny);
            if (refuse) security.AddAccessRule(rule); else security.RemoveAccessRule(rule);
            key.SetAccessControl(security);
        }
    }

    private static void UninstallEntry()
    {
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(Uninstalls.TrimEnd('\\'), false);
        string target = P("w", "listed"), other = P("w", "other");
        Directory.CreateDirectory(target);
        string key = "MO2Revamped-" + (string)Call("TargetKey", target);
        string old = "MO2ForkOptimizado-" + (string)Call("TargetKey", target);

        Expect((string)Call("InstalledReleaseVersion", target) == "", "neither record nor entry: no version");
        EntryValues(key, "InstallLocation", target, "DisplayVersion", "1.0.0", "DisplayName", "MO2 Revamped");
        Expect((string)Call("InstalledReleaseVersion", target) == "1.0.0", "the one Windows lists");
        object state = Restorable(target, "", Entry("a.dll", false, null, null));
        Set(state, "Version", "1.1.0");
        Call("SaveState", state);
        Expect((string)Call("InstalledReleaseVersion", target) == "1.1.0", "the record's first");
        Call("DeleteState", target);
        Expect(Call("RegisteredDisplayVersion", "a|b") == null, "a path that is none");

        // an entry of its own with the bare name, taken by another folder's: told apart
        EntryValues("MO2Revamped-another", "InstallLocation", other, "DisplayName", "MO2 Revamped");
        EntryValues("Some other program", "InstallLocation", other, "DisplayName", "Other");
        Expect((string)Call("ChooseDisplayName", target, false) == "MO2 Revamped (" + target + ")", "a second installation's name");
        Expect(((List<string>)Call("RegisteredInstallLocations")).Count == 0, "no folder with MO2 Revamped in it, none listed");

        // the entry of the setup's earlier name can't be looked at: the new one is written all the same
        EntryValues(old, "InstallLocation", target);
        Refuse(old, RegistryRights.QueryValues, true);
        Call("RegisterUninstallEntry", target, "2.0.0", 4096L, false, P("w", "protected", "unins000.exe"));
        Refuse(old, RegistryRights.QueryValues, false);
        Expect(HasEntry(old) && (string)Call("RegisteredDisplayVersion", target) == "2.0.0", "registered; what it couldn't read stays");

        // another folder's data in this one's entry: nothing is removed
        EntryValues(key, "InstallLocation", other);
        string note = (string)Call("RemoveUninstallEntry", target);
        Expect(note != null && Contains(note, "no coincid") && HasEntry(key), "an entry of another folder stays: " + note);
        registryThrows = true;
        note = (string)Call("RemoveUninstallEntry", target);
        Expect(note != null && Contains(note, "no registry"), "no registry: said");
        Expect(((List<string>)Call("RegisteredInstallLocations")).Count == 0 && ((List<string>)Call("RemoveMo2UninstallEntriesForTarget", target)).Count == 0, "no registry: nothing found");
        registryThrows = false;

        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(Uninstalls.TrimEnd('\\'), false);
        string unins = Path.Combine(target, "unins000.exe");
        EntryValues("bare command", "DisplayName", "Mod Organizer", "UninstallString", unins + " /S");
        EntryValues("command alone", "DisplayName", "MO2 Fork", "UninstallString", unins);
        EntryValues("open quote", "DisplayName", "Mod Organizer", "UninstallString", "\"" + unins);
        EntryValues("not a path", "DisplayName", "Mod Organizer", "UninstallString", "a|b /S");
        EntryValues("another program", "DisplayName", "Other", "InstallLocation", target);
        EntryValues("held", "DisplayName", "Mod Organizer", "InstallLocation", target);
        Refuse("held", RegistryRights.Delete, true);
        List<string> notes = (List<string>)Call("RemoveMo2UninstallEntriesForTarget", target);
        Refuse("held", RegistryRights.Delete, false);
        Expect(!HasEntry("bare command") && !HasEntry("command alone"), "MO2's entries that run this folder's uninstaller go");
        Expect(HasEntry("open quote") && HasEntry("not a path") && HasEntry("another program"), "the others stay");
        Expect(notes.Count == 1 && Contains(notes[0], "held") && HasEntry("held"), "one that can't be removed is named: " + String.Join("|", notes.ToArray()));
        Expect(((List<string>)Call("RemoveMo2UninstallEntriesForTarget", "a|b")).Count == 0, "a path that is none");
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(Uninstalls.TrimEnd('\\'), false);
    }

    // ---- 19. what the folder held before MO2: an uninstall keeps those names
    private static List<string> Before(string target)
    {
        object state = Call("LoadState", target);
        return state == null ? null : (List<string>)Get(state, "EntriesBefore");
    }

    private static void EntriesBefore()
    {
        Package(false, "2.0.0", Release2);
        string target = P("eb", "new");
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success") && Before(target) != null && Before(target).Count == 0, "a new folder: nothing before");
        Package(false, "2.0.1", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Before(target) != null && Before(target).Count == 0, "an update keeps it");

        // a record from before the list: an empty folder had nothing, any other is not known
        foreach (bool wasEmpty in new[] { true, false })
        {
            object state = Call("LoadState", target);
            Set(state, "EntriesBefore", null);
            Set(state, "TargetWasEmpty", wasEmpty);
            Call("SaveState", state);
            Package(false, wasEmpty ? "2.0.2" : "2.0.3", Release2);
            Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "updated over an older record");
            Expect(wasEmpty ? Before(target) != null && Before(target).Count == 0 : Before(target) == null,
                wasEmpty ? "an old record of an empty folder: nothing before" : "an old record of a folder that held things: not known");
        }
        Call("DeleteState", target);
        Package(false, "2.0.4", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Before(target) == null, "an update without any record: not known");

        // a reinstall over kept data: what is there now was there before
        string kept = P("eb", "kept");
        Write(Path.Combine(kept, "ModOrganizer.ini"), "[General]\r\n");
        Write(Path.Combine(kept, @"logs\mine.log"), "the user's");
        object again = Fresh(kept, "Portable");
        Set(again, "ReinstallOverKeptData", true);
        Expect((bool)Get(Execute(again), "Success"), "reinstalled over kept data");
        List<string> before = Before(kept);
        Expect(before != null && before.Count == 2 && before.Contains("ModOrganizer.ini") && before.Contains("logs"), "the names there before: " + (before == null ? "null" : String.Join(", ", before)));
        Write(Path.Combine(kept, "ModOrganizer.log"), "MO2's");
        Write(Path.Combine(kept, @"crashDumps\c.dmp"), "MO2's");
        object result = Call("ReverseInstall", Request(kept, "Uninstall", false, false, false), null);
        Expect((bool)Get(result, "Success") && File.Exists(Path.Combine(kept, @"logs\mine.log")) && !File.Exists(Path.Combine(kept, "ModOrganizer.log")) &&
            !Directory.Exists(Path.Combine(kept, "crashDumps")), "uninstalled: the folder's own logs stay, MO2's go: " + Get(result, "Details"));

        // a restore keeps the list for the version it brings back
        object update = New("InstallState");
        Set(update, "Files", ListOf("InstallFileState"));
        Set(update, "EntriesBefore", new List<string> { "x" });
        object restored = Call("RecordOfRestoredVersion", update);
        Expect(((List<string>)Get(restored, "EntriesBefore")).Contains("x"), "a restored version's record keeps the list");
    }

    // ---- 20. installations that are gone: Windows' entry goes, nothing else
    private static void GoneInstallations()
    {
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(Uninstalls.TrimEnd('\\'), false);
        string deleted = P("go", "deleted"), emptied = P("go", "emptied"), halfway = P("go", "halfway"), alive = P("go", "alive");
        string unplugged = @"Q:\MO2 Revamped", other = P("go", "other");
        Directory.CreateDirectory(Path.Combine(emptied, "mods"));
        Write(Path.Combine(emptied, @"mods\m.esp"), "the user's");
        Write(Path.Combine(alive, "ModOrganizer.exe"), "exe");
        Write(Path.Combine(alive, "MO2-Revamped.install"), "MO2-REVAMPED-INSTALLATION-MARKER");
        Write(Path.Combine(halfway, "unins000.exe"), "kept to repeat the uninstall");
        foreach (string location in new[] { deleted, emptied, halfway, alive, unplugged })
            EntryValues("MO2Revamped-" + (string)Call("TargetKey", location), "InstallLocation", location, "DisplayName", "MO2 Revamped");
        // the setup's record and update backups: they go with the entry of a folder that is gone;
        // they stay for a folder still there (with the user's data), for a drive not connected, and
        // when a backup holds what looks like a save
        string savedGone = P("go", "saved");
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", savedGone), "InstallLocation", savedGone, "DisplayName", "MO2 Revamped");
        foreach (string location in new[] { deleted, emptied, unplugged, savedGone })
        {
            Call("SaveState", State(location, new Dictionary<string, string>()));
            Write(Path.Combine(Backups(location), "20260101-000000-000", "uibase.dll"), "backup");
        }
        Write(Path.Combine(Backups(savedGone), "20260101-000000-000", @"Elden Ring Shared Saves\ER0000.sl2"), "save");
        string legacyState = Path.Combine(Local(), @"MO2 Fork Installer\state", (string)Call("TargetKey", deleted) + ".json");
        string legacyBackup = Path.Combine(Local(), @"MO2 Fork Installer\backups", (string)Call("TargetKey", deleted), "old", "a.dll");
        Write(legacyState, "{}");
        Write(legacyBackup, "legacy");
        EntryValues("MO2ForkOptimizado-" + (string)Call("TargetKey", other), "InstallLocation", other);
        // not this setup's keys, or a key whose name doesn't match its folder
        EntryValues("MO2Revamped-0123", "InstallLocation", deleted);
        EntryValues("Other program", "InstallLocation", deleted);
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", P("go", "no location")));
        EntryValues("MO2Revamped-relative", "InstallLocation", "relative");
        Expect((bool)Call("IsGoneInstallation", deleted) && (bool)Call("IsGoneInstallation", emptied) && !(bool)Call("IsGoneInstallation", halfway) &&
            !(bool)Call("IsGoneInstallation", alive) && !(bool)Call("IsGoneInstallation", unplugged) && !(bool)Call("IsGoneInstallation", "a|b") &&
            !(bool)Call("IsGoneInstallation", P("go").Substring(0, 3)), "gone: deleted or emptied of the program; not a drive that isn't there, a drive, a bad path or one that can be uninstalled");
        List<string> removed = (List<string>)Call("RemoveOrphanUninstallEntries");
        Expect(removed.Count == 4 && removed.Contains(deleted) && removed.Contains(emptied) && removed.Contains(other) && removed.Contains(savedGone),
            "the entries of installations that are gone go: " + String.Join(", ", removed));
        Expect(!File.Exists(StateFile(deleted)) && !Directory.Exists(Backups(deleted)) && !File.Exists(legacyState) && !File.Exists(legacyBackup),
            "a deleted folder's record and backups go, the earlier name's too");
        Expect(File.Exists(StateFile(emptied)) && Directory.Exists(Backups(emptied)), "a folder still there keeps its record and backups");
        Expect(File.Exists(StateFile(unplugged)) && Directory.Exists(Backups(unplugged)), "a drive not connected: kept");
        Expect(File.Exists(StateFile(savedGone)) && File.Exists(Path.Combine(Backups(savedGone), "20260101-000000-000", @"Elden Ring Shared Saves\ER0000.sl2")),
            "a backup with a save in it: kept, record too");
        foreach (string location in new[] { emptied, unplugged, savedGone }) { Call("DeleteState", location); Directory.Delete(Backups(location), true); }
        Expect(Throws("RemoveGoneInstallationData", "a|b") == null, "a path Windows can't take: logged, nothing thrown");
        Expect(HasEntry("MO2Revamped-" + (string)Call("TargetKey", halfway)) && HasEntry("MO2Revamped-" + (string)Call("TargetKey", alive)) &&
            HasEntry("MO2Revamped-" + (string)Call("TargetKey", unplugged)) && HasEntry("MO2Revamped-0123") && HasEntry("Other program") &&
            HasEntry("MO2Revamped-relative"), "the others stay");
        Expect(File.Exists(Path.Combine(emptied, @"mods\m.esp")), "nothing in a folder is touched");
        // a key that can't be removed: the log, nothing thrown
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", deleted), "InstallLocation", deleted);
        Refuse("MO2Revamped-" + (string)Call("TargetKey", deleted), RegistryRights.Delete, true);
        removed = (List<string>)Call("RemoveOrphanUninstallEntries");
        Refuse("MO2Revamped-" + (string)Call("TargetKey", deleted), RegistryRights.Delete, false);
        Expect(removed.Count == 0, "a key Windows won't remove: left, logged");
        registryThrows = true;
        Expect(((List<string>)Call("RemoveOrphanUninstallEntries")).Count == 0, "no registry: nothing");
        registryThrows = false;

        // updated once, then deleted by hand: the update's backup holds the program's own files
        // with "save" in their names, and Python's caches of them; none is a save. The shortcuts
        // the record names into the folder go too, also when the backups stay for a real save
        string updated = P("go", "updated"), updatedSave = P("go", "updated with a save");
        string[] withSaveNames = { @"plugins\eldenring_mo2_save_isolation.py", @"plugins\g\er\saves.py",
            @"plugins\g\f\basic_save_game_info.py" };
        string startMenu = Path.Combine(FolderFor(Environment.SpecialFolder.StartMenu), "Programs", "MO2 Revamped");
        string elsewhere = Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Elsewhere.lnk");
        Shortcut(elsewhere, Path.Combine(alive, "ModOrganizer.exe"));
        Dictionary<string, string> links = new Dictionary<string, string>();
        foreach (string location in new[] { updated, updatedSave })
        {
            object record = New("InstallState");
            Set(record, "TargetDirectory", location);
            Set(record, "Status", "Completed");
            IList files = ListOf("InstallFileState");
            foreach (string path in withSaveNames)
            {
                object file = New("InstallFileState");
                Set(file, "Path", path);
                files.Add(file);
            }
            Set(record, "Files", files);
            links[location] = Path.Combine(startMenu, (location == updated ? "MO2 Revamped" : "MO2 Revamped - 2") + ".lnk");
            Shortcut(links[location], Path.Combine(location, "ModOrganizer.exe"));
            Set(record, "ShortcutPaths", new List<string> { links[location], elsewhere, Path.Combine(startMenu, "not there.lnk") });
            Call("SaveState", record);
            EntryValues("MO2Revamped-" + (string)Call("TargetKey", location), "InstallLocation", location, "DisplayName", "MO2 Revamped");
            string copy = Path.Combine(Backups(location), "20261201-000000-000");
            foreach (string path in withSaveNames) Write(Path.Combine(copy, path), "the program's");
            Write(Path.Combine(copy, @"plugins\__pycache__\eldenring_mo2_save_isolation.cpython-312.pyc"), "Python's cache");
            Write(Path.Combine(copy, @"plugins\g\er\__pycache__\saves.cpython-312.opt-2.pyc"), "Python's cache");
        }
        Write(Path.Combine(Backups(updatedSave), "20261201-000000-000", @"profiles\Default\_saves\partida1.ess"), "a save");
        removed = (List<string>)Call("RemoveOrphanUninstallEntries");
        Expect(removed.Contains(updated) && removed.Contains(updatedSave), "both entries go: " + String.Join(", ", removed));
        Expect(!File.Exists(StateFile(updated)) && !Directory.Exists(Backups(updated)),
            "the program's own files (and their Python caches) in a backup are no saves: record and backups go");
        Expect(File.Exists(StateFile(updatedSave)) && File.Exists(Path.Combine(Backups(updatedSave), "20261201-000000-000", @"profiles\Default\_saves\partida1.ess")),
            "a real save in the backup still keeps them");
        Expect(!File.Exists(links[updated]) && !File.Exists(links[updatedSave]) && File.Exists(elsewhere),
            "the recorded shortcuts into the folder that is gone go (backups kept or not); one to a program still there stays: " +
            File.Exists(links[updated]) + " " + File.Exists(links[updatedSave]) + " " + File.Exists(elsewhere));
        Expect(!Directory.Exists(startMenu) || Directory.GetFileSystemEntries(startMenu).Length > 0, "the Start menu folder goes when it is left empty");
        // a record whose entry went before (an earlier run kept it): checked at every run
        File.Delete(Path.Combine(Backups(updatedSave), "20261201-000000-000", @"profiles\Default\_saves\partida1.ess"));
        string misnamed = Path.Combine(Local(), @"MO2 Revamped Installer\state", "0123456789abcdef0123456789abcdef.json");
        File.Copy(StateFile(updatedSave), misnamed);
        Call("RemoveOrphanUninstallEntries");
        Expect(!File.Exists(StateFile(updatedSave)) && !Directory.Exists(Backups(updatedSave)), "a record without an entry, of a folder that is gone: removed with its backups");
        Expect(File.Exists(misnamed), "a record whose name isn't the key of the folder it names: left");
        File.Delete(misnamed);
        // a record that can't be read says nothing: left, and the others still checked
        string unreadable = Path.Combine(Local(), @"MO2 Revamped Installer\state", "unreadable.json");
        Write(unreadable, "{ not json");
        Call("RemoveOrphanUninstallEntries");
        Expect(File.Exists(unreadable), "a record that isn't JSON: left as it is");
        File.Delete(unreadable);
        // Windows can't say where the records are: nothing, logged
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "throw";
        Expect(Throws("RemoveGoneInstallationRecords") == null, "no folder for the records: logged, nothing thrown");
        folderOverride.Remove(Environment.SpecialFolder.LocalApplicationData);
        // a shortcut of the gone installation that is in use: left, logged, nothing thrown
        string goneFolder = P("go", "gone for shortcuts");
        string lockedLink = Path.Combine(startMenu, "Locked.lnk");
        Shortcut(lockedLink, Path.Combine(goneFolder, "ModOrganizer.exe"));
        object goneState = New("InstallState");
        Set(goneState, "ShortcutPaths", new List<string> { lockedLink });
        using (Lock(lockedLink))
            Expect(Throws("RemoveRecordedShortcuts", goneFolder, goneState) == null, "a shortcut in use: logged, nothing thrown");
        Expect(File.Exists(lockedLink), "and it stays");
        Call("RemoveRecordedShortcuts", goneFolder, goneState);
        Expect(!File.Exists(lockedLink), "once it is free it goes");
        // a gone folder Windows still lists while its entry can't be read: its record stays
        object listed = New("InstallState");
        Set(listed, "TargetDirectory", updated);
        Set(listed, "Files", ListOf("InstallFileState"));
        Call("SaveState", listed);
        registryThrows = true;
        Call("RemoveOrphanUninstallEntries");
        registryThrows = false;
        Expect(File.Exists(StateFile(updated)), "Windows' list unreadable: no record is taken for one without entry");
        Call("DeleteState", updated);
        File.Delete(elsewhere);
        // the drive letter now belongs to another volume than the one the installation was made on:
        // not gone (Windows' entry and the record name the volume)
        FieldInfo serialSeam = engine.GetField("VolumeSerial", BindingFlags.NonPublic | BindingFlags.Static);
        object windowsSerial = serialSeam.GetValue(null);
        serialSeam.SetValue(null, new Func<string, string>(path => "11111111"));
        string swapped = P("go", "swapped");
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", swapped), "InstallLocation", swapped, "VolumeSerial", "DEADBEEF");
        Expect(!(bool)Call("IsGoneInstallation", swapped, "DEADBEEF") && (bool)Call("IsGoneInstallation", swapped, "11111111") &&
            (bool)Call("IsGoneInstallation", swapped, (string)null), "another volume under the letter: not gone; the same one, or none known: gone");
        removed = (List<string>)Call("RemoveOrphanUninstallEntries");
        Expect(!removed.Contains(swapped) && HasEntry("MO2Revamped-" + (string)Call("TargetKey", swapped)), "its entry stays");
        object onOther = New("InstallState");
        Set(onOther, "TargetDirectory", swapped);
        Set(onOther, "Files", ListOf("InstallFileState"));
        Set(onOther, "VolumeSerial", "DEADBEEF");
        Call("SaveState", onOther);
        Write(Path.Combine(Backups(swapped), "20261201-000000-000", "uibase.dll"), "backup");
        Expect(!(bool)Call("IsGoneInstallation", swapped), "the record names the other volume too");
        Call("RemoveGoneInstallationData", swapped);
        Expect(File.Exists(StateFile(swapped)) && Directory.Exists(Backups(swapped)), "its record and backups stay");
        Set(onOther, "VolumeSerial", "11111111");
        Call("SaveState", onOther);
        Call("RemoveGoneInstallationData", swapped);
        Expect(!File.Exists(StateFile(swapped)) && !Directory.Exists(Backups(swapped)), "the same volume: they go");
        serialSeam.SetValue(null, windowsSerial);
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(Uninstalls + "MO2Revamped-" + (string)Call("TargetKey", swapped), false);
        Expect(((string)Call("WindowsVolumeSerial", Path.GetTempPath())).Length == 8 && (string)Call("WindowsVolumeSerial", @"Q:\nothing") == "",
            "Windows' serial of a drive that is there; none of one that isn't");
        // which backed up files are the program's: the record's or the package's, and Python's caches of their .py
        HashSet<string> program = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { @"plugins\x\saves.py", "top.py" };
        Expect((bool)Call("IsBackedUpProgramFile", @"plugins\x\saves.py", program) && (bool)Call("IsBackedUpProgramFile", "plugins/x/__pycache__/saves.cpython-312.pyc", program) &&
            (bool)Call("IsBackedUpProgramFile", @"__pycache__\top.cpython-312.opt-1.pyc", program), "the program's files and their caches");
        Expect(!(bool)Call("IsBackedUpProgramFile", @"plugins\__pycache__\saves.cpython-312.pyc", program) && !(bool)Call("IsBackedUpProgramFile", @"plugins\x\__pycache__\.pyc", program) &&
            !(bool)Call("IsBackedUpProgramFile", @"Elden Ring Shared Saves\ER0000.sl2", program) && !(bool)Call("IsBackedUpProgramFile", @"plugins\x\saves.py", new HashSet<string>()) &&
            !(bool)Call("IsBackedUpProgramFile", "", program) && !(bool)Call("IsBackedUpProgramFile", @"plugins\x\saves.pyc", program),
            "a cache of another .py, a nameless cache, a save, no list, no path, a .pyc outside __pycache__: not the program's");

        // Uninstall on a folder that is gone: its entry and its shortcuts go
        string shortcut = Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Gone MO2.lnk");
        Shortcut(shortcut, Path.Combine(deleted, "ModOrganizer.exe"));
        Write(Path.Combine(Backups(deleted), "20260101-000000-000", "uibase.dll"), "backup");
        object result = Execute(Request(deleted, "Uninstall", false, false, false));
        Expect((bool)Get(result, "Success") && !HasEntry("MO2Revamped-" + (string)Call("TargetKey", deleted)) && !File.Exists(shortcut) && !Directory.Exists(deleted),
            "uninstalling a folder that is gone: its entry and shortcut go: " + Get(result, "Details"));
        Expect(Text(Path.Combine(Backups(deleted), "20260101-000000-000", "uibase.dll")) == "backup",
            "an entry without a readable inventory cannot authorize deleting backups");
        // no entry of its own: refused as before, nothing changed
        Exception error = ExecuteThrows(Request(P("go", "never"), "Uninstall", false, false, false));
        Expect(error != null && Contains(error.Message, "identificada"), "a folder Windows doesn't list: refused");
        // a removal that fails is said
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", deleted), "InstallLocation", deleted);
        Shortcut(shortcut, Path.Combine(deleted, "ModOrganizer.exe"));
        registryReadOnly = true;
        using (new FileStream(shortcut, FileMode.Open, FileAccess.Read, FileShare.Read))
            result = Call("UninstallGoneInstallation", deleted);
        registryReadOnly = false;
        Expect(!(bool)Get(result, "Success") && (bool)Get(result, "HasWarnings") && Contains((string)Get(result, "Details"), "entrada") &&
            Contains((string)Get(result, "Details"), "Gone MO2.lnk"), "an entry or a shortcut that couldn't go is said: " + Get(result, "Details"));
        File.Delete(shortcut);
        // after any run, the entries of installations that are gone are cleaned up
        EntryValues("MO2Revamped-" + (string)Call("TargetKey", deleted), "InstallLocation", deleted);
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(Fresh(P("go", "fresh"), "Portable")), "Success") && !HasEntry("MO2Revamped-" + (string)Call("TargetKey", deleted)),
            "any run of the setup cleans up the entries of installations that are gone");
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(Uninstalls.TrimEnd('\\'), false);
    }

    // ---- 18. a record that is there and can't be read: the earlier copies stay
    private static void UnreadableRecord()
    {
        string target = Earlier("damaged", "1.1.0-beta.18");
        string older = Write(Path.Combine(Backups(target), "20200101-000000-000", "uibase.dll"), "the only copy of the version before");
        Write(Path.Combine(target, "uibase.dll"), "edit in the live folder");
        Write(StateFile(target), "");
        Package(false, "2.0.0", Release2);
        object result = Execute(UpdateOf(target));
        string uncertain = Path.Combine((string)Get(Call("LoadState", target), "BackupDirectory"), "uibase.dll");
        Expect((bool)Get(result, "Success") && File.Exists(older) && Text(uncertain) == "edit in the live folder",
            "updated, and both the earlier backup and the doubtful original are still there");
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            result = Execute(UpdateOf(target));
            Expect((bool)Get(result, "Success") && Directory.GetDirectories(Backups(target)).Length == 3 &&
                Text(older) == "the only copy of the version before" && Text(uncertain) == "edit in the live folder",
                "later updates rotate only the named backup, not the one with a lost record");
        }
        result = Execute(Req(target, "Restore"));
        Expect((bool)Get(result, "Success") && File.Exists(older) && File.Exists(uncertain) && Directory.GetDirectories(Backups(target)).Length == 2,
            "restore retires its own backup without touching unidentified copies");
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && File.Exists(older), "the restored record retains the same limit");
        result = Execute(UninstallOf(target, false));
        Expect((bool)Get(result, "Success") && Text(older) == "the only copy of the version before" &&
            Text(uncertain) == "edit in the live folder" && Directory.GetDirectories(Backups(target)).Length == 2,
            "keep data only retires the named backup");

        foreach (bool damaged in new[] { false, true })
        {
            string backup, saved;
            target = ReplacedEditForRemoval(damaged ? "gone-corrupt" : "gone-missing", out backup, out saved);
            if (damaged) Write(StateFile(target), "");
            else File.Delete(StateFile(target));
            string moved = P(damaged ? "corrupt-moved" : "missing-moved");
            if (!Inside(target) || !Inside(moved)) Abort("move outside test folder");
            Directory.Move(target, moved);
            Call("RemoveGoneInstallationData", target);
            Expect(File.Exists(backup) && Text(backup) == "local edit before update" && !File.Exists(saved),
                "a stale Windows entry alone cannot authorize deleting an unknown backup: " + damaged);
        }
    }
    private static void MissingFactoryHashes()
    {
        const string relative = @"plugins\shipped.dll";
        foreach (string op in new[] { "rotate", "keep", "restore", "move", "same", "stock", "remove-all" })
        {
            string target = P("unknown", op);
            Package(false, "1.0.0", Release1);
            Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "installed before losing the record: " + op);
            string live = Path.Combine(target, relative);
            if (op != "stock") Write(live, "edited file without a reference");
            string original = Hash(live);
            if (op == "rotate" || op == "move") File.Delete(StateFile(target));
            else Write(StateFile(target), "");
            if (op != "same" && op != "stock") Package(false, "2.0.0", Release2);
            object result = Execute(UpdateOf(target));
            object state = Call("LoadState", target);
            string folder = (string)Get(state, "BackupDirectory");
            string backup = Path.Combine(folder, relative);
            bool review = op != "stock";
            Expect((bool)Get(result, "Success") && Hash(backup) == original && (bool)Get(state, "BackupNeedsReview") == review &&
                Contains((string)Get(result, "Details"), "revisión manual") == review &&
                Contains((string)Get(result, "Details"), folder), "review only a differing file with no baseline: " + op);
            if (op == "rotate" || op == "same" || op == "stock")
            {
                Package(false, "3.0.0", Release2);
                Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "another successful update: " + op);
            }
            if (op == "restore")
                Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Hash(live) == original, "restored the edit");
            if (op == "move")
            {
                string moved = P("move-unknown");
                if (!Inside(target) || !Inside(moved)) Abort("move outside test folder");
                Directory.Move(target, moved);
                Call("RemoveGoneInstallationData", target);
            }
            if (op == "keep" || op == "restore" || op == "remove-all")
            {
                object request = UninstallOf(target, false);
                if (op == "remove-all") Set(request, "RemoveAllRemainingContents", true);
                Expect((bool)Get(Execute(request), "Success"), "uninstall: " + op);
            }
            Expect(op == "stock" || op == "remove-all" ? !File.Exists(backup) :
                File.Exists(backup) && Hash(backup) == original, "only an unverified edit requires a retained copy: " + op);
        }
    }

    // ---- 7. a new installation
    private static object Fresh(string target, string kind)
    {
        object request = Req(target, "Fresh");
        Set(request, "InstanceKind", Kind(kind));
        return request;
    }

    private static void Fresh()
    {
        Directory.CreateDirectory(P("i"));
        string target = P("i", "new", "MO2 Revamped");
        Package(false, "2.0.0", Release2);
        object request = Fresh(target, "Standard");
        Set(request, "StartMenuShortcut", true);
        Set(request, "DesktopShortcut", true);
        Set(request, "LaunchWhenDone", true);
        Set(request, "RegisterNxmHandler", true);
        object result = Execute(request);
        Expect((bool)Get(result, "Success") && !(bool)Get(result, "HasWarnings") && (string)Get(result, "Message") == "La instalación nueva está lista.", "installed: " + Get(result, "Details"));
        Expect(Release2.All(file => Text(Path.Combine(target, file)) == Content("2.0.0", file)), "every file of the package is in place");
        Expect(Text(Path.Combine(target, "setup-language.txt")) == "es" && !File.Exists(Path.Combine(target, "portable.txt")), "MO2 starts in the setup's language; standard: no marker");
        Expect(!Directory.EnumerateFiles(target, "*.mo2setup.tmp", SearchOption.AllDirectories).Any(), "no half copies");
        object state = Call("LoadState", target);
        Expect((string)Get(state, "Status") == "Completed" && (string)Get(state, "Version") == "2.0.0" && PathsEqual((string)Get(state, "CreatedDirectory"), P("i", "new")) &&
            (bool)Get(state, "TargetWasEmpty") && (string)Get(state, "BackupDirectory") == "", "the record: done, the folders it made, empty before");
        Expect(DisplayVersion(target) == "2.0.0" && (bool)Call("IsRevampedInstallation", target), "Windows lists it");
        string startMenu = Path.Combine(FolderFor(Environment.SpecialFolder.StartMenu), @"Programs\MO2 Revamped\MO2 Revamped.lnk");
        string desktop = Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "MO2 Revamped.lnk");
        Expect(File.Exists(startMenu) && File.Exists(desktop) && ((List<string>)Get(state, "ShortcutPaths")).Count == 2, "its shortcuts");
        Expect(NxmCommand() == "\"" + Path.Combine(target, "nxmhandler.exe") + "\" \"%1\"", "Nexus links open with it");
        Expect(vcCalls.Count == 1 && vcCalls[0] && PathsEqual((string)Get(result, "LaunchPath"), Path.Combine(target, "ModOrganizer.exe")), "Visual C++ x64 and x86 checked; MO2 starts");
        Expect(Limited(target), "the folder is limited to this user, Administrators and SYSTEM");
        Expect(progress.Any(message => message.StartsWith("Instalando componentes (9 / 9)", StringComparison.Ordinal)), "the progress counts the files");

        // a second installation: its own shortcut and Windows name
        string second = P("i", "second");
        request = Fresh(second, "Portable");
        Set(request, "DesktopShortcut", true);
        Set(request, "StartMenuShortcut", true);
        result = Execute(request);
        string details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && File.Exists(Path.Combine(second, "portable.txt")) && Contains(details, "como portable") && Get(result, "LaunchPath") == null,
            "a portable copy beside it: " + details);
        Expect(File.Exists(desktop) && Directory.GetFiles(FolderFor(Environment.SpecialFolder.DesktopDirectory), "MO2 Revamped - *.lnk").Length == 1,
            "its shortcut doesn't replace the first one's");
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(second)))
            Expect(((string)entry.GetValue("DisplayName")).StartsWith("MO2 Revamped (", StringComparison.Ordinal), "Windows tells the two apart");

        // the Elden Ring edition
        string isolated = P("i", "er");
        Package(true, "2.0.0", Release2);
        vcCalls.Clear();
        result = Execute(Fresh(isolated, "Portable").SetMode("EldenRingPortable"));
        Expect((bool)Get(result, "Success") && File.Exists(Path.Combine(isolated, "eldenring-only.portable")) && File.Exists(Path.Combine(isolated, "portable.txt")) &&
            Text(Path.Combine(isolated, "EldenRingOnly.ini")) == "[General]\r\nLanguage=es\r\n" && !File.Exists(Path.Combine(isolated, "setup-language.txt")),
            "the isolated copy: its markers and its own settings in the setup's language");
        Expect(vcCalls.Count == 1 && !vcCalls[0] && Contains((string)Get(result, "Details"), "aislado"), "only the x64 runtime for it");
        result = Execute(UpdateOf(isolated));
        Expect((bool)Get(result, "Success") && Contains((string)Get(result, "Details"), "edición portable aislada") && File.Exists(Path.Combine(isolated, "eldenring-only.portable")),
            "an update keeps it isolated, with its package");
        File.Delete(Path.Combine(isolated, "eldenring-only.portable"));
        Write(Path.Combine(isolated, "EldenRingOnly.ini"), "[General]\r\nLanguage=en\r\n");
        Call("DeleteState", isolated);
        foreach (string file in Release2) File.Delete(Path.Combine(isolated, file));
        File.Delete(Path.Combine(isolated, "portable.txt"));
        object again = Fresh(isolated, "Standard").SetMode("EldenRingPortable");
        Set(again, "ReinstallOverKeptData", true);
        Write(Path.Combine(isolated, "nexuscatmap.dat"), "kept");
        result = Execute(again);
        Expect((bool)Get(result, "Success") && Text(Path.Combine(isolated, "EldenRingOnly.ini")) == "[General]\r\nLanguage=en\r\n", "an existing choice of language is kept");
        // a release with one package: the edition's ZIP holds only its uninstaller, the rest of its list
        // comes from the complete package. A copy made by an earlier release updates the same way and
        // keeps its saves, and its record names the same files
        {
            isolated = P("i", "er-earlier");
            Package(true, "2.0.0", Release2);
            Expect((bool)Get(Execute(Fresh(isolated, "Portable").SetMode("EldenRingPortable")), "Success"), "a copy from a release with two packages");
            Write(Path.Combine(isolated, @"Elden Ring Shared Saves\ER0000.sl2"), "save");
            Package(false, "2.1.0", Release2);
            Package(true, "2.1.0", Release2);
            // the complete package has its own uninstaller, the edition another
            resources[ZipName] = ZipOf(Release2.SelectMany(f => new[] { f.Replace('\\', '/'), f == "unins000.exe" ? "general" : Content("2.1.0", f) }).ToArray());
            resources[ErZipName] = ZipOf("unins000.exe", Content("2.1.0", "unins000.exe"));
            Dictionary<string, string> savesBefore = Snapshot(Path.Combine(isolated, "Elden Ring Shared Saves"));
            result = Execute(UpdateOf(isolated));
            Expect((bool)Get(result, "Success") && File.Exists(Path.Combine(isolated, "eldenring-only.portable")), "the copy updates from the one package");
            Expect(Release2.All(f => Text(Path.Combine(isolated, f)) == Content("2.1.0", f)), "each file as the edition lists it: its own uninstaller, the rest from the complete package");
            Expect(Differs(savesBefore, Snapshot(Path.Combine(isolated, "Elden Ring Shared Saves"))) == "", "its saves untouched");
            object record = Call("LoadState", isolated);
            Expect(Release2.All(f => FileOf(record, f) != null), "the record names the edition's files, as before");
            object removal = Call("ReverseInstall", Request(isolated, "Uninstall", false, false, false), null);
            Expect((bool)Get(removal, "Success") && Differs(savesBefore, Snapshot(Path.Combine(isolated, "Elden Ring Shared Saves"))) == "" &&
                !File.Exists(Path.Combine(isolated, "ModOrganizer.exe")), "uninstalled keeping data: the program goes, the saves stay");
        }
    }

    private static void FreshFailures()
    {
        Package(false, "2.0.0", Release2);
        // a folder of other things: refused before anything changes
        string full = P("f", "full");
        Write(Path.Combine(full, "notes.txt"), "the user's");
        string rules = Directory.GetAccessControl(full).GetSecurityDescriptorSddlForm(AccessControlSections.Access);
        Exception error = ExecuteThrows(Fresh(full, "Standard"));
        Expect(error != null && Contains(error.Message, "dejó de estar vacía") && Snapshot(full).Count == 1 && Call("LoadState", full) == null, "a folder with files: refused, nothing changed");
        Expect(Directory.GetAccessControl(full).GetSecurityDescriptorSddlForm(AccessControlSections.Access) == rules, "nor its permissions");
        error = ExecuteThrows(Fresh(Path.GetPathRoot(root), "Standard"));
        Expect(error != null && Contains(error.Message, "raíz de una unidad"), "a drive's root: refused");
        Expect(Contains(Throws("Execute", null, null).Message, "carpeta válida") && Contains(ExecuteThrows(Fresh(" ", "Standard")).Message, "carpeta válida"), "no folder: refused");

        // the package doesn't match its list: nothing is left, not even the folders it made
        string target = P("f", "a", "b", "MO2");
        resources[ZipName] = ZipOf("ModOrganizer.exe", "damaged");
        resources[ListName] = Encoding.UTF8.GetBytes("{\"Version\":\"2.0.0\",\"TotalBytes\":1,\"Files\":[{\"Path\":\"ModOrganizer.exe\",\"Length\":1,\"Sha256\":\"" + Hash64("x") + "\"}]}");
        error = ExecuteThrows(Fresh(target, "Standard"));
        Expect(error != null && Contains(error.Message, "no coinciden") || Contains(error.Message, "Falta un archivo"), "a damaged package: refused: " + error);
        Expect(!Directory.Exists(P("f", "a")), "the folders it made go");
        resources[ListName] = Encoding.UTF8.GetBytes("{\"Version\":\"2.0.0\",\"TotalBytes\":0,\"Files\":[]}");
        Expect(Contains(ExecuteThrows(Fresh(target, "Standard")).Message, "vacío") && !Directory.Exists(P("f", "a")), "an empty list: refused, nothing made");

        // stopped half-way: what it wrote is taken back, the folders it made go
        Package(false, "2.0.0", Release2);
        FailAt("Instalando componentes (4 /");
        error = ExecuteThrows(Fresh(target, "Portable"));
        Expect(error != null && Contains(error.Message, "test: stopped") && Contains(error.Message, "se revirtieron"), "stopped: said: " + error);
        Expect(!Directory.Exists(P("f", "a")) && Call("LoadState", target) == null, "nothing left: folders and record");
        // a file it wrote is held open: the record stays so Uninstall can take it
        FileStream held = null;
        atProgress = delegate (string message)
        {
            if (!message.StartsWith("Instalando componentes (4 /", StringComparison.Ordinal)) return;
            held = Lock(Path.Combine(target, "ModOrganizer.exe"));
            throw new IOException("test: stopped");
        };
        error = ExecuteThrows(Fresh(target, "Portable"));
        held.Dispose();
        atProgress = null;
        Expect(error != null && Contains(error.Message, "Notas de recuperación") && Contains(error.Message, "ModOrganizer.exe"), "a file it couldn't take back is named: " + error);
        Expect((bool)Call("HasRetryableRecord", target) && File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !File.Exists(Path.Combine(target, "uibase.dll")),
            "its record stays, everything else went");
        object result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Expect((bool)Get(result, "Success") && !Directory.Exists(P("f", "a")), "and Uninstall clears it, the folders it made too");

        // the record can't be written: refused before anything is installed
        string stateFolder = Path.Combine(Local(), @"MO2 Revamped Installer\state");
        string moved = stateFolder + "-moved";
        if (Directory.Exists(stateFolder)) Directory.Move(stateFolder, moved);
        Write(stateFolder, "a file where the records go");
        error = ExecuteThrows(Fresh(target, "Standard"));
        File.Delete(stateFolder);
        if (Directory.Exists(moved)) Directory.Move(moved, stateFolder);
        Expect(error != null && !Directory.Exists(P("f", "a")), "no record: no installation, nothing left: " + error);

        // MO2 of that folder open (an installation over kept data)
        string kept = P("f", "kept");
        Write(Path.Combine(kept, "ModOrganizer.ini"), "[Settings]\r\n");
        Process sleeper = Sleeper(Path.Combine(kept, "open"), 60000);
        processes["ModOrganizer"] = delegate
        {
            try { return new Process[] { Process.GetProcessById(sleeper.Id) }; } catch { return new Process[0]; }
        };
        object request = Fresh(Path.Combine(kept, "open"), "Portable");
        error = ExecuteThrows(request);
        Expect(error != null && Contains(error.Message, "Cierra Mod Organizer 2") && !sleeper.HasExited, "MO2 open there: refused, left open");
        Set(request, "ForceCloseMo2", true);
        error = ExecuteThrows(request);
        Expect(sleeper.WaitForExit(10000) && error != null && Contains(error.Message, "dejó de estar vacía"), "forced: closed, then the folder is checked: " + error);
        processes.Clear();
    }

    // ---- 8. a migration into a new portable installation
    private static void Migrate()
    {
        Package(false, "2.0.0", Release2);
        string data = P("g", "data");
        string elsewhere = SourceData(data);
        Dictionary<string, string> source = Snapshot(data);
        Dictionary<string, string> sourceMods = Snapshot(Path.Combine(elsewhere, "A"));
        string target = P("g", "new");
        object request = Migration(data, true, elsewhere);
        Set(request, "TargetDirectory", target);
        Set(request, "InstanceKind", Kind("Portable"));
        Set(request, "SourceInstallDirectory", P("g", "old MO2"));
        object result = Execute(request);
        string details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && (string)Get(result, "Message") == "La instalación nueva recibió los datos seleccionados." && Contains(details, data),
            "migrated: " + details);
        Expect(Text(Path.Combine(target, @"mods\A\a.esp")) == "mod a" && Text(Path.Combine(target, @"downloads\A.7z")) == "archive" &&
            Text(Path.Combine(target, @"Elden Ring Shared Saves\ER0000.sl2")) == "save" && Text(Path.Combine(target, "nexuscatmap.dat")) == "1|1" &&
            File.Exists(Path.Combine(target, "portable.txt")) && Contains(Text(Path.Combine(target, "ModOrganizer.ini")), "%BASE_DIR%/mods"), "the data is in the new folder");
        Expect(Differs(source, Snapshot(data)) == "" && Differs(sourceMods, Snapshot(Path.Combine(elsewhere, "A"))) == "", "the source is left as it was");
        object state = Call("LoadState", target);
        Expect((bool)Get(FileOf(state, @"mods\A\a.esp"), "IsUserData") && (bool)Get(FileOf(state, "portable.txt"), "IsPortableMarker"), "the record knows the data from the program");

        // stopped while copying: everything it copied goes, the source stays
        string second = P("g", "second");
        Set(request, "TargetDirectory", second);
        FailAt("Copiando datos seleccionados (3 /");
        Exception error = ExecuteThrows(request);
        Expect(error != null && !Directory.Exists(second) && Differs(source, Snapshot(data)) == "", "stopped while copying: nothing left, the source as it was");

        // the source's MO2 still open
        atProgress = null;
        Process sleeper = Sleeper(P("g", "old MO2"), 60000);
        processes["ModOrganizer"] = Running(sleeper);
        error = ExecuteThrows(request);
        Expect(error != null && Contains(error.Message, "MO2 de origen") && !sleeper.HasExited, "the source's MO2 open: refused");
        Set(request, "ForceCloseMo2", true);
        result = Execute(request);
        Expect(sleeper.WaitForExit(10000) && (bool)Get(result, "Success"), "forced: closed, then migrated");
        processes.Clear();
    }

    // ---- 8b. a migration without the mods: the new copy uses them where
    // they are, and no uninstall of it ever touches them
    private static void MigrateModsInPlace()
    {
        Package(false, "2.0.0", Release2);
        string data = P("gm", "data");
        string elsewhere = SourceData(data);
        Write(Path.Combine(elsewhere, @"A\meta.ini"), "[General]");
        Dictionary<string, string> mods = Snapshot(elsewhere);
        foreach (bool removeAll in new[] { false, true })
        {
            string target = P("gm", removeAll ? "all" : "keep");
            object request = Migration(data, true, elsewhere);
            Set(request, "CopyMods", false);
            Set(request, "TargetDirectory", target);
            Set(request, "InstanceKind", Kind("Portable"));
            Set(request, "SourceInstallDirectory", P("gm", "old MO2"));
            object result = Execute(request);
            string details = (string)Get(result, "Details");
            Expect((bool)Get(result, "Success") && !Directory.Exists(Path.Combine(target, "mods")) && Contains(details, elsewhere) &&
                Contains(Text(Path.Combine(target, "ModOrganizer.ini")), "mod_directory=" + elsewhere.Replace('\\', '/')),
                "migrated without the mods: they are used from where they are, and the summary says so: " + details);
            Expect(((List<string>)Call("ExternalDataFolders", target, false)).Exists(folder => PathsEqual(folder, elsewhere)), "the window lists them as kept outside");
            result = Call("ReverseInstall", Request(target, "Uninstall", removeAll, false, false), null);
            Expect((bool)Get(result, "Success") && Differs(mods, Snapshot(elsewhere)) == "",
                (removeAll ? "remove everything" : "keep the data") + ": the original mods folder is left exactly as it was");
        }
        // without the settings no ModOrganizer.ini points anywhere: nothing said
        string bare = P("gm", "bare");
        object noSettings = Migration(data, true);
        Set(noSettings, "CopyMods", false);
        Set(noSettings, "CopySettings", false);
        Set(noSettings, "TargetDirectory", bare);
        Set(noSettings, "InstanceKind", Kind("Portable"));
        Set(noSettings, "SourceInstallDirectory", P("gm", "old MO2"));
        Expect(!Contains((string)Get(Execute(noSettings), "Details"), elsewhere), "settings not copied: the mods folder isn't named");
        Expect(Differs(mods, Snapshot(elsewhere)) == "", "and still untouched");

        // the downloads not copied either: the copy uses them where they are, and says so
        string downloads = Path.Combine(data, "dl");
        Dictionary<string, string> archives = Snapshot(downloads);
        foreach (bool removeAll in new[] { false, true })
        {
            string target = P("gm", removeAll ? "dl-all" : "dl-keep");
            object request = Migration(data, true, elsewhere);
            Set(request, "CopyDownloads", false);
            Set(request, "TargetDirectory", target);
            Set(request, "InstanceKind", Kind("Portable"));
            Set(request, "SourceInstallDirectory", P("gm", "old MO2"));
            object result = Execute(request);
            string details = (string)Get(result, "Details");
            string ini = Text(Path.Combine(target, "ModOrganizer.ini"));
            Expect((bool)Get(result, "Success") && !Directory.Exists(Path.Combine(target, "downloads")) && Directory.Exists(Path.Combine(target, "mods")) &&
                Contains(ini, "download_directory=" + downloads.Replace('\\', '/')) && Contains(ini, "mod_directory=%BASE_DIR%/mods") &&
                Contains(details, "Las descargas no se copiaron") && Contains(details, downloads) && !Contains(details, "Los mods no se copiaron"),
                "migrated without the downloads: used from where they are, the mods copied: " + details);
            result = Call("ReverseInstall", Request(target, "Uninstall", removeAll, false, false), null);
            Expect((bool)Get(result, "Success") && Differs(archives, Snapshot(downloads)) == "",
                (removeAll ? "remove everything" : "keep the data") + ": the original downloads are left as they were");
        }
        // neither copied: both are named
        {
            string target = P("gm", "neither");
            object request = Migration(data, true, elsewhere);
            Set(request, "CopyDownloads", false);
            Set(request, "CopyMods", false);
            Set(request, "TargetDirectory", target);
            Set(request, "InstanceKind", Kind("Portable"));
            Set(request, "SourceInstallDirectory", P("gm", "old MO2"));
            string details = (string)Get(Execute(request), "Details");
            string ini = Text(Path.Combine(target, "ModOrganizer.ini"));
            Expect(Contains(details, "Los mods no se copiaron") && Contains(details, "Las descargas no se copiaron") &&
                Contains(ini, "mod_directory=" + elsewhere.Replace('\\', '/')) && Contains(ini, "download_directory=" + downloads.Replace('\\', '/')), "both kept where they are: " + details);
        }

        // the mods folder itself a link (a junction to another drive): the copy can't go through
        // it, so it is used in place, said, and never touched by an uninstall
        string linkedData = P("gj", "data"), realMods = P("gj", "real mods");
        Write(Path.Combine(linkedData, "ModOrganizer.ini"), "[General]\r\ngameName=Skyrim Special Edition\r\n[Settings]\r\nlanguage=es\r\n");
        Write(Path.Combine(linkedData, @"profiles\Default\modlist.txt"), "+A");
        Write(Path.Combine(realMods, @"A\a.esp"), "mod a");
        Junction(Path.Combine(linkedData, "mods"), realMods);
        Dictionary<string, string> real = Snapshot(realMods);
        object onlyMods = Migration(linkedData, true);
        foreach (string copy in new[] { "CopyProfiles", "CopyDownloads", "CopyOverwrite", "CopySettings", "CopyCategories" }) Set(onlyMods, copy, false);
        Expect((bool)Call("HasSelectedMigrationData", onlyMods), "only the linked mods asked for: there is something to migrate");
        foreach (bool removeAll in new[] { false, true })
        {
            string target = P("gj", removeAll ? "all" : "keep");
            object request = Migration(linkedData, true, Path.Combine(linkedData, "mods"));
            Set(request, "TargetDirectory", target);
            Set(request, "InstanceKind", Kind("Portable"));
            Set(request, "SourceInstallDirectory", P("gj", "old MO2"));
            object result = Execute(request);
            string details = (string)Get(result, "Details");
            Expect((bool)Get(result, "Success") && !Directory.Exists(Path.Combine(target, "mods")) &&
                Contains(Text(Path.Combine(target, "ModOrganizer.ini")), "mod_directory=" + Path.Combine(linkedData, "mods").Replace('\\', '/')) &&
                Contains(details, "La carpeta de mods es un enlace, así que no se copió") && Contains(details, Path.Combine(linkedData, "mods")),
                "a linked mods folder: used in place, and said: " + details);
            result = Call("ReverseInstall", Request(target, "Uninstall", removeAll, false, false), null);
            Expect((bool)Get(result, "Success") && Differs(real, Snapshot(realMods)) == "", (removeAll ? "remove everything" : "keep the data") + ": the linked mods are untouched");
        }
        object linkedBare = Migration(linkedData, true);
        Set(linkedBare, "CopySettings", false);
        Set(linkedBare, "TargetDirectory", P("gj", "bare"));
        Set(linkedBare, "InstanceKind", Kind("Portable"));
        Set(linkedBare, "SourceInstallDirectory", P("gj", "old MO2"));
        string bareDetails = (string)Get(Execute(linkedBare), "Details");
        Expect(Contains(bareDetails, "como no se copiaron los ajustes") && !Directory.Exists(P("gj", "bare", "mods")), "without the settings: said that the linked mods aren't used: " + bareDetails);

        // the settings read as QSettings wrote them: \xHHHH for what isn't ASCII, quotes, \\ and \"
        string escaped = Write(P("gj", "escaped.ini"), "[Settings]\r\nmod_directory=C:/Jue\\x00f1os/mods\r\ndownload_directory=\"D:/a, b\\\\c\\\"d\"\r\n");
        Expect((string)Call("ReadIniSetting", escaped, "mod_directory") == "C:/Jueños/mods" && (string)Call("ReadIniSetting", escaped, "download_directory") == "D:/a, b\\c\"d",
            "QSettings' escapes are read: " + Call("ReadIniSetting", escaped, "mod_directory") + " | " + Call("ReadIniSetting", escaped, "download_directory"));
        escaped = Write(P("gj", "byhand.ini"), "[Settings]\r\nmod_directory=C:\\Users\\me\\mods\r\nbase_directory=\"D:\\x\"\r\nend=C:\\\r\n");
        Expect((string)Call("ReadIniSetting", escaped, "mod_directory") == @"C:\Users\me\mods" && (string)Call("ReadIniSetting", escaped, "base_directory") == @"D:\x" &&
            (string)Call("ReadIniSetting", escaped, "end") == @"C:\", "a path written by hand with single backslashes: as it is");
    }

    // ---- 9. updates
    private static string Earlier(string name, string version, params string[] extraFiles)
    {
        Directory.CreateDirectory(P("u"));
        string target = P("u", name);
        Package(false, version, Release1.Concat(extraFiles).ToArray());
        object request = Fresh(target, "Portable");
        Set(request, "DesktopShortcut", true);
        Expect((bool)Get(Execute(request), "Success"), "the earlier release installed: " + name);
        return target;
    }

    private static object UpdateOf(string target)
    {
        object request = Req(target, "Update");
        Set(request, "InstanceKind", Kind("Portable"));
        return request;
    }

    private static void UserData(string target)
    {
        Write(Path.Combine(target, "ModOrganizer.ini"), "[Settings]\r\nlanguage=es\r\n");
        Write(Path.Combine(target, @"mods\A\a.esp"), "mod");
        Write(Path.Combine(target, @"profiles\Default\modlist.txt"), "+A");
        Write(Path.Combine(target, @"plugins\mine.py"), "the user's plugin");
        Write(Path.Combine(target, @"plugins\changed.dll"), "the user changed it");
        Write(Path.Combine(target, @"overwrite\x.ini"), "generated");
    }

    // A non-elevated fixture can have no trusted Program Files owner.
    // In that case simulate the successful registration step in the same
    // private test key. The restore must keep that command and its target.
    private static string UpdatedEntryForRestore(string target)
    {
        if (!Registered(target))
            Call("RegisterUninstallEntry", target, "2.0.0", 0L, false, Protected(target));
        string command = EntryValue(target, "UninstallString");
        Expect(DisplayVersion(target) == "2.0.0" && EntryValue(target, "InstallLocation") == target &&
            !String.IsNullOrEmpty(command) && EntryValue(target, "QuietUninstallString") == command + " /S",
            "the update registered its own version and uninstall commands");
        return command;
    }

    private static void RestoreCopiedVersion()
    {
        string source = P("v", "original-rc7");
        string target = P("v", "copied-rc7");
        Package(false, "2.0.0-rc.7", Release1);
        Expect((bool)Get(Execute(Fresh(source, "Portable")), "Success"), "install the original RC.7");
        Write(Path.Combine(source, @"mods\Local\sample.esp"), "local mod");
        var original = Snapshot(source);
        foreach (string relative in original.Keys)
        {
            string copy = Path.Combine(target, relative);
            if (!Inside(copy)) Abort("copy outside test folder");
            Directory.CreateDirectory(Path.GetDirectoryName(copy));
            File.Copy(Path.Combine(source, relative), copy);
        }
        Expect(Record(target) == null && !Registered(target) && (string)Call("InstalledReleaseVersion", target) == "" &&
            Differs(original, Snapshot(target)) == "", "the copy has the files but no inventory or Windows entry");
        Package(false, "2.0.0", Release2);
        object result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && (string)Get(Record(target), "Version") == "2.0.0" &&
            String.IsNullOrEmpty((string)Get(Record(target), "PreviousDisplayVersion")) &&
            Text(Path.Combine(target, "ModOrganizer.exe")) == Content("2.0.0", "ModOrganizer.exe"),
            "the updated copy has no reliable prior release number");
        string command = UpdatedEntryForRestore(target);
        result = Execute(Req(target, "Restore"));
        object restored = Record(target);
        Expect((bool)Get(result, "Success") && Differs(original, Snapshot(target)) == "" &&
            Text(Path.Combine(target, "ModOrganizer.exe")) == Content("2.0.0-rc.7", "ModOrganizer.exe") &&
            Differs(original, Snapshot(source)) == "", "restore returns the RC.7 bytes without touching the source");
        Expect(restored != null && (string)Get(restored, "Status") == "Completed" &&
            String.IsNullOrEmpty((string)Get(restored, "Version")) && (string)Call("InstalledReleaseVersion", target) == "",
            "an unknown restored version does not inherit the update's version");
        using (RegistryKey machine = Machine())
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            Expect(entry != null && entry.GetValue("DisplayVersion") == null && entry.GetValue("VersionMajor") == null &&
                entry.GetValue("VersionMinor") == null, "remove all three versions of the update from the copied installation's entry");
        Expect(EntryValue(target, "InstallLocation") == target && EntryValue(target, "UninstallString") == command &&
            EntryValue(target, "QuietUninstallString") == command + " /S", "keep the copied installation's uninstall commands");
    }

    private static void RestoreCompletedVersion()
    {
        const string previous = "1.1.0-beta.21";
        string target = P("v", "valid-completed");
        Package(false, previous, Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install a known previous version");
        var original = Snapshot(target);
        Call("RegisterUninstallEntry", target, "2.0.0", 0L, false, Protected(target));
        object valid = Record(target);
        Expect((string)Get(valid, "Status") == "Completed" && (string)Get(valid, "Version") == previous &&
            DisplayVersion(target) == "2.0.0" && (string)Call("InstalledReleaseVersion", target) == previous,
            "a stale matching entry disagrees with a completed inventory");
        Package(false, "2.0.0", Release2);
        object result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && (string)Get(Record(target), "PreviousDisplayVersion") == previous,
            "the update records the verified prior version rather than the stale entry");
        string command = UpdatedEntryForRestore(target);
        result = Execute(Req(target, "Restore"));
        Expect((bool)Get(result, "Success") && Differs(original, Snapshot(target)) == "" &&
            (string)Get(Record(target), "Version") == previous && (string)Call("InstalledReleaseVersion", target) == previous,
            "the restored files and version agree with the completed inventory");
        using (RegistryKey machine = Machine())
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            Expect(entry != null && (string)entry.GetValue("DisplayVersion") == previous &&
                Object.Equals(entry.GetValue("VersionMajor"), 1) && Object.Equals(entry.GetValue("VersionMinor"), 1) &&
                (string)entry.GetValue("UninstallString") == command, "Windows shows the restored version and keeps the uninstall command");

        // A legacy record never restored with an unknown version may still
        // use the matching Windows entry when it has no version of its own.
        object legacy = Record(target);
        Set(legacy, "Version", "");
        Call("SaveState", legacy);
        Expect((string)Call("InstalledReleaseVersion", target) == DisplayVersion(target) &&
            !String.IsNullOrEmpty(DisplayVersion(target)), "a versionless legacy inventory can still use its own entry");
    }

    private static void RestoreWithoutEntry()
    {
        string target = Earlier("unlisted", "1.0.2");
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(UninstallKey(target), false);
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update without an uninstall entry");
        Expect((string)Get(Call("LoadState", target), "PreviousDisplayVersion") == "1.0.2", "fallback to local version");
        object restored = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(restored, "Success") && (string)Call("InstalledReleaseVersion", target) == "1.0.2",
            "restore keeps the version even without an earlier uninstall entry");

        // A local edit is all that kept the restore from completing. The
        // program and its inventory baseline belong to the earlier release.
        foreach (bool staleEntry in new[] { false, true })
        {
            target = Earlier(staleEntry ? "stale-version" : "missing-version", "1.0.2");
            Package(false, "2.0.0", Release2);
            Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update before a local edit");
            string local = Write(Path.Combine(target, @"plugins\shipped.dll"), "local edit");
            restored = Execute(Req(target, "Restore"));
            Expect(!(bool)Get(restored, "Success") && (string)Get(Call("LoadState", target), "Status") == "RestoreNeedsAttention",
                "restore preserved the edit");
            using (RegistryKey machine = Machine())
            {
                if (!staleEntry) machine.DeleteSubKeyTree(UninstallKey(target), false);
                else using (RegistryKey key = machine.CreateSubKey(UninstallKey(target)))
                {
                    key.SetValue("InstallLocation", target);
                    key.SetValue("DisplayVersion", "2.0.0");
                }
            }
            Expect((string)Call("RegisteredDisplayVersion", target) == (staleEntry ? "2.0.0" : null) &&
                Text(Path.Combine(target, "ModOrganizer.exe")) == Content("1.0.2", "ModOrganizer.exe"),
                "earlier executable, stale or absent Windows entry");
            Package(false, "2.0.1", Release2);
            Expect((bool)Get(Execute(UpdateOf(target)), "Success") && (string)Get(Call("LoadState", target), "PreviousDisplayVersion") == "1.0.2",
                "update records the restored version despite a missing or stale entry");
            Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Text(local) == "local edit" &&
                (string)Call("InstalledReleaseVersion", target) == "1.0.2", "restoring again keeps the edit and the release version");
        }
    }

    private static void LongBackupRestore()
    {
        // Only the backup crosses MAX_PATH. SafeFiles writes it even with
        // LongPathsEnabled off, so inspection and recovery must find it too.
        string target = Earlier("deep", "1.1.0-beta.18");
        string prefix = @"plugins\__pycache__\";
        string sample = Path.Combine(Backups(target), "20260101-000000-000", prefix + ".pyc");
        string relative = prefix + new string('a', Math.Max(8, 261 - sample.Length)) + ".pyc";
        string cache = Write(Path.Combine(target, relative), "old cache");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update before long backup restore");
        object state = Call("LoadState", target);
        string backup = Path.Combine((string)Get(state, "BackupDirectory"), relative);
        Expect(backup.Length >= 260 && cache.Length < 260, "only the backup needs long paths");

        // Model a pending recovery where this is the only original file.
        IList files = ListOf("InstallFileState");
        files.Add(FileOf(state, relative));
        Set(state, "Files", files);
        Set(state, "Status", "Installing");
        Call("SaveState", state);
        Expect((bool)Call("IsUnfinishedUpdate", state, target), "long backup protects a pending update");
        var info = (Dictionary<string, object>)CallOn(SetupType("InstallerBackend"), "Inspect", target);
        Expect((bool)info["validBackup"], "the restore option is offered for a long backup");
        Write(cache, "regenerated");
        object result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && Text(cache) == "old cache", "long backup restored");
    }

    private static void LongBackupDirectory()
    {
        // Put only the dated backup directory beyond MAX_PATH. The inventory
        // and the installation still fit even when Windows long paths are off.
        string stamp = "20260101-000000-000";
        string sample = Path.Combine(Backups(P("u", "deep-folder")), stamp);
        string local = Path.Combine(Local(), new string('b', Math.Max(1, 260 - sample.Length - 1)));
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = local;
        Directory.CreateDirectory(local);
        string target = Earlier("deep-folder", "1.1.0-beta.18");
        UserData(target);
        var before = Snapshot(target);
        Package(false, "2.0.0", Release2);

        FailAt("Instalando componentes (5 /");
        Exception stopped = ExecuteThrows(UpdateOf(target));
        atProgress = null;
        Expect(stopped != null && Contains(stopped.Message, "se revirtieron") &&
            Differs(before, Snapshot(target)) == "", "a stopped update restores from the deep folder");
        Expect(!Directory.Exists(Backups(target)) || Directory.GetDirectories(Backups(target)).Length == 0,
            "a clean rollback removes the deep folder");

        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update with a deep backup folder");
        object state = Call("LoadState", target);
        string backup = (string)Get(state, "BackupDirectory");
        Expect(backup.Length >= 260 && StateFile(target).Length < 260, "the backup folder itself needs long paths");
        Set(state, "Status", "Installing");
        Call("SaveState", state);
        Set(state, "BackupDirectory", backup + "-missing");
        Expect(!(bool)Call("IsUnfinishedUpdate", state, target), "a missing deep folder is not a backup");
        Set(state, "BackupDirectory", backup);
        Expect((bool)Call("IsUnfinishedUpdate", state, target), "the deep folder protects a pending update");
        var info = (Dictionary<string, object>)CallOn(SetupType("InstallerBackend"), "Inspect", target);
        Expect((bool)info["validBackup"], "the restore option is offered for a deep folder");
        object result = Execute(Req(target, "Restore"));
        Expect((bool)Get(result, "Success") && Differs(before, Snapshot(target)) == "",
            "restore from the deep folder brings every file back");
        Expect(!Directory.Exists(Backups(target)), "restore cleans up the backup tree");
    }

    private static void LongInventory()
    {
        string sample = Path.GetDirectoryName(StateFile(P("u", "deep-state")));
        string local = Path.Combine(Local(), new string('i', Math.Max(1, 260 - sample.Length - 1)));
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = local;
        Directory.CreateDirectory(ExtendedPath(local));
        string target = Earlier("deep-state", "1.1.0-beta.18");
        string record = StateFile(target);
        Expect(Path.GetDirectoryName(record).Length >= 260 && Call("LoadState", target) != null,
            "a new installation can write, replace and read its deep inventory");
        UserData(target);
        var before = Snapshot(target);
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update with a deep inventory");
        object state = Call("LoadState", target);
        Set(state, "Status", "Installing");
        Call("SaveState", state);
        Expect(ExecuteThrows(UpdateOf(target)) != null, "a deep pending record still blocks another update");
        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Differs(before, Snapshot(target)) == "",
            "a restore with a deep record brings every file back");
        Expect(!Directory.Exists(ExtendedPath(Backups(target))) && Call("LoadState", target) != null,
            "restore retires the deep backup and keeps the restored version's record");

        string older = Write(Path.Combine(Backups(target), "older", "uibase.dll"), "earlier");
        Write(record, "");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && File.Exists(ExtendedPath(older)),
            "an unreadable deep record protects earlier backups");
        string review = (string)Get(Call("LoadState", target), "BackupDirectory");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Directory.GetDirectories(ExtendedPath(Backups(target))).Length == 3 &&
            Directory.Exists(ExtendedPath(review)) && Text(ExtendedPath(older)) == "earlier",
            "the deep inventory protects the unidentified backup and its first unverified baseline");
        string legacy = (string)Call("LegacyStatePathFor", target);
        Write(legacy, File.ReadAllText(ExtendedPath(record)));
        File.Delete(ExtendedPath(record));
        Expect(Call("LoadState", target) != null, "an earlier-name inventory is readable at depth");
        Call("SaveState", Call("LoadState", target));
        Call("DeleteState", target);
        Expect(!Directory.Exists(ExtendedPath(Path.GetDirectoryName(record))) &&
            !Directory.Exists(ExtendedPath(Path.GetDirectoryName(legacy))), "both empty inventory folders go");
    }

    private static void LongBackupSaves()
    {
        // The root fits MAX_PATH but the folder below it does not. A partial
        // directory listing must never let automatic cleanup erase a save.
        string target = P("u", "gone-deep");
        string local = Path.Combine(Local(), new string('s', Math.Max(1, 256 - Backups(target).Length - 1)));
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = local;
        Call("SaveState", State(target, new Dictionary<string, string>()));
        string folder = Path.Combine(Backups(target), "20260101-000000-000");
        string save = ExtendedPath(Write(Path.Combine(folder, @"profiles\Default\_saves\partida.ess"), "save"));
        Call("RemoveGoneInstallationData", target);
        Expect(Text(save) == "save" && File.Exists(ExtendedPath(StateFile(target))),
            "a save in a deep folder protects both the backup and the record");
        if (!File.Exists(save)) return;
        File.Delete(save);
        Write(Path.Combine(folder, "uibase.dll"), "program");
        Call("RemoveGoneInstallationData", target);
        Expect(!Directory.Exists(ExtendedPath(Backups(target))) && !File.Exists(ExtendedPath(StateFile(target))),
            "without saves the obsolete deep backup and record go");
    }

    private static void RestorePreflight()
    {
        string target = Earlier("preflight", "1.1.0-beta.18");
        UserData(target);
        var before = Snapshot(target);
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update before restore checks");
        string backup = (string)Get(Call("LoadState", target), "BackupDirectory");

        // A single missing or damaged source must not restore the other files
        // first, nor mark an untouched installation as partially restored.
        var installed = Snapshot(target);
        string previousInventory = Text(StateFile(target));
        string originalDll = Path.Combine(backup, "uibase.dll");
        byte[] intact = File.ReadAllBytes(originalDll);
        File.WriteAllText(originalDll, "damaged");
        Exception damaged = ExecuteThrows(Req(target, "Restore"));
        Expect(damaged != null && Contains(damaged.Message, "uibase.dll") &&
            Differs(installed, Snapshot(target)) == "" && Text(StateFile(target)) == previousInventory,
            "a damaged backup leaves the entire installation and inventory intact");
        File.Delete(originalDll);
        Exception missing = ExecuteThrows(Req(target, "Restore"));
        Expect(missing != null && Contains(missing.Message, "uibase.dll") &&
            Differs(installed, Snapshot(target)) == "" && Text(StateFile(target)) == previousInventory,
            "a missing backup leaves the entire installation and inventory intact");
        File.WriteAllBytes(originalDll, intact);

        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") &&
            Differs(before, Snapshot(target)) == "", "the repaired backup restores normally");
    }

    private static void RestoreLocked()
    {
        string target = P("u", "restore-locked");
        string[] extra = Enumerable.Range(0, 50).Select(i => @"resources\r" + i + ".txt").ToArray();
        Package(false, "1.1.0", Release1.Concat(extra).ToArray());
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "installed before restore tests");
        UserData(target);
        var before = Snapshot(target);
        Package(false, "2.0.0", Release2.Concat(extra).ToArray());
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "updated before restore tests");
        string added = @"mods\B\b.esp";
        before[added] = Hash(Write(Path.Combine(target, added), "added after update"));
        string backup = (string)Get(Call("LoadState", target), "BackupDirectory");
        var saved = Snapshot(backup);
        object result;
        using (Lock(Path.Combine(target, "uibase.dll")))
            result = Execute(Req(target, "Restore"));
        Expect(!(bool)Get(result, "Success") && Contains((string)Get(result, "Details"), "uibase.dll") &&
            (string)Get(Call("LoadState", target), "Status") == "RestoreNeedsAttention", "the open DLL needs another restore");
        var mixed = Snapshot(target);
        Expect(mixed["uibase.dll"] != before["uibase.dll"] && mixed["ModOrganizer.exe"] == before["ModOrganizer.exe"],
            "the open DLL left the folder mixing both releases");
        string record = Text(StateFile(target));
        Exception error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Contains(error.Message, "no terminó") && Text(StateFile(target)) == record &&
            Differs(mixed, Snapshot(target)) == "" && Differs(saved, Snapshot(backup)) == "",
            "a further update cannot replace the original backup with the mixture");
        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Differs(before, Snapshot(target)) == "",
            "released DLL: the earlier files and the new mod");

        // Hold the record after preflight and the first forty restored files.
        // Only the final record write fails. The entire backup must survive.
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "updated again");
        backup = (string)Get(Call("LoadState", target), "BackupDirectory");
        saved = Snapshot(backup);
        FileStream held = null;
        atProgress = delegate(string message)
        {
            if (held == null && message.StartsWith("Restaurando archivos", StringComparison.Ordinal))
                held = Lock(StateFile(target));
        };
        try { result = Execute(Req(target, "Restore")); }
        finally { if (held != null) held.Dispose(); atProgress = null; }
        Expect(held != null && !(bool)Get(result, "Success") && Differs(before, Snapshot(target)) == "" &&
            Differs(saved, Snapshot(backup)) == "" && (bool)Call("IsUnfinishedUpdate", Call("LoadState", target), target),
            "a locked final record leaves the backup for another restore");
        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Differs(before, Snapshot(target)) == "" &&
            (string)Get(Call("LoadState", target), "Version") == "1.1.0", "the retry commits the earlier version");

        // Once the restored record is saved, a file in use during cleanup
        // only leaves a warning. The completed record must stay in place.
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update before cleanup warning");
        backup = (string)Get(Call("LoadState", target), "BackupDirectory");
        using (Lock(Path.Combine(backup, "uibase.dll")))
            result = Execute(Req(target, "Restore"));
        object restored = Call("LoadState", target);
        Expect((bool)Get(result, "Success") && (bool)Get(result, "HasWarnings") &&
            Contains((string)Get(result, "Details"), "archivos de recuperación") && Differs(before, Snapshot(target)) == "" &&
            (string)Get(restored, "Version") == "1.1.0" && (string)Get(restored, "Status") == "Completed" &&
            String.IsNullOrEmpty((string)Get(restored, "BackupDirectory")), "cleanup warning keeps the completed restore");

        // A modified file alone must not block all future updates, but a
        // release-specific file that could not be removed must still block one.
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update before local changes");
        const string edited = @"plugins\shipped.dll";
        string local = Write(Path.Combine(target, edited), "local edit");
        using (Lock(Path.Combine(target, @"plugins\new.dll")))
            result = Execute(Req(target, "Restore"));
        error = ExecuteThrows(UpdateOf(target));
        Expect(!(bool)Get(result, "Success") && error != null && Contains(error.Message, "no terminó") &&
            Text(local) == "local edit", "the new DLL still needs removal despite a local edit");
        result = Execute(Req(target, "Restore"));
        Expect(!(bool)Get(result, "Success") && Text(local) == "local edit" &&
            !(bool)Call("IsUnfinishedUpdate", Call("LoadState", target), target), "only a preserved change is left");
        using (new FileStream(local, FileMode.Open, FileAccess.Read, FileShare.None))
            Expect((bool)Call("IsUnfinishedUpdate", Call("LoadState", target), target),
                "an unreadable file cannot be assumed to be a local edit");
        Package(false, "2.0.1", Release2.Where(file => file != edited).ToArray());
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Text(local) == "local edit",
            "the next release can update without removing a locally edited plugin it dropped");

        // An update can replace a local edit if it ships the same file.
        // Restore must recover the edit without calling it a stock file.
        target = P("u", "restore-local");
        Package(false, "1.1.0", Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "installed before editing two plugins");
        local = Write(Path.Combine(target, edited), "edited and replaced");
        string dropped = Write(Path.Combine(target, @"plugins\changed.dll"), "edited and dropped");
        before = Snapshot(target);
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update replaces one edit and leaves the other");
        object update = Call("LoadState", target);
        object plugin = FileOf(update, edited);
        Expect((bool)Get(plugin, "OwnedByRevamped") && (string)Get(plugin, "OriginalSha256") == before[edited] &&
            Hash(Path.Combine((string)Get(update, "BackupDirectory"), edited)) == before[edited] &&
            (string)Get(plugin, "InstalledSha256") == Hash(local) && Text(local) == Content("2.0.0", edited) &&
            Text(dropped) == "edited and dropped", "installed and backup hashes still describe the right files");
        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Differs(before, Snapshot(target)) == "",
            "all original bytes including both edits restored");
        plugin = FileOf(Call("LoadState", target), edited);
        Expect((bool)Get(plugin, "OwnedByRevamped") && (bool)Get(plugin, "KeptAsChanged") &&
            (string)Get(plugin, "InstalledSha256") == Hash64(Content("1.1.0", edited)),
            "the restored edit is compared against the earlier package");
        result = Execute(UninstallOf(target, false));
        Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 2 &&
            Text(local) == "edited and replaced" && Text(dropped) == "edited and dropped",
            "the default uninstall preserves both edits after restore");
    }

    private static void ChangedWhileClosing()
    {
        foreach (bool added in new[] { false, true })
        {
            string target = P("u", added ? "added-on-close" : "edited-on-close");
            string relative = added ? @"plugins\new.dll" : @"stylesheets\x.qss";
            string live = Path.Combine(target, relative);
            Package(false, "1.0.0", Release1);
            Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success") && File.Exists(live) != added,
                "initial file presence before closing: " + relative);
            string record = Hash(StateFile(target));
            Package(false, "2.0.0", Release2);
            Dictionary<string, string> expected = null;
            // EnsureMo2Closed asks this seam after inventorying the target and
            // before copying it. No actual process is started or stopped.
            processes["eldenring"] = delegate {
                if (expected == null) {
                    Write(live, "saved while closing");
                    expected = Snapshot(target);
                }
                return new Process[0];
            };
            Exception error;
            try { error = ExecuteThrows(UpdateOf(target)); }
            finally { processes.Remove("eldenring"); }
            Expect(expected != null && error != null && Contains(error.Message, relative) &&
                Differs(expected, Snapshot(target)) == "" && Hash(StateFile(target)) == record &&
                (!Directory.Exists(Backups(target)) || Directory.GetDirectories(Backups(target)).Length == 0),
                "the update refused the late change before committing: " + relative);
            if (error == null || expected == null) continue;
            Expect((bool)Get(Execute(UpdateOf(target)), "Success") &&
                Text(Path.Combine((string)Get(Call("LoadState", target), "BackupDirectory"), relative)) == "saved while closing",
                "retry backs up the final bytes: " + relative);
        }
    }

    private static void ReplacedEditsAcrossUpdates()
    {
        const string edited = @"plugins\shipped.dll";
        const string dropped = @"plugins\changed.dll";
        string target = P("u", "edits");
        string saved = Path.Combine(Local(), @"MO2 Revamped Installer\preserved-edits", (string)Call("TargetKey", target));
        string copy = Path.Combine(saved, edited);
        Package(false, "1.0.0", Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install before two updates");
        UserData(target);
        string local = Write(Path.Combine(target, edited), "first edit");
        string game = Write(Path.Combine(target, @"profiles\Default\saves\demo.ess"), "sample save");
        Package(false, "2.0.0", Release2);
        object first = Execute(UpdateOf(target));
        string backup = (string)Get(Call("LoadState", target), "BackupDirectory");
        string original = Path.Combine(backup, edited);
        Expect((bool)Get(first, "Success") && Text(original) == "first edit" && !Directory.Exists(saved),
            "only the ordinary restore copy is needed after the first update");
        Expect((bool)Get(first, "HasWarnings") && Contains((string)Get(first, "Details"), "habías modificado") &&
            Contains((string)Get(first, "Details"), backup), "first update identifies the local change and its backup");
        string mod = Write(Path.Combine(target, @"mods\B\b.esp"), "later mod");
        var middle = Snapshot(target);
        var previous = Snapshot(backup);
        string record = Hash(StateFile(target));
        Package(false, "3.0.0", Release2);
        Exception error;
        using (new FileStream(original, FileMode.Open, FileAccess.Read, FileShare.None))
            error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Contains(error.Message, edited) && Hash(StateFile(target)) == record &&
            Differs(middle, Snapshot(target)) == "" && Differs(previous, Snapshot(backup)) == "",
            "a locked local edit stops the update before changing the installation, inventory or previous backup");
        if (error == null) return;
        Write(original, "corrupt");
        error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Hash(StateFile(target)) == record && !File.Exists(copy) && Text(original) == "corrupt",
            "a backup with the wrong hash cannot be published as a local edit");
        Write(original, "first edit");
        object second = Execute(UpdateOf(target));
        Expect((bool)Get(second, "Success") && (bool)Get(second, "HasWarnings") &&
            Contains((string)Get(second, "Details"), saved) && Text(copy) == "first edit",
            "the second update saves the edit separately and reports its location");
        Expect(!Directory.Exists(backup) && Directory.GetDirectories(Backups(target)).Length == 1 &&
            Snapshot(saved).Count == 1 && Text(Path.Combine(target, dropped)) == "the user changed it" &&
            Text(mod) == "later mod" && Text(game) == "sample save", "one restore point and only the replaced edit saved separately");
        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Differs(middle, Snapshot(target)) == "" &&
            !Directory.Exists(Backups(target)) && Text(copy) == "first edit", "restore gets the intermediate version and keeps the edit");

        Write(local, "first edit");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "the same edit was applied again");
        using (Lock(copy))
            Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Snapshot(saved).Count == 1,
                "an identical copy is reused without writing it again");
        Write(local, "second edit");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "a different edit has a new restore point");
        record = Hash(StateFile(target));
        middle = Snapshot(target);
        previous = Snapshot(Backups(target));
        error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Contains(error.Message, copy) && Text(copy) == "first edit" &&
            Hash(StateFile(target)) == record && Differs(middle, Snapshot(target)) == "" &&
            Differs(previous, Snapshot(Backups(target))) == "", "a different saved edit is never overwritten");
        string moved = P("kept-edit.txt");
        File.Move(copy, moved);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Text(moved) == "first edit" && Text(copy) == "second edit",
            "moving the saved edit allows the update to finish");
        object repair = Execute(UpdateOf(target));
        Expect((bool)Get(repair, "Success") && !Contains((string)Get(repair, "Details"), saved) &&
            !Contains((string)Get(repair, "Details"), "habías modificado") && Snapshot(saved).Count == 1 &&
            Directory.GetDirectories(Backups(target)).Length == 1, "an ordinary repair makes no extra copy or edit warning");
    }

    private static void ReplacedUntrackedFile()
    {
        const string relative = @"plugins\new.dll";
        string target = P("u", "untracked");
        string key = (string)Call("TargetKey", target);
        string path = Path.Combine(@"MO2 Revamped Installer\preserved-edits", key, relative);
        string local = Path.Combine(Local(), new string('u', Math.Max(1, 268 - Path.Combine(Local(), path).Length - 1)));
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = local;
        Directory.CreateDirectory(ExtendedPath(local));
        string copy = Path.Combine(local, path);
        Package(false, "1.0.0", Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success") && copy.Length >= 260, "long local edit destination");
        string plugin = Write(Path.Combine(target, relative), "third party");
        Package(false, "2.0.0", Release2);
        object result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && Contains((string)Get(result, "Details"), "habías modificado o añadido") &&
            !(bool)Get(FileOf(Call("LoadState", target), relative), "OwnedByRevamped"), "a local plugin was replaced, without taking ownership");
        Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Text(plugin) == "third party" &&
            !File.Exists(ExtendedPath(copy)), "an immediate restore returns the original without an extra copy");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "update over local plugin again");
        string backup = (string)Get(Call("LoadState", target), "BackupDirectory");
        Package(false, "3.0.0", Release2);
        FailAt("Instalando componentes (5 /");
        Exception stopped;
        try { stopped = ExecuteThrows(UpdateOf(target)); }
        finally { atProgress = null; }
        Expect(stopped != null && Contains(stopped.Message, "se revirtieron") &&
            (string)Get(Call("LoadState", target), "BackupDirectory") == backup &&
            Text(ExtendedPath(Path.Combine(backup, relative))) == "third party" && Text(ExtendedPath(copy)) == "third party",
            "rollback leaves the deep saved file and the previous restore point intact");
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Text(ExtendedPath(copy)) == "third party",
            "the retry reuses the saved third-party file");
        Package(false, "4.0.0", Release2);
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && !Contains((string)Get(result, "Details"), "preserved-edits") &&
            Text(plugin) == Content("4.0.0", relative) && Text(ExtendedPath(copy)) == "third party",
            "later updates do not try to save stock files over the local plugin");
    }

    private static void LocalPyQtStub()
    {
        const string relative = @"plugins\plugin_python\libs\PyQt6\LocalTypes.pyi";
        foreach (bool restore in new[] { false, true })
        {
            string target = P("u", restore ? "stub-restore" : "stub-keep");
            string file = Path.Combine(target, relative);
            Package(false, "2.0.0-rc.7", Release1);
            Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install before adding a local type stub");
            Write(file, "class LocalTool: ...");
            string original = Hash(file);
            Package(false, "2.0.0", Release2);
            object result = Execute(UpdateOf(target));
            Expect((bool)Get(result, "Success") && File.Exists(file) && Hash(file) == original &&
                FileOf(Call("LoadState", target), relative) == null, "a local stub never belonged to either package");
            if (restore)
                Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && File.Exists(file) &&
                    Hash(file) == original, "restore keeps the local type stub");
            result = Execute(UninstallOf(target, false));
            Expect((bool)Get(result, "Success") && !File.Exists(Path.Combine(target, "ModOrganizer.exe")) &&
                File.Exists(file) && Hash(file) == original, "keep-data uninstall preserves the local stub, restore=" + restore);
        }
    }

    private static void ObsoleteLocalBinaries()
    {
        const string edited = @"plugins\plugin_python\libs\PyQt6\QtPdf.pyd";
        const string stock = @"plugins\plugin_python\libs\PyQt6\QtSensors.pyd";
        const string tls = @"dlls\tls\qopensslbackend.dll";
        const string omod = @"plugins\installer_omod\RtfPipe.dll";
        const string cache = @"plugins\__pycache__\x.cpython-312.pyc";
        string[] local = { edited, tls, omod };
        string[] retired = { edited, tls, omod, stock, cache };
        foreach (string action in new[] { "keep", "rotate", "restore" })
        {
            string target = P("u", "obsolete-" + action);
            Package(false, "1.1.0-beta.18", Release1.Concat(new[] { edited, stock }).ToArray());
            Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install obsolete binaries");
            foreach (string path in local) Write(Path.Combine(target, path), "local " + path);
            Write(Path.Combine(target, cache), "regenerated");
            var before = Snapshot(target);
            Package(false, "2.0.0", Release2);
            object result = Execute(UpdateOf(target));
            object state = Call("LoadState", target);
            string backup = ExtendedPath((string)Get(state, "BackupDirectory"));
            Expect((bool)Get(result, "Success") && retired.All(path => !File.Exists(Path.Combine(target, path)) &&
                Hash(Path.Combine(backup, path)) == before[path]), "all obsolete files retired and backed up " + action);
            Expect(retired.All(path => ((IList)Get(state, "Files")).Cast<object>().Count(file =>
                String.Equals((string)Get(file, "Path"), path, StringComparison.OrdinalIgnoreCase)) == 1),
                "one record per obsolete file " + action);
            Expect((bool)Get(result, "HasWarnings") && Contains((string)Get(result, "Details"), "habías modificado o añadido"),
                "obsolete local files named as replacements " + action);
            if (action == "restore")
            {
                Expect((bool)Get(Execute(Req(target, "Restore")), "Success") && Differs(before, Snapshot(target)) == "",
                    "restore gives all obsolete files back in place");
                state = Call("LoadState", target);
                Expect(FileOf(state, tls) == null && FileOf(state, omod) == null &&
                    (string)Get(FileOf(state, edited), "InstalledSha256") == Hash64(Content("1.1.0-beta.18", edited)),
                    "restored local binaries do not become factory files");
                result = Execute(UninstallOf(target, false));
                Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 1 &&
                    local.All(path => Text(Path.Combine(target, path)) == "local " + path) &&
                    !File.Exists(Path.Combine(target, stock)) && !File.Exists(Path.Combine(target, cache)),
                    "keep-data uninstall after restore protects all three obsolete local files");
                continue;
            }
            if (action == "rotate")
                Expect((bool)Get(Execute(UpdateOf(target)), "Success") && !Directory.Exists(backup),
                    "a repair retires the earlier restore point");
            result = Execute(UninstallOf(target, false));
            string saved = ExtendedPath(Path.Combine(Local(), @"MO2 Revamped Installer\preserved-edits", (string)Call("TargetKey", target)));
            Expect((bool)Get(result, "Success") && !Directory.Exists(backup) &&
                retired.All(path => !File.Exists(Path.Combine(target, path))), "retired binaries stay out of the installation " + action);
            Expect(local.All(path => Text(Path.Combine(saved, path)) == "local " + path) &&
                !File.Exists(Path.Combine(saved, stock)) && !File.Exists(Path.Combine(saved, cache)),
                "only obsolete local binaries exported " + action);
        }
    }

    private static void ReintroducedPlugin()
    {
        const string relative = @"plugins\old.dll";
        foreach (bool uninstall in new[] { false, true })
        {
            string target = P("u", uninstall ? "retired-remove" : "retired-update");
            string file = Path.Combine(target, relative);
            Package(false, "1.0.0", Release1);
            Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install the original plugin");
            Package(false, "2.0.0", Release2);
            Expect((bool)Get(Execute(UpdateOf(target)), "Success") && !File.Exists(file) &&
                (bool)Get(FileOf(Call("LoadState", target), relative), "RemovedByUpdate"), "the second release retired the plugin");
            Write(file, "user replacement");
            Package(false, "3.0.0", Release1);
            object result = Execute(UpdateOf(target));
            Expect((bool)Get(result, "Success") && !(bool)Get(FileOf(Call("LoadState", target), relative), "OwnedByRevamped") &&
            Contains((string)Get(result, "Details"), "habías modificado o añadido"), "a replacement at a retired path belongs to the user");
            if (uninstall)
            {
                Execute(UninstallOf(target, false));
                Expect(Text(file) == "user replacement" && !File.Exists(Path.Combine(target, "ModOrganizer.exe")),
                    "uninstall returns the local plugin when the path was previously retired");
            }
            else
            {
                string copy = Path.Combine(Local(), @"MO2 Revamped Installer\preserved-edits", (string)Call("TargetKey", target), relative);
                Package(false, "4.0.0", Release1);
                Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Text(copy) == "user replacement",
                    "a later update keeps the user's copy when a retired path ships again");
            }
        }
    }

    private static string ReplacedEditForRemoval(string name, out string backup, out string preserved)
    {
        const string relative = @"plugins\shipped.dll";
        string target = P("u", name);
        Package(false, "1.0.0", Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install " + name);
        Write(Path.Combine(target, relative), "local edit before update");
        Write(Path.Combine(target, @"profiles\Demo\saves\demo.ess"), "sample save");
        Package(false, "2.0.0", Release2);
        object result = Execute(UpdateOf(target));
        backup = Path.Combine((string)Get(Call("LoadState", target), "BackupDirectory"), relative);
        preserved = Path.Combine(Local(), @"MO2 Revamped Installer\preserved-edits", (string)Call("TargetKey", target), relative);
        Expect((bool)Get(result, "Success") && Text(backup) == "local edit before update" &&
            !File.Exists(preserved), "the previous edit is in the restore point only");
        return target;
    }

    private static void UninstallReplacedEdits()
    {
        string backup, saved;
        string target = ReplacedEditForRemoval("keep-edit", out backup, out saved);
        string game = Path.Combine(target, @"profiles\Demo\saves\demo.ess");
        object result = Execute(UninstallOf(target, false));
        Expect((bool)Get(result, "Success") && Text(game) == "sample save" && Text(saved) == "local edit before update" &&
            !Directory.Exists(Backups(target)) && !File.Exists(StateFile(target)), "keep data also keeps the replaced program edit");
        Expect((bool)Get(result, "HasWarnings") && Contains((string)Get(result, "Details"), "preserved-edits"),
            "uninstall names the saved copy");

        target = ReplacedEditForRemoval("conflict-edit", out backup, out saved);
        Write(saved, "another edit");
        string record = Hash(StateFile(target));
        var installed = Snapshot(target);
        Exception error = ExecuteThrows(UninstallOf(target, false));
        Expect(error != null && Contains(error.Message, saved) && Text(saved) == "another edit" &&
            Text(backup) == "local edit before update" && Differs(installed, Snapshot(target)) == "" && Hash(StateFile(target)) == record,
            "conflict stops the uninstall before files or the inventory change");
        if (error != null)
        {
            string moved = P("older-personal-copy.txt");
            File.Move(saved, moved);
            Expect((bool)Get(Execute(UninstallOf(target, false)), "Success") && Text(saved) == "local edit before update" &&
                Text(moved) == "another edit", "move the previous saved copy and retry");
        }

        target = ReplacedEditForRemoval("pending-edit", out backup, out saved);
        string current = Write(Path.Combine(target, @"plugins\shipped.dll"), "local edit after update");
        result = Execute(Req(target, "Restore"));
        Expect(!(bool)Get(result, "Success") && Text(current) == "local edit after update" &&
            Text(backup) == "local edit before update" && !File.Exists(saved), "partial restore keeps both edits without exporting");
        result = Execute(UninstallOf(target, false));
        Expect(!(bool)Get(result, "Success") && Text(current) == "local edit after update" &&
            Text(saved) == "local edit before update", "the pending uninstall protects the previous edit");
        result = Execute(UninstallOf(target, true));
        Expect((bool)Get(result, "Success") && Text(saved) == "local edit before update" && !File.Exists(current) &&
            RemovedCopies().Any(file => Text(file) == "local edit after update"), "the requested removal preserves both changes separately");

        target = ReplacedEditForRemoval("all-edit", out backup, out saved);
        object all = UninstallOf(target, false);
        Set(all, "RemoveAllRemainingContents", true);
        result = Execute(all);
        Expect((bool)Get(result, "Success") && !File.Exists(saved) && !Directory.Exists(Backups(target)) &&
            !File.Exists(Path.Combine(target, @"profiles\Demo\saves\demo.ess")), "explicit removal of everything still removes the copy");

        target = P("u", "unowned-edit");
        Package(false, "1.0.0", Release1);
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "install before adding an untracked plugin");
        const string added = @"plugins\new.dll";
        string plugin = Write(Path.Combine(target, added), "my extra plugin");
        saved = Write(Path.Combine(Local(), @"MO2 Revamped Installer\preserved-edits", (string)Call("TargetKey", target), added), "older file");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && Text(plugin) == Content("2.0.0", added),
            "a newly supplied file replaced a third-party plugin");
        result = Execute(UninstallOf(target, false));
        Expect((bool)Get(result, "Success") && Text(plugin) == "my extra plugin" && Text(saved) == "older file" &&
            !Contains((string)Get(result, "Details"), "preserved-edits"), "restore a third-party file in place without an unnecessary conflict");
    }

    private static void GoneReplacedEdits()
    {
        string backup, saved;
        string target = ReplacedEditForRemoval("gone-edit", out backup, out saved);
        string moved = P("elsewhere");
        if (!Inside(target) || !Inside(moved)) Abort("move outside test folder");
        Directory.Move(target, moved);
        string record = Hash(StateFile(target));
        Write(saved, "older edit");
        Call("RemoveGoneInstallationData", target);
        Expect(Text(saved) == "older edit" && Text(backup) == "local edit before update" &&
            Hash(StateFile(target)) == record, "automatic cleanup leaves a conflicting edit and the recovery record intact");
        File.Move(saved, P("previously-saved.txt"));
        Call("RemoveGoneInstallationData", target);
        Expect(Text(saved) == "local edit before update" && !Directory.Exists(Backups(target)) && !File.Exists(StateFile(target)) &&
            Text(Path.Combine(moved, @"profiles\Demo\saves\demo.ess")) == "sample save",
            "automatic cleanup preserves the edit before removing the obsolete restore point");

        target = ReplacedEditForRemoval("orphan-edit", out backup, out saved);
        using (RegistryKey machine = Machine()) machine.DeleteSubKeyTree(UninstallKey(target), false);
        moved = P("second-location");
        if (!Inside(target) || !Inside(moved)) Abort("move outside test folder");
        Directory.Move(target, moved);
        using (new FileStream(backup, FileMode.Open, FileAccess.Read, FileShare.None))
            Call("RemoveGoneInstallationRecords");
        Expect(!File.Exists(saved) && Text(backup) == "local edit before update" && File.Exists(StateFile(target)),
            "automatic discovery leaves a locked edit and its inventory for a retry");
        Call("RemoveGoneInstallationRecords");
        Expect(Text(saved) == "local edit before update" && !File.Exists(StateFile(target)) && !Directory.Exists(Backups(target)),
            "automatic discovery secures the edit once the lock is released");
    }

    private static void RegisteredGoneInventory()
    {
        Type safeFiles = setup.GetType("Mo2RevampedSetup.SafeFiles", true);
        FieldInfo available = safeFiles.GetField("available", BindingFlags.NonPublic | BindingFlags.Static);
        if ((bool)safeFiles.GetProperty("Active", BindingFlags.NonPublic | BindingFlags.Static).GetValue(null, null))
        {
            string target = P("handles-unavailable", "gone");
            string backup = Write(Path.Combine(Backups(target), "20261201-000000-000", "uibase.dll"), "original");
            Call("SaveState", State(target, new Dictionary<string, string>()));
            object current = available.GetValue(null);
            try
            {
                available.SetValue(null, (bool?)false);
                Call("RemoveGoneInstallationData", target);
                Expect(File.Exists(StateFile(target)) && File.Exists(backup),
                    "automatic cleanup leaves recovery data alone when Windows cannot check file handles");
            }
            finally { available.SetValue(null, current); }
            Call("RemoveGoneInstallationData", target);
            Expect(!File.Exists(StateFile(target)) && !File.Exists(backup), "cleanup resumes once Windows checks are available");
        }
        foreach (string kind in new[] { "missing", "damaged", "locked" })
        {
            string backup, saved;
            string target = ReplacedEditForRemoval("registered-" + kind, out backup, out saved);
            string moved = P("moved-" + kind), record = StateFile(target);
            Register(target, "MO2 Revamped", target);
            if (!Inside(target) || !Inside(moved) || !Inside(record)) Abort("outside test folder");
            Directory.Move(target, moved);
            if (kind == "missing") File.Delete(record);
            if (kind == "damaged") Write(record, "unreadable");
            string before = File.Exists(record) ? Hash(record) : null;
            using (kind == "locked" ? new FileStream(record, FileMode.Open, FileAccess.Read, FileShare.None) : null)
                Call("RemoveOrphanUninstallEntries");
            Expect(!Registered(target) && Text(Path.Combine(moved, @"profiles\Demo\saves\demo.ess")) == "sample save",
                kind + " inventory: only the stale Windows entry goes");
            Expect(Text(backup) == "local edit before update" && !File.Exists(saved) &&
                (File.Exists(record) ? Hash(record) : null) == before,
                kind + " inventory: leave the recovery files untouched");
            if (kind == "locked")
            {
                Call("RemoveGoneInstallationRecords");
                Expect(Text(saved) == "local edit before update" && !File.Exists(record) && !Directory.Exists(Backups(target)),
                    "after unlocking the inventory cleanup can preserve the edit and finish");
            }
        }
    }

    private static void Update()
    {
        // A shipped stub must still be removed and restorable.
        string target = Earlier("beta18", "1.1.0-beta.18", @"plugins\plugin_python\libs\PyQt6\QtCore.pyi");
        UserData(target);
        // what releases before 1.1.0-beta.20 left that none ships any more
        Write(Path.Combine(target, @"dlls\tls\qopensslbackend.dll"), "openssl");
        Write(Path.Combine(target, @"plugins\installer_omod\RtfPipe.dll"), "omod");
        Write(Path.Combine(target, @"plugins\__pycache__\x.cpython-312.pyc"), "cache");
        Write(Path.Combine(Backups(target), "20200101-000000-000", "old.txt"), "an older update's backup");
        Dictionary<string, string> before = Snapshot(target);
        string installDate;
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target), true))
        {
            entry.SetValue("InstallDate", "20200101");
            installDate = "20200101";
        }
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey legacy = machine.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Uninstall\MO2ForkOptimizado-" + (string)Call("TargetKey", target)))
            legacy.SetValue("InstallLocation", target);

        Package(false, "2.0.0", Release2);
        object result = Execute(UpdateOf(target));
        string details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && (string)Get(result, "Message") == "Se actualizaron los archivos del programa." && Contains(details, "Copia de seguridad"), "updated: " + details);
        Expect(Release2.All(file => Text(Path.Combine(target, file)) == Content("2.0.0", file)), "the new release's files");
        Expect(!File.Exists(Path.Combine(target, @"plugins\old.dll")) && !File.Exists(Path.Combine(target, @"dlls\tls\qopensslbackend.dll")) &&
            !File.Exists(Path.Combine(target, @"plugins\plugin_python\libs\PyQt6\QtCore.pyi")) && !File.Exists(Path.Combine(target, @"plugins\installer_omod\RtfPipe.dll")) &&
            !File.Exists(Path.Combine(target, @"plugins\__pycache__\x.cpython-312.pyc")) && !Directory.Exists(Path.Combine(target, @"dlls\tls")),
            "what the earlier release had and this one doesn't ship goes, with its empty folders");
        Expect(Text(Path.Combine(target, @"plugins\changed.dll")) == "the user changed it" && Text(Path.Combine(target, @"plugins\mine.py")) == "the user's plugin" &&
            Text(Path.Combine(target, @"mods\A\a.esp")) == "mod" && Text(Path.Combine(target, "ModOrganizer.ini")) == "[Settings]\r\nlanguage=es\r\n" &&
            Text(Path.Combine(target, @"overwrite\x.ini")) == "generated" && File.Exists(Path.Combine(target, "portable.txt")),
            "the user's files and changes stay, the portable marker too");
        object state = Call("LoadState", target);
        string backup = (string)Get(state, "BackupDirectory");
        Expect((string)Get(state, "Status") == "Completed" && (string)Get(state, "Version") == "2.0.0" && (string)Get(state, "PreviousDisplayVersion") == "1.1.0-beta.18" &&
            (bool)Get(FileOf(state, "uibase.dll"), "OwnedByRevamped") && (bool)Get(FileOf(state, @"plugins\old.dll"), "RemovedByUpdate") &&
            PathsEqual((string)Get(state, "CreatedDirectory"), P("u", "beta18")) && (bool)Get(state, "TargetWasEmpty"),
            "the record: the new version, the earlier one, the files of Revamped's own, what the first installation found");
        Expect(Text(Path.Combine(backup, "uibase.dll")) == Content("1.1.0-beta.18", "uibase.dll") && Text(Path.Combine(backup, @"plugins\old.dll")) == Content("1.1.0-beta.18", @"plugins\old.dll") &&
            File.Exists(Path.Combine(backup, @"dlls\tls\qopensslbackend.dll")) && Directory.GetDirectories(Backups(target)).Length == 1, "a backup of what it replaced; older backups go");
        Expect(DisplayVersion(target) == "2.0.0" && !Registered2(@"Software\Microsoft\Windows\CurrentVersion\Uninstall\MO2ForkOptimizado-" + (string)Call("TargetKey", target)),
            "Windows shows the new version; the entry of the setup's earlier name goes");
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            Expect((string)entry.GetValue("InstallDate") == installDate, "the date of the first installation is kept");
        Expect(((List<string>)Get(state, "ShortcutPaths")).Count == 1 && ((List<string>)Get(state, "CreatedShortcutPaths")).Count == 0, "its shortcut is still its");
        Expect(Limited(target), "the folder is limited (an installation from before 1.1.0-beta.15 too)");
        Expect(vcCalls.Count == 2 && vcCalls[1], "Visual C++ checked");

        // restore: the earlier release comes back as it was
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && DisplayVersion(target) == "1.1.0-beta.18", "restored: " + Get(result, "Details"));
        Expect(Differs(before, Snapshot(target)) == "", "the folder is as it was before the update: " + Differs(before, Snapshot(target)));

        // updated twice (the second a repair with the same release): one backup, the last one
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "updated again");
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && Directory.GetDirectories(Backups(target)).Length == 1, "the same release again: done, one backup");
    }

    private static bool Registered2(string key)
    {
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(key))
            return entry != null;
    }

    private static void UpdateFailures()
    {
        string target = Earlier("fail", "1.1.0-beta.18");
        UserData(target);
        Write(Path.Combine(target, @"dlls\tls\qopensslbackend.dll"), "openssl");
        Dictionary<string, string> before = Snapshot(target);
        string record = Text(StateFile(target));
        Package(false, "2.0.0", Release2);

        // stopped half-way: everything back as it was, the record too
        FailAt("Instalando componentes (5 /");
        Exception error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Contains(error.Message, "se revirtieron"), "stopped: said: " + error);
        Expect(Differs(before, Snapshot(target)) == "", "the folder is as it was: " + Differs(before, Snapshot(target)));
        Expect(Text(StateFile(target)) == record && (!Directory.Exists(Backups(target)) || Directory.GetDirectories(Backups(target)).Length == 0),
            "its record is the earlier one, its backup went");
        Expect(DisplayVersion(target) == "1.1.0-beta.18", "Windows still shows the earlier version");

        // stopped at the very end
        atProgress = delegate (string message) { if (message.StartsWith("Instalación preparada", StringComparison.Ordinal)) throw new IOException("test: stopped at the end"); };
        error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Differs(before, Snapshot(target)) == "" && Text(StateFile(target)) == record, "stopped at the end: all of it back: " + Differs(before, Snapshot(target)));

        // a program file that can't be read: nothing changes
        atProgress = null;
        using (new FileStream(Path.Combine(target, "uibase.dll"), FileMode.Open, FileAccess.Read, FileShare.None))
            error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Differs(before, Snapshot(target)) == "" && Text(StateFile(target)) == record &&
            (!Directory.Exists(Backups(target)) || Directory.GetDirectories(Backups(target)).Length == 0), "a file that can't be read: refused, nothing changed: " + error);

        // the backup stops half-way: the half backup goes (or, held, stays and goes to the log)
        string[] extra = Enumerable.Range(0, 50).Select(i => @"resources\r" + i + ".txt").ToArray();
        string big = P("u", "bigbackup");
        Package(false, "1.1.0-beta.18", Release1.Concat(extra).ToArray());
        Expect((bool)Get(Execute(Fresh(big, "Portable")), "Success"), "an installation of many files");
        Dictionary<string, string> bigBefore = Snapshot(big);
        Package(false, "2.0.0", Release2.Concat(extra).ToArray());
        FailAt("Guardando copia previa (50)");
        error = ExecuteThrows(UpdateOf(big));
        Expect(error != null && Differs(bigBefore, Snapshot(big)) == "" && Directory.GetDirectories(Backups(big)).Length == 0, "the backup stopped: nothing changed, no half backup");
        FileStream inBackup = null;
        atProgress = delegate (string message)
        {
            if (!message.StartsWith("Guardando copia previa (50)", StringComparison.Ordinal)) return;
            inBackup = Lock(Directory.GetFiles(Directory.GetDirectories(Backups(big))[0], "*", SearchOption.AllDirectories)[0]);
            throw new IOException("test: stopped");
        };
        error = ExecuteThrows(UpdateOf(big));
        inBackup.Dispose();
        atProgress = null;
        Expect(error != null && Differs(bigBefore, Snapshot(big)) == "" && Directory.GetDirectories(Backups(big)).Length == 1, "a half backup in use stays (logged), nothing changed");
        Directory.Delete(Directory.GetDirectories(Backups(big))[0], true);
        Package(false, "2.0.0", Release2);

        // a file it can't put back: the record says so, and a new update waits for Restore
        FileStream held = null;
        atProgress = delegate (string message)
        {
            if (!message.StartsWith("Instalando componentes (5 /", StringComparison.Ordinal)) return;
            held = new FileStream(Path.Combine(target, "uibase.dll"), FileMode.Open, FileAccess.Read, FileShare.Read);
            throw new IOException("test: stopped");
        };
        error = ExecuteThrows(UpdateOf(target));
        held.Dispose();
        atProgress = null;
        Expect(error != null && Contains(error.Message, "Notas de recuperación") && Contains(error.Message, "uibase.dll"), "the file it couldn't put back is named: " + error);
        object state = Call("LoadState", target);
        Expect((string)Get(state, "Status") == "Failed" && (bool)Call("IsUnfinishedUpdate", state, target), "the record keeps the backup");
        Dictionary<string, string> mixed = Snapshot(target);
        error = ExecuteThrows(UpdateOf(target));
        Expect(error != null && Contains(error.Message, "no terminó") && Differs(mixed, Snapshot(target)) == "", "a new update is refused, nothing changes");
        object result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && Differs(before, Snapshot(target)) == "", "Restore brings the earlier release back: " + Differs(before, Snapshot(target)));
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, "uibase.dll")) == Content("2.0.0", "uibase.dll"), "then the update works");

        // the record can't be written back after the files were: the backup stays for Restore
        string lockrec = Earlier("lockrec", "1.1.0-beta.18");
        Dictionary<string, string> lockBefore = Snapshot(lockrec);
        Package(false, "2.0.0", Release2);
        FileStream recordHeld = null;
        atProgress = delegate (string message)
        {
            if (!message.StartsWith("Instalando componentes (5 /", StringComparison.Ordinal)) return;
            recordHeld = Lock(StateFile(lockrec));
            throw new IOException("test: stopped");
        };
        error = ExecuteThrows(UpdateOf(lockrec));
        recordHeld.Dispose();
        atProgress = null;
        object lockState = Call("LoadState", lockrec);
        Expect(error != null && Differs(lockBefore, Snapshot(lockrec)) == "" && (bool)Call("IsUnfinishedUpdate", lockState, lockrec),
            "the files went back; the record still names the backup, so nothing is lost");
        result = Call("ReverseInstall", Request(lockrec, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && Differs(lockBefore, Snapshot(lockrec)) == "", "and Restore settles it");
        Package(false, "2.0.0", Release2);

        // a power cut while updating: the disk as the cut left it (files, record, backup)
        string cut = Earlier("cut", "1.1.0-beta.18");
        Package(false, "2.0.0", Release2);
        string frozen = P("u", "frozen");
        string halfRecord = null, cutBackup = null;
        atProgress = delegate (string message)
        {
            if (!message.StartsWith("Instalando componentes (5 /", StringComparison.Ordinal)) return;
            halfRecord = Text(StateFile(cut));
            cutBackup = Directory.GetDirectories(Backups(cut))[0];
            CopyTree(cut, Path.Combine(frozen, "target"));
            CopyTree(cutBackup, Path.Combine(frozen, "backup"));
            throw new IOException("test: power cut");
        };
        Dictionary<string, string> cutBefore = Snapshot(cut);
        ExecuteThrows(UpdateOf(cut));
        atProgress = null;
        RemoveTree(cut);
        CopyTree(Path.Combine(frozen, "target"), cut);
        CopyTree(Path.Combine(frozen, "backup"), cutBackup);
        Write(StateFile(cut), halfRecord);
        Expect((string)Get(Call("LoadState", cut), "Status") == "Installing" && Differs(cutBefore, Snapshot(cut)) != "", "the cut left the record Installing and the folder half updated");
        error = ExecuteThrows(UpdateOf(cut));
        Expect(error != null && Contains(error.Message, "no terminó"), "after the cut a new update is refused");
        result = Call("ReverseInstall", Request(cut, "Restore", false, false, false), null);
        Dictionary<string, string> restored = Snapshot(cut);
        Expect((bool)Get(result, "Success") && Differs(cutBefore, restored) == "", "Restore brings back the release before the cut: " + Differs(cutBefore, restored) + " " + Get(result, "Details"));
    }

    // ---- 9b. program files changed after the installation: Python's caches, and a
    // build copied over the setup's by hand (an installation of a development setup)
    private static string Pyc(string target) { return Path.Combine(target, @"plugins\__pycache__\FNISTool.cpython-312.opt-2.pyc"); }

    private static object UninstallOf(string target, bool removeChanged)
    {
        object request = Req(target, "Uninstall");
        Set(request, "RemoveModifiedProgramFiles", removeChanged);
        return request;
    }

    private static string[] RemovedCopies()
    {
        string copies = Path.Combine(Local(), @"MO2 Revamped Installer\removed-files");
        return Directory.Exists(copies) ? Directory.GetFiles(copies, "*", SearchOption.AllDirectories) : new string[0];
    }

    private static void ChangedProgramFiles()
    {
        // an update of a release that shipped plugins\__pycache__ (removed as obsolete), then
        // MO2 started and Python wrote the cache again: the uninstall isn't stopped by it
        string target = Earlier("pycache", "1.1.0-beta.18");
        Write(Pyc(target), "the release's cache");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && !File.Exists(Pyc(target)), "updated: the old cache went");
        Write(Pyc(target), "Python wrote it again");
        object result = Execute(UninstallOf(target, false));
        string details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && !File.Exists(Pyc(target)) && (int)Get(result, "ModifiedProgramFiles") == 0 && Call("LoadState", target) == null,
            "Python's cache written again: uninstalled at the first try: " + details);

        // the same cache at a restore: the release's own copy comes back
        target = Earlier("pycache-restore", "1.1.0-beta.18");
        Write(Pyc(target), "the release's cache");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "updated again");
        Write(Pyc(target), "Python wrote it again");
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && Text(Pyc(target)) == "the release's cache", "restored with the release's cache: " + Get(result, "Details"));

        // a cache an update finds rewritten is removed (and backed up) like an unchanged one
        target = Earlier("pycache-stale", "1.1.0-beta.18");
        Package(false, "1.1.0-beta.18", Release1.Concat(new[] { @"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc" }).ToArray());
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "a release with a package's cache");
        Write(Path.Combine(target, @"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc"), "Python wrote it again");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success") && !File.Exists(Path.Combine(target, @"plugins\pkg\__pycache__\m.cpython-312.opt-2.pyc")),
            "the next release drops it: the rewritten cache goes too");

        // a development setup's installation whose program files were replaced by hand
        target = Earlier("dev", "1.1.0-dev.2");
        UserData(target);
        foreach (string file in new[] { "ModOrganizer.exe", "uibase.dll", @"plugins\shipped.dll" })
            Write(Path.Combine(target, file), "a development build of " + file);
        Write(Path.Combine(target, @"profiles\Default\saves\s.sl2"), "a save");
        result = Execute(UninstallOf(target, false));
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 4 && Contains(details, "modificado; se conservó") &&
            Contains(details, "Quitar también los archivos modificados") && Contains(details, "4 son archivos del programa") &&
            Text(Path.Combine(target, "ModOrganizer.exe")) == "a development build of ModOrganizer.exe",
            "changed program files are kept and counted, and the way out is named: " + details);
        Dictionary<string, string> kept = Snapshot(target);
        result = Execute(UninstallOf(target, false));
        Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 4 && Differs(kept, Snapshot(target)) == "", "the same again changes nothing");
        // the user asks for them too: they go (a copy kept), the data stays
        result = Execute(UninstallOf(target, true));
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 0 && Call("LoadState", target) == null &&
            !File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !File.Exists(Path.Combine(target, "uibase.dll")) &&
            !File.Exists(Path.Combine(target, @"plugins\shipped.dll")) && !File.Exists(Path.Combine(target, @"plugins\changed.dll")),
            "asked for: the changed program files go too: " + details);
        Expect(Text(Path.Combine(target, "ModOrganizer.ini")) == "[Settings]\r\nlanguage=es\r\n" && Text(Path.Combine(target, @"mods\A\a.esp")) == "mod" &&
            Text(Path.Combine(target, @"profiles\Default\modlist.txt")) == "+A" && Text(Path.Combine(target, @"profiles\Default\saves\s.sl2")) == "a save" &&
            Text(Path.Combine(target, @"plugins\mine.py")) == "the user's plugin" && Text(Path.Combine(target, @"overwrite\x.ini")) == "generated" &&
            File.Exists(Path.Combine(target, "portable.txt")), "settings, mods, profiles, saves, overwrite and files not in the record stay");
        string[] copies = RemovedCopies();
        Expect(copies.Length == 4 && copies.Any(copy => copy.EndsWith(@"\ModOrganizer.exe") && Text(copy) == "a development build of ModOrganizer.exe") &&
            Contains(details, "removed-files") && Contains(details, "Se quitaron también 4 archivos"), "a copy of each, and where it is: " + String.Join(", ", copies));
        Directory.Delete(Path.Combine(Local(), @"MO2 Revamped Installer\removed-files"), true);

        // the same installation updated with this setup first, then uninstalled
        target = Earlier("devupdate", "1.1.0-dev.2");
        UserData(target);
        Write(Path.Combine(target, "ModOrganizer.exe"), "a development build");
        Write(Path.Combine(target, @"plugins\old.dll"), "a development build of old.dll");
        Package(false, "2.0.0", Release2);
        result = Execute(UpdateOf(target));
        object state = Call("LoadState", target);
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, "ModOrganizer.exe")) == Content("2.0.0", "ModOrganizer.exe") &&
            Text(Path.Combine(target, @"plugins\old.dll")) == "a development build of old.dll" && FileOf(state, @"plugins\old.dll") != null &&
            !(bool)Get(FileOf(state, @"plugins\old.dll"), "RemovedByUpdate"), "updated: a changed file the release dropped stays, and its record still names it");
        result = Execute(UninstallOf(target, false));
        Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 2, "the uninstall keeps the two changed files: " + Get(result, "Details"));
        result = Execute(UninstallOf(target, true));
        Expect((bool)Get(result, "Success") && Call("LoadState", target) == null && !File.Exists(Path.Combine(target, @"plugins\old.dll")) &&
            !File.Exists(Path.Combine(target, "ModOrganizer.exe")) && Text(Path.Combine(target, @"mods\A\a.esp")) == "mod", "and goes when asked: " + Get(result, "Details"));
        Directory.Delete(Path.Combine(Local(), @"MO2 Revamped Installer\removed-files"), true);

        // a restore after such an update keeps the changed file, and an uninstall still names it
        target = Earlier("devrestore", "1.1.0-dev.2");
        Write(Path.Combine(target, @"plugins\old.dll"), "a development build of old.dll");
        Package(false, "2.0.0", Release2);
        Expect((bool)Get(Execute(UpdateOf(target)), "Success"), "updated");
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, @"plugins\old.dll")) == "a development build of old.dll", "restored, the changed file as it was: " + Get(result, "Details"));
        result = Execute(UninstallOf(target, false));
        Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 1 && File.Exists(Path.Combine(target, @"plugins\old.dll")),
            "after the restore the uninstall still keeps it: " + Get(result, "Details"));
        // one file: said in the singular, kept and removed
        details = (string)Get(result, "Details");
        Expect(Contains(details, "1 es un archivo del programa que cambió después de instalarse") && !Contains(details, "son archivos del programa"),
            "one changed file kept, in the singular: " + details);
        result = Execute(UninstallOf(target, true));
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && Contains(details, "Se quitó también 1 archivo del programa que había cambiado") && !Contains(details, "Se quitaron también"),
            "one changed file removed, in the singular: " + details);
        Directory.Delete(Path.Combine(Local(), @"MO2 Revamped Installer\removed-files"), true);

        // a long list: the window shows the first ones, the log has them all
        target = Earlier("many", "1.1.0-dev.2");
        object many = Call("LoadState", target);
        IList files = (IList)Get(many, "Files");
        for (int i = 0; i < 30; i++)
        {
            string path = @"resources\r" + i + ".txt";
            Write(Path.Combine(target, path), "changed");
            object entry = New("InstallFileState");
            Set(entry, "Path", path);
            Set(entry, "InstalledSha256", Hash64("installed"));
            files.Add(entry);
        }
        Call("SaveState", many);
        result = Execute(UninstallOf(target, false));
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && (int)Get(result, "ModifiedProgramFiles") == 30 && Contains(details, "y 20 más") && !Contains(details, @"r29.txt"),
            "thirty: ten named, the rest counted: " + details);
    }

    // ---- 10. installations from before this setup's record
    private static void OlderInstallations()
    {
        Package(false, "2.0.0", Release2);
        // no record (an earlier setup's was lost, or MO2 was copied by hand) with the marker
        string target = P("o", "norecord");
        foreach (string file in Release1) Write(Path.Combine(target, file), Content("1.1.0-beta.10", file));
        Write(Path.Combine(target, "ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(target, @"plugins\plugin_python\libs\PyQt6\QtWebEngineCore.pyd"), "pyd");
        Write(Path.Combine(target, @"plugins\plugin_python\libs\PyQt6\QtPdf.pyd"), "obsolete pyd");
        Dictionary<string, string> noRecord = Snapshot(target);
        FailAt("Instalando componentes (3 /");
        Exception stopped = ExecuteThrows(UpdateOf(target));
        atProgress = null;
        Expect(stopped != null && Call("LoadState", target) == null && Differs(noRecord, Snapshot(target)) == "", "stopped: as it was, and still without a record");
        object result = Execute(UpdateOf(target));
        object state = Call("LoadState", target);
        Expect((bool)Get(result, "Success") && (bool)Get(FileOf(state, "uibase.dll"), "OwnedByRevamped") && !(bool)Get(FileOf(state, @"plugins\new.dll"), "OwnedByRevamped") &&
            Get(state, "CreatedDirectory") == null && !(bool)Get(state, "TargetWasEmpty"), "no record: the program files there are Revamped's, nothing above the folder is its");
        Expect(File.Exists(Path.Combine(target, @"plugins\old.dll")) && Text(Path.Combine(target, "ModOrganizer.ini")) == "[Settings]\r\n",
            "a file only the lost record knew stays; the settings too");

        // 1.0.0: its INI and icon, no marker
        target = P("o", "v100");
        foreach (string file in new[] { "ModOrganizer.exe", "uibase.dll", "MO2-Revamped.ico" }) Write(Path.Combine(target, file), Content("1.0.0", file));
        Write(Path.Combine(target, "MO2-Revamped.ini"), "[Settings]\r\nlanguage=es\r\n");
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && File.Exists(Path.Combine(target, "MO2-Revamped.install")) && Text(Path.Combine(target, "MO2-Revamped.ini")) == "[Settings]\r\nlanguage=es\r\n",
            "1.0.0 is updated, its settings kept");

        // a record of the setup's earlier name, from before the fields of later releases
        target = P("o", "legacy");
        StringBuilder files = new StringBuilder();
        foreach (string file in Release1)
        {
            Write(Path.Combine(target, file), Content("1.1.0-beta.2", file));
            if (files.Length > 0) files.Append(',');
            files.Append("{\"Path\":\"").Append(file.Replace("\\", "\\\\")).Append("\",\"ExistedBefore\":false,\"InstalledSha256\":\"")
                .Append(Hash64(Content("1.1.0-beta.2", file))).Append("\",\"OriginalSha256\":null,\"IsPortableMarker\":false,\"IsUserData\":false}");
        }
        // a damaged entry: never followed out of the folder
        files.Append(",{\"Path\":\"..\\\\escape.dll\",\"ExistedBefore\":false,\"InstalledSha256\":\"AA\"}");
        Write(Path.Combine(target, "portable.txt"), "");
        Write(Path.Combine(target, @"mods\m.esp"), "mod");
        Write(Path.Combine(Local(), @"MO2 Fork Installer\state", (string)Call("TargetKey", target) + ".json"),
            "{\"TargetDirectory\":\"" + target.Replace("\\", "\\\\") + "\",\"BackupDirectory\":\"\",\"Status\":\"Completed\",\"Version\":\"1.1.0-beta.2\",\"Files\":[" + files + "],\"ShortcutPaths\":null}");
        result = Execute(UpdateOf(target));
        state = Call("LoadState", target);
        Expect((bool)Get(result, "Success") && !File.Exists(Path.Combine(target, @"plugins\old.dll")) && Text(Path.Combine(target, @"mods\m.esp")) == "mod" &&
            (bool)Get(FileOf(state, "uibase.dll"), "OwnedByRevamped") && Get(state, "CreatedDirectory") == null, "the old record's files are replaced or removed, the data stays");

        // not MO2 Revamped: refused
        target = P("o", "mo2");
        Write(Path.Combine(target, "ModOrganizer.exe"), "upstream");
        Expect(Contains(ExecuteThrows(UpdateOf(target)).Message, "solo se admite") && Snapshot(target).Count == 1, "another MO2: not updated, not changed");

        // a folder where a program file should be
        target = P("o", "folder");
        foreach (string file in Release1) Write(Path.Combine(target, file), Content("1.1.0-beta.18", file));
        Directory.CreateDirectory(Path.Combine(target, @"plugins\new.dll"));
        Expect(Contains(ExecuteThrows(UpdateOf(target)).Message, "una carpeta donde debería ir"), "a folder in a program file's place: refused");

        // MO2 of the folder open: refused; forced: closed only after the checks
        target = P("o", "open");
        foreach (string file in Release1) Write(Path.Combine(target, file), Content("1.1.0-beta.18", file));
        Process sleeper = Sleeper(target, 60000);
        // not known as this folder's MO2, holding its ModOrganizer.exe: named
        Exception held = ExecuteThrows(UpdateOf(target));
        Expect(held != null && Contains(held.Message, "están usando archivos") && !sleeper.HasExited, "another program holding a program file: named: " + held);
        processes["ModOrganizer"] = Running(sleeper);
        Expect(Contains(ExecuteThrows(UpdateOf(target)).Message, "Cierra Mod Organizer 2") && !sleeper.HasExited, "MO2 open: refused, left open");
        processes["eldenring"] = Running(sleeper);
        object forced = UpdateOf(target);
        Set(forced, "ForceCloseMo2", true);
        Expect(Contains(ExecuteThrows(forced).Message, "Elden Ring o Nightreign") && !sleeper.HasExited, "a game started from it: refused, MO2 left open");
        processes.Remove("eldenring");
        result = Execute(forced);
        Expect((bool)Get(result, "Success") && sleeper.WaitForExit(10000) && Text(Path.Combine(target, "ModOrganizer.exe")) == Content("2.0.0", "ModOrganizer.exe"),
            "forced: closed, then updated");
        processes.Clear();
    }

    // ---- 11. a new installation over the data an uninstall kept
    private static void Reinstall()
    {
        Package(false, "2.0.0", Release2);
        string target = P("k", "kept");
        Write(Path.Combine(target, "ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(target, @"mods\m\m.esp"), "mod");
        Write(Path.Combine(target, "portable.txt"), "");
        Dictionary<string, string> data = Snapshot(target);
        object request = Fresh(target, "Portable");
        Expect(Contains(ExecuteThrows(request).Message, "dejó de estar vacía"), "without the window's choice: refused");
        Set(request, "ReinstallOverKeptData", true);

        FailAt("Instalando componentes (3 /");
        Exception error = ExecuteThrows(request);
        Expect(error != null && Differs(data, Snapshot(target)) == "" && Call("LoadState", target) == null, "stopped: the kept data as it was, its marker too: " + Differs(data, Snapshot(target)));
        atProgress = null;
        object result = Execute(request);
        object state = Call("LoadState", target);
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, @"mods\m\m.esp")) == "mod" && (bool)Get(FileOf(state, "portable.txt"), "ExistedBefore") &&
            !(bool)Get(state, "TargetWasEmpty"), "installed over the kept data, which stays the user's");

        // a program file there already: refused, nothing changes
        string other = P("k", "with-program");
        Write(Path.Combine(other, "ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(other, "uibase.dll"), "a leftover");
        request = Fresh(other, "Portable");
        Set(request, "ReinstallOverKeptData", true);
        Dictionary<string, string> leftover = Snapshot(other);
        Expect(Contains(ExecuteThrows(request).Message, "contiene archivos del programa") && Differs(leftover, Snapshot(other)) == "", "a program file there: refused, nothing changed");
        // a migration never goes over kept data
        request = Migration(P("k", "nothing"), false);
        Set(request, "SourceInstallDirectory", P("k", "src"));
        Set(request, "TargetDirectory", other);
        Set(request, "ReinstallOverKeptData", true);
        Expect(Contains(ExecuteThrows(request).Message, "dejó de estar vacía"), "a migration into kept data: refused");
    }

    // ---- 12. what the result says
    private static void Results()
    {
        Package(false, "2.0.0", Release2);
        // Windows' entry, the shortcuts, Visual C++, the other account: warnings, MO2 installed
        string target = P("w", "warn");
        object request = Fresh(target, "Standard");
        Set(request, "StartMenuShortcut", true);
        Set(request, "DesktopShortcut", true);
        Set(request, "LaunchWhenDone", true);
        Set(request, "RegisterNxmHandler", true);
        Write(P("w", "not-a-folder"), "x");
        Write(P("w", "desk-file"), "x");
        folderOverride[Environment.SpecialFolder.StartMenu] = P("w", "not-a-folder");
        folderOverride[Environment.SpecialFolder.DesktopDirectory] = P("w", "desk-file");
        registryThrows = true;
        vcAnswer = "Falta Visual C++ (test).";
        sessionUser = "someone-else";
        object result = Execute(request);
        registryThrows = false;
        folderOverride.Clear();
        string details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && (bool)Get(result, "HasWarnings") && (string)Get(result, "Message") == "La instalación terminó, pero no se pudo crear la entrada de desinstalación.",
            "installed, with warnings: " + details);
        Expect(!Contains(details, "restaurar esta operación"), "a fresh install has no previous version to restore");
        Expect(Contains(details, "Acceso en menú Inicio, Acceso en escritorio") && Contains(details, "Falta Visual C++") && Contains(details, "someone-else") &&
            Contains(details, "No se pudieron asociar") && Get(result, "LaunchPath") == null, "each one said; MO2 isn't started without Visual C++: " + details);
        Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        sessionUser = null;

        vcAnswer = "Falta Visual C++ (test).";
        target = P("w", "vc");
        result = Execute(Fresh(target, "Portable"));
        Expect((string)Get(result, "Message") == "La instalación terminó, pero falta Microsoft Visual C++.", "Visual C++ missing");
        vcAnswer = null;
        target = P("w", "shortcut");
        request = Fresh(target, "Portable");
        Set(request, "DesktopShortcut", true);
        folderOverride[Environment.SpecialFolder.DesktopDirectory] = P("w", "not-a-folder");
        result = Execute(request);
        folderOverride.Clear();
        Expect((string)Get(result, "Message") == "La instalación terminó, pero sin acceso directo.", "no shortcut");
        vcRestart = true;
        target = P("w", "restart");
        request = Fresh(target, "Portable");
        Set(request, "LaunchWhenDone", true);
        result = Execute(request);
        Expect((bool)Get(result, "HasWarnings") && Contains((string)Get(result, "Details"), "reiniciar"), "Windows asks for a restart");
        Expect(Get(result, "LaunchPath") == null && !(bool)Get(result, "MissingVcRuntime"), "defer launch until the requested restart");
        vcAnswer = "Falta Visual C++ (test).";
        request = Fresh(P("w", "restart-and-missing"), "Portable");
        Set(request, "LaunchWhenDone", true);
        result = Execute(request);
        details = (string)Get(result, "Details");
        Expect(Contains(details, "reiniciar") && Contains(details, "Falta Visual C++") &&
            (bool)Get(result, "MissingVcRuntime") && Get(result, "LaunchPath") == null,
            "report both a restart and an incomplete prerequisite");
        vcAnswer = null;
        vcRestart = false;

        // Nexus links of another program
        string other = Write(P("w", "vortex", "nxmhandler.exe"), "another program");
        SetNxm(other);
        target = P("w", "nxm1");
        request = Fresh(target, "Portable");
        Set(request, "RegisterNxmHandler", true);
        result = Execute(request);
        Expect(NxmCommand() == "\"" + other + "\" \"%1\"" && Contains((string)Get(result, "Details"), "siguen abriéndose con"), "another program's handler stays unless chosen");
        target = P("w", "nxm2");
        request = Fresh(target, "Portable");
        Set(request, "RegisterNxmHandler", true);
        Set(request, "NxmHandlerToReplace", other);
        result = Execute(request);
        Expect(NxmCommand() == "\"" + Path.Combine(target, "nxmhandler.exe") + "\" \"%1\"" && !(bool)Get(result, "HasWarnings"), "chosen: replaced");
        // the uninstall gives the links back to the program they opened with before, while it is there
        result = Execute(UninstallOf(target, false));
        Expect((bool)Get(result, "Success") && NxmCommand() == "\"" + other + "\" \"%1\"", "uninstalled: the earlier handler is back: " + NxmCommand());
        target = P("w", "nxm2b");
        request = Fresh(target, "Portable");
        Set(request, "RegisterNxmHandler", true);
        Set(request, "NxmHandlerToReplace", other);
        Execute(request);
        File.Delete(other);
        result = Execute(UninstallOf(target, false));
        Expect((bool)Get(result, "Success") && NxmCommand() == null, "the earlier handler is gone too: the association goes: " + NxmCommand());
        SetNxm(P("w", "gone", "nxmhandler.exe"));
        Package(false, "2.0.0", "MO2-Revamped.install", "ModOrganizer.exe");
        target = P("w", "nxm3");
        request = Fresh(target, "Portable");
        Set(request, "RegisterNxmHandler", true);
        result = Execute(request);
        Expect(Contains((string)Get(result, "Details"), "No se pudieron asociar") && Contains((string)Get(result, "Details"), "nxmhandler.exe"), "no nxmhandler.exe in the package: said");
    }

    // ---- 13. Wine and Proton: Microsoft's Visual C++ DLLs beside MO2
    private static void Wine()
    {
        SetWine(true);
        string[] files = Release2.Concat(new[] { @"vcruntime-wine\msvcp140.dll", @"vcruntime-wine\vcruntime140.dll", @"vcruntime-wine\readme.txt" }).ToArray();
        Package(false, "2.0.0", files);
        string target = P("x", "wine");
        object result = Execute(Fresh(target, "Portable"));
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, "msvcp140.dll")) == Content("2.0.0", @"vcruntime-wine\msvcp140.dll") &&
            Text(Path.Combine(target, @"dlls\vcruntime140.dll")) == Content("2.0.0", @"vcruntime-wine\vcruntime140.dll") && !File.Exists(Path.Combine(target, "readme.txt")),
            "the DLLs beside MO2 and in dlls\\");
        Package(false, "2.0.1", files);
        result = Execute(UpdateOf(target));
        Expect((bool)Get(result, "Success") && Text(Path.Combine(target, @"dlls\msvcp140.dll")) == Content("2.0.1", @"vcruntime-wine\msvcp140.dll"),
            "the setup's own copies are updated");
        // a folder without a record: a DLL of that name there is the user's
        string own = P("x", "own");
        foreach (string file in Release2) Write(Path.Combine(own, file), Content("2.0.0", file));
        Write(Path.Combine(own, @"dlls\msvcp140.dll"), "the user's own");
        result = Execute(UpdateOf(own));
        Expect((bool)Get(result, "Success") && Text(Path.Combine(own, @"dlls\msvcp140.dll")) == "the user's own" &&
            Text(Path.Combine(own, "msvcp140.dll")) == Content("2.0.1", @"vcruntime-wine\msvcp140.dll"), "a DLL the user put there is left alone, the others go in");
        SetWine(false);
    }

    // ---- 14. one setup at a time per folder
    private static void ExecuteGroup()
    {
        Package(false, "2.0.0", Release2);
        string target = P("e", "busy");
        string name = "Global\\MO2RevampedSetup-" + (string)Call("TargetKey", Path.GetFullPath(target));
        using (ManualResetEvent taken = new ManualResetEvent(false))
        using (ManualResetEvent done = new ManualResetEvent(false))
        {
            Thread other = new Thread(delegate ()
            {
                using (Mutex gate = new Mutex(false, name))
                {
                    gate.WaitOne();
                    taken.Set();
                    done.WaitOne();
                    gate.ReleaseMutex();
                }
            });
            other.Start();
            taken.WaitOne();
            Exception error = ExecuteThrows(Fresh(target, "Portable"));
            done.Set();
            other.Join();
            Expect(error != null && Contains(error.Message, "Otro instalador") && !Directory.Exists(target), "another setup on the folder: refused, nothing made");
        }
        // one that ended without letting go (killed): the next takes over
        Thread abandoned = new Thread(delegate () { new Mutex(false, name).WaitOne(); });
        abandoned.Start();
        abandoned.Join();
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "a setup that died holding the folder doesn't block it");
    }
}

internal static class RequestModes
{
    // the same request in another mode
    public static object SetMode(this object request, string mode)
    {
        FieldInfo field = request.GetType().GetField("Mode");
        field.SetValue(request, Enum.Parse(field.FieldType, mode));
        return request;
    }
}
