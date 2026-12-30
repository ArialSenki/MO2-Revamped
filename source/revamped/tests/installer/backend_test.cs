// MO2 Revamped: the installer's program-level parts (not shipped): its command line
// (--inspect, --backend, --translations, ...), the silent runs (/S ...), the Qt window's
// start, the work and log folders, the shortcuts' COM calls, the desktop-shell launcher,
// Wine's detection, the Visual C++ runtime (no network: a server on this PC's loopback
// and a fake of Microsoft's installer) and the texts of every language.
//
// Built with uninstall_test.cs and install_test.cs (INSTALL_TEST), on the same seams and the
// same guard. What the setup starts (StartProcess), the desktop shell (ShellExecute) and
// Microsoft's installer (RunInstaller) are answered here: a started program is this test's
// own copy that only waits and exits, never the real one. %TEMP% is the test's own folder.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

internal static partial class UninstallTest
{
    private static readonly List<ProcessStartInfo> started = new List<ProcessStartInfo>();
    private static readonly HashSet<int> startNull = new HashSet<int>();
    private static int startExit, fakeCount;
    private static bool startThrows;
    private static readonly List<string> shelled = new List<string>();
    private static bool shellResult = true;
    private static Exception shellError;
    private static string hostPathValue;

    private static Type SetupType(string name) { return setup.GetType("Mo2RevampedSetup." + name, true); }
    private static FieldInfo StaticField(Type type, string name) { return type.GetField(name, BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static); }

    private static object CallOn(Type type, string name, params object[] args)
    {
        foreach (MethodInfo method in type.GetMethods(BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static))
        {
            if (method.Name != name || method.GetParameters().Length != args.Length) continue;
            try { return method.Invoke(null, args); }
            catch (TargetInvocationException error) { throw error.InnerException; }
        }
        throw new MissingMethodException(name);
    }

    private static Exception ThrowsOn(Type type, string name, params object[] args)
    {
        try { CallOn(type, name, args); }
        catch (Exception error) { return error; }
        return null;
    }

    private static object Prop(Type type, string name) { return type.GetProperty(name, BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static).GetValue(null, null); }

    // a command-line method of the setup: the arguments are one string[]
    private static bool Cmd(string method, params string[] args) { return (bool)CallOn(SetupType("InstallerBackend"), method, new object[] { args }); }

    private static Dictionary<string, object> Json(string path)
    {
        return new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(File.ReadAllText(path));
    }

