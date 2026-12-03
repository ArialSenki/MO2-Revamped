// MO2 Revamped: the installer engine's edges that the other groups don't reach (not shipped),
// part of install_test: what Windows says about the account, programs that can't be listed
// or closed, shortcut names that run out, obsolete shortcuts that can't be removed, and
// AppData that isn't one. Real programs are this test's own copies and Windows' protected
// ones (csrss), whose modules Windows won't list: read, never changed.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading;
using Microsoft.Win32;

internal static partial class UninstallTest
{
    private static Process Protected()
    {
        return Process.GetProcessesByName("csrss").First();
    }

    private static Process SleepingProgram(string exe, int milliseconds)
    {
        Process first = Sleeper(P("edge", "job"), 1);  // makes the job that ends them with this test
        Directory.CreateDirectory(Path.GetDirectoryName(exe));
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, exe, true);
        Process child = Process.Start(new ProcessStartInfo(exe, "--sleep " + milliseconds) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Path.GetDirectoryName(exe) });
        AssignProcessToJobObject(job, child.Handle);
        children.Add(child);
        for (int attempt = 0; attempt < 100; attempt++)
        {
            try { using (Process look = Process.GetProcessById(child.Id)) if (look.MainModule.FileName.Length > 0) break; }
            catch { }
            Thread.Sleep(100);
        }
        return child;
    }

    private static void BkEngineEdges()
    {
        // AppData that is a drive's root
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = @"C:\";
        Exception error = Throws("RevampedAppDataDirectory");
        Expect(error == null, "AppData at a drive's root is fine");
        folderOverride.Remove(Environment.SpecialFolder.LocalApplicationData);

        // a record that lists nothing, or can't be read
        string retry = P("edge", "retry");
        Directory.CreateDirectory(retry);
        Write(StateFile(retry), "{\"Status\":\"Failed\",\"Files\":null}");
        Expect(!(bool)Call("UsesRevampedGlobalData", retry), "a record without a list of files: not a standard installation, not thrown");
        string locked = P("edge", "locked");
        Directory.CreateDirectory(locked);
        Write(StateFile(locked), "{\"Status\":\"Failed\",\"Files\":[]}");
        using (new FileStream(StateFile(locked), FileMode.Open, FileAccess.Read, FileShare.None))
            Expect(!(bool)Call("HasRetryableRecord", locked), "a record Windows won't open: not repeatable");

        // programs holding files: a folder that can't be listed, or isn't there
        string program = P("edge", "program");
        Write(Path.Combine(program, "ModOrganizer.exe"), "x");
        Write(Path.Combine(program, @"plugins\a.dll"), "x");
        Deny(Path.Combine(program, "plugins"));
        Expect(((List<string>)Call("ProgramsUsingInstallation", program)).Count == 0, "a plugins folder that can't be listed: nobody named");
        Allow(Path.Combine(program, "plugins"));
        Expect(((List<string>)Call("ProgramsUsingInstallation", P("edge", "nothing"))).Count == 0, "a folder that isn't there: nobody named");

        // shortcut names: every one taken by shortcuts to other copies
        string names = P("edge", "names"), targetDir = P("edge", "inst1"), targetExe = Path.Combine(targetDir, "ModOrganizer.exe");
        string otherExe = Path.Combine(P("edge", "inst2"), "ModOrganizer.exe");
        string preferred = Path.Combine(names, "MO2 Revamped.lnk");
        Shortcut(preferred, otherExe);
        string key = ((string)Call("HashBytes", Encoding.UTF8.GetBytes(Path.GetFullPath(targetDir).TrimEnd('\\').ToLowerInvariant()))).Substring(0, 8);
        File.Copy(preferred, Path.Combine(names, "MO2 Revamped - " + key + ".lnk"));
        for (int suffix = 2; suffix < 1000; suffix++) File.Copy(preferred, Path.Combine(names, "MO2 Revamped - " + key + " (" + suffix + ").lnk"));
        error = Throws("ResolveShortcutPath", names, "MO2 Revamped", targetDir, targetExe);
        Expect(error is IOException && Contains(error.Message, "nombre libre"), "no free name for a shortcut: said");
        string free = Path.Combine(names, "MO2 Revamped - " + key + " (500).lnk");
        File.Delete(free);
        Expect((string)Call("ResolveShortcutPath", names, "MO2 Revamped", targetDir, targetExe) == free, "the first free name");
        Shortcut(free, targetExe);
        Expect((string)Call("ResolveShortcutPath", names, "MO2 Revamped", targetDir, targetExe) == Path.Combine(names, "MO2 Revamped - " + key + " (2).lnk") == false, "(a shortcut to this copy is taken again where it is)");

        // obsolete shortcuts: only this folder's, only a name Setup gave them
        string install = P("edge", "Inst");
        string exe = Path.Combine(install, "ModOrganizer.exe");
        string desktop = FolderFor(Environment.SpecialFolder.DesktopDirectory);
        string startMenu = Path.Combine(FolderFor(Environment.SpecialFolder.StartMenu), "Programs", "MO2 Revamped");
        string elsewhere = P("edge", "else", "ModOrganizer.exe");
        string[] gone = { Path.Combine(desktop, "MO2 Revamped - Inst - abcd1234.lnk"), Path.Combine(startMenu, "MO2 Inst - 55556666.lnk"), Path.Combine(startMenu, "MO2 - Inst - 77778888.lnk"),
            Path.Combine(desktop, "MO2 Revamped - Inst.lnk") };
        string[] kept = { Path.Combine(desktop, "MO2 Revamped - Inst - abcd123.lnk"), Path.Combine(desktop, "MO2 Revamped - Inst - abcdefgz.lnk"), Path.Combine(desktop, "MO2 Revamped - Inst - 00000000.lnk"),
            Path.Combine(desktop, "MO2 Revamped - Inst - 11112222.lnk"), Path.Combine(desktop, "MO2 Revamped - Other - 12345678.lnk"), Path.Combine(startMenu, "MO2 - Inst.lnk") };
        foreach (string link in gone) Shortcut(link, exe);
        foreach (string link in kept) Shortcut(link, link.EndsWith("00000000.lnk") || link.EndsWith("MO2 - Inst.lnk") ? elsewhere : exe);
        string heldHashed = Path.Combine(desktop, "MO2 Revamped - Inst - 33334444.lnk"), heldLegacy = Path.Combine(startMenu, "MO2 Inst.lnk");
        Shortcut(heldHashed, exe);
        Shortcut(heldLegacy, exe);
        object request = New("SetupRequest");
        Set(request, "TargetDirectory", install);
        Set(request, "StartMenuShortcut", true);
        Set(request, "DesktopShortcut", true);
        List<string> active = new List<string> { Path.Combine(desktop, "MO2 Revamped - Inst - 11112222.lnk") };
        using (Lock(heldHashed))
        using (Lock(heldLegacy))
            Call("RemoveObsoleteHashedShortcuts", request, exe, active);
        Expect(gone.All(link => !File.Exists(link)), "the obsolete shortcuts of this folder are removed");
        Expect(kept.All(File.Exists) && File.Exists(heldHashed) && File.Exists(heldLegacy), "the others stay, and so do the ones Windows won't let go");
        Deny(startMenu);
        Call("RemoveObsoleteHashedShortcuts", request, exe, active);
        Allow(startMenu);
        Expect(!File.Exists(heldHashed), "a start-menu folder that can't be listed is skipped, the desktop's is still tidied");
        // the shortcuts' own tidy-up failing is said, not thrown: its third look at the Start menu fails
        folderThrowAt = 3;
        folderCalls = 0;
        object state = New("InstallState");
        Set(request, "TargetDirectory", install);
        List<string> failedLinks = (List<string>)Call("CreateShortcuts", request, state);
        folderThrowAt = 0;
        Expect(failedLinks.Count == 0, "shortcuts made, the tidy-up that failed afterwards not counted");

        // the account Windows says is at the screen
        sessionThrows = true;
        Expect((string)Call("SessionUserName") == "" && !(bool)Call("RunsAsAnotherAccount"), "no answer from Windows about the account: none, and not another one");
        sessionThrows = false;
        Expect((string)Call("WindowsSessionText", 99) == null, "a kind of text Windows doesn't know: none");
        Expect(((string)Call("WindowsSessionText", 5) ?? "").Length > 0 && ((string)Call("WindowsSessionText", 7) ?? "x") != null, "Windows' own answer about this session's user");

        // the global data of a standard installation: what stops it being removed
        Package(false, "2.0.0", Release2);
        string first = P("edge", "std1");
        Expect((bool)Get(Execute(Fresh(first, "Standard")), "Success"), "a standard installation");
        Directory.CreateDirectory(P("sys", "LocalApplicationData", "MO2 Revamped"));
        object removeData = Request(first, "Uninstall", false, true, false);
        sessionUser = "someone else";
        error = Throws("EnsureRevampedGlobalDataNotInUse", removeData, first);
        Expect(error is InvalidOperationException && Contains(error.Message, "otra cuenta de administrador"), "another administrator's account: the data of this one is not removed");
        sessionUser = null;
        processes["ModOrganizer"] = () => new Process[] { Protected() };
        error = Throws("EnsureRevampedGlobalDataNotInUse", removeData, first);
        Expect(error is InvalidOperationException && Contains(error.Message, "Cierra todas las instancias"), "a MO2 Windows won't describe counts as open");
        processes.Clear();
        Expect(Throws("EnsureRevampedGlobalDataNotInUse", removeData, first) == null, "nothing open: the data may go");
        string portableMo2 = P("edge", "portable mo2");
        Write(Path.Combine(portableMo2, "portable.txt"), "");
        Process portableRunning = Sleeper(portableMo2, 20000);
        processes["ModOrganizer"] = Running(portableRunning);
        Expect(!(bool)Call("IsAnyRevampedGlobalMo2Running"), "a portable MO2 doesn't use the global data");
        portableRunning.Kill();
        processes.Clear();
        string second = P("edge", "std2");
        Expect((bool)Get(Execute(Fresh(second, "Standard")), "Success"), "another standard installation");
        error = Throws("EnsureRevampedGlobalDataNotInUse", removeData, first);
        Expect(error is InvalidOperationException && Contains(error.Message, second), "another standard installation uses the same data: named");

        // programs of the folder: a game Windows won't describe, MO2s that aren't this one's
        string mo2Folder = P("edge", "mo2");
        Process mo2 = Sleeper(mo2Folder, 60000);
        Process notMine = Sleeper(P("edge", "not mine"), 60000);
        processes["ModOrganizer"] = () => new Process[] { Protected(), notMine.HasExited ? Protected() : Process.GetProcessById(notMine.Id), Process.GetProcessById(mo2.Id) };
        processes["eldenring"] = () => new Process[] { Protected() };
        error = Throws("EnsureMo2Closed", mo2Folder, false, null);
        Expect(error is InvalidOperationException && Contains(error.Message, "Elden Ring"), "a game Windows won't describe, with this MO2 open: counts as its own");
        processes["eldenring"] = () => new Process[] { Process.GetCurrentProcess() };
        Write(Path.Combine(mo2Folder, "ModOrganizer.exe.keep"), "x");
        error = Throws("EnsureMo2Closed", mo2Folder, false, null);
        Expect(error is InvalidOperationException && Contains(error.Message, "MO2 sigue abierto"), "a game that loaded nothing of this folder doesn't count");
        processes.Remove("eldenring");
        Expect((bool)Call("IsAnyRevampedGlobalMo2Running"), "a MO2 Windows won't describe counts as an open instance");
        // closed by force, and what still holds its files after it
        Write(Path.Combine(mo2Folder, "helper.exe"), "x");
        Process helper = SleepingProgram(Path.Combine(mo2Folder, "usvfs_proxy_x64.exe"), 20000);
        processes["ModOrganizer"] = Running(mo2);
        error = Throws("EnsureInstallationFree", mo2Folder, true, null);
        Expect(error is InvalidOperationException && Contains(error.Message, "Estos programas están usando"), "MO2 closed by force, a program of the folder still running: named after waiting");
        Expect(mo2.HasExited, "MO2 of this folder was closed");
        // a program that isn't a Windows service, with no MO2 just closed: named at once
        Stopwatch waited = Stopwatch.StartNew();
        error = Throws("EnsureInstallationFree", mo2Folder, false, null);
        Expect(error is InvalidOperationException && Contains(error.Message, "Estos programas están usando") && waited.Elapsed.TotalSeconds < 15 &&
            !(bool)engine.GetField("onlyServicesHold", BindingFlags.NonPublic | BindingFlags.Static).GetValue(null),
            "a program that isn't a service holds a file: no half minute of waiting");
        // services alone are waited for up to half a minute (no test can make a service hold a file)
        Expect((bool)Call("WaitsForHolders", false, true, 0) && (bool)Call("WaitsForHolders", false, true, 59) && !(bool)Call("WaitsForHolders", false, true, 60),
            "only services hold the files: up to 60 looks");
        Expect(!(bool)Call("WaitsForHolders", false, false, 0) && (bool)Call("WaitsForHolders", true, false, 5) && !(bool)Call("WaitsForHolders", true, false, 6) &&
            (bool)Call("WaitsForHolders", true, true, 6), "another program: only after closing MO2, 6 looks");
        helper.Kill();
        notMine.Kill();
    }
}
