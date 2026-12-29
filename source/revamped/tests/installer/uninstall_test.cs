// MO2 Revamped: the installer's uninstall (not shipped). What goes and what an
// instance keeps (protected paths, leftovers, the whole folder or only MO2's),
// the folders it refuses (a drive, Windows' and the user's, through a link),
// MO2 without an install record, dead shortcuts and nxm:// links, nxmhandler.ini.
//
// Everything runs on folders and a registry key of its own: SetupEngine's
// seams (FolderPath, KnownFolderPath, RegistryBase, ProcessesNamed, ...) are set
// before anything of it is called, and BeforeChange ends the run (exit 3) before
// any change outside them, so a call that would reach the real system can't.
// The installer's sources are compiled into a library beside this program; its
// functions are called one by one. Build and run: coverage.ps1 -Only own in ..\cpp.
using System;
using System.Collections;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

// install_test.exe is this program with install_test.cs and INSTALL_TEST: the same
// seams and guard, its own folder and key, the install's groups instead
internal static partial class UninstallTest
{
#if INSTALL_TEST
    private const string Name = "install";
#else
    private const string Name = "uninstall";
#endif
    private static int passed, failed;
    private static StreamWriter log;
    private static Assembly setup;
    private static Type engine;
    private static string root;
    private static RegistryKey registry;
    private static string registryName;
    private static readonly List<Delegate> seams = new List<Delegate>();
    private static readonly Dictionary<Environment.SpecialFolder, string> folderOverride = new Dictionary<Environment.SpecialFolder, string>();
    private static readonly Dictionary<string, Func<Process[]>> processes = new Dictionary<string, Func<Process[]>>(StringComparer.OrdinalIgnoreCase);
    private static readonly List<string> denied = new List<string>();
    private static readonly List<Process> children = new List<Process>();
    private static bool elevated;
    private static string sessionUser, sessionDomain;
    private static bool registryThrows, registryReadOnly;
    private static object manifest;
    private static bool manifestThrows;
    private static bool scheduleResult = true;
    private static readonly List<string> scheduled = new List<string>();
    private static IntPtr job;

    private static readonly Guid OneDrive = new Guid("A52BBA46-E9E1-435F-B3D9-28DAA648C0F6");
    private static readonly Guid Music = new Guid("4BD8D571-6D19-48D3-BE97-422220080E43");

    // ---- the guard: nothing changes outside the test's own folder and key
    private static void Guard(string what, string path)
    {
        string why = null;
        if (!SeamsInPlace()) why = "a seam was replaced";
        else if (what == "registry") { if (path == null || !path.StartsWith(registryName + "\\", StringComparison.OrdinalIgnoreCase)) why = "outside the test key"; }
        else if (what == "delete" || what == "write" || what == "attributes" || what == "permissions" || what == "kill" || what == "close") { if (!Inside(path)) why = "outside the test folder"; }
        else why = "never in a test";
        if (why != null) Abort(what + " '" + path + "': " + why);
    }

    private static void Abort(string message)
    {
        try { log.WriteLine("ABORT " + message); log.WriteLine(Environment.StackTrace); log.Flush(); } catch { }
        Environment.Exit(3);
    }

    private static bool Inside(string path)
    {
        try { return !String.IsNullOrEmpty(path) && Path.GetFullPath(path).StartsWith(root + "\\", StringComparison.OrdinalIgnoreCase); }
        catch { return false; }
    }

    private static readonly string[] SeamNames = { "FolderPath", "KnownFolderPath", "RegistryBase", "ProcessesNamed", "ElevatedProcess", "SessionText", "ScheduleRunningUninstaller", "PackageManifest",
        "PayloadResource", "EnsureVcRuntime", "BeforeChange" };
    // the setup's packages by resource name (none: the uninstallers carry none)
    private static readonly Dictionary<string, byte[]> resources = new Dictionary<string, byte[]>();
    private static Stream ResourceFor(string name)
    {
        byte[] bytes;
        return resources.TryGetValue(name, out bytes) ? new MemoryStream(bytes, false) : null;
    }
    // Visual C++: what the setup's check answers (never Microsoft's installer)
    private static string vcAnswer;
    private static bool vcRestart;
    private static readonly List<bool> vcCalls = new List<bool>();
    private static string VcFor(bool needX86, Action<string> report, out bool restartNeeded)
    {
        vcCalls.Add(needX86);
        report("test: Visual C++");
        restartNeeded = vcRestart;
        return vcAnswer;
    }

    private static bool SeamsInPlace()
    {
        for (int i = 0; i < SeamNames.Length; i++)
            if (!ReferenceEquals(engine.GetField(SeamNames[i], BindingFlags.NonPublic | BindingFlags.Static).GetValue(null), seams[i])) return false;
        return true;
    }

    private static void InstallSeams()
    {
        Type manifestType = setup.GetType("Mo2RevampedSetup.PayloadManifest", true);
        Type manifestSeam = typeof(Func<,>).MakeGenericType(typeof(bool), manifestType);
        seams.Add(new Func<Environment.SpecialFolder, string>(FolderFor));
        seams.Add(new Func<Guid, string>(KnownFolderFor));
        seams.Add(new Func<RegistryHive, RegistryView, RegistryKey>(RegistryFor));
        seams.Add(new Func<string, Process[]>(ProcessesFor));
        seams.Add(new Func<bool>(() => elevated));
        seams.Add(new Func<int, string>(SessionFor));
        seams.Add(new Func<string, string, string, string, bool>(Schedule));
        seams.Add(Delegate.CreateDelegate(manifestSeam, typeof(UninstallTest).GetMethod("ManifestFor", BindingFlags.NonPublic | BindingFlags.Static).MakeGenericMethod(manifestType)));
        seams.Add(new Func<string, Stream>(ResourceFor));
        seams.Add(Delegate.CreateDelegate(engine.GetNestedType("RuntimeCheck", BindingFlags.NonPublic), typeof(UninstallTest).GetMethod("VcFor", BindingFlags.NonPublic | BindingFlags.Static)));
        seams.Add(new Action<string, string>(Guard));
        // Wine: answered here, never read from this PC
        setup.GetType("Mo2RevampedSetup.WineHost", true).GetField("running", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, (bool?)false);
        // the guard last: from then on every change is checked
        for (int i = 0; i < SeamNames.Length; i++)
            engine.GetField(SeamNames[i], BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, seams[i]);
        if (!SeamsInPlace()) Abort("the seams did not take");
    }

    private static int folderCalls, folderThrowAt;
    private static bool sessionThrows;

    private static string FolderFor(Environment.SpecialFolder folder)
    {
        if (folderThrowAt > 0 && ++folderCalls == folderThrowAt) throw new InvalidOperationException("test: no folder this time");
        string path;
        if (folderOverride.TryGetValue(folder, out path))
        {
            if (path == "throw") throw new InvalidOperationException("test: no folder");
            return path;
        }
        return Path.Combine(root, "sys", folder.ToString());
    }

    private static bool usersThrows;
    private static readonly Guid UsersFolder = new Guid("0762D272-C50A-4BB0-A382-697DCD729B80");

    private static string KnownFolderFor(Guid id)
    {
        if (id == UsersFolder && usersThrows) throw new InvalidOperationException("test: no Users folder");
        if (id == OneDrive) return null;
        if (id == Music) throw new InvalidOperationException("test: no known folder");
        return Path.Combine(root, "known", id.ToString("N").Substring(0, 8));
    }

    private static RegistryKey RegistryFor(RegistryHive hive, RegistryView view)
    {
        if (registryThrows) throw new InvalidOperationException("test: no registry");
        string name = hive + "-" + view;
        registry.CreateSubKey(name).Dispose();
        return registry.OpenSubKey(name, !registryReadOnly);
    }

    private static Process[] ProcessesFor(string name)
    {
        Func<Process[]> make;
        return processes.TryGetValue(name, out make) ? make() : new Process[0];
    }

    private static string SessionFor(int infoClass)
    {
        if (sessionThrows) throw new InvalidOperationException("test: no session");
        if (infoClass == 5) return sessionUser ?? Environment.UserName;
        if (infoClass == 7) return sessionDomain ?? Environment.UserDomainName;
        return null;
    }

    private static bool Schedule(string destination, string backup, string emptyDirectory, string stopAt)
    {
        if (!Inside(destination)) Abort("scheduling '" + destination + "'");
        scheduled.Add(destination);
        return scheduleResult;
    }

    private static T ManifestFor<T>(bool eldenRingOnly)
    {
        if (manifestThrows || eldenRingOnly) throw new InvalidOperationException("test: no package list");
        return (T)manifest;
    }

    // ---- reflection
    private static object Call(string name, params object[] args)
    {
        foreach (MethodInfo method in engine.GetMethods(BindingFlags.NonPublic | BindingFlags.Public | BindingFlags.Static))
        {
            if (method.Name != name || method.GetParameters().Length != args.Length) continue;
            try { return method.Invoke(null, args); }
            catch (TargetInvocationException error) { throw error.InnerException; }
        }
        throw new MissingMethodException(name);
    }

    private static Exception Throws(string name, params object[] args)
    {
        try { Call(name, args); }
        catch (Exception error) { return error; }
        return null;
    }

    private static object New(string type)
    {
        return Activator.CreateInstance(setup.GetType("Mo2RevampedSetup." + type, true), true);
    }

    private static void Set(object target, string name, object value)
    {
        Type type = target.GetType();
        FieldInfo field = type.GetField(name);
        if (field != null) { field.SetValue(target, value); return; }
        type.GetProperty(name).SetValue(target, value, null);
    }

    private static object Get(object target, string name)
    {
        Type type = target.GetType();
        FieldInfo field = type.GetField(name);
        return field != null ? field.GetValue(target) : type.GetProperty(name).GetValue(target, null);
    }

    private static IList ListOf(string type)
    {
        return (IList)Activator.CreateInstance(typeof(List<>).MakeGenericType(setup.GetType("Mo2RevampedSetup." + type, true)));
    }

    private static List<string> Strings(object value) { return (List<string>)value; }

    // ---- files
    private static string P(params string[] parts) { return Path.Combine(root, Path.Combine(parts)); }

    // SafeFiles can create deep backups even when the system's long-path
    // policy is off. The test must also be able to populate and remove them.
    private static string ExtendedPath(string path)
    {
        if (path.StartsWith(@"\\?\", StringComparison.Ordinal)) return path;
        string full = Path.GetFullPath(path);
        return full.StartsWith(@"\\", StringComparison.Ordinal)
            ? @"\\?\UNC\" + full.Substring(2) : @"\\?\" + full;
    }

    private static string Write(string path, string text)
    {
        string file = path.Length >= 260 ? ExtendedPath(path) : path;
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        File.WriteAllText(file, text);
        return path;
    }

    private static string Hash(string path)
    {
        using (FileStream stream = File.OpenRead(path))
        using (SHA256 sha = SHA256.Create())
            return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "");
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateFile(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool DeviceIoControl(SafeFileHandle device, uint code, byte[] input, int inputSize, IntPtr output, int outputSize, out int returned, IntPtr overlapped);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateSymbolicLink(string link, string target, int flags);
    [StructLayout(LayoutKind.Sequential)]
    private struct FileBasicInfo { public long CreationTime, LastAccessTime, LastWriteTime, ChangeTime; public uint FileAttributes; }
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetFileInformationByHandle(SafeFileHandle file, int infoClass, ref FileBasicInfo info, int size);

    private const uint OpenReparsePoint = 0x00200000, BackupSemantics = 0x02000000;

    private static void Junction(string link, string target)
    {
        Directory.CreateDirectory(link);
        string full = Path.GetFullPath(target);
        byte[] substitute = Encoding.Unicode.GetBytes(@"\??\" + full), print = Encoding.Unicode.GetBytes(full);
        int paths = substitute.Length + 2 + print.Length + 2;
        byte[] buffer = new byte[16 + paths];
        BitConverter.GetBytes(0xA0000003u).CopyTo(buffer, 0);
        BitConverter.GetBytes((ushort)(8 + paths)).CopyTo(buffer, 4);
        BitConverter.GetBytes((ushort)0).CopyTo(buffer, 8);
        BitConverter.GetBytes((ushort)substitute.Length).CopyTo(buffer, 10);
        BitConverter.GetBytes((ushort)(substitute.Length + 2)).CopyTo(buffer, 12);
        BitConverter.GetBytes((ushort)print.Length).CopyTo(buffer, 14);
        substitute.CopyTo(buffer, 16);
        print.CopyTo(buffer, 16 + substitute.Length + 2);
        // shared (7): an antivirus or the indexer may be looking at the new folder
        using (SafeFileHandle handle = CreateFile(link, 0x40000000, 7, IntPtr.Zero, 3, BackupSemantics | OpenReparsePoint, IntPtr.Zero))
        {
            if (handle.IsInvalid) throw new Win32Exception();
            int returned;
            if (!DeviceIoControl(handle, 0x000900A4, buffer, buffer.Length, IntPtr.Zero, 0, out returned, IntPtr.Zero)) throw new Win32Exception();
        }
    }

    // a file symbolic link (developer mode or the privilege); false when Windows won't
    private static bool Symlink(string link, string target)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(link));
        return CreateSymbolicLink(link, target, 0x2);
    }

    // the attributes of the link itself, not of what it points to
    private static void SetOwnAttributes(string path, FileAttributes attributes)
    {
        using (SafeFileHandle handle = CreateFile(path, 0x100, 7, IntPtr.Zero, 3, BackupSemantics | OpenReparsePoint, IntPtr.Zero))
        {
            if (handle.IsInvalid) throw new Win32Exception();
            FileBasicInfo info = new FileBasicInfo { FileAttributes = (uint)attributes };
            if (!SetFileInformationByHandle(handle, 0, ref info, Marshal.SizeOf(typeof(FileBasicInfo)))) throw new Win32Exception();
        }
    }

    // owned by Administrators, only they and SYSTEM change it, users read (the test runs elevated)
    private static void SecureLikeProgramFiles(string directory)
    {
        Directory.CreateDirectory(directory);
        DirectorySecurity security = new DirectorySecurity();
        security.SetAccessRuleProtection(true, false);
        security.SetOwner(new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null));
        InheritanceFlags inherited = InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit;
        foreach (WellKnownSidType account in new[] { WellKnownSidType.BuiltinAdministratorsSid, WellKnownSidType.LocalSystemSid })
            security.AddAccessRule(new FileSystemAccessRule(new SecurityIdentifier(account, null), FileSystemRights.FullControl, inherited, PropagationFlags.None, AccessControlType.Allow));
        security.AddAccessRule(new FileSystemAccessRule(new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null), FileSystemRights.ReadAndExecute, inherited, PropagationFlags.None, AccessControlType.Allow));
        Directory.SetAccessControl(directory, security);
    }

    // a folder handle without delete sharing: Windows can't remove the folder while it is open
    private static SafeFileHandle HoldFolder(string directory)
    {
        SafeFileHandle handle = CreateFile(directory, 0x80000000, 3, IntPtr.Zero, 3, BackupSemantics, IntPtr.Zero);
        if (handle.IsInvalid) throw new Win32Exception();
        return handle;
    }