    // ---- what the setup starts: this test's own copy, waiting and exiting as told
    private static Process FakeChild(int exitCode)
    {
        string exe = P("fake", "c" + (++fakeCount) + ".exe");
        Directory.CreateDirectory(P("fake"));
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, exe, true);
        Process child = Process.Start(new ProcessStartInfo(exe, "--sleep 0 " + exitCode) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = P("fake") });
        children.Add(child);
        return child;
    }

    private static Process StartFake(ProcessStartInfo info)
    {
        started.Add(info);
        if (startThrows) throw new InvalidOperationException("test: no process");
        if (startNull.Contains(started.Count)) return null;
        return FakeChild(startExit);
    }

    private static bool ShellFake(string path, string directory, out Exception error)
    {
        shelled.Add(path + "|" + directory);
        error = shellError;
        return shellResult;
    }

    private static string SetupPath() { return hostPathValue ?? Process.GetCurrentProcess().MainModule.FileName; }

    private static void BkReset()
    {
        started.Clear();
        startNull.Clear();
        startExit = 0;
        startThrows = false;
        shelled.Clear();
        shellResult = true;
        shellError = null;
        hostPathValue = null;
        Environment.ExitCode = 0;
    }

    private static void BkRun(string name, Action group)
    {
        BkReset();
        started.Clear();
        Run(name, group);
        SetupType("InstallerText").GetMethod("SetLanguage").Invoke(null, new object[] { "es" });
    }

    private static void BackendGroups()
    {
        Type backend = SetupType("InstallerBackend"), launcher = SetupType("UnelevatedLauncher"), vc = SetupType("VcRuntime");
        List<KeyValuePair<FieldInfo, object>> saved = new List<KeyValuePair<FieldInfo, object>>();
        Action<FieldInfo, object> swap = delegate (FieldInfo field, object value) { saved.Add(new KeyValuePair<FieldInfo, object>(field, field.GetValue(null))); field.SetValue(null, value); };
        string oldTmp = Environment.GetEnvironmentVariable("TMP"), oldTemp = Environment.GetEnvironmentVariable("TEMP"), oldDirectory = Environment.CurrentDirectory;
        System.Globalization.CultureInfo oldCulture = Thread.CurrentThread.CurrentUICulture;
        try
        {
            Directory.CreateDirectory(P("tmp"));
            Environment.SetEnvironmentVariable("TMP", P("tmp"));
            Environment.SetEnvironmentVariable("TEMP", P("tmp"));
            swap(StaticField(backend, "StartProcess"), new Func<ProcessStartInfo, Process>(StartFake));
            swap(StaticField(backend, "HostPath"), new Func<string>(SetupPath));
            swap(StaticField(launcher, "ShellExecute"), Delegate.CreateDelegate(launcher.GetNestedType("ShellExecuteCall", BindingFlags.NonPublic),
                typeof(UninstallTest).GetMethod("ShellFake", BindingFlags.NonPublic | BindingFlags.Static)));
            swap(StaticField(vc, "InstallTimeoutMs"), 600000);
            swap(StaticField(vc, "RetryDelayMs"), 1);
            BkReset();
            BkRun("languages", BkLanguages);
            BkRun("diagnostics", BkDiagnostics);
            BkRun("work folders", BkWorkFolders);
            BkRun("arguments", BkArguments);
            BkRun("cleanup helper", BkCleanup);
            BkRun("shell launcher", BkLauncher);
            Run("shortcuts COM", BkShortcuts);
            BkRun("wine host", BkWine);
            BkRun("command line", BkCommandLine);
            BkRun("migration preview", BkMigrationPreview);
            BkRun("backend request", BkReadBackendRequest);
            BkRun("shortcut staging", BkShortcutStaging);
            BkRun("backend", BkBackend);
            BkRun("silent", BkSilent);
            BkRun("protected staging", BkProtectedStaging);
            BkRun("qt window", BkQt);
            BkRun("protected uninstaller", BkProtectedUninstaller);
            BkRun("visual c++", BkVcRuntime);
            BkRun("engine edges", BkEngineEdges);
        }
        finally
        {
            for (int i = saved.Count - 1; i >= 0; i--) saved[i].Key.SetValue(null, saved[i].Value);
            Environment.SetEnvironmentVariable("TMP", oldTmp);
            Environment.SetEnvironmentVariable("TEMP", oldTemp);
            Environment.CurrentDirectory = oldDirectory;
            Thread.CurrentThread.CurrentUICulture = oldCulture;
            BkReset();
            SetupType("SetupDiagnostics").GetField("CurrentLog", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, null);
            SetupType("InstallerText").GetMethod("SetLanguage").Invoke(null, new object[] { "es" });
        }
    }

    // ---- the texts: every language has every text, with the same {n} slots
    private static void BkLanguages()
    {
        Type text = SetupType("InstallerText");
        string[] codes = (string[])Prop(text, "LanguageCodes"), names = (string[])Prop(text, "LanguageNames");
        Expect(codes.Length == 18 && names.Length == codes.Length && codes.Distinct().Count() == codes.Length, "eighteen languages, each with a name");
        Regex slot = new Regex(@"\{\d+(?:[:,][^}]*)?\}");
        Func<string, string> slots = value => String.Join(",", slot.Matches(value).Cast<Match>().Select(m => m.Value).OrderBy(x => x, StringComparer.Ordinal).ToArray());
        Dictionary<string, string> spanish = (Dictionary<string, string>)CallOn(text, "ExportTranslations", "es");
        Expect(spanish.Count > 100, "the table has its texts: " + spanish.Count);
        Dictionary<string, string> inEnglish = (Dictionary<string, string>)CallOn(text, "ExportTranslations", "en");
        foreach (string code in codes)
        {
            Dictionary<string, string> table = (Dictionary<string, string>)CallOn(text, "ExportTranslations", code);
            Expect(table.Count == spanish.Count, code + ": the same texts as Spanish");
            int empty = 0, slotsDiffer = 0, lines = 0, openBraces = 0;
            foreach (KeyValuePair<string, string> entry in table)
            {
                if (String.IsNullOrWhiteSpace(entry.Value)) { empty++; continue; }
                if (slots(entry.Key) != slots(entry.Value)) { slotsDiffer++; log.WriteLine("  slots " + code + ": " + entry.Key + " => " + entry.Value); }
                if (entry.Key.Split('\n').Length != entry.Value.Split('\n').Length) { lines++; log.WriteLine("  lines " + code + ": " + entry.Key + " => " + entry.Value); }
                if (entry.Value.Count(c => c == '{') != entry.Value.Count(c => c == '}')) openBraces++;
            }
            int english = 0;
            if (code != "en" && code != "es")
                english = table.Count(entry => entry.Value == inEnglish[entry.Key] && entry.Value != entry.Key && entry.Value.Length > 40);
            Expect(english == 0, code + ": no long text left in English (" + english + ")");
            Expect(empty == 0, code + ": no text left empty (" + empty + ")");
            Expect(slotsDiffer == 0, code + ": the same {n} slots as Spanish (" + slotsDiffer + ")");
            Expect(lines == 0, code + ": the same number of lines as Spanish (" + lines + ")");
            Expect(openBraces == 0, code + ": braces balanced (" + openBraces + ")");
            Expect((string)CallOn(text, "T", "Desinstalar MO2 Revamped") == table["Desinstalar MO2 Revamped"], code + ": T answers from the table");
        }
        Expect((string)CallOn(text, "T", "a text nobody translated") == "a text nobody translated", "an unknown text comes back as it is");
        Expect(Prop(text, "LanguageCodes") != Prop(text, "LanguageCodes"), "the list of codes is a copy");
        CallOn(text, "SetLanguage", "xx");
        Expect((string)CallOn(text, "T", "Desinstalar MO2 Revamped") == "Uninstall MO2 Revamped", "an unknown language is English");
        CallOn(text, "SetLanguage", "PT-br");
        Expect((string)CallOn(text, "T", "Desinstalar MO2 Revamped") == "Desinstalar o MO2 Revamped", "the code is not case sensitive");
        foreach (string[] pair in new[] { new[] { "pt-PT", "pt-BR" }, new[] { "es-MX", "es" }, new[] { "fr-CA", "fr" }, new[] { "de-AT", "de" }, new[] { "it-CH", "it" }, new[] { "en-GB", "en" }, new[] { "ja-JP", "ja" }, new[] { "nl-BE", "nl-NL" }, new[] { "pl-PL", "pl-PL" }, new[] { "ru-RU", "ru" }, new[] { "zh-HK", "zh-TW" }, new[] { "zh-Hant-TW", "zh-TW" }, new[] { "zh-CN", "zh-CN" }, new[] { "fi-FI", "en" } })
        {
            Thread.CurrentThread.CurrentUICulture = new System.Globalization.CultureInfo(pair[0]);
            Expect((string)CallOn(text, "DetectLanguage") == pair[1], "Windows in " + pair[0] + " is " + pair[1]);
        }
    }

    // ---- the log: where it goes, how many are kept, what it says
    private static void BkDiagnostics()
    {
        Type diag = SetupType("SetupDiagnostics");
        FieldInfo current = StaticField(diag, "CurrentLog");
        string logs = Path.Combine(P("tmp"), "MO2 Revamped", "Installer Logs");
        Directory.CreateDirectory(logs);
        for (int i = 0; i < 13; i++)
        {
            string file = Write(Path.Combine(logs, "setup-old" + i + ".log"), "old");
            File.SetLastWriteTimeUtc(file, DateTime.UtcNow.AddHours(-100 + i));
        }
        string locked = Path.Combine(logs, "setup-old0.log");
        using (Lock(locked)) CallOn(diag, "Initialize", new object[] { new string[0] });
        string path = (string)Prop(diag, "CurrentPath");
        string text = File.Exists(path) ? File.ReadAllText(path) : "";
        Expect(path.StartsWith(logs + "\\setup-", StringComparison.OrdinalIgnoreCase) && Contains(text, "Installer session started") && Contains(text, "Command: ") && Contains(text, "Review this local log"), "an unelevated run logs in its %TEMP%");
        Expect(Directory.GetFiles(logs, "setup-*.log").Length == 11 && File.Exists(locked), "the ten newest stay (and the one Windows won't delete)");
        Expect(Contains((string)Prop(diag, "SetupVersion"), "."), "the setup knows its release");
        diag.GetField("setupVersion", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, null);
        Expect(Regex.IsMatch((string)Prop(diag, "SetupVersion"), @"^\d+\.\d+\.\d+"), "its release is read from the assembly");

        CallOn(diag, "BeginOperation", new object[] { null });
        object request = Req(P("log", "target"), "Fresh");
        CallOn(diag, "BeginOperation", request);
        CallOn(diag, "Progress", 10, "Copiando (3 / 9)…");
        CallOn(diag, "Progress", 12, "Copiando (4 / 9)…");
        CallOn(diag, "Progress", 150, "Otra etapa.");
        CallOn(diag, "Progress", -5, "Tercera");
        CallOn(diag, "Progress", 5, "  ");
        CallOn(diag, "Info", "an info line\r\nwith two lines");
        CallOn(diag, "Error", "an error without details", null);
        CallOn(diag, "Error", "an error", new InvalidOperationException("the reason"));
        text = File.ReadAllText(path);
        Expect(Contains(text, "Operation started without a request object.") && Contains(text, "Operation started: mode=Fresh") && Contains(text, "Options: profiles="), "an operation is logged, with or without its request");
        Expect(Regex.Matches(text, "Progress \\d+%: Copiando").Count == 1 && Contains(text, "Progress 100%: Otra etapa") && Contains(text, "Progress 0%: Tercera"), "a stage is logged once, the percent kept in 0-100");
        Expect(Contains(text, "No exception details were supplied.") && Contains(text, "InvalidOperationException: the reason") && Contains(text, "    with two lines"), "errors with and without the exception; lines indented");

        // a log that can't be written never stops the setup
        current.SetValue(null, P("log", "gone", "setup.log"));
        CallOn(diag, "Info", "nowhere");
        current.SetValue(null, "");
        CallOn(diag, "Info", "nothing to write to");
        Expect(!File.Exists(P("log", "gone", "setup.log")), "no log, nothing written");
        CallOn(diag, "PruneOldLogs", P("log", "no folder"));

        // elevated: the logs are below Program Files, in the folder only administrators write
        elevated = true;
        CallOn(diag, "Initialize", new object[] { new string[0] });
        string elevatedLog = (string)Prop(diag, "CurrentPath");
        string protectedLogs = P("sys", "ProgramFiles", "MO2 Revamped Setup", "Installer Logs");
        Expect(elevatedLog.StartsWith(protectedLogs + "\\", StringComparison.OrdinalIgnoreCase) && Contains(Text(elevatedLog), "Installer session started") &&
            Call("ChangeableByOthers", protectedLogs) == null && Call("ChangeableByOthers", Path.GetDirectoryName(protectedLogs)) == null,
            "an elevated run logs only in the protected folder below Program Files");
        DirectorySecurity writable = Directory.GetAccessControl(protectedLogs);
        string savedRules = writable.GetSecurityDescriptorSddlForm(AccessControlSections.Access);
        try
        {
            writable.AddAccessRule(new FileSystemAccessRule(WindowsIdentity.GetCurrent().User, FileSystemRights.Modify, AccessControlType.Allow));
            Directory.SetAccessControl(protectedLogs, writable);
            string rules = OwnerAndAccess(protectedLogs);
            for (int i = 0; i < 12; i++) Write(Path.Combine(protectedLogs, "setup-keep" + i + ".log"), "keep");
            string[] before = Directory.GetFiles(protectedLogs).OrderBy(f => f).Select(Hash).ToArray();
            CallOn(diag, "Initialize", new object[] { new string[0] });
            CallOn(diag, "Info", "must not append to the previous log");
            Expect((string)Prop(diag, "CurrentPath") == "" && OwnerAndAccess(protectedLogs) == rules &&
                before.SequenceEqual(Directory.GetFiles(protectedLogs).OrderBy(f => f).Select(Hash)),
                "an untrusted log directory is neither repaired, written to nor pruned");
        }
        finally
        {
            writable.SetSecurityDescriptorSddlForm(savedRules, AccessControlSections.Access);
            Directory.SetAccessControl(protectedLogs, writable);
        }
        elevated = false;

        // the log folder is a link: nothing is written through it
        string tmp2 = P("tmp2");
        Directory.CreateDirectory(P("elsewhere"));
        Directory.CreateDirectory(tmp2);
        string old = Environment.GetEnvironmentVariable("TMP");
        Environment.SetEnvironmentVariable("TMP", tmp2);
        Environment.SetEnvironmentVariable("TEMP", tmp2);
        Junction(Path.Combine(tmp2, "MO2 Revamped"), P("elsewhere"));
        CallOn(diag, "Initialize", new object[] { new string[0] });
        Expect((string)Prop(diag, "CurrentPath") == "" && Directory.GetFileSystemEntries(P("elsewhere")).Length == 0, "a log folder that is a link: no log, nothing written through it");
        Directory.Delete(Path.Combine(tmp2, "MO2 Revamped"));
        Environment.SetEnvironmentVariable("TMP", old);
        Environment.SetEnvironmentVariable("TEMP", old);
        current.SetValue(null, null);
    }

    // ---- where the setup works: below Program Files when elevated, %TEMP% otherwise
    private static void BkWorkFolders()
    {
        Type backend = SetupType("InstallerBackend");
        Expect((string)CallOn(backend, "LogFolder") == Path.Combine(P("tmp"), "MO2 Revamped", "Installer Logs"), "an unelevated run: the logs in %TEMP%");
        string parent = Path.Combine(P("tmp"), "MO2 Revamped Setup");
        Directory.CreateDirectory(parent);
        Func<string, int, string> aged = delegate (string name, int days)
        {
            string folder = Path.Combine(parent, name);
            Write(Path.Combine(folder, "x.txt"), "x");
            Directory.SetLastWriteTimeUtc(folder, DateTime.UtcNow.AddDays(-days));
            return folder;
        };
        string oldOne = aged(Guid.NewGuid().ToString("N"), 3), young = aged(Guid.NewGuid().ToString("N"), 0), notGuid = aged("not a guid", 3);
        string readOnly = aged(Guid.NewGuid().ToString("N"), 3), held = aged(Guid.NewGuid().ToString("N"), 3), linked = Path.Combine(parent, Guid.NewGuid().ToString("N"));
        File.SetAttributes(Path.Combine(readOnly, "x.txt"), FileAttributes.ReadOnly);
        Directory.SetLastWriteTimeUtc(readOnly, DateTime.UtcNow.AddDays(-3));
        Write(P("outside", "keep.txt"), "keep");
        Junction(linked, P("outside"));
        Directory.SetLastWriteTimeUtc(linked, DateTime.UtcNow.AddDays(-3));
        string made;
        using (Lock(Path.Combine(held, "x.txt")))
            made = (string)CallOn(backend, "CreateWorkFolder");
        Expect(Directory.Exists(made) && made.StartsWith(parent + "\\", StringComparison.OrdinalIgnoreCase), "a work folder in %TEMP%");
        string solo = Path.Combine(P("solo"), Guid.NewGuid().ToString("N"));
        Write(Path.Combine(solo, "x.txt"), "x");
        CallOn(backend, "RemoveWorkFolder", solo);
        Expect(!Directory.Exists(solo) && !Directory.Exists(P("solo")), "a work folder and the folder that held only it");
        string stuck = Path.Combine(P("solo2"), "w");
        Write(Path.Combine(stuck, "x.txt"), "x");
        File.SetAttributes(Path.Combine(stuck, "x.txt"), FileAttributes.ReadOnly);
        CallOn(backend, "RemoveWorkFolder", stuck);
        Expect(Directory.Exists(stuck), "one with a read-only file stays");
        File.SetAttributes(Path.Combine(stuck, "x.txt"), FileAttributes.Normal);
        Expect(!Directory.Exists(oldOne) && Directory.Exists(young) && Directory.Exists(notGuid), "what an earlier run left is removed after a day: only GUID-named folders");
        Expect(Directory.Exists(readOnly) && Directory.Exists(held), "one that can't be removed (read-only file, file held) stays, the others still go");
        Expect(Directory.Exists(linked) && File.Exists(P("outside", "keep.txt")), "a link is never followed");
        File.SetAttributes(Path.Combine(readOnly, "x.txt"), FileAttributes.Normal);
        Directory.Delete(linked);

        // the parent is a link, or can't be listed
        CallOn(backend, "PruneOldWorkFolders", P("no", "such"));
        string alias = P("alias");
        Junction(alias, parent);
        CallOn(backend, "PruneOldWorkFolders", alias);
        Directory.Delete(alias);
        Expect(Directory.Exists(young), "a parent that is a link is left alone");
        Deny(parent);
        CallOn(backend, "PruneOldWorkFolders", parent);
        Allow(parent);

        CallOn(backend, "RemoveWorkFolder", made);
        Expect(!Directory.Exists(made), "the work folder is removed");
        CallOn(backend, "RemoveWorkFolder", made);
        CallOn(backend, "RemoveWorkFolder", young);
        Expect(!Directory.Exists(young), "a work folder with files goes whole");

        // elevated: below Program Files, protected, and what was left is pruned
        elevated = true;
        string programFiles = Path.Combine(P("sys"), "ProgramFiles", "MO2 Revamped Setup");
        Expect((string)CallOn(backend, "LogFolder") == Path.Combine(programFiles, "Installer Logs"), "an elevated run: the logs below Program Files");
        Directory.CreateDirectory(Path.Combine(programFiles, "Installer Logs"));
        string stale = Path.Combine(programFiles, Guid.NewGuid().ToString("N"));
        SecureLikeProgramFiles(stale);
        Directory.SetLastWriteTimeUtc(stale, DateTime.UtcNow.AddDays(-3));
        Directory.SetLastWriteTimeUtc(Path.Combine(programFiles, "Installer Logs"), DateTime.UtcNow.AddDays(-3));
        string untrusted = Path.Combine(programFiles, Guid.NewGuid().ToString("N"));
        UserOwnedFolder(untrusted);
        string untrustedFile = Write(Path.Combine(untrusted, "keep.txt"), "keep");
        string priorRules = OwnerAndAccess(untrusted);
        Directory.SetLastWriteTimeUtc(untrusted, DateTime.UtcNow.AddDays(-3));
        string heldStale = Path.Combine(programFiles, Guid.NewGuid().ToString("N"));
        SecureLikeProgramFiles(heldStale);
        Write(Path.Combine(heldStale, "x.txt"), "x");
        Directory.SetLastWriteTimeUtc(heldStale, DateTime.UtcNow.AddDays(-3));
        string roStale = Path.Combine(programFiles, Guid.NewGuid().ToString("N"));
        SecureLikeProgramFiles(roStale);
        Write(Path.Combine(roStale, "x.txt"), "x");
        File.SetAttributes(Path.Combine(roStale, "x.txt"), FileAttributes.ReadOnly);
        Directory.SetLastWriteTimeUtc(roStale, DateTime.UtcNow.AddDays(-3));
        string secured;
        using (Lock(Path.Combine(heldStale, "x.txt"))) secured = (string)CallOn(backend, "CreateWorkFolder");
        File.SetAttributes(Path.Combine(roStale, "x.txt"), FileAttributes.Normal);
        Expect(Directory.Exists(secured) && Directory.GetParent(secured).FullName == programFiles && Limited(secured) &&
            Call("ChangeableByOthers", secured) == null, "an elevated work folder is created protected below Program Files");
        Expect(Text(untrustedFile) == "keep" && OwnerAndAccess(untrusted) == priorRules, "an old user-owned work folder is left intact");
        Expect(!Directory.Exists(stale) && Directory.Exists(Path.Combine(programFiles, "Installer Logs")) && Directory.Exists(heldStale), "an old one goes (not the logs, not one that is held)");
        DirectorySecurity security = Directory.GetAccessControl(secured);
        List<string> accounts = security.GetAccessRules(true, false, typeof(SecurityIdentifier)).Cast<FileSystemAccessRule>().Select(r => r.IdentityReference.Value).OrderBy(x => x).ToList();
        Expect(security.AreAccessRulesProtected && accounts.Count == 2 && accounts[0] == "S-1-5-18" && accounts[1] == "S-1-5-32-544", "only SYSTEM and Administrators, nothing inherited: " + String.Join(",", accounts.ToArray()));
        CallOn(backend, "RemoveWorkFolder", secured);

        // Windows refuses: said, never %TEMP%
        File.WriteAllText(P("afile"), "x");
        folderOverride[Environment.SpecialFolder.ProgramFiles] = P("afile", "below");
        Exception error = ThrowsOn(backend, "CreateWorkFolder");
        Expect(error is InvalidOperationException && Contains(error.Message, "carpeta de trabajo protegida"), "a Program Files that can't be used: refused, not %TEMP%");
        string closed = P("closed");
        Directory.CreateDirectory(closed);
        DirectorySecurity closedSecurity = Directory.GetAccessControl(closed);
        FileSystemAccessRule deny = new FileSystemAccessRule(WindowsIdentity.GetCurrent().User, FileSystemRights.CreateDirectories | FileSystemRights.CreateFiles, AccessControlType.Deny);
        closedSecurity.AddAccessRule(deny);
        Directory.SetAccessControl(closed, closedSecurity);
        folderOverride[Environment.SpecialFolder.ProgramFiles] = closed;
        error = ThrowsOn(backend, "CreateWorkFolder");
        closedSecurity.RemoveAccessRule(deny);
        Directory.SetAccessControl(closed, closedSecurity);
        Expect(error is InvalidOperationException && Contains(error.Message, "carpeta de trabajo protegida"), "a Program Files that says no: refused");
        folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);
        elevated = false;
    }

    // ---- what the setup hands to a program it starts
    [DllImport("shell32.dll", SetLastError = true)]
    private static extern IntPtr CommandLineToArgvW([MarshalAs(UnmanagedType.LPWStr)] string commandLine, out int count);
    [DllImport("kernel32.dll")]
    private static extern IntPtr LocalFree(IntPtr memory);

    private static List<string> WindowsArguments(string joined)
    {
        int count;
        IntPtr list = CommandLineToArgvW("program.exe " + joined, out count);
        List<string> result = new List<string>();
        for (int i = 1; i < count; i++) result.Add(Marshal.PtrToStringUni(Marshal.ReadIntPtr(list, i * IntPtr.Size)));
        LocalFree(list);
        return result;
    }

    private static void BkArguments()
    {
        Type backend = SetupType("InstallerBackend");
        string[] values = { "plain", "two words", "", @"C:\Program Files\MO2 Revamped\", @"C:\x y\", "a\"b", @"a\""b", @"a\\""b", "tab\there", @"trailing\\", "/dir=C:\\Mo 2", "--uninstall" };
        List<string> list = new List<string>(values);
        list.Add(null);
        string joined = (string)CallOn(backend, "JoinArguments", list);
        List<string> back = WindowsArguments(joined);
        List<string> expected = new List<string>(values);
        expected.Add("");
        Expect(back.SequenceEqual(expected), "Windows reads back what was joined: " + joined);
        Expect((string)CallOn(backend, "QuoteArgument", "plain") == "plain" && (string)CallOn(backend, "QuoteArgument", "") == "\"\"", "plain words as they are, an empty one quoted");
    }

    // ---- the helper that deletes a folder once a process ends (never started here)
    private static void BkCleanup()
    {
        Type backend = SetupType("InstallerBackend");
        string powershell = Path.Combine(Environment.SystemDirectory, @"WindowsPowerShell\v1.0\powershell.exe");
        bool ok = (bool)CallOn(backend, "ScheduleExtractionCleanup", @"C:\a folder\it's here", 4321);
        Expect(ok && started.Count == 1 && String.Equals(started[0].FileName, powershell, StringComparison.OrdinalIgnoreCase) && started[0].UseShellExecute == false && started[0].CreateNoWindow &&
            String.Equals(started[0].WorkingDirectory, Environment.SystemDirectory, StringComparison.OrdinalIgnoreCase), "a hidden helper, started in System32");
        string encoded = started[0].Arguments.Substring(started[0].Arguments.LastIndexOf(' ') + 1);
        string script = Encoding.Unicode.GetString(Convert.FromBase64String(encoded));
        Expect(started[0].Arguments.StartsWith("-NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand ") && Contains(script, "$p = 4321;") && Contains(script, @"$dir = 'C:\a folder\it''s here';") && Contains(script, "Clear-Tree"), "it waits for process 4321 and clears the folder (quotes doubled)");
        startNull.Add(2);
        Expect(!(bool)CallOn(backend, "ScheduleExtractionCleanup", @"C:\x", 1), "no process, no helper");
        startThrows = true;
        Expect(!(bool)CallOn(backend, "ScheduleExtractionCleanup", @"C:\x", 1), "a helper that can't start: said, not thrown");
        startThrows = false;
        SetWine(true);
        int before = started.Count;
        Expect(!(bool)CallOn(backend, "ScheduleExtractionCleanup", @"C:\x", 1) && started.Count == before, "Wine's powershell is a stub: no helper");
        SetWine(false);
        Expect((bool)CallOn(backend, "ScheduleExtractionCleanup", null, 1), "no folder: still a helper");
    }

    // ---- the desktop shell, as the unelevated launcher asks it
    private static void BkLauncher()
    {
        Type launcher = SetupType("UnelevatedLauncher");
        string exe = Write(P("shell", "MO2 Revamped", "ModOrganizer.exe"), "x");
        Expect(!(bool)CallOn(launcher, "Start", "a|b") && !(bool)CallOn(launcher, "Start", P("shell", "none.exe")) && shelled.Count == 0, "a file that isn't there is never started");
        Expect((bool)CallOn(launcher, "Start", exe) && shelled.Count == 1 && shelled[0] == exe + "|" + Path.GetDirectoryName(exe), "MO2 starts through the desktop shell, in its folder");
        shellResult = false;
        shellError = new InvalidOperationException("test: no shell");
        Expect(!(bool)CallOn(launcher, "Start", exe) && started.Count == 0, "no shell: not started as administrator");
        SetWine(true);
        Expect((bool)CallOn(launcher, "Start", exe) && started.Count == 1 && started[0].FileName == exe && !started[0].UseShellExecute, "Wine has no boundary: it starts like any program");
        startThrows = true;
        Expect(!(bool)CallOn(launcher, "Start", exe), "Wine that can't start it: false");
        startThrows = false;
        SetWine(false);
        shellError = null;
        shellResult = true;

        shelled.Clear();
        foreach (string bad in new[] { "", "not a url", "http://github.com/ArialSenki/MO2-Revamped/releases", "https://example.com/ArialSenki/MO2-Revamped", "https://github.com/Other/Repo", "file:///C:/Windows" })
            Expect(!(bool)CallOn(launcher, "OpenProjectPage", bad), "only the project's pages: " + bad);
        Expect(shelled.Count == 0, "nothing was opened for them");
        Expect((bool)CallOn(launcher, "OpenProjectPage", "https://GitHub.com/ArialSenki/MO2-Revamped/releases/tag/v1") && shelled.Count == 1 && shelled[0].StartsWith("https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1|"), "a release page opens through the shell");
        shellResult = false;
        shellError = new InvalidOperationException("test: no shell");
        Expect(!(bool)CallOn(launcher, "OpenProjectPage", "https://github.com/ArialSenki/MO2-Revamped"), "no shell: said, false");
        shellError = null;
        Expect(!(bool)CallOn(launcher, "OpenProjectPage", "https://github.com/ArialSenki/MO2-Revamped"), "no shell and no error: false");
        shellResult = true;

        shelled.Clear();
        string logFile = Write(P("shell", "a log", "setup.LOG"), "x");
        string textFile = Write(P("shell", "a log", "notes.txt"), "x");
        Expect(!(bool)CallOn(launcher, "OpenPath", "a|b") && !(bool)CallOn(launcher, "OpenPath", P("shell", "missing")) && !(bool)CallOn(launcher, "OpenPath", textFile) && shelled.Count == 0, "only a folder or a .log: nothing else is opened");
        Expect((bool)CallOn(launcher, "OpenPath", P("shell", "a log")) && shelled[0] == P("shell", "a log") + "|" + P("shell", "a log"), "a folder opens in Explorer");
        Expect((bool)CallOn(launcher, "OpenPath", logFile) && shelled[1] == logFile + "|" + P("shell", "a log"), "a log opens in its editor");
        shellResult = false;
        shellError = new InvalidOperationException("test: no shell");
        Expect(!(bool)CallOn(launcher, "OpenPath", logFile), "no shell: said, false");
        shellError = null;
        shellResult = true;
    }

    // ---- shortcuts: the shell's own object, and WScript.Shell behind it
    private static void BkShortcuts()
    {
        Type link = SetupType("ShellLink");
        string exe = Write(P("lnk", "target", "ModOrganizer.exe"), "x");
        string good = P("lnk", "good.lnk");
        CallOn(link, "Create", good, exe, Path.GetDirectoryName(exe), "a shortcut", exe, 0);
        Expect(File.Exists(good) && PathsEqual((string)CallOn(link, "Target", good), exe), "a shortcut and its target");
        // the shell's object can't save into a folder that isn't there: WScript.Shell is tried, and fails as well
        Exception error = ThrowsOn(link, "Create", P("lnk", "none", "x.lnk"), exe, Path.GetDirectoryName(exe), "d", exe, 0);
        Expect(error is InvalidOperationException, "a shortcut in a folder that isn't there: an error, not a half shortcut");
        // WScript.Shell on its own, as Wine uses it
        string viaScript = P("lnk", "script.lnk");
        CallOn(link, "CreateWithScriptHost", viaScript, exe, Path.GetDirectoryName(exe), "by script", exe + ",0");
        Expect(File.Exists(viaScript) && PathsEqual((string)CallOn(link, "TargetWithScriptHost", viaScript), exe) && PathsEqual((string)CallOn(link, "Target", viaScript), exe), "WScript.Shell makes shortcuts the shell reads, and reads the shell's");
        Expect(PathsEqual((string)CallOn(link, "TargetWithScriptHost", good), exe), "and reads the shell's");
        // a shortcut that can't be read: said once, an empty target
        StaticField(link, "loggedReadFailure").SetValue(null, false);
        string garbage = Write(P("lnk", "garbage.lnk"), "this is not a shortcut");
        Expect((string)CallOn(link, "Target", garbage) == "" && (string)CallOn(link, "Target", P("lnk", "gone.lnk")) == "", "a shortcut that is not one has no target");
    }

    // ---- Wine: its export, or its key in the registry
    private static void BkWine()
    {
        Type wine = SetupType("WineHost");
        FieldInfo running = StaticField(wine, "running");
        running.SetValue(null, null);
        Expect(!(bool)Prop(wine, "IsRunning") && (bool?)running.GetValue(null) == false, "this PC is not Wine");
        Expect(!(bool)Prop(wine, "IsRunning"), "and it is not asked twice");
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Default)) machine.CreateSubKey(@"Software\Wine").Dispose();
        running.SetValue(null, null);
        Expect((bool)Prop(wine, "IsRunning"), "Wine's own key in the registry says it is");
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Default)) machine.DeleteSubKeyTree(@"Software\Wine");
        registryThrows = true;
        running.SetValue(null, null);
        Expect(!(bool)Prop(wine, "IsRunning"), "a registry that can't be read: not Wine");
        registryThrows = false;
        running.SetValue(null, (bool?)false);
    }

    // ---- --inspect, --translations and the rest, as the window asks them
    private static void BkCommandLine()
    {
        Type backend = SetupType("InstallerBackend");
        Expect(!Cmd("TryHandleCommandLine") && !(bool)CallOn(backend, "TryHandleCommandLine", new object[] { null }) && !Cmd("TryHandleCommandLine", "--nothing", "x") && !Cmd("TryHandleCommandLine", "plain"), "no arguments or none of its own: not handled");
        foreach (string word in new[] { "--translations", "--inspect", "--migration-data", "--installations", "--open-url", "--open-path", "--launch" })
            Expect(Cmd("TryHandleCommandLine", word.ToUpperInvariant()) == true, word + " without what it needs: handled, nothing done");
        Expect(Cmd("TryHandleCommandLine", "--migration-data", "a", "1", "b"), "--migration-data needs five arguments");

        string output = P("cl", "translations.json");
        Expect(Cmd("TryHandleCommandLine", "--translations", "fr", output), "--translations");
        Dictionary<string, object> table = Json(output);
        Expect(table.Count > 100 && (string)table["Desinstalar MO2 Revamped"] == "Désinstaller MO2 Revamped", "every text in the language asked for");
        Expect(Directory.GetFiles(P("cl"), "*.tmp-*").Length == 0, "written whole: no temporary file left");
        Expect(Cmd("TryHandleCommandLine", "--translations", "de", output) && (string)Json(output)["Desinstalar MO2 Revamped"] == "MO2 Revamped deinstallieren", "written over the earlier one");
        SetupType("InstallerText").GetMethod("SetLanguage").Invoke(null, new object[] { "es" });

        // a failure is told to the window in the answer file
        string notAFolder = Write(P("cl", "file"), "x");
        Expect(Cmd("TryHandleCommandLine", "--translations", "en", Path.Combine(notAFolder, "out.json")), "--translations to a place that can't be written: handled, not thrown");
        string failure = P("cl", "failure.json");
        Expect(Cmd("TryHandleCommandLine", "--backend", P("cl", "no request.json"), P("cl", "events.txt"), failure), "--backend without its request file");
        Dictionary<string, object> answer = Json(failure);
        Expect((bool)answer["success"] == false && ((string)answer["error"]).Length > 0 && answer.ContainsKey("logPath"), "the failure is in the result file");
        registryThrows = true;
        string installs = P("cl", "installs.json");
        Expect(Cmd("TryHandleCommandLine", "--installations", installs) && ((ArrayList)Json(installs)["paths"]).Count == 0, "--installations with a registry that can't be read: none");
        registryThrows = false;
        Expect(Cmd("TryHandleCommandLine", "--migration-data", P("cl"), "1", Path.Combine(notAFolder, "m.json"), "en"), "--migration-data that can't write its answer: handled, not thrown");

        // --migration-data: is there anything to copy
        string source = P("cl", "source");
        Directory.CreateDirectory(Path.Combine(source, "profiles"));
        Directory.CreateDirectory(Path.Combine(source, "mods"));
        Write(Path.Combine(source, "profiles", "Default", "modlist.txt"), "x");
        string data = P("cl", "data.json");
        Expect(Cmd("TryHandleCommandLine", "--migration-data", source, "1", data, "es") && (bool)Json(data)["hasData"], "profiles to copy");
        Expect(Cmd("TryHandleCommandLine", "--migration-data", source, "2", data, "es") && !(bool)Json(data)["hasData"], "no mods to copy");
        Write(Path.Combine(source, "mods", "A", "a.esp"), "x");
        Expect(Cmd("TryHandleCommandLine", "--migration-data", source, "2", data, "es") && (bool)Json(data)["hasData"], "mods to copy");
        foreach (string mask in new[] { "4", "8", "16", "32", "x" })
            Expect(Cmd("TryHandleCommandLine", "--migration-data", source, mask, data, "en") && !(bool)Json(data)["hasData"], "nothing for " + mask);
        SetupType("InstallerText").GetMethod("SetLanguage").Invoke(null, new object[] { "es" });

        // --open-*, --launch: the exit code says how it went
        Environment.ExitCode = 7;
        Expect(Cmd("TryHandleCommandLine", "--open-url", "https://github.com/ArialSenki/MO2-Revamped") && Environment.ExitCode == 0, "--open-url: exit code 0");
        Expect(Cmd("TryHandleCommandLine", "--open-url", "https://example.com") && Environment.ExitCode == 1, "--open-url elsewhere: 1");
        Expect(Cmd("TryHandleCommandLine", "--open-path", P("cl")) && Environment.ExitCode == 0 && Cmd("TryHandleCommandLine", "--open-path", P("cl", "nothing")) && Environment.ExitCode == 1, "--open-path: 0 and 1");
        string exe = Write(P("cl", "ModOrganizer.exe"), "x");
        Expect(Cmd("TryHandleCommandLine", "--launch", exe) && Environment.ExitCode == 0 && Cmd("TryHandleCommandLine", "--launch", P("cl", "nothing.exe")) && Environment.ExitCode == 1, "--launch: 0 and 1");
        Environment.ExitCode = 0;
    }

    private static string Serialized(object request) { return new JavaScriptSerializer().Serialize(request); }

    private static void BkMigrationPreview()
    {
        SetWine(false);
        string source = P("preview", "source");
        string mods = P("preview", "external mods");
        string output = P("preview", "data.json");
        Write(Path.Combine(source, @"profiles\Default\modlist.txt"), "+A");
        Write(Path.Combine(mods, @"A\a.esp"), "x");
        Write(Path.Combine(source, "ModOrganizer.ini"), "[Settings]\r\nmod_directory=" + mods.Replace('\\', '/') + "\r\n");
        Expect(Cmd("TryHandleCommandLine", "--migration-data", source, "1", output, "es") && (bool)Json(output)["hasData"] &&
            ((ArrayList)Json(output)["externalRoots"]).Count == 0, "local profiles preview includes an empty approval list");
        Expect(Cmd("TryHandleCommandLine", "--migration-data", source, "2", output, "es") && (bool)Json(output)["hasData"],
            "preview lists selected mods before approval");
        ArrayList roots = (ArrayList)Json(output)["externalRoots"];
        Expect(roots.Count == 1 && PathsEqual((string)roots[0], mods), "preview names the external folder for the installer window");
    }

    // The window's JSON is checked and read from one open file, which the
    // worker holds while using the request. No operation is dispatched here.
    private static void BkReadBackendRequest()
    {
        SetWine(false);
        Type backend = SetupType("InstallerBackend");
        string target = P("read-request", "MO2 edición portátil");
        object request = Fresh(target, "Portable");
        Set(request, "CopyProfiles", true);
        string encoded = Serialized(request);
        string path = Write(P("read-request", "work", "request.json"), encoded);
        foreach (bool bom in new[] { false, true })
        {
            File.WriteAllText(path, encoded, new UTF8Encoding(bom));
            using (IDisposable locks = (IDisposable)New("SafeFiles+Staging"))
            {
                object parsed = CallOn(backend, "ReadBackendRequest", path, locks, Hash(path).ToLowerInvariant());
                Expect((string)Get(parsed, "TargetDirectory") == target &&
                    Get(parsed, "Mode").ToString() == "Fresh" && Get(parsed, "InstanceKind").ToString() == "Portable" &&
                    (bool)Get(parsed, "CopyProfiles") && !(bool)Get(parsed, "CopyDownloads"),
                    "the window's UTF-8 request preserves the path and settings, BOM=" + bom);
                Expect(HeldForReading(path) && OpenAccessError(Path.GetDirectoryName(path), DeleteAccess) == SharingViolation,
                    "the request and its working folder are held through use, BOM=" + bom);
            }
            Expect(OpenAccessError(path, WriteDataAccess) == 0 && OpenAccessError(path, DeleteAccess) == 0 &&
                OpenAccessError(Path.GetDirectoryName(path), DeleteAccess) == 0,
                "the request and working folder are released together, BOM=" + bom);
        }
        using (IDisposable locks = (IDisposable)New("SafeFiles+Staging"))
            Expect(ThrowsOn(backend, "ReadBackendRequest", path, locks, HashOf(Encoding.UTF8.GetBytes(encoded))) is InvalidDataException,
                "even without elevation the supplied checksum must cover the BOM too");
        using (IDisposable locks = (IDisposable)New("SafeFiles+Staging"))
            Expect(ThrowsOn(backend, "ReadBackendRequest", path, locks, "") is InvalidDataException,
                "an empty checksum is not an omitted checksum");
        using (IDisposable locks = (IDisposable)New("SafeFiles+Staging"))
            Expect((string)Get(CallOn(backend, "ReadBackendRequest", path, locks, null), "TargetDirectory") == target,
                "without elevation an older caller may omit the checksum");
        try
        {
            elevated = true;
            using (IDisposable locks = (IDisposable)New("SafeFiles+Staging"))
                Expect(ThrowsOn(backend, "ReadBackendRequest", path, locks, null) is InvalidDataException,
                    "the elevated worker refuses an omitted checksum before opening the request");
        }
        finally { elevated = false; }
        Expect(started.Count == 0 && !Directory.Exists(target), "reading a request by itself starts no work");
    }

    // The test changes only the engine's elevation flag. Both destinations
    // and the unprivileged Program Files fixture belong to this test.
    private static void BkShortcutStaging()
    {
        SetWine(false);
        string target = P("shortcut-job", "app");
        Write(Path.Combine(target, "ModOrganizer.exe"), "program");
        string desktop = P("shortcut-job", "desktop");
        string menu = P("shortcut-job", "menu");
        string programFiles = P("shortcut-job", "ProgramFiles");
        UserOwnedFolder(programFiles);
        string rules = OwnerAndAccess(programFiles);
        object request = Fresh(target, "Standard");
        Set(request, "DesktopShortcut", true);
        Set(request, "StartMenuShortcut", true);
        try
        {
            folderOverride[Environment.SpecialFolder.DesktopDirectory] = desktop;
            folderOverride[Environment.SpecialFolder.StartMenu] = menu;
            folderOverride[Environment.SpecialFolder.ProgramFiles] = programFiles;
            List<string> paths = (List<string>)Call("GetShortcutPaths", request);
            if (paths.Count != 2 || !paths.All(Inside)) Abort("shortcut paths outside the test folders");
            Expect(paths.Contains(Path.Combine(menu, "Programs", "MO2 Revamped", "MO2 Revamped.lnk")) &&
                paths.Contains(Path.Combine(desktop, "MO2 Revamped.lnk")), "the two requested shortcut locations");
            elevated = true;
            List<string> failures = (List<string>)Call("CreateShortcuts", request, New("InstallState"));
            Expect(failures.SequenceEqual(paths) && !paths.Any(File.Exists),
                "without protected staging neither shortcut is published");
            Expect(OwnerAndAccess(programFiles) == rules && !Directory.Exists(Path.Combine(programFiles, "MO2 Revamped Setup")),
                "refusing the shortcut staging area leaves its parent untouched");
        }
        finally
        {
            elevated = false;
            folderOverride.Remove(Environment.SpecialFolder.DesktopDirectory);
            folderOverride.Remove(Environment.SpecialFolder.StartMenu);
            folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);
        }
    }

    // ---- --inspect of folders in every state, and the backend the elevated window runs
    private static void BkBackend()
    {
        Package(false, "2.0.0", Release2);
        Package(true, "2.0.0", Release2);
        Type backend = SetupType("InstallerBackend");
        string output = P("bk", "inspect.json");
        Func<string, string, Dictionary<string, object>> inspect = delegate (string target, string language)
        {
            Cmd("TryHandleCommandLine", "--inspect", target, output, language);
            return Json(output);
        };
        Dictionary<string, object> info = inspect("", "es");
        Expect(!(bool)info["exists"] && !(bool)info["recognized"] && (string)info["kind"] == "" && !(bool)info["downgrade"], "no folder named");
        info = inspect("a|b", "es");
        Expect(!(bool)info["exists"], "a path that is none");
        Directory.CreateDirectory(P("bk", "empty"));
        info = inspect(P("bk", "empty"), "en");
        Expect((bool)info["exists"] && !(bool)info["recognized"] && !(bool)info["compatibleVersion"] && !(bool)info["pendingRestore"], "a folder that isn't MO2 Revamped");
        // what the window says before a new installation: the engine's refusal and warnings
        Expect((string)info["targetProblem"] == "", "a folder of its own: no refusal");
        info = inspect(P("bk", new string('w', 130)), "en");
        Expect((string)info["targetProblem"] == "" && ((ArrayList)info["targetWarnings"]).Cast<object>().Any(w => Contains((string)w, "The path is very long")),
            "a long path: allowed, with a warning in the window's language: " + String.Join(" | ", ((ArrayList)info["targetWarnings"]).Cast<object>()));
        info = inspect(P("known", "5e6c858f"), "en");
        Expect(Contains((string)info["targetProblem"], "system or user folder"), "the user's profile: refused, in English: " + info["targetProblem"]);
        info = inspect(@"D:\PruebaMO2R\a|b", "es");
        Expect(Contains((string)info["targetProblem"], "caracteres"), "a name Windows doesn't allow: refused");

        // a standard, a portable and an isolated installation
        SetupType("SetupDiagnostics").GetField("setupVersion", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, "2.0.0");
        string standard = P("bk", "std"), portable = P("bk", "port"), isolated = P("bk", "er");
        Expect((bool)Get(Execute(Fresh(standard, "Standard")), "Success") && (bool)Get(Execute(Fresh(portable, "Portable")), "Success"), "installations to look at");
        Expect((bool)Get(Execute(Fresh(isolated, "Portable")), "Success"), "one more");
        Write(Path.Combine(isolated, "eldenring-only.portable"), "x");
        Directory.CreateDirectory(Path.Combine(standard, "other"));
        Set(Req(standard, "Update"), "TargetDirectory", standard);
        info = inspect(standard, "es");
        Expect((bool)info["recognized"] && (string)info["kind"] == "standard" && (bool)info["globalData"] && (string)info["globalDataPath"] == P("sys", "LocalApplicationData", "MO2 Revamped") &&
            (string)info["installedVersion"] == "2.0.0" && (bool)info["sameVersion"] && !(bool)info["downgrade"] && (bool)info["pendingRestore"] == true && (string)info["stateStatus"] == "Completed", "a standard installation: " + info["kind"]);
        Expect(((ArrayList)info["unknownEntries"]).Count == 1 && (bool)info["targetWasEmpty"], "what an uninstall would keep, and that the folder was empty");
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "throw";
        info = inspect(standard, "es");
        Expect((string)info["globalDataPath"] == "", "AppData that can't be told: no path");
        folderOverride.Remove(Environment.SpecialFolder.LocalApplicationData);
        info = inspect(portable, "es");
        Expect((string)info["kind"] == "portable" && !(bool)info["globalData"], "a portable installation");
        info = inspect(isolated, "es");
        Expect((string)info["kind"] == "isolated" && (bool)info["eldenRingOnly"], "an isolated one");
        SetupType("SetupDiagnostics").GetField("setupVersion", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, "1.0.0");
        info = inspect(portable, "es");
        Expect((bool)info["downgrade"] && !(bool)info["sameVersion"] && (string)info["setupVersion"] == "1.0.0", "an older setup than what is installed");
        SetupType("SetupDiagnostics").GetField("setupVersion", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, "2.0.0");

        // an update that backed files up: a restore is possible
        string earlier = Earlier("bk-update", "1.1.0-beta.18");
        Execute(UpdateOf(earlier));
        info = inspect(earlier, "es");
        Expect((bool)info["pendingRestore"] && (bool)info["hasBackupDirectory"] && (bool)info["validBackup"], "an updated installation can be restored");
        // the nxm handler and the other standard installations
        SetNxm(Path.Combine(portable, "nxmhandler.exe"));
        info = inspect(portable, "es");
        Expect((bool)info["nxmHandlerLive"] && (bool)info["nxmHandlerHere"] && ((string)info["nxmHandler"]).EndsWith("nxmhandler.exe"), "Nexus links already open with this folder's handler");
        SetNxm(P("bk", "gone", "nxmhandler.exe"));
        Expect(!(bool)inspect(portable, "es")["nxmHandlerLive"], "a handler that isn't there");
        sessionUser = "someone else";
        info = inspect(standard, "es");
        Expect((bool)info["globalDataOtherAccount"] && ((string)info["otherAccountWarning"]).Length > 0, "another account's AppData is said");
        sessionUser = null;

        // a half-done uninstall can be repeated
        string half = P("bk", "half");
        Execute(Fresh(half, "Portable"));
        object state = Call("LoadState", half);
        Set(state, "Status", "UninstallNeedsAttention");
        Call("SaveState", state);
        File.Delete(Path.Combine(half, "MO2-Revamped.install"));
        File.Delete(Path.Combine(half, "ModOrganizer.exe"));
        info = inspect(half, "es");
        Expect((bool)info["retryUninstall"] && (bool)info["recognized"], "a half-done uninstall: it can be repeated");

        // --installations
        string list = P("bk", "installs.json");
        string goneKey = "MO2Revamped-" + (string)Call("TargetKey", P("bk", "deleted by hand"));
        EntryValues(goneKey, "InstallLocation", P("bk", "deleted by hand"));
        Expect(Cmd("TryHandleCommandLine", "--installations", list) && ((ArrayList)Json(list)["paths"]).Count >= 3, "the installations Windows lists");
        Expect(!HasEntry(goneKey), "opening the window removes the entry of an installation deleted by hand");
        // what that removes or keeps goes to a log, made only when there is something to say
        FieldInfo currentLog = StaticField(SetupType("SetupDiagnostics"), "CurrentLog");
        object earlierLog = currentLog.GetValue(null);
        currentLog.SetValue(null, null);
        EntryValues(goneKey, "InstallLocation", P("bk", "deleted by hand"));
        Expect(Cmd("TryHandleCommandLine", "--installations", list), "--installations again");
        string installationsLog = (string)Prop(SetupType("SetupDiagnostics"), "CurrentPath");
        Expect(installationsLog != "" && File.Exists(installationsLog) && Contains(File.ReadAllText(installationsLog), "Removed Windows' uninstall entry") &&
            Contains(File.ReadAllText(installationsLog), "Installer session started"), "the cleanup when the window opens is logged: " + installationsLog);
        currentLog.SetValue(null, null);
        Expect(Cmd("TryHandleCommandLine", "--installations", list) && (string)Prop(SetupType("SetupDiagnostics"), "CurrentPath") == "",
            "nothing to clean up: no log");
        SetupType("SetupDiagnostics").GetMethod("Info", BindingFlags.Public | BindingFlags.Static).Invoke(null, new object[] { "after the window's question" });
        Expect((string)Prop(SetupType("SetupDiagnostics"), "CurrentPath") == "", "and nothing later starts one either");
        currentLog.SetValue(null, earlierLog);

        // a Windows MO2 Revamped can't run on: said and stopped before anything is unpacked
        FieldInfo is64 = StaticField(backend, "Is64BitWindows"), windowsBuild = StaticField(backend, "WindowsBuild");
        object real64 = is64.GetValue(null), realBuild = windowsBuild.GetValue(null);
        string shown = null;
        Action<string> show = text => shown = text;
        Func<string[], bool> refuse = arguments => (bool)CallOn(backend, "RefuseUnsupportedWindows", new object[] { arguments, show });
        Expect(!refuse(new string[0]) && shown == null && ((Func<int>)realBuild)() >= 17763, "this Windows: it goes on");
        windowsBuild.SetValue(null, new Func<int>(() => 17134));
        Expect(refuse(new string[0]) && Contains(shown, "17763") && Contains(shown, "17134") && Environment.ExitCode == 1, "Windows 10 1803: said and stopped: " + shown);
        shown = null;
        Expect(refuse(new[] { "/S", "/dir=C:\\x" }) && shown == null, "a silent install: stopped, said only in the log");
        Expect(!refuse(new[] { "/S", "--uninstall", "C:\\x" }), "a silent uninstall still runs");
        windowsBuild.SetValue(null, new Func<int>(() => 0));
        is64.SetValue(null, new Func<bool>(() => false));
        Expect(refuse(new string[0]) && Contains(shown, "32") && Contains(shown, "?"), "32-bit Windows (build unknown): stopped: " + shown);
        is64.SetValue(null, real64);
        windowsBuild.SetValue(null, realBuild);
        Environment.ExitCode = 0;

        // --backend: the elevated window's request, its progress and its answer
        string fresh = P("bk", "backend", "MO2");
        string requestFile = Write(P("bk", "request.json"), Serialized(Fresh(fresh, "Portable")));
        string events = P("bk", "events.txt"), result = P("bk", "result.json");
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, events, result, "fr"), "--backend");
        Dictionary<string, object> answer = Json(result);
        Expect((bool)answer["success"] && ((string)answer["error"]) == "" && ((string)answer["message"]).Length > 0 && ((string)answer["message"]) != "La instalación nueva está lista." &&
            (int)answer["modifiedProgramFiles"] == 0, "the answer: success, its message in the language asked for, no changed program files");
        string[] lines = File.ReadAllLines(events);
        Expect(lines.Length > 3 && lines.All(line => line.StartsWith("{\"type\":\"progress\"")) && File.Exists(Path.Combine(fresh, "ModOrganizer.exe")), "progress, in order, one line each");
        SetupType("InstallerText").GetMethod("SetLanguage").Invoke(null, new object[] { "es" });

        // an engine that throws, a request that can't be answered into the result file
        File.WriteAllText(requestFile, Serialized(Req(P("bk", "nothing here"), "Update")));
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, events, result) && !(bool)Json(result)["success"] && ((string)Json(result)["error"]).Length > 0, "an update of what isn't MO2 Revamped: the error in the answer");
        // an uninstall that kept changed program files: how many, for the window's offer
        Write(Path.Combine(fresh, "uibase.dll"), "a build copied over by hand");
        File.WriteAllText(requestFile, Serialized(Req(fresh, "Uninstall")));
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, events, result) && !(bool)Json(result)["success"] && (int)Json(result)["modifiedProgramFiles"] == 1 &&
            File.Exists(Path.Combine(fresh, "uibase.dll")), "an uninstall keeping a changed program file: counted in the answer");
        File.WriteAllText(requestFile, Serialized(Req(fresh, "Uninstall")).Replace("\"RemoveModifiedProgramFiles\":false", "\"RemoveModifiedProgramFiles\":true"));
        File.Delete(events);
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, events, result) && (bool)Json(result)["success"] && !File.Exists(Path.Combine(fresh, "uibase.dll")),
            "asked for in the request: it goes too");
        string uninstallEvents = File.ReadAllText(events);
        Expect(!Contains(uninstallEvents, "Restaurando") && !Contains(uninstallEvents, "Restauraci") && Contains(uninstallEvents, "Archivos del programa desinstalados."),
            "an uninstall's progress speaks of uninstalling, not restoring: " + uninstallEvents);
        Directory.CreateDirectory(P("bk", "result as folder"));
        File.WriteAllText(requestFile, Serialized(Fresh(P("bk", "backend", "two"), "Portable")));
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, events, P("bk", "result as folder")), "a result that can't be written: said in the log, not thrown");
        SynchronizationContextReset();

        // events that can't be written never stop it; the window's callbacks run where they are called
        File.WriteAllText(requestFile, Serialized(Fresh(P("bk", "backend", "four"), "Portable")));
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, P("bk", "no folder", "events.txt"), result) && (bool)Json(result)["success"], "events that can't be written: the installation goes on");
        SynchronizationContextReset();
        Type inline = backend.GetNestedType("InlineSynchronizationContext", BindingFlags.NonPublic);
        SynchronizationContext context = (SynchronizationContext)Activator.CreateInstance(inline, true);
        int ran = 0;
        context.Send(delegate (object o) { ran++; }, null);
        context.Post(delegate (object o) { ran++; }, null);
        Expect(ran == 2 && ReferenceEquals(context.CreateCopy(), context), "its callbacks run inline, on the caller's thread");

        // a record with a path that is none, and an executable Windows won't read
        string odd = P("bk", "odd");
        Execute(Fresh(odd, "Portable"));
        object oddState = Call("LoadState", odd);
        object oddFile = New("InstallFileState");
        Set(oddFile, "Path", "a|b");
        Set(oddFile, "ExistedBefore", true);
        Set(oddFile, "IsUserData", false);
        ((IList)Get(oddState, "Files")).Add(oddFile);
        object missingFile = New("InstallFileState");
        Set(missingFile, "Path", "missing.txt");
        Set(missingFile, "ExistedBefore", true);
        Set(missingFile, "IsUserData", false);
        ((IList)Get(oddState, "Files")).Insert(0, missingFile);
        Directory.CreateDirectory(P("bk", "odd backups"));
        Set(oddState, "BackupDirectory", P("bk", "odd backups"));
        Call("SaveState", oddState);
        using (new FileStream(Path.Combine(odd, "ModOrganizer.exe"), FileMode.Open, FileAccess.Read, FileShare.None))
            info = inspect(odd, "es");
        Expect((bool)info["pendingRestore"] && !(bool)info["validBackup"], "a backup path that is none: no valid backup");

        // elevated: it only works in the folder the setup protects
        elevated = true;
        string safe = P("sys", "ProgramFiles", "MO2 Revamped Setup", "run");
        Directory.CreateDirectory(safe);
        string safeRequest = Path.Combine(safe, "request.json"), safeEvents = Path.Combine(safe, "events.txt");
        string safeResult = Path.Combine(safe, "result.json"), safeTarget = P("bk", "backend", "three");
        string approved = Serialized(Fresh(safeTarget, "Portable"));
        File.WriteAllText(safeRequest, approved);
        string approvedHash = Hash(safeRequest).ToLowerInvariant();
        Expect(Cmd("TryHandleCommandLine", "--backend", safeRequest, safeEvents, safeResult, "en") &&
            !(bool)Json(safeResult)["success"] && Contains((string)Json(safeResult)["error"], "request.json") &&
            !File.Exists(safeEvents) && !Directory.Exists(safeTarget), "the elevated backend requires the window's checksum before starting");
        File.Delete(safeResult);
        File.AppendAllText(safeRequest, "\n");
        Expect(Cmd("TryHandleCommandLine", "--backend", safeRequest, safeEvents, safeResult, "en", approvedHash) &&
            !(bool)Json(safeResult)["success"] && Contains((string)Json(safeResult)["error"], "request.json") &&
            !File.Exists(safeEvents) && !Directory.Exists(safeTarget), "a change to the bytes alone is refused before starting");
        File.WriteAllText(safeRequest, approved);
        Expect(Cmd("TryHandleCommandLine", "--backend", safeRequest, safeEvents, safeResult, "en", approvedHash) &&
            (bool)Json(safeResult)["success"] && File.Exists(Path.Combine(safeTarget, "ModOrganizer.exe")),
            "an elevated backend inside the protected folder with the window's exact request");
        string unsafeResult = P("bk", "unsafe-result.json");
        Expect(Cmd("TryHandleCommandLine", "--backend", requestFile, Path.Combine(safe, "e2.txt"), unsafeResult, "en", Hash(requestFile)) && !File.Exists(unsafeResult) && !File.Exists(Path.Combine(safe, "e2.txt")), "outside it: refused, nothing is read or written");
        Expect(Cmd("TryHandleCommandLine", "--translations", "en", P("bk", "outside.json")) && !File.Exists(P("bk", "outside.json")), "the answers of the other commands stay in it too");
        Expect(Cmd("TryHandleCommandLine", "--translations", "en", Path.Combine(safe, "inside.json")) && File.Exists(Path.Combine(safe, "inside.json")), "and may be written in it");
        elevated = false;
        SetupType("InstallerText").GetMethod("SetLanguage").Invoke(null, new object[] { "es" });
        SetupType("SetupDiagnostics").GetField("setupVersion", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, null);
    }

    private static void SynchronizationContextReset() { SynchronizationContext.SetSynchronizationContext(null); }

    // ---- /S: what is asked, what is refused (exit code 2), what is done (0 or 1)
    private static int Silent(params string[] args)
    {
        Environment.ExitCode = 0;
        bool handled = Cmd("TryRunSilent", args);
        int code = Environment.ExitCode;
        Environment.ExitCode = 0;
        Expect(handled, "a silent run is handled: " + String.Join(" ", args));
        return code;
    }

    private static void BkSilent()
    {
        Package(false, "2.0.0", Release2);
        Package(true, "2.0.0", Release2);
        FieldInfo version = SetupType("SetupDiagnostics").GetField("setupVersion", BindingFlags.NonPublic | BindingFlags.Static);
        version.SetValue(null, "2.0.0");
        Expect(!Cmd("TryRunSilent", "/dir=x") && !Cmd("TryRunSilent") && !(bool)CallOn(SetupType("InstallerBackend"), "TryRunSilent", new object[] { null }), "without /S (or /quiet, /silent): the window");
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default)) user.DeleteSubKeyTree(@"Software\Classes\nxm", false);
        string folder = P("silent", "MO2 Revamped");
        string[][] wrong = {
            new[] { "/S", "/bogus" }, new[] { "/S", "stray" }, new[] { "/S", "/parent-pid=x" }, new[] { "/S", "/uninstall" }, new[] { "/S", "--uninstall" }, new[] { "/S", "--target" },
            new[] { "/S", "/uninstall", "/dir=" + folder, "/removeall", "/keepdata" }, new[] { "/S", "/removeappdata" }, new[] { "/S", "/removeall" }, new[] { "/S", "/keepdata" },
            new[] { "/S", "/dir=C:\\" }, new[] { "/S", "/dir=a|b" }, new[] { "/S", "/restore", "/dir=" + folder }, new[] { "/quiet", "/D=" + folder, "/nothing" }
        };
        foreach (string[] arguments in wrong)
            Expect(Silent(arguments) == 2, "a wrong command line is refused with 2: " + String.Join(" ", arguments));
        Expect(!Directory.Exists(folder) && started.Count == 0, "and nothing was done");

        // a new installation, then the same command is an update
        Expect(Silent("/S", "/dir=" + folder, "/nodesktop", "/nostartmenu", "/nonxm") == 0 && File.Exists(Path.Combine(folder, "ModOrganizer.exe")) && !File.Exists(Path.Combine(folder, "portable.txt")), "/S installs, standard");
        Expect(NxmCommand() == null, "/nonxm: Nexus links are not taken");
        Expect(Silent("/silent", "/dir=" + folder, "/nodesktop", "/nostartmenu", "/nonxm") == 0 && (bool)Call("IsRevampedInstallation", folder), "the same command on it: an update");
        vcAnswer = "Visual C++ unavailable";
        try
        {
            Expect(Silent("/S", "/dir=" + folder, "/nodesktop", "/nostartmenu", "/nonxm", "/launch") == 3 &&
                File.Exists(Path.Combine(folder, "ModOrganizer.exe")), "missing Visual C++ leaves installed files and returns 3");
        }
        finally { vcAnswer = null; }
        Expect(Silent("/S", "/dir=" + folder, "/nodesktop", "/nostartmenu", "/nonxm") == 0, "retry with Visual C++ installed returns 0");
        Expect(Silent("/verysilent", "-dir=" + folder) == 2, "-dir= is not a switch it knows");
        Expect(Silent("/S", "--target", P("silent", "by target"), "/nodesktop", "/nostartmenu") == 0 && File.Exists(Path.Combine(P("silent", "by target"), "ModOrganizer.exe")), "--target names the folder, as /dir= does");
        Expect(Silent("/S", "--uninstall", P("silent", "by target"), "/removeall", "/keepdata") == 2 && Silent("/S", "--uninstall", P("silent", "by target")) == 0, "--uninstall names the folder and means an uninstall");
        string withShortcuts = P("silent", "shortcuts");
        Expect(Silent("/S", "/D=" + withShortcuts, "/launch") == 0 && shelled.Count == 1 && shelled[0].StartsWith(Path.Combine(withShortcuts, "ModOrganizer.exe")) &&
            File.Exists(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "MO2 Revamped - " + (string)Call("TargetKey", withShortcuts) + ".lnk")) || File.Exists(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "MO2 Revamped.lnk")), "shortcuts by default, /launch opens MO2 through the shell");
        shellResult = false;
        Expect(Silent("/S", "/dir=" + withShortcuts, "/launch") == 0, "MO2 that couldn't be opened is said, the install worked");
        shellResult = true;
        Expect(Silent("/S", "/isolated", "/dir=" + P("silent", "er"), "/nodesktop", "/nostartmenu") == 0 && File.Exists(Path.Combine(P("silent", "er"), "eldenring-only.portable")), "/isolated: the Elden Ring edition, portable");
        string kept = P("silent", "kept");
        Write(Path.Combine(kept, "portable.txt"), "");
        Write(Path.Combine(kept, "mods", "A", "a.esp"), "mine");
        Expect(Silent("/S", "/dir=" + kept, "/nodesktop", "/nostartmenu") == 0 && File.Exists(Path.Combine(kept, "ModOrganizer.exe")) && Text(Path.Combine(kept, @"mods\A\a.esp")) == "mine", "a folder that kept its data: portable again, data untouched");

        // a setup older than what is installed
        version.SetValue(null, "1.0.0");
        Expect(Silent("/S", "/dir=" + folder) == 1 && Text(Path.Combine(folder, "ModOrganizer.exe")) == Content("2.0.0", "ModOrganizer.exe"), "an older setup doesn't touch a newer installation: 1");
        version.SetValue(null, "2.0.0");

        // uninstall: what it refuses, then what it does
        Expect(Silent("/S", "/uninstall", "/dir=" + folder, "/removeall") == 2 && Silent("/S", "/uninstall", "/dir=" + folder, "/removeappdata") == 2, "a standard installation: /removeall asks for /removeappdata by name");
        Expect(Silent("/S", "/uninstall", "/dir=" + kept, "/removeall", "/removeappdata") == 2, "/removeappdata is only for a standard installation");
        string unins = Path.Combine(folder, "unins000.exe");
        log.WriteLine("  [info] an uninstall of what isn't there: exit " + Silent("/S", "/uninstall", "/dir=" + P("silent", "nothing")));
        // run from inside the folder it removes: through a copy, whose exit code it gives back
        hostPathValue = unins;
        ProvideWorker();
        startExit = 5;
        Expect(Silent("/S", "/uninstall", "/dir=" + folder, "/removeall", "/removeappdata", "/forceclose") == 5 && started.Count == 2 && Contains(started[0].Arguments, "/from-copy") && Contains(started[0].Arguments, "/parent-pid=" + Process.GetCurrentProcess().Id) &&
            Contains(started[0].Arguments, "/removeall") && Contains(started[0].Arguments, "/removeappdata") && Contains(started[0].Arguments, "/forceclose") && File.Exists(Path.Combine(folder, "ModOrganizer.exe")), "from inside the folder: a copy does it, nothing changed here");
        started.Clear();
        startNull.Add(2);
        Expect(Silent("/S", "/uninstall", "/dir=" + folder) == 5 && started.Count == 2, "no helper for the copy: said, the uninstall goes on in it");
        started.Clear();
        startNull.Clear();
        startNull.Add(1);
        Expect(Silent("/S", "/uninstall", "/dir=" + folder) == 1, "a copy that can't start: 1");
        startNull.Clear();
        hostPathValue = null;
        // the copy: it holds the uninstaller that started it until that one exits
        File.Delete(unins);
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, unins);
        Process parent = Process.Start(new ProcessStartInfo(unins, "--sleep 20000") { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = folder });
        children.Add(parent);
        for (int attempt = 0; attempt < 100; attempt++) { try { using (Process look = Process.GetProcessById(parent.Id)) if (look.MainModule.FileName.Length > 0) break; } catch { } Thread.Sleep(50); }
        Expect(Silent("/S", "/uninstall", "/dir=" + folder, "/from-copy", "/parent-pid=" + parent.Id) == 0 && scheduled.Count > 0, "the copy removes the installation and leaves the running unins000.exe to a helper");
        parent.Kill();
        Call("HoldUninstaller", null, 0);
        Expect(Silent("/S", "/uninstall", "/dir=" + withShortcuts, "/from-copy", "/parent-pid=999999") == 0, "a parent that isn't there: said, the uninstall goes on");
        folder = P("silent", "again");
        Execute(Fresh(folder, "Portable"));
        string other = Path.Combine(folder, "other.exe");
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, other);
        Process stranger = Process.Start(new ProcessStartInfo(other, "--sleep 20000") { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = folder });
        children.Add(stranger);
        for (int attempt = 0; attempt < 100; attempt++) { try { using (Process look = Process.GetProcessById(stranger.Id)) if (look.MainModule.FileName.Length > 0) break; } catch { } Thread.Sleep(50); }
        Expect(Silent("/S", "/uninstall", "/dir=" + folder, "/from-copy", "/parent-pid=" + stranger.Id, "/removeall") != 2, "a parent that isn't an uninstaller is not held");
        stranger.Kill();
        Call("HoldUninstaller", null, 0);
        log.WriteLine("  [info] a portable installation, all its contents: exit " + Silent("/S", "/uninstall", "/dir=" + P("silent", "er"), "/removeall") + ", folder there: " + Directory.Exists(P("silent", "er")));
        Expect(Silent("/S", "/uninstall", "/dir=" + withShortcuts, "/keepdata") != 2, "/keepdata is accepted with /uninstall");
        // the engine failing: the exit code says it
        Expect(Silent("/S", "/dir=" + P("silent", "locked")) == 0, "one more installation");
        Directory.Delete(P("silent", "locked"), true);
        Write(P("silent", "locked"), "a file where the folder goes");
        Expect(Silent("/S", "/dir=" + P("silent", "locked")) == 1, "a folder that can't be made: 1");
        Call("HoldUninstaller", null, 0);
        version.SetValue(null, null);
    }

    // These checks use only the test's own files. The elevated branch receives
    // a user-owned stand-in for Program Files, even on an administrator run.
    private static void BkProtectedStaging()
    {
        SetWine(false);
        Type backend = SetupType("InstallerBackend"), diag = SetupType("SetupDiagnostics");
        FieldInfo current = StaticField(diag, "CurrentLog");
        object previous = current.GetValue(null);
        string programFiles = P("stage", "ProgramFiles");
        UserOwnedFolder(programFiles);
        string rules = OwnerAndAccess(programFiles);
        string requested = Path.Combine(programFiles, "MO2 Revamped Setup");
        try
        {
            CallOn(diag, "Initialize", new object[] { new string[0] });
            string priorLog = (string)Prop(diag, "CurrentPath");
            string priorText = Text(priorLog);
            folderOverride[Environment.SpecialFolder.ProgramFiles] = programFiles;
            elevated = true;
            Expect(Call("PrepareProtectedFolder", requested) != null && !Directory.Exists(requested) && OwnerAndAccess(programFiles) == rules,
                "an untrusted Program Files stays unchanged");
            Exception error = ThrowsOn(backend, "CreateWorkFolder");
            Expect(error is InvalidOperationException && !Directory.Exists(requested), "no work folder or fallback on a refused root");
            CallOn(diag, "Initialize", new object[] { new string[0] });
            Expect(Contains(priorText, "Installer session started") && (string)Prop(diag, "CurrentPath") == "" && !Directory.Exists(requested),
                "diagnostics clear the previous session and wait for protected folder preparation");
            CallOn(diag, "InitializeOnFirstWrite", new object[] { new string[0] });
            CallOn(diag, "Info", "deferred on a refused root");
            Expect((string)Prop(diag, "CurrentPath") == "" && !Directory.Exists(requested) && Text(priorLog) == priorText,
                "deferred diagnostics respect the same refusal without appending to the previous log");
        }
        finally
        {
            elevated = false;
            folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);
            CallOn(diag, "InitializeOnFirstWrite", new object[] { null });
            current.SetValue(null, previous);
        }
        BkQtRetention();
        BkVcRetention();
    }

    // Request access to an existing object without modifying it. Require a
    // sharing violation specifically, never a missing file or an ACL error.
    private const uint WriteDataAccess = 2, DeleteAccess = 0x10000;
    private const int SharingViolation = 32;
    private static int OpenAccessError(string path, uint access)
    {
        if (!Inside(path)) Abort("access check outside the test folder");
        using (var handle = CreateFile(path, access, 7, IntPtr.Zero, 3, BackupSemantics, IntPtr.Zero))
            return handle.IsInvalid ? Marshal.GetLastWin32Error() : 0;
    }

    private static bool HeldForReading(string path)
    {
        return OpenAccessError(path, WriteDataAccess) == SharingViolation && OpenAccessError(path, DeleteAccess) == SharingViolation;
    }

    [DllImport("kernel32.dll")]
    private static extern bool GetHandleInformation(IntPtr handle, out uint flags);

    private static string InheritedName(string value)
    {
        long handle;
        uint flags;
        if (!Int64.TryParse(value, out handle) || !GetHandleInformation(new IntPtr(handle), out flags) || (flags & 1) == 0) return null;
        // The launcher owns the handle. Borrow it only for the name check.
        using (var borrowed = new SafeFileHandle(new IntPtr(handle), false))
            return Path.GetFileName((string)CallOn(SetupType("SafeFiles"), "FinalPath", borrowed));
    }

    private static void BkQtRetention()
    {
        Type backend = SetupType("InstallerBackend");
        FieldInfo start = StaticField(backend, "StartProcess");
        object previous = start.GetValue(null);
        hostPathValue = Write(P("stage", "setup.exe"), "setup");
        ProvideWorker();
        resources[ZipName] = resources[ErZipName] = new byte[] { 1 };
        resources["Mo2RevampedSetup.icon.ico"] = new byte[] { 2 };
        resources["Mo2RevampedSetup.qt-runtime.zip"] = ZipOf("MO2RevampedSetupQt.exe", "window", "Qt6Core.dll", "core", "platforms/qwindows.dll", "plugin");
        string folder = null;
        try
        {
            start.SetValue(null, new Func<ProcessStartInfo, Process>(delegate (ProcessStartInfo info)
            {
                folder = info.WorkingDirectory;
                if (!Inside(folder) || !Inside(info.FileName)) Abort("unexpected Qt staging location");
                string core = Path.Combine(folder, "Qt6Core.dll"), plugins = Path.Combine(folder, "platforms");
                string plugin = Path.Combine(plugins, "qwindows.dll");
                string worker = Path.Combine(folder, "MO2RevampedWorker.exe");
                Expect(Text(info.FileName) == "window" && HeldForReading(info.FileName), "the Qt executable is held at startup");
                Expect(Text(core) == "core" && HeldForReading(core) && Text(plugin) == "plugin" && HeldForReading(plugin),
                    "the Qt library and its nested plugin are held at startup");
                Expect(File.ReadAllBytes(worker).SequenceEqual(resources["Mo2RevampedSetup.worker.exe"]) && HeldForReading(worker),
                    "the verified worker is held at startup");
                Expect(OpenAccessError(folder, DeleteAccess) == SharingViolation && OpenAccessError(plugins, DeleteAccess) == SharingViolation,
                    "the workspace and plugin directory are held at startup");
                List<string> args = WindowsArguments(info.Arguments);
                var locks = args.Where((arg, i) => i > 0 && args[i - 1] == "--host-lock").ToList();
                var inherited = new HashSet<string>(locks.Select(InheritedName), StringComparer.OrdinalIgnoreCase);
                string[] required = { folder, plugins, info.FileName, core, plugin, worker };
                Expect(locks.Distinct().Count() == locks.Count && !inherited.Contains(null) && required.All(path => inherited.Contains(Path.GetFileName(path))),
                    "the window receives distinct inheritable locks for its files and directories");
                return null; // No child, so the parent must release everything and clean up.
            }));
            Exception error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { new string[0] });
            Expect(error is InvalidOperationException && folder != null && !Directory.Exists(folder),
                "all runtime handles released when the window fails to start");
        }
        finally { start.SetValue(null, previous); hostPathValue = null; }
    }

    // ---- the Qt window: its runtime is unpacked, started, and its folder cleaned up
    private static void ProvideWorker()
    {
        byte[] binary = new byte[] { 87, 111, 114, 107, 101, 114 };
        resources["Mo2RevampedSetup.worker.exe"] = binary;
        resources["Mo2RevampedSetup.worker.sha256"] = System.Text.Encoding.ASCII.GetBytes(HashOf(binary));
    }

    private static void BkQt()
    {
        Type backend = SetupType("InstallerBackend");
        string host = P("q", "host", "MO2RevampedSetup.exe");
        Directory.CreateDirectory(P("q", "host"));
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, host, true);
        hostPathValue = host;
        string work = Path.Combine(P("tmp"), "MO2 Revamped Setup");
        int baseline = Directory.Exists(work) ? Directory.GetDirectories(work).Length : 0;
        Func<int> leftovers = () => (Directory.Exists(work) ? Directory.GetDirectories(work).Length : 0) - baseline;
        string[] none = new string[0];
        Expect(!(bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { none }) && started.Count == 0, "a setup without the window inside: false");
        resources["Mo2RevampedSetup.qt-runtime.zip"] = ZipOf("other.txt", "x");
        Exception error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { none });
        Expect(error is FileNotFoundException && leftovers() == 0 && started.Count == 0, "a runtime without the window's program: said, the folder removed");

        resources["Mo2RevampedSetup.qt-runtime.zip"] = ZipOf("MO2RevampedSetupQt.exe", "x", "plugins\\a.txt", "y");
        ProvideWorker();
        resources["Mo2RevampedSetup.payload.zip"] = new byte[] { 4, 5, 6 };
        resources["Mo2RevampedSetup.eldenring-payload.zip"] = new byte[] { 7, 8, 9 };
        resources["Mo2RevampedSetup.worker.exe"][0] = 0;
        error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { none });
        Expect(error is InvalidDataException && started.Count == 0 && leftovers() == 0, "a worker checksum mismatch prevents startup and leaves no files");
        ProvideWorker();
        resources["Mo2RevampedSetup.icon.ico"] = new byte[] { 1, 2, 3 };
        Environment.SetEnvironmentVariable("QT_TEST_PLUGIN_PATH", "evil");
        Environment.SetEnvironmentVariable("qml_import_path", "evil");
        Environment.SetEnvironmentVariable("MY_OTHER_VARIABLE", "stays");
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { none }), "the window starts");
        Environment.SetEnvironmentVariable("QT_TEST_PLUGIN_PATH", null);
        Environment.SetEnvironmentVariable("qml_import_path", null);
        Environment.SetEnvironmentVariable("MY_OTHER_VARIABLE", null);
        ProcessStartInfo window = started[0];
        List<string> arguments = WindowsArguments(window.Arguments);
        Expect(window.FileName.EndsWith("MO2RevampedSetupQt.exe") && File.Exists(window.FileName) && File.Exists(Path.Combine(Path.GetDirectoryName(window.FileName), @"plugins\a.txt")) && !File.Exists(Path.Combine(Path.GetDirectoryName(window.FileName), "qt-runtime.zip")), "the runtime is unpacked, its archive removed");
        string worker = arguments[arguments.IndexOf("--host") + 1];
        string workFolder = Path.GetDirectoryName(window.FileName);
        Expect(PathsEqual(worker, Path.Combine(workFolder, "MO2RevampedWorker.exe")) && !PathsEqual(worker, host) &&
            File.ReadAllBytes(worker).SequenceEqual(resources["Mo2RevampedSetup.worker.exe"]) && arguments.Contains("--language") &&
            arguments.Contains("--icon") && arguments.Contains("--host-lock") && !arguments.Contains("--fixed-mode"),
            "the Qt host is the embedded worker held in the private work folder");
        foreach (string zip in new[] { "payload.zip", "eldenring-payload.zip" })
            Expect(File.ReadAllBytes(Path.Combine(workFolder, zip)).SequenceEqual(resources["Mo2RevampedSetup." + zip]), "staged data matches " + zip);
        Expect(File.ReadAllBytes(arguments[arguments.IndexOf("--icon") + 1]).SequenceEqual(new byte[] { 1, 2, 3 }), "the icon is the embedded one");
        Expect(!window.EnvironmentVariables.ContainsKey("QT_TEST_PLUGIN_PATH") && !window.EnvironmentVariables.ContainsKey("qml_import_path") && window.EnvironmentVariables.ContainsKey("MY_OTHER_VARIABLE"), "no Qt or QML setting of the user's environment");
        Expect(started.Count == 2 && started[1].FileName.EndsWith("powershell.exe") && leftovers() == 1, "a helper deletes the folder when the window closes");
        started.Clear();

        // no embedded icon: the setup's own; without a setup file to hold, no window starts
        resources.Remove("Mo2RevampedSetup.icon.ico");
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { none }) && WindowsArguments(started[0].Arguments).Contains("--icon"), "no embedded icon: the setup's own");
        started.Clear();
        int before = leftovers();
        hostPathValue = P("q", "host", "gone.exe");
        error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { none });
        Expect(error is FileNotFoundException && started.Count == 0 && leftovers() == before, "a setup file that can't be held: said, no window or work folder started");
        started.Clear();
        hostPathValue = host;

        // the window doesn't start: said, the folder removed
        before = leftovers();
        startNull.Add(1);
        error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { none });
        Expect(error is InvalidOperationException && leftovers() == before, "no window: an error, the folder removed");
        started.Clear();
        startNull.Clear();
        // no helper: the setup waits for the window, then cleans up itself
        startNull.Add(2);
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { none }) && leftovers() == before, "no helper: the setup waits for the window and removes the folder");
        started.Clear();
        startNull.Clear();

        // an uninstaller inside the folder it removes runs from a copy
        string target = P("q", "installed");
        Directory.CreateDirectory(target);
        string unins = Path.Combine(target, "unins000.exe");
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, unins, true);
        hostPathValue = unins;
        Environment.CurrentDirectory = P("q");
        CallOn(backend, "LeaveStartDirectory");
        Expect(String.Equals(Environment.CurrentDirectory, Environment.SystemDirectory, StringComparison.OrdinalIgnoreCase), "the process leaves where it was started");
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { new[] { "--uninstall", "installed" } }), "an uninstaller in the folder it removes starts the window");
        arguments = WindowsArguments(started[0].Arguments);
        string copied = arguments[arguments.IndexOf("--host") + 1];
        Expect(copied.EndsWith("MO2RevampedUninstall.exe") && !PathsEqual(copied, unins) && File.Exists(copied) && arguments.Contains("--host-lock") &&
            arguments[arguments.IndexOf("--fixed-mode") + 1] == "uninstall" && PathsEqual(arguments[arguments.IndexOf("--target") + 1], target), "from a copy in the work folder, for the folder named (relative to where it was started)");
        Expect(File.ReadAllBytes(copied).SequenceEqual(resources["Mo2RevampedSetup.worker.exe"]) &&
            !File.Exists(Path.Combine(Path.GetDirectoryName(copied), "payload.zip")), "uninstall uses the embedded worker without staging the payload");
        started.Clear();
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { new[] { "--restore", target } }) && WindowsArguments(started[0].Arguments).Contains("restore"), "--restore: the window in restore mode");
        started.Clear();
        startNull.Add(2);
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { new[] { "--uninstall", target } }) && started.Count == 2, "no helper: the copy stays for the next setup to remove");
        started.Clear();
        startNull.Clear();
        // an uninstaller that can't be held never starts an unpinned window
        using (new FileStream(unins, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { new[] { "--uninstall", target } });
            Expect(error is IOException && started.Count == 0, "an uninstaller that can't be held: said, no window started");
        }
        // A packaging conflict must not fall back to running from the target.
        before = leftovers();
        resources["Mo2RevampedSetup.qt-runtime.zip"] = ZipOf("MO2RevampedSetupQt.exe", "x", "MO2RevampedUninstall.exe", "occupied");
        error = ThrowsOn(backend, "TryLaunchQtInstaller", new object[] { new[] { "--uninstall", target } });
        Expect(error is IOException && started.Count == 0 && leftovers() == before, "the work copy could not be made: no window, work folder removed");
        using (new FileStream(unins, FileMode.Open, FileAccess.Read, FileShare.None)) { }
        started.Clear();
        hostPathValue = null;
        Environment.CurrentDirectory = P();
        string startFolder = P("q", "start");
        Directory.CreateDirectory(startFolder);
        Environment.CurrentDirectory = startFolder;
        CallOn(backend, "LeaveStartDirectory");
        Expect((string)CallOn(backend, "FullPathFromStart", "sub\\x") == Path.Combine(startFolder, @"sub\x") && (string)CallOn(backend, "FullPathFromStart", "  ") == "" && (string)CallOn(backend, "FullPathFromStart", "\"" + P("q") + "\"") == P("q"), "relative paths are taken from where the setup was started");
        Environment.CurrentDirectory = P();
    }

    // ---- the protected copy Windows' entry runs (see SetupEngine.InstallProtectedUninstaller)
    private static void BkProtectedUninstaller()
    {
        Type backend = SetupType("InstallerBackend");
        Package(false, "2.0.0", Release2);
        Package(true, "2.0.0", Release2);
        // its window: from a copy in the work folder, as for an uninstaller inside the installation
        string target = P("pq", "window");
        Expect((bool)Get(Execute(Fresh(target, "Portable")), "Success"), "an installation");
        string copy = (string)Call("ProtectedUninstallerPath", target);
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, copy, true);
        hostPathValue = copy;
        ProvideWorker();
        resources["Mo2RevampedSetup.qt-runtime.zip"] = ZipOf("MO2RevampedSetupQt.exe", "x");
        Expect((bool)CallOn(backend, "TryLaunchQtInstaller", new object[] { new[] { "--uninstall", target } }), "the protected uninstaller opens the window");
        List<string> arguments = WindowsArguments(started[0].Arguments);
        string host = arguments[arguments.IndexOf("--host") + 1];
        Expect(host.EndsWith("MO2RevampedUninstall.exe") && !PathsEqual(host, copy) && File.Exists(host) && arguments[arguments.IndexOf("--fixed-mode") + 1] == "uninstall" &&
            PathsEqual(arguments[arguments.IndexOf("--target") + 1], target), "it runs from a copy in the work folder, so the uninstall can remove it: " + host);
        started.Clear();
        hostPathValue = null;
        // an elevated setup's cleanup of old work folders never takes the uninstallers
        elevated = true;
        string uninstallers = Path.GetDirectoryName(Path.GetDirectoryName(copy));
        Directory.SetLastWriteTimeUtc(uninstallers, DateTime.UtcNow.AddDays(-3));
        CallOn(backend, "RemoveWorkFolder", (string)CallOn(backend, "CreateWorkFolder"));
        elevated = false;
        Expect(File.Exists(copy), "an elevated setup's cleanup of old work folders leaves the uninstallers");
        // a silent run of Windows' entry: it uninstalls itself, starts no copy, and its folder goes
        hostPathValue = copy;
        Expect(Silent("/S", "--uninstall", target) == 0 && started.Count == 0 && !File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !Directory.Exists(Path.GetDirectoryName(copy)),
            "the silent run from the protected copy: no copy started, uninstalled, its folder removed");
        hostPathValue = null;
    }
}