    // a file open without delete sharing: it can't be deleted
    private static FileStream Lock(string path) { return new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read); }

    private static void Deny(string directory)
    {
        DirectorySecurity security = Directory.GetAccessControl(directory);
        security.AddAccessRule(new FileSystemAccessRule(WindowsIdentity.GetCurrent().User, FileSystemRights.ListDirectory, AccessControlType.Deny));
        Directory.SetAccessControl(directory, security);
        denied.Add(directory);
    }

    private static void Allow(string directory)
    {
        DirectorySecurity security = Directory.GetAccessControl(directory);
        security.RemoveAccessRule(new FileSystemAccessRule(WindowsIdentity.GetCurrent().User, FileSystemRights.ListDirectory, AccessControlType.Deny));
        Directory.SetAccessControl(directory, security);
        denied.Remove(directory);
    }

    private static void Shortcut(string link, string target)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(link));
        setup.GetType("Mo2RevampedSetup.ShellLink", true).GetMethod("Create", BindingFlags.Public | BindingFlags.Static)
            .Invoke(null, new object[] { link, target, Path.GetDirectoryName(target), "test", target, 0 });
    }

    // the test program itself, copied to a folder as ModOrganizer.exe, waits there
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr CreateJobObject(IntPtr security, string name);
    [DllImport("kernel32.dll")]
    private static extern bool SetInformationJobObject(IntPtr job, int infoClass, byte[] info, int size);
    [DllImport("kernel32.dll")]
    private static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);

    private static Process Sleeper(string folder, int milliseconds)
    {
        if (job == IntPtr.Zero)
        {
            job = CreateJobObject(IntPtr.Zero, null);
            // JOBOBJECT_EXTENDED_LIMIT_INFORMATION (x64): LimitFlags at 16, KILL_ON_JOB_CLOSE
            byte[] info = new byte[144];
            BitConverter.GetBytes(0x2000).CopyTo(info, 16);
            SetInformationJobObject(job, 9, info, info.Length);
        }
        string exe = Path.Combine(folder, "ModOrganizer.exe");
        Directory.CreateDirectory(folder);
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, exe, true);
        Process child = Process.Start(new ProcessStartInfo(exe, "--sleep " + milliseconds) { UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = folder });
        AssignProcessToJobObject(job, child.Handle);
        children.Add(child);
        // until Windows lists its modules (a process just started has none yet)
        for (int attempt = 0; attempt < 100 && milliseconds > 0; attempt++)
        {
            try { using (Process look = Process.GetProcessById(child.Id)) if (look.MainModule.FileName.Length > 0) break; }
            catch { }
            Thread.Sleep(100);
        }
        return child;
    }

    private static Func<Process[]> Running(Process process)
    {
        int id = process.Id;
        return () => { try { return new Process[] { Process.GetProcessById(id) }; } catch { return new Process[0]; } };
    }

    // ---- checks
    private static void Expect(bool ok, string what)
    {
        if (ok) { passed++; return; }
        failed++;
        log.WriteLine("FAIL " + what);
        log.Flush();
    }

    private static bool Has(IEnumerable<string> list, string value)
    {
        return list.Any(item => String.Equals(item.TrimEnd('\\'), value.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase));
    }

    private static bool Contains(string text, string part) { return text != null && text.IndexOf(part, StringComparison.Ordinal) >= 0; }

    private static int Main(string[] args)
    {
        // as the setup's Main does (InstallerBackend.EnableLongPaths), before any path is read
        AppContext.SetSwitch("Switch.System.IO.UseLegacyPathHandling", false);
        AppContext.SetSwitch("Switch.System.IO.BlockLongPaths", false);
        if (args.Length >= 2 && args[0] == "--sleep") { Thread.Sleep(Int32.Parse(args[1])); return args.Length > 2 ? Int32.Parse(args[2]) : 0; }
        // the stand-in for Microsoft's installer (VcRuntime.Run): waits and exits as the test says
        if (args.Length >= 1 && args[0] == "/install")
        {
            Thread.Sleep(Int32.Parse(Environment.GetEnvironmentVariable("MO2R_FAKE_SLEEP") ?? "0"));
            return Int32.Parse(Environment.GetEnvironmentVariable("MO2R_FAKE_EXIT") ?? "0");
        }
        log = new StreamWriter(args[1], false, new UTF8Encoding(false));
        int code = 1;
        Thread watchdog = new Thread(() => { Thread.Sleep(300000); Abort("still running after five minutes"); });
        watchdog.IsBackground = true;
        watchdog.Start();
        try
        {
            setup = Assembly.LoadFrom(args[2]);
            // the setup's own call, now that its assembly is there (the switches are set already)
            setup.GetType("Mo2RevampedSetup.InstallerBackend", true).GetMethod("EnableLongPaths", BindingFlags.NonPublic | BindingFlags.Static).Invoke(null, null);
            engine = setup.GetType("Mo2RevampedSetup.SetupEngine", true);
            setup.GetType("Mo2RevampedSetup.InstallerText", true).GetMethod("SetLanguage").Invoke(null, new object[] { "es" });
            // Only remove this run's key and folder in finally. Another test
            // may be using the same account and TEMP at the same time.
            string id = Guid.NewGuid().ToString("N");
            root = Path.GetFullPath(Path.Combine(Path.GetTempPath(), "mo2r-" + id.Substring(0, 20))).TrimEnd('\\');
            if (Directory.Exists(root)) { root = null; throw new IOException("Test folder already exists"); }
            Directory.CreateDirectory(root);
            registry = Registry.CurrentUser.CreateSubKey(@"Software\MO2R-" + Name + "-test-" + id);
            registryName = registry.Name;
            manifest = MakeManifest();
            InstallSeams();
            foreach (Environment.SpecialFolder folder in new[] { Environment.SpecialFolder.DesktopDirectory, Environment.SpecialFolder.StartMenu,
                Environment.SpecialFolder.ApplicationData, Environment.SpecialFolder.LocalApplicationData,
                Environment.SpecialFolder.CommonDesktopDirectory, Environment.SpecialFolder.CommonStartMenu })
                Directory.CreateDirectory(FolderFor(folder));
            // Program Files as Windows has it: the setup puts the uninstallers its entries run there
            SecureLikeProgramFiles(FolderFor(Environment.SpecialFolder.ProgramFiles));

#if INSTALL_TEST
            InstallGroups();
#else
            Run("paths", Paths);
            Run("boundaries", Boundaries);
            Run("empty folders", EmptyFolders);
            Run("folder contents", FolderContents);
            Run("links", Links);
            Run("instance paths", InstancePaths);
            Run("instance data", InstanceData);
            Run("leftovers", Leftovers);
            Run("kept and unknown", KeptAndUnknown);
            Run("global data", GlobalData);
            Run("running", RunningPrograms);
            Run("program files", ProgramFiles);
            Run("shortcuts", Shortcuts);
            Run("nxm", Nxm);
            Run("unregistered", Unregistered);
            Run("reverse", Reverse);
            Run("restore entry messages", RestoreEntryMessages);
            Run("shared saves", SharedSaves);
            Run("handle checks", HandleChecks);
#endif
            code = failed == 0 ? 0 : 1;
        }
        catch (Exception error)
        {
            failed++;
            log.WriteLine("FAIL unexpected: " + error);
        }
        finally
        {
            foreach (Process child in children) { try { if (!child.HasExited) child.Kill(); } catch { } }
            try { if (registry != null) { registry.Dispose(); Registry.CurrentUser.DeleteSubKeyTree(registryName.Substring("HKEY_CURRENT_USER\\".Length), false); } }
            catch (Exception error) { log.WriteLine("cleanup: " + error.Message); }
            try { if (root != null) RemoveTree(root); }
            catch (Exception error) { log.WriteLine("cleanup: " + error.Message); }
        }
        log.WriteLine(Name + "_test: " + passed + " passed, " + failed + " failed");
        log.Flush();
        log.Dispose();
        return code;
    }

    // what the install's groups set (install_test.cs)
    static partial void ResetInstall();

    private static void Run(string name, Action group)
    {
        try { group(); }
        catch (Exception error)
        {
            failed++;
            log.WriteLine("FAIL " + name + " threw: " + error);
        }
        foreach (string directory in denied.ToArray()) { try { Allow(directory); } catch { } }
        processes.Clear();
        folderOverride.Clear();
        elevated = false;
        sessionThrows = false;
        folderThrowAt = 0;
        sessionUser = sessionDomain = null;
        registryThrows = registryReadOnly = manifestThrows = usersThrows = false;
        scheduleResult = true;
        scheduled.Clear();
        resources.Clear();
        vcAnswer = null;
        vcRestart = false;
        vcCalls.Clear();
        ResetInstall();
        Call("HoldUninstaller", null, 0);
        log.Flush();
    }

    // the test's own folder, never through a link
    private static void RemoveTree(string directory)
    {
        directory = ExtendedPath(directory);
        foreach (string entry in Directory.GetFileSystemEntries(directory))
        {
            FileAttributes attributes = File.GetAttributes(entry);
            if ((attributes & FileAttributes.ReparsePoint) != 0)
            {
                if ((attributes & FileAttributes.ReadOnly) != 0) SetOwnAttributes(entry, FileAttributes.Normal);
                if ((attributes & FileAttributes.Directory) != 0) Directory.Delete(entry); else File.Delete(entry);
                continue;
            }
            if ((attributes & FileAttributes.ReadOnly) != 0) File.SetAttributes(entry, attributes & ~FileAttributes.ReadOnly);
            if ((attributes & FileAttributes.Directory) != 0) RemoveTree(entry); else File.Delete(entry);
        }
        Directory.Delete(directory);
    }

    private static object MakeManifest()
    {
        object list = New("PayloadManifest");
        IList files = ListOf("PayloadFile");
        foreach (string path in new[] { "plugins/shipped.dll", @"plugins\sub\shipped.py", "stylesheets/shipped.qss", @"vcruntime-wine\msvcp140.dll", "ModOrganizer.exe" })
        {
            object file = New("PayloadFile");
            Set(file, "Path", path);
            files.Add(file);
        }
        Set(list, "Files", files);
        return list;
    }

    // ---- 1. paths
    private static void Paths()
    {
        Expect((bool)Call("IsPathWithinDirectory", P("a", "b"), P("a")), "a folder below is within");
        Expect(!(bool)Call("IsPathWithinDirectory", P("a"), P("a")), "a folder is not within itself");
        Expect(!(bool)Call("IsPathWithinDirectory", P("ab"), P("a")), "a sibling with the same start is not within");
        Expect(!(bool)Call("IsPathWithinDirectory", "a|b", P("a")), "an invalid path is not within");
        Expect((string)Call("NormalizeCleanupDirectory", @"C:\") == @"C:\", "a drive keeps its backslash");
        Expect((string)Call("NormalizeCleanupDirectory", P("x") + "\\") == P("x"), "a folder loses its trailing backslash");
        Expect((bool)Call("IsProtectedCleanupBoundary", @"C:\", new HashSet<string>()), "a drive is a boundary");
        Expect((bool)Call("IsProtectedCleanupBoundary", "relative", new HashSet<string>()), "a path without a root is a boundary");
        Expect(!(bool)Call("IsProtectedCleanupBoundary", P("x"), new HashSet<string>()), "a plain folder is not");
        Expect((bool)Call("TouchesProtected", P("a"), new List<string> { P("a", "mods") }), "a folder holding a kept one touches it");
        Expect((bool)Call("TouchesProtected", P("a", "mods", "x"), new List<string> { P("a", "mods") }), "a file inside a kept one touches it");
        Expect(!(bool)Call("TouchesProtected", P("a", "b"), new List<string> { P("a", "mods") }), "a sibling doesn't");
        Expect(!(bool)Call("TouchesProtected", P("a"), null), "no kept folders: nothing touches");
        Expect((string)Call("CommandExecutable", "") == "", "no command: no program");
        Expect((string)Call("CommandExecutable", "\"C:\\x y\\nxm.exe\" \"%1\"") == @"C:\x y\nxm.exe", "a quoted program");
        Expect((string)Call("CommandExecutable", "\"\" %1") == "", "empty quotes: no program");
        Expect((string)Call("CommandExecutable", @"C:\x\nxm.exe %1") == @"C:\x\nxm.exe", "an unquoted program with an argument");
        Expect((string)Call("CommandExecutable", @" C:\x\nxm.exe ") == @"C:\x\nxm.exe", "an unquoted program alone");
        Expect((string)Call("DecodeQtIniValue", "\"C:\\\\Mods\\\\x\"") == @"C:\Mods\x", "quoted, with escaped backslashes");
        Expect((string)Call("DecodeQtIniValue", @"D:\x00e9t\xe9") == "D:\u00e9t\u00e9", "\\x escapes, four digits or fewer");
        Expect((string)Call("DecodeQtIniValue", @"a\tb\nc\rd\""e\") == "a\tb\nc\rd\"e\\", "the other escapes and a final backslash");
        Expect((string)Call("DecodeQtIniValue", new object[] { null }) == "", "no value");
        Expect((bool)Call("IsKnownMo2ProgramFile", "unins000.dat") && (bool)Call("IsKnownMo2ProgramFile", "unins000.msg") &&
            (bool)Call("IsKnownMo2ProgramFile", "Qt6Core.dll") && (bool)Call("IsKnownMo2ProgramFile", "Qt5Gui.dll") &&
            (bool)Call("IsKnownMo2ProgramFile", "uibase.dll"), "MO2's program files by name");
        Expect(!(bool)Call("IsKnownMo2ProgramFile", "unins.txt") && !(bool)Call("IsKnownMo2ProgramFile", "Qtnotes.txt") &&
            !(bool)Call("IsKnownMo2ProgramFile", "mine.dll") && !(bool)Call("IsKnownMo2ProgramFile", "unins001.dat") &&
            !(bool)Call("IsKnownMo2ProgramFile", "unins001.exe") && !(bool)Call("IsKnownMo2ProgramFile", "QtHelper.dll") &&
            !(bool)Call("IsKnownMo2ProgramFile", "Qt6notes.txt"),
            "other files are not: another program's uninstaller beside MO2's, a DLL that only starts with Qt");
        Expect((bool)Call("IsElevatedProcess") == new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator), "elevation as Windows says");
        Expect(PathsEqual((string)Call("RunningUninstaller"), Process.GetCurrentProcess().MainModule.FileName), "the running uninstaller is this program");
        Expect((int)Call("RunningUninstallerProcessId") == Process.GetCurrentProcess().Id, "and its process");
        Call("HoldUninstaller", P("held", "unins000.exe"), 42);
        Expect(PathsEqual((string)Call("RunningUninstaller"), P("held", "unins000.exe")) && (int)Call("RunningUninstallerProcessId") == 42, "a held uninstaller is the running one");
        Call("HoldUninstaller", null, 0);
        Expect(Call("OtherAccountWarning") == null, "the same account: no warning");
        sessionUser = "";
        Expect(Call("OtherAccountWarning") == null, "an unknown session user: no warning");
        sessionUser = "someone-else";
        string warning = (string)Call("OtherAccountWarning");
        Expect(Contains(warning, "someone-else") && Contains(warning, Environment.UserName), "another account: named in the warning");
    }

    private static bool PathsEqual(string a, string b)
    {
        return String.Equals(Path.GetFullPath(a).TrimEnd('\\'), Path.GetFullPath(b).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);
    }

    // ---- 2. protected boundaries and the folders an uninstall refuses
    private static void Boundaries()
    {
        HashSet<string> boundaries = (HashSet<string>)Call("GetProtectedCleanupBoundaries");
        Expect(boundaries.Contains(P("sys", "DesktopDirectory")) && boundaries.Contains(P("sys", "Windows")), "Windows' and the user's folders are boundaries");
        Expect(boundaries.Contains(P("known", "374de290")), "the known folders are boundaries");
        Expect(!boundaries.Any(b => b.StartsWith(P("known", "a52bba46"), StringComparison.OrdinalIgnoreCase)), "a known folder Windows doesn't have isn't");
        // Steam's folder and libraries
        Expect(((List<string>)Call("SteamLibraryFolders")).Count == 0, "no Steam: no libraries");
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey steam = user.CreateSubKey(@"Software\Valve\Steam"))
        {
            steam.SetValue("SteamPath", "");
            Expect(((List<string>)Call("SteamLibraryFolders")).Count == 0, "an empty Steam path: no libraries");
            steam.SetValue("SteamPath", P("steam").Replace('\\', '/'));
            Expect(((List<string>)Call("SteamLibraryFolders")).Count == 3, "Steam without a library list: its own folders");
            Write(P("steam", "steamapps", "libraryfolders.vdf"), "\"libraryfolders\" { \"0\" { \"path\" \"" + P("lib2").Replace("\\", "\\\\") + "\" } \"1\" { \"path\" \"bad|path\" } }");
            List<string> libraries = (List<string>)Call("SteamLibraryFolders");
            Expect(Has(libraries, P("steam")) && Has(libraries, P("lib2", "steamapps", "common")) && libraries.Count == 6, "Steam's libraries, a bad one skipped");
            boundaries = (HashSet<string>)Call("GetProtectedCleanupBoundaries");
            Expect(boundaries.Contains(P("lib2", "steamapps")), "Steam's libraries are boundaries");
            using (new FileStream(P("steam", "steamapps", "libraryfolders.vdf"), FileMode.Open, FileAccess.Read, FileShare.None))
                Expect(((List<string>)Call("SteamLibraryFolders")).Count == 0, "an unreadable library list: none");
        }
        folderOverride[Environment.SpecialFolder.Fonts] = "";
        folderOverride[Environment.SpecialFolder.Startup] = "bad|path";
        boundaries = (HashSet<string>)Call("GetProtectedCleanupBoundaries");
        Expect(!boundaries.Contains(P("sys", "Fonts")), "a folder Windows doesn't have is skipped");
        folderOverride.Clear();
        Expect(Call("WindowsKnownFolderPath", new Guid("00000000-0000-0000-0000-000000000001")) == null, "an unknown known folder: none");
        Expect(!String.IsNullOrEmpty((string)Call("WindowsKnownFolderPath", new Guid("374DE290-123F-4565-9164-39C4925E467B"))), "Windows' Downloads");

        Exception error = Throws("ValidateSafeUninstallTarget", Path.GetPathRoot(root));
        Expect(error != null && Contains(error.Message, "unidad"), "a drive is refused");
        Directory.CreateDirectory(P("sys", "DesktopDirectory"));
        error = Throws("ValidateSafeUninstallTarget", P("sys", "DesktopDirectory"));
        Expect(error != null && Contains(error.Message, "unidad"), "the desktop is refused");
        error = Throws("ValidateSafeUninstallTarget", P("sys"));
        Expect(error != null && Contains(error.Message, "contiene una ubicación protegida"), "a folder holding the desktop is refused");
        Directory.CreateDirectory(P("real", "mo2"));
        Junction(P("linked"), P("real"));
        error = Throws("ValidateSafeUninstallTarget", P("linked", "mo2"));
        Expect(error != null && Contains(error.Message, "vínculo"), "a folder reached through a link is refused");
        error = Throws("ValidateSafeUninstallTarget", P("linked"));
        Expect(error != null && Contains(error.Message, "vínculo"), "a link itself is refused");
        Expect(Throws("ValidateSafeUninstallTarget", P("real", "mo2")) == null, "a plain folder is accepted");
        Expect(Throws("ValidateSafeUninstallTarget", P("real", "missing")) == null, "a folder that is gone is accepted");
    }

    // ---- 3. empty folders: the installation's, its parents, the program folders'
    private static void EmptyFolders()
    {
        Expect(((List<string>)Call("GetSafeDirectoryCleanupCandidates", " ", null)).Count == 0, "no folder: nothing");
        Expect(((List<string>)Call("GetSafeDirectoryCleanupCandidates", "bad|path", null)).Count == 0, "an invalid folder: nothing");
        Expect(((List<string>)Call("GetSafeDirectoryCleanupCandidates", P("e", "missing"), null)).Count == 0, "a missing folder: nothing");
        Directory.CreateDirectory(P("e", "a", "b", "c"));
        List<string> chain = (List<string>)Call("GetSafeDirectoryCleanupCandidates", P("e", "a", "b", "c"), P("e", "a"));
        Expect(chain.Count == 3 && PathsEqual(chain[2], P("e", "a")), "up to the folder the installation created");
        chain = (List<string>)Call("GetSafeDirectoryCleanupCandidates", P("e", "a", "b", "c"), null);
        Expect(chain.Count == 1, "without a record only the folder itself");
        chain = (List<string>)Call("GetSafeDirectoryCleanupCandidates", P("e", "a", "b", "c"), P("other"));
        Expect(chain.Count == 1, "a created folder elsewhere doesn't count");
        Directory.CreateDirectory(P("sys", "DesktopDirectory", "x", "y"));
        chain = (List<string>)Call("GetSafeDirectoryCleanupCandidates", P("sys", "DesktopDirectory", "x", "y"), P("sys"));
        Expect(chain.Count == 2, "never the desktop or above it");
        Junction(P("e", "j"), P("e", "a"));
        Expect(((List<string>)Call("GetSafeDirectoryCleanupCandidates", P("e", "j"), null)).Count == 0, "never a link");

        Write(P("e", "a", "keep.txt"), "user");
        Call("RemoveEmptyInstallFolder", P("e", "a", "b", "c"), P("e", "a"));
        Expect(!Directory.Exists(P("e", "a", "b")) && File.Exists(P("e", "a", "keep.txt")), "empty folders go up to one that holds something");
        Call("RemoveEmptyInstallFolder", P("e", "a"), null);
        Expect(Directory.Exists(P("e", "a")), "a folder with something in it stays");
        Call("RemoveEmptyInstallFolder", P("e", "gone"), null);
        Directory.CreateDirectory(P("e", "held"));
        using (HoldFolder(P("e", "held")))
        {
            Stopwatch watch = Stopwatch.StartNew();
            Call("RemoveEmptyInstallFolder", P("e", "held"), null);
            Expect(Directory.Exists(P("e", "held")) && watch.ElapsedMilliseconds >= 2500, "a held folder is tried for a few seconds");
        }
        Directory.CreateDirectory(P("e", "closed"));
        Write(P("e", "closed", "x"), "x");
        Deny(P("e", "closed"));
        Call("RemoveEmptyInstallFolder", P("e", "closed"), null);
        Allow(P("e", "closed"));
        Expect(File.Exists(P("e", "closed", "x")), "a folder that can't be read stays");

        // below a program folder
        string target = P("e", "inst");
        Directory.CreateDirectory(Path.Combine(target, @"plugins\a\b"));
        Directory.CreateDirectory(Path.Combine(target, @"plugins\full"));
        Write(Path.Combine(target, @"plugins\full\mine.py"), "user");
        Write(Path.Combine(target, @"plugins\x\__pycache__\m.cpython-312.pyc"), "c");
        Write(Path.Combine(target, @"plugins\x\__pycache__\notes.txt"), "user");
        Directory.CreateDirectory(Path.Combine(target, @"plugins\y\__pycache__"));
        Write(Path.Combine(target, @"plugins\y\__pycache__\z.pyc"), "c");
        Directory.CreateDirectory(P("e", "outside", "empty"));
        Write(P("e", "outside", "__pycache__", "o.pyc"), "user");
        Junction(Path.Combine(target, @"plugins\link"), P("e", "outside"));
        Directory.CreateDirectory(Path.Combine(target, @"plugins\closed\inner"));
        Deny(Path.Combine(target, @"plugins\closed"));
        Directory.CreateDirectory(Path.Combine(target, "resources"));
        Directory.CreateDirectory(Path.Combine(target, "mods", "empty"));
        Directory.CreateDirectory(Path.Combine(target, "styles", "kept", "deep"));
        Junction(Path.Combine(target, "tutorials"), P("e", "outside"));
        Call("RemoveEmptyDirectories", target, new List<string> { Path.Combine(target, @"styles\kept") });
        Allow(Path.Combine(target, @"plugins\closed"));
        Expect(!Directory.Exists(Path.Combine(target, @"plugins\a")) && !Directory.Exists(Path.Combine(target, @"plugins\y")), "empty folders and caches go");
        Expect(File.Exists(Path.Combine(target, @"plugins\full\mine.py")) && File.Exists(Path.Combine(target, @"plugins\x\__pycache__\notes.txt")), "the user's files stay");
        Expect(!File.Exists(Path.Combine(target, @"plugins\x\__pycache__\m.cpython-312.pyc")), "Python's compiled files go");
        Expect(Directory.Exists(P("e", "outside", "empty")) && File.Exists(P("e", "outside", "__pycache__", "o.pyc")), "nothing through a link");
        Expect(Directory.Exists(Path.Combine(target, @"plugins\closed\inner")), "a folder that can't be read stays");
        Expect(!Directory.Exists(Path.Combine(target, "resources")) && Directory.Exists(Path.Combine(target, "mods", "empty")), "only program folders");
        Expect(Directory.Exists(Path.Combine(target, @"styles\kept\deep")), "an instance's folder inside a program folder stays");
        Expect(Directory.Exists(Path.Combine(target, "tutorials")), "a program folder that is a link stays");
        Deny(Path.Combine(target, "plugins"));
        Call("RemoveEmptyDirectories", target, null);
        Call("RemovePythonCachesBelow", target);
        Call("RemoveEmptyDirectoriesBelow", Path.Combine(target, "plugins"));
        Allow(Path.Combine(target, "plugins"));
        Expect(Directory.Exists(Path.Combine(target, "plugins")), "a program folder that can't be read is left");
    }

    // ---- 4. what a folder's removal takes and leaves
    private static void FolderContents()
    {
        string folder = P("c", "inst");
        Write(Path.Combine(folder, "a.txt"), "a");
        Write(Path.Combine(folder, @"sub\b.txt"), "b");
        File.SetAttributes(Write(Path.Combine(folder, @"sub\ro.txt"), "ro"), FileAttributes.ReadOnly);
        Write(Path.Combine(folder, "unins000.exe"), "running");
        Write(Path.Combine(folder, @"mods\m\x.esp"), "mod");
        Write(Path.Combine(folder, @"held\locked.txt"), "locked");
        Write(P("c", "outside", "data.txt"), "user's");
        Junction(Path.Combine(folder, "link"), P("c", "outside"));
        Write(P("c", "outside2", "mods", "y.esp"), "user's");
        Junction(Path.Combine(folder, "link2"), P("c", "outside2"));
        List<string> notes = new List<string>();
        using (Lock(Path.Combine(folder, @"held\locked.txt")))
            Call("DeleteDirectoryContents", folder, Path.Combine(folder, "unins000.exe"), notes,
                new List<string> { Path.Combine(folder, "mods"), Path.Combine(folder, @"link2\mods") });
        Expect(!File.Exists(Path.Combine(folder, "a.txt")) && !Directory.Exists(Path.Combine(folder, "sub")), "files, read-only ones and folders go");
        Expect(File.Exists(Path.Combine(folder, "unins000.exe")), "the running uninstaller stays");
        Expect(File.Exists(Path.Combine(folder, @"mods\m\x.esp")), "a kept folder stays with everything in it");
        Expect(!Directory.Exists(Path.Combine(folder, "link")) && File.Exists(P("c", "outside", "data.txt")), "a link goes, what it points to stays");
        Expect(Directory.Exists(Path.Combine(folder, "link2")) && File.Exists(P("c", "outside2", "mods", "y.esp")), "a link that holds a kept folder stays");
        Expect(File.Exists(Path.Combine(folder, @"held\locked.txt")) && notes.Count == 1 && Contains(notes[0], "locked.txt"), "a file in use stays and is named");
        notes.Clear();
        Call("DeleteDirectoryContents", P("c", "missing"), "", notes);
        Expect(notes.Count == 1 && Contains(notes[0], "no se pudo leer"), "a folder that can't be read is named");

        // every file below a folder, never through a link
        Write(P("c", "tree", "x.txt"), "x");
        Write(P("c", "tree", "d", "y.txt"), "y");
        Junction(P("c", "tree", "j"), P("c", "outside"));
        Directory.CreateDirectory(P("c", "tree", "closed"));
        Write(P("c", "tree", "closed", "z.txt"), "z");
        Deny(P("c", "tree", "closed"));
        List<string> files = (List<string>)Call("FilesBelowWithoutLinks", P("c", "tree"));
        Allow(P("c", "tree", "closed"));
        Expect(files.Count == 2 && Has(files, P("c", "tree", "d", "y.txt")), "files below, not through a link or a closed folder");
        Expect(((List<string>)Call("FilesBelowWithoutLinks", P("c", "j-missing"))).Count == 0, "a missing folder: none");
        Expect(((List<string>)Call("FilesBelowWithoutLinks", P("c", "tree", "j"))).Count == 0, "a link: none");
    }

    // ---- 5. links that point outside: what they point to keeps everything, attributes too
    // ---- links swapped in or found below the folders the setup works in (SafeFiles):
    // only folders of this test's own; every link points at another of them
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateHardLink(string link, string existing, IntPtr security);

    private static Type safeFiles;
    private static void SafeHook(Action<string> hook) { safeFiles.GetField("BeforeOpen", BindingFlags.NonPublic | BindingFlags.Static).SetValue(null, hook); }
    private static object SafeCall(string name, params object[] args)
    {
        try { return safeFiles.GetMethod(name, BindingFlags.NonPublic | BindingFlags.Static).Invoke(null, args); }
        catch (TargetInvocationException error) { throw error.InnerException; }
    }
    private static Exception Fails(Action action)
    {
        try { action(); }
        catch (Exception error) { return error; }
        return null;
    }
    private static bool Refused(Exception error) { return error != null && error.GetType().Name == "LinkRefusedException" && error is IOException; }

    // a folder becomes a junction to another, its own contents moved aside (what another program of the user could do)
    private static void SwapForJunction(string folder, string target)
    {
        Directory.Move(folder, folder + ".moved");
        Junction(folder, target);
    }

    private static void HandleChecks()
    {
        safeFiles = setup.GetType("Mo2RevampedSetup.SafeFiles", true);
        Expect((bool)safeFiles.GetProperty("Active", BindingFlags.NonPublic | BindingFlags.Static).GetValue(null, null), "handles: the checks are on here");
        string inside = P("hc", "inside"), outside = P("hc", "outside");
        Write(Path.Combine(outside, "victim.txt"), "outside");
        Write(Path.Combine(outside, "deep", "victim.txt"), "outside");
        try
        {
            // a link already there, below the folder: refused, nothing outside changes
            Junction(Path.Combine(inside, "link"), outside);
            Exception error = Throws("DeleteFile", Path.Combine(inside, "link", "victim.txt"));
            Expect(Refused(error) && File.Exists(Path.Combine(outside, "victim.txt")), "handles: a delete through a junction is refused");
            Expect(error != null && Contains(error.Message, "vínculo del sistema"), "handles: the refusal says why");
            error = Throws("WriteBytes", Path.Combine(inside, "link", "new.json"), new byte[] { 1 });
            Expect(Refused(error) && !File.Exists(Path.Combine(outside, "new.json")), "handles: a write through a junction is refused");
            error = Throws("CreateFolder", Path.Combine(inside, "link", "made", "deeper"));
            Expect(Refused(error) && !Directory.Exists(Path.Combine(outside, "made")), "handles: no folder is made through a junction");
            Write(Path.Combine(inside, "mine.txt"), "mine");
            error = Throws("CopyFile", Path.Combine(inside, "mine.txt"), Path.Combine(inside, "link", "copied.txt"), true);
            Expect(Refused(error) && !File.Exists(Path.Combine(outside, "copied.txt")), "handles: a copy into a junction is refused");
            error = Throws("MoveFile", Path.Combine(inside, "mine.txt"), Path.Combine(inside, "link", "moved.txt"));
            Expect(Refused(error) && !File.Exists(Path.Combine(outside, "moved.txt")) && File.Exists(Path.Combine(inside, "mine.txt")), "handles: a rename into a junction is refused");
            error = Throws("SetAttributes", Path.Combine(inside, "link", "victim.txt"), FileAttributes.Hidden);
            Expect(Refused(error) && (File.GetAttributes(Path.Combine(outside, "victim.txt")) & FileAttributes.Hidden) == 0, "handles: attributes through a junction are refused");
            // the link itself still goes, as the link only
            Call("DeleteDirectory", Path.Combine(inside, "link"), false);
            Expect(!Directory.Exists(Path.Combine(inside, "link")) && File.Exists(Path.Combine(outside, "victim.txt")), "handles: the junction itself is deleted, not what it points to");

            // a folder swapped for a junction between the checks and the change
            string swap = Path.Combine(inside, "swap");
            Write(Path.Combine(swap, "victim.txt"), "inside");
            bool swapped = false;
            SafeHook(path => { if (!swapped && path.EndsWith("\\swap\\victim.txt", StringComparison.OrdinalIgnoreCase)) { swapped = true; SwapForJunction(swap, outside); } });
            error = Fails(() => Call("DeleteFile", Path.Combine(swap, "victim.txt")));
            Expect(swapped && error == null, "handles: the delete went on after the swap");
            Expect(File.Exists(Path.Combine(outside, "victim.txt")) && !File.Exists(Path.Combine(swap + ".moved", "victim.txt")),
                "handles: a swap before a delete deletes the file that was checked, never the one behind the junction");
            Directory.Delete(swap);
            Directory.Move(swap + ".moved", swap);

            swapped = false;
            SafeHook(path => { if (!swapped && path.EndsWith("\\swap\\record.json", StringComparison.OrdinalIgnoreCase)) { swapped = true; SwapForJunction(swap, outside); } });
            error = Fails(() => Call("WriteBytes", Path.Combine(swap, "record.json"), Encoding.UTF8.GetBytes("{}")));
            Expect(swapped && error == null && !File.Exists(Path.Combine(outside, "record.json")) && File.Exists(Path.Combine(swap + ".moved", "record.json")),
                "handles: a swap before a write writes in the folder that was checked");
            Directory.Delete(swap);
            Directory.Move(swap + ".moved", swap);

            swapped = false;
            Write(Path.Combine(swap, "temp.tmp"), "new");
            SafeHook(path => { if (!swapped && path.EndsWith("\\swap\\temp.tmp", StringComparison.OrdinalIgnoreCase)) { swapped = true; SwapForJunction(swap, outside); } });
            error = Fails(() => Call("ReplaceFile", Path.Combine(swap, "temp.tmp"), Path.Combine(swap, "victim.txt")));
            Expect(swapped && error == null && File.ReadAllText(Path.Combine(outside, "victim.txt")) == "outside" && File.ReadAllText(Path.Combine(swap + ".moved", "victim.txt")) == "new",
                "handles: a swap before a replace replaces the file that was checked");
            Directory.Delete(swap);
            Directory.Move(swap + ".moved", swap);

            // a whole folder, a folder in it swapped while it is being emptied
            string tree = Path.Combine(inside, "tree");
            Write(Path.Combine(tree, "a", "deep", "one.txt"), "1");
            Write(Path.Combine(tree, "a", "deep", "two.txt"), "2");
            Junction(Path.Combine(tree, "userlink"), outside);
            swapped = false;
            SafeHook(path => { if (!swapped && path.EndsWith("\\deep\\one.txt", StringComparison.OrdinalIgnoreCase)) { swapped = true; SwapForJunction(Path.Combine(tree, "a", "deep"), Path.Combine(outside, "deep")); } });
            error = Fails(() => Call("DeleteDirectory", tree, true));
            Expect(swapped && File.Exists(Path.Combine(outside, "deep", "victim.txt")) && File.Exists(Path.Combine(outside, "victim.txt")),
                "handles: emptying a folder never goes into a junction, also one swapped in meanwhile");
            Expect(!Directory.Exists(Path.Combine(tree, "a", "deep.moved")), "handles: the folder that was checked was emptied and deleted");
            SafeHook(null);
            if (Directory.Exists(tree)) Call("DeleteDirectory", tree, true);
            Expect(!Directory.Exists(tree) && File.Exists(Path.Combine(outside, "deep", "victim.txt")), "handles: what was left goes, the junction as a link");

            // a parent swapped after it was checked: the open stays in that parent
            string readSwap = Path.Combine(inside, "read-swap");
            Write(Path.Combine(readSwap, "source.txt"), "inside");
            Write(Path.Combine(outside, "source.txt"), "outside");
            swapped = false;
            SafeHook(path => { if (!swapped && path.EndsWith("\\read-swap\\source.txt", StringComparison.OrdinalIgnoreCase)) { swapped = true; SwapForJunction(readSwap, outside); } });
            error = Fails(() => Call("CopyFile", Path.Combine(readSwap, "source.txt"), Path.Combine(inside, "read-copy.txt"), true));
            SafeHook(null);
            Expect(swapped && error == null && File.ReadAllText(Path.Combine(inside, "read-copy.txt")) == "inside",
                "handles: a source parent swapped for a junction cannot redirect a copy");
            Directory.Delete(readSwap);
            Directory.Move(readSwap + ".moved", readSwap);

            // a second name of a file outside: replaced, the outside file keeps its text
            Write(Path.Combine(outside, "hard.txt"), "outside");
            Expect(CreateHardLink(Path.Combine(inside, "hard.txt"), Path.Combine(outside, "hard.txt"), IntPtr.Zero), "handles: a hard link made");
            error = Fails(() => Call("HashFile", Path.Combine(inside, "hard.txt")));
            Expect(Refused(error), "handles: a hard link source is refused while hashing");
            error = Fails(() => Call("CopyFile", Path.Combine(inside, "hard.txt"), Path.Combine(inside, "hard-copy.txt"), true));
            Expect(Refused(error) && !File.Exists(Path.Combine(inside, "hard-copy.txt")), "handles: a hard link source is refused before copying");
            Call("WriteBytes", Path.Combine(inside, "hard.txt"), Encoding.UTF8.GetBytes("new"));
            Expect(File.ReadAllText(Path.Combine(outside, "hard.txt")) == "outside" && File.ReadAllText(Path.Combine(inside, "hard.txt")) == "new",
                "handles: a hard link's name is replaced, never written through");

            // a file link: deleted as the link
            if (Symlink(Path.Combine(inside, "filelink.txt"), Path.Combine(outside, "victim.txt")))
            {
                error = Fails(() => Call("HashFile", Path.Combine(inside, "filelink.txt")));
                Expect(Refused(error), "handles: a file link source is refused while hashing");
                error = Fails(() => Call("CopyFile", Path.Combine(inside, "filelink.txt"), Path.Combine(inside, "linked-copy.txt"), true));
                Expect(Refused(error) && !File.Exists(Path.Combine(inside, "linked-copy.txt")), "handles: a file link source is refused before copying");
                Call("DeleteFile", Path.Combine(inside, "filelink.txt"));
                Expect(!File.Exists(Path.Combine(inside, "filelink.txt")) && File.Exists(Path.Combine(outside, "victim.txt")), "handles: a file link is deleted as the link");
                Symlink(Path.Combine(inside, "filelink.txt"), Path.Combine(outside, "victim.txt"));
                Call("WriteBytes", Path.Combine(inside, "filelink.txt"), Encoding.UTF8.GetBytes("new"));
                Expect(File.ReadAllText(Path.Combine(outside, "victim.txt")) == "outside" && (File.GetAttributes(Path.Combine(inside, "filelink.txt")) & FileAttributes.ReparsePoint) == 0,
                    "handles: a write to a file link replaces the link");
            }

            // as .NET's own calls: a missing file is no error, a missing folder is
            Call("DeleteFile", Path.Combine(inside, "missing.txt"));
            Expect(Fails(() => Call("DeleteFile", Path.Combine(inside, "nofolder", "x.txt"))) is DirectoryNotFoundException, "handles: a missing folder fails as File.Delete does");
            Expect(Fails(() => Call("DeleteDirectory", Path.Combine(inside, "nofolder"), false)) is DirectoryNotFoundException, "handles: a missing folder fails as Directory.Delete does");
            Write(Path.Combine(inside, "full", "x.txt"), "x");
            Expect(Fails(() => Call("DeleteDirectory", Path.Combine(inside, "full"), false)) is IOException && File.Exists(Path.Combine(inside, "full", "x.txt")), "handles: a folder with files in it stays");
            Expect((string)Call("HashFile", Path.Combine(inside, "full", "x.txt")) == Hash(Path.Combine(inside, "full", "x.txt")),
                "handles: a regular source hashes normally");
            Call("CopyFile", Path.Combine(inside, "full", "x.txt"), Path.Combine(inside, "full", "y.txt"), false);
            Expect(File.ReadAllText(Path.Combine(inside, "full", "y.txt")) == "x" &&
                File.GetLastWriteTimeUtc(Path.Combine(inside, "full", "y.txt")) == File.GetLastWriteTimeUtc(Path.Combine(inside, "full", "x.txt")), "handles: a copy keeps the text and the time");
            Expect(Fails(() => Call("CopyFile", Path.Combine(inside, "full", "x.txt"), Path.Combine(inside, "full", "y.txt"), false)) is IOException, "handles: a copy never overwrites unasked");

            // the installation's own path a link: refused both before and after a swap
            string real = P("hc", "real"), other = P("hc", "other");
            Directory.CreateDirectory(real);
            Directory.CreateDirectory(other);
            string redirected = P("hc", "redirected");
            Junction(redirected, real);
            SafeCall("Trust", redirected);
            error = Throws("WriteBytes", Path.Combine(redirected, "ModOrganizer.ini"), Encoding.UTF8.GetBytes("[General]"));
            Expect(Refused(error) && !File.Exists(Path.Combine(real, "ModOrganizer.ini")), "refuse junction at installation root");
            Directory.Delete(redirected);
            Junction(redirected, other);
            error = Throws("WriteBytes", Path.Combine(redirected, "ModOrganizer.ini"), Encoding.UTF8.GetBytes("x"));
            Expect(Refused(error) && !File.Exists(Path.Combine(other, "ModOrganizer.ini")), "handles: an installation folder pointed elsewhere meanwhile is refused");

            // a path that is none can't be trusted, and nothing is said
            SafeCall("Trust", "a\0b");
            SafeCall("Trust", @"C:\" + new string('t', 40000));

            // a rename to another drive is a copy and a delete
            string otherDrive = null;
            foreach (DriveInfo drive in DriveInfo.GetDrives())
                if (drive.DriveType == DriveType.Fixed && drive.IsReady && drive.AvailableFreeSpace > (1 << 20) &&
                    !String.Equals(drive.RootDirectory.FullName, Path.GetPathRoot(root), StringComparison.OrdinalIgnoreCase)) { otherDrive = drive.RootDirectory.FullName; break; }
            if (otherDrive == null) log.WriteLine("note: no second drive, the rename between drives was not tried");
            else
            {
                string away = Path.Combine(otherDrive, "mo2r-" + Name + "-drive-" + Guid.NewGuid().ToString("N"));
                try
                {
                    Directory.CreateDirectory(away);
                    SafeCall("Trust", away);
                    Write(Path.Combine(inside, "moving.txt"), "moving");
                    SafeCall("Rename", Path.Combine(inside, "moving.txt"), Path.Combine(away, "moved.txt"), false);
                    Expect(File.ReadAllText(Path.Combine(away, "moved.txt")) == "moving" && !File.Exists(Path.Combine(inside, "moving.txt")),
                        "handles: a rename to another drive copies the file and deletes the first");
                }
                catch (UnauthorizedAccessException) { log.WriteLine("note: no right to write on " + otherDrive + ", the rename between drives was not tried"); }
                finally { try { if (Directory.Exists(away)) Directory.Delete(away, true); } catch { } }
            }

            // an installation folder whose path is longer than the buffer that names it
            string deep = P("hc", "long");
            for (int level = 0; level < 60; level++) deep = Path.Combine(deep, new string('d', 20));
            try
            {
                // The fixture must not depend on LongPathsEnabled. Keep the
                // ordinary path for both calls to the installer under test.
                string extended = deep.StartsWith(@"\\") ? @"\\?\UNC\" + deep.Substring(2) : @"\\?\" + deep;
                Directory.CreateDirectory(extended);
                SafeCall("Trust", deep);
                Call("WriteBytes", Path.Combine(deep, "f.txt"), Encoding.UTF8.GetBytes("long"));
                Expect(File.ReadAllText(Path.Combine(extended, "f.txt")) == "long", "handles: an installation folder with a path of over a thousand characters");
            }
            catch (PathTooLongException) { log.WriteLine("note: paths this long are not allowed here, the long installation path was not tried"); }
            finally
            {
                string folder = P("hc", "long");
                string extendedRoot = folder.StartsWith(@"\\") ? @"\\?\UNC\" + folder.Substring(2) : @"\\?\" + folder;
                if (Directory.Exists(extendedRoot)) Directory.Delete(extendedRoot, true);
            }

            // without the checks (Wine): paths as before
            FieldInfo available = safeFiles.GetField("available", BindingFlags.NonPublic | BindingFlags.Static);
            available.SetValue(null, (bool?)false);
            try
            {
                Call("WriteBytes", Path.Combine(inside, "plain.txt"), Encoding.UTF8.GetBytes("plain"));
                Call("DeleteFile", Path.Combine(inside, "plain.txt"));
                Expect(!File.Exists(Path.Combine(inside, "plain.txt")), "handles: without the checks the paths are used");
                // a swap, and a rename over a file, by Windows' own calls
                Write(Path.Combine(inside, "swap-new.txt"), "new");
                Write(Path.Combine(inside, "swap-old.txt"), "old");
                Call("ReplaceFile", Path.Combine(inside, "swap-new.txt"), Path.Combine(inside, "swap-old.txt"));
                Expect(File.ReadAllText(Path.Combine(inside, "swap-old.txt")) == "new" && !File.Exists(Path.Combine(inside, "swap-new.txt")), "handles: without the checks a file is swapped by Windows");
                Write(Path.Combine(inside, "over-new.txt"), "new");
                Write(Path.Combine(inside, "over-old.txt"), "old");
                Call("MoveOver", Path.Combine(inside, "over-new.txt"), Path.Combine(inside, "over-old.txt"));
                Expect(File.ReadAllText(Path.Combine(inside, "over-old.txt")) == "new" && !File.Exists(Path.Combine(inside, "over-new.txt")), "handles: without the checks a rename takes the place of the file");
                error = Throws("MoveOver", Path.Combine(inside, "nothing-here.txt"), Path.Combine(inside, "over-old.txt"));
                Expect(error is IOException && File.ReadAllText(Path.Combine(inside, "over-old.txt")) == "new", "handles: a file that isn't there can't take its place; the one there stays");
            }
            finally { available.SetValue(null, (bool?)true); }
        }
        finally { SafeHook(null); }
    }

    private static void Links()
    {
        string folder = P("l", "inst");
        Directory.CreateDirectory(P("l", "target"));
        Write(P("l", "target", "user.txt"), "user's");
        File.SetAttributes(P("l", "target"), FileAttributes.Hidden | FileAttributes.ReadOnly);
        Junction(Path.Combine(folder, "rolink"), P("l", "target"));
        SetOwnAttributes(Path.Combine(folder, "rolink"), FileAttributes.ReadOnly);
        Write(P("l", "file-target.txt"), "user's file");
        File.SetAttributes(P("l", "file-target.txt"), FileAttributes.Hidden | FileAttributes.ReadOnly);
        bool symlink = Symlink(Path.Combine(folder, "rofile.txt"), P("l", "file-target.txt"));
        if (symlink) SetOwnAttributes(Path.Combine(folder, "rofile.txt"), FileAttributes.ReadOnly);
        else log.WriteLine("note: no file symbolic links here (developer mode off); only the junction is checked");
        List<string> notes = new List<string>();
        Call("DeleteDirectoryContents", folder, "", notes);
        Expect(File.GetAttributes(P("l", "target")) == (FileAttributes.Directory | FileAttributes.Hidden | FileAttributes.ReadOnly),
            "a read-only link to a folder outside leaves that folder's attributes as they were (" + File.GetAttributes(P("l", "target")) + ")");
        Expect(File.Exists(P("l", "target", "user.txt")), "and its files");
        Expect(!Directory.Exists(Path.Combine(folder, "rolink")), "the read-only link itself goes (" + String.Join("; ", notes) + ")");
        if (symlink)
        {
            Expect(File.GetAttributes(P("l", "file-target.txt")) == (FileAttributes.Hidden | FileAttributes.ReadOnly),
                "a read-only link to a file outside leaves that file's attributes as they were (" + File.GetAttributes(P("l", "file-target.txt")) + ")");
            Expect(!File.Exists(Path.Combine(folder, "rofile.txt")) && File.Exists(P("l", "file-target.txt")), "the link goes, the file stays");
        }
        // the same through the data files and leftovers removed by name
        Junction(Path.Combine(folder, "logs"), P("l", "target"));
        SetOwnAttributes(Path.Combine(folder, "logs"), FileAttributes.ReadOnly);
        if (symlink)
        {
            Symlink(Path.Combine(folder, "nxmhandler.log"), P("l", "file-target.txt"));
            SetOwnAttributes(Path.Combine(folder, "nxmhandler.log"), FileAttributes.ReadOnly);
            Symlink(Path.Combine(folder, "categories.dat"), P("l", "file-target.txt"));
            SetOwnAttributes(Path.Combine(folder, "categories.dat"), FileAttributes.ReadOnly);
        }
        Call("RemoveRuntimeLeftovers", folder, new List<string>(), Recorded(folder));
        Call("RemoveInstanceData", folder, new List<string>());
        Expect(File.GetAttributes(P("l", "target")) == (FileAttributes.Directory | FileAttributes.Hidden | FileAttributes.ReadOnly), "leftovers: the folder outside keeps its attributes");
        if (symlink)
            Expect(File.GetAttributes(P("l", "file-target.txt")) == (FileAttributes.Hidden | FileAttributes.ReadOnly) && File.Exists(P("l", "file-target.txt")),
                "leftovers and data files: the file outside keeps its attributes");
        Expect(!Directory.Exists(Path.Combine(folder, "logs")), "a read-only link named like a leftover goes as a link");
        if (symlink) Expect(!File.Exists(Path.Combine(folder, "nxmhandler.log")) && !File.Exists(Path.Combine(folder, "categories.dat")), "read-only file links named like leftovers or data go");
        File.SetAttributes(P("l", "target"), FileAttributes.Normal);
        File.SetAttributes(P("l", "file-target.txt"), FileAttributes.Normal);
    }

    // ---- 6. what an instance keeps inside the folder
    private static void InstancePaths()
    {
        Expect(((List<string>)Call("InstanceFoldersInside", " ")).Count == 0, "no folder: no instance folders");
        Expect(((List<string>)Call("InstanceFoldersInside", "bad|path")).Count == 0, "an invalid folder: none");
        string target = P("i", "inst");
        Write(Path.Combine(target, @"mods\a\x.esp"), "mod");
        Directory.CreateDirectory(Path.Combine(target, "profiles"));
        List<string> inside = (List<string>)Call("InstanceFoldersInside", target);
        Expect(inside.Count == 1 && inside[0] == "mods", "only the instance folders with something in them");

        Expect(((List<string>)Call("ProtectedInstancePaths", "bad|path", true, true)).Count == 0, "an invalid folder: nothing protected");
        Write(Path.Combine(target, "ModOrganizer.ini"), "[General]\r\nx=1\r\n[Settings]\r\n; comment\r\nmod_directory=%BASE_DIR%/MyMods\r\ndownload_directory=\"" +
            P("i", "elsewhere").Replace('\\', '/') + "\"\r\ncache_directory=%BASE_DIR%/kept-cache\r\n");
        Write(Path.Combine(target, @"PortableInstances\A\ModOrganizer.ini"), "[Settings]\r\nmod_directory=" + Path.Combine(target, "MyMods") + "\r\nprofiles_directory=bad|path\r\n");
        Directory.CreateDirectory(Path.Combine(target, @"IsolatedInstances\B"));
        Directory.CreateDirectory(P("i", "global-elsewhere", "C"));
        Junction(Path.Combine(target, "GlobalInstances"), P("i", "global-elsewhere"));
        string global = Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"MO2 Revamped\Instances\G");
        Write(Path.Combine(global, "ModOrganizer.ini"), "[Settings]\r\nbase_directory=" + Path.Combine(target, "gdata") + "\r\ncache_directory=bad|path\r\n");
        Write(Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"MO2 Revamped\Instances\H\ModOrganizer.ini"), "[Settings]\r\nbase_directory=bad|path\r\n");

        List<string> kept = (List<string>)Call("ProtectedInstancePaths", target, true, false);
        Expect(Has(kept, Path.Combine(target, "MyMods")) && Has(kept, Path.Combine(target, "profiles")) && Has(kept, Path.Combine(target, "overwrite")) &&
            Has(kept, Path.Combine(target, "downloads") ) == false && Has(kept, Path.Combine(target, "kept-cache")), "the folder's own instance: its folders, a moved cache");
        Expect(Has(kept, Path.Combine(target, @"PortableInstances\A")) && Has(kept, Path.Combine(target, @"IsolatedInstances\B")), "the instances inside it");
        Expect(!Has(kept, target) && !kept.Any(p => p.IndexOf("elsewhere", StringComparison.OrdinalIgnoreCase) >= 0), "not the folder itself, nothing outside, not through a link");
        Expect(kept.Count(p => PathsEqual(p, Path.Combine(target, "MyMods"))) == 1, "each folder once");
        Expect(!Has(kept, Path.Combine(target, "gdata")), "without the global instances, not theirs");
        kept = (List<string>)Call("ProtectedInstancePaths", target, false, true);
        Expect(Has(kept, Path.Combine(target, "gdata")) && Has(kept, Path.Combine(target, @"gdata\mods")) && !Has(kept, Path.Combine(target, "MyMods")),
            "a global instance's base and folders inside, not the folder's own");
        Deny(Path.Combine(target, "PortableInstances"));
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "";
        kept = (List<string>)Call("ProtectedInstancePaths", target, true, true);
        Allow(Path.Combine(target, "PortableInstances"));
        Expect(Has(kept, Path.Combine(target, "MyMods")) && !Has(kept, Path.Combine(target, @"PortableInstances\A")), "what can't be read is skipped");
        folderOverride.Clear();

        // the folders kept outside, which the window names
        List<string> outside = (List<string>)Call("ExternalDataFolders", target, true);
        Expect(outside.Count == 0, "nothing outside that exists");
        Directory.CreateDirectory(P("i", "elsewhere"));
        Write(Path.Combine(global, "ModOrganizer.ini"), "[Settings]\r\nmod_directory=" + P("i", "gmods") + "\r\ndownload_directory=bad|path\r\n");
        Directory.CreateDirectory(P("i", "gmods"));
        outside = (List<string>)Call("ExternalDataFolders", target, true);
        Expect(outside.Count == 2 && Has(outside, P("i", "elsewhere")) && Has(outside, P("i", "gmods")), "the folders outside, once each");
        outside = (List<string>)Call("ExternalDataFolders", target, false);
        Expect(outside.Count == 1, "without the global instances only the folder's");
        Expect(((List<string>)Call("ExternalDataFolders", " ", false)).Count == 0, "no folder: none");
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "";
        Expect(((List<string>)Call("ExternalDataFolders", target, true)).Count == 1, "no AppData: the folder's own");
        folderOverride.Clear();
        Directory.Delete(Path.GetDirectoryName(global), true);
    }

    // ---- 7. "Remove everything" by name, and the instances a standard installation made
    private static void InstanceData()
    {
        string target = P("d", "inst");
        Write(Path.Combine(target, @"mods\a\x.esp"), "mod");
        Write(Path.Combine(target, @"profiles\Default\modlist.txt"), "kept profile");
        Write(Path.Combine(target, @"overwrite\held.txt"), "held");
        Write(Path.Combine(target, @"cache\c"), "c");
        Directory.CreateDirectory(Path.Combine(target, "Nightreign Shared Saves"));
        File.SetAttributes(Write(Path.Combine(target, "ModOrganizer.ini"), "[Settings]"), FileAttributes.ReadOnly);
        Write(Path.Combine(target, "nexuscatmap.dat"), "held");
        Write(Path.Combine(target, "MyStuff.txt"), "user's");
        Write(P("d", "user-downloads", "file.7z"), "user's");
        Junction(Path.Combine(target, "downloads"), P("d", "user-downloads"));
        List<string> notes;
        using (HoldFolder(Path.Combine(target, "Nightreign Shared Saves")))
        using (Lock(Path.Combine(target, @"overwrite\held.txt")))
        using (Lock(Path.Combine(target, "nexuscatmap.dat")))
            notes = (List<string>)Call("RemoveInstanceData", target, new List<string> { Path.Combine(target, "profiles") });
        Expect(!Directory.Exists(Path.Combine(target, "mods")) && !Directory.Exists(Path.Combine(target, "cache")) &&
            !File.Exists(Path.Combine(target, "ModOrganizer.ini")), "MO2's data goes");
        Expect(File.Exists(Path.Combine(target, @"profiles\Default\modlist.txt")), "a kept folder stays");
        Expect(File.Exists(Path.Combine(target, "MyStuff.txt")), "what isn't MO2's stays");
        Expect(!Directory.Exists(Path.Combine(target, "downloads")) && File.Exists(P("d", "user-downloads", "file.7z")), "a data folder that is a link: only the link goes");
        Expect(File.Exists(Path.Combine(target, @"overwrite\held.txt")) && File.Exists(Path.Combine(target, "nexuscatmap.dat")), "files in use stay");
        Expect(notes.Count == 2 && notes.Any(n => Contains(n, "held.txt")) && notes.Any(n => Contains(n, "nexuscatmap.dat")) && Directory.Exists(Path.Combine(target, "Nightreign Shared Saves")),
            "and are named; the shared saves stay: " + String.Join("; ", notes));

        // the instances inside a standard installation
        Write(Path.Combine(target, @"PortableInstances\P\mods\m.esp"), "mod");
        Write(Path.Combine(target, @"PortableInstances\P\held.txt"), "held");
        Write(P("d", "iso-elsewhere", "keep.txt"), "user's");
        Junction(Path.Combine(target, "IsolatedInstances"), P("d", "iso-elsewhere"));
        using (Lock(Path.Combine(target, @"PortableInstances\P\held.txt")))
            notes = (List<string>)Call("RemoveInstanceRootsInside", target);
        Expect(notes.Count == 1 && Directory.Exists(Path.Combine(target, "PortableInstances")) && !File.Exists(Path.Combine(target, @"PortableInstances\P\mods\m.esp")), "an instance with a file in use: the rest goes");
        Expect(!Directory.Exists(Path.Combine(target, "IsolatedInstances")) && File.Exists(P("d", "iso-elsewhere", "keep.txt")), "a link: only the link");
        notes = (List<string>)Call("RemoveInstanceRootsInside", target);
        Expect(notes.Count == 0 && !Directory.Exists(Path.Combine(target, "PortableInstances")), "then all of it");
        Directory.CreateDirectory(Path.Combine(target, "GlobalInstances"));
        using (HoldFolder(Path.Combine(target, "GlobalInstances")))
            notes = (List<string>)Call("RemoveInstanceRootsInside", target);
        Expect(notes.Count == 1 && Contains(notes[0], "GlobalInstances"), "a folder Windows holds is named");
    }

    // ---- 8. what MO2 writes while it runs
    private static void Leftovers()
    {
        string target = P("r", "inst");
        Write(Path.Combine(target, @"logs\mo_interface.log"), "log");
        Write(Path.Combine(target, @"webcache\x"), "x");
        Write(Path.Combine(target, @"crashes\held.dmp"), "held");
        Write(Path.Combine(target, @"crashDumps\kept.dmp"), "kept");
        Write(P("r", "diag-elsewhere", "d.txt"), "user's");
        Junction(Path.Combine(target, "diagnostics"), P("r", "diag-elsewhere"));
        Write(Path.Combine(target, "nxmhandler.ini"), "x");
        File.SetAttributes(Write(Path.Combine(target, "nxmhandler.log"), "x"), FileAttributes.ReadOnly);
        Write(Path.Combine(target, @"plugins\plugin_python\data\settings.json"), "{}");
        Write(Path.Combine(target, "ModOrganizer.dmp"), "dump");
        Write(Path.Combine(target, "held.log"), "held");
        Write(Path.Combine(target, "notes.txt"), "user's");
        List<string> notes;
        using (Lock(Path.Combine(target, @"crashes\held.dmp")))
        using (Lock(Path.Combine(target, "held.log")))
            notes = (List<string>)Call("RemoveRuntimeLeftovers", target, new List<string> { Path.Combine(target, "crashDumps") }, Recorded(target));
        Expect(!Directory.Exists(Path.Combine(target, "logs")) && !Directory.Exists(Path.Combine(target, "webcache")), "logs and caches go");
        Expect(File.Exists(Path.Combine(target, @"crashDumps\kept.dmp")), "a kept folder stays");
        Expect(!Directory.Exists(Path.Combine(target, "diagnostics")) && File.Exists(P("r", "diag-elsewhere", "d.txt")), "a link: only the link");
        Expect(!File.Exists(Path.Combine(target, "nxmhandler.ini")) && !File.Exists(Path.Combine(target, "nxmhandler.log")) &&
            !Directory.Exists(Path.Combine(target, "plugins")) && !File.Exists(Path.Combine(target, "ModOrganizer.dmp")), "the link handler's and Python's files and the dumps go, with their empty folders");
        Expect(File.Exists(Path.Combine(target, "notes.txt")), "the user's own files stay");
        Expect(notes.Count == 2, "files in use are named: " + String.Join("; ", notes));
        Directory.CreateDirectory(Path.Combine(target, "logs"));
        using (HoldFolder(Path.Combine(target, "logs")))
            notes = (List<string>)Call("RemoveRuntimeLeftovers", target, null, Recorded(target));
        Expect(notes.Count == 1 && Contains(notes[0], "logs"), "a folder Windows holds is named");
        Deny(target);
        notes = (List<string>)Call("RemoveRuntimeLeftovers", target, null, Recorded(target));
        Allow(target);
        Expect(File.Exists(Path.Combine(target, "notes.txt")), "a folder that can't be listed: nothing of the user's goes");
        // the network cache folder that can't be listed: named, nothing else stops
        Write(Path.Combine(target, @"webcache\x"), "x");
        Deny(Path.Combine(target, "webcache"));
        notes = (List<string>)Call("RemoveRuntimeLeftovers", target, null, Recorded(target));
        Allow(Path.Combine(target, "webcache"));
        Expect(notes.Exists(note => note.StartsWith("webcache", StringComparison.OrdinalIgnoreCase)) && Directory.Exists(Path.Combine(target, "webcache")), "a network cache folder that can't be listed: named, left: " + String.Join("; ", notes));
        // the same for what says a folder is MO2's
        Directory.CreateDirectory(Path.Combine(target, "profiles", "Default"));
        Write(Path.Combine(target, @"profiles\Default\modlist.txt"), "x");
        Expect((bool)Call("HoldsMo2Data", "profiles", Path.Combine(target, "profiles")), "a profile with a modlist: MO2's");
        Deny(Path.Combine(target, "profiles"));
        Expect(!(bool)Call("HoldsMo2Data", "profiles", Path.Combine(target, "profiles")), "a folder that can't be listed: nothing says it is MO2's");
        Allow(Path.Combine(target, "profiles"));
        Directory.Delete(Path.Combine(target, "profiles"), true);
        Directory.Delete(Path.Combine(target, "webcache"), true);
        // everything left, when the folder was empty before MO2
        Write(Path.Combine(target, "ModOrganizer.exe"), "exe");
        Write(Path.Combine(target, "MO2-Revamped.install"), "marker");
        Write(Path.Combine(target, @"kept\k.txt"), "kept");
        notes = (List<string>)Call("RemoveAllRemainingContents", target, new List<string> { Path.Combine(target, "kept") });
        Expect(notes.Count == 0 && Directory.GetFileSystemEntries(target).Length == 1 && File.Exists(Path.Combine(target, @"kept\k.txt")), "everything but a kept folder goes, the program last");
        Write(Path.Combine(target, "ModOrganizer.exe"), "exe");
        Write(Path.Combine(target, "held.txt"), "held");
        using (Lock(Path.Combine(target, "held.txt")))
            notes = (List<string>)Call("RemoveAllRemainingContents", target, null);
        Expect(File.Exists(Path.Combine(target, "ModOrganizer.exe")) && notes.Count == 2, "something in use: the program stays so the uninstall can be repeated");

        // names any program could use: MO2's only when the record shows the
        // folder didn't have them before MO2
        string mixed = P("r", "mixed");
        Func<object, string> leftovers = delegate (object state)
        {
            if (Directory.Exists(mixed)) Directory.Delete(mixed, true);
            foreach (string file in new[] { @"logs\mo_interface.log", @"crashes\c.dmp", @"diagnostics\d.txt", @"webcache\w", @"crashDumps\x.dmp",
                                             "old.log", "ModOrganizer.dmp", "nxmhandler.ini", "nxmhandler.log", @"plugins\plugin_python\data\settings.json" })
                Write(Path.Combine(mixed, file), "x");
            List<string> left = (List<string>)Call("RemoveRuntimeLeftovers", mixed, new List<string>(), state);
            if (left.Count > 0) return "notes: " + String.Join("; ", left);
            return String.Join(",", Directory.GetFileSystemEntries(mixed).Select(entry => Path.GetFileName(entry)).OrderBy(name => name, StringComparer.OrdinalIgnoreCase).ToArray());
        };
        string kept = leftovers(null);
        Expect(kept == "crashes,diagnostics,logs,ModOrganizer.dmp,old.log", "no record: only the names only MO2 uses go: " + kept);
        object old = Recorded(mixed);
        Set(old, "EntriesBefore", null);
        kept = leftovers(old);
        Expect(kept == "crashes,diagnostics,logs,ModOrganizer.dmp,old.log", "a record too old to say what the folder held: the same: " + kept);
        Set(old, "TargetWasEmpty", true);
        kept = leftovers(old);
        Expect(kept == "", "an old record of a folder that was empty: everything is MO2's: " + kept);
        kept = leftovers(Recorded(mixed, "logs", "OLD.LOG", "webcache"));
        Expect(kept == "logs,old.log,webcache", "what the folder held before MO2 stays, whatever its name: " + kept);

        // MO2's list of the games each plugin serves and Qt's network cache (a portable copy's
        // cache folder, kept as its data): they go, anything else in that folder stays
        string portable = P("r", "portable");
        Write(Path.Combine(portable, @"plugins\plugin-games.json"), "{}");
        Write(Path.Combine(portable, @"cache\data9\9\-1sducl9.d"), "an answer of the Nexus");
        Write(Path.Combine(portable, @"cache\data8\a\x.d"), "an older Qt's");
        Write(Path.Combine(portable, @"cache\prepared\y.d"), "being written");
        foreach (char c in "0123456789abcdef") Directory.CreateDirectory(Path.Combine(portable, @"cache\data9\" + c));
        List<string> protectedCache = new List<string> { Path.Combine(portable, "cache") };
        notes = (List<string>)Call("RemoveRuntimeLeftovers", portable, protectedCache, Recorded(portable));
        Expect(notes.Count == 0 && !Directory.Exists(Path.Combine(portable, "plugins")) && !Directory.Exists(Path.Combine(portable, "cache")),
            "plugin-games.json and the network cache go, with their empty folders: " + String.Join("; ", notes));
        Write(Path.Combine(portable, @"cache\data9\9\z.d"), "an answer");
        Write(Path.Combine(portable, @"cache\nexus_cookies.dat"), "the Nexus login");
        Write(Path.Combine(portable, @"cache\data9\notes.d"), "not where Qt puts its entries");
        Write(Path.Combine(portable, @"cache\mine\w.d"), "the user's");
        Write(Path.Combine(portable, @"cache\data9\b\c\deep.d"), "too deep");
        Write(Path.Combine(portable, @"cache\dataX\b\q.d"), "not a version");
        Write(Path.Combine(portable, @"cache\data9\c\q.txt"), "not an entry");
        notes = (List<string>)Call("RemoveRuntimeLeftovers", portable, protectedCache, Recorded(portable));
        Expect(notes.Count == 0 && !File.Exists(Path.Combine(portable, @"cache\data9\9\z.d")) && !Directory.Exists(Path.Combine(portable, @"cache\data9\9")) &&
            File.Exists(Path.Combine(portable, @"cache\nexus_cookies.dat")) && File.Exists(Path.Combine(portable, @"cache\data9\notes.d")) &&
            File.Exists(Path.Combine(portable, @"cache\mine\w.d")) && File.Exists(Path.Combine(portable, @"cache\data9\b\c\deep.d")) &&
            File.Exists(Path.Combine(portable, @"cache\dataX\b\q.d")) && File.Exists(Path.Combine(portable, @"cache\data9\c\q.txt")),
            "only the cache's own entries go; the login's cookies and anything else stay");
        // a cache folder the folder had before MO2, or one MO2 can't be shown to have made: kept whole
        Write(Path.Combine(portable, @"cache\data9\9\z.d"), "an answer");
        Call("RemoveRuntimeLeftovers", portable, protectedCache, Recorded(portable, "cache"));
        Call("RemoveRuntimeLeftovers", portable, protectedCache, null);
        Expect(File.Exists(Path.Combine(portable, @"cache\data9\9\z.d")), "a cache folder that was there before MO2, or no record: kept");
        Directory.Delete(Path.Combine(portable, @"cache\data9\9"), true);
        Write(P("r", "cache-elsewhere", @"data9\9\e.d"), "another folder's");
        Directory.Delete(Path.Combine(portable, "cache"), true);
        Junction(Path.Combine(portable, "cache"), P("r", "cache-elsewhere"));
        Call("RemoveRuntimeLeftovers", portable, protectedCache, Recorded(portable));
        Expect(File.Exists(P("r", "cache-elsewhere", @"data9\9\e.d")) && Directory.Exists(Path.Combine(portable, "cache")), "a cache folder that is a link: nothing through it");
        Directory.Delete(Path.Combine(portable, "cache"));
        Write(Path.Combine(portable, @"cache\data9\9\held.d"), "held");
        using (Lock(Path.Combine(portable, @"cache\data9\9\held.d")))
            notes = (List<string>)Call("RemoveRuntimeLeftovers", portable, protectedCache, Recorded(portable));
        Expect(notes.Count == 1 && Contains(notes[0], "held.d"), "a cache file Windows holds is named: " + String.Join("; ", notes));
        Expect((bool)Call("IsNetworkCacheFile", @"\data9\0\a.d") && (bool)Call("IsNetworkCacheFile", "prepared/b.D") && !(bool)Call("IsNetworkCacheFile", "") &&
            !(bool)Call("IsNetworkCacheFile", @"a.d") && !(bool)Call("IsNetworkCacheFile", @"data\0\a.d") && !(bool)Call("IsNetworkCacheFile", @"data9\00\a.d") &&
            !(bool)Call("IsNetworkCacheFile", @"other\b.d"), "Qt's cache files by their place and name");
    }

    // the record of an installation whose folder held these names before
    // MO2 (none: it was empty)
    private static object Recorded(string target, params string[] before)
    {
        object state = New("InstallState");
        Set(state, "TargetDirectory", target);
        Set(state, "EntriesBefore", new List<string>(before));
        return state;
    }

    // ---- 9. what an uninstall says it left
    private static void KeptAndUnknown()
    {
        string target = P("k", "inst");
        Expect(Contains((string)Call("KeptEntriesDetails", target, false), "se quitó"), "a folder that went");
        Directory.CreateDirectory(target);
        Expect((string)Call("KeptEntriesDetails", target, true) == "", "empty, the uninstaller still to go: nothing to say");
        Expect(Contains((string)Call("KeptEntriesDetails", target, false), "se quitó"), "empty: it went");
        Write(Path.Combine(target, "unins000.exe"), "running");
        Call("HoldUninstaller", Path.Combine(target, "unins000.exe"), 1);
        Expect((string)Call("KeptEntriesDetails", target, true) == "", "only the running uninstaller left");
        Call("HoldUninstaller", null, 0);
        for (int i = 0; i < 13; i++) Write(Path.Combine(target, "user" + i.ToString("00") + ".txt"), "x");
        string details = (string)Call("KeptEntriesDetails", target, false);
        Expect(Contains(details, "se conservó") && Contains(details, "user00.txt") && Contains(details, "…"), "what stayed, twelve names at most");
        Deny(target);
        Expect((string)Call("KeptEntriesDetails", target, false) == "", "a folder that can't be read: nothing");
        Allow(target);

        Expect(((List<string>)Call("UnknownEntries", "bad|path")).Count == 0 && ((List<string>)Call("UnknownEntries", P("k", "missing"))).Count == 0, "no folder: nothing unknown");
        string install = P("k", "known");
        foreach (string name in new[] { "ModOrganizer.exe", "Qt6Core.dll", "unins000.dat", "mo.log", "crash.dmp", "nxmhandler.ini", "setup-language.txt", "portable.txt", "notes.txt" })
            Write(Path.Combine(install, name), "x");
        foreach (string name in new[] { "plugins", "logs", "mods", "custom", "vcruntime-wine", "MyStuff" })
            Directory.CreateDirectory(Path.Combine(install, name));
        object state = State(install, new Dictionary<string, string> { { @"custom\x.dll", null } });
        Set(state, "EntriesBefore", new List<string>());
        Call("SaveState", state);
        List<string> unknown = (List<string>)Call("UnknownEntries", install);
        Expect(unknown.Count == 2 && unknown.Contains("notes.txt") && unknown.Contains("MyStuff"), "only what is neither MO2's nor its data: " + String.Join(", ", unknown));
        Set(state, "EntriesBefore", new List<string> { "logs", "mo.log", "nxmhandler.ini" });
        Call("SaveState", state);
        unknown = (List<string>)Call("UnknownEntries", install);
        Expect(unknown.Count == 5 && unknown.Contains("logs") && unknown.Contains("mo.log") && unknown.Contains("nxmhandler.ini") && !unknown.Contains("crash.dmp"),
            "what the folder held before MO2 is the user's: " + String.Join(", ", unknown));
        Write(Path.Combine(install, "unins001.dat"), "another program's");
        Call("DeleteState", install);
        manifestThrows = true;
        unknown = (List<string>)Call("UnknownEntries", install);
        Expect(unknown.Contains("custom") && unknown.Contains("vcruntime-wine"), "without a record or package list those are unknown too");
        Expect(unknown.Contains("logs") && unknown.Contains("mo.log") && unknown.Contains("crash.dmp") && unknown.Contains("unins001.dat") &&
            !unknown.Contains("nxmhandler.ini") && !unknown.Contains("unins000.dat"), "and so are names any program could use: " + String.Join(", ", unknown));
    }

    // an install record: the files it lists (hash from the file when it exists)
    private static object State(string target, Dictionary<string, string> files)
    {
        object state = New("InstallState");
        Set(state, "TargetDirectory", target);
        Set(state, "Status", "Completed");
        Set(state, "Version", "1.0.0");
        Set(state, "BackupDirectory", "");
        IList list = ListOf("InstallFileState");
        foreach (KeyValuePair<string, string> file in files)
        {
            object entry = New("InstallFileState");
            Set(entry, "Path", file.Key);
            string path = Path.Combine(target, file.Key);
            Set(entry, "InstalledSha256", file.Value ?? (File.Exists(path) ? Hash(path) : "00"));
            list.Add(entry);
        }
        Set(state, "Files", list);
        Set(state, "ShortcutPaths", new List<string>());
        return state;
    }

    // ---- 10. the shared data in AppData\Local\MO2 Revamped
    private static void GlobalData()
    {
        string data = Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), "MO2 Revamped");
        if (Directory.Exists(data)) RemoveTree(data);
        Expect(((List<string>)Call("RemoveRevampedGlobalData")).Count == 0, "no shared data: nothing to do");
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "";
        List<string> notes = (List<string>)Call("RemoveRevampedGlobalData");
        Expect(notes.Count == 1 && Contains(notes[0], "no se pudo determinar"), "no AppData: said so");
        Exception error = Throws("RevampedAppDataDirectory");
        Expect(error != null && Contains(error.Message, "AppData local"), "and the folder isn't guessed");
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = Path.GetPathRoot(root);
        Expect(PathsEqual((string)Call("RevampedAppDataDirectory"), Path.GetPathRoot(root) + "MO2 Revamped"), "at a drive's root too");
        folderOverride.Clear();

        Write(Path.Combine(data, @"Instances\Skyrim\mods\m.esp"), "mod");
        Write(P("g", "user-mods", "u.esp"), "user's");
        Junction(Path.Combine(data, @"Instances\Skyrim\linked"), P("g", "user-mods"));
        // a standard MO2 Revamped still open
        string std = P("g", "std");
        Write(Path.Combine(std, "MO2-Revamped.install"), "MO2-REVAMPED-INSTALLATION-MARKER");
        Process sleeper = Sleeper(std, 60000);
        processes["ModOrganizer"] = Running(sleeper);
        notes = (List<string>)Call("RemoveRevampedGlobalData");
        Expect(notes.Count == 1 && Contains(notes[0], "Cierra todas") && File.Exists(Path.Combine(data, @"Instances\Skyrim\mods\m.esp")), "an open MO2 using it: nothing goes");
        processes.Clear();
        sleeper.Kill();
        sleeper.WaitForExit();

        Write(Path.Combine(data, "held.txt"), "held");
        using (Lock(Path.Combine(data, "held.txt")))
            notes = (List<string>)Call("RemoveRevampedGlobalData");
        Expect(notes.Count == 1 && File.Exists(Path.Combine(data, "held.txt")) && !Directory.Exists(Path.Combine(data, "Instances")), "a file in use stays and is named");
        Expect(File.Exists(P("g", "user-mods", "u.esp")), "nothing through a link");
        Call("HoldUninstaller", Path.Combine(data, "held.txt"), 1);
        notes = (List<string>)Call("RemoveRevampedGlobalData");
        Call("HoldUninstaller", null, 0);
        Expect(notes.Count == 1 && Contains(notes[0], "quedaron elementos"), "something left without an error is named too");
        using (HoldFolder(data))
        {
            notes = (List<string>)Call("RemoveRevampedGlobalData");
            Expect(notes.Count == 1 && Contains(notes[0], data), "a folder Windows holds is named");
        }
        Expect(((List<string>)Call("RemoveRevampedGlobalData")).Count == 0 && !Directory.Exists(data), "then it all goes");
        Directory.CreateDirectory(P("g", "data-elsewhere"));
        Write(P("g", "data-elsewhere", "keep.txt"), "user's");
        Junction(data, P("g", "data-elsewhere"));
        notes = (List<string>)Call("RemoveRevampedGlobalData");
        Expect(notes.Count == 1 && Contains(notes[0], "vínculo") && File.Exists(P("g", "data-elsewhere", "keep.txt")), "a link: not touched");
        Directory.Delete(data);
    }

    // ---- 11. MO2 of this folder still open
    private static void RunningPrograms()
    {
        string target = P("p", "inst");
        Process sleeper = Sleeper(target, 60000);
        processes["ModOrganizer"] = Running(sleeper);
        Expect((bool)Call("IsMo2Running", target), "MO2 of this folder is open");
        Expect(!(bool)Call("IsMo2Running", P("p", "other")), "one of another folder doesn't count");
        sleeper.Kill();
        sleeper.WaitForExit();
        Process gone = Sleeper(P("p", "gone"), 0);
        gone.WaitForExit();
        processes["ModOrganizer"] = () => new Process[] { gone };
        Expect((bool)Call("IsMo2Running", target), "one Windows won't describe counts as open");
    }

    // ---- 12. MO2's program files without an install record
    private static void ProgramFiles()
    {
        HashSet<string> known = (HashSet<string>)Call("KnownPayloadPaths");
        Expect(known.Contains("plugins/sub/shipped.py") && !known.Contains("dlls/msvcp140.dll"), "the package list, with forward slashes");
        FieldInfo wine = setup.GetType("Mo2RevampedSetup.WineHost", true).GetField("running", BindingFlags.NonPublic | BindingFlags.Static);
        object before = wine.GetValue(null);
        wine.SetValue(null, (bool?)true);
        known = (HashSet<string>)Call("KnownPayloadPaths");
        wine.SetValue(null, before);
        Expect(known.Contains("msvcp140.dll") && known.Contains("dlls/msvcp140.dll"), "under Wine its runtime copies too");
        manifestThrows = true;
        Expect(Call("KnownPayloadPaths") == null, "no package list: none");
        manifestThrows = false;

        string target = P("f", "inst");
        List<string> notes = (List<string>)Call("RemoveUnregisteredProgramFiles", P("f", "missing"), null, null);
        Expect(notes.Count == 1 && Contains(notes[0], "no se pudo leer"), "a folder that can't be read is named");
        foreach (string name in new[] { "ModOrganizer.exe", "MO2-Revamped.install", "unins000.exe", "helper.exe", "Qt6Core.dll", "notes.txt", "MO2ForkUninstaller.exe" })
            Write(Path.Combine(target, name), name);
        File.SetAttributes(Path.Combine(target, "helper.exe"), FileAttributes.ReadOnly);
        Write(Path.Combine(target, @"plugins\shipped.dll"), "shipped");
        File.SetAttributes(Path.Combine(target, @"plugins\shipped.dll"), FileAttributes.ReadOnly);
        Write(Path.Combine(target, @"plugins\sub\shipped.py"), "shipped");
        Write(Path.Combine(target, @"plugins\mine.py"), "user's");
        Write(Path.Combine(target, @"stylesheets\shipped.qss"), "running");
        Write(P("f", "elsewhere", "shipped.dll"), "user's");
        Junction(Path.Combine(target, @"plugins\linked"), P("f", "elsewhere"));
        Write(Path.Combine(target, @"dlls\a.dll"), "a");
        Write(Path.Combine(target, @"licenses\l.txt"), "l");
        Junction(Path.Combine(target, "styles"), P("f", "elsewhere"));
        Write(Path.Combine(target, @"resources\kept\k.txt"), "kept");
        Write(Path.Combine(target, @"MyStuff\m.txt"), "user's");
        Write(Path.Combine(target, @"tutorials\held.js"), "held");
        Call("HoldUninstaller", Path.Combine(target, @"stylesheets\shipped.qss"), 1);
        BackgroundWorker worker = new BackgroundWorker { WorkerReportsProgress = true };
        int reports = 0;
        worker.ProgressChanged += delegate { reports++; };
        using (Lock(Path.Combine(target, @"tutorials\held.js")))
            notes = (List<string>)Call("RemoveUnregisteredProgramFiles", target, worker, new List<string> { Path.Combine(target, @"resources\kept") });
        Call("HoldUninstaller", null, 0);
        Expect(!File.Exists(Path.Combine(target, "helper.exe")) && !File.Exists(Path.Combine(target, "Qt6Core.dll")) && !Directory.Exists(Path.Combine(target, "dlls")) &&
            !Directory.Exists(Path.Combine(target, "licenses")), "MO2's program files and folders go");
        Expect(!File.Exists(Path.Combine(target, @"plugins\shipped.dll")) && !Directory.Exists(Path.Combine(target, @"plugins\sub")) && File.Exists(Path.Combine(target, @"plugins\mine.py")),
            "in the plugins folder only what the setup ships");
        Expect(File.Exists(P("f", "elsewhere", "shipped.dll")) && !Directory.Exists(Path.Combine(target, "styles")), "nothing through a link; a program folder that is a link goes as a link");
        Expect(File.Exists(Path.Combine(target, @"stylesheets\shipped.qss")), "the running uninstaller stays");
        Expect(File.Exists(Path.Combine(target, @"resources\kept\k.txt")) && File.Exists(Path.Combine(target, @"MyStuff\m.txt")) && File.Exists(Path.Combine(target, "notes.txt")),
            "an instance's folder and what isn't MO2's stay");
        Expect(File.Exists(Path.Combine(target, "ModOrganizer.exe")) && File.Exists(Path.Combine(target, @"tutorials\held.js")) && notes.Count == 3,
            "a file in use: named, and the program stays to repeat it: " + String.Join("; ", notes));
        Expect(reports > 0, "progress is reported");
        notes = (List<string>)Call("RemoveUnregisteredProgramFiles", target, null, null);
        Expect(notes.Count == 0 && !File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !File.Exists(Path.Combine(target, "MO2-Revamped.install")), "then the program goes, last");
        Expect(File.Exists(Path.Combine(target, "notes.txt")), "the user's file still there");
        manifestThrows = true;
        Write(Path.Combine(target, @"plugins\shipped.dll"), "shipped");
        notes = (List<string>)Call("RemoveUnregisteredProgramFiles", target, null, null);
        Expect(File.Exists(Path.Combine(target, @"plugins\shipped.dll")), "no package list: the plugins folder stays whole");
        Write(Path.Combine(target, @"dlls\sub\x.dll"), "x");
        Call("HoldUninstaller", Path.Combine(target, @"dlls\sub\x.dll"), 1);
        notes = (List<string>)Call("RemoveUnregisteredProgramFiles", target, null, null);
        Call("HoldUninstaller", null, 0);
        Expect(notes.Count == 1 && Contains(notes[0], "dlls"), "a program folder that couldn't be emptied is named");

        // the old uninstaller's file
        File.SetAttributes(Write(Path.Combine(target, "MO2ForkUninstaller.exe"), "old"), FileAttributes.ReadOnly);
        Call("HoldUninstaller", Path.Combine(target, "MO2ForkUninstaller.exe"), 1);
        notes = (List<string>)Call("RemoveLegacyUninstallerFiles", target);
        Call("HoldUninstaller", null, 0);
        Expect(notes.Count == 0 && File.Exists(Path.Combine(target, "MO2ForkUninstaller.exe")), "the old uninstaller running: it stays");
        using (Lock(Path.Combine(target, "MO2ForkUninstaller.exe")))
            notes = (List<string>)Call("RemoveLegacyUninstallerFiles", target);
        Expect(notes.Count == 1, "in use: named");
        notes = (List<string>)Call("RemoveLegacyUninstallerFiles", target);
        Expect(notes.Count == 0 && !File.Exists(Path.Combine(target, "MO2ForkUninstaller.exe")), "otherwise it goes, read-only too");
        Expect(((List<string>)Call("RemoveLegacyUninstallerFiles", target)).Count == 0, "and once gone there is nothing to do");
    }

    // ---- 13. shortcuts to programs of the folder that are gone
    private static void Shortcuts()
    {
        string target = P("s", "inst");
        Write(Path.Combine(target, "kept.exe"), "kept");
        string desktop = FolderFor(Environment.SpecialFolder.DesktopDirectory);
        string menu = Path.Combine(FolderFor(Environment.SpecialFolder.StartMenu), @"Programs\MO2 Revamped");
        string pinned = Path.Combine(FolderFor(Environment.SpecialFolder.ApplicationData), @"Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar");
        string common = FolderFor(Environment.SpecialFolder.CommonDesktopDirectory);
        Shortcut(Path.Combine(desktop, "MO2.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Shortcut(Path.Combine(desktop, "Kept.lnk"), Path.Combine(target, "kept.exe"));
        Shortcut(Path.Combine(desktop, "Other.lnk"), P("s", "other", "app.exe"));
        Shortcut(Path.Combine(menu, "MO2.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Shortcut(Path.Combine(pinned, "MO2.lnk"), Path.Combine(target, "nxmhandler.exe"));
        Shortcut(Path.Combine(common, "MO2.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Shortcut(Path.Combine(desktop, @"Games\RO.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        File.SetAttributes(Path.Combine(desktop, @"Games\RO.lnk"), FileAttributes.ReadOnly);
        Shortcut(Path.Combine(desktop, @"Held\Held.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Write(Path.Combine(desktop, "Broken.lnk"), "not a shortcut");
        Shortcut(P("s", "outside", "Outside.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Junction(Path.Combine(desktop, "Linked"), P("s", "outside"));
        Directory.CreateDirectory(Path.Combine(desktop, @"Closed"));
        Shortcut(Path.Combine(desktop, @"Closed\C.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Deny(Path.Combine(desktop, "Closed"));
        List<string> notes;
        using (Lock(Path.Combine(desktop, @"Held\Held.lnk")))
        using (new FileStream(Path.Combine(desktop, "Broken.lnk"), FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            notes = (List<string>)Call("RemoveDeadShortcuts", target);
        Allow(Path.Combine(desktop, "Closed"));
        Expect(!File.Exists(Path.Combine(desktop, "MO2.lnk")) && !File.Exists(Path.Combine(pinned, "MO2.lnk")) && !File.Exists(Path.Combine(desktop, @"Games\RO.lnk")),
            "shortcuts to programs that are gone go, read-only and pinned ones too");
        Expect(!Directory.Exists(menu), "the setup's Start menu folder goes once empty");
        Expect(File.Exists(Path.Combine(desktop, "Kept.lnk")) && File.Exists(Path.Combine(desktop, "Other.lnk")) && File.Exists(Path.Combine(desktop, "Broken.lnk")),
            "a shortcut to something still there, to elsewhere, or unreadable stays");
        Expect(File.Exists(Path.Combine(common, "MO2.lnk")), "the shared desktop only with elevation");
        Expect(File.Exists(P("s", "outside", "Outside.lnk")) && File.Exists(Path.Combine(desktop, @"Closed\C.lnk")), "never through a link or a closed folder");
        Expect(notes.Count == 1 && Contains(notes[0], "Held.lnk"), "one in use is named");
        elevated = true;
        Directory.CreateDirectory(menu);
        Directory.CreateDirectory(Path.Combine(FolderFor(Environment.SpecialFolder.CommonStartMenu), @"Programs\MO2 Revamped"));
        folderOverride[Environment.SpecialFolder.CommonStartMenu] = "";
        notes = (List<string>)Call("RemoveDeadShortcuts", target);
        Expect(!File.Exists(Path.Combine(common, "MO2.lnk")) && notes.Count == 0, "elevated: the shared desktop too");
        folderOverride.Clear();
        Directory.CreateDirectory(menu);
        Write(Path.Combine(menu, "keep.txt"), "x");
        using (Lock(Path.Combine(menu, "keep.txt")))
        {
            // the folder isn't empty: kept, no error
            Call("RemoveDeadShortcuts", target);
        }
        File.Delete(Path.Combine(menu, "keep.txt"));
        using (HoldFolder(menu))
            notes = (List<string>)Call("RemoveDeadShortcuts", target);
        Expect(Directory.Exists(menu) && notes.Count == 0, "a Start menu folder Windows holds stays without a note");
        folderOverride[Environment.SpecialFolder.DesktopDirectory] = P("s", "no-desktop");
        folderOverride[Environment.SpecialFolder.ApplicationData] = "";
        Call("RemoveDeadShortcuts", target);
        folderOverride[Environment.SpecialFolder.DesktopDirectory] = "throw";
        Expect(((List<string>)Call("RemoveDeadLinks", target)).Count == 0, "a folder Windows can't give: no error out");
        folderOverride.Clear();
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "throw";
        Expect(((List<string>)Call("RemoveDeadLinks", target)).Count == 0, "nor for the link handler's list");
    }

    // ---- 14. nxm:// and nxmhandler.ini
    private static void Nxm()
    {
        string target = P("n", "inst");
        Expect((string)Call("RegisteredNxmHandler") == "", "no association: no handler");
        Exception error = Throws("RegisterNxmHandler", target);
        Expect(error is FileNotFoundException, "registering without nxmhandler.exe fails");
        Write(Path.Combine(target, "nxmhandler.exe"), "x");
        Call("RegisterNxmHandler", target);
        Expect(PathsEqual((string)Call("RegisteredNxmHandler"), Path.Combine(target, "nxmhandler.exe")), "nxm:// opens this handler");
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey nxm = user.OpenSubKey(@"Software\Classes\nxm"))
            Expect((string)nxm.GetValue("") == "URL:NXM Protocol" && nxm.GetValue("URL Protocol") != null, "as nxmhandler.exe writes it");
        registryThrows = true;
        Expect((string)Call("RegisteredNxmHandler") == "", "a registry that can't be read: none");
        Expect((string)Call("RegisteredNxmCommand") == "", "nor the whole command");
        registryThrows = false;

        string ini = Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"ModOrganizer\nxmhandler.ini");
        Write(Path.Combine(target, "kept.exe"), "x");
        string text = "[General]\r\nnoregister=false\r\n\r\n[handlers]\r\n1\\games=skyrimse\r\n1\\executable=" + Escaped(Path.Combine(target, "ModOrganizer.exe")) +
            "\r\n1\\arguments=\r\nsize=4\r\n2\\games=fallout4\r\n2\\executable=\"" + Escaped(P("n", "vortex", "Vortex.exe")) + "\"\r\n2\\arguments=-d\r\n" +
            "3\\games=oblivion\r\n3\\executable=" + Escaped(Path.Combine(target, "kept.exe")) + "\r\n4\\games=none\r\nunknown=1\r\n\r\n[Other]\r\nsize=9\r\n";
        // the handler still there: nothing changes
        Write(Path.Combine(target, "ModOrganizer.exe"), "x");
        Write(ini, text);
        DateTime written = File.GetLastWriteTimeUtc(ini);
        Thread.Sleep(20);
        Expect(((List<string>)Call("RemoveDeadNxmRegistration", target)).Count == 0 && File.ReadAllText(ini) == text, "a handler still there: nothing changes");
        File.Delete(Path.Combine(target, "ModOrganizer.exe"));
        File.Delete(Path.Combine(target, "nxmhandler.exe"));
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey command = user.CreateSubKey(@"Software\Classes\nxm\shell\open\command"))
            command.SetValue("", "\"" + P("n", "vortex", "nxm.exe") + "\" \"%1\"");
        Expect(((List<string>)Call("RemoveDeadNxmRegistration", target)).Count == 0, "the dead entries go");
        string after = File.ReadAllText(ini);
        Expect(!Contains(after, "skyrimse") && Contains(after, "1\\games=fallout4\r\n1\\executable=\"") && Contains(after, "2\\games=oblivion") &&
            Contains(after, "3\\games=none") && Contains(after, "size=3") && Contains(after, "[Other]\r\nsize=9") && Contains(after, "noregister=false") && Contains(after, "unknown=1"),
            "the others keep their text, renumbered: " + after);
        Expect((string)Call("RegisteredNxmHandler") != "", "an association to another program stays");
        // the association to this folder's handler, once it is gone
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey command = user.CreateSubKey(@"Software\Classes\nxm\shell\open\command"))
            command.SetValue("", Path.Combine(target, "nxmhandler.exe") + " %1");
        registryReadOnly = true;
        List<string> notes = (List<string>)Call("RemoveDeadNxmRegistration", target);
        Expect(notes.Count == 1 && Contains(notes[0], "nxm://"), "an association that can't be removed is named");
        registryReadOnly = false;
        notes = (List<string>)Call("RemoveDeadNxmRegistration", target);
        Expect(notes.Count == 0 && (string)Call("RegisteredNxmHandler") == "", "an association to the gone handler goes");
        // LF lines, no [handlers], no file
        Write(ini, "[handlers]\n1\\executable=" + Escaped(Path.Combine(target, "x.exe")) + "\nsize=1\n");
        Call("RemoveDeadNxmHandlerEntries", ini, target);
        Expect(File.ReadAllText(ini) == "[handlers]\nsize=0\n", "LF lines stay LF: " + File.ReadAllText(ini));
        Write(ini, "[General]\r\nx=1\r\n");
        Call("RemoveDeadNxmHandlerEntries", ini, target);
        Expect(File.ReadAllText(ini) == "[General]\r\nx=1\r\n", "no handler list: untouched");
        File.Delete(ini);
        Call("RemoveDeadNxmHandlerEntries", ini, target);
        Expect(!File.Exists(ini), "no file: none made");
        // the list in use: kept as it was, nothing left beside it
        Write(ini, text);
        using (new FileStream(ini, FileMode.Open, FileAccess.Read, FileShare.Read))
            notes = (List<string>)Call("RemoveDeadNxmRegistration", target);
        Expect(notes.Count == 1 && Contains(notes[0], "nxmhandler.ini") && File.ReadAllText(ini) == text, "a list in use: named and unchanged");
        Expect(!File.Exists(ini + ".mo2setup.tmp"), "and no half-written copy left beside it");
        File.SetAttributes(ini, FileAttributes.ReadOnly);
        notes = (List<string>)Call("RemoveDeadNxmRegistration", target);
        File.SetAttributes(ini, FileAttributes.Normal);
        Expect(File.ReadAllText(ini) == text || !Contains(File.ReadAllText(ini), "skyrimse"), "a read-only list: whole either way");
        Expect(!File.Exists(ini + ".mo2setup.tmp"), "a read-only list: no copy left beside it");
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "";
        Expect(((List<string>)Call("RemoveDeadNxmRegistration", target)).Count == 0, "no AppData: no list to check");
        folderOverride.Clear();
    }

    private static string Escaped(string path) { return path.Replace("\\", "\\\\"); }

    // ---- an installation as the setup leaves it
    private static void Program(string target, bool marker, params string[] extra)
    {
        foreach (string name in new[] { "ModOrganizer.exe", "unins000.exe", "uibase.dll", @"dlls\Qt6Core.dll", @"plugins\shipped.dll", "nxmhandler.exe" }.Concat(extra))
            Write(Path.Combine(target, name), "program " + name);
        if (marker) Write(Path.Combine(target, "MO2-Revamped.install"), "MO2-REVAMPED-INSTALLATION-MARKER");
    }

    private static object Request(string target, string mode, bool removeAll, bool removeAppData, bool forceClose)
    {
        object request = New("SetupRequest");
        Set(request, "TargetDirectory", target);
        Set(request, "Mode", Enum.Parse(setup.GetType("Mo2RevampedSetup.SetupMode", true), mode));
        Set(request, "RemoveAllRemainingContents", removeAll);
        Set(request, "RemoveRevampedAppData", removeAppData);
        Set(request, "ForceCloseMo2", forceClose);
        return request;
    }

    private static string UninstallKey(string target)
    {
        return @"Software\Microsoft\Windows\CurrentVersion\Uninstall\MO2Revamped-" + (string)Call("TargetKey", target);
    }

    private static void Register(string target, string displayName, string location)
    {
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.CreateSubKey(UninstallKey(target)))
        {
            entry.SetValue("DisplayName", displayName);
            entry.SetValue("DisplayVersion", "1.1.0");
            entry.SetValue("InstallLocation", location);
            entry.SetValue("UninstallString", "\"" + Path.Combine(location, "unins000.exe") + "\" --uninstall");
        }
    }

    private static bool Registered(string target)
    {
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            return entry != null;
    }

    // ---- 15. MO2 Revamped without an install record
    private static void Unregistered()
    {
        Exception error = Throws("UninstallUnregisteredMo2", Request(P("u", "none"), "Uninstall", false, false, false), null);
        Expect(error != null && Contains(error.Message, "ModOrganizer.exe"), "a folder without MO2 is refused");
        string documents = FolderFor(Environment.SpecialFolder.MyDocuments);
        Write(Path.Combine(documents, "ModOrganizer.exe"), "x");
        error = Throws("UninstallUnregisteredMo2", Request(documents, "Uninstall", false, false, false), null);
        Expect(error != null && Contains(error.Message, "protegida"), "Documents is refused");
        Expect(File.Exists(Path.Combine(documents, "ModOrganizer.exe")), "and nothing in it goes");

        // a standard installation, keeping the data
        string target = P("u", "std");
        Program(target, true);
        Write(Path.Combine(target, @"mods\m.esp"), "mod");
        Write(Path.Combine(target, @"logs\x.log"), "log");
        Write(Path.Combine(target, "notes.txt"), "user's");
        Write(Path.Combine(target, @"PortableInstances\P\ModOrganizer.ini"), "[Settings]\r\n");
        Register(target, "Mod Organizer 2", target);
        sessionUser = "someone-else";
        object result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, false, false), null);
        Expect((bool)Get(result, "Success") && (bool)Get(result, "HasWarnings"), "uninstalled, with the other account's warning");
        Expect(!File.Exists(Path.Combine(target, "ModOrganizer.exe")) && !Directory.Exists(Path.Combine(target, "dlls")),
            "the program and its leftovers go");
        Expect(File.Exists(Path.Combine(target, @"logs\x.log")), "without a record a \"logs\" folder may be the user's: it stays");
        Expect(File.Exists(Path.Combine(target, @"mods\m.esp")) && File.Exists(Path.Combine(target, "notes.txt")) &&
            File.Exists(Path.Combine(target, @"PortableInstances\P\ModOrganizer.ini")), "the data and the user's files stay");
        string details = (string)Get(result, "Details");
        Expect(Contains(details, "Los datos de usuario") && Contains(details, "se conservó"), "and it says so: " + details);
        Expect(!Registered(target), "Windows' entry goes");
        sessionUser = null;

        // everything of MO2's, the instances in AppData too
        target = P("u", "all");
        Program(target, true);
        Write(Path.Combine(target, @"mods\m.esp"), "mod");
        Write(Path.Combine(target, @"PortableInstances\P\ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(target, "notes.txt"), "user's");
        string data = Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), "MO2 Revamped");
        Write(Path.Combine(data, @"Instances\S\ModOrganizer.ini"), "[Settings]\r\n");
        result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", true, true, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && !Directory.Exists(Path.Combine(target, "mods")) && !Directory.Exists(Path.Combine(target, "PortableInstances")) &&
            !Directory.Exists(data) && File.Exists(Path.Combine(target, "notes.txt")), "MO2's data goes, the user's file stays: " + details);
        Expect(Contains(details, "La carpeta no estaba vacía") && Contains(details, "Se completó la limpieza"), "and it says so");

        // the instances, the shared data in use
        target = P("u", "appdata");
        Program(target, true);
        Write(Path.Combine(target, @"PortableInstances\P\ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(data, "held.txt"), "held");
        using (Lock(Path.Combine(data, "held.txt")))
            result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, true, false), null);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && (bool)Get(result, "HasWarnings") && Contains(details, "no se pudieron borrar todos sus datos") &&
            Directory.Exists(Path.Combine(target, "PortableInstances")), "shared data in use: said, and the instances inside stay: " + details);
        File.Delete(Path.Combine(data, "held.txt"));
        Program(target, true);
        result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, true, false), null);
        Expect((bool)Get(result, "Success") && Contains((string)Get(result, "Details"), "tus instancias") && !Directory.Exists(target), "with the instances: all of it, the folder too");

        // a file in use, a shortcut in use, the running uninstaller inside
        target = P("u", "held");
        Program(target, true, "helper.exe");
        string desktop = FolderFor(Environment.SpecialFolder.DesktopDirectory);
        Shortcut(Path.Combine(desktop, "Held.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        using (Lock(Path.Combine(target, "helper.exe")))
        using (Lock(Path.Combine(desktop, "Held.lnk")))
            result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && Contains(details, "Vuelve a ejecutar") && File.Exists(Path.Combine(target, "ModOrganizer.exe")) &&
            Contains(details, "Held.lnk") == false, "a file in use: the program stays to repeat it: " + details);
        Write(Path.Combine(target, "ModOrganizer.exe"), "x");
        Call("HoldUninstaller", Path.Combine(target, "unins000.exe"), Process.GetCurrentProcess().Id);
        scheduleResult = false;
        result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && Contains(details, "no pudo programar"), "the running uninstaller can't be queued: named: " + details);
        Write(Path.Combine(target, "ModOrganizer.exe"), "x");
        scheduleResult = true;
        Shortcut(Path.Combine(desktop, "Held.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        using (Lock(Path.Combine(desktop, "Held.lnk")))
            result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && (bool)Get(result, "HasWarnings") && Contains(details, "se retirará al cerrar") && Contains(details, "Held.lnk") &&
            scheduled.Count == 2 && File.Exists(Path.Combine(target, "unins000.exe")), "queued for when it closes; the shortcut in use named: " + details);
        Call("HoldUninstaller", null, 0);
        File.Delete(Path.Combine(desktop, "Held.lnk"));

        // a file in use and MO2 already gone: the entries still go
        target = P("u", "gone");
        Program(target, true);
        Write(Path.Combine(target, @"crashDumps\held.dmp"), "held");
        Register(target, "MO2 Revamped", target);
        using (Lock(Path.Combine(target, @"crashDumps\held.dmp")))
            result = Call("UninstallUnregisteredMo2", Request(target, "Uninstall", false, false, false), null);
        Expect(!(bool)Get(result, "Success") && !Registered(target) && !Contains((string)Get(result, "Details"), "Vuelve a ejecutar"), "the program gone: Windows' entry goes even with a leftover in use");
    }

    // ---- 16. an uninstall or restore with the install record
    private static string Installed(string name, bool marker, bool targetWasEmpty, params string[] extra)
    {
        string target = P("v", name);
        Program(target, marker, extra);
        Dictionary<string, string> files = new Dictionary<string, string>();
        foreach (string file in new[] { "ModOrganizer.exe", "unins000.exe", "uibase.dll", @"dlls\Qt6Core.dll", @"plugins\shipped.dll", "nxmhandler.exe" }.Concat(extra))
            files[file] = null;
        if (marker) files["MO2-Revamped.install"] = null;
        object state = State(target, files);
        Set(state, "TargetWasEmpty", targetWasEmpty);
        Call("SaveState", state);
        Register(target, "MO2 Revamped", target);
        return target;
    }

    private static object Record(string target) { return Call("LoadState", target); }

    private static void RestoreEntryMessages()
    {
        foreach (string scenario in new[] { "missing", "foreign", "unreadable", "neither", "no-version", "unknown-unreadable" })
        {
            string target = Installed("entry-" + scenario, true, false);
            object state = RestoreReady(target, "uibase.dll");
            if (scenario != "no-version" && scenario != "unknown-unreadable") Set(state, "PreviousDisplayVersion", "1.0.9");
            if (scenario == "neither")
            {
                object uninstaller = ((IList)Get(state, "Files")).Cast<object>().Single(f => (string)Get(f, "Path") == "unins000.exe");
                Set(uninstaller, "ExistedBefore", false);
            }
            Call("SaveState", state);
            bool absent = scenario == "missing" || scenario == "neither";
            if (absent)
                using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
                    machine.DeleteSubKeyTree(UninstallKey(target));
            if (scenario == "foreign") Register(target, "MO2 Revamped", P("v", "other-folder"));
            object result;
            registryThrows = scenario == "unreadable" || scenario == "unknown-unreadable";
            try { result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null); }
            finally { registryThrows = false; }
            string details = (string)Get(result, "Details");
            Expect((bool)Get(result, "Success") && Registered(target) == !absent &&
                File.Exists(Path.Combine(target, "unins000.exe")) == (scenario != "neither") &&
                (scenario == "no-version" ? Contains(details, "entrada de desinstalación se mantienen") :
                    !Contains(details, "entrada de desinstalación") && Contains(details, target)),
                "restore only reports a verified uninstall entry (" + scenario + "): " + details);
            if (scenario == "no-version" || scenario == "unknown-unreadable" || scenario == "foreign")
            {
                using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
                    Expect(entry != null && (string)entry.GetValue("DisplayVersion") == (scenario == "no-version" ? null : "1.1.0"),
                        "only clear the version of a writable matching entry: " + scenario);
                if (scenario != "foreign")
                    Expect((string)Call("InstalledReleaseVersion", target) == "",
                        "an unknown restored version stays unknown when the entry is readable again: " + scenario);
            }
        }
    }

    private static void Reverse()
    {
        Exception error = Throws("ReverseInstall", Request(P("v", "nothing"), "Uninstall", false, false, false), null);
        Expect(error != null && Contains(error.Message, "solo se admite"), "a folder that isn't MO2 Revamped is refused");
        Expect(Throws("ReverseInstall", Request(P("v", "nothing"), "Restore", false, false, false), null) != null, "nor restored");
        string target = P("v", "norecord");
        Program(target, true);
        error = Throws("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect(error != null && Contains(error.Message, "copia previa"), "no record: nothing to restore");
        object result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Expect((bool)Get(result, "Success") && !Directory.Exists(target), "no record: uninstalled as MO2 without one");

        // a standard installation, keeping the data; the empty folders it created go too
        target = Installed(@"made\std", true, true);
        object state = Record(target);
        Set(state, "CreatedDirectory", P("v", "made"));
        Call("SaveState", state);
        Write(Path.Combine(target, @"logs\x.log"), "log");
        Shortcut(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Std.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        string details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && Contains(details, "AppData\\Local\\MO2 Revamped se conservaron"), "uninstalled: " + details);
        Expect(!Directory.Exists(P("v", "made")) && Record(target) == null && !Registered(target), "the folders it made, its record and Windows' entry go");
        Expect(!File.Exists(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Std.lnk")), "its shortcut goes");

        // the instances too
        target = Installed("std-all", true, false);
        Write(Path.Combine(target, @"IsolatedInstances\I\ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"MO2 Revamped\Instances\S\ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(target, "notes.txt"), "user's");
        result = Call("ReverseInstall", Request(target, "Uninstall", false, true, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && Contains(details, "también tus instancias") && Contains(details, "Se completó la limpieza") &&
            !Directory.Exists(Path.Combine(target, "IsolatedInstances")) && File.Exists(Path.Combine(target, "notes.txt")), "with the instances: " + details);
        Write(Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"MO2 Revamped\held.txt"), "held");
        target = Installed("std-held", true, false);
        Write(Path.Combine(target, @"IsolatedInstances\I\ModOrganizer.ini"), "[Settings]\r\n");
        using (Lock(Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"MO2 Revamped\held.txt")))
            result = Call("ReverseInstall", Request(target, "Uninstall", false, true, false), null);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && Contains(details, "no se pudieron borrar todos sus datos") && Directory.Exists(Path.Combine(target, "IsolatedInstances")),
            "shared data in use: named, the instances inside stay: " + details);
        Directory.Delete(Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), "MO2 Revamped"), true);

        // a portable copy keeping its data
        target = Installed("portable", true, false, "portable.txt");
        Write(Path.Combine(target, "ModOrganizer.ini"), "[Settings]\r\nmod_directory=%BASE_DIR%/plugins/mymods\r\n");
        Write(Path.Combine(target, @"plugins\mymods\m.esp"), "mod");
        result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && Contains(details, "se conservaron los datos personales") && File.Exists(Path.Combine(target, @"plugins\mymods\m.esp")) &&
            File.Exists(Path.Combine(target, "ModOrganizer.ini")), "a portable copy keeps its data, also inside a program folder: " + details);

        // everything, the folder empty when MO2 came: all of it goes, the copy of the earlier version too
        target = Installed("whole", true, true);
        state = Record(target);
        string backup = BackupFor(target);
        Write(Path.Combine(backup, "old.txt"), "old");
        Set(state, "BackupDirectory", backup);
        Call("SaveState", state);
        Write(Path.Combine(target, @"mods\m.esp"), "mod");
        Write(Path.Combine(target, "MyStuff.txt"), "user's, added later");
        Register(P("v", "whole-mo2"), "Mod Organizer 2", target);
        result = Call("ReverseInstall", Request(target, "Uninstall", true, false, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && !Directory.Exists(target) && !Directory.Exists(backup) && Contains(details, "También se eliminó la copia"), "the whole folder: " + details);
        Expect(!Registered(P("v", "whole-mo2")), "and other MO2 entries for it");

        // everything, the folder not empty before: only MO2's
        target = Installed("mixed", true, false);
        Write(Path.Combine(target, @"mods\m.esp"), "mod");
        Write(Path.Combine(target, @"Game\game.exe"), "the user's");
        result = Call("ReverseInstall", Request(target, "Uninstall", true, false, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && !Directory.Exists(Path.Combine(target, "mods")) && File.Exists(Path.Combine(target, @"Game\game.exe")) &&
            Contains(details, "La carpeta no estaba vacía"), "a folder that held other things: only MO2's goes: " + details);

        // something in use: the record says so and the uninstall can be repeated
        target = Installed("held", true, false);
        Write(Path.Combine(target, @"crashDumps\held.dmp"), "held");
        using (Lock(Path.Combine(target, "uibase.dll")))
            result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && (string)Get(Record(target), "Status") == "UninstallNeedsAttention" && Contains(details, "uibase.dll") &&
            File.Exists(Path.Combine(target, "ModOrganizer.exe")) && Registered(target), "a file in use: named, program and entry kept: " + details);
        File.Delete(Path.Combine(target, "MO2-Revamped.install"));
        result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Expect((bool)Get(result, "Success") && !Directory.Exists(target), "repeated from its record once the marker is gone");

        // a backup of another folder
        target = Installed("badbackup", true, false);
        state = Record(target);
        Set(state, "BackupDirectory", P("v", "elsewhere"));
        Call("SaveState", state);
        error = Throws("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Expect(error != null && Contains(error.Message, "no coincide") && File.Exists(Path.Combine(target, "ModOrganizer.exe")), "a backup elsewhere: refused, nothing goes");

        // a backup that can't be cleaned, the running uninstaller inside, a dead shortcut in use
        target = Installed("deferred", true, false);
        state = Record(target);
        backup = BackupFor(target);
        Write(Path.Combine(backup, "held.txt"), "held");
        Set(state, "BackupDirectory", backup);
        Call("SaveState", state);
        Shortcut(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Deferred.lnk"), Path.Combine(target, "ModOrganizer.exe"));
        Call("HoldUninstaller", Path.Combine(target, "unins000.exe"), Process.GetCurrentProcess().Id);
        using (Lock(Path.Combine(backup, "held.txt")))
        using (Lock(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Deferred.lnk")))
            result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Call("HoldUninstaller", null, 0);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && Contains(details, "recuperación") && Contains(details, "Deferred.lnk") && Contains(details, "se retirará al cerrar"),
            "named: the backup, the shortcut, the uninstaller queued: " + details);
        File.Delete(Path.Combine(FolderFor(Environment.SpecialFolder.DesktopDirectory), "Deferred.lnk"));

        // restore
        target = Installed("restore", true, false);
        state = Record(target);
        error = Throws("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect(error != null && Contains(error.Message, "No se encontró la copia"), "restore without a backup: refused");
        backup = BackupFor(target);
        Directory.CreateDirectory(backup);
        Set(state, "BackupDirectory", backup);
        Set(((IList)Get(state, "Files"))[0], "ExistedBefore", true);
        Call("SaveState", state);
        error = Throws("ReverseInstall", Request(target, "Restore", false, false, false), null);
        Expect(error != null && Contains(error.Message, "no contiene archivos"), "a backup without the earlier files: refused");
        state = RestoreReady(target, "uibase.dll");
        IList files = (IList)Get(state, "Files");
        object bad = New("InstallFileState");
        Set(bad, "Path", @"..\escape.txt");
        Set(bad, "ExistedBefore", true);
        files.Insert(0, bad);
        string desktopFolder = FolderFor(Environment.SpecialFolder.DesktopDirectory);
        Set(state, "PreviousDisplayVersion", "1.0.9");
        Set(state, "CreatedShortcutPaths", new List<string> { Path.Combine(desktopFolder, "New.lnk") });
        Set(state, "ShortcutPaths", new List<string> { Path.Combine(desktopFolder, "New.lnk"), Path.Combine(desktopFolder, "Old.lnk") });
        Call("SaveState", state);
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect(!(bool)Get(result, "Success") && (string)Get(Record(target), "Status") == "RestoreNeedsAttention" && Contains(details, "escape.txt"),
            "a path out of the folder is refused and named: " + details);
        files.Remove(bad);
        Set(state, "Status", "Completed");
        Call("SaveState", state);
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && File.ReadAllText(Path.Combine(target, "uibase.dll")) == "earlier uibase.dll" && Contains(details, "entrada de desinstalación se mantienen"),
            "restored, Windows' entry kept: " + details);
        object restored = Record(target);
        Expect((string)Get(restored, "Status") == "Completed" && (string)Get(restored, "Version") == "1.0.9" && ((IList)Get(restored, "Files")).Count == 1 &&
            ((List<string>)Get(restored, "ShortcutPaths")).Count == 1 && !Directory.Exists(backup),
            "the earlier version is recorded as installed: its files with a known original, its own shortcuts; the backup goes");
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
        using (RegistryKey entry = machine.OpenSubKey(UninstallKey(target)))
            Expect((string)entry.GetValue("DisplayVersion") == "1.0.9", "Windows shows the earlier version");

        // restore without the uninstaller: the entry goes
        target = Installed("restore2", true, false);
        state = RestoreReady(target, null);
        foreach (object file in (IList)Get(state, "Files"))
            if ((string)Get(file, "Path") == "unins000.exe") { Set(file, "ExistedBefore", false); Set(file, "InstalledSha256", "AA"); }
        Call("SaveState", state);
        File.Delete(Path.Combine(target, "unins000.exe"));
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        details = (string)Get(result, "Details");
        Expect((bool)Get(result, "Success") && Contains(details, "se retiró la entrada") && !Registered(target), "no uninstaller to keep: Windows' entry goes: " + details);
        // the version Windows can't take back: restored all the same
        target = Installed("restore3", true, false);
        state = RestoreReady(target, null);
        Set(state, "PreviousDisplayVersion", "1.0.9");
        Call("SaveState", state);
        registryThrows = true;
        result = Call("ReverseInstall", Request(target, "Restore", false, false, false), null);
        registryThrows = false;
        Expect((bool)Get(result, "Success") && File.ReadAllText(Path.Combine(target, "ModOrganizer.exe")) == "earlier ModOrganizer.exe", "a version Windows won't take back: still restored");

        // a record that says it is already uninstalled: as MO2 without one
        target = Installed("recorded-gone", true, false);
        state = Record(target);
        Set(state, "Status", "Uninstalled");
        Call("SaveState", state);
        result = Call("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Expect((bool)Get(result, "Success") && !Directory.Exists(target), "an old record: uninstalled without it");

        // MO2 of the folder still open, or a game started from it
        target = Installed("open", true, false);
        Process sleeper = Sleeper(target, 60000);
        state = Record(target);
        foreach (object file in (IList)Get(state, "Files"))
            if ((string)Get(file, "Path") == "ModOrganizer.exe") Set(file, "InstalledSha256", Hash(Path.Combine(target, "ModOrganizer.exe")));
        Call("SaveState", state);
        processes["ModOrganizer"] = Running(sleeper);
        processes["eldenring"] = Running(sleeper);
        error = Throws("ReverseInstall", Request(target, "Uninstall", false, false, true), null);
        Expect(error != null && Contains(error.Message, "Elden Ring o Nightreign") && File.Exists(Path.Combine(target, "uibase.dll")), "a game started from it: refused, nothing goes");
        processes.Remove("eldenring");
        error = Throws("ReverseInstall", Request(target, "Uninstall", false, false, false), null);
        Expect(error != null && Contains(error.Message, "MO2 sigue abierto") && File.Exists(Path.Combine(target, "uibase.dll")), "MO2 open: refused, nothing goes");
        result = Call("ReverseInstall", Request(target, "Uninstall", false, false, true), null);
        Expect(sleeper.HasExited, "forced: this folder's MO2 is closed");
        sleeper.WaitForExit();
    }

    // ---- 17. the Elden Ring / Nightreign shared saves stay with every option
    private static void SharedSaves()
    {
        string local = FolderFor(Environment.SpecialFolder.LocalApplicationData);
        // the earlier groups' installations: none shares AppData's instances with these
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, RegistryView.Registry64))
            machine.DeleteSubKeyTree(@"Software\Microsoft\Windows\CurrentVersion\Uninstall", false);
        foreach (bool wasEmpty in new[] { true, false })
        {
            string target = Installed(wasEmpty ? "saves-whole" : "saves-mixed", true, wasEmpty, "portable.txt");
            Write(Path.Combine(target, @"Elden Ring Shared Saves\ER0000.sl2"), "save");
            Write(Path.Combine(target, @"Nightreign Shared Saves Backups\b\NR0000.sl2"), "backup");
            Write(Path.Combine(target, @"mods\m\m.esp"), "mod");
            Write(P("v", "saves-outside-" + wasEmpty, "old.sl2"), "linked save");
            Junction(Path.Combine(target, "Elden Ring Global Save Backups"), P("v", "saves-outside-" + wasEmpty));
            Write(Path.Combine(target, @"PortableInstances\P\ModOrganizer.ini"), "[Settings]\r\n");
            Write(Path.Combine(target, @"PortableInstances\P\Nightreign Shared Saves\NR0000.sl2"), "instance save");
            Write(Path.Combine(target, @"PortableInstances\P\mods\x.esp"), "mod");
            Write(Path.Combine(target, @"profiles\Default\Elden Ring Shared Saves\inside.sl2"), "a profile's own");
            // a save a migration copied, in the record as data
            object state = Record(target);
            object copied = New("InstallFileState");
            Set(copied, "Path", @"Elden Ring Shared Saves\ER0000.sl2");
            Set(copied, "InstalledSha256", Hash(Path.Combine(target, @"Elden Ring Shared Saves\ER0000.sl2")));
            Set(copied, "IsUserData", true);
            ((IList)Get(state, "Files")).Add(copied);
            Call("SaveState", state);
            object result = Call("ReverseInstall", Request(target, "Uninstall", true, false, false), null);
            string how = wasEmpty ? "the whole folder" : "MO2's data by name";
            Expect((bool)Get(result, "Success"), how + ": done: " + Get(result, "Details"));
            Expect(File.Exists(Path.Combine(target, @"Elden Ring Shared Saves\ER0000.sl2")) && File.Exists(Path.Combine(target, @"Nightreign Shared Saves Backups\b\NR0000.sl2")),
                how + ": the shared saves and their backups stay");
            Expect(Directory.Exists(Path.Combine(target, "Elden Ring Global Save Backups")) && File.Exists(P("v", "saves-outside-" + wasEmpty, "old.sl2")),
                how + ": a link to them stays, and what it points to");
            Expect(File.Exists(Path.Combine(target, @"PortableInstances\P\Nightreign Shared Saves\NR0000.sl2")) && !File.Exists(Path.Combine(target, @"PortableInstances\P\mods\x.esp")),
                how + ": an instance's shared saves stay inside the folder that goes");
            Expect(!Directory.Exists(Path.Combine(target, "mods")) && !File.Exists(Path.Combine(target, "ModOrganizer.exe")), how + ": the rest goes");
        }

        // the instances inside and in AppData, removed on purpose
        string std = Installed("saves-std", true, false);
        Write(Path.Combine(std, @"IsolatedInstances\I\ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(std, @"IsolatedInstances\I\Elden Ring Shared Saves Backups\b.sl2"), "backup");
        Write(Path.Combine(std, @"IsolatedInstances\I\mods\x.esp"), "mod");
        string global = Path.Combine(local, @"MO2 Revamped\Instances\S");
        Write(Path.Combine(global, "ModOrganizer.ini"), "[Settings]\r\n");
        Write(Path.Combine(global, @"Elden Ring Shared Saves\ER0000.sl2"), "global save");
        Write(Path.Combine(global, @"mods\x.esp"), "mod");
        object removed = Call("ReverseInstall", Request(std, "Uninstall", false, true, false), null);
        Expect((bool)Get(removed, "Success") && File.Exists(Path.Combine(std, @"IsolatedInstances\I\Elden Ring Shared Saves Backups\b.sl2")) &&
            !File.Exists(Path.Combine(std, @"IsolatedInstances\I\mods\x.esp")), "the instances inside go, their shared saves stay: " + Get(removed, "Details"));
        Expect(File.Exists(Path.Combine(global, @"Elden Ring Shared Saves\ER0000.sl2")) && !File.Exists(Path.Combine(global, @"mods\x.esp")) &&
            !File.Exists(Path.Combine(global, "ModOrganizer.ini")), "the instances in AppData go, their shared saves stay");
        Directory.Delete(Path.Combine(local, "MO2 Revamped"), true);

        // without a record
        string bare = P("v", "saves-bare");
        Program(bare, true);
        Write(Path.Combine(bare, @"Nightreign Global Save Backups\g.sl2"), "save");
        Write(Path.Combine(bare, @"mods\m.esp"), "mod");
        removed = Call("UninstallUnregisteredMo2", Request(bare, "Uninstall", true, false, false), null);
        Expect((bool)Get(removed, "Success") && File.Exists(Path.Combine(bare, @"Nightreign Global Save Backups\g.sl2")) && !Directory.Exists(Path.Combine(bare, "mods")),
            "MO2 without a record: its shared saves stay too");

        // what can't be read is skipped: an invalid folder, no AppData, an instance whose
        // ModOrganizer.ini names an impossible base folder
        Expect(((List<string>)Call("SharedSaveFolders", "bad|path", false)).Count == 0, "an invalid folder: no shared saves");
        string odd = P("v", "saves-odd");
        Write(Path.Combine(odd, @"Elden Ring Shared Saves\ER0000.sl2"), "save");
        Write(Path.Combine(odd, @"PortableInstances\Q\ModOrganizer.ini"), "[Settings]\r\nbase_directory=bad|path\r\n");
        Write(Path.Combine(odd, @"PortableInstances\Q\Nightreign Shared Saves\NR0000.sl2"), "instance save");
        folderOverride[Environment.SpecialFolder.LocalApplicationData] = "";
        List<string> saves = (List<string>)Call("SharedSaveFolders", odd, true);
        folderOverride.Clear();
        Expect(saves.Count == 2 && Has(saves, Path.Combine(odd, "Elden Ring Shared Saves")) &&
            Has(saves, Path.Combine(odd, @"PortableInstances\Q\Nightreign Shared Saves")),
            "no AppData and an impossible base folder: the shared saves by their names: " + String.Join("; ", saves));

        // a data folder that can't be read stays and is named; the rest goes
        string unread = P("v", "saves-unread");
        Write(Path.Combine(unread, @"cache\c"), "c");
        Write(Path.Combine(unread, @"mods\m.esp"), "mod");
        Deny(Path.Combine(unread, "cache"));
        List<string> notes = (List<string>)Call("RemoveInstanceData", unread, new List<string>());
        Allow(Path.Combine(unread, "cache"));
        Expect(File.Exists(Path.Combine(unread, @"cache\c")) && !Directory.Exists(Path.Combine(unread, "mods")) &&
            notes.Any(n => n.StartsWith("cache (")), "a data folder that can't be read: " + String.Join("; ", notes));
    }

    private static string BackupFor(string target)
    {
        return Path.Combine(FolderFor(Environment.SpecialFolder.LocalApplicationData), @"MO2 Revamped Installer\backups", (string)Call("TargetKey", target), "1");
    }

    // an update's record: every file there before it, its earlier copy in the backup
    private static object RestoreReady(string target, string owned)
    {
        object state = Record(target);
        string backup = BackupFor(target);
        Set(state, "BackupDirectory", backup);
        foreach (object file in (IList)Get(state, "Files"))
        {
            string path = (string)Get(file, "Path");
            Write(Path.Combine(backup, path), path == "MO2-Revamped.install" ? "MO2-REVAMPED-INSTALLATION-MARKER" : "earlier " + path);
            Set(file, "ExistedBefore", true);
            Set(file, "OriginalSha256", Hash(Path.Combine(backup, path)));
            Set(file, "OwnedByRevamped", path == owned);
        }
        Call("SaveState", state);
        return state;
    }
}
