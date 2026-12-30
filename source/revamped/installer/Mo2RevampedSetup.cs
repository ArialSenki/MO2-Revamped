using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Microsoft.Win32;

namespace Mo2RevampedSetup
{
    internal enum SetupMode { Fresh, EldenRingPortable, Update, Migrate, Restore, Uninstall }
    internal enum InstanceKind { Portable, Standard }

    public sealed class PayloadManifest
    {
        public string Version { get; set; }
        public long TotalBytes { get; set; }
        public List<PayloadFile> Files { get; set; }
    }

    public sealed class PayloadFile
    {
        public string Path { get; set; }
        public long Length { get; set; }
        public string Sha256 { get; set; }
    }

    public sealed class InstallState
    {
        public string TargetDirectory { get; set; }
        public string BackupDirectory { get; set; }
        // After losing a record, a later successful update still cannot tell
        // which edits were in its predecessors. Rotate only the named copy.
        public bool HasUnidentifiedBackups { get; set; }
        // This update found differing live files but no trusted reference.
        // Nobody can distinguish a local edit from a previous release here.
        public bool BackupNeedsReview { get; set; }
        public string Status { get; set; }
        public string Version { get; set; }
        // Unlike a legacy inventory with no version field, a rollback can
        // explicitly know that Windows may still list the discarded release.
        public bool RestoredVersionUnknown { get; set; }
        public string InstalledAt { get; set; }
        public List<InstallFileState> Files { get; set; }
        public List<string> ShortcutPaths { get; set; }
        // Update only: shortcuts that did not exist before the update and the
        // version shown in Windows before it, so a restore can undo just that.
        public List<string> CreatedShortcutPaths { get; set; }
        public string PreviousDisplayVersion { get; set; }
        // the highest folder the first installation created (empty when the
        // folder already existed): an uninstall removes empty folders up to
        // it, never above. Kept across updates.
        public string CreatedDirectory { get; set; }
        // whether the folder was empty (or new) when MO2 was first installed
        public bool TargetWasEmpty { get; set; }
        // the names at the top of the folder before MO2 was first installed
        // (kept across updates); null when not known (a record from before
        // 1.1.0-beta.20, or an update with no record of the first installation).
        // A "logs" folder, a crash dump or a .log there is the user's, not MO2's.
        public List<string> EntriesBefore { get; set; }
        // the serial number of the volume the folder is on (hex; empty when
        // unknown): a drive letter another disk took since says nothing about
        // whether the installation is gone
        public string VolumeSerial { get; set; }
        // the nxm:// command of another program the installation replaced
        // (the user chose to): an uninstall gives the links back to it while
        // its program is there. Kept across updates.
        public string PreviousNxmCommand { get; set; }
    }

    public sealed class InstallFileState
    {
        public string Path { get; set; }
        public bool ExistedBefore { get; set; }
        public string InstalledSha256 { get; set; }
        public string OriginalSha256 { get; set; }
        // A replaced local edit has three different hashes: the new package,
        // the bytes in the backup and the package before the edit. Only the
        // last one belongs in the restored program's inventory.
        public string PreviousInstalledSha256 { get; set; }
        // A newly shipped path may already contain a local file that was
        // never in the earlier package. It has no earlier package hash.
        public bool ReplacedUntrackedFile { get; set; }
        public bool IsPortableMarker { get; set; }
        public bool IsUserData { get; set; }
        // Installed by an earlier MO2 Revamped setup (kept across updates):
        // uninstalling removes it instead of putting the older version back.
        public bool OwnedByRevamped { get; set; }
        // A file of the previous version that the update removed; Restore
        // puts it back from the update's backup.
        public bool RemovedByUpdate { get; set; }
        // A file of the previous version, changed after it was installed, that
        // the update left in place: InstalledSha256 is still what that version
        // installed, so an uninstall (also after a restore) keeps naming it.
        public bool KeptAsChanged { get; set; }
    }

    // filled from the window's JSON request (JavaScriptSerializer) or the
    // silent switches; some fields only ever come from the JSON
#pragma warning disable 0649
    internal sealed class SetupRequest
    {
        public SetupMode Mode;
        public InstanceKind InstanceKind;
        public string TargetDirectory;
        public string SourceInstallDirectory;
        public string SourceDataDirectory;
        public string[] ApprovedMigrationRoots;
        public bool CopyProfiles;
        public bool CopyMods;
        public bool CopyDownloads;
        public bool CopyOverwrite;
        public bool CopySettings;
        public bool CopyCategories;
        public bool StartMenuShortcut;
        public bool DesktopShortcut;
        public bool LaunchWhenDone;
        public bool ForceCloseMo2;
        public bool RemoveAllRemainingContents;
        public bool RemoveRevampedAppData;
        // an uninstall also removes the program files of its record that changed
        // after the installation (a copy of each is kept); only the window asks
        // for it, after an uninstall that kept them, never a silent run
        public bool RemoveModifiedProgramFiles;
        // a new installation into a folder that kept its data after an uninstall
        public bool ReinstallOverKeptData;
        // HKCU\Software\Classes\nxm opens Nexus links with this nxmhandler.exe
        public bool RegisterNxmHandler;
        // the live handler of another program the user saw and chose to
        // replace; any other live handler is left as it is
        public string NxmHandlerToReplace;
    }
#pragma warning restore 0649

    internal static class Program
    {
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetDefaultDllDirectories(uint directoryFlags);

        // cov-exclude-begin: the entry point sets the DLL search policy of the whole process and ends in a modal message box; its parts are tested one by one (TryHandleCommandLine, TryRunSilent, TryLaunchQtInstaller)
        [STAThread]
        private static void Main(string[] args)
        {
            InstallerBackend.EnableLongPaths();
            // DLLs Windows or .NET load by name from here on come from
            // System32 only, never from the folder the setup was started
            // in (Downloads): see DefaultDllImportSearchPaths in AssemblyInfo
            const uint LoadLibrarySearchSystem32 = 0x00000800;
            try { SetDefaultDllDirectories(LoadLibrarySearchSystem32); }
            catch (EntryPointNotFoundException) { }
            if (WineHost.MissingSystemImports(args)) { Environment.Exit(3); return; }
            // what this process and its helpers start must never hold the
            // folder being removed (a double-clicked unins000.exe starts in
            // it): Windows can't delete a folder that is a current directory
            InstallerBackend.LeaveStartDirectory();
            if (InstallerBackend.TryHandleCommandLine(args)) return;
            SetupDiagnostics.Initialize(args);
            if (InstallerBackend.RefuseUnsupportedWindows(args, delegate(string reason)
                {
                    MessageBox.Show(reason, InstallerText.T("MO2 Revamped - Error"), MessageBoxButtons.OK, MessageBoxIcon.Error);
                })) return;
            if (InstallerBackend.TryRunSilent(args)) return;
            try
            {
                if (InstallerBackend.TryLaunchQtInstaller(args)) return;
                // every release embeds the Qt window (Build-Release.ps1 stops
                // without it); a file without it is damaged or incomplete
                throw new InvalidOperationException(InstallerText.T("Falta la ventana del instalador dentro de este archivo. Descarga de nuevo el instalador de MO2 Revamped."));
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("The installer UI terminated unexpectedly.", ex);
                string logPath = SetupDiagnostics.CurrentPath;
                MessageBox.Show(
                    String.Format(
                        InstallerText.T("El asistente encontró un error inesperado.\n\n{0}{1}"),
                        ex.GetBaseException().Message,
                        String.IsNullOrEmpty(logPath) ? "" : "\n\n" +
                            String.Format(InstallerText.T("Registro detallado: {0}"), logPath)),
                    InstallerText.T("MO2 Revamped - Error"),
                    MessageBoxButtons.OK,
                    MessageBoxIcon.Error);
            }
        }
        // cov-exclude-end
    }

    internal sealed class OperationResult
    {
        public bool Success;
        public string Message;
        public string Details;
        public string LaunchPath;
        // it worked, with something the user should read (a missing
        // shortcut, a link left behind): "Close when finished" waits for them
        public bool HasWarnings;
        public bool MissingVcRuntime;
        // an uninstall's program files kept because they changed after the
        // installation: the window offers to remove them too
        public int ModifiedProgramFiles;
    }

    // what an uninstall does with the program files of its record that changed
    // after the installation: kept and named (CopyRoot null), or, when the user
    // asked, copied below CopyRoot and removed
    internal sealed class ChangedProgramFiles
    {
        public string CopyRoot;
        public readonly List<string> Kept = new List<string>();
        public readonly List<string> Removed = new List<string>();
    }

    internal static class SetupDiagnostics
    {
        private static readonly object Sync = new object();
        private static string CurrentLog;
        private static string LastProgressStage = "";
        private static string setupVersion;

        // the release this setup belongs to (AssemblyInformationalVersion,
        // which Build-Release.ps1 checks against its own version)
        public static string SetupVersion
        {
            get
            {
                if (setupVersion == null)
                {
                    string version = "";
                    try
                    {
                        object[] attributes = Assembly.GetExecutingAssembly().GetCustomAttributes(typeof(AssemblyInformationalVersionAttribute), false);
                        if (attributes.Length > 0) version = ((AssemblyInformationalVersionAttribute)attributes[0]).InformationalVersion ?? "";
                    }
                    catch { } // cov-exclude: the setup's own assembly always has its version, and reading it doesn't throw
                    setupVersion = version;
                }
                return setupVersion;
            }
        }

        public static string CurrentPath
        {
            get { lock (Sync) return CurrentLog ?? ""; }
        }

        public static void Initialize(string[] args)
        {
            lock (Sync) CurrentLog = null;
            try
            {
                // Verify the whole chain before the first write or rotation.
                // An unavailable or untrusted log directory means no log.
                string root = InstallerBackend.LogFolder();
                using (SafeFiles.Staging locks = new SafeFiles.Staging())
                {
                    InstallerBackend.HoldWorkingFolder(locks, root, true);
                    string suffix = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N");
                    string path = Path.Combine(root, "setup-" + suffix + ".log");
                    SetupEngine.Changing("write", path);
                    using (locks.OpenLog(path, true)) { }
                    lock (Sync) CurrentLog = path;

                    Info("Installer session started.");
                    Info("Product: MO2 Revamped setup " + SetupVersion + "; assembly " + (Assembly.GetExecutingAssembly().GetName().Version ?? new Version(0, 0)) +
                        "; OS: " + Environment.OSVersion.VersionString +
                        "; .NET: " + Environment.Version +
                        "; 64-bit process: " + Environment.Is64BitProcess + ".");
                    Info("Command: " + Environment.CommandLine);
                    Info("Review this local log before sharing; operation paths may contain private Windows account or folder names.");
                    if (CurrentPath == path) PruneOldLogs(root);
                }
            }
            catch
            {
                lock (Sync) CurrentLog = null;
            }
        }

        // a run that most times has nothing to say (the window's question
        // when it opens): its log is started by the first line written to it,
        // so a run that writes nothing leaves no log. Null ends the wait.
        private static string[] deferredArgs;
        public static void InitializeOnFirstWrite(string[] args)
        {
            lock (Sync) deferredArgs = args;
        }

        public static void BeginOperation(SetupRequest request)
        {
            lock (Sync) LastProgressStage = "";
            if (request == null)
            {
                Info("Operation started without a request object.");
                return;
            }
            Info("Operation started: mode=" + request.Mode +
                "; instance=" + request.InstanceKind +
                "; target='" + request.TargetDirectory + "'" +
                "; source install='" + request.SourceInstallDirectory + "'" +
                "; source data='" + request.SourceDataDirectory + "'.");
            Info("Options: profiles=" + request.CopyProfiles +
                "; mods=" + request.CopyMods +
                "; downloads=" + request.CopyDownloads +
                "; overwrite=" + request.CopyOverwrite +
                "; settings=" + request.CopySettings +
                "; categories=" + request.CopyCategories +
                "; Start menu shortcut=" + request.StartMenuShortcut +
                "; desktop shortcut=" + request.DesktopShortcut +
                "; launch when done=" + request.LaunchWhenDone +
                "; register nxm links=" + request.RegisterNxmHandler +
                "; reinstall over kept data=" + request.ReinstallOverKeptData +
                "; force close MO2=" + request.ForceCloseMo2 +
                "; remove all contents=" + request.RemoveAllRemainingContents +
                "; remove MO2 Revamped AppData=" + request.RemoveRevampedAppData +
                "; remove changed program files=" + request.RemoveModifiedProgramFiles + ".");
        }

        public static void Progress(int percent, string message)
        {
            if (String.IsNullOrWhiteSpace(message)) return;
            string stage = message;
            int marker = stage.IndexOf(" (", StringComparison.Ordinal);
            if (marker >= 0) stage = stage.Substring(0, marker);
            stage = stage.TrimEnd('.', '…');
            lock (Sync)
            {
                if (String.Equals(stage, LastProgressStage, StringComparison.Ordinal)) return;
                LastProgressStage = stage;
            }
            Info("Progress " + Math.Max(0, Math.Min(100, percent)) + "%: " + stage);
        }

        public static void Info(string message)
        {
            Write("INFO", message);
        }

        public static void Error(string message, Exception error)
        {
            Write("ERROR", message + Environment.NewLine +
                (error == null ? "No exception details were supplied." : error.ToString()));
        }

        private static void Write(string level, string message)
        {
            string path = CurrentPath;
            if (String.IsNullOrEmpty(path))
            {
                string[] pending;
                lock (Sync) { pending = deferredArgs; deferredArgs = null; }
                if (pending == null) return;
                Initialize(pending);
                path = CurrentPath;
                if (String.IsNullOrEmpty(path)) return;
            }
            try
            {
                string stamp = DateTimeOffset.Now.ToString("yyyy-MM-dd HH:mm:ss.fff zzz");
                string normalized = (message ?? "").Replace("\r\n", "\n").Replace("\r", "\n");
                string[] lines = normalized.Split('\n');
                StringBuilder text = new StringBuilder();
                for (int i = 0; i < lines.Length; i++)
                {
                    text.Append(i == 0 ? "[" + stamp + " " + level + "] " : "    ")
                        .AppendLine(lines[i]);
                }
                lock (Sync)
                using (SafeFiles.Staging locks = new SafeFiles.Staging())
                {
                    if (path != CurrentLog) return;
                    InstallerBackend.HoldWorkingFolder(locks, Path.GetDirectoryName(path), false);
                    SetupEngine.Changing("write", path);
                    using (FileStream log = locks.OpenLog(path, false))
                    {
                        if (InstallerBackend.IsElevated() && SetupEngine.ChangeableByOthers(path) != null)
                            throw new UnauthorizedAccessException(path);
                        log.Seek(0, SeekOrigin.End);
                        byte[] bytes = Encoding.UTF8.GetBytes(text.ToString());
                        log.Write(bytes, 0, bytes.Length);
                    }
                }
            }
            catch
            {
                // Diagnostics must never block installation or removal.
                lock (Sync) if (CurrentLog == path) CurrentLog = null;
            }
        }

        private static void PruneOldLogs(string root)
        {
            try
            {
                string current = CurrentPath;
                if (String.IsNullOrEmpty(current) ||
                    !String.Equals(Path.GetDirectoryName(current), root, StringComparison.OrdinalIgnoreCase) ||
                    !String.Equals(InstallerBackend.LogFolder(), root, StringComparison.OrdinalIgnoreCase)) return;
                FileInfo[] logs = new DirectoryInfo(root).GetFiles("setup-*.log")
                    .OrderByDescending(file => file.LastWriteTimeUtc).ToArray();
                foreach (FileInfo file in logs.Skip(10))
                {
                    if (String.Equals(file.FullName, current, StringComparison.OrdinalIgnoreCase)) continue;
                    try
                    {
                        if ((file.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                        if (InstallerBackend.IsElevated())
                        {
                            using (SafeFiles.Staging locks = new SafeFiles.Staging())
                            {
                                InstallerBackend.HoldWorkingFolder(locks, root, false);
                                locks.HoldFile(file.FullName);
                            }
                        }
                        SetupEngine.Changing("delete", file.FullName);
                        if (WineHost.NativeWine) file.Delete();
                        else SafeFiles.DeleteFile(file.FullName);
                    }
                    catch { }
                }
            }
            catch
            {
                // Log rotation is best effort.
            }
        }
    }

    internal static class SetupEngine
    {
        private const string StateFolder = "MO2 Revamped Installer";
        private const string LegacyStateFolder = "MO2 Fork Installer";
        private const string UninstallerFileName = "unins000.exe";

        // What the setup asks Windows for (its folders, the registry, the
        // running programs, the signed-in user) and every change it makes to
        // files, keys and processes go through here. The installer's tests
        // (tests\installer) put their own folders, registry key and processes
        // in these, and BeforeChange stops them before anything outside their
        // own folder could change; in the setup it is null.
        internal static Func<Environment.SpecialFolder, string> FolderPath = Environment.GetFolderPath;
        internal static Func<Guid, string> KnownFolderPath = WindowsKnownFolderPath;
        internal static Func<RegistryHive, RegistryView, RegistryKey> RegistryBase = RegistryKey.OpenBaseKey;
        internal static Func<string, Process[]> ProcessesNamed = Process.GetProcessesByName;
        internal static Func<bool> ElevatedProcess = IsElevatedProcess;
        internal static Func<int, string> SessionText = WindowsSessionText;
        // Fallback for an uninstaller still in use (overridden by tests).
        internal static Func<string, string, string, string, bool> ScheduleRunningUninstaller = ScheduleWithWindows;
        // the package list this setup carries (the uninstallers carry none)
        internal static Func<bool, PayloadManifest> PackageManifest = ReadManifest;
        // the files this setup carries (its package and package list), by resource name
#if SETUP_WORKER
        internal static Func<string, Stream> PayloadResource = InstallerBackend.WorkerResourceStream;
#else
        internal static Func<string, Stream> PayloadResource = Assembly.GetExecutingAssembly().GetManifestResourceStream;
#endif
        // Microsoft's Visual C++ runtime, installed when missing (see VcRuntime)
        internal delegate string RuntimeCheck(bool needX86, Action<string> report, out bool restartNeeded);
        internal static RuntimeCheck EnsureVcRuntime = VcRuntime.Ensure;
#pragma warning disable 0649
        internal static Action<string, string> BeforeChange;
#pragma warning restore 0649

        internal static void Changing(string what, string path)
        {
            Action<string, string> check = BeforeChange;
            if (check != null) check(what, path);
        }

        // through handles, links below the folders the setup works in refused (see SafeFiles)
        private static void CreateFolder(string path) { Changing("write", path); if (SafeFiles.Active) SafeFiles.CreateFolder(path); else Directory.CreateDirectory(path); }
        private static void DeleteFile(string path) { Changing("delete", path); if (SafeFiles.Active) SafeFiles.DeleteFile(path); else File.Delete(path); }
        private static void DeleteDirectory(string path) { DeleteDirectory(path, false); }
        private static void DeleteDirectory(string path, bool recursive) { Changing("delete", path); if (SafeFiles.Active) SafeFiles.DeleteDirectory(path, recursive); else Directory.Delete(path, recursive); }
        // a folder link (junction): the link only, read-only too; Windows sets the attribute on the link itself
        private static void DeleteFolderLink(string path)
        {
            FileAttributes attributes = File.GetAttributes(path);
            if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
            DeleteDirectory(path, false);
        }
        private static void SetAttributes(string path, FileAttributes attributes) { Changing("attributes", path); if (SafeFiles.Active) SafeFiles.SetAttributes(path, attributes); else File.SetAttributes(path, attributes); }
        private static void CopyFile(string source, string destination, bool overwrite)
        {
            Changing("write", destination);
            if (SafeFiles.Active) SafeFiles.CopyFile(source, destination, overwrite);
            else if (WineHost.NativeWine) File.Copy(source, destination, overwrite);
            else throw new InvalidOperationException("Windows could not verify file handles.");
        }
        private static void MoveFile(string source, string destination) { Changing("delete", source); Changing("write", destination); if (SafeFiles.Active) SafeFiles.Rename(source, destination, false); else File.Move(source, destination); }
        // the setup never asks for a backup here: with handles it is a rename over the file
        private static void SwapFile(string source, string destination, string backup, bool ignoreMetadataErrors)
        {
            Changing("delete", source);
            Changing("write", destination);
            if (SafeFiles.Active && backup == null) SafeFiles.Rename(source, destination, true);
            else File.Replace(source, destination, backup, ignoreMetadataErrors);
        }
        // a file to write: through a handle when the checks are on (see SafeFiles)
        private static FileStream CreateFileStream(string path, bool createNew)
        {
            Changing("write", path);
            if (SafeFiles.Active) return SafeFiles.Create(path, createNew);
            return new FileStream(path, createNew ? FileMode.CreateNew : FileMode.Create, FileAccess.Write, FileShare.None);
        }
        // the records, markers and small files the setup writes itself: on the
        // disk before the call returns (Flush(true)), so a power cut right after
        // never leaves an empty record or marker
        private static void WriteText(string path, string text, Encoding encoding)
        {
            byte[] preamble = encoding.GetPreamble();
            byte[] body = encoding.GetBytes(text);
            byte[] bytes = new byte[preamble.Length + body.Length];
            Buffer.BlockCopy(preamble, 0, bytes, 0, preamble.Length);
            Buffer.BlockCopy(body, 0, bytes, preamble.Length, body.Length);
            WriteBytes(path, bytes);
        }
        private static void WriteBytes(string path, byte[] bytes)
        {
            using (FileStream output = CreateFileStream(path, false))
            {
                output.Write(bytes, 0, bytes.Length);
                output.Flush(true);
            }
        }
        private static RegistryKey CreateRegistryKey(RegistryKey parent, string name) { Changing("registry", parent.Name + "\\" + name); return parent.CreateSubKey(name); }
        private static void DeleteRegistryTree(RegistryKey parent, string name) { Changing("registry", parent.Name + "\\" + name); parent.DeleteSubKeyTree(name); }
        private static void DeleteRegistryTree(RegistryKey parent, string name, bool throwOnMissing) { Changing("registry", parent.Name + "\\" + name); parent.DeleteSubKeyTree(name, throwOnMissing); }

        internal static string RevampedAppDataDirectory()
        {
            string localAppData = FolderPath(Environment.SpecialFolder.LocalApplicationData);
            if (String.IsNullOrWhiteSpace(localAppData))
                throw new InvalidOperationException(InstallerText.T("No se pudo determinar la carpeta AppData local."));

            string normalizedLocalAppData = NormalizeCleanupDirectory(localAppData);
            string dataDirectory = NormalizeCleanupDirectory(Path.Combine(normalizedLocalAppData, "MO2 Revamped"));
            if (!PathsEqual(Path.GetDirectoryName(dataDirectory), normalizedLocalAppData))
                throw new InvalidOperationException(InstallerText.T("La carpeta de datos de MO2 Revamped no está dentro de AppData local.")); // cov-exclude: the folder is made by Path.Combine directly below AppData, even at a drive's root

            return dataDirectory;
        }

        // a folder an uninstall (or a new installation) left half done: its
        // record still lists what is there, so the uninstall can be repeated
        // even when ModOrganizer.exe or the marker is already gone
        internal static bool HasRetryableRecord(string target)
        {
            try
            {
                if (String.IsNullOrWhiteSpace(target) || !Directory.Exists(target)) return false;
                InstallState state = LoadState(Path.GetFullPath(target));
                return state != null && (String.Equals(state.Status, "UninstallNeedsAttention", StringComparison.OrdinalIgnoreCase) ||
                                         String.Equals(state.Status, "Failed", StringComparison.OrdinalIgnoreCase));
            }
            catch { return false; } // cov-exclude: LoadState answers null and never throws
        }

        internal static bool UsesRevampedGlobalData(string target)
        {
            if (String.IsNullOrWhiteSpace(target)) return false;
            try
            {
                string directory = Path.GetFullPath(target);
                // a half-removed folder: its record tells whether it had markers
                if (!IsRevampedInstallation(directory) && HasRetryableRecord(directory))
                {
                    InstallState record = LoadState(directory);
                    return !record.Files.Exists(file => file.IsPortableMarker) &&
                        !File.Exists(Path.Combine(directory, "ModOrganizer.ini"));
                }
                if (!IsRevampedInstallation(directory)) return false;
                return !File.Exists(Path.Combine(directory, "eldenring-only.portable")) &&
                    !File.Exists(Path.Combine(directory, "portable.txt")) &&
                    !File.Exists(Path.Combine(directory, "ModOrganizer.ini"));
            }
            catch { return false; } // cov-exclude: LoadState answers a record with its file list or null, nothing here throws
        }

        private static readonly HashSet<string> Mo2ProgramDirectories = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "borderless", "dlls", "explorer++", "licenses", "loot", "platforms", "plugins",
            "qml", "resources", "styles", "stylesheets", "translations", "tutorials"
        };
        private static readonly HashSet<string> Mo2ProgramFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "ModOrganizer.exe", "helper.exe", "nxmhandler.exe", "QtWebEngineProcess.exe",
            "uibase.dll", "libcrypto-3-x64.dll", "libssl-3-x64.dll",
            "usvfs_proxy_x64.exe", "usvfs_proxy_x86.exe", "usvfs_x64.dll", "usvfs_x86.dll",
            "dump_running_process.bat", "MO2ForkUninstaller.exe", "MO2-Revamped.ico", "MO2-Revamped.install", "unins000.exe",
            "splash.png"
        };
#if INSTALLER_TEST
        private const RegistryHive UninstallHive = RegistryHive.CurrentUser;
        private const string UninstallKeyRoot = "Software\\MO2 Revamped Installer Test\\Uninstall\\";
#else
        private static RegistryHive UninstallHive
        {
            get { return WineHost.NativeWine ? RegistryHive.CurrentUser : RegistryHive.LocalMachine; }
        }
        private const string UninstallKeyRoot = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";
#endif
        private const string PayloadZipResource = "Mo2RevampedSetup.payload.zip";
        private const string EldenRingPayloadZipResource = "Mo2RevampedSetup.eldenring-payload.zip";
        private const string PayloadManifestResource = "Mo2RevampedSetup.payload-manifest.json";
        private const string EldenRingPayloadManifestResource = "Mo2RevampedSetup.eldenring-payload-manifest.json";
        private static readonly JavaScriptSerializer Json = CreateJsonSerializer();

        private static JavaScriptSerializer CreateJsonSerializer()
        {
            JavaScriptSerializer serializer = new JavaScriptSerializer();
            serializer.MaxJsonLength = Int32.MaxValue;
            serializer.RecursionLimit = 100;
            return serializer;
        }

        // one setup at a time per folder: a second window (or a silent run)
        // working on the same installation would mix two operations
        public static OperationResult Execute(SetupRequest request, BackgroundWorker worker)
        {
            if (request == null || String.IsNullOrWhiteSpace(request.TargetDirectory))
                throw new InvalidOperationException(InstallerText.T("Indica una carpeta válida."));
            if (request.Mode == SetupMode.Fresh || request.Mode == SetupMode.EldenRingPortable || request.Mode == SetupMode.Migrate)
            {
                string problem = InstallTargetProblem(request.TargetDirectory);
                if (problem != null) throw new InvalidOperationException(problem);
            }
            if (!WineHost.NativeWine && !SafeFiles.Active)
                throw new InvalidOperationException("Windows could not verify file handles.");
            SafeFiles.CheckPath(request.TargetDirectory);
            System.Threading.Mutex gate = null;
            SecurityIdentifier previousAccount = migrationAccount;
            try
            {
                // Refuse a different UAC account before closing MO2 or changing
                // anything. Resolve WTS once for this synchronous migration.
                if (request.Mode == SetupMode.Migrate && !WineHost.NativeWine)
                {
                    migrationAccount = MigrationSessionAccount();
                    RequireMigrationApproval(request, ExternalMigrationRoots(request));
                }
                gate = TargetGate(TargetKey(Path.GetFullPath(request.TargetDirectory)));
                bool owned;
                try { owned = gate.WaitOne(0); }
                catch (System.Threading.AbandonedMutexException) { owned = true; }
                if (!owned)
                    throw new InvalidOperationException(InstallerText.T("Otro instalador de MO2 Revamped ya está trabajando en esta carpeta. Espera a que termine y vuelve a intentarlo."));
                try { return ExecuteCore(request, worker); }
                finally
                {
                    gate.ReleaseMutex();
                    // Windows' entries of installations deleted by hand
                    RemoveOrphanUninstallEntries();
                }
            }
            finally
            {
                migrationAccount = previousAccount;
                if (gate != null) gate.Dispose();
            }
        }

        // the lock of one installation (its TargetKey), shared by every setup
        // process: Execute holds it for the whole task
        private static System.Threading.Mutex TargetGate(string key)
        {
            string name = "MO2RevampedSetup-" + key.ToUpperInvariant();
            bool created;
            try { return new System.Threading.Mutex(false, "Global\\" + name, out created); }
            catch (UnauthorizedAccessException) { return new System.Threading.Mutex(false, "Local\\" + name, out created); } // cov-exclude: only an account without the right to create global objects; the tests run as an administrator
        }

        private static OperationResult ExecuteCore(SetupRequest request, BackgroundWorker worker)
        {
#if ELDENRING_ONLY_INSTALLER
            if (request.Mode != SetupMode.EldenRingPortable && request.Mode != SetupMode.Update &&
                request.Mode != SetupMode.Restore && request.Mode != SetupMode.Uninstall)
                throw new InvalidOperationException(InstallerText.T("Este instalador solo gestiona la edición portable aislada de Elden Ring y Nightreign."));
            if (request.Mode != SetupMode.EldenRingPortable &&
                !IsEldenRingOnlyInstallation(request.TargetDirectory) &&
                !(request.Mode == SetupMode.Uninstall && HasRetryableRecord(request.TargetDirectory)))
                throw new InvalidOperationException(InstallerText.T("El instalador de Elden Ring y Nightreign solo puede actualizar, restaurar o quitar una instalación marcada como aislada para Elden Ring y Nightreign."));
#endif
            if (request.Mode == SetupMode.Update && !IsRevampedInstallation(request.TargetDirectory))
                throw new InvalidOperationException(InstallerText.T("La actualización solo se admite en una instalación identificada de MO2 Revamped. No se modificó la carpeta seleccionada."));
            if (request.Mode == SetupMode.Restore || request.Mode == SetupMode.Uninstall)
                return ReverseInstall(request, worker);
            // the root of a drive could be installed to but never uninstalled
            // from, and Windows' entry would point at the whole drive
            if (IsDriveRoot(request.TargetDirectory))
                throw new InvalidOperationException(InstallerText.T("No se puede instalar en la raíz de una unidad. Elige una carpeta, por ejemplo C:\\MO2 Revamped."));
            // a new installation only in a folder of its own on a drive of
            // this computer (an update stays where it already is)
            // (refused already in Execute, before the path is first read)
            if (request.Mode != SetupMode.Update)
            {
                foreach (string warning in InstallTargetWarnings(request.TargetDirectory))
                    SetupDiagnostics.Info("Installing to '" + request.TargetDirectory + "' with a warning: " + warning);
            }
            // refused now when it can't be closed; when it may be, it is
            // closed only once the other checks passed (see InstallInto)
            if (IsMo2Running(request.TargetDirectory))
            {
                if (!request.ForceCloseMo2)
                    throw new InvalidOperationException(InstallerText.T("Cierra Mod Organizer 2 antes de continuar o marca «Forzar el cierre de MO2 en esta carpeta si sigue abierto»."));
                if (request.Mode != SetupMode.Update) EnsureMo2Closed(request.TargetDirectory, true, worker);
            }
            if (request.Mode == SetupMode.Migrate && IsMo2Running(request.SourceInstallDirectory))
            {
                if (!request.ForceCloseMo2)
                    throw new InvalidOperationException(InstallerText.T("Cierra también la instalación de MO2 de origen antes de copiar sus datos o marca «Forzar el cierre del MO2 de origen si sigue abierto»."));
                EnsureMo2Closed(request.SourceInstallDirectory, true, worker);
            }

            string target = Path.GetFullPath(request.TargetDirectory);
            bool eldenRingOnly = request.Mode == SetupMode.EldenRingPortable ||
                (request.Mode == SetupMode.Update &&
                 File.Exists(Path.Combine(target, "eldenring-only.portable")));
            PayloadManifest manifest = ReadManifest(eldenRingOnly);
            ValidateManifest(manifest);
            // the highest folder this run creates: a new installation that
            // fails takes it away again, instead of leaving an empty folder
            string createdRoot = null;
            for (string missing = target; !String.IsNullOrEmpty(missing) && !Directory.Exists(missing); missing = Path.GetDirectoryName(missing))
                createdRoot = missing;
            bool targetWasEmpty = createdRoot != null || Directory.GetFileSystemEntries(target).Length == 0;
            CreateFolder(target);
            // a new installation's folder is limited right away: the payload
            // checks below take a while, and until now another account could
            // put a plugins folder of its own in it. InstallInto still
            // refuses a folder that stopped being empty. An update is limited
            // later, once nothing can refuse it any more.
            // Only one this run created or found empty: a silent /dir= at a
            // folder of other data is refused by InstallInto just below, and
            // its permissions must stay as they were. A reinstall over kept
            // data is limited later, once InstallInto has accepted it.
            if (request.Mode != SetupMode.Update && targetWasEmpty) RestrictInstallFolder(target, worker);
            bool newInstallation = request.Mode == SetupMode.Fresh || request.Mode == SetupMode.EldenRingPortable || request.Mode == SetupMode.Migrate;
            try
            {
                return InstallInto(request, worker, target, eldenRingOnly, manifest, createdRoot, targetWasEmpty);
            }
            catch
            {
                if (newInstallation) CleanUpFailedNewInstallation(target, createdRoot);
                throw;
            }
        }

        internal static bool IsDriveRoot(string path)
        {
            try
            {
                string full = Path.GetFullPath(path);
                string root = Path.GetPathRoot(full);
                return String.IsNullOrEmpty(root) || PathsEqual(full, root);
            }
            catch { return true; }
        }

        // the drive of a path: whether it exists for this (elevated) process,
        // and whether it is a network drive; seams for the tests
        internal static Func<string, bool> DriveExists = root => Directory.Exists(root);
        internal static Func<string, bool> NetworkDrive = WindowsNetworkDrive;

        private static bool WindowsNetworkDrive(string root)
        {
            try { return new DriveInfo(root).DriveType == DriveType.Network; }
            catch { return false; }
        }

        private static readonly string[] ReservedNames = new string[]
        {
            "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
        };

        // a path longer than this gets a warning: mods add deep folders and
        // long names below it, and many tools stop at 260 characters
        internal const int LongTargetWarningLength = 120;

        // why a new installation can't go to this folder, or null: names
        // Windows doesn't allow, network paths, a drive that isn't there,
        // the drive's root, the Windows folder, and the user's and system's
        // own folders (the profile, Desktop, Documents, Downloads, AppData…)
        // or a folder that holds one of them
        internal static string InstallTargetProblem(string target)
        {
            if (String.IsNullOrWhiteSpace(target))
                return InstallerText.T("Indica una carpeta válida.");
            string raw = target.Trim().Replace('/', '\\');
            if (raw.StartsWith("\\\\", StringComparison.Ordinal))
                return InstallerText.T("No se puede instalar en una ruta de red (\\\\equipo\\carpeta). Elige una carpeta de un disco de este equipo, por ejemplo C:\\MO2 Revamped.");
            if (raw.Length < 3 || !Char.IsLetter(raw[0]) || raw[1] != ':' || raw[2] != '\\')
                return InstallerText.T("Indica una carpeta válida.");
            foreach (string part in raw.Substring(3).Split(new char[] { '\\' }, StringSplitOptions.RemoveEmptyEntries))
            {
                bool bad = part.EndsWith(".", StringComparison.Ordinal) || part.EndsWith(" ", StringComparison.Ordinal) ||
                    part.IndexOfAny(new char[] { '<', '>', ':', '"', '|', '?', '*' }) >= 0 || part.Any(c => c < 32);
                string stem = part.Split('.')[0].TrimEnd(' ');
                if (bad || ReservedNames.Contains(stem, StringComparer.OrdinalIgnoreCase))
                    return InstallerText.T("La ruta contiene caracteres o nombres que Windows no admite en una carpeta (< > : \" | ? *, un punto o un espacio al final, o nombres como CON o NUL). Elige otro nombre.");
            }
            string full;
            try { full = NormalizeCleanupDirectory(raw); }
            catch { return InstallerText.T("Indica una carpeta válida."); }
            string root = Path.GetPathRoot(full);
            if (!DriveExists(root))
                return InstallerText.T("La unidad {0} no existe o no está disponible. Si es una unidad de red asignada, el instalador, que se ejecuta como administrador, no la ve: elige una carpeta de un disco de este equipo.")
                    .Replace("{0}", root.TrimEnd('\\'));
            if (IsDriveRoot(full))
                return InstallerText.T("No se puede instalar en la raíz de una unidad. Elige una carpeta, por ejemplo C:\\MO2 Revamped.");
            string windows = FolderPath(Environment.SpecialFolder.Windows);
            if (!String.IsNullOrWhiteSpace(windows) && (PathsEqual(full, windows) || IsPathWithinDirectory(full, windows)))
                return InstallerText.T("No se puede instalar dentro de la carpeta de Windows. Elige una carpeta como C:\\MO2 Revamped.");
            HashSet<string> boundaries = GetProtectedCleanupBoundaries();
            // every account's profile, not only this one's: the folders
            // directly inside Users
            string users = null;
            try { users = KnownFolderPath(new Guid("0762D272-C50A-4BB0-A382-697DCD729B80")); }
            catch { }
            bool aProfile = !String.IsNullOrWhiteSpace(users) && PathsEqual(Path.GetDirectoryName(full), users);
            if (boundaries.Contains(full) || aProfile)
                return InstallerText.T("No se puede instalar directamente en una carpeta del sistema o del usuario (el perfil, Escritorio, Documentos, Descargas, AppData, Program Files…). Crea una carpeta para MO2, por ejemplo C:\\MO2 Revamped.");
            foreach (string boundary in boundaries)
                if (IsPathWithinDirectory(boundary, full))
                    return InstallerText.T("La carpeta elegida contiene carpetas del sistema o del usuario. Elige una carpeta solo para MO2, por ejemplo C:\\MO2 Revamped.");
            return null;
        }

        // what a new installation in this folder should know before it goes
        // on: a network drive, the temporary folder, a very long path
        internal static List<string> InstallTargetWarnings(string target)
        {
            List<string> warnings = new List<string>();
            string full;
            try { full = NormalizeCleanupDirectory(target.Trim()); }
            catch { return warnings; }
            string root = Path.GetPathRoot(full);
            if (!String.IsNullOrEmpty(root) && !root.StartsWith("\\\\", StringComparison.Ordinal) && NetworkDrive(root))
                warnings.Add(InstallerText.T("Es una unidad de red: los juegos y el sistema de archivos virtual de MO2 funcionan mal o muy lentos sobre la red, y la unidad puede no estar disponible al iniciar Windows. Te recomendamos un disco de este equipo."));
            string temp = null;
            try { temp = Path.GetTempPath(); }
            catch { } // cov-exclude: GetTempPath falls back to the Windows folder
            if (!String.IsNullOrWhiteSpace(temp) && (PathsEqual(full, temp) || IsPathWithinDirectory(full, temp)))
                warnings.Add(InstallerText.T("Está dentro de la carpeta temporal de Windows (TEMP), que Windows y los programas de limpieza vacían: MO2, tus mods y tus perfiles podrían borrarse."));
            if (full.Length > LongTargetWarningLength)
                warnings.Add(InstallerText.T("La ruta es muy larga ({0} caracteres). Los mods añaden carpetas y nombres largos debajo, y muchas herramientas y juegos no abren archivos de más de 260 caracteres. Te recomendamos una ruta corta, como C:\\MO2 Revamped.")
                    .Replace("{0}", full.Length.ToString(System.Globalization.CultureInfo.InvariantCulture)));
            return warnings;
        }

        // a new installation that stopped: what it wrote was rolled back, so
        // its "Failed" record and the folders it created (left empty) go too
        private static void CleanUpFailedNewInstallation(string target, string createdRoot)
        {
            try
            {
                InstallState state = LoadState(target);
                bool failed = state != null && (String.Equals(state.Status, "Failed", StringComparison.OrdinalIgnoreCase) ||
                                                String.Equals(state.Status, "Preparing", StringComparison.OrdinalIgnoreCase));
                // a rollback that left a file behind keeps the record, so
                // Uninstall can still find and remove it
                bool leftovers = false;
                if (failed)
                    foreach (InstallFileState file in state.Files)
                    {
                        if (file.ExistedBefore || file.IsUserData) continue;
                        try { if (File.Exists(SafeCombine(target, file.Path))) { leftovers = true; break; } }
                        catch { leftovers = true; break; }
                    }
                if (failed && !leftovers)
                {
                    DeleteState(target);
                    CleanupInstallerDataRoot();
                }
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not remove the record of the failed installation of '" + target + "'.", ex); }
            if (String.IsNullOrEmpty(createdRoot)) return;
            try
            {
                for (string directory = target; !String.IsNullOrEmpty(directory); directory = Path.GetDirectoryName(directory))
                {
                    if (!Directory.Exists(directory) || Directory.GetFileSystemEntries(directory).Length != 0) break;
                    DeleteDirectory(directory, false);
                    if (PathsEqual(directory, createdRoot)) break;
                }
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not remove the folder the failed installation created at '" + target + "'.", ex); }
        }

        // A folder made in C:\ (the default C:\MO2 Revamped) or on most other
        // drives inherits "Authenticated Users: Modify": any other account of
        // the PC could change ModOrganizer.exe, a plugin, a portable instance's
        // mods or unins000.exe, which Windows runs as administrator. Such a
        // folder gets its own permissions instead: full control for the user
        // signed in to this session (the one who runs MO2), Administrators and
        // SYSTEM, read and run for the other users of the PC (they can still
        // start MO2 from a shared folder, not change it), and Administrators
        // as owner, so an account that made the folder beforehand can't hand
        // the rights back to itself.
        // One pass over the folder: everything inside drops permissions of its
        // own and takes these (an update over an installation from before
        // 1.1.0 beta 15, with its portable instances), with Administrators as
        // owner, and the count goes to the progress. A folder that already has
        // exactly these is left as it is. Never fatal: a drive with no
        // permissions (FAT, exFAT), a network share or an unknown user only
        // goes to the log. Only ever called on a folder this setup may take:
        // one it created, an empty one or its own installation.
        internal static void RestrictInstallFolder(string target, BackgroundWorker worker)
        {
            try
            {
                string full = Path.GetFullPath(target);
                if (full.StartsWith(@"\\", StringComparison.Ordinal))
                {
                    SetupDiagnostics.Info("WARNING: install folder permissions left as they are: '" + full + "' is a network path, whose permissions the share decides.");
                    return;
                }
                DriveInfo drive = new DriveInfo(Path.GetPathRoot(full));
                if (drive.DriveType == DriveType.Network ||
                    !(String.Equals(drive.DriveFormat, "NTFS", StringComparison.OrdinalIgnoreCase) ||
                      String.Equals(drive.DriveFormat, "ReFS", StringComparison.OrdinalIgnoreCase)))
                // cov-exclude-begin: every drive of the test PC is a local NTFS one
                {
                    SetupDiagnostics.Info("WARNING: install folder permissions left as they are: drive " + drive.Name + " is " + drive.DriveType + " / " + drive.DriveFormat + " (no permissions to set). Other accounts of this PC may be able to change the program files there, unins000.exe included.");
                    return;
                }
                // cov-exclude-end
                SecurityIdentifier user = InstallFolderUser();
                if (user == null)
                {
                    SetupDiagnostics.Info("WARNING: install folder permissions left as they are: no user is signed in to this session (a silent run as SYSTEM or a service), so there is no account to give the folder to. Other accounts of this PC may be able to change the program files there, unins000.exe included; run the setup from the user's session to limit them.");
                    return;
                }
                SecurityIdentifier administrators = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                SecurityIdentifier system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
                SecurityIdentifier users = new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null);
                if (!InstallFolderOpenToOthers(full, user, administrators, system) && UsersCanRead(full, users))
                {
                    SetupDiagnostics.Info("Install folder permissions already limited: '" + full + "'.");
                    return;
                }

                RawAcl acl = new RawAcl(GenericAcl.AclRevision, 4);
                int index = 0;
                foreach (SecurityIdentifier account in new SecurityIdentifier[] { user, administrators, system })
                    acl.InsertAce(index++, new CommonAce(AceFlags.ContainerInherit | AceFlags.ObjectInherit, AceQualifier.AccessAllowed,
                        (int)FileSystemRights.FullControl, account, false, null));
                acl.InsertAce(index, new CommonAce(AceFlags.ContainerInherit | AceFlags.ObjectInherit, AceQualifier.AccessAllowed,
                    (int)(FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize), users, false, null));
                byte[] aclBytes = new byte[acl.BinaryLength];
                acl.GetBinaryForm(aclBytes, 0);
                byte[] ownerBytes = new byte[administrators.BinaryLength];
                administrators.GetBinaryForm(ownerBytes, 0);

                int seen = 0;
                int failed = 0;
                string lastName = null;
                TreeProgress progress = delegate (IntPtr objectName, uint status, ref int invokeSetting, IntPtr args, IntPtr securitySet)
                {
                    // called more than once for an item: each name counts once
                    string name = Marshal.PtrToStringUni(objectName) ?? "";
                    invokeSetting = ProgressInvokeEveryObject;
                    if (status == 0 && String.Equals(name, lastName, StringComparison.Ordinal)) return;
                    lastName = name;
                    seen++;
                    if (status != 0)
                    {
                        failed++;
                        if (failed <= 20)
                            SetupDiagnostics.Info("WARNING: could not set the permissions of '" + name + "' (error " + status + ").");
                    }
                    if ((seen % 2000) == 0)
                        Report(worker, 9, String.Format(InstallerText.T("Protegiendo la carpeta de la instalación ({0})…"), seen));
                    invokeSetting = ProgressInvokeEveryObject;
                };
                GCHandle aclPin = GCHandle.Alloc(aclBytes, GCHandleType.Pinned);
                GCHandle ownerPin = GCHandle.Alloc(ownerBytes, GCHandleType.Pinned);
                uint result;
                try
                {
                    // the folder's own rules, protected; everything below takes
                    // them by inheritance only, and Administrators as owner
                    Changing("permissions", full);
                    result =TreeSetNamedSecurityInfoW(full, SeFileObject,
                        DaclSecurityInformation | OwnerSecurityInformation | ProtectedDaclSecurityInformation,
                        ownerPin.AddrOfPinnedObject(), IntPtr.Zero, aclPin.AddrOfPinnedObject(), IntPtr.Zero,
                        TreeSecInfoReset, progress, ProgressInvokeEveryObject, IntPtr.Zero);
                }
                finally
                {
                    aclPin.Free();
                    ownerPin.Free();
                    GC.KeepAlive(progress);
                }
                if (result != 0)
                    throw new System.ComponentModel.Win32Exception((int)result); // cov-exclude: the folder's own rules failing after Windows read them; an administrator owning the test folder always can set them
                SetupDiagnostics.Info("Install folder permissions limited to " + user.Value + ", Administrators and SYSTEM (other users read and run) on " +
                    seen + " item(s)" + (failed > 0 ? ", " + failed + " not changed" : "") + ": '" + full + "'.");
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not limit the permissions of the install folder '" + target + "'.", ex);
            }
        }

        private const int SeFileObject = 1;
        private const uint OwnerSecurityInformation = 0x00000001;
        private const uint DaclSecurityInformation = 0x00000004;
        private const uint ProtectedDaclSecurityInformation = 0x80000000;
        private const uint TreeSecInfoReset = 2;
        // PROG_INVOKE_SETTING: ProgressInvokeNever is 1
        private const int ProgressInvokeEveryObject = 2;

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void TreeProgress(IntPtr objectName, uint status, ref int invokeSetting, IntPtr args, IntPtr securitySet);

        [DllImport("advapi32.dll", CharSet = CharSet.Unicode)]
        private static extern uint TreeSetNamedSecurityInfoW(string objectName, int objectType, uint securityInfo,
            IntPtr owner, IntPtr group, IntPtr dacl, IntPtr sacl, uint action, TreeProgress progress, int invokeSetting, IntPtr args);

        // the folder already lets the other users of the PC read and run it
        private static bool UsersCanRead(string folder, SecurityIdentifier users)
        {
            const FileSystemRights readRun = FileSystemRights.ReadAndExecute;
            foreach (FileSystemAccessRule rule in Directory.GetAccessControl(folder).GetAccessRules(true, true, typeof(SecurityIdentifier)))
            {
                if (rule.AccessControlType == AccessControlType.Allow && rule.IdentityReference as SecurityIdentifier == users &&
                    (rule.FileSystemRights & readRun) == readRun &&
                    (rule.InheritanceFlags & (InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit)) == (InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit) &&
                    (rule.PropagationFlags & PropagationFlags.InheritOnly) == 0)
                    return true;
            }
            return false;
        }

        // the account signed in to this session, which runs MO2 (not the
        // administrator whose credentials the elevation prompt took); null
        // when unknown, or a service account (a deployment tool's silent run)
        private static SecurityIdentifier InstallFolderUser()
        {
            return SessionAccount(false);
        }

        private static SecurityIdentifier SessionAccount(bool requireSession)
        {
            SecurityIdentifier user = null;
            const int WtsDomainName = 7;
            string name = SessionUserName();
            if (!String.IsNullOrEmpty(name))
            {
                string domain = null;
                try { domain = SessionText(WtsDomainName); }
                catch { } // cov-exclude: WTSQuerySessionInformation answers or returns null, it doesn't throw
                if (requireSession && (String.IsNullOrWhiteSpace(name) || String.IsNullOrWhiteSpace(domain))) return null;
                try
                {
                    NTAccount account = String.IsNullOrEmpty(domain) ? new NTAccount(name) : new NTAccount(domain, name);
                    user = (SecurityIdentifier)account.Translate(typeof(SecurityIdentifier));
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not find the account of the signed-in user '" + name + "'.", ex);
                    return null;
                }
            }
            else
            {
                if (requireSession) return null;
                using (WindowsIdentity current = WindowsIdentity.GetCurrent()) user = current.User;
            }
            if (user == null) return null;
            foreach (WellKnownSidType service in new WellKnownSidType[] { WellKnownSidType.LocalSystemSid, WellKnownSidType.LocalServiceSid, WellKnownSidType.NetworkServiceSid })
                if (user.IsWellKnown(service)) return null;
            return user;
        }

        // true when an account other than these can write to the folder or
        // what it will hold, or owns it (an owner can always rewrite the rules)
        private static bool InstallFolderOpenToOthers(string folder, SecurityIdentifier user, SecurityIdentifier administrators, SecurityIdentifier system)
        {
            const FileSystemRights writeRights = FileSystemRights.WriteData | FileSystemRights.AppendData |
                FileSystemRights.WriteExtendedAttributes | FileSystemRights.WriteAttributes | FileSystemRights.Delete |
                FileSystemRights.DeleteSubdirectoriesAndFiles | FileSystemRights.ChangePermissions | FileSystemRights.TakeOwnership;
            SecurityIdentifier creatorOwner = new SecurityIdentifier(WellKnownSidType.CreatorOwnerSid, null);
            // NT SERVICE\TrustedInstaller
            SecurityIdentifier trustedInstaller = new SecurityIdentifier("S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464");
            DirectorySecurity current = Directory.GetAccessControl(folder);
            SecurityIdentifier owner = current.GetOwner(typeof(SecurityIdentifier)) as SecurityIdentifier;
            if (owner != null && owner != user && owner != administrators && owner != system && owner != trustedInstaller) return true;
            foreach (FileSystemAccessRule rule in current.GetAccessRules(true, true, typeof(SecurityIdentifier)))
            {
                if (rule.AccessControlType != AccessControlType.Allow || (rule.FileSystemRights & writeRights) == 0) continue;
                SecurityIdentifier who = rule.IdentityReference as SecurityIdentifier;
                if (who == user || who == administrators || who == system || who == creatorOwner || who == trustedInstaller) continue;
                return true;
            }
            return false;
        }

        private static OperationResult InstallInto(SetupRequest request, BackgroundWorker worker, string target, bool eldenRingOnly, PayloadManifest manifest,
            string createdRoot, bool targetWasEmpty)
        {
            if (request.Mode == SetupMode.Fresh || request.Mode == SetupMode.EldenRingPortable || request.Mode == SetupMode.Migrate)
            {
                if (Directory.GetFileSystemEntries(target).Length > 0 &&
                    !(request.ReinstallOverKeptData && request.Mode != SetupMode.Migrate && HasKeptData(target)))
                    throw new InvalidOperationException(InstallerText.T("La carpeta de destino dejó de estar vacía. No se modificó."));
            }
            // a new installation's folder as it is now: empty, or the data an
            // uninstall kept (see InstallState.EntriesBefore)
            List<string> entriesBefore = request.Mode == SetupMode.Update ? null
                : Directory.GetFileSystemEntries(target).Select(entry => Path.GetFileName(entry)).ToList();

            Report(worker, 1, InstallerText.T("Comprobando los componentes del paquete…"));
            PayloadBundle payload = ValidatePayload(manifest, worker, eldenRingOnly);
            try
            {
            MigrationFiles dataCopies = request.Mode == SetupMode.Migrate ? EnumerateMigrationFiles(request) : new MigrationFiles();
            long dataBytes = 0;
            foreach (CopyEntry copy in dataCopies)
                if (copy.Data != null) dataBytes += copy.Data.LongLength;
                else using (FileStream input = OpenSource(copy.SourcePath, true)) dataBytes += input.Length;

            string backupRoot = BackupRoot(target);
            string backup = Path.Combine(backupRoot, DateTime.Now.ToString("yyyyMMdd-HHmmss-fff"));
            List<InstallFileState> states = new List<InstallFileState>();
            // what the earlier MO2 Revamped setup installed: those files stay
            // Revamped's own after this update
            InstallState earlierState = request.Mode == SetupMode.Update ? LoadState(target) : null;
            // A missing or unreadable inventory may have been the only record
            // of a user's edit. A new inventory cannot authorize deleting it.
            bool unidentifiedBackups = earlierState != null ? earlierState.HasUnidentifiedBackups :
                SafeFiles.RecoveryEntryExists(backupRoot) || SafeFiles.RecoveryEntryExists(LegacyBackupRoot(target));
            // an update cut short (a power cut, the setup closed by force) left
            // the folder mixing two versions, and its backup is the only copy
            // of the version before: updating again would back up the mix and
            // prune that copy, so Restore could only bring the mix back
            if (IsUnfinishedUpdate(earlierState, target))
                throw new InvalidOperationException(InstallerText.T("Una actualización anterior de esta carpeta no terminó y la carpeta mezcla dos versiones. Usa «Restaurar copia anterior» para volver a la versión que tenías y después actualiza de nuevo. No se modificó la carpeta."));
            // After a restore that only kept local edits, the inventory still
            // describes the newer release. Use the restored package as the
            // baseline but retain the actual record for a failed update.
            bool restoredProgram = HasRestoredProgram(earlierState, target);
            InstallState previousState = restoredProgram ? RecordOfRestoredVersion(earlierState) : earlierState;
            Dictionary<string, InstallFileState> earlierFiles = new Dictionary<string, InstallFileState>(StringComparer.OrdinalIgnoreCase);
            if (previousState != null && previousState.Files != null)
                foreach (InstallFileState earlier in previousState.Files)
                    if (!String.IsNullOrEmpty(earlier.Path) && !earlierFiles.ContainsKey(earlier.Path)) earlierFiles.Add(earlier.Path, earlier);
            if (WineHost.IsRunning) AddWineRuntimeCopies(manifest, payload, target, earlierFiles);
            // after the Wine runtime copies, whose bytes it counts too; nothing
            // was written to the target before this
            CheckSpace(target, manifest.TotalBytes + dataBytes, request.Mode == SetupMode.Update ? manifest.TotalBytes : 0);
            HashSet<string> payloadPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (PayloadFile file in manifest.Files)
            {
                string destination = SafeCombine(target, file.Path);
                bool existed = File.Exists(destination);
                if (Directory.Exists(destination))
                    throw new InvalidOperationException(InstallerText.T("La instalación contiene una carpeta donde debería ir un archivo del programa: ") + file.Path);
                InstallFileState earlier = null;
                // with no earlier record, the program files of the recognized
                // MO2 Revamped folder being updated are Revamped's own: an
                // uninstall removes them instead of bringing them back from
                // this update's backup (as the record-less uninstall does)
                // Anything a user put back at a retired path is theirs.
                bool owned = earlierState == null
                    ? request.Mode == SetupMode.Update && existed
                    : earlierFiles.TryGetValue(file.Path, out earlier) && !earlier.RemovedByUpdate &&
                      (!earlier.ExistedBefore || earlier.OwnedByRevamped) && !earlier.IsUserData;
                string original = existed ? HashFile(destination) : null;
                bool replacedEdit = owned && existed && earlier != null && !String.IsNullOrEmpty(earlier.InstalledSha256) &&
                    !HashEquals(original, earlier.InstalledSha256) && !IsPythonCache(file.Path);
                payloadPaths.Add(file.Path);
                states.Add(new InstallFileState
                {
                    Path = file.Path,
                    ExistedBefore = existed,
                    InstalledSha256 = file.Sha256,
                    OriginalSha256 = original,
                    PreviousInstalledSha256 = replacedEdit ? earlier.InstalledSha256 : null,
                    ReplacedUntrackedFile = !owned && existed && earlierState != null && !IsPythonCache(file.Path) &&
                        (earlier == null || !HashEquals(original, earlier.InstalledSha256)),
                    OwnedByRevamped = owned
                });
            }
            // program files of the previous version that this one no longer
            // ships: removed (an old plugin would keep loading), backed up so
            // Restore can bring them back. Only unchanged ones are removed.
            List<string> staleFiles = new List<string>();
            foreach (InstallFileState earlier in earlierFiles.Values)
            {
                if (payloadPaths.Contains(earlier.Path) || earlier.IsUserData || earlier.IsPortableMarker ||
                    !(!earlier.ExistedBefore || earlier.OwnedByRevamped)) continue;
                string stale;
                try { stale = SafeCombine(target, earlier.Path); }
                catch { continue; }
                if (!File.Exists(stale)) continue;
                string staleHash = HashFile(stale);
                // changed after its installation (Python's cache aside, which
                // Python rewrites): it stays, and the record keeps naming it
                if (!HashEquals(staleHash, earlier.InstalledSha256) && !IsPythonCache(earlier.Path))
                {
                    // one an earlier update had removed and something put back: not this record's
                    if (String.IsNullOrEmpty(earlier.InstalledSha256)) continue;
                    states.Add(new InstallFileState
                    {
                        Path = earlier.Path,
                        ExistedBefore = true,
                        InstalledSha256 = earlier.InstalledSha256,
                        OriginalSha256 = staleHash,
                        OwnedByRevamped = true,
                        KeptAsChanged = true
                    });
                    continue;
                }
                staleFiles.Add(earlier.Path);
                states.Add(new InstallFileState
                {
                    Path = earlier.Path,
                    ExistedBefore = true,
                    InstalledSha256 = null,
                    OriginalSha256 = staleHash,
                    OwnedByRevamped = true,
                    RemovedByUpdate = true
                });
            }

            // files earlier releases shipped, or that MO2 wrote beside them, which
            // no release ships any more: removed and backed up like the stale
            // files above, also when the manifest they came with is gone or the
            // folder was filled by hand
            if (!request.ReinstallOverKeptData)
            {
                HashSet<string> removing = new HashSet<string>(staleFiles, StringComparer.OrdinalIgnoreCase);
                foreach (string obsolete in ObsoleteProgramFiles(target))
                {
                    if (payloadPaths.Contains(obsolete) || removing.Contains(obsolete)) continue;
                    // With an inventory, unchanged package stubs already went
                    // into staleFiles. The *.pyi sweep must not claim local
                    // files or override a KeptAsChanged decision above.
                    if (earlierState != null && obsolete.EndsWith(".pyi", StringComparison.OrdinalIgnoreCase)) continue;
                    string full;
                    try { full = SafeCombine(target, obsolete); }
                    catch { continue; } // cov-exclude: the obsolete files are fixed names below the folder
                    staleFiles.Add(obsolete);
                    removing.Add(obsolete);
                    // Retire incompatible binaries even when edited, but keep
                    // just one record and the hash of the previous package.
                    InstallFileState edited = states.Find(file => file.KeptAsChanged &&
                        String.Equals(file.Path.Replace('/', '\\'), obsolete, StringComparison.OrdinalIgnoreCase));
                    if (edited != null)
                    {
                        edited.PreviousInstalledSha256 = edited.InstalledSha256;
                        edited.InstalledSha256 = null;
                        edited.KeptAsChanged = false;
                        edited.RemovedByUpdate = true;
                        continue;
                    }
                    // Stock files already went into staleFiles. With a valid
                    // inventory a remaining binary may be a local addition.
                    bool local = earlierState != null && !IsPythonCache(obsolete);
                    states.Add(new InstallFileState
                    {
                        Path = obsolete,
                        ExistedBefore = true,
                        InstalledSha256 = null,
                        OriginalSha256 = HashFile(full),
                        ReplacedUntrackedFile = local,
                        OwnedByRevamped = !local,
                        RemovedByUpdate = true
                    });
                }
            }

            // Renamed copies are outside the package inventory. Retire only
            // exact known binaries, using the normal update backup and Restore.
            var retiredFomod = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            if (request.Mode == SetupMode.Update && !request.ReinstallOverKeptData &&
                payloadPaths.Contains(@"plugins\installer_fomod.dll"))
            {
                var tracked = new HashSet<string>(states.Select(s => s.Path.Replace('/', '\\')), StringComparer.OrdinalIgnoreCase);
                string plugins = SafeCombine(target, "plugins");
                if (Directory.Exists(plugins) && (File.GetAttributes(plugins) & FileAttributes.ReparsePoint) == 0)
                {
                    foreach (string path in Directory.GetFiles(plugins, "*.dll", SearchOption.TopDirectoryOnly))
                    {
                        string relative = Path.Combine("plugins", Path.GetFileName(path));
                        if (tracked.Contains(relative) || earlierFiles.ContainsKey(relative) ||
                            !String.Equals(Path.GetExtension(path), ".dll", StringComparison.OrdinalIgnoreCase)) continue;
                        var info = new FileInfo(path);
                        if ((info.Attributes & FileAttributes.ReparsePoint) != 0 ||
                            (info.Length != 475648 && info.Length != 483840 && info.Length != 552960)) continue;
                        string digest = HashFile(SafeCombine(target, relative));
                        if (!LegacyFomodHashes.Contains(digest)) continue;
                        retiredFomod.Add(relative, digest);
                        states.Add(new InstallFileState {
                            Path = relative, ExistedBefore = true, OriginalSha256 = digest,
                            RemovedByUpdate = true, OwnedByRevamped = false
                        });
                        staleFiles.Add(relative);
                    }
                }
            }

            // the kept data stays as it is: a program file already there (with no
            // backup made for a new installation) stops the reinstall instead
            if (request.ReinstallOverKeptData)
                foreach (InstallFileState existing in states)
                    if (existing.ExistedBefore && !existing.IsUserData)
                        throw new InvalidOperationException(InstallerText.T("La carpeta contiene archivos del programa. Usa «Actualizar MO2 Revamped» o elige otra carpeta: ") + existing.Path);

            if (request.Mode == SetupMode.Migrate)
            {
                foreach (CopyEntry copy in dataCopies)
                {
                    string relative = copy.RelativePath;
                    string dest = SafeCombine(target, relative);
                    if (File.Exists(dest))
                        // cov-exclude: a migration's folder is empty (checked above) and every copy has its own path
                        throw new InvalidOperationException(InstallerText.T("El destino contiene un archivo que entra en conflicto con los datos que se van a copiar: ") + relative);
                    states.Add(new InstallFileState
                    {
                        Path = relative,
                        ExistedBefore = false,
                        InstalledSha256 = copy.Expected = copy.Data == null ? InputHash(copy.SourcePath, true) : HashBytes(copy.Data),
                        OriginalSha256 = null,
                        IsUserData = true
                    });
                }
                if (request.InstanceKind == InstanceKind.Portable)
                {
                    states.Add(new InstallFileState
                    {
                        Path = "portable.txt",
                        ExistedBefore = false,
                        InstalledSha256 = HashBytes(new byte[0]),
                        OriginalSha256 = null,
                        IsPortableMarker = true
                    });
                }
            }
            if ((request.Mode == SetupMode.Fresh || request.Mode == SetupMode.EldenRingPortable) && request.InstanceKind == InstanceKind.Portable)
            {
                states.Add(MarkerState(target, "portable.txt", request.ReinstallOverKeptData));
            }
            // MO2 reads it at its first start (an isolated copy has its own settings file below)
            bool leavesSetupLanguage = request.Mode == SetupMode.Fresh || request.Mode == SetupMode.Migrate;
            byte[] setupLanguage = Encoding.ASCII.GetBytes(InstallerText.Language == "en" ? "en_US" : InstallerText.Language.Replace('-', '_'));
            if (leavesSetupLanguage)
            {
                states.Add(new InstallFileState { Path = "setup-language.txt", ExistedBefore = false, InstalledSha256 = HashBytes(setupLanguage), OriginalSha256 = null });
            }
            if (request.Mode == SetupMode.EldenRingPortable)
            {
                states.Add(MarkerState(target, "eldenring-only.portable", request.ReinstallOverKeptData));
            }

            List<string> requestedShortcutPaths = GetShortcutPaths(request);
            List<string> shortcutPaths = new List<string>();
            if (previousState != null && previousState.ShortcutPaths != null)
                foreach (string previousPath in previousState.ShortcutPaths)
                    if (!shortcutPaths.Exists(path => PathsEqual(path, previousPath))) shortcutPaths.Add(previousPath);
            foreach (string requestedPath in requestedShortcutPaths)
                if (!shortcutPaths.Exists(path => PathsEqual(path, requestedPath))) shortcutPaths.Add(requestedPath);
            List<string> shortcutsCreatedByThisOperation = new List<string>();
            string targetExecutable = Path.Combine(target, "ModOrganizer.exe");
            foreach (string requestedPath in requestedShortcutPaths)
                if (!File.Exists(requestedPath) || !ShortcutTargets(requestedPath, targetExecutable))
                    shortcutsCreatedByThisOperation.Add(requestedPath);
            bool reviewBackup = request.Mode == SetupMode.Update && earlierState == null &&
                states.Any(file => file.ExistedBefore && !file.IsUserData && !file.IsPortableMarker &&
                    !IsPythonCache(file.Path) && !HashEquals(file.OriginalSha256, file.InstalledSha256));
            InstallState state = new InstallState
            {
                TargetDirectory = target,
                BackupDirectory = request.Mode == SetupMode.Update ? backup : "",
                HasUnidentifiedBackups = unidentifiedBackups || reviewBackup,
                BackupNeedsReview = reviewBackup,
                Status = "Preparing",
                Version = manifest.Version,
                InstalledAt = DateTime.Now.ToString("o"),
                Files = states,
                ShortcutPaths = shortcutPaths,
                VolumeSerial = VolumeSerial(target),
                PreviousNxmCommand = earlierState == null ? null : earlierState.PreviousNxmCommand,
                CreatedShortcutPaths = request.Mode == SetupMode.Update ? shortcutsCreatedByThisOperation : null,
                // Use the completed inventory before an outdated Windows
                // entry, including the verified baseline of a partial restore.
                PreviousDisplayVersion = request.Mode == SetupMode.Update
                    ? KnownReleaseVersion(target, previousState, true) : null,
                // an update keeps what the first installation found; a record
                // from before these fields knows nothing, so nothing above the
                // folder itself is ever removed for it
                CreatedDirectory = request.Mode == SetupMode.Update ? (earlierState == null ? null : earlierState.CreatedDirectory) : createdRoot,
                TargetWasEmpty = request.Mode == SetupMode.Update ? (earlierState != null && earlierState.TargetWasEmpty) :
                    targetWasEmpty && !request.ReinstallOverKeptData,
                EntriesBefore = request.Mode != SetupMode.Update ? entriesBefore :
                    earlierState == null ? null :
                    earlierState.EntriesBefore ?? (earlierState.TargetWasEmpty ? new List<string>() : null)
            };
            string uninstallWarning = null;
            string shortcutWarning = null;

            // Preparing replaces the only record that identifies edits in
            // the old backup. Secure them before closing MO2 or changing it.
            string preservedEdits = PreserveReplacedEdits(earlierState, target);
            bool replacedEdits = states.Any(ReplacedEdit);
            bool madeBackup = false;
            try
            {
                if (request.Mode == SetupMode.Update)
                {
                    // MO2 is closed (when the user allowed it) only here, after
                    // every check that could still refuse the update
                    EnsureInstallationFree(target, request.ForceCloseMo2, worker);
                    if (SafeFiles.BackupDirectoryExists(backup))
                        throw new IOException(new Win32Exception(183).Message + " (" + backup + ")"); // ERROR_ALREADY_EXISTS
                    CreateFolder(backup);
                    madeBackup = true;
                    int n = 0;
                    foreach (InstallFileState fileState in states)
                    {
                        string src = SafeCombine(target, fileState.Path);
                        // Closing MO2 can create or change a file after the first
                        // scan. Never publish Preparing for a stale snapshot.
                        if (!fileState.ExistedBefore)
                        {
                            if (SafeFiles.RecoveryEntryExists(src))
                                throw new InvalidDataException(InstallerText.T("La verificación de integridad falló: ") + fileState.Path);
                            continue;
                        }
                        string dst = SafeCombine(backup, fileState.Path);
                        CreateFolder(Path.GetDirectoryName(dst));
                        CopyFile(src, dst, true);
                        if (!HashEquals(InputHash(dst), fileState.OriginalSha256))
                            throw new InvalidDataException(InstallerText.T("La verificación de integridad falló: ") + fileState.Path);
                        n++;
                        if ((n % 50) == 0) Report(worker, 9, String.Format(InstallerText.T("Guardando copia previa ({0})…"), n));
                    }
                }
                // Nothing in the package has been installed until Preparing
                // is on disk. A failure to publish it must not orphan a copy
                // of every program file on each retry.
                Report(worker, 9, InstallerText.T("Protegiendo la carpeta de la instalación…"));
                RestrictInstallFolder(target, worker);
                SaveState(state);
            }
            catch
            {
                if (madeBackup)
                {
                    try { if (SafeFiles.BackupDirectoryExists(backup)) DeleteDirectory(backup, true); }
                    catch (Exception cleanupError) { SetupDiagnostics.Error("Could not remove the unfinished backup '" + backup + "'.", cleanupError); }
                }
                throw;
            }
            try
            {
                state.Status = "Installing";
                SaveState(state);
                // first what makes the folder a recognised installation (its
                // markers, MO2-Revamped.install, ModOrganizer.exe): a setup cut
                // short then leaves a folder Uninstall can clear by its record,
                // not one no mode accepts
                if ((request.Mode == SetupMode.Fresh || request.Mode == SetupMode.EldenRingPortable) && request.InstanceKind == InstanceKind.Portable ||
                    request.Mode == SetupMode.Migrate && request.InstanceKind == InstanceKind.Portable)
                {
                    string marker = Path.Combine(target, "portable.txt");
                    if (!File.Exists(marker)) WriteBytes(marker, new byte[0]);
                }
                if (request.Mode == SetupMode.EldenRingPortable && !File.Exists(Path.Combine(target, "eldenring-only.portable")))
                    WriteBytes(Path.Combine(target, "eldenring-only.portable"), new byte[0]);
                int index = 0;
                foreach (PayloadFile file in manifest.Files.OrderBy(entry => InstallOrder(entry.Path)))
                {
                    string installed = SafeCombine(target, file.Path);
                    string relative = file.Path.Replace('/', '\\');
                    bool verify = relative.Equals(@"plugins\installer_fomod.dll", StringComparison.OrdinalIgnoreCase) ||
                                  relative.StartsWith(@"revamped-fomod\", StringComparison.OrdinalIgnoreCase);
                    WriteZipEntry(payload.Entries[file.Path], installed, verify ? file.Sha256 : null);
                    index++;
                    Report(worker, 10 + (int)(65.0 * index / manifest.Files.Count), String.Format(InstallerText.T("Instalando componentes ({0} / {1})…"), index, manifest.Files.Count));
                }
                // the previous version's files this one dropped (backed up above)
                foreach (string stalePath in staleFiles)
                {
                    string stale = SafeCombine(target, stalePath);
                    if (!File.Exists(stale)) continue;
                    string expected;
                    if (retiredFomod.TryGetValue(stalePath, out expected) &&
                        (!HashEquals(InputHash(SafeCombine(backup, stalePath)), expected) ||
                         !HashEquals(HashFile(stale), expected)))
                        throw new InvalidDataException(InstallerText.T("La verificación de integridad falló: ") + stalePath);
                    DeleteFile(stale);
                    RemoveEmptyParents(Path.GetDirectoryName(stale), target);
                }

                int dataIndex = 0;
                foreach (CopyEntry copy in dataCopies)
                {
                    string destination = SafeCombine(target, copy.RelativePath);
                    CreateFolder(Path.GetDirectoryName(destination));
                    if (copy.Data == null)
                        CopyFileAtomically(copy.SourcePath, destination, copy.Expected, replace: false, migration: true);
                    else WriteBytesAtomically(copy.Data, destination);
                    dataIndex++;
                    Report(worker, 76 + (int)(17.0 * dataIndex / Math.Max(1, dataCopies.Count)), String.Format(InstallerText.T("Copiando datos seleccionados ({0} / {1})…"), dataIndex, dataCopies.Count));
                }

                if (leavesSetupLanguage)
                    WriteBytes(Path.Combine(target, "setup-language.txt"), setupLanguage);
                if (request.Mode == SetupMode.EldenRingPortable)
                {
                    // A fresh isolated copy starts in the setup language; an existing choice is kept.
                    string settings = Path.Combine(target, "EldenRingOnly.ini");
                    if (!File.Exists(settings))
                        WriteText(settings, "[General]\r\nLanguage=" + InstallerText.Language.Replace('-', '_') + "\r\n", new UTF8Encoding(false));
                }

                List<string> failedShortcuts = CreateShortcuts(request, state);
                if (failedShortcuts.Count > 0)
                {
                    // both are called "MO2 Revamped": the place tells them apart
                    string startMenu = FolderPath(Environment.SpecialFolder.StartMenu);
                    List<string> labels = new List<string>();
                    foreach (string link in failedShortcuts)
                        labels.Add(link.StartsWith(startMenu, StringComparison.OrdinalIgnoreCase)
                            ? InstallerText.T("Acceso en menú Inicio") : InstallerText.T("Acceso en escritorio"));
                    shortcutWarning = String.Format(InstallerText.T("No se pudo crear el acceso directo ({0}); MO2 está instalado y se abre desde {1}."),
                        String.Join(", ", labels.ToArray()), Path.Combine(target, "ModOrganizer.exe"));
                }
                state.Status = "Completed";
                SaveState(state);
                // Restore only uses this update's copy: earlier ones just took space
                if (request.Mode == SetupMode.Update)
                {
                    if (!state.HasUnidentifiedBackups) PruneOlderBackups(target, state.BackupDirectory);
                    else if (earlierState != null && !earlierState.BackupNeedsReview && !String.IsNullOrEmpty(earlierState.BackupDirectory) &&
                        !PathsEqual(earlierState.BackupDirectory, state.BackupDirectory))
                    {
                        try { RemoveNamedBackup(target, earlierState.BackupDirectory); }
                        catch (Exception ex) { SetupDiagnostics.Error("Could not remove the previous update backup.", ex); }
                    }
                }
                Report(worker, 100, InstallerText.T("Instalación preparada correctamente."));
            }
            catch (Exception installError)
            {
                // the rollback runs even when the record can't be written (a
                // full disk is a likely reason for the failure itself)
                state.Status = "RollingBack";
                TrySaveState(state);
                bool deferredCleanup;
                InstallState rollbackState = new InstallState
                {
                    TargetDirectory = state.TargetDirectory,
                    BackupDirectory = state.BackupDirectory,
                    Status = state.Status,
                    Version = state.Version,
                    InstalledAt = state.InstalledAt,
                    Files = state.Files,
                    ShortcutPaths = shortcutsCreatedByThisOperation
                };
                List<string> rollbackNotes = RestoreFiles(rollbackState, false, false, false, false, null, worker, out deferredCleanup);
                state.Status = "Failed";
                TrySaveState(state);
                // a cleanly reverted update leaves the folder as the earlier
                // version: its record goes back (or none, as before), so a later
                // uninstall or restore works from what is really installed
                if (request.Mode == SetupMode.Update && rollbackNotes.Count == 0 && !deferredCleanup)
                {
                    try
                    {
                        if (earlierState != null) SaveState(earlierState);
                        else DeleteState(target);
                        if (SafeFiles.BackupDirectoryExists(backup)) DeleteDirectory(backup, true);
                    }
                    catch (Exception recordError)
                    {
                        SetupDiagnostics.Error("Could not put back the earlier install record of '" + target + "' after a reverted update.", recordError);
                    }
                }
                if (rollbackNotes.Count > 0)
                    throw new InvalidOperationException(installError.Message + Environment.NewLine + InstallerText.T("Notas de recuperación: ") + String.Join("; ", rollbackNotes.ToArray()), installError);
                throw new InvalidOperationException(installError.Message + Environment.NewLine + InstallerText.T("Los archivos tocados se revirtieron a su estado previo."), installError);
            }

            // Windows runs the entry's uninstaller as administrator: a copy in a
            // folder only administrators can change, never the one in the
            // installation, which the user can replace (see InstallProtectedUninstaller)
            string protectedUninstaller = null;
            try { protectedUninstaller = InstallProtectedUninstaller(target, manifest); }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("No protected copy of the uninstaller for '" + target + "': Windows gets no uninstall entry for it.", ex);
                uninstallWarning = InstallerText.T("Windows no pudo registrar la desinstalación: ") + ex.Message;
                // an earlier entry would run the uninstaller in the installation
                string entryNote = RemoveUninstallEntry(target);
                if (!String.IsNullOrEmpty(entryNote)) SetupDiagnostics.Info("WARNING: the earlier uninstall entry of '" + target + "' stays: " + entryNote);
            }
            if (protectedUninstaller != null)
            {
                try { RegisterUninstallEntry(target, manifest.Version, manifest.TotalBytes, eldenRingOnly, protectedUninstaller); }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Windows could not register the uninstaller entry for '" + target + "'.", ex);
                    uninstallWarning = InstallerText.T("Windows no pudo registrar la desinstalación: ") + ex.Message;
                }
            }

            // Nexus "Mod manager download" links, as nxmhandler.exe registers
            // itself; a failure leaves MO2 working (it registers again when
            // it is asked to)
            string nxmWarning = null;
            // a working handler of another program (another MO2, Vortex) is
            // only replaced when the user saw that one and still chose this
            string currentHandler = RegisteredNxmHandler();
            bool otherLiveHandler = false;
            try
            {
                otherLiveHandler = currentHandler.Length > 0 && File.Exists(currentHandler) &&
                    !IsPathWithinDirectory(currentHandler, target);
            }
            catch { } // cov-exclude: File.Exists and IsPathWithinDirectory never throw
            if (request.RegisterNxmHandler && otherLiveHandler && !PathsEqual(currentHandler, request.NxmHandlerToReplace))
            {
                SetupDiagnostics.Info("nxm:// links stay with '" + currentHandler + "': the request did not name it as the one to replace.");
                nxmWarning = InstallerText.T("Los enlaces de Nexus (nxm://) siguen abriéndose con ") + currentHandler +
                    InstallerText.T("; no se cambió porque no se eligió reemplazarlo.");
            }
            else if (request.RegisterNxmHandler)
            {
                // the other program's command, for the uninstall to give back
                string replacedCommand = otherLiveHandler ? RegisteredNxmCommand() : null;
                try
                {
                    RegisterNxmHandler(target);
                    if (!String.IsNullOrEmpty(replacedCommand))
                    {
                        state.PreviousNxmCommand = replacedCommand;
                        TrySaveState(state);
                    }
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not register nxmhandler.exe for nxm:// links.", ex);
                    nxmWarning = InstallerText.T("No se pudieron asociar los enlaces de Nexus (nxm://) a este MO2: ") + ex.Message;
                }
            }

            // the Microsoft Visual C++ runtime MO2 and usvfs need (see VcRuntime);
            // the Elden Ring edition only runs 64-bit games
            bool vcRestartNeeded;
            string vcWarning = EnsureVcRuntime(!eldenRingOnly,
                delegate(string text) { Report(worker, 100, text); }, out vcRestartNeeded);

            StringBuilder details = new StringBuilder();
            details.Append(InstallerText.T("Destino: ")).Append(target).Append(Environment.NewLine);
            if (reviewBackup)
                details.AppendLine(BackupReviewMessage(backup));
            else if (request.Mode == SetupMode.Update)
                details.Append(InstallerText.T("Copia de seguridad: ")).Append(backup).Append(Environment.NewLine);
            if (replacedEdits)
                details.AppendLine(InstallerText.T("La actualización reemplazó archivos que habías modificado o añadido. Puedes recuperarlos de la copia de seguridad antes de volver a actualizar o desinstalar."));
            if (preservedEdits != null)
                details.AppendLine(String.Format(InstallerText.T("Se guardaron aparte los archivos modificados de la copia anterior en {0}."), preservedEdits));
            if (request.Mode == SetupMode.Migrate)
            {
                details.Append(InstallerText.T("Origen conservado: ")).Append(request.SourceDataDirectory).Append(Environment.NewLine);
                // Describe the choices actually applied. Never re-open the old
                // instance's INI here, after leaving the signed-in user's token.
                string modsInPlace = dataCopies.ModsInPlace;
                if (modsInPlace != null)
                    details.Append(InstallerText.T(request.CopyMods
                        ? "La carpeta de mods es un enlace, así que no se copió: la instalación nueva usa los mods desde ella (desinstalarla no la borra): "
                        : "Los mods no se copiaron: la instalación nueva los usa desde su carpeta original (desinstalarla no la borra): ")).Append(modsInPlace).Append(Environment.NewLine);
                string downloadsInPlace = dataCopies.DownloadsInPlace;
                if (downloadsInPlace != null)
                    details.Append(InstallerText.T(request.CopyDownloads
                        ? "La carpeta de descargas es un enlace, así que no se copió: la instalación nueva usa las descargas desde ella (desinstalarla no la borra): "
                        : "Las descargas no se copiaron: la instalación nueva las usa desde su carpeta original (desinstalarla no la borra): ")).Append(downloadsInPlace).Append(Environment.NewLine);
                // without the settings nothing can point at a linked folder: said
                foreach (string[] linked in new string[][] {
                    new string[] { dataCopies.SkippedModsLink, "La carpeta de mods es un enlace y no se copió; como no se copiaron los ajustes, la instalación nueva no la usa: " },
                    new string[] { dataCopies.SkippedDownloadsLink, "La carpeta de descargas es un enlace y no se copió; como no se copiaron los ajustes, la instalación nueva no la usa: " } })
                    if (linked[0] != null)
                        details.Append(InstallerText.T(linked[1])).Append(linked[0]).Append(Environment.NewLine);
            }
            if (request.Mode == SetupMode.Update && eldenRingOnly)
                details.Append(InstallerText.T("Se conservó la edición portable aislada de Elden Ring y Nightreign y sus datos locales."));
            else if (request.Mode == SetupMode.Update)
                details.Append(InstallerText.T("Se mantuvo la configuración de instancia y datos que ya tenía MO2."));
            else if (request.Mode == SetupMode.EldenRingPortable)
                details.Append(InstallerText.T("MO2 se configuró como portable y aislado para Elden Ring y Nightreign; sus datos y preferencias se guardan junto a esta copia, sin consultar las instancias globales de otras instalaciones."));
            else if (request.Mode == SetupMode.Migrate || request.InstanceKind == InstanceKind.Portable)
                details.Append(InstallerText.T("MO2 se configuró como portable."));
            else
                details.Append(InstallerText.T("MO2 se configuró como estándar."));
            if (!String.IsNullOrEmpty(shortcutWarning))
                details.Append(Environment.NewLine).Append(shortcutWarning);
            if (!String.IsNullOrEmpty(uninstallWarning))
            {
                details.Append(Environment.NewLine).Append(uninstallWarning);
                if (request.Mode == SetupMode.Update && !String.IsNullOrEmpty(state.BackupDirectory))
                    details.Append(InstallerText.T(" El asistente de instalación todavía permite restaurar esta operación."));
            }
            if (!String.IsNullOrEmpty(vcWarning))
                details.Append(Environment.NewLine).Append(vcWarning);
            // One architecture can need a reboot while the other failed.
            if (vcRestartNeeded)
                details.Append(Environment.NewLine).Append(InstallerText.T("Windows pide reiniciar para terminar de instalar Microsoft Visual C++."));
            if (!String.IsNullOrEmpty(nxmWarning))
                details.Append(Environment.NewLine).Append(nxmWarning);
            string otherAccount = OtherAccountWarning();
            if (!String.IsNullOrEmpty(otherAccount))
                details.Append(Environment.NewLine).Append(otherAccount);
            return new OperationResult
            {
                // MO2 is installed and works; only the Windows entry is missing, so
                // the window must not offer to retry (the folder is no longer empty)
                Success = true,
                MissingVcRuntime = !String.IsNullOrEmpty(vcWarning),
                HasWarnings = reviewBackup || replacedEdits || preservedEdits != null ||
                    !String.IsNullOrEmpty(uninstallWarning) || !String.IsNullOrEmpty(vcWarning) || vcRestartNeeded ||
                    !String.IsNullOrEmpty(shortcutWarning) || !String.IsNullOrEmpty(nxmWarning) || !String.IsNullOrEmpty(otherAccount),
                Message = !String.IsNullOrEmpty(uninstallWarning) ? "La instalación terminó, pero no se pudo crear la entrada de desinstalación." :
                    !String.IsNullOrEmpty(vcWarning) ? "La instalación terminó, pero falta Microsoft Visual C++." :
                    !String.IsNullOrEmpty(shortcutWarning) ? "La instalación terminó, pero sin acceso directo." :
                    request.Mode == SetupMode.Update ? "Se actualizaron los archivos del programa." :
                    request.Mode == SetupMode.Migrate ? "La instalación nueva recibió los datos seleccionados." : "La instalación nueva está lista.",
                Details = details.ToString(),
                // A restart can still be required before the new DLLs are usable.
                LaunchPath = request.LaunchWhenDone && !vcRestartNeeded && String.IsNullOrEmpty(vcWarning) ? Path.Combine(target, "ModOrganizer.exe") : null
            };
            }
            finally { payload.Dispose(); }
        }

        // the program's marker and executable go first (see Execute); the
        // rest keeps the manifest's order
        private static int InstallOrder(string path)
        {
            if (String.Equals(path, "MO2-Revamped.install", StringComparison.OrdinalIgnoreCase)) return 0;
            if (String.Equals(path, "ModOrganizer.exe", StringComparison.OrdinalIgnoreCase)) return 1;
            return 2;
        }

        // a portable marker; one a reinstall over kept data finds stays the
        // data's, so undoing a failed reinstall leaves it in place
        private static InstallFileState MarkerState(string target, string name, bool keptData)
        {
            string path = Path.Combine(target, name);
            bool existed = keptData && File.Exists(path);
            return new InstallFileState
            {
                Path = name,
                ExistedBefore = existed,
                InstalledSha256 = HashBytes(new byte[0]),
                OriginalSha256 = existed ? HashFile(path) : null,
                IsPortableMarker = true
            };
        }

        // the record of an update, or of the restore of one, that stopped
        // before its end, with the backup Restore needs still in place (a run
        // that rolled back cleanly put the earlier record back; a restore that
        // ends, with or without pending files, changes the status)
        private static bool IsUnfinishedUpdate(InstallState state, string target)
        {
            if (state == null || state.Files == null || String.IsNullOrWhiteSpace(state.BackupDirectory)) return false;
            // A restore blocked by an open file can leave the same mixture of
            // versions as one interrupted before it returned.
            if (!new string[] { "Preparing", "Installing", "RollingBack", "Failed", "Restoring", "RestoreNeedsAttention" }
                .Contains(state.Status ?? "", StringComparer.OrdinalIgnoreCase))
                return false;
            if (!IsBackupPathForTarget(state.BackupDirectory, target) || !SafeFiles.BackupDirectoryExists(state.BackupDirectory)) return false;
            if (String.Equals(state.Status, "RestoreNeedsAttention", StringComparison.OrdinalIgnoreCase) &&
                RestoreKeptOnlyChanges(state, target)) return false;
            foreach (InstallFileState file in state.Files)
            {
                if (!file.ExistedBefore || file.IsUserData) continue;
                try
                {
                    if (BackupFileExists(SafeCombine(state.BackupDirectory, file.Path))) return true;
                }
                catch { }
            }
            return false;
        }

        // A preserved local modification also raises RestoreNeedsAttention.
        // Repeating Restore won't replace it. Allow the normal update workflow
        // only if no program file still needs to be restored or removed.
        private static bool RestoreKeptOnlyChanges(InstallState state, string target)
        {
            bool kept = false;
            foreach (InstallFileState file in state.Files)
            {
                try
                {
                    if (file.IsUserData || IsMigrationDataPath(file.Path) ||
                        (file.IsPortableMarker && HasPortableUserData(target))) continue;
                    string current = InputHash(SafeCombine(target, file.Path));
                    if (file.ExistedBefore && HashEquals(current, file.OriginalSha256)) continue;
                    if (HashEquals(current, file.InstalledSha256) || IsPythonCache(file.Path)) return false;
                    kept = true;
                }
                catch (FileNotFoundException) { if (file.ExistedBefore) return false; }
                catch (DirectoryNotFoundException) { if (file.ExistedBefore) return false; }
                catch { return false; }
            }
            return kept;
        }

        public static InstallState LoadState(string target)
        {
            if (String.IsNullOrWhiteSpace(target)) return null;
            try
            {
                string[] statePaths = new string[] { StatePathFor(target), LegacyStatePathFor(target) };
                foreach (string statePath in statePaths)
                {
                    string inventory;
                    try { inventory = ReadInventory(statePath); }
                    catch (FileNotFoundException) { continue; }
                    catch (DirectoryNotFoundException) { continue; }
                    if (inventory == null) return null;
                    InstallState state = Json.Deserialize<InstallState>(inventory);
                    // Only a missing current inventory permits trying the
                    // earlier name. Never substitute it for an invalid one.
                    if (state == null || state.Files == null || !PathsEqual(state.TargetDirectory, target)) return null;
                    // A legacy inventory cannot account for newer backups.
                    // It may retire its named copy, never the entire tree.
                    if (statePath == statePaths[1] && SafeFiles.RecoveryEntryExists(BackupRoot(target)))
                        state.HasUnidentifiedBackups = true;
                    return state;
                }
                return null;
            }
            catch { return null; }
        }

        public static bool IsRevampedInstallation(string target)
        {
            if (String.IsNullOrWhiteSpace(target)) return false;
            try
            {
                string root = Path.GetFullPath(target);
                if (!Directory.Exists(root) || !File.Exists(Path.Combine(root, "ModOrganizer.exe"))) return false;
                if (File.Exists(Path.Combine(root, "eldenring-only.portable"))) return true;

                string markerPath = Path.Combine(root, "MO2-Revamped.install");
                if (File.Exists(markerPath) && String.Equals(
                        ReadInputText(markerPath).Trim(),
                        "MO2-REVAMPED-INSTALLATION-MARKER",
                        StringComparison.Ordinal))
                    return true;

                // v1.0.0 did not ship a dedicated marker. Keep a narrow legacy
                // upgrade path for its branded INI and icon pair.
                string legacyIni = Path.Combine(root, "MO2-Revamped.ini");
                string legacyIcon = Path.Combine(root, "MO2-Revamped.ico");
                if (!File.Exists(legacyIni) || !File.Exists(legacyIcon)) return false;
                string[] lines = ReadInputText(legacyIni)
                    .Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
                bool inSettings = false;
                bool hasSettings = false;
                bool hasLanguage = false;
                foreach (string rawLine in lines)
                {
                    string line = rawLine.Trim();
                    if (line.Length == 0 || line[0] == ';' || line[0] == '#') continue;
                    if (line[0] == '[' && line[line.Length - 1] == ']')
                    {
                        inSettings = String.Equals(line.Substring(1, line.Length - 2).Trim(), "Settings", StringComparison.OrdinalIgnoreCase);
                        hasSettings |= inSettings;
                        continue;
                    }
                    if (!inSettings) continue;
                    int separator = line.IndexOf('=');
                    if (separator <= 0) continue;
                    if (String.Equals(line.Substring(0, separator).Trim(), "language", StringComparison.OrdinalIgnoreCase) &&
                        !String.IsNullOrWhiteSpace(line.Substring(separator + 1)))
                        hasLanguage = true;
                }
                return hasSettings && hasLanguage;
            }
            catch { return false; }
        }

        internal static bool IsEldenRingOnlyInstallation(string target)
        {
            if (String.IsNullOrWhiteSpace(target)) return false;
            try
            {
                string root = Path.GetFullPath(target);
                return Directory.Exists(root) &&
                    File.Exists(Path.Combine(root, "ModOrganizer.exe")) &&
                    File.Exists(Path.Combine(root, "eldenring-only.portable"));
            }
            catch { return false; }
        }

        // A bad copy discovered halfway through a manual restore used to leave
        // a mixture of releases. Check every source we will need before changing
        // the inventory or the first program file. RestoreFiles still rechecks
        // each copy immediately before use and supports interrupted retries.
        private static void CheckRestoreSources(InstallState state, string target)
        {
            foreach (InstallFileState file in state.Files)
            {
                if (!file.ExistedBefore || file.IsUserData || IsMigrationDataPath(file.Path) ||
                    (file.IsPortableMarker && HasPortableUserData(target))) continue;

                // Older records can contain entries without a digest. Keep
                // reporting unsafe paths through RestoreFiles without using them.
                string destination;
                try { destination = SafeCombine(target, file.Path); }
                catch { continue; }
                if (File.Exists(destination))
                {
                    string current = HashFile(destination);
                    if (!String.IsNullOrEmpty(file.OriginalSha256) && HashEquals(current, file.OriginalSha256)) continue;
                    if (!HashEquals(current, file.InstalledSha256) && !IsPythonCache(file.Path)) continue;
                }

                string backup = SafeCombine(state.BackupDirectory, file.Path);
                if (!BackupFileExists(backup))
                    throw new InvalidOperationException(file.Path + InstallerText.T(" (copia ausente)"));
                if (!String.IsNullOrEmpty(file.OriginalSha256) && !HashEquals(InputHash(backup), file.OriginalSha256))
                    throw new InvalidOperationException(file.Path + InstallerText.T(" (la copia no coincide con el original)"));
            }
        }

        private static OperationResult ReverseInstall(SetupRequest request, BackgroundWorker worker)
        {
            string target = request.TargetDirectory;
            SetupMode mode = request.Mode;
            bool restoreMode = mode == SetupMode.Restore;
            // a half-done uninstall is repeated from its record
            bool retry = !restoreMode && !IsRevampedInstallation(target) && HasRetryableRecord(target);
            if (!restoreMode && !retry && !IsRevampedInstallation(target) && IsGoneInstallation(target))
            {
                OperationResult gone = UninstallGoneInstallation(target);
                if (gone != null) return gone;
            }
            if (!IsRevampedInstallation(target) && !retry)
                throw new InvalidOperationException(InstallerText.T("La restauración o desinstalación solo se admite en una instalación identificada de MO2 Revamped. Las instalaciones originales de MO2 no se modifican."));
#if ELDENRING_ONLY_INSTALLER
            if (!retry && !IsEldenRingOnlyInstallation(target))
                throw new InvalidOperationException(InstallerText.T("El instalador aislado solo gestiona una instalación portable marcada para Elden Ring y Nightreign."));
#endif
            InstallState state = LoadState(target);
            if (state == null || String.Equals(state.Status, "Restored", StringComparison.OrdinalIgnoreCase) ||
                String.Equals(state.Status, "Uninstalled", StringComparison.OrdinalIgnoreCase))
            {
                if (restoreMode)
                    throw new InvalidOperationException(InstallerText.T("No se encontró una instalación de MO2 Revamped con copia previa para restaurar."));
                return UninstallUnregisteredMo2(request, worker);
            }
            if (!restoreMode)
                ValidateSafeUninstallTarget(target);
            if (!String.IsNullOrWhiteSpace(state.BackupDirectory) && !IsBackupPathForTarget(state.BackupDirectory, target))
                throw new InvalidOperationException(InstallerText.T("La ruta de copia de seguridad no coincide con esta instalación."));
            if (restoreMode)
            {
                if (String.IsNullOrWhiteSpace(state.BackupDirectory) || !SafeFiles.BackupDirectoryExists(state.BackupDirectory))
                    throw new InvalidOperationException(InstallerText.T("No se encontró la copia de seguridad de la versión anterior."));
                bool hasBackup = false;
                foreach (InstallFileState file in state.Files)
                {
                    if (!file.ExistedBefore || file.IsUserData) continue;
                    try
                    {
                        string backupFile = SafeCombine(state.BackupDirectory, file.Path);
                        if (BackupFileExists(backupFile)) { hasBackup = true; break; }
                    }
                    catch { }
                }
                if (!hasBackup) throw new InvalidOperationException(InstallerText.T("La copia de seguridad no contiene archivos originales recuperables."));
            }
            bool removeAllContents = !restoreMode && request.RemoveAllRemainingContents;
            bool forceCloseMo2 = request.ForceCloseMo2;
            // decided now: once the program's files are gone the folder is
            // no longer recognised
            bool standardInstall = !restoreMode && UsesRevampedGlobalData(target);
            // A keep-data uninstall removes the program and its restore
            // point. Secure any older local edits before changing either.
            string preservedEdits = !restoreMode && !removeAllContents
                ? PreserveReplacedEdits(state, target, uninstall: true) : null;
            EnsureInstallationFree(target, forceCloseMo2, worker);
            if (!restoreMode) EnsureRevampedGlobalDataNotInUse(request, target);
            // what instances keep inside this folder: never touched unless
            // the user asked for that data to go
            List<string> protectedPaths = restoreMode ? new List<string>()
                : ProtectedInstancePaths(target, !removeAllContents && !request.RemoveRevampedAppData, !request.RemoveRevampedAppData);

            bool deferredCleanup;
            InstallState filesState = state;
            if (restoreMode && state.CreatedShortcutPaths != null)
            {
                // A restore returns to the previous version, which keeps its own
                // shortcuts; only those added by the update are removed.
                filesState = new InstallState
                {
                    TargetDirectory = state.TargetDirectory,
                    BackupDirectory = state.BackupDirectory,
                    Status = state.Status,
                    Version = state.Version,
                    InstalledAt = state.InstalledAt,
                    Files = state.Files,
                    ShortcutPaths = state.CreatedShortcutPaths
                };
            }
            if (restoreMode)
            {
                CheckRestoreSources(state, target);
                // a restore cut short leaves the folder mixing both versions:
                // until it ends, an update must not take this backup's place
                state.Status = "Restoring";
                SaveState(state);
            }
            // "everything" is the whole folder only when the setup found it
            // empty: in a folder that held other things before (or a record
            // too old to say), only MO2's program and data go
            bool wholeFolder = removeAllContents && state.TargetWasEmpty;
            // program files changed after the installation: kept, or (asked for)
            // copied to the installer's folder in AppData and removed
            ChangedProgramFiles changed = restoreMode ? null : new ChangedProgramFiles
            {
                CopyRoot = request.RemoveModifiedProgramFiles ? RemovedFilesCopyRoot(target) : null
            };
            List<string> notes = RestoreFiles(filesState, true, !removeAllContents,
                wholeFolder, !restoreMode, changed, worker, out deferredCleanup);
            if (!restoreMode && !wholeFolder)
                notes.AddRange(RemoveLegacyUninstallerFiles(target));
            if (wholeFolder)
            {
                notes.AddRange(RemoveAllRemainingContents(target, protectedPaths));
            }
            else if (!restoreMode)
            {
                if (removeAllContents) notes.AddRange(RemoveInstanceData(target, protectedPaths));
                notes.AddRange(RemoveRuntimeLeftovers(target, protectedPaths, state));
                RemoveEmptyDirectories(target, protectedPaths);
            }
            // the shared data goes before the record and Windows' entry: when
            // it can't all go, the program is still uninstalled and what is
            // left is named; the record isn't written back for it
            List<string> dataNotes = new List<string>();
            if (!restoreMode && notes.Count == 0 && request.RemoveRevampedAppData)
            {
                Report(worker, 95, InstallerText.T("Eliminando los datos globales de MO2 Revamped…"));
                dataNotes.AddRange(RemoveRevampedGlobalData());
                // "my instances" of a standard installation include the
                // portable and isolated ones MO2 created inside its folder
                if (dataNotes.Count == 0 && standardInstall) dataNotes.AddRange(RemoveInstanceRootsInside(target));
            }
            List<string> linkNotes = restoreMode ? new List<string>() : RemoveDeadLinks(target);
            bool keptUninstallEntry = false;
            bool removedUninstallEntry = false;
            // the identity files go last (see RestoreFiles): once
            // ModOrganizer.exe is gone the rest went before it, and Windows
            // shouldn't keep offering an uninstaller that is gone
            bool programGone = !restoreMode && !File.Exists(Path.Combine(Path.GetFullPath(target), "ModOrganizer.exe"));
            if (notes.Count == 0 || programGone)
            {
                // The restored version still lives in this folder. Keep it listed
                // in Windows while its uninstaller exists; otherwise the entry
                // would point to a missing file.
                if (restoreMode && File.Exists(Path.Combine(Path.GetFullPath(target), UninstallerFileName)))
                {
                    // A local uninstaller can exist even when registration failed.
                    try { keptUninstallEntry = RestoreRegisteredDisplayVersion(target, state.PreviousDisplayVersion); }
                    catch (Exception ex) { SetupDiagnostics.Error("Could not update the uninstall entry after restoring '" + target + "'.", ex); }
                }
                else
                {
                    string registryNote = RemoveUninstallEntry(target, out removedUninstallEntry);
                    if (!String.IsNullOrEmpty(registryNote)) notes.Add(registryNote);
                }
                if (removeAllContents)
                    notes.AddRange(RemoveMo2UninstallEntriesForTarget(target));
            }

            string backupWarning = null;
            if (notes.Count == 0)
            {
                bool restoredRecordSaved = false;
                try
                {
                    if (restoreMode)
                    {
                        // Keep the entire backup until the restored record is
                        // committed. A locked record must leave Restore retryable.
                        SaveState(RecordOfRestoredVersion(state));
                        restoredRecordSaved = true;
                    }
                    // Even after restore the lost package hashes are unknown.
                    // Keep the original bytes for manual recovery if a later
                    // uninstall treats them as ordinary program files.
                    if (state.BackupNeedsReview && !removeAllContents)
                    {
                        if (!String.IsNullOrWhiteSpace(state.BackupDirectory) && SafeFiles.BackupDirectoryExists(state.BackupDirectory))
                            backupWarning = BackupReviewMessage(state.BackupDirectory);
                    }
                    else if (state.HasUnidentifiedBackups) RemoveNamedBackup(target, state.BackupDirectory);
                    else CleanupBackup(state.BackupDirectory, target);
                    if (!restoreMode)
                    {
                        DeleteState(target);
                        CleanupInstallerDataRoot();
                    }
                }
                catch (Exception cleanupError)
                {
                    SetupDiagnostics.Error("Cleanup of installer recovery data failed for '" + target + "'.", cleanupError);
                    string warning = InstallerText.T("No se pudieron limpiar todos los archivos de recuperación: ") + cleanupError.Message;
                    // A cleanup error after commit leaves only surplus files.
                    // Never overwrite the completed record with the old one.
                    if (restoredRecordSaved) backupWarning = warning;
                    else notes.Add(warning);
                }
            }

            // the folder itself once nothing is left in it, and the empty
            // folders the first installation created above it; a running
            // uninstaller inside it leaves that to the helper that waits for it
            if (!restoreMode && notes.Count == 0 && !deferredCleanup)
                RemoveEmptyInstallFolder(target, state.CreatedDirectory);

            if (notes.Count > 0)
            {
                state.Status = restoreMode ? "RestoreNeedsAttention" : "UninstallNeedsAttention";
                TrySaveState(state);
            }

            int keptChanged = changed == null ? 0 : changed.Kept.Count;
            if (notes.Count > 0)
                SetupDiagnostics.Info("Left for attention (" + notes.Count + "): " + String.Join("; ", notes.ToArray()));
            if (changed != null && changed.Removed.Count > 0)
                SetupDiagnostics.Info("Removed " + changed.Removed.Count + " changed program files at the user's request; copies in '" + changed.CopyRoot + "'.");
            string message;
            string details;
            string pendingDetails = InstallerText.T("Se conservaron archivos modificados o que no pudieron procesarse: ") + SummarizedNotes(notes) +
                Environment.NewLine + InstallerText.T("La copia de seguridad y el estado se mantienen para poder revisar la operación.") +
                (keptChanged == 0 ? "" : Environment.NewLine + (keptChanged == 1
                    ? InstallerText.T("1 es un archivo del programa que cambió después de instalarse; repetir la desinstalación no lo cambia. «Quitar también los archivos modificados» lo quita guardando una copia y conservando tus datos.")
                    : String.Format(InstallerText.T(
                    "{0} son archivos del programa que cambiaron después de instalarse; repetir la desinstalación no los cambia. «Quitar también los archivos modificados» los quita guardando una copia y conservando tus datos."), keptChanged)));
            if (restoreMode)
            {
                message = notes.Count == 0 ? "Versión anterior de MO2 restaurada." : "La restauración terminó con elementos pendientes.";
                if (notes.Count != 0) details = pendingDetails;
                else if (keptUninstallEntry)
                    details = InstallerText.T("Se recuperaron los archivos de la versión anterior. Sus accesos directos y su entrada de desinstalación se mantienen, y los datos personales se conservaron.");
                else if (removedUninstallEntry)
                    details = InstallerText.T("Se recuperaron los archivos de la versión anterior y se retiró la entrada de desinstalación de MO2 Revamped. Los datos personales se conservaron.");
                else details = InstallerText.T("Destino: ") + target;
            }
            else
            {
                message = notes.Count == 0 ? "MO2 Revamped se desinstaló." : "La desinstalación terminó con archivos conservados o pendientes.";
                details = notes.Count == 0
                    ? removeAllContents && !wholeFolder
                        ? InstallerText.T("Se eliminaron MO2 y sus datos: perfiles, mods, descargas, overwrite y ajustes. La carpeta no estaba vacía cuando se instaló MO2 (o el registro es antiguo), así que lo que no es de MO2 se conservó.")
                    : removeAllContents
                        ? InstallerText.T("Se eliminaron MO2, sus perfiles, mods, descargas, ajustes y el resto del contenido de la carpeta.") +
                          (!String.IsNullOrWhiteSpace(state.BackupDirectory) ? InstallerText.T(" También se eliminó la copia de la versión anterior.") : "") +
                          InstallerText.T(" Las carpetas que creó la instalación se quitan si quedan vacías.")
                        : standardInstall && request.RemoveRevampedAppData
                            ? InstallerText.T("Se retiraron los archivos de MO2 Revamped y lo que MO2 creó en su carpeta, y también tus instancias.")
                        : standardInstall
                            ? InstallerText.T("Se retiraron los archivos de MO2 Revamped y lo que MO2 creó en su carpeta. Tus instancias, mods, descargas y ajustes de AppData\\Local\\MO2 Revamped se conservaron.")
                            : InstallerText.T("Se retiraron los archivos de MO2 Revamped, se restauró la instalación previa cuando correspondía y se conservaron los datos personales.")
                    : pendingDetails;
                if (notes.Count == 0) details += KeptEntriesDetails(target, deferredCleanup);
                if (changed.Removed.Count == 1)
                    details += Environment.NewLine + String.Format(InstallerText.T("Se quitó también 1 archivo del programa que había cambiado; hay una copia en:\n{0}"),
                        changed.CopyRoot);
                else if (changed.Removed.Count > 1)
                    details += Environment.NewLine + String.Format(InstallerText.T("Se quitaron también {0} archivos del programa que habían cambiado; hay una copia en:\n{1}"),
                        changed.Removed.Count, changed.CopyRoot);
            }
            if (!restoreMode && notes.Count == 0 && request.RemoveRevampedAppData)
                details += Environment.NewLine + (dataNotes.Count == 0
                    ? String.Format(InstallerText.T("Se completó la limpieza de datos globales de MO2 Revamped en:\n{0}"), RevampedAppDataDirectory())
                    : String.Format(InstallerText.T("MO2 Revamped se desinstaló, pero no se pudieron borrar todos sus datos de {0}: "), RevampedAppDataDirectory()) +
                      String.Join(", ", dataNotes.ToArray()) + InstallerText.T(". Cierra los programas que los usen y bórralos a mano."));
            if (preservedEdits != null)
                details += Environment.NewLine + String.Format(InstallerText.T("Se guardaron aparte los archivos modificados de la copia anterior en {0}."), preservedEdits);
            if (backupWarning != null) details += Environment.NewLine + backupWarning;
            if (linkNotes.Count > 0)
                details += Environment.NewLine + InstallerText.T("No se pudieron quitar estos accesos o asociaciones: ") + String.Join(", ", linkNotes.ToArray());
            if (deferredCleanup) details += Environment.NewLine + InstallerText.T("El desinstalador abierto se retirará al cerrar esta ventana; si Windows mantiene un bloqueo, se completará al reiniciar.");
            return new OperationResult
            {
                Success = notes.Count == 0 && dataNotes.Count == 0,
                // something to read: the window doesn't close by itself on it
                HasWarnings = preservedEdits != null || backupWarning != null || linkNotes.Count > 0 || dataNotes.Count > 0 || !String.IsNullOrEmpty(OtherAccountWarning()) ||
                    (changed != null && changed.Removed.Count > 0),
                Message = message, Details = details, LaunchPath = null,
                ModifiedProgramFiles = keptChanged
            };
        }

        // the first notes of a long list, and how many more (all of them go to the log)
        private const int NotesShown = 10;
        internal static string SummarizedNotes(List<string> notes)
        {
            if (notes.Count <= NotesShown) return String.Join(", ", notes.ToArray());
            return String.Join(", ", notes.Take(NotesShown).ToArray()) +
                String.Format(InstallerText.T(" y {0} más (la lista completa está en el registro del instalador)"), notes.Count - NotesShown);
        }

        // where an uninstall keeps a copy of the changed program files it removes:
        // a folder of its own for each run, beside the installer's records
        private static string RemovedFilesCopyRoot(string target)
        {
            string name = Path.GetFileName(Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar));
            return Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), StateFolder, "removed-files",
                DateTime.Now.ToString("yyyyMMdd-HHmmss") + " " + name);
        }

        // Called only after IsUnfinishedUpdate accepted the folder. An original
        // executable with a backup means the restore left only local edits.
        // Don't infer a version from a missing backup or a changed executable.
        private static bool HasRestoredProgram(InstallState state, string target)
        {
            if (state == null || state.Files == null ||
                !String.Equals(state.Status, "RestoreNeedsAttention", StringComparison.OrdinalIgnoreCase) ||
                String.IsNullOrWhiteSpace(state.BackupDirectory) || !IsBackupPathForTarget(state.BackupDirectory, target)) return false;
            InstallFileState exe = state.Files.FirstOrDefault(file => file.ExistedBefore && !file.IsUserData &&
                String.Equals(file.Path, "ModOrganizer.exe", StringComparison.OrdinalIgnoreCase));
            return exe != null && !String.IsNullOrEmpty(exe.OriginalSha256) &&
                BackupFileExists(SafeCombine(state.BackupDirectory, exe.Path)) &&
                HashEquals(InputHash(SafeCombine(target, exe.Path)), exe.OriginalSha256);
        }

        // Recreate the earlier package's file inventory after a restore.
        private static InstallState RecordOfRestoredVersion(InstallState update)
        {
            List<InstallFileState> files = new List<InstallFileState>();
            foreach (InstallFileState file in update.Files)
            {
                // a file of unknown origin stays out, so no uninstall can delete it
                if (!file.ExistedBefore || !file.OwnedByRevamped || file.IsUserData || file.IsPortableMarker || String.IsNullOrEmpty(file.OriginalSha256)) continue;
                bool replacedEdit = !String.IsNullOrEmpty(file.PreviousInstalledSha256);
                files.Add(new InstallFileState { Path = file.Path, ExistedBefore = false,
                    InstalledSha256 = replacedEdit ? file.PreviousInstalledSha256 :
                        file.KeptAsChanged ? file.InstalledSha256 : file.OriginalSha256,
                    OwnedByRevamped = true, KeptAsChanged = replacedEdit || file.KeptAsChanged });
            }
            List<string> shortcuts = new List<string>();
            foreach (string shortcut in update.ShortcutPaths ?? new List<string>())
                if (update.CreatedShortcutPaths == null || !update.CreatedShortcutPaths.Exists(created => PathsEqual(created, shortcut)))
                    shortcuts.Add(shortcut);
            return new InstallState
            {
                TargetDirectory = update.TargetDirectory,
                BackupDirectory = "",
                HasUnidentifiedBackups = update.HasUnidentifiedBackups,
                Status = "Completed",
                Version = String.IsNullOrWhiteSpace(update.PreviousDisplayVersion) ? "" : update.PreviousDisplayVersion,
                RestoredVersionUnknown = String.IsNullOrWhiteSpace(update.PreviousDisplayVersion),
                InstalledAt = DateTime.Now.ToString("o"),
                Files = files,
                ShortcutPaths = shortcuts,
                CreatedDirectory = update.CreatedDirectory,
                TargetWasEmpty = update.TargetWasEmpty,
                EntriesBefore = update.EntriesBefore,
                VolumeSerial = update.VolumeSerial,
                PreviousNxmCommand = update.PreviousNxmCommand
            };
        }

        private static OperationResult UninstallUnregisteredMo2(SetupRequest request, BackgroundWorker worker)
        {
            string target = Path.GetFullPath(request.TargetDirectory);
            string executable = Path.Combine(target, "ModOrganizer.exe");
            if (!Directory.Exists(target) || !File.Exists(executable))
                throw new InvalidOperationException(InstallerText.T("Selecciona la carpeta de una instalación que contenga ModOrganizer.exe."));
            ValidateSafeUninstallTarget(target);
            bool standardInstall = UsesRevampedGlobalData(target);
            EnsureInstallationFree(target, request.ForceCloseMo2, worker);
            EnsureRevampedGlobalDataNotInUse(request, target);
            // without a record nobody knows what the folder held before MO2:
            // only MO2's known program files and, when asked, its known data
            // go; whatever else is there stays
            List<string> protectedPaths = ProtectedInstancePaths(target,
                !request.RemoveAllRemainingContents && !request.RemoveRevampedAppData, !request.RemoveRevampedAppData);

            Report(worker, 10, InstallerText.T("Quitando los archivos del programa y conservando los datos…"));
            List<string> notes = RemoveUnregisteredProgramFiles(target, worker, protectedPaths);
            if (notes.Count == 0)
            {
                if (request.RemoveAllRemainingContents)
                {
                    Report(worker, 60, InstallerText.T("Eliminando los datos de MO2 de la carpeta…"));
                    notes.AddRange(RemoveInstanceData(target, protectedPaths));
                }
                notes.AddRange(RemoveRuntimeLeftovers(target, protectedPaths, null));
                RemoveEmptyDirectories(target, protectedPaths);
            }

            // the shared data before the uninstall entries (see ReverseInstall)
            List<string> dataNotes = new List<string>();
            if (notes.Count == 0 && request.RemoveRevampedAppData)
            {
                Report(worker, 95, InstallerText.T("Eliminando los datos globales de MO2 Revamped…"));
                dataNotes.AddRange(RemoveRevampedGlobalData());
                if (dataNotes.Count == 0 && standardInstall) dataNotes.AddRange(RemoveInstanceRootsInside(target));
            }
            List<string> linkNotes = RemoveDeadLinks(target);
            // ModOrganizer.exe goes last: gone, the program is gone
            bool programGone = !File.Exists(executable);
            if (notes.Count == 0 || programGone)
            {
                List<string> registryNotes = RemoveMo2UninstallEntriesForTarget(target);
                notes.AddRange(registryNotes);
            }

            string runningExecutable = RunningUninstaller();
            bool deferredCleanup = false;
            if (notes.Count == 0 && IsPathWithinDirectory(runningExecutable, target) && File.Exists(runningExecutable))
            {
                if (ScheduleRunningUninstaller(runningExecutable, null, target, null)) deferredCleanup = true;
                else notes.Add(Path.GetFileName(runningExecutable) + InstallerText.T(" (Windows no pudo programar su retirada)"));
            }
            // without a record, only the folder itself, never its parents
            if (notes.Count == 0 && !deferredCleanup) RemoveEmptyInstallFolder(target, null);

            if (notes.Count > 0)
                SetupDiagnostics.Info("Left for attention (" + notes.Count + "): " + String.Join("; ", notes.ToArray()));
            string message = notes.Count == 0
                ? "MO2 Revamped se desinstaló."
                : "La desinstalación terminó con elementos pendientes.";
            string details = notes.Count == 0
                ? request.RemoveAllRemainingContents
                    ? InstallerText.T("Se eliminaron MO2 y sus datos: perfiles, mods, descargas, overwrite y ajustes. La carpeta no estaba vacía cuando se instaló MO2 (o el registro es antiguo), así que lo que no es de MO2 se conservó.")
                    : request.RemoveRevampedAppData
                        ? InstallerText.T("Se quitaron los componentes conocidos del programa y tus instancias. Los archivos que no se reconocieron se conservaron.")
                        : InstallerText.T("Se quitaron los componentes conocidos del programa. Los datos de usuario y los archivos que no se reconocieron se conservaron.")
                : InstallerText.T("No se completaron estos elementos: ") + SummarizedNotes(notes) +
                  (programGone ? "" : Environment.NewLine) + (programGone ? "" : InstallerText.T("Vuelve a ejecutar la desinstalación sobre la misma carpeta para terminar la limpieza."));
            if (notes.Count == 0) details += KeptEntriesDetails(target, deferredCleanup);
            if (notes.Count == 0 && request.RemoveRevampedAppData)
                details += Environment.NewLine + (dataNotes.Count == 0
                    ? String.Format(InstallerText.T("Se completó la limpieza de datos globales de MO2 Revamped en:\n{0}"), RevampedAppDataDirectory())
                    : String.Format(InstallerText.T("MO2 Revamped se desinstaló, pero no se pudieron borrar todos sus datos de {0}: "), RevampedAppDataDirectory()) +
                      String.Join(", ", dataNotes.ToArray()) + InstallerText.T(". Cierra los programas que los usen y bórralos a mano."));
            if (linkNotes.Count > 0)
                details += Environment.NewLine + InstallerText.T("No se pudieron quitar estos accesos o asociaciones: ") + String.Join(", ", linkNotes.ToArray());
            if (deferredCleanup)
                details += Environment.NewLine + InstallerText.T("El desinstalador se retirará al cerrar esta ventana y eliminará las carpetas que queden vacías.");
            return new OperationResult
            {
                Success = notes.Count == 0 && dataNotes.Count == 0,
                HasWarnings = linkNotes.Count > 0 || dataNotes.Count > 0 || !String.IsNullOrEmpty(OtherAccountWarning()),
                Message = message, Details = details, LaunchPath = null
            };
        }

        // Uninstall for a folder whose program is gone (deleted by hand, say)
        // while Windows still lists it: its entry and the shortcuts and nxm://
        // link to it go, nothing in the folder is touched. Null when Windows
        // has no entry of this setup for it.
        private static OperationResult UninstallGoneInstallation(string target)
        {
            string full = Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar);
            if (!RegisteredInstallLocationsAnyState().Exists(location => PathsEqual(location, full))) return null;
            SetupDiagnostics.Info("The installation in '" + full + "' is gone; only its uninstall entry and links are removed.");
            List<string> notes = new List<string>();
            string registryNote = RemoveUninstallEntry(full);
            if (!String.IsNullOrEmpty(registryNote)) notes.Add(registryNote);
            // the links first: the record says where nxm:// went before
            List<string> linkNotes = RemoveDeadLinks(full);
            if (String.IsNullOrEmpty(registryNote)) RemoveGoneInstallationData(full);
            string details = InstallerText.T("La instalación ya no estaba en su carpeta: se quitaron su entrada de Windows y sus accesos directos, sin tocar nada de la carpeta.");
            if (notes.Count > 0) details += Environment.NewLine + String.Join(", ", notes.ToArray());
            if (linkNotes.Count > 0)
                details += Environment.NewLine + InstallerText.T("No se pudieron quitar estos accesos o asociaciones: ") + String.Join(", ", linkNotes.ToArray());
            return new OperationResult
            {
                Success = notes.Count == 0,
                HasWarnings = linkNotes.Count > 0,
                Message = notes.Count == 0 ? "MO2 Revamped se desinstaló." : "La desinstalación terminó con elementos pendientes.",
                Details = details
            };
        }

        private static List<string> RemoveUnregisteredProgramFiles(string target, BackgroundWorker worker, List<string> protectedPaths)
        {
            List<string> notes = new List<string>();
            string runningExecutable = RunningUninstaller();
            string[] entries;
            try { entries = Directory.GetFileSystemEntries(target); }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not enumerate install directory '" + target + "' during uninstall.", ex);
                return new List<string> { InstallerText.T("no se pudo leer la carpeta de instalación (") + ex.Message + ")" };
            }

            int index = 0;
            foreach (string entry in entries)
            {
                index++;
                try
                {
                    string full = Path.GetFullPath(entry);
                    string name = Path.GetFileName(full);
                    FileAttributes attributes = File.GetAttributes(full);
                    bool isDirectory = (attributes & FileAttributes.Directory) != 0;
                    // an instance keeps something here (its mods folder set
                    // to a program folder, say): left alone
                    if (TouchesProtected(full, protectedPaths)) continue;
                    if (isDirectory)
                    {
                        if (!Mo2ProgramDirectories.Contains(name)) continue;
                        if ((attributes & FileAttributes.ReparsePoint) != 0)
                        {
                            DeleteFolderLink(full);
                        }
                        else if (UserExtensibleDirectories.Contains(name))
                        {
                            // users add their own plugins and themes here: without an
                            // install record only the files this setup ships are removed,
                            // and with no package list at hand the folder is kept
                            HashSet<string> known = KnownPayloadPaths();
                            if (known == null) continue;
                            foreach (string file in FilesBelowWithoutLinks(full))
                            {
                                string relative = file.Substring(target.Length).TrimStart('\\', '/');
                                if (!known.Contains(relative.Replace('\\', '/')) || PathsEqual(file, runningExecutable)) continue;
                                // not through a junction inside the folder
                                try { SafeCombine(target, relative); }
                                catch { continue; } // cov-exclude: a file listed below the folder without links is always a plain path inside it (no .., no drive, no link above it)
                                FileAttributes fileAttributes = File.GetAttributes(file);
                                if ((fileAttributes & FileAttributes.ReadOnly) != 0)
                                    SetAttributes(file, fileAttributes & ~FileAttributes.ReadOnly);
                                DeleteFile(file);
                                RemoveEmptyParents(Path.GetDirectoryName(file), target);
                            }
                        }
                        else
                        {
                            DeleteDirectoryContents(full, runningExecutable, notes);
                            if (Directory.Exists(full) && Directory.GetFileSystemEntries(full).Length == 0)
                                DeleteDirectory(full, false);
                            else if (Directory.Exists(full))
                                notes.Add(name + InstallerText.T(" (quedaron archivos que no se pudieron retirar)"));
                        }
                    }
                    else
                    {
                        if (PathsEqual(full, runningExecutable) || !IsKnownMo2ProgramFile(name)) continue;
                        // ModOrganizer.exe, unins000.exe and the marker go last
                        if (IdentityFiles.Contains(name, StringComparer.OrdinalIgnoreCase)) continue;
                        if ((attributes & FileAttributes.ReadOnly) != 0)
                            SetAttributes(full, attributes & ~FileAttributes.ReadOnly);
                        DeleteFile(full);
                    }
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove program entry '" + entry + "'.", ex);
                    notes.Add(Path.GetFileName(entry) + " (" + ex.Message + ")");
                }
                if (worker != null && worker.WorkerReportsProgress)
                Report(worker, Math.Min(80, 10 + index * 70 / Math.Max(1, entries.Length)), InstallerText.T("Quitando archivos del programa…"));
            }
            RemoveIdentityFilesLast(target, notes, notes.Count > 0, false);
            return notes;
        }

        // users add their own plugins, themes and translations, and Explorer++
        // keeps its settings next to it
        private static readonly HashSet<string> UserExtensibleDirectories = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "plugins", "stylesheets", "translations", "explorer++"
        };

        // every file path this setup's packages contain (forward slashes), or
        // null when the running copy carries no package list (the uninstallers)
        private static HashSet<string> KnownPayloadPaths()
        {
            HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (bool eldenRingOnly in new bool[] { false, true })
            {
                try
                {
                    PayloadManifest manifest = PackageManifest(eldenRingOnly);
                    if (manifest == null || manifest.Files == null) continue;
                    foreach (PayloadFile file in manifest.Files)
                        if (!String.IsNullOrEmpty(file.Path)) paths.Add(file.Path.Replace('\\', '/'));
                    // the copies a setup under Wine made of vcruntime-wine\
                    if (WineHost.IsRunning)
                        foreach (KeyValuePair<string, PayloadFile> copy in WineRuntimeCopies(manifest))
                            paths.Add(copy.Key.Replace('\\', '/'));
                }
                catch { }
            }
            return paths.Count == 0 ? null : paths;
        }

        private static bool IsKnownMo2ProgramFile(string name)
        {
            if (Mo2ProgramFiles.Contains(name)) return true;
            // MO2's uninstaller, and the data of the Inno Setup one MO2 2.x
            // shipped as unins000 too; unins001 and up belong to whatever
            // else was installed into the same folder
            if (String.Equals(name, "unins000.dat", StringComparison.OrdinalIgnoreCase) ||
                String.Equals(name, "unins000.msg", StringComparison.OrdinalIgnoreCase)) return true;
            // Qt's own libraries (Qt5Core.dll, Qt6WebEngineCore.dll): not any
            // DLL whose name starts with "Qt"
            return (name.StartsWith("Qt5", StringComparison.OrdinalIgnoreCase) ||
                    name.StartsWith("Qt6", StringComparison.OrdinalIgnoreCase)) &&
                name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase);
        }

        private static List<string> RemoveLegacyUninstallerFiles(string target)
        {
            List<string> notes = new List<string>();
            string runningExecutable = RunningUninstaller();
            string[] legacyNames = new string[] { "MO2ForkUninstaller.exe" };
            foreach (string name in legacyNames)
            {
                string path = Path.Combine(target, name);
                if (!File.Exists(path) || PathsEqual(path, runningExecutable)) continue;
                try
                {
                    FileAttributes attributes = File.GetAttributes(path);
                    if ((attributes & FileAttributes.ReadOnly) != 0)
                        SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(path);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove legacy uninstaller '" + path + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                }
            }
            return notes;
        }

        // what points Windows at programs of this folder that are gone now:
        // shortcuts (the setup's, MO2's "Mod Organizer - <instance>" and
        // "Run program" ones, pinned ones), the nxm:// association and the
        // link handler's list. A failure is returned, never thrown.
        private static List<string> RemoveDeadLinks(string target)
        {
            List<string> notes = new List<string>();
            try { notes.AddRange(RemoveDeadShortcuts(target)); }
            catch (Exception ex) { SetupDiagnostics.Error("Could not look for shortcuts to '" + target + "'.", ex); }
            try { notes.AddRange(RemoveDeadNxmRegistration(target)); }
            catch (Exception ex) { SetupDiagnostics.Error("Could not check the nxm:// association for '" + target + "'.", ex); }
            return notes;
        }

        private static List<string> RemoveDeadShortcuts(string target)
        {
            List<string> notes = new List<string>();
            List<string> roots = new List<string>();
            roots.Add(FolderPath(Environment.SpecialFolder.DesktopDirectory));
            roots.Add(FolderPath(Environment.SpecialFolder.StartMenu));
            string roaming = FolderPath(Environment.SpecialFolder.ApplicationData);
            if (!String.IsNullOrEmpty(roaming))
                roots.Add(Path.Combine(roaming, "Microsoft", "Internet Explorer", "Quick Launch", "User Pinned", "TaskBar"));
            // the shared desktop and Start menu only change with elevation
            if (ElevatedProcess())
            {
                roots.Add(FolderPath(Environment.SpecialFolder.CommonDesktopDirectory));
                roots.Add(FolderPath(Environment.SpecialFolder.CommonStartMenu));
            }
            int removed = 0;
            foreach (string root in roots)
            {
                if (String.IsNullOrWhiteSpace(root) || !Directory.Exists(root)) continue;
                Stack<string> pending = new Stack<string>();
                pending.Push(root);
                while (pending.Count > 0)
                {
                    string directory = pending.Pop();
                    string[] links;
                    string[] children;
                    try
                    {
                        links = Directory.GetFiles(directory, "*.lnk", SearchOption.TopDirectoryOnly);
                        children = Directory.GetDirectories(directory, "*", SearchOption.TopDirectoryOnly);
                    }
                    catch { continue; }
                    foreach (string link in links)
                    {
                        string linkTarget;
                        try { linkTarget = GetShortcutTarget(link); }
                        catch { continue; } // cov-exclude: on Windows what IShellLink cannot read goes to WScript.Shell, which gives an empty path; only under Wine (no late-bound COM) it throws
                        // a shortcut into a folder kept with its data (a
                        // portable copy's mods, say) still works: only those
                        // whose program is gone are dead
                        if (String.IsNullOrEmpty(linkTarget) || !IsPathWithinDirectory(linkTarget, target) ||
                            File.Exists(linkTarget) || Directory.Exists(linkTarget)) continue;
                        try
                        {
                            FileAttributes attributes = File.GetAttributes(link);
                            if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(link, attributes & ~FileAttributes.ReadOnly);
                            DeleteFile(link);
                            removed++;
                            SetupDiagnostics.Info("Removed the shortcut '" + link + "' to '" + linkTarget + "'.");
                        }
                        catch (Exception ex)
                        {
                            SetupDiagnostics.Error("Could not remove the shortcut '" + link + "'.", ex);
                            notes.Add(InstallerText.T("acceso directo ") + Path.GetFileName(link) + " (" + ex.Message + ")");
                        }
                    }
                    foreach (string child in children)
                    {
                        try
                        {
                            if ((File.GetAttributes(child) & FileAttributes.ReparsePoint) == 0) pending.Push(child);
                        }
                        catch { } // cov-exclude: only when a folder vanishes between being listed and being looked at
                    }
                }
            }
            RemoveEmptyStartMenuFolders();
            if (removed > 0) SetupDiagnostics.Info("Removed " + removed + " shortcut(s) to programs of '" + target + "'.");
            return notes;
        }

        // the setup's Start menu folder, once it holds nothing
        private static void RemoveEmptyStartMenuFolders()
        {
            foreach (Environment.SpecialFolder menu in new Environment.SpecialFolder[] { Environment.SpecialFolder.StartMenu, Environment.SpecialFolder.CommonStartMenu })
            {
                try
                {
                    string root = FolderPath(menu);
                    if (String.IsNullOrEmpty(root)) continue;
                    string folder = Path.Combine(root, "Programs", "MO2 Revamped");
                    if (Directory.Exists(folder) && (File.GetAttributes(folder) & FileAttributes.ReparsePoint) == 0 &&
                        Directory.GetFileSystemEntries(folder).Length == 0)
                        DeleteDirectory(folder, false);
                }
                catch (Exception ex) { SetupDiagnostics.Error("Could not remove the empty MO2 Revamped Start menu folder.", ex); }
            }
        }

        internal static bool IsElevatedProcess()
        {
            try
            {
                using (WindowsIdentity identity = WindowsIdentity.GetCurrent())
                    return new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
            }
            catch { return false; } // cov-exclude: WindowsIdentity of the running process is always there
        }

        private const string NxmClassKey = "Software\\Classes\\nxm";

        // the program HKCU\Software\Classes\nxm sends Nexus links to, or ""
        internal static string RegisteredNxmHandler()
        {
            try
            {
                using (RegistryKey user = RegistryBase(RegistryHive.CurrentUser, RegistryView.Default))
                using (RegistryKey command = user.OpenSubKey(NxmClassKey + "\\shell\\open\\command", false))
                    return command == null ? "" : CommandExecutable(Convert.ToString(command.GetValue("")));
            }
            catch { return ""; }
        }

        // the whole command HKCU\Software\Classes\nxm runs, or ""
        private static string RegisteredNxmCommand()
        {
            try
            {
                using (RegistryKey user = RegistryBase(RegistryHive.CurrentUser, RegistryView.Default))
                using (RegistryKey command = user.OpenSubKey(NxmClassKey + "\\shell\\open\\command", false))
                    return command == null ? "" : Convert.ToString(command.GetValue("")) ?? "";
            }
            catch { return ""; }
        }

        // the same keys nxmhandler.exe writes (HandlerStorage::registerProxy)
        private static void RegisterNxmHandler(string target)
        {
            string handler = Path.Combine(Path.GetFullPath(target), "nxmhandler.exe");
            if (!File.Exists(handler))
                throw new FileNotFoundException(InstallerText.T("Falta nxmhandler.exe en la instalación."), handler);
            using (RegistryKey user = RegistryBase(RegistryHive.CurrentUser, RegistryView.Default))
            using (RegistryKey key = CreateRegistryKey(user, NxmClassKey))
            {
                if (key == null) throw new InvalidOperationException(InstallerText.T("Windows no dejó escribir la asociación de enlaces nxm://."));
                key.SetValue("", "URL:NXM Protocol", RegistryValueKind.String);
                key.SetValue("URL Protocol", "", RegistryValueKind.String);
                using (RegistryKey command = CreateRegistryKey(key, "shell\\open\\command"))
                {
                    if (command == null) throw new InvalidOperationException(InstallerText.T("Windows no dejó escribir la asociación de enlaces nxm://."));
                    command.SetValue("", "\"" + handler + "\" \"%1\"", RegistryValueKind.String);
                }
            }
            SetupDiagnostics.Info("nxm:// links now open with '" + handler + "'.");
        }

        // the association and the handler list's entries that point into this
        // folder at a program that is gone; one that points elsewhere (another
        // MO2, Vortex) stays as it is
        private static List<string> RemoveDeadNxmRegistration(string target)
        {
            List<string> notes = new List<string>();
            string handler = RegisteredNxmHandler();
            if (!String.IsNullOrEmpty(handler) && IsPathWithinDirectory(handler, target) && !File.Exists(handler))
            {
                try
                {
                    // the program the links opened with before this installation
                    // took them (the user chose that), while it is still there
                    InstallState state = LoadState(target);
                    string previous = state == null ? null : state.PreviousNxmCommand;
                    string previousHandler = CommandExecutable(previous);
                    bool giveBack = previousHandler.Length > 0 && Path.IsPathRooted(previousHandler) && File.Exists(previousHandler) &&
                        !IsPathWithinDirectory(previousHandler, target);
                    using (RegistryKey user = RegistryBase(RegistryHive.CurrentUser, RegistryView.Default))
                    {
                        if (giveBack)
                        {
                            using (RegistryKey command = CreateRegistryKey(user, NxmClassKey + "\\shell\\open\\command"))
                            {
                                if (command == null) throw new InvalidOperationException(InstallerText.T("Windows no dejó escribir la asociación de enlaces nxm://."));
                                command.SetValue("", previous, RegistryValueKind.String);
                            }
                            SetupDiagnostics.Info("nxm:// links open again with '" + previousHandler + "', as before this installation.");
                        }
                        else
                        {
                            DeleteRegistryTree(user, NxmClassKey, false);
                            SetupDiagnostics.Info("Removed the nxm:// association to '" + handler + "'" +
                                (String.IsNullOrEmpty(previousHandler) ? "." : "; the earlier handler '" + previousHandler + "' is gone too."));
                        }
                    }
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the nxm:// association to '" + handler + "'.", ex);
                    notes.Add(InstallerText.T("asociación nxm:// (") + ex.Message + ")");
                }
            }
            string localAppData = FolderPath(Environment.SpecialFolder.LocalApplicationData);
            if (!String.IsNullOrEmpty(localAppData))
            {
                string list = Path.Combine(localAppData, "ModOrganizer", "nxmhandler.ini");
                try { RemoveDeadNxmHandlerEntries(list, target); }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not update the link handler list '" + list + "'.", ex);
                    notes.Add("nxmhandler.ini (" + ex.Message + ")");
                }
            }
            return notes;
        }

        // nxmhandler.ini, as Qt's QSettings writes it: [handlers], size=N and
        // N\games, N\executable, N\arguments. The entries that stay keep their
        // text; only their numbers and the size change.
        private static void RemoveDeadNxmHandlerEntries(string iniPath, string target)
        {
            if (!File.Exists(iniPath)) return;
            string text = ReadInputText(iniPath);
            string newline = text.Contains("\r\n") ? "\r\n" : "\n";
            string[] lines = text.Replace("\r\n", "\n").Split('\n');
            int start = -1, end = lines.Length;
            for (int i = 0; i < lines.Length; i++)
            {
                string trimmed = lines[i].Trim();
                if (!trimmed.StartsWith("[", StringComparison.Ordinal) || !trimmed.EndsWith("]", StringComparison.Ordinal)) continue;
                if (start >= 0) { end = i; break; }
                if (String.Equals(trimmed, "[handlers]", StringComparison.OrdinalIgnoreCase)) start = i;
            }
            if (start < 0) return;
            SortedDictionary<int, List<KeyValuePair<string, string>>> entries = new SortedDictionary<int, List<KeyValuePair<string, string>>>();
            List<string> other = new List<string>();
            for (int i = start + 1; i < end; i++)
            {
                string line = lines[i];
                int equals = line.IndexOf('=');
                int slash = line.IndexOf('\\');
                int index;
                if (equals > 0 && slash > 0 && slash < equals && Int32.TryParse(line.Substring(0, slash).Trim(), out index))
                {
                    List<KeyValuePair<string, string>> fields;
                    if (!entries.TryGetValue(index, out fields)) { fields = new List<KeyValuePair<string, string>>(); entries.Add(index, fields); }
                    fields.Add(new KeyValuePair<string, string>(line.Substring(slash + 1, equals - slash - 1), line.Substring(equals + 1)));
                    continue;
                }
                if (equals > 0 && String.Equals(line.Substring(0, equals).Trim(), "size", StringComparison.OrdinalIgnoreCase)) continue;
                other.Add(line);
            }
            List<List<KeyValuePair<string, string>>> kept = new List<List<KeyValuePair<string, string>>>();
            int dropped = 0;
            foreach (KeyValuePair<int, List<KeyValuePair<string, string>>> entry in entries)
            {
                string executable = null;
                foreach (KeyValuePair<string, string> field in entry.Value)
                    if (String.Equals(field.Key.Trim(), "executable", StringComparison.OrdinalIgnoreCase)) executable = DecodeQtIniValue(field.Value);
                if (!String.IsNullOrEmpty(executable) && IsPathWithinDirectory(executable, target) && !File.Exists(executable))
                {
                    dropped++;
                    continue;
                }
                kept.Add(entry.Value);
            }
            if (dropped == 0) return;
            List<string> output = new List<string>();
            for (int i = 0; i <= start; i++) output.Add(lines[i]);
            output.Add("size=" + kept.Count);
            for (int i = 0; i < kept.Count; i++)
                foreach (KeyValuePair<string, string> field in kept[i])
                    output.Add((i + 1) + "\\" + field.Key + "=" + field.Value);
            // blank lines and anything unknown keep their place at the end
            output.AddRange(other);
            for (int i = end; i < lines.Length; i++) output.Add(lines[i]);
            string temporary = iniPath + ".mo2setup.tmp";
            try
            {
                WriteText(temporary, String.Join(newline, output.ToArray()), new UTF8Encoding(false));
                ReplaceFile(temporary, iniPath);
            }
            catch
            {
                // the list stays as it was (in use, read-only): no copy beside
                // it. Without the list the copy is all there is, and it stays.
                if (File.Exists(iniPath))
                {
                    try { if (File.Exists(temporary)) DeleteFile(temporary); }
                    catch { } // cov-exclude: the copy this run just wrote and can't delete is left as before
                }
                throw;
            }
            SetupDiagnostics.Info("Removed " + dropped + " entr" + (dropped == 1 ? "y" : "ies") + " for '" + target + "' from '" + iniPath + "'.");
        }

        // a value as QSettings writes it in an INI file: maybe quoted, with
        // \\, \" and \xHHHH escapes
        private static string DecodeQtIniValue(string raw)
        {
            string value = (raw ?? "").Trim();
            if (value.Length >= 2 && value[0] == '"' && value[value.Length - 1] == '"') value = value.Substring(1, value.Length - 2);
            StringBuilder result = new StringBuilder(value.Length);
            for (int i = 0; i < value.Length; i++)
            {
                char character = value[i];
                if (character != '\\' || i + 1 >= value.Length) { result.Append(character); continue; }
                char next = value[++i];
                if (next == 'x')
                {
                    int code = 0, digits = 0;
                    while (digits < 4 && i + 1 < value.Length && Uri.IsHexDigit(value[i + 1]))
                    {
                        code = code * 16 + Convert.ToInt32(value[++i].ToString(), 16);
                        digits++;
                    }
                    result.Append((char)code);
                }
                else if (next == 't') result.Append('\t');
                else if (next == 'n') result.Append('\n');
                else if (next == 'r') result.Append('\r');
                else result.Append(next);
            }
            return result.ToString();
        }

        // whether every backslash in a value is one QSettings writes: \\, \"
        // or \x followed by hex digits
        private static bool QtEscapedValue(string raw)
        {
            string value = UnquotedIniValue(raw);
            for (int i = 0; i < value.Length; i++)
            {
                if (value[i] != '\\') continue;
                if (i + 1 >= value.Length) return false;
                char next = value[i + 1];
                if (next == '\\' || next == '"') { i++; continue; }
                if (next == 'x' && i + 2 < value.Length && Uri.IsHexDigit(value[i + 2])) { i++; continue; }
                return false;
            }
            return true;
        }

        private static string UnquotedIniValue(string raw)
        {
            string value = (raw ?? "").Trim();
            return value.Length >= 2 && value[0] == '"' && value[value.Length - 1] == '"' ? value.Substring(1, value.Length - 2) : value;
        }

        // the executable a command line starts ("C:\x\y.exe" "%1" or C:\x\y.exe %1)
        private static string CommandExecutable(string command)
        {
            if (String.IsNullOrWhiteSpace(command)) return "";
            string trimmed = command.Trim();
            if (trimmed.StartsWith("\"", StringComparison.Ordinal))
            {
                int endQuote = trimmed.IndexOf('"', 1);
                return endQuote <= 1 ? "" : trimmed.Substring(1, endQuote - 1);
            }
            int firstSpace = trimmed.IndexOf(' ');
            return firstSpace < 0 ? trimmed : trimmed.Substring(0, firstSpace);
        }

        // instance folders MO2 keeps inside its own folder: those of a
        // portable copy, and the portable and isolated instances MO2 Revamped
        // creates beside a standard installation
        private static readonly string[] InstanceDataDirectories = new string[]
        {
            "profiles", "mods", "downloads", "overwrite", "cache",
            "PortableInstances", "IsolatedInstances", "GlobalInstances",
            "Elden Ring Shared Saves", "Elden Ring Shared Saves Backups", "Elden Ring Global Save Backups",
            "Nightreign Shared Saves", "Nightreign Shared Saves Backups", "Nightreign Global Save Backups"
        };

        // the folders of InstanceDataDirectories in this folder that hold anything
        internal static List<string> InstanceFoldersInside(string target)
        {
            List<string> found = new List<string>();
            if (String.IsNullOrWhiteSpace(target)) return found;
            foreach (string name in InstanceDataDirectories)
            {
                try
                {
                    string path = Path.Combine(target, name);
                    if (Directory.Exists(path) && HasEntries(path)) found.Add(name);
                }
                catch { }
            }
            return found;
        }

        // what an instance keeps inside this folder: its base folder, mods,
        // downloads, profiles, overwrite and cache as every ModOrganizer.ini
        // places them (the folder's own, its portable, isolated and global
        // instances, and the standard instances in AppData), and the instance
        // folders themselves. An uninstall never removes these unless the user
        // asked for that data to go (insideInstances: the instances inside the
        // folder; globalInstances: those in AppData).
        internal static List<string> ProtectedInstancePaths(string target, bool insideInstances, bool globalInstances)
        {
            List<string> found = new List<string>();
            string root;
            try { root = Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar); }
            catch { return found; }
            List<string> instances = new List<string>();
            if (insideInstances)
            {
                instances.Add(root);
                foreach (string parent in new string[] { "PortableInstances", "IsolatedInstances", "GlobalInstances" })
                {
                    try
                    {
                        string folder = Path.Combine(root, parent);
                        if (!Directory.Exists(folder) || (File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0) continue;
                        foreach (string instance in Directory.GetDirectories(folder))
                        {
                            instances.Add(instance);
                            found.Add(instance);
                        }
                    }
                    catch { }
                }
            }
            if (globalInstances)
            {
                try
                {
                    string global = Path.Combine(RevampedAppDataDirectory(), "Instances");
                    if (Directory.Exists(global)) instances.AddRange(Directory.GetDirectories(global));
                }
                catch { }
            }
            foreach (string instance in instances)
            {
                if (!File.Exists(Path.Combine(instance, "ModOrganizer.ini"))) continue;
                List<string> paths = new List<string>();
                try { paths.Add(ResolveBaseDirectory(instance)); }
                catch { }
                foreach (string[] setting in new string[][] {
                    new string[] { "mod_directory", "mods" }, new string[] { "download_directory", "downloads" },
                    new string[] { "profiles_directory", "profiles" }, new string[] { "overwrite_directory", "overwrite" } })
                {
                    try { paths.Add(ResolveConfiguredDirectory(instance, setting[0], setting[1])); }
                    catch { }
                }
                // the web cache only when it was moved on purpose: in its
                // default place it is a leftover the uninstall clears
                try
                {
                    if (!String.IsNullOrEmpty(ReadIniSetting(Path.Combine(instance, "ModOrganizer.ini"), "cache_directory")))
                        paths.Add(ResolveConfiguredDirectory(instance, "cache_directory", "webcache"));
                }
                catch { }
                foreach (string path in paths)
                {
                    if (String.IsNullOrEmpty(path)) continue;
                    // the folder itself as a portable instance's base is not a
                    // reason to keep all of it: its data folders are listed one by one
                    if (PathsEqual(path, root)) continue;
                    if (IsPathWithinDirectory(path, root) && !found.Exists(known => PathsEqual(known, path))) found.Add(path);
                }
            }
            return found;
        }

        // the Elden Ring / Nightreign shared saves and their backups (see
        // InstanceSaveFolders) of the folder's own instance, the instances in
        // it and, with globalToo, those in AppData: they can be a save's only
        // copy, so no uninstall option removes them (a link stays as it is too)
        internal static List<string> SharedSaveFolders(string target, bool globalToo)
        {
            List<string> instances = new List<string>();
            List<string> found = new List<string>();
            try
            {
                string root = Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar);
                instances.Add(root);
                foreach (string parent in new string[] { "PortableInstances", "IsolatedInstances", "GlobalInstances" })
                {
                    string folder = Path.Combine(root, parent);
                    if (Directory.Exists(folder) && (File.GetAttributes(folder) & FileAttributes.ReparsePoint) == 0)
                        instances.AddRange(Directory.GetDirectories(folder));
                }
            }
            catch { }
            if (globalToo)
            {
                try
                {
                    string global = Path.Combine(RevampedAppDataDirectory(), "Instances");
                    if (Directory.Exists(global)) instances.AddRange(Directory.GetDirectories(global));
                }
                catch { }
            }
            foreach (string instance in instances)
            {
                List<string> candidates = new List<string>();
                foreach (string game in new string[] { "Elden Ring", "Nightreign" })
                    foreach (string suffix in new string[] { " Shared Saves", " Shared Saves Backups", " Global Save Backups" })
                        candidates.Add(Path.Combine(instance, game + suffix));
                try { foreach (KeyValuePair<string, string> folder in InstanceSaveFolders(instance)) candidates.Add(folder.Key); }
                catch { }
                foreach (string candidate in candidates)
                    if (Directory.Exists(candidate) && !found.Exists(known => PathsEqual(known, candidate))) found.Add(candidate);
            }
            return found;
        }

        private static List<string> WithSharedSaves(List<string> protectedPaths, string target, bool globalToo)
        {
            List<string> kept = new List<string>(protectedPaths ?? new List<string>());
            kept.AddRange(SharedSaveFolders(target, globalToo));
            return kept;
        }

        // true when the entry is a protected folder, holds one, or lies inside one
        private static bool TouchesProtected(string entry, List<string> protectedPaths)
        {
            if (protectedPaths == null) return false;
            foreach (string path in protectedPaths)
                if (PathsEqual(entry, path) || IsPathWithinDirectory(path, entry) || IsPathWithinDirectory(entry, path)) return true;
            return false;
        }

        // every file below a folder, never through a junction or link
        private static List<string> FilesBelowWithoutLinks(string directory)
        {
            List<string> files = new List<string>();
            Stack<string> pending = new Stack<string>();
            pending.Push(directory);
            while (pending.Count > 0)
            {
                DirectoryInfo current = new DirectoryInfo(pending.Pop());
                try
                {
                    if ((current.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                    foreach (FileInfo file in current.GetFiles())
                        if ((file.Attributes & FileAttributes.ReparsePoint) == 0) files.Add(file.FullName);
                    foreach (DirectoryInfo child in current.GetDirectories())
                        if ((child.Attributes & FileAttributes.ReparsePoint) == 0) pending.Push(child.FullName);
                }
                catch { }
            }
            return files;
        }

        // the data MO2 keeps beside a portable or isolated copy, by name
        private static readonly string[] InstanceDataFiles = new string[]
        {
            "ModOrganizer.ini", "categories.dat", "nexuscatmap.dat", "MO2-Revamped-Global.ini", "EldenRingOnly.ini",
            "eldenring_mo2_launch_methods.json", "portable.txt", "eldenring-only.portable"
        };

        // "Remove everything" in a folder that wasn't empty before MO2 (or
        // without a record that says so): MO2's own data folders and files by
        // name, nothing else
        private static List<string> RemoveInstanceData(string target, List<string> protectedPaths)
        {
            List<string> notes = new List<string>();
            string root = Path.GetFullPath(target);
            string runningExecutable = RunningUninstaller();
            List<string> saves = SharedSaveFolders(root, false);
            List<string> kept = WithSharedSaves(protectedPaths, root, false);
            foreach (string name in InstanceDataDirectories)
            {
                string directory = Path.Combine(root, name);
                try
                {
                    // a folder holding shared saves loses everything but them
                    if (!Directory.Exists(directory) || TouchesProtected(directory, protectedPaths) ||
                        saves.Exists(save => PathsEqual(directory, save) || IsPathWithinDirectory(directory, save))) continue;
                    if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0)
                    {
                        if (!TouchesProtected(directory, saves)) DeleteFolderLink(directory);
                        continue;
                    }
                    DeleteDirectoryContents(directory, runningExecutable, notes, kept);
                    if (Directory.Exists(directory) && Directory.GetFileSystemEntries(directory).Length == 0) DeleteDirectory(directory, false);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the data folder '" + directory + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                }
            }
            foreach (string name in InstanceDataFiles)
            {
                string file = Path.Combine(root, name);
                try
                {
                    if (!File.Exists(file)) continue;
                    FileAttributes attributes = File.GetAttributes(file);
                    if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(file, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(file);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the data file '" + file + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                }
            }
            return notes;
        }

        // the portable and isolated instances MO2 Revamped created inside a
        // standard installation, once the user chose to remove the instances
        private static List<string> RemoveInstanceRootsInside(string target)
        {
            List<string> notes = new List<string>();
            string runningExecutable = RunningUninstaller();
            List<string> saves = SharedSaveFolders(target, false);
            foreach (string name in new string[] { "PortableInstances", "IsolatedInstances", "GlobalInstances" })
            {
                string directory = Path.Combine(Path.GetFullPath(target), name);
                try
                {
                    if (!Directory.Exists(directory)) continue;
                    if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0) { DeleteFolderLink(directory); continue; }
                    DeleteDirectoryContents(directory, runningExecutable, notes, saves);
                    if (Directory.Exists(directory) && Directory.GetFileSystemEntries(directory).Length == 0) DeleteDirectory(directory, false);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the instance folder '" + directory + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                }
            }
            return notes;
        }

        // what an uninstall leaves in the folder: everything that is not
        // MO2's, kept and named, and whether the folder itself went
        private static string KeptEntriesDetails(string target, bool deferredCleanup)
        {
            try
            {
                if (!Directory.Exists(target))
                    return Environment.NewLine + InstallerText.T("La carpeta de instalación se quitó.");
                string runningExecutable = RunningUninstaller();
                List<string> left = new List<string>();
                foreach (string entry in Directory.GetFileSystemEntries(target))
                    if (!PathsEqual(entry, runningExecutable)) left.Add(Path.GetFileName(entry));
                if (left.Count == 0)
                    return deferredCleanup ? "" : Environment.NewLine + InstallerText.T("La carpeta de instalación se quitó.");
                List<string> shown = left.Take(12).ToList();
                if (left.Count > shown.Count) shown.Add("…");
                return Environment.NewLine + InstallerText.T("La carpeta se conservó porque contiene cosas que no son de MO2 o datos que decidiste mantener: ") +
                    String.Join(", ", shown.ToArray());
            }
            catch { return ""; }
        }

        // the top-level entries of an installation that are neither MO2's
        // program, its record's files, what it writes while it runs nor its
        // data: an uninstall always keeps them
        internal static List<string> UnknownEntries(string target)
        {
            List<string> unknown = new List<string>();
            try
            {
                string root = Path.GetFullPath(target);
                if (!Directory.Exists(root)) return unknown;
                HashSet<string> known = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                InstallState state = LoadState(root);
                foreach (string name in Mo2ProgramDirectories) known.Add(name);
                foreach (string name in RuntimeLeftoverDirectories) if (IsMo2Leftover(state, name)) known.Add(name);
                foreach (string name in InstanceDataDirectories) known.Add(name);
                foreach (string name in InstanceDataFiles) known.Add(name);
                foreach (string name in new string[] { "nxmhandler.ini", "nxmhandler.log" }) if (IsMo2Leftover(state, name)) known.Add(name);
                foreach (string name in new string[] { "MO2-Revamped.ini", "setup-language.txt" }) known.Add(name);
                if (state != null && state.Files != null)
                    foreach (InstallFileState file in state.Files)
                        if (!String.IsNullOrEmpty(file.Path)) known.Add(file.Path.Replace('/', '\\').Split('\\')[0]);
                HashSet<string> payload = KnownPayloadPaths();
                if (payload != null)
                    foreach (string path in payload) known.Add(path.Split('/')[0]);
                foreach (string entry in Directory.GetFileSystemEntries(root))
                {
                    string name = Path.GetFileName(entry);
                    if (known.Contains(name) || IsKnownMo2ProgramFile(name) ||
                        (File.Exists(entry) && IsSharedLeftoverName(name) && IsMo2Leftover(state, name))) continue;
                    unknown.Add(name);
                }
            }
            catch { }
            return unknown;
        }

        // what MO2 writes beside itself while it runs and isn't data: logs,
        // caches, crash dumps, the link handler's settings and Python's
        private static readonly string[] RuntimeLeftoverDirectories = new string[]
        {
            "logs", "webcache", "crashDumps", "crashes", "diagnostics"
        };
        private static readonly string[] RuntimeLeftoverFiles = new string[]
        {
            "nxmhandler.ini", "nxmhandler.log", "plugins\\plugin_python\\data\\settings.json",
            // which games each plugin serves: MO2 writes it again after loading them (PluginContainer)
            "plugins\\plugin-games.json"
        };
        // the folders of the Nexus answers MO2 caches (Qt's QNetworkDiskCache in
        // cache_directory: %BASE_DIR%/cache in a portable copy, webcache by
        // default): only that cache's own files go (see IsNetworkCacheFile),
        // never the folder's other contents (the Nexus login's cookies, the
        // browser's cache or anything else)
        private static readonly string[] NetworkCacheDirectories = new string[] { "cache", "webcache" };
        // of those, the names any program (or the user) could have used too,
        // and the *.log and *.dmp at the top: they are MO2's only when the
        // install record shows the folder didn't have them before MO2
        private static readonly HashSet<string> SharedLeftoverNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "logs", "crashes", "diagnostics", "cache"
        };

        private static bool IsSharedLeftoverName(string name)
        {
            string extension = Path.GetExtension(name);
            return SharedLeftoverNames.Contains(name) ||
                (String.Equals(extension, ".log", StringComparison.OrdinalIgnoreCase) && !String.Equals(name, "nxmhandler.log", StringComparison.OrdinalIgnoreCase)) ||
                String.Equals(extension, ".dmp", StringComparison.OrdinalIgnoreCase);
        }

        // whether a leftover at the top of the folder (by name) is MO2's: one
        // only MO2 makes is, unless the record says it was there before; one
        // any program could make only when the record shows it wasn't (no
        // record, or one too old to know: kept)
        internal static bool IsMo2Leftover(InstallState state, string name)
        {
            if (state != null && state.EntriesBefore != null)
                return !state.EntriesBefore.Contains(name, StringComparer.OrdinalIgnoreCase);
            if (!IsSharedLeftoverName(name)) return true;
            return state != null && state.TargetWasEmpty;
        }

        // state: the installation's record, null without one
        private static List<string> RemoveRuntimeLeftovers(string target, List<string> protectedPaths, InstallState state)
        {
            List<string> notes = new List<string>();
            string root = Path.GetFullPath(target);
            string runningExecutable = RunningUninstaller();
            foreach (string name in RuntimeLeftoverDirectories)
            {
                try
                {
                    string directory = Path.Combine(root, name);
                    if (!Directory.Exists(directory) || TouchesProtected(directory, protectedPaths)) continue;
                    if (!IsMo2Leftover(state, name))
                    {
                        SetupDiagnostics.Info("Kept '" + directory + "': nothing shows MO2 made it.");
                        continue;
                    }
                    if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0) { DeleteFolderLink(directory); continue; }
                    DeleteDirectoryContents(directory, runningExecutable, notes, protectedPaths);
                    if (Directory.Exists(directory) && Directory.GetFileSystemEntries(directory).Length == 0) DeleteDirectory(directory, false);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the leftover folder '" + name + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                }
            }
            foreach (string name in NetworkCacheDirectories)
            {
                string directory = Path.Combine(root, name);
                try
                {
                    if (!Directory.Exists(directory)) continue;
                    if (!IsMo2Leftover(state, name))
                    {
                        SetupDiagnostics.Info("Kept '" + directory + "': nothing shows MO2 made it.");
                        continue;
                    }
                    RemoveNetworkCache(directory, notes);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the network cache in '" + directory + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                }
            }
            List<string> files = new List<string>(RuntimeLeftoverFiles);
            // the crash dumps and logs MO2 leaves at the top
            try
            {
                foreach (string file in Directory.GetFiles(root))
                {
                    string extension = Path.GetExtension(file);
                    if (String.Equals(extension, ".log", StringComparison.OrdinalIgnoreCase) ||
                        String.Equals(extension, ".dmp", StringComparison.OrdinalIgnoreCase))
                        files.Add(Path.GetFileName(file));
                }
            }
            catch { }
            foreach (string relative in files)
            {
                try
                {
                    string path = SafeCombine(root, relative);
                    if (!File.Exists(path) || TouchesProtected(path, protectedPaths)) continue;
                    if (!IsMo2Leftover(state, relative.Split('\\')[0]))
                    {
                        SetupDiagnostics.Info("Kept '" + path + "': nothing shows MO2 made it.");
                        continue;
                    }
                    FileAttributes attributes = File.GetAttributes(path);
                    if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(path);
                    RemoveEmptyParents(Path.GetDirectoryName(path), root);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the leftover file '" + relative + "'.", ex);
                    notes.Add(relative + " (" + ex.Message + ")");
                }
            }
            return notes;
        }

        // a file of Qt's network cache by its path in the cache folder: an
        // entry (data<version>\<one character>\<name>.d) or one being written
        // (prepared\<name>.d). MO2 asks the Nexus again for whatever it held.
        internal static bool IsNetworkCacheFile(string relative)
        {
            if (String.IsNullOrEmpty(relative)) return false;
            string[] parts = relative.Replace('/', '\\').Trim('\\').Split('\\');
            if (!String.Equals(Path.GetExtension(parts[parts.Length - 1]), ".d", StringComparison.OrdinalIgnoreCase)) return false;
            if (parts.Length == 2) return String.Equals(parts[0], "prepared", StringComparison.OrdinalIgnoreCase);
            return parts.Length == 3 && parts[1].Length == 1 && IsNetworkCacheDataFolder(parts[0]);
        }

        // data<version>, the folder of the network cache's entries
        private static bool IsNetworkCacheDataFolder(string name)
        {
            return name.Length > 4 && name.StartsWith("data", StringComparison.OrdinalIgnoreCase) && name.Substring(4).All(c => c >= '0' && c <= '9');
        }

        // the network cache's files in this folder (see IsNetworkCacheFile),
        // then its folders that are left empty, and the folder itself when
        // nothing else is in it; anything else in it stays
        private static void RemoveNetworkCache(string directory, List<string> notes)
        {
            if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0)
            {
                SetupDiagnostics.Info("Kept '" + directory + "': it is a link.");
                return;
            }
            int removed = 0, kept = 0;
            foreach (string file in FilesBelowWithoutLinks(directory))
            {
                if (!IsNetworkCacheFile(file.Substring(directory.Length)))
                {
                    kept++;
                    continue;
                }
                try
                {
                    FileAttributes attributes = File.GetAttributes(file);
                    if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(file, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(file);
                    removed++;
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove the cache file '" + file + "'.", ex);
                    notes.Add(Path.GetFileName(directory) + "\\" + file.Substring(directory.Length).TrimStart('\\') + " (" + ex.Message + ")");
                }
            }
            foreach (string folder in Directory.GetDirectories(directory))
            {
                string name = Path.GetFileName(folder);
                if (!String.Equals(name, "prepared", StringComparison.OrdinalIgnoreCase) && !IsNetworkCacheDataFolder(name)) continue;
                if ((File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0) continue;
                foreach (string child in Directory.GetDirectories(folder))
                    if (Path.GetFileName(child).Length == 1 && (File.GetAttributes(child) & FileAttributes.ReparsePoint) == 0 &&
                        Directory.GetFileSystemEntries(child).Length == 0)
                        DeleteDirectory(child, false);
                if (Directory.GetFileSystemEntries(folder).Length == 0) DeleteDirectory(folder, false);
            }
            if (Directory.GetFileSystemEntries(directory).Length == 0) DeleteDirectory(directory, false);
            if (removed > 0 || kept > 0)
                SetupDiagnostics.Info("Network cache in '" + directory + "': removed " + removed + " file(s)" +
                    (kept > 0 ? ", kept " + kept + " that are not its own" : "") + ".");
        }

        // the installation folder once it is empty, and the empty folders
        // above it up to the one the first installation created (stopAt;
        // none without a record that says so). An antivirus scan or an
        // Explorer window can hold it a moment, so it is tried for a few seconds.
        private static void RemoveEmptyInstallFolder(string target, string stopAt)
        {
            for (int attempt = 0; attempt < 12; attempt++)
            {
                RemoveEmptyInstallDirectoryAndParent(target, stopAt);
                try
                {
                    if (!Directory.Exists(target) || Directory.GetFileSystemEntries(target).Length != 0) return;
                }
                catch { return; }
                System.Threading.Thread.Sleep(250);
            }
            SetupDiagnostics.Info("The empty installation folder '" + target + "' could not be removed; another program still holds it.");
        }

        // a silent uninstall run from a copy: the unins000.exe inside the
        // installation that started it, still running until the copy ends
        private static string heldUninstaller;
        private static int heldUninstallerProcessId;

        internal static void HoldUninstaller(string path, int processId)
        {
            heldUninstaller = path;
            heldUninstallerProcessId = processId;
        }

        // the uninstaller whose file can't be deleted yet: this process, or
        // the one that started it
        private static string RunningUninstaller()
        {
            return Path.GetFullPath(String.IsNullOrEmpty(heldUninstaller) ? Application.ExecutablePath : heldUninstaller);
        }

        private static int RunningUninstallerProcessId()
        {
            return String.IsNullOrEmpty(heldUninstaller) ? Process.GetCurrentProcess().Id : heldUninstallerProcessId;
        }

        // folders the instances' ModOrganizer.ini files place outside the
        // folders an uninstall removes: never touched, so the window can say so
        internal static List<string> ExternalDataFolders(string target, bool includeGlobalData)
        {
            List<string> roots = new List<string>();
            List<string> instances = new List<string>();
            try
            {
                if (!String.IsNullOrWhiteSpace(target) && Directory.Exists(target))
                {
                    string root = Path.GetFullPath(target);
                    roots.Add(root);
                    instances.Add(root);
                    foreach (string parent in new string[] { "PortableInstances", "IsolatedInstances", "GlobalInstances" })
                    {
                        string folder = Path.Combine(root, parent);
                        if (Directory.Exists(folder)) instances.AddRange(Directory.GetDirectories(folder));
                    }
                }
                if (includeGlobalData)
                {
                    string data = RevampedAppDataDirectory();
                    roots.Add(data);
                    string global = Path.Combine(data, "Instances");
                    if (Directory.Exists(global)) instances.AddRange(Directory.GetDirectories(global));
                }
            }
            catch { }
            List<string> outside = new List<string>();
            foreach (string instance in instances)
            {
                if (!File.Exists(Path.Combine(instance, "ModOrganizer.ini"))) continue;
                foreach (string[] setting in new string[][] {
                    new string[] { "mod_directory", "mods" }, new string[] { "download_directory", "downloads" },
                    new string[] { "profiles_directory", "profiles" }, new string[] { "overwrite_directory", "overwrite" } })
                {
                    try
                    {
                        string path = ResolveConfiguredDirectory(instance, setting[0], setting[1]);
                        if (String.IsNullOrEmpty(path) || !Directory.Exists(path)) continue;
                        bool inside = roots.Exists(root => PathsEqual(path, root) || IsPathWithinDirectory(path, root));
                        if (!inside && !outside.Exists(known => PathsEqual(known, path))) outside.Add(path);
                    }
                    catch { }
                }
            }
            return outside;
        }

        // the user signed in to this session when the setup runs as another
        // account (an administrator's credentials at the elevation prompt)
        internal static string OtherAccountWarning()
        {
            string sessionUser = SessionUserName();
            if (String.IsNullOrEmpty(sessionUser) || !RunsAsAnotherAccount()) return null;
            return String.Format(InstallerText.T("El instalador se ejecuta con la cuenta {0}, no con la tuya ({1}): los accesos directos, la asociación de enlaces nxm:// y los datos de recuperación del instalador van a esa cuenta. Para tenerlos en la tuya, inicia sesión con una cuenta de administrador y ejecuta el instalador desde ella."),
                Environment.UserName, sessionUser);
        }

        // changed: an uninstall's program files that changed after the
        // installation, kept or removed (see ChangedProgramFiles); null otherwise
        private static List<string> RestoreFiles(InstallState state, bool report, bool preserveUserData,
            bool removeTargetFolderAfterSelfCleanup, bool uninstallMode, ChangedProgramFiles changed, BackgroundWorker worker, out bool deferredCleanup)
        {
            List<string> notes = new List<string>();
            deferredCleanup = false;
            string target = Path.GetFullPath(state.TargetDirectory);
            string runningExecutable = RunningUninstaller();
            bool runningUninstallerInTarget = uninstallMode && IsPathWithinDirectory(runningExecutable, target);
            // the running uninstaller's own file goes (or comes back from the
            // backup) only after the loop, and only when nothing was left behind:
            // otherwise the Windows entry would point to an uninstaller that is gone
            string restoreRunningUninstaller = null;
            bool scheduleRunningUninstaller = runningUninstallerInTarget && File.Exists(runningExecutable);
            if (scheduleRunningUninstaller)
            {
                if (!removeTargetFolderAfterSelfCleanup && !String.IsNullOrWhiteSpace(state.BackupDirectory))
                {
                    foreach (InstallFileState file in state.Files)
                    {
                        try
                        {
                            if (!file.ExistedBefore || file.OwnedByRevamped ||
                                !PathsEqual(SafeCombine(target, file.Path), runningExecutable)) continue;
                            string backup = SafeCombine(state.BackupDirectory, file.Path);
                            if (BackupFileExists(backup) && (String.IsNullOrEmpty(file.OriginalSha256) || HashEquals(InputHash(backup), file.OriginalSha256)))
                                restoreRunningUninstaller = backup;
                            break;
                        }
                        catch { }
                    }
                }
            }
            int index = 0;
            // an uninstall takes what makes the folder an installation (its
            // markers, unins000.exe, ModOrganizer.exe) last, and only once
            // everything before them went: a file Windows keeps open leaves a
            // folder the uninstaller still recognises and can try again
            IEnumerable<InstallFileState> ordered = uninstallMode
                ? state.Files.OrderBy(entry => RemovalOrder(entry)).ToList()
                : state.Files;
            bool removalFailed = false;
            bool keptIdentity = false;
            List<string> keptSaves = uninstallMode ? SharedSaveFolders(target, false) : new List<string>();
            foreach (InstallFileState file in ordered)
            {
                index++;
                if (removeTargetFolderAfterSelfCleanup)
                {
                if (report && index % 40 == 0) Report(worker, Math.Min(96, index * 90 / state.Files.Count), InstallerText.T("Preparando la eliminación completa…"));
                    continue;
                }
                if (uninstallMode && removalFailed && RemovalOrder(file) > 0)
                {
                    keptIdentity = true;
                    continue;
                }
                if (preserveUserData && (file.IsUserData || IsMigrationDataPath(file.Path))) continue;
                // uninstalling removes what an earlier Revamped setup installed,
                // instead of putting that older version back from an update's backup
                // Keep retired local libraries outside the live folder on
                // uninstall. Only Restore puts them back beside the program.
                bool existedBefore = file.ExistedBefore && !(uninstallMode &&
                    (file.OwnedByRevamped || (file.RemovedByUpdate && file.ReplacedUntrackedFile)));
                string destination;
                try { destination = SafeCombine(target, file.Path); }
                catch { notes.Add(InstallerText.T("ruta ignorada: ") + file.Path); continue; }
                // a save a migration copied stays with the shared saves (see SharedSaveFolders)
                if (uninstallMode && keptSaves.Exists(save => IsPathWithinDirectory(destination, save))) continue;
                try
                {
                    // the copy a cut-short run was writing (WriteZipEntry,
                    // CopyFileAtomically): the setup's own, never the user's
                    string unfinishedCopy = destination + ".mo2setup.tmp";
                    try { if (File.Exists(unfinishedCopy)) DeleteFile(unfinishedCopy); }
                    catch (Exception leftoverError) { SetupDiagnostics.Error("Could not remove '" + unfinishedCopy + "'.", leftoverError); }
                    if (runningUninstallerInTarget && PathsEqual(runningExecutable, destination))
                        continue;
                    bool exists = File.Exists(destination);
                    if (Directory.Exists(destination))
                    {
                        notes.Add(file.Path + InstallerText.T(" (hay una carpeta en su lugar)"));
                        continue;
                    }
                    if (file.IsPortableMarker && preserveUserData && HasPortableUserData(target))
                    {
                        if (!exists) WriteBytes(destination, new byte[0]);
                        continue;
                    }
                    string currentHash = exists ? HashFile(destination) : null;
                    if (existedBefore && exists && !String.IsNullOrEmpty(file.OriginalSha256) && HashEquals(currentHash, file.OriginalSha256))
                        continue;
                    // Python's cache of a plugin, which Python writes again by itself,
                    // is never the user's change: it goes (or comes back) like an unchanged file
                    if (exists && !HashEquals(currentHash, file.InstalledSha256) && !IsPythonCache(file.Path))
                    {
                        // (a removal of the whole folder never gets here: see the loop's start)
                        bool programFile = changed != null && IsChangeableProgramFile(file);
                        if (!programFile || changed.CopyRoot == null)
                        {
                            notes.Add(file.Path + InstallerText.T(" (modificado; se conservó)"));
                            if (programFile) changed.Kept.Add(file.Path);
                            continue;
                        }
                        // the user asked for these too: a copy first, then as an unchanged file
                        string copy = SafeCombine(changed.CopyRoot, file.Path);
                        CreateFolder(Path.GetDirectoryName(copy));
                        CopyFile(destination, copy, true);
                        changed.Removed.Add(file.Path);
                    }
                    if (!exists && !existedBefore) continue;

                    if (existedBefore)
                    {
                        if (String.IsNullOrEmpty(state.BackupDirectory))
                        {
                            notes.Add(file.Path + InstallerText.T(" (sin copia)"));
                            continue;
                        }
                        string backup = SafeCombine(state.BackupDirectory, file.Path);
                        if (!BackupFileExists(backup))
                        {
                            notes.Add(file.Path + InstallerText.T(" (copia ausente)"));
                            continue;
                        }
                        // the copy lives in the user's AppData: what goes back
                        // is what the update saved, or nothing
                        if (!String.IsNullOrEmpty(file.OriginalSha256) && !HashEquals(InputHash(backup), file.OriginalSha256))
                        {
                            notes.Add(file.Path + InstallerText.T(" (la copia no coincide con el original)"));
                            continue;
                        }
                        if (PathsEqual(RunningUninstaller(), destination))
                        {
                            if (ScheduleRunningUninstaller(destination, backup, null, null))
                            {
                                deferredCleanup = true;
                                continue;
                            }
                            notes.Add(file.Path + InstallerText.T(" (Windows no pudo programar su sustitución)"));
                            continue;
                        }
                        CopyFileAtomically(backup, destination, file.OriginalSha256, replace: true, migration: false);
                    }
                    else
                    {
                        if (PathsEqual(RunningUninstaller(), destination))
                        {
                            if (ScheduleRunningUninstaller(destination, null, target, state.CreatedDirectory))
                            {
                                deferredCleanup = true;
                                continue;
                            }
                            notes.Add(file.Path + InstallerText.T(" (Windows no pudo programar su retirada)"));
                            continue;
                        }
                        DeleteFile(destination);
                        RemoveEmptyParents(Path.GetDirectoryName(destination), target);
                    }
                }
                catch (Exception fileError)
                {
                    SetupDiagnostics.Error("Could not restore or remove install file '" + file.Path + "'.", fileError);
                    notes.Add(file.Path + " (" + fileError.Message + ")");
                    removalFailed = true;
                }
                if (report && index % 40 == 0) Report(worker, Math.Min(96, index * 90 / state.Files.Count), InstallerText.T(uninstallMode ? "Quitando archivos del programa…" : "Restaurando archivos…"));
            }
            if (keptIdentity)
                notes.Add(InstallerText.T("se conservaron ModOrganizer.exe, unins000.exe y las marcas de la instalación para poder repetir la desinstalación"));
            if (scheduleRunningUninstaller && !removalFailed && !keptIdentity)
            {
                if (ScheduleRunningUninstaller(runningExecutable, restoreRunningUninstaller, target, state.CreatedDirectory))
                    deferredCleanup = true;
                else
                    notes.Add(UninstallerFileName + InstallerText.T(" (Windows no pudo programar su retirada)"));
            }

            foreach (string shortcut in state.ShortcutPaths ?? new List<string>())
            {
                try
                {
                    if (IsShortcutPlace(shortcut) && File.Exists(shortcut) && PathsEqual(GetShortcutTarget(shortcut), Path.Combine(target, "ModOrganizer.exe")))
                        DeleteFile(shortcut);
                }
                catch { notes.Add(InstallerText.T("acceso directo: ") + Path.GetFileName(shortcut)); }
            }
            if (report) Report(worker, 100, InstallerText.T(uninstallMode ? "Archivos del programa desinstalados." : "Restauración completada."));
            return notes;
        }

        // a .pyc in a __pycache__ folder of the installation (not in its data):
        // Python's cache, which it writes again whenever it wants
        internal static bool IsPythonCache(string relativePath)
        {
            if (String.IsNullOrEmpty(relativePath) || IsMigrationDataPath(relativePath)) return false;
            string path = relativePath.Replace('/', '\\');
            return path.EndsWith(".pyc", StringComparison.OrdinalIgnoreCase) &&
                String.Equals(Path.GetFileName(Path.GetDirectoryName(path)), "__pycache__", StringComparison.OrdinalIgnoreCase);
        }

        // a program file of the record an uninstall may remove although it
        // changed, when the user asks: never data, a marker or a settings file
        private static bool IsChangeableProgramFile(InstallFileState file)
        {
            return !file.IsUserData && !file.IsPortableMarker && !IsMigrationDataPath(file.Path) &&
                !String.Equals(Path.GetExtension(file.Path), ".ini", StringComparison.OrdinalIgnoreCase);
        }

        // what makes a folder a MO2 Revamped installation for IsRevampedInstallation
        // and for Windows' uninstall entry, in the order an uninstall removes it
        private static readonly string[] IdentityFiles = new string[]
        {
            "portable.txt", "eldenring-only.portable", "MO2-Revamped.ini", "MO2-Revamped.ico", "MO2-Revamped.install",
            UninstallerFileName, "ModOrganizer.exe"
        };

        private static int RemovalOrder(InstallFileState file)
        {
            string path = (file == null || file.Path == null) ? "" : file.Path.Replace('/', '\\');
            for (int i = 0; i < IdentityFiles.Length; i++)
                if (String.Equals(path, IdentityFiles[i], StringComparison.OrdinalIgnoreCase)) return i + 1;
            return file != null && file.IsPortableMarker ? 1 : 0;
        }

        // the identity files of a folder (see IdentityFiles), removed last and
        // only when nothing before them failed. Without markersToo only the
        // program's own (the portable markers stay with kept data).
        private static void RemoveIdentityFilesLast(string target, List<string> notes, bool earlierFailure, bool markersToo)
        {
            string runningExecutable = RunningUninstaller();
            foreach (string name in IdentityFiles)
            {
                if (!markersToo && !Mo2ProgramFiles.Contains(name)) continue;
                string path = Path.Combine(Path.GetFullPath(target), name);
                if (!File.Exists(path) || PathsEqual(path, runningExecutable)) continue;
                if (earlierFailure)
                {
                    notes.Add(InstallerText.T("se conservaron ModOrganizer.exe, unins000.exe y las marcas de la instalación para poder repetir la desinstalación"));
                    return;
                }
                try
                {
                    FileAttributes attributes = File.GetAttributes(path);
                    if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(path);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove '" + path + "'.", ex);
                    notes.Add(name + " (" + ex.Message + ")");
                    earlierFailure = true;
                }
            }
        }

        private static void RemoveEmptyParents(string directory, string stop)
        {
            string current = directory;
            string basePath = Path.GetFullPath(stop).TrimEnd(Path.DirectorySeparatorChar);
            while (!String.IsNullOrEmpty(current))
            {
                string full = Path.GetFullPath(current).TrimEnd(Path.DirectorySeparatorChar);
                if (String.Equals(full, basePath, StringComparison.OrdinalIgnoreCase)) return;
                if (!full.StartsWith(basePath + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) return;
                if (Directory.GetFileSystemEntries(full).Length != 0) return;
                DeleteDirectory(full);
                current = Path.GetDirectoryName(full);
            }
        }

        // a folder an uninstall left with its data, which a new installation
        // goes back into (the same test the installation itself makes)
        internal static bool HasKeptData(string target)
        {
            try
            {
                // something of MO2's own: its settings, its data folders as MO2
                // writes them, its portable marker, or this installer's record
                return !String.IsNullOrWhiteSpace(target) && Directory.Exists(target) &&
                    !File.Exists(Path.Combine(target, "ModOrganizer.exe")) &&
                    (HasPortableUserData(target) || File.Exists(Path.Combine(target, "portable.txt")) || LoadState(target) != null);
            }
            catch { return false; }
        }

        private static bool HasPortableUserData(string target)
        {
            string[] files = new string[] { "ModOrganizer.ini", "categories.dat", "nexuscatmap.dat" };
            foreach (string name in files)
                if (File.Exists(Path.Combine(target, name))) return true;
            // the Elden Ring / Nightreign plugins keep shared saves and save
            // backups here: they can be a save's only copy
            // with the instance folders a standard installation's uninstall
            // keeps (see InstanceDataDirectories): the same folder can be
            // installed to again
            // Folders with common names (profiles, mods, downloads,
            // overwrite, cache) count only when they hold what MO2 itself
            // writes in them: a user's profile has a "Downloads" folder too
            foreach (string name in InstanceDataDirectories)
            {
                string path = Path.Combine(target, name);
                if (!Directory.Exists(path) || Directory.GetFileSystemEntries(path).Length == 0) continue;
                if (!CommonDataNames.Contains(name, StringComparer.OrdinalIgnoreCase) || HoldsMo2Data(name, path)) return true;
            }
            return false;
        }

        private static readonly string[] CommonDataNames = new string[] { "profiles", "mods", "downloads", "overwrite", "cache" };

        // what MO2 writes in its folders: a profile's modlist.txt, a mod's
        // meta.ini, a download's .meta file. Overwrite and cache alone never
        // count: nothing in them says they are MO2's
        private static bool HoldsMo2Data(string name, string path)
        {
            try
            {
                if (String.Equals(name, "profiles", StringComparison.OrdinalIgnoreCase))
                    return Directory.GetDirectories(path).Any(profile => File.Exists(Path.Combine(profile, "modlist.txt")));
                if (String.Equals(name, "mods", StringComparison.OrdinalIgnoreCase))
                    return Directory.GetDirectories(path).Any(mod => File.Exists(Path.Combine(mod, "meta.ini")));
                if (String.Equals(name, "downloads", StringComparison.OrdinalIgnoreCase))
                    return Directory.EnumerateFiles(path, "*.meta").Any();
            }
            catch { }
            return false;
        }

        private static bool IsMigrationDataPath(string relativePath)
        {
            if (String.IsNullOrWhiteSpace(relativePath)) return false;
            string path = relativePath.Replace('/', '\\').TrimStart('\\');
            string[] roots = new string[] { "profiles\\", "mods\\", "downloads\\", "overwrite\\" };
            foreach (string root in roots)
                if (path.StartsWith(root, StringComparison.OrdinalIgnoreCase)) return true;
            return String.Equals(path, "ModOrganizer.ini", StringComparison.OrdinalIgnoreCase) ||
                String.Equals(path, "categories.dat", StringComparison.OrdinalIgnoreCase) ||
                String.Equals(path, "nexuscatmap.dat", StringComparison.OrdinalIgnoreCase);
        }

        [System.Runtime.InteropServices.DllImport("kernel32.dll", EntryPoint = "MoveFileEx", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool MoveFileExW(string existingName, string newName, int flags);

        // The normal UI runs from the private work copy. If Windows still
        // holds the original, report it as pending instead of scheduling a
        // path-based delete or replacement after this process has exited.
        private static bool ScheduleWithWindows(string destination, string backup, string emptyDirectory, string stopAt)
        {
            SetupDiagnostics.Info("File still in use. Retry from the standalone setup: " + destination);
            return false;
        }

        private static PayloadManifest ReadManifest(bool eldenRingOnly)
        {
            string resourceName = eldenRingOnly ? EldenRingPayloadManifestResource : PayloadManifestResource;
            using (Stream stream = PayloadResource(resourceName))
            {
            if (stream == null) throw new InvalidOperationException(InstallerText.T("Falta el manifiesto de archivos integrado en el instalador."));
                using (StreamReader reader = new StreamReader(stream, Encoding.UTF8))
                    return Json.Deserialize<PayloadManifest>(reader.ReadToEnd());
            }
        }

        private static void ValidateManifest(PayloadManifest manifest)
        {
            if (manifest == null || manifest.Files == null || manifest.Files.Count == 0)
                throw new InvalidOperationException(InstallerText.T("El paquete del instalador está vacío o dañado."));
            HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            long sum = 0;
            foreach (PayloadFile file in manifest.Files)
            {
                if (String.IsNullOrEmpty(file.Path) || !IsSafeRelativePath(file.Path) || !paths.Add(file.Path))
                throw new InvalidOperationException(InstallerText.T("El manifiesto contiene una ruta no válida o duplicada."));
                if (file.Length < 0 || String.IsNullOrEmpty(file.Sha256) || file.Sha256.Length != 64)
                throw new InvalidOperationException(InstallerText.T("El manifiesto contiene datos de archivo no válidos."));
                sum += file.Length;
            }
            if (sum != manifest.TotalBytes) throw new InvalidOperationException(InstallerText.T("El tamaño del manifiesto no coincide."));
        }

        // The isolated Elden Ring edition has a list of its own, but its ZIP
        // holds only the files the complete package lacks or has otherwise (its
        // uninstaller, see Build-Release.ps1); every other file it lists comes
        // from the complete package, checked against the edition's own list.
        private static PayloadBundle ValidatePayload(PayloadManifest manifest, BackgroundWorker worker, bool eldenRingOnly)
        {
            PayloadBundle bundle = new PayloadBundle();
            try
            {
                Dictionary<string, ZipArchiveEntry> own = bundle.Open(eldenRingOnly ? EldenRingPayloadZipResource : PayloadZipResource);
                Dictionary<string, ZipArchiveEntry> shared = null;
                HashSet<string> listed = new HashSet<string>(manifest.Files.Select(file => file.Path), StringComparer.OrdinalIgnoreCase);
                if (eldenRingOnly ? own.Keys.Any(path => !listed.Contains(path)) : own.Count != manifest.Files.Count)
                    throw new InvalidOperationException(InstallerText.T("El manifiesto y el contenido del paquete no coinciden."));
                Dictionary<string, ZipArchiveEntry> entries = bundle.Entries;
                int index = 0;
                foreach (PayloadFile file in manifest.Files)
                {
                    ZipArchiveEntry entry;
                    if (!own.TryGetValue(file.Path, out entry) && eldenRingOnly)
                    {
                        if (shared == null) shared = bundle.Open(PayloadZipResource);
                        shared.TryGetValue(file.Path, out entry);
                    }
                    if (entry == null || entry.Length != file.Length)
                        throw new InvalidOperationException(InstallerText.T("Falta un archivo del paquete: ") + file.Path);
                    entries[file.Path] = entry;
                    using (Stream item = entry.Open())
                    using (SHA256 sha = SHA256.Create())
                    {
                        string hash = BytesToHex(sha.ComputeHash(item));
                        if (!HashEquals(hash, file.Sha256))
                            throw new InvalidOperationException(InstallerText.T("La verificación de integridad falló: ") + file.Path);
                    }
                    index++;
                    if (index % 150 == 0)
                        Report(worker, 2 + (int)(7.0 * index / manifest.Files.Count),
                            String.Format(InstallerText.T("Verificando paquete ({0} / {1})…"), index, manifest.Files.Count));
                }
                return bundle;
            }
            catch
            {
                bundle.Dispose();
                throw;
            }
        }

        // Wine and Proton: the payload's vcruntime-wine\ DLLs (Microsoft's Visual
        // C++ runtime, 64-bit) are also installed beside ModOrganizer.exe and
        // in dlls\ (beside QtWebEngineProcess.exe), where Wine loads them
        // instead of its own versions, which lack functions MO2 uses: a prefix
        // without Microsoft's runtime then still runs MO2. As payload files of
        // this installation they are backed up, restored, updated and
        // uninstalled like the others. A DLL of that name the user put there
        // is left alone. On Windows the folder stays inert and MO2 uses the
        // installed runtime, which may be newer. The folder also holds our own
        // icuuc.dll (source\revamped\wine): Qt 6.12 needs Windows' ICU, which
        // Wine lacks, and that copy goes beside MO2 the same way
        private const string WineRuntimeFolder = "vcruntime-wine\\";

        // the root and dlls\ paths the vcruntime-wine\ files go to under Wine
        private static List<KeyValuePair<string, PayloadFile>> WineRuntimeCopies(PayloadManifest manifest)
        {
            List<KeyValuePair<string, PayloadFile>> copies = new List<KeyValuePair<string, PayloadFile>>();
            if (manifest == null || manifest.Files == null) return copies;
            foreach (PayloadFile file in manifest.Files)
            {
                if (String.IsNullOrEmpty(file.Path) || !file.Path.StartsWith(WineRuntimeFolder, StringComparison.OrdinalIgnoreCase)) continue;
                string name = file.Path.Substring(WineRuntimeFolder.Length);
                if (name.Length == 0 || name.IndexOf('\\') >= 0 || !name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase)) continue;
                copies.Add(new KeyValuePair<string, PayloadFile>(name, file));
                copies.Add(new KeyValuePair<string, PayloadFile>("dlls\\" + name, file));
            }
            return copies;
        }

        private static void AddWineRuntimeCopies(PayloadManifest manifest, PayloadBundle payload, string target,
            Dictionary<string, InstallFileState> earlierFiles)
        {
            HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (PayloadFile file in manifest.Files) paths.Add(file.Path);
            List<PayloadFile> added = new List<PayloadFile>();
            List<string> kept = new List<string>();
            foreach (KeyValuePair<string, PayloadFile> copy in WineRuntimeCopies(manifest))
            {
                if (paths.Contains(copy.Key)) continue;
                // only a file this setup installed before is replaced: the
                // update logic would otherwise lose the user's own copy once
                // its backup is pruned
                InstallFileState earlier;
                if (File.Exists(SafeCombine(target, copy.Key)) &&
                    !(earlierFiles.TryGetValue(copy.Key, out earlier) &&
                      (!earlier.ExistedBefore || earlier.OwnedByRevamped) && !earlier.IsUserData))
                {
                    kept.Add(copy.Key);
                    continue;
                }
                added.Add(new PayloadFile { Path = copy.Key, Length = copy.Value.Length, Sha256 = copy.Value.Sha256 });
                payload.Entries[copy.Key] = payload.Entries[copy.Value.Path];
                paths.Add(copy.Key);
            }
            foreach (PayloadFile file in added)
            {
                manifest.Files.Add(file);
                manifest.TotalBytes += file.Length;
            }
            SetupDiagnostics.Info("Under Wine: Microsoft's Visual C++ runtime goes beside ModOrganizer.exe and in dlls\\ (" +
                added.Count + " files)" + (kept.Count == 0 ? "." : "; kept the user's own " + String.Join(", ", kept.ToArray()) + "."));
        }

        private static void WriteZipEntry(ZipArchiveEntry entry, string destination, string expectedHash)
        {
            CreateFolder(Path.GetDirectoryName(destination));
            string temp = destination + ".mo2setup.tmp";
            if (File.Exists(temp)) DeleteFile(temp);
            using (Stream source = entry.Open())
            using (FileStream output = CreateFileStream(temp, true))
            {
                source.CopyTo(output);
                // what makes the folder an installation is on the disk before it takes its place
                if (IdentityFiles.Contains(Path.GetFileName(destination), StringComparer.OrdinalIgnoreCase)) output.Flush(true);
            }
            // Verify before the atomic replacement so the old DLL stays
            // untouched even if the temporary copy was damaged on disk.
            if (expectedHash != null && !HashEquals(HashFile(temp), expectedHash))
            {
                DeleteFile(temp);
                throw new InvalidDataException(InstallerText.T("La verificación de integridad falló: ") + Path.GetFileName(destination));
            }
            ReplaceFile(temp, destination);
        }

        // SafeFiles may have written a valid backup beyond MAX_PATH even
        // when Windows long paths are disabled and File.Exists returns false.
        internal static bool BackupFileExists(string path)
        {
            if (path.Length < 260 || !SafeFiles.Active) return File.Exists(path);
            try { using (FileStream input = OpenSource(path, false)) return true; }
            catch (FileNotFoundException) { return false; }
            catch (DirectoryNotFoundException) { return false; }
        }

        private static string InputHash(string path, bool migration = false)
        {
            using (FileStream input = OpenSource(path, migration))
            using (SHA256 hash = SHA256.Create()) return BytesToHex(hash.ComputeHash(input));
        }

        // A copy to a new name can be a migration or a recovered edit. Only
        // migration reads a user-selected source with the signed-in user's token.
        private static void CopyFileAtomically(string source, string destination, string expected,
                                               bool replace, bool migration)
        {
            CreateFolder(Path.GetDirectoryName(destination));
            string temp = destination + "." + Guid.NewGuid().ToString("N") + ".tmp";
            using (FileStream input = OpenSource(source, migration))
            using (SHA256 hash = SHA256.Create())
            {
                if (String.IsNullOrEmpty(expected) || !HashEquals(BytesToHex(hash.ComputeHash(input)), expected))
                    throw new InvalidDataException("Source changed during installation.");
                input.Position = 0;
                using (FileStream output = CreateFileStream(temp, true))
                {
                    try
                    {
                        input.CopyTo(output);
                        if (SafeFiles.Active) { SafeFiles.Publish(output, destination, replace); return; }
                    }
                    catch
                    {
                        if (SafeFiles.Active) SafeFiles.Discard(output, temp);
                        throw;
                    }
                }
                if (replace) ReplaceFile(temp, destination);
                else MoveFile(temp, destination);
            }
        }

        private static void WriteBytesAtomically(byte[] bytes, string destination)
        {
            CreateFolder(Path.GetDirectoryName(destination));
            string temp = destination + ".mo2setup.tmp";
            if (File.Exists(temp)) DeleteFile(temp);
            WriteBytes(temp, bytes);
            ReplaceFile(temp, destination);
        }

        // for a file Windows won't swap (a file system without that, a copy a
        // program holds): a rename over it, which replaces it or leaves it as it
        // was. Deleting it first lost it when the rename then failed
        private static void MoveOver(string source, string destination)
        {
            Changing("delete", source);
            Changing("write", destination);
            if (SafeFiles.Active) { SafeFiles.Rename(source, destination, true); return; }
            if (!MoveFileExW(source, destination, 0x1)) // MOVEFILE_REPLACE_EXISTING
                throw new IOException(new Win32Exception().Message + " (" + destination + ")");
        } // cov-exclude: no case found where Windows refuses the swap and then allows the rename over the file

        private static void ReplaceFile(string temp, string destination)
        {
            if (File.Exists(destination))
            {
                try { SwapFile(temp, destination, null, true); }
                catch { MoveOver(temp, destination); }
            }
            else MoveFile(temp, destination);
        }

        // the Elden Ring / Nightreign saves an instance keeps beside its
        // profiles: the saves shared by its profiles, their backups and the
        // backups of the Steam route ("Profiles and saves" takes them along),
        // as (source folder, name in the new installation). The shared saves
        // are found as the game plugins find them (instance_shared_directory):
        // in the instance's base folder, or beside a customised profiles folder
        // where earlier builds kept them, when only that one holds anything
        private static List<KeyValuePair<string, string>> InstanceSaveFolders(string dataRoot)
        {
            string baseDirectory = ResolveBaseDirectory(dataRoot);
            string profilesParent = Path.GetDirectoryName(
                ResolveConfiguredDirectory(dataRoot, "profiles_directory", "profiles").TrimEnd(Path.DirectorySeparatorChar));
            return SaveFoldersFor(baseDirectory, profilesParent);
        }

        private static List<KeyValuePair<string, string>> SaveFoldersFor(string baseDirectory, string profilesParent)
        {
            List<KeyValuePair<string, string>> folders = new List<KeyValuePair<string, string>>();
            foreach (string game in new string[] { "Elden Ring", "Nightreign" })
            {
                string name = game + " Shared Saves";
                string shared = Path.Combine(baseDirectory, name);
                if (!String.IsNullOrEmpty(profilesParent))
                {
                    string legacy = Path.Combine(profilesParent, name);
                    if (!PathsEqual(shared, legacy) && !HasEntries(shared) && HasEntries(legacy)) shared = legacy;
                }
                folders.Add(new KeyValuePair<string, string>(shared, name));
                folders.Add(new KeyValuePair<string, string>(shared + " Backups", name + " Backups"));
                folders.Add(new KeyValuePair<string, string>(Path.Combine(baseDirectory, game + " Global Save Backups"), game + " Global Save Backups"));
            }
            return folders;
        }

        private static bool HasEntries(string directory)
        {
            try { return Directory.Exists(directory) && Directory.EnumerateFileSystemEntries(directory).Any(); }
            catch { return false; }
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct DeniedGroup { public IntPtr Sid; public uint Attributes; }

        [DllImport("advapi32.dll", SetLastError = true)]
        private static extern bool CreateRestrictedToken(IntPtr token, uint flags, uint disabledCount,
            ref DeniedGroup disabled, uint privilegeCount, IntPtr privileges, uint restrictedCount,
            IntPtr restricted, out IntPtr filtered);

        [DllImport("kernel32.dll")]
        private static extern bool CloseHandle(IntPtr handle);

        // The account whose credentials UAC accepted may own unrelated files.
        // Removing administrator privileges does not change that account's SID.
        // Never substitute the setup's identity for an unknown session owner.
        [ThreadStatic]
        private static SecurityIdentifier migrationAccount;

        private static UnauthorizedAccessException MigrationAccountError()
        {
            return new UnauthorizedAccessException(InstallerText.Language == "es"
                ? "No se pudo confirmar que el instalador se esté ejecutando con la cuenta de la sesión de Windows. Para migrar los datos, vuelve a abrir el instalador con esa misma cuenta."
                : "Setup could not verify that it is running as the signed-in Windows user. To migrate your data, reopen setup with that same account.");
        }

        private static bool SameMigrationUser(SecurityIdentifier session, SecurityIdentifier token)
        {
            return session != null && session.Equals(token);
        }

        private static SecurityIdentifier MigrationSessionAccount()
        {
            SecurityIdentifier user = SessionAccount(true);
            if (user == null) throw MigrationAccountError();
            return user;
        }

        // A configured mods directory may legitimately live outside the instance.
        // Discover and open its files only with the user's filtered Windows token.
        private static IDisposable MigrationIdentity()
        {
            if (WineHost.NativeWine) return null;
            using (WindowsIdentity current = WindowsIdentity.GetCurrent())
            {
                // Preview and single-file reads outside Execute need the same check.
                SecurityIdentifier session = migrationAccount ?? MigrationSessionAccount();
                if (!SameMigrationUser(session, current.User)) throw MigrationAccountError();
                if (!new WindowsPrincipal(current).IsInRole(WindowsBuiltInRole.Administrator)) return null;
                IntPtr linked;
                SecurityIdentifier admins = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                byte[] bytes = new byte[admins.BinaryLength];
                admins.GetBinaryForm(bytes, 0);
                GCHandle pin = GCHandle.Alloc(bytes, GCHandleType.Pinned);
                try
                {
                    DeniedGroup denied = new DeniedGroup { Sid = pin.AddrOfPinnedObject() };
                    // DISABLE_MAX_PRIVILEGE | LUA_TOKEN. A linked UAC token can be
                    // identification-only and cannot safely be used for file I/O.
                    if (!CreateRestrictedToken(current.Token, 5, 1, ref denied, 0, IntPtr.Zero,
                                               0, IntPtr.Zero, out linked))
                        throw new Win32Exception(Marshal.GetLastWin32Error());
                }
                finally { pin.Free(); }
                try
                {
                    using (WindowsIdentity identity = new WindowsIdentity(linked))
                    {
                        if (!SameMigrationUser(session, identity.User) ||
                            new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator))
                            throw new UnauthorizedAccessException("Expected a limited user token.");
                        return identity.Impersonate();
                    }
                }
                finally { CloseHandle(linked); }
            }
        }

        private static FileStream OpenSource(string path, bool migration)
        {
            using (migration ? MigrationIdentity() : null) return SafeFiles.OpenInput(path);
        }

        // The preview and execution use the same path rules. Read the INI
        // once per plan, as the signed-in user. Only paths in the selected
        // data folder or individually approved by the window may be copied.
        private sealed class MigrationFiles : List<CopyEntry>
        {
            public string Root;
            public string[] Settings;
            public string LaunchSettingsRoot;
            public string ModsInPlace;
            public string DownloadsInPlace;
            public string SkippedModsLink;
            public string SkippedDownloadsLink;
            public readonly List<KeyValuePair<string, string>> Trees = new List<KeyValuePair<string, string>>();
            public readonly HashSet<string> External = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            public void Include(string path, bool link)
            {
                if (WineHost.NativeWine) return;
                // A linked mods/downloads folder is only referenced in the
                // copied settings, never enumerated through its link.
                SafeFiles.CheckPath(link ? Path.GetDirectoryName(path) : path);
                if (link || (!PathsEqual(path, Root) && !IsPathWithinDirectory(path, Root)))
                    External.Add(path);
            }

            public void Tree(string path, string name)
            {
                if (!Directory.Exists(path) || IsLinkedFolder(path)) return;
                Include(path, false);
                Trees.Add(new KeyValuePair<string, string>(path, name));
            }

            public string SelectFolder(string path, string name, bool copy, out string skippedLink)
            {
                skippedLink = null;
                if (!Directory.Exists(path)) return null;
                bool link = IsLinkedFolder(path);
                if (copy && !link) Tree(path, name);
                else if (Settings != null)
                {
                    Include(path, link);
                    return path;
                }
                else if (link && copy) skippedLink = path;
                return null;
            }
        }

        private static InvalidOperationException InvalidMigrationPath(string path)
        {
            return new InvalidOperationException(String.Format(
                InstallerText.T("Elige una carpeta local válida para migrar los datos: {0}"), path));
        }

        // Resolve relative settings against the instance only. Never let a
        // drive's current directory, the process cwd or a device supply a root.
        private static string CanonicalMigrationPath(string path, string baseDirectory)
        {
            if (String.IsNullOrWhiteSpace(path)) throw InvalidMigrationPath(path);
            path = path.Replace('/', '\\');
            bool local = path.Length >= 3 && path[1] == ':' && path[2] == '\\' &&
                ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'));
            if (path.StartsWith("\\", StringComparison.Ordinal) || path.IndexOf(':', local ? 2 : 0) >= 0 ||
                (!local && String.IsNullOrEmpty(baseDirectory))) throw InvalidMigrationPath(path);
            string full = NormalizeCleanupDirectory(local ? path : Path.Combine(baseDirectory, path));
            if (IsDriveRoot(full)) throw InvalidMigrationPath(path);
            return full;
        }

        private static string MigrationFolder(string[] lines, string key, string fallback, string baseDirectory)
        {
            string value = SettingFromLines(lines, key);
            if (String.IsNullOrEmpty(value)) value = fallback;
            if (WineHost.NativeWine) return ResolveIniPath(value, baseDirectory, baseDirectory);
            string path = Environment.ExpandEnvironmentVariables(value.Trim().Trim('"').Replace("%BASE_DIR%", baseDirectory));
            string full = CanonicalMigrationPath(path, baseDirectory);
            if (NetworkDrive(Path.GetPathRoot(full))) throw InvalidMigrationPath(full);
            return full;
        }

        private static MigrationFiles SelectedSources(SetupRequest request)
        {
            MigrationFiles plan = new MigrationFiles();
            string root = plan.Root = WineHost.NativeWine ? Path.GetFullPath(request.SourceDataDirectory)
                : CanonicalMigrationPath(request.SourceDataDirectory, null);
            if (!WineHost.NativeWine && NetworkDrive(Path.GetPathRoot(root))) throw InvalidMigrationPath(root);
            SafeFiles.CheckPath(root);
            if (!request.CopySettings && !request.CopyProfiles && !request.CopyMods &&
                !request.CopyDownloads && !request.CopyOverwrite) return plan;
            string ini = Path.Combine(root, "ModOrganizer.ini");
            bool hasIni = File.Exists(ini);
            string[] lines = hasIni ? ReadIniLines(ini) : new string[0];
            string baseDirectory = MigrationFolder(lines, "base_directory", root, root);
            if (request.CopySettings)
            {
                if (hasIni) plan.Settings = lines;
                if (File.Exists(Path.Combine(baseDirectory, "eldenring_mo2_launch_methods.json")))
                {
                    plan.Include(baseDirectory, false);
                    plan.LaunchSettingsRoot = baseDirectory;
                }
            }
            if (request.CopyProfiles)
            {
                string profiles = MigrationFolder(lines, "profiles_directory", "profiles", baseDirectory);
                plan.Tree(profiles, "profiles");
                foreach (KeyValuePair<string, string> pair in SaveFoldersFor(baseDirectory, Path.GetDirectoryName(profiles)))
                    plan.Tree(pair.Key, pair.Value);
            }
            if (request.CopyMods || plan.Settings != null)
                plan.ModsInPlace = plan.SelectFolder(MigrationFolder(lines, "mod_directory", "mods", baseDirectory),
                    "mods", request.CopyMods, out plan.SkippedModsLink);
            if (request.CopyDownloads || plan.Settings != null)
                plan.DownloadsInPlace = plan.SelectFolder(MigrationFolder(lines, "download_directory", "downloads", baseDirectory),
                    "downloads", request.CopyDownloads, out plan.SkippedDownloadsLink);
            if (request.CopyOverwrite)
                plan.Tree(MigrationFolder(lines, "overwrite_directory", "overwrite", baseDirectory), "overwrite");
            return plan;
        }

        internal static string[] ExternalMigrationRoots(SetupRequest request)
        {
            using (MigrationIdentity()) return SelectedSources(request).External.ToArray();
        }

        private static void RequireMigrationApproval(SetupRequest request, IEnumerable<string> roots)
        {
            foreach (string path in roots)
            {
                string target = request.TargetDirectory;
                if (!String.IsNullOrEmpty(target) && (PathsEqual(path, target) ||
                    IsPathWithinDirectory(path, target) || IsPathWithinDirectory(target, path)))
                    throw InvalidMigrationPath(path);
                if (request.ApprovedMigrationRoots == null ||
                    !request.ApprovedMigrationRoots.Contains(path, StringComparer.OrdinalIgnoreCase))
                    throw new UnauthorizedAccessException(String.Format(
                        InstallerText.T("Revisa las carpetas de origen y confirma esta ubicación antes de migrar los datos: {0}"), path));
            }
        }

        private static MigrationFiles EnumerateMigrationFiles(SetupRequest request)
        {
            using (MigrationIdentity())
            {
                MigrationFiles plan = SelectedSources(request);
                RequireMigrationApproval(request, plan.External);
                foreach (KeyValuePair<string, string> tree in plan.Trees)
                    AddSelectedTree(plan, tree.Key, tree.Value);
                if (plan.Settings != null)
                    plan.Add(new CopyEntry { Data = PortableIniFromLines(plan.Settings, plan.ModsInPlace, plan.DownloadsInPlace), RelativePath = "ModOrganizer.ini" });
                if (plan.LaunchSettingsRoot != null)
                    AddSelectedFile(plan, plan.LaunchSettingsRoot, "eldenring_mo2_launch_methods.json");
                if (request.CopyCategories)
                {
                    AddSelectedFile(plan, plan.Root, "categories.dat");
                    AddSelectedFile(plan, plan.Root, "nexuscatmap.dat");
                }
                return plan;
            }
        }

        public static bool HasSelectedMigrationData(SetupRequest request)
        {
            string[] roots;
            try { return PreviewMigration(request, out roots); }
            catch { return false; }
        }

        internal static bool PreviewMigration(SetupRequest request, out string[] externalRoots)
        {
            using (MigrationIdentity())
            {
                MigrationFiles plan = SelectedSources(request);
                externalRoots = plan.External.OrderBy(path => path, StringComparer.OrdinalIgnoreCase).ToArray();
                // Stop at the first file. External roots need confirmation
                // before enumerating their contents for the copy.
                return plan.Settings != null || plan.LaunchSettingsRoot != null ||
                    plan.SkippedModsLink != null || plan.SkippedDownloadsLink != null ||
                    plan.Trees.Any(tree => plan.External.Contains(tree.Key) || TreeHasFile(tree.Key)) ||
                    (request.CopyCategories && (File.Exists(Path.Combine(plan.Root, "categories.dat")) ||
                     File.Exists(Path.Combine(plan.Root, "nexuscatmap.dat"))));
            }
        }

        // the same files AddSelectedTree would copy: any one of them is enough
        private static bool TreeHasFile(string start)
        {
            if (!Directory.Exists(start)) return false;
            Stack<string> pending = new Stack<string>();
            pending.Push(start);
            while (pending.Count > 0)
            {
                DirectoryInfo di = new DirectoryInfo(pending.Pop());
                if ((di.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                foreach (FileInfo file in di.EnumerateFiles())
                    if ((file.Attributes & FileAttributes.ReparsePoint) == 0) return true;
                foreach (DirectoryInfo child in di.EnumerateDirectories())
                    if ((child.Attributes & FileAttributes.ReparsePoint) == 0) pending.Push(child.FullName);
            }
            return false;
        }

        private static void AddSelectedFile(List<CopyEntry> result, string root, string name)
        {
            string full = Path.Combine(root, name);
            if (File.Exists(full)) result.Add(new CopyEntry { SourcePath = full, RelativePath = name });
        }

        private static string ReadInputText(string path)
        {
            using (FileStream file = SafeFiles.OpenInput(path))
            using (StreamReader reader = new StreamReader(file, Encoding.UTF8, true)) return reader.ReadToEnd();
        }

        private static string[] ReadIniLines(string path)
        {
            using (FileStream file = SafeFiles.OpenInput(path))
            using (StreamReader reader = new StreamReader(file, Encoding.UTF8, true))
            {
                List<string> lines = new List<string>();
                string line;
                while ((line = reader.ReadLine()) != null) lines.Add(line);
                return lines.ToArray();
            }
        }

        private static string ResolveConfiguredDirectory(string dataRoot, string key, string defaultName)
        {
            string iniPath = Path.Combine(dataRoot, "ModOrganizer.ini");
            string baseDirectory = ResolveBaseDirectory(dataRoot);
            string configured = ReadIniSetting(iniPath, key);
            if (String.IsNullOrEmpty(configured)) configured = "%BASE_DIR%/" + defaultName;
            return ResolveIniPath(configured, baseDirectory, dataRoot);
        }

        // the instance's base_directory (MO2's basePath()), the data folder when unset
        private static string ResolveBaseDirectory(string dataRoot)
        {
            string iniBase = ReadIniSetting(Path.Combine(dataRoot, "ModOrganizer.ini"), "base_directory");
            return String.IsNullOrEmpty(iniBase) ? dataRoot : ResolveIniPath(iniBase, dataRoot, dataRoot);
        }

        private static string ResolveIniPath(string value, string baseDirectory, string fallbackRoot)
        {
            string path = value.Trim().Trim('"').Replace("%BASE_DIR%", baseDirectory);
            path = Environment.ExpandEnvironmentVariables(path);
            path = path.Replace('/', Path.DirectorySeparatorChar).Replace('\\', Path.DirectorySeparatorChar);
            if (!Path.IsPathRooted(path)) path = Path.Combine(baseDirectory, path);
            if (!Path.IsPathRooted(path)) path = Path.Combine(fallbackRoot, path);
            return Path.GetFullPath(path);
        }

        // a folder that is a link (junction or symbolic link) to another place
        internal static bool IsLinkedFolder(string path)
        {
            try { return Directory.Exists(path) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
            catch { return false; } // cov-exclude: the folder gone between the two calls
        }

        // a path as Qt's QSettings writes it in an INI file: forward slashes,
        // in quotes when a comma or semicolon would split or cut it
        internal static string QtIniPath(string path)
        {
            string value = Path.GetFullPath(path);
            if (!PathsEqual(value, Path.GetPathRoot(value))) value = value.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            value = value.Replace('\\', '/');
            return value.IndexOfAny(new char[] { ',', ';', '=' }) >= 0 || value.Trim() != value ? "\"" + value + "\"" : value;
        }

        // modsInPlace, downloadsInPlace: the folders the mods and downloads stay
        // in (see MigrationFiles.SelectFolder), or null for the copy's own
        private static byte[] MakePortableIni(string iniPath, string modsInPlace, string downloadsInPlace)
        {
            return PortableIniFromLines(ReadIniLines(iniPath), modsInPlace, downloadsInPlace);
        }

        private static byte[] PortableIniFromLines(IList<string> lines, string modsInPlace, string downloadsInPlace)
        {
            List<string> output = new List<string>();
            HashSet<string> normalizedKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "base_directory", "profiles_directory", "mod_directory", "download_directory",
                "overwrite_directory", "cache_directory"
            };
            bool inSettings = false;
            bool settingsFound = false;
            bool inserted = false;
            for (int i = 0; i < lines.Count; i++)
            {
                string line = lines[i];
                string trimmed = line.Trim();
                if (trimmed.StartsWith("[", StringComparison.Ordinal) && trimmed.EndsWith("]", StringComparison.Ordinal))
                {
                    if (inSettings && !inserted)
                    {
                        AddPortablePathSettings(output, modsInPlace, downloadsInPlace);
                        inserted = true;
                    }
                    inSettings = String.Equals(trimmed, "[Settings]", StringComparison.OrdinalIgnoreCase);
                    if (inSettings) settingsFound = true;
                    output.Add(line);
                    continue;
                }
                if (inSettings)
                {
                    int equals = line.IndexOf('=');
                    if (equals > 0 && normalizedKeys.Contains(line.Substring(0, equals).Trim()))
                        continue;
                }
                output.Add(line);
            }
            if (inSettings && !inserted) AddPortablePathSettings(output, modsInPlace, downloadsInPlace);
            if (!settingsFound)
            {
                output.Add("[Settings]");
                AddPortablePathSettings(output, modsInPlace, downloadsInPlace);
            }
            string text = String.Join(Environment.NewLine, output.ToArray()) + Environment.NewLine;
            return new UTF8Encoding(false).GetBytes(text);
        }

        private static void AddPortablePathSettings(List<string> lines, string modsInPlace, string downloadsInPlace)
        {
            lines.Add("profiles_directory=%BASE_DIR%/profiles");
            lines.Add("mod_directory=" + (modsInPlace == null ? "%BASE_DIR%/mods" : QtIniPath(modsInPlace)));
            lines.Add("download_directory=" + (downloadsInPlace == null ? "%BASE_DIR%/downloads" : QtIniPath(downloadsInPlace)));
            lines.Add("overwrite_directory=%BASE_DIR%/overwrite");
            lines.Add("cache_directory=%BASE_DIR%/cache");
        }

        private static string ReadIniSetting(string iniPath, string key)
        {
            if (!File.Exists(iniPath)) return null;
            return SettingFromLines(ReadIniLines(iniPath), key);
        }

        private static string SettingFromLines(IEnumerable<string> lines, string key)
        {
            bool inSettings = false;
            foreach (string line in lines)
            {
                string trimmed = line.Trim();
                if (trimmed.StartsWith("[", StringComparison.Ordinal) && trimmed.EndsWith("]", StringComparison.Ordinal))
                {
                    inSettings = String.Equals(trimmed, "[Settings]", StringComparison.OrdinalIgnoreCase);
                    continue;
                }
                if (!inSettings || trimmed.Length == 0 || trimmed.StartsWith(";", StringComparison.Ordinal) || trimmed.StartsWith("#", StringComparison.Ordinal))
                    continue;
                int equals = line.IndexOf('=');
                if (equals <= 0 || !String.Equals(line.Substring(0, equals).Trim(), key, StringComparison.OrdinalIgnoreCase))
                    continue;
                // as QSettings reads it: quotes, \\, \" and \xHHHH (a path with ñ).
                // A path written by hand with single backslashes (C:\Mods) is
                // no escape QSettings would write: it stays as it is, and the
                // folder it names is the one protected
                string raw = line.Substring(equals + 1);
                return QtEscapedValue(raw) ? DecodeQtIniValue(raw) : UnquotedIniValue(raw);
            }
            return null;
        }

        private static void AddSelectedTree(List<CopyEntry> result, string sourceDirectory, string destinationName)
        {
            string start = sourceDirectory;
            if (!Directory.Exists(start)) return;
            Stack<string> pending = new Stack<string>();
            pending.Push(start);
            while (pending.Count > 0)
            {
                string directory = pending.Pop();
                DirectoryInfo di = new DirectoryInfo(directory);
                if ((di.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                foreach (FileInfo file in di.GetFiles())
                {
                    if ((file.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                    // a configured path may end in a separator ("D:\Mods\")
                    string relative = destinationName + Path.DirectorySeparatorChar +
                        file.FullName.Substring(start.Length).TrimStart(Path.DirectorySeparatorChar);
                    result.Add(new CopyEntry { SourcePath = file.FullName, RelativePath = relative });
                }
                foreach (DirectoryInfo child in di.GetDirectories())
                {
                    if ((child.Attributes & FileAttributes.ReparsePoint) == 0) pending.Push(child.FullName);
                }
            }
        }

        private static void CheckSpace(string target, long payloadBytes, long backupBytes)
        {
            string root = Path.GetPathRoot(Path.GetFullPath(target));
            // an update's backup goes to AppData, usually on another drive
            string backupDrive = backupBytes > 0 ? Path.GetPathRoot(Path.GetFullPath(BackupRoot(target))) : root;
            bool sameDrive = String.Equals(root, backupDrive, StringComparison.OrdinalIgnoreCase);
            RequireSpace(root, payloadBytes + (sameDrive ? backupBytes : 0));
            if (!sameDrive) RequireSpace(backupDrive, backupBytes);
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool GetDiskFreeSpaceEx(string directoryName, out ulong freeBytesAvailable,
            out ulong totalNumberOfBytes, out ulong totalNumberOfFreeBytes);

        private static void RequireSpace(string root, long required)
        {
            // DriveInfo rejects network shares (\\server\share); Windows answers for both
            ulong available, total, totalFree;
            string directory = root.EndsWith("\\", StringComparison.Ordinal) ? root : root + "\\";
            if (!GetDiskFreeSpaceEx(directory, out available, out total, out totalFree))
            {
                SetupDiagnostics.Error("Could not read the free space of '" + root + "'; the check was skipped.",
                    new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error()));
                return;
            }
            long free = available > (ulong)Int64.MaxValue ? Int64.MaxValue : (long)available;
            if (free < required)
                throw new InvalidOperationException(String.Format(
                    InstallerText.T("No hay espacio libre suficiente. Se necesitan aproximadamente {0} y hay {1} disponibles."),
                    FormatBytes(required), FormatBytes(free)) + " (" + root + ")");
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct RmUniqueProcess
        {
            public int dwProcessId;
            public System.Runtime.InteropServices.ComTypes.FILETIME ProcessStartTime;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct RmProcessInfo
        {
            public RmUniqueProcess Process;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string strAppName;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string strServiceShortName;
            public int ApplicationType;
            public uint AppStatus;
            public uint TSSessionId;
            [MarshalAs(UnmanagedType.Bool)] public bool bRestartable;
        }

        [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
        private static extern int RmStartSession(out uint pSessionHandle, int dwSessionFlags, StringBuilder strSessionKey);
        [DllImport("rstrtmgr.dll")]
        private static extern int RmEndSession(uint pSessionHandle);
        [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
        private static extern int RmRegisterResources(uint pSessionHandle, uint nFiles, string[] rgsFilenames,
            uint nApplications, IntPtr rgApplications, uint nServices, string[] rgsServiceNames);
        [DllImport("rstrtmgr.dll")]
        private static extern int RmGetList(uint dwSessionHandle, out uint pnProcInfoNeeded, ref uint pnProcInfo,
            [In, Out] RmProcessInfo[] rgAffectedApps, ref uint lpdwRebootReasons);

        // RM_APP_TYPE's value for a Windows service
        private const int RmServiceType = 3;
        // whether every holder the last listing named is a Windows service
        private static bool onlyServicesHold;

        // The programs Windows reports as holding the installation's program
        // files (an Explorer preview, a game started from MO2, another tool),
        // so setup can name them instead of failing half-way.
        private static List<string> ProgramsUsingInstallation(string target)
        {
            onlyServicesHold = true;
            List<string> names = new List<string>();
            List<string> files = new List<string>();
            try
            {
                foreach (string file in Directory.GetFiles(target, "*.*", SearchOption.TopDirectoryOnly))
                {
                    string extension = Path.GetExtension(file);
                    if (String.Equals(extension, ".exe", StringComparison.OrdinalIgnoreCase) ||
                        String.Equals(extension, ".dll", StringComparison.OrdinalIgnoreCase)) files.Add(file);
                }
                // the program folders too (plugins, Python modules, Qt
                // platforms...): a file held there also stops the update half-way
                foreach (string directoryName in Mo2ProgramDirectories)
                {
                    Stack<string> pending = new Stack<string>();
                    pending.Push(Path.Combine(target, directoryName));
                    while (pending.Count > 0)
                    {
                        try
                        {
                            DirectoryInfo directory = new DirectoryInfo(pending.Pop());
                            if (!directory.Exists || (directory.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                            foreach (FileInfo file in directory.GetFiles())
                            {
                                string extension = file.Extension;
                                if (String.Equals(extension, ".exe", StringComparison.OrdinalIgnoreCase) ||
                                    String.Equals(extension, ".dll", StringComparison.OrdinalIgnoreCase) ||
                                    String.Equals(extension, ".pyd", StringComparison.OrdinalIgnoreCase)) files.Add(file.FullName);
                            }
                            foreach (DirectoryInfo child in directory.GetDirectories()) pending.Push(child.FullName);
                        }
                        catch { }
                    }
                }
            }
            catch { return names; }
            if (files.Count == 0) return names;

            uint session;
            StringBuilder key = new StringBuilder(64);
            if (RmStartSession(out session, 0, key) != 0) return names;
            try
            {
                if (RmRegisterResources(session, (uint)files.Count, files.ToArray(), 0, IntPtr.Zero, 0, null) != 0) return names;
                uint needed;
                uint count = 0;
                uint reasons = 0;
                int result = RmGetList(session, out needed, ref count, null, ref reasons);
                if (result == 234 && needed > 0) // ERROR_MORE_DATA
                {
                    RmProcessInfo[] processes = new RmProcessInfo[needed];
                    count = needed;
                    int self = Process.GetCurrentProcess().Id;
                    // a silent copy's unins000.exe waits inside the folder for it
                    int held = RunningUninstallerProcessId();
                    if (RmGetList(session, out needed, ref count, processes, ref reasons) == 0)
                        for (int i = 0; i < count; i++)
                        {
                            // the uninstaller itself runs from the installation
                            if (processes[i].Process.dwProcessId == self || processes[i].Process.dwProcessId == held) continue;
                            string name = processes[i].strAppName;
                            if (String.IsNullOrEmpty(name)) continue;
                            if (processes[i].ApplicationType != RmServiceType) onlyServicesHold = false;
                            if (!names.Contains(name)) names.Add(name);
                        }
                }
            }
            catch (Exception ex) { SetupDiagnostics.Error("Restart Manager could not list the programs using the installation.", ex); } // cov-exclude: Restart Manager answers with codes, it doesn't throw
            finally { RmEndSession(session); }
            return names;
        }

        private static bool ReplacedEdit(InstallFileState file)
        {
            // A retired file can also contain the only copy of a local edit.
            return file.ExistedBefore && !file.IsUserData && !file.IsPortableMarker &&
                (file.ReplacedUntrackedFile || !String.IsNullOrEmpty(file.PreviousInstalledSha256)) &&
                !HashEquals(file.OriginalSha256, file.InstalledSha256);
        }

        // Restore keeps just one version. A replaced local edit in that
        // version must survive rotation. Keep at most one copy per relative
        // path, never overwrite a different edit, and allow a retry to reuse
        // a verified copy if the update failed or was interrupted.
        private static string PreserveReplacedEdits(InstallState previous, string target, bool uninstall = false)
        {
            if (previous == null || previous.Files == null || String.IsNullOrWhiteSpace(previous.BackupDirectory)) return null;
            string saved = null;
            foreach (InstallFileState file in previous.Files.Where(ReplacedEdit))
            {
                // Uninstall restores a pre-existing third-party file in place.
                // A failed restore keeps the recovery record and backup.
                if (uninstall && !file.OwnedByRevamped && !file.RemovedByUpdate) continue;
                if (saved == null)
                    saved = Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), StateFolder, "preserved-edits", TargetKey(target));
                string destination = saved;
                string source = previous.BackupDirectory;
                try
                {
                    if (!IsBackupPathForTarget(previous.BackupDirectory, target) ||
                        PathsEqual(saved, target) || IsPathWithinDirectory(saved, target) || IsPathWithinDirectory(target, saved))
                        throw new InvalidDataException(InstallerText.T("Ruta de archivo no válida: ") + file.Path);
                    source = SafeCombine(previous.BackupDirectory, file.Path);
                    destination = SafeCombine(saved, file.Path);
                    if (!SafeFiles.RecoveryEntryExists(destination))
                        CopyFileAtomically(source, destination, file.OriginalSha256, replace: false, migration: false);
                    if (!HashEquals(InputHash(destination), file.OriginalSha256))
                        throw new InvalidDataException(InstallerText.T("La verificación de integridad falló: ") + file.Path);
                }
                catch (Exception error)
                {
                    throw new InvalidOperationException(String.Format(InstallerText.T("No se pudo conservar el archivo modificado {0}. Comprueba que se puede leer. Si ya hay otro archivo en {1}, muévelo a un lugar seguro y vuelve a intentarlo. No se modificó la instalación."), source, destination), error);
                }
            }
            return saved;
        }

        // backups of earlier updates of this installation; the one Restore uses is kept
        private static void PruneOlderBackups(string target, string keep)
        {
            try
            {
                string root = BackupRoot(target);
                if (String.IsNullOrEmpty(keep) || !SafeFiles.BackupDirectoryExists(root)) return;
                foreach (string folder in SafeFiles.RecoveryEntries(root, folders: true))
                {
                    if (PathsEqual(folder, keep)) continue;
                    try { DeleteDirectory(folder, true); }
                    catch (Exception ex) { SetupDiagnostics.Error("Could not remove an older update backup '" + folder + "'.", ex); }
                }
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not prune older update backups.", ex); }
        }

        private static List<string> GetShortcutPaths(SetupRequest request)
        {
            List<string> paths = new List<string>();
            string target = Path.GetFullPath(request.TargetDirectory).TrimEnd('\\');
            string targetExe = Path.Combine(target, "ModOrganizer.exe");
            if (request.StartMenuShortcut)
            {
                string directory = Path.Combine(FolderPath(Environment.SpecialFolder.StartMenu), "Programs", "MO2 Revamped");
                paths.Add(ResolveShortcutPath(directory, "MO2 Revamped", target, targetExe));
            }
            if (request.DesktopShortcut)
            {
                string directory = FolderPath(Environment.SpecialFolder.DesktopDirectory);
                paths.Add(ResolveShortcutPath(directory, "MO2 Revamped", target, targetExe));
            }
            return paths;
        }

        private static string ResolveShortcutPath(string directory, string baseName, string targetDirectory, string targetExe)
        {
            string preferred = Path.Combine(directory, baseName + ".lnk");
            if (!File.Exists(preferred) || ShortcutTargets(preferred, targetExe)) return preferred;

            string targetKey = HashBytes(Encoding.UTF8.GetBytes(Path.GetFullPath(targetDirectory).TrimEnd('\\').ToLowerInvariant())).Substring(0, 8);
            string hashed = Path.Combine(directory, baseName + " - " + targetKey + ".lnk");
            if (!File.Exists(hashed) || ShortcutTargets(hashed, targetExe)) return hashed;

            for (int suffix = 2; suffix < 1000; suffix++)
            {
                string candidate = Path.Combine(directory, baseName + " - " + targetKey + " (" + suffix + ").lnk");
                if (!File.Exists(candidate) || ShortcutTargets(candidate, targetExe)) return candidate;
            }
            throw new IOException(InstallerText.T("No se pudo elegir un nombre libre para el acceso directo de MO2."));
        }

        private static bool ShortcutTargets(string link, string targetExe)
        {
            try { return PathsEqual(GetShortcutTarget(link), targetExe); }
            catch { return false; } // cov-exclude: ShellLink.Target answers an empty text for a shortcut it can't read; it throws only where Windows has no shortcut object at all
        }

        // a shortcut that can't be made is a warning, not a failed install:
        // MO2 is in place and runs without it (Wine's .NET, on a Steam Deck,
        // threw on the old way of making them and the install was undone).
        // Returns the shortcuts that couldn't be made.
        private static List<string> CreateShortcuts(SetupRequest request, InstallState state)
        {
            string target = Path.Combine(request.TargetDirectory, "ModOrganizer.exe");
            List<string> shortcutPaths = GetShortcutPaths(request);
            List<string> failed = new List<string>();
            string shortcutIcon = Path.Combine(request.TargetDirectory, "MO2-Revamped.ico");
            string iconPath = File.Exists(shortcutIcon) ? shortcutIcon : target;
            foreach (string link in shortcutPaths)
            {
                try
                {
                    CreateFolder(Path.GetDirectoryName(link));
                    Changing("write", link);
                    if (!ElevatedProcess())
                    {
                        ShellLink.Create(link, target, request.TargetDirectory, "MO2 Revamped", iconPath, 0);
                        continue;
                    }
                    string workspace = InstallerBackend.CreateWorkFolder();
                    try
                    {
                        // Keep both directory chains stable across the shell
                        // call and publication. Release them before cleanup.
                        using (SafeFiles.Staging locks = new SafeFiles.Staging())
                        {
                            InstallerBackend.HoldWorkingFolder(locks, workspace, false);
                            locks.HoldFolder(Path.GetDirectoryName(link));
                            string staged = Path.Combine(workspace, "shortcut.lnk");
                            ShellLink.Create(staged, target, request.TargetDirectory, "MO2 Revamped", iconPath, 0);
                            CopyFileAtomically(staged, link, InputHash(staged), replace: true, migration: false);
                        }
                    }
                    finally { DeleteDirectory(workspace, true); }
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not create the shortcut '" + link + "'.", ex);
                    failed.Add(link);
                }
            }
            try { RemoveObsoleteHashedShortcuts(request, target, shortcutPaths); }
            catch (Exception ex) { SetupDiagnostics.Error("Could not tidy up older shortcuts.", ex); }
            return failed;
        }

        private static void RemoveObsoleteHashedShortcuts(SetupRequest request, string targetExe, List<string> activePaths)
        {
            string target = Path.GetFullPath(request.TargetDirectory).TrimEnd('\\');
            string folderName = new DirectoryInfo(target).Name;
            List<Tuple<string, string>> searchRoots = new List<Tuple<string, string>>();
            if (request.StartMenuShortcut)
            {
                string startMenu = Path.Combine(FolderPath(Environment.SpecialFolder.StartMenu), "Programs", "MO2 Revamped");
                searchRoots.Add(Tuple.Create(
                    startMenu,
                    "MO2 " + folderName + " - "));
                searchRoots.Add(Tuple.Create(startMenu, "MO2 - " + folderName + " - "));
            }
            if (request.DesktopShortcut)
                searchRoots.Add(Tuple.Create(
                    FolderPath(Environment.SpecialFolder.DesktopDirectory),
                    "MO2 Revamped - " + folderName + " - "));

            List<string> legacyPaths = new List<string>();
            if (request.StartMenuShortcut)
            {
                string startMenu = Path.Combine(FolderPath(Environment.SpecialFolder.StartMenu), "Programs", "MO2 Revamped");
                legacyPaths.Add(Path.Combine(startMenu, "MO2 " + folderName + ".lnk"));
                legacyPaths.Add(Path.Combine(startMenu, "MO2 - " + folderName + ".lnk"));
            }
            if (request.DesktopShortcut)
                legacyPaths.Add(Path.Combine(
                    FolderPath(Environment.SpecialFolder.DesktopDirectory),
                    "MO2 Revamped - " + folderName + ".lnk"));

            foreach (string legacyPath in legacyPaths)
            {
                if (activePaths.Any(active => PathsEqual(active, legacyPath))) continue;
                if (!ShortcutTargets(legacyPath, targetExe)) continue;
                try { DeleteFile(legacyPath); }
                catch { }
            }

            foreach (Tuple<string, string> root in searchRoots)
            {
                if (String.IsNullOrWhiteSpace(root.Item1) || !Directory.Exists(root.Item1)) continue;
                string[] links;
                try { links = Directory.GetFiles(root.Item1, "*.lnk", SearchOption.TopDirectoryOnly); }
                catch { continue; }
                foreach (string link in links)
                {
                    string name = Path.GetFileNameWithoutExtension(link);
                    if (!name.StartsWith(root.Item2, StringComparison.OrdinalIgnoreCase)) continue;
                    string suffix = name.Substring(root.Item2.Length);
                    if (suffix.Length != 8 || !suffix.All(Uri.IsHexDigit)) continue;
                    if (activePaths.Any(active => PathsEqual(active, link))) continue;
                    if (!ShortcutTargets(link, targetExe)) continue;
                    try { DeleteFile(link); }
                    catch { }
                }
            }
        }

        private static string GetShortcutTarget(string link)
        {
            return ShellLink.Target(link);
        }

        private static void EnsureMo2Closed(string target, bool forceClose, BackgroundWorker worker)
        {
            string expected = Path.GetFullPath(Path.Combine(target, "ModOrganizer.exe"));
            List<Process> matches = FindMo2Processes(expected);
            // a game started from this MO2 holds its files (usvfs) and, while it
            // runs, the Steam saves MO2 set aside: it is never closed by setup.
            // One started elsewhere (Steam, another MO2) doesn't matter here.
            if (File.Exists(expected))
            {
                foreach (string game in new string[] { "eldenring", "nightreign" })
                {
                    Process[] running = ProcessesNamed(game);
                    bool fromHere = false;
                    foreach (Process process in running)
                    {
                        if (!fromHere) fromHere = GameRunsFromInstallation(process, target, matches.Count > 0);
                        process.Dispose();
                    }
                    if (fromHere)
                    {
                        foreach (Process process in matches) process.Dispose();
                        throw new InvalidOperationException(InstallerText.T("Elden Ring o Nightreign siguen abiertos desde este MO2. Ciérralos antes de continuar; al cerrar el juego, MO2 devuelve las partidas de Steam a su sitio."));
                    }
                }
            }
            if (matches.Count == 0) return;
            if (!forceClose)
            {
                foreach (Process process in matches) process.Dispose();
                throw new InvalidOperationException(InstallerText.T("MO2 sigue abierto en esta carpeta. Ciérralo o marca «Forzar el cierre de MO2 en esta carpeta si sigue abierto»."));
            }

            Report(worker, 1, InstallerText.T("Cerrando MO2 de esta instalación…"));
            foreach (Process process in matches)
            {
                try { Changing("close", expected); process.CloseMainWindow(); }
                catch { } // cov-exclude: the process exited between listing it and asking it to close: a race
            }
            foreach (Process process in matches)
            {
                try { process.WaitForExit(2500); }
                catch { } // cov-exclude: the same race
            }
            foreach (Process process in matches)
            {
                try
                {
                    if (!process.HasExited && PathsEqual(process.MainModule.FileName, expected))
                    {
                        Changing("kill", expected);
                        process.Kill();
                        if (!process.WaitForExit(5000))
                            throw new InvalidOperationException(InstallerText.T("Windows no pudo cerrar MO2 de esta instalación.")); // cov-exclude: a process Windows won't end
                    }
                }
                // cov-exclude-begin: the process exited between the checks and the kill (a race), or Windows refuses to kill it
                catch (InvalidOperationException) { throw; }
                catch (Exception ex)
                {
                    if (!process.HasExited)
                        throw new InvalidOperationException(InstallerText.T("No se pudo forzar el cierre de MO2 en esta carpeta: ") + ex.Message, ex);
                }
                // cov-exclude-end
                finally { process.Dispose(); }
            }
        }

        // the game runs through this installation when it loaded one of its
        // files (usvfs_x64.dll, the Elden Ring bridge). When Windows won't
        // list its modules (anti-cheat), it counts as this installation's
        // while MO2 of this folder is open, which is what starts it
        private static bool GameRunsFromInstallation(Process game, string target, bool mo2OfTargetRunning)
        {
            try
            {
                foreach (ProcessModule module in game.Modules)
                {
                    string file;
                    try { file = module.FileName; }
                    catch { continue; } // cov-exclude: ProcessModule.FileName is a stored text, it doesn't throw
                    if (IsPathWithinDirectory(file, target)) return true;
                }
                return false;
            }
            catch
            {
                // Windows won't say (anti-cheat): the game counts as this
                // installation's, as it always did, so its saves are never
                // swapped under it
                return true;
            }
        }

        private static void EnsureRevampedGlobalDataNotInUse(SetupRequest request, string target)
        {
            if (request == null || !request.RemoveRevampedAppData) return;
            // every standard installation shares that folder: with another
            // one still installed, its instances would go too
            List<string> others = OtherStandardInstallations(target);
            if (others.Count > 0)
                throw new InvalidOperationException(InstallerText.T("Otras instalaciones estándar de MO2 Revamped usan las mismas instancias de AppData\\Local\\MO2 Revamped, así que no se borró nada: ") +
                    String.Join(", ", others.ToArray()) + InstallerText.T(". Desinstálalas antes o desmarca esa opción."));
            // elevated with another administrator's account, AppData\Local is
            // that account's, not the one of the person at the screen
            if (RunsAsAnotherAccount())
                throw new InvalidOperationException(InstallerText.T("El instalador se está ejecutando con otra cuenta de administrador y no puede borrar los datos globales de tu cuenta. Desmarca esa opción o desinstala desde una cuenta de administrador."));
            string dataDirectory = RevampedAppDataDirectory();
            if (Directory.Exists(dataDirectory) && IsAnyRevampedGlobalMo2Running())
                throw new InvalidOperationException(InstallerText.T("Cierra todas las instancias no portables de MO2 Revamped antes de borrar sus datos globales."));
        }

        [DllImport("wtsapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool WTSQuerySessionInformation(IntPtr server, int sessionId, int infoClass, out IntPtr buffer, out int bytesReturned);
        [DllImport("wtsapi32.dll")]
        private static extern void WTSFreeMemory(IntPtr memory);

        private static string WindowsSessionText(int infoClass)
        {
            IntPtr buffer;
            int bytes;
            // the session this process runs in (-1): its signed-in user
            if (!WTSQuerySessionInformation(IntPtr.Zero, -1, infoClass, out buffer, out bytes) || buffer == IntPtr.Zero) return null;
            try { return Marshal.PtrToStringUni(buffer); }
            finally { WTSFreeMemory(buffer); }
        }

        // true when the user signed in to this session is not the account
        // this process runs as (an administrator's credentials typed at the
        // elevation prompt); unknown counts as the same account
        internal static string SessionUserName()
        {
            try
            {
                const int WtsUserName = 5;
                return SessionText(WtsUserName) ?? "";
            }
            catch { return ""; }
        }

        internal static bool RunsAsAnotherAccount()
        {
            try
            {
                const int WtsUserName = 5;
                const int WtsDomainName = 7;
                string user = SessionText(WtsUserName);
                string domain = SessionText(WtsDomainName);
                if (String.IsNullOrEmpty(user)) return false;
                return !String.Equals(user, Environment.UserName, StringComparison.OrdinalIgnoreCase) ||
                    (!String.IsNullOrEmpty(domain) && !String.Equals(domain, Environment.UserDomainName, StringComparison.OrdinalIgnoreCase));
            }
            catch { return false; }
        }

        // MO2 of this folder closed (or refused), the games closed, and no
        // other program holding the program files
        private static void EnsureInstallationFree(string target, bool forceClose, BackgroundWorker worker)
        {
            bool wasRunning = forceClose && IsMo2Running(target);
            EnsureMo2Closed(target, forceClose, worker);
            List<string> users = ProgramsUsingInstallation(target);
            // a MO2 just closed leaves its children (QtWebEngineProcess, the
            // usvfs proxies, a crash handler) a moment to exit. A Windows
            // service (the inventory scan of newly written programs, right
            // after an install) lets go by itself: up to half a minute
            for (int attempt = 0; users.Count > 0 && WaitsForHolders(wasRunning, onlyServicesHold, attempt); attempt++)
            {
                System.Threading.Thread.Sleep(500);
                users = ProgramsUsingInstallation(target);
            }
            if (users.Count > 0)
                throw new InvalidOperationException(InstallerText.T("Estos programas están usando archivos de la instalación: ") +
                    String.Join(", ", users.ToArray()) + InstallerText.T(". Ciérralos y vuelve a intentarlo."));
        }

        // whether to look again, half a second later, at who holds the files
        private static bool WaitsForHolders(bool mo2WasClosed, bool onlyServices, int attempt)
        {
            return (mo2WasClosed && attempt < 6) || (onlyServices && attempt < 60);
        }

        private static List<Process> FindMo2Processes(string expectedExecutable)
        {
            List<Process> matches = new List<Process>();
            foreach (Process process in ProcessesNamed("ModOrganizer"))
            {
                bool match = false;
                try { match = PathsEqual(process.MainModule.FileName, expectedExecutable); }
                catch { }
                if (match) matches.Add(process);
                else process.Dispose();
            }
            return matches;
        }

        private static bool IsAnyRevampedGlobalMo2Running()
        {
            foreach (Process process in ProcessesNamed("ModOrganizer"))
            {
                try
                {
                    if (process.HasExited) continue;
                    string executable = process.MainModule.FileName;
                    string directory = Path.GetDirectoryName(executable);
                    if (String.IsNullOrWhiteSpace(directory)) return true;

                    bool portable = File.Exists(Path.Combine(directory, "eldenring-only.portable")) ||
                        File.Exists(Path.Combine(directory, "portable.txt")) ||
                        File.Exists(Path.Combine(directory, "ModOrganizer.ini"));
                    if (!portable && IsRevampedInstallation(directory)) return true;
                }
                catch
                {
                    return true;
                }
                finally { process.Dispose(); }
            }
            return false;
        }

        private static List<string> RemoveAllRemainingContents(string target, List<string> protectedPaths)
        {
            List<string> notes = new List<string>();
            string root = Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            string runningExecutable = RunningUninstaller();
            // the identity files wait until the rest went (see RemoveIdentityFilesLast)
            List<string> skip = WithSharedSaves(protectedPaths, root, false);
            foreach (string name in IdentityFiles) skip.Add(Path.Combine(root, name));
            DeleteDirectoryContents(root, runningExecutable, notes, skip);
            RemoveIdentityFilesLast(root, notes, notes.Count > 0, true);
            return notes;
        }

        private static List<string> RemoveRevampedGlobalData()
        {
            List<string> notes = new List<string>();
            string dataDirectory;
            try
            {
                dataDirectory = RevampedAppDataDirectory();
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not resolve the MO2 Revamped AppData directory.", ex);
                notes.Add(InstallerText.T("MO2 Revamped AppData (no se pudo determinar la ruta: ") + ex.Message + ")");
                return notes;
            }

            if (!Directory.Exists(dataDirectory))
            {
                SetupDiagnostics.Info("MO2 Revamped global data directory did not exist: '" + dataDirectory + "'.");
                return notes;
            }

            if (IsAnyRevampedGlobalMo2Running())
            {
                string message = InstallerText.T("Cierra todas las instancias no portables de MO2 Revamped antes de borrar sus datos globales.");
                SetupDiagnostics.Info(message);
                notes.Add(message);
                return notes;
            }

            try
            {
                FileAttributes attributes = File.GetAttributes(dataDirectory);
                if ((attributes & FileAttributes.ReparsePoint) != 0)
                {
                    SetupDiagnostics.Info("MO2 Revamped AppData directory is a reparse point; cleanup was skipped.");
                    notes.Add(InstallerText.T("MO2 Revamped AppData (la carpeta es un vínculo del sistema y no se tocó)"));
                    return notes;
                }

                SetupDiagnostics.Info("Removing MO2 Revamped global data from '" + dataDirectory + "'.");
                // the global instances' shared saves stay (see SharedSaveFolders)
                List<string> saves = SharedSaveFolders(dataDirectory, true);
                DeleteDirectoryContents(dataDirectory, RunningUninstaller(), notes, saves);
                if (notes.Count == 0 && Directory.Exists(dataDirectory))
                {
                    string[] left = Directory.GetFileSystemEntries(dataDirectory);
                    if (left.Length == 0)
                        DeleteDirectory(dataDirectory, false);
                    else if (left.All(entry => TouchesProtected(entry, saves)))
                        SetupDiagnostics.Info("Kept the shared saves of the global instances in '" + dataDirectory + "'.");
                    else
                        notes.Add(InstallerText.T("MO2 Revamped AppData (quedaron elementos en ") + dataDirectory + ")");
                }
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not remove MO2 Revamped AppData directory '" + dataDirectory + "'.", ex);
                notes.Add("MO2 Revamped AppData (" + dataDirectory + ": " + ex.Message + ")");
            }

            return notes;
        }

        private static void DeleteDirectoryContents(string directory, string runningExecutable, List<string> notes)
        {
            DeleteDirectoryContents(directory, runningExecutable, notes, null);
        }

        // protectedPaths: instance folders that stay, with everything in them
        private static void DeleteDirectoryContents(string directory, string runningExecutable, List<string> notes, List<string> protectedPaths)
        {
            string[] entries;
            try { entries = Directory.GetFileSystemEntries(directory); }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not enumerate directory '" + directory + "' during complete removal.", ex);
                notes.Add(InstallerText.T("no se pudo leer ") + directory + " (" + ex.Message + ")");
                return;
            }
            foreach (string entry in entries)
            {
                try
                {
                    string full = Path.GetFullPath(entry);
                    FileAttributes attributes = File.GetAttributes(full);
                    bool isDirectory = (attributes & FileAttributes.Directory) != 0;
                    bool isReparsePoint = (attributes & FileAttributes.ReparsePoint) != 0;
                    // what stays is left exactly as it is, attributes included
                    if (PathsEqual(full, runningExecutable)) continue;
                    if (protectedPaths != null && protectedPaths.Exists(kept => PathsEqual(full, kept) || IsPathWithinDirectory(full, kept))) continue;
                    if (isReparsePoint && TouchesProtected(full, protectedPaths)) continue;
                    if ((attributes & FileAttributes.ReadOnly) != 0)
                    {
                        SetAttributes(full, attributes & ~FileAttributes.ReadOnly);
                        attributes &= ~FileAttributes.ReadOnly;
                    }
                    if (isDirectory && !isReparsePoint)
                    {
                        DeleteDirectoryContents(full, runningExecutable, notes, protectedPaths);
                        if (Directory.Exists(full) && Directory.GetFileSystemEntries(full).Length == 0)
                            DeleteDirectory(full, false);
                    }
                    else if (isDirectory) DeleteDirectory(full, false);
                    else DeleteFile(full);
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not remove complete-removal entry '" + entry + "'.", ex);
                    notes.Add(Path.GetFileName(entry) + " (" + ex.Message + ")");
                }
            }
        }

        private static void RemoveEmptyDirectories(string target, List<string> protectedPaths)
        {
            // only inside the program folders: an empty folder elsewhere may be
            // the user's own (an empty profile, mod or downloads folder)
            string root = Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            foreach (string name in Mo2ProgramDirectories)
            {
                string directory = Path.Combine(root, name);
                try
                {
                    if (!Directory.Exists(directory) || (File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0) continue;
                    // an instance's folder set inside a program folder stays as it is
                    if (TouchesProtected(directory, protectedPaths)) continue;
                    RemovePythonCachesBelow(directory);
                    RemoveEmptyDirectoriesBelow(directory);
                    if (Directory.GetFileSystemEntries(directory).Length == 0) DeleteDirectory(directory, false);
                }
                catch { }
            }
        }

        // Python makes these beside the plugins when it runs them; they'd keep the plugin folders behind
        private static void RemovePythonCachesBelow(string directory)
        {
            foreach (string child in Directory.GetDirectories(directory))
            {
                try
                {
                    if ((File.GetAttributes(child) & FileAttributes.ReparsePoint) != 0) continue;
                    if (String.Equals(Path.GetFileName(child), "__pycache__", StringComparison.OrdinalIgnoreCase))
                    {
                        foreach (string file in Directory.GetFiles(child, "*.pyc")) DeleteFile(file);
                    }
                    else
                    {
                        RemovePythonCachesBelow(child);
                    }
                }
                catch { }
            }
        }

        internal static bool IsPathWithinDirectory(string path, string directory)
        {
            try
            {
                string fullPath = Path.GetFullPath(path);
                string fullDirectory = Path.GetFullPath(directory).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                string prefix = fullDirectory + Path.DirectorySeparatorChar;
                return fullPath.StartsWith(prefix, StringComparison.OrdinalIgnoreCase);
            }
            catch { return false; }
        }

        private static string NormalizeCleanupDirectory(string path)
        {
            string fullPath = Path.GetFullPath(path);
            string root = Path.GetPathRoot(fullPath);
            return PathsEqual(fullPath, root)
                ? root
                : fullPath.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        }

        private static HashSet<string> GetProtectedCleanupBoundaries()
        {
            HashSet<string> boundaries = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (Environment.SpecialFolder folder in new Environment.SpecialFolder[]
            {
                Environment.SpecialFolder.Windows,
                Environment.SpecialFolder.System,
                Environment.SpecialFolder.SystemX86,
                Environment.SpecialFolder.ProgramFiles,
                Environment.SpecialFolder.ProgramFilesX86,
                Environment.SpecialFolder.CommonProgramFiles,
                Environment.SpecialFolder.CommonProgramFilesX86,
                Environment.SpecialFolder.CommonApplicationData,
                Environment.SpecialFolder.ApplicationData,
                Environment.SpecialFolder.LocalApplicationData,
                Environment.SpecialFolder.MyDocuments,
                Environment.SpecialFolder.DesktopDirectory,
                Environment.SpecialFolder.UserProfile,
                Environment.SpecialFolder.StartMenu,
                Environment.SpecialFolder.CommonStartMenu,
                Environment.SpecialFolder.Startup,
                Environment.SpecialFolder.CommonStartup,
                Environment.SpecialFolder.Fonts
            })
            {
                string specialPath = FolderPath(folder);
                if (String.IsNullOrWhiteSpace(specialPath)) continue;
                try { boundaries.Add(NormalizeCleanupDirectory(specialPath)); }
                catch { }
            }
            // the folders .NET's list leaves out: Downloads, Saved Games,
            // OneDrive, the media folders, the public ones
            foreach (Guid known in KnownFolderIds)
            {
                try
                {
                    string path = KnownFolderPath(known);
                    if (!String.IsNullOrWhiteSpace(path)) boundaries.Add(NormalizeCleanupDirectory(path));
                }
                catch { }
            }
            foreach (string library in SteamLibraryFolders())
            {
                try { boundaries.Add(NormalizeCleanupDirectory(library)); }
                catch { } // cov-exclude: SteamLibraryFolders only returns full paths it could already resolve
            }
            return boundaries;
        }

        // a known folder's path as Windows has it set, or null
        private static string WindowsKnownFolderPath(Guid known)
        {
            IntPtr pointer = IntPtr.Zero;
            try
            {
                if (SHGetKnownFolderPath(known, 0x00008000 /* KF_FLAG_DONT_VERIFY */, IntPtr.Zero, out pointer) != 0 || pointer == IntPtr.Zero) return null;
                return Marshal.PtrToStringUni(pointer);
            }
            finally { if (pointer != IntPtr.Zero) Marshal.FreeCoTaskMem(pointer); }
        }

        [DllImport("shell32.dll")]
        private static extern int SHGetKnownFolderPath([MarshalAs(UnmanagedType.LPStruct)] Guid id, uint flags, IntPtr token, out IntPtr path);

        private static readonly Guid[] KnownFolderIds = new Guid[]
        {
            new Guid("374DE290-123F-4565-9164-39C4925E467B"), // Downloads
            new Guid("4C5C32FF-BB9D-43B0-B5B4-2D72E54EAAA4"), // Saved Games
            new Guid("A52BBA46-E9E1-435F-B3D9-28DAA648C0F6"), // OneDrive
            new Guid("33E28130-4E1E-4676-835A-98395C3BC3BB"), // Pictures
            new Guid("4BD8D571-6D19-48D3-BE97-422220080E43"), // Music
            new Guid("18989B1D-99B5-455B-841C-AB7C74E4DDFC"), // Videos
            new Guid("FDD39AD0-238F-46AF-ADB4-6C85480369C7"), // Documents
            new Guid("B4BFCC3A-DB2C-424C-B029-7FE99A87C641"), // Desktop
            new Guid("5E6C858F-0E22-4760-9AFE-EA3317B67173"), // the user's profile
            new Guid("DFDF76A2-C82A-4D63-906A-5644AC457385"), // Public
            new Guid("3D644C9B-1FB8-4F30-9B45-F670235F79C0"), // Public Downloads
            new Guid("ED4824AF-DCE4-45A8-81E2-FC7965083634"), // Public Documents
            new Guid("C4AA340D-F20F-4863-AFEF-F87EF2E6BA25"), // Public Desktop
            new Guid("905E63B6-C1BF-494E-B29C-65B732D3D21A"), // Program Files
            new Guid("7C5A40EF-A0FB-4BFC-874A-C0F2E0B9FA8E"), // Program Files (x86)
            new Guid("62AB5D82-FDC1-4DC3-A9DD-070D1D495D97"), // ProgramData
            new Guid("F38BF404-1D43-42F2-9305-67DE0B28FC23"), // Windows
            new Guid("0762D272-C50A-4BB0-A382-697DCD729B80")  // Users
        };

        // Steam's own folder and every library it lists, with their
        // steamapps\common: nothing an uninstall removes empty folders up to
        private static List<string> SteamLibraryFolders()
        {
            List<string> folders = new List<string>();
            try
            {
                string steam = null;
                using (RegistryKey user = RegistryBase(RegistryHive.CurrentUser, RegistryView.Default))
                using (RegistryKey key = user.OpenSubKey("Software\\Valve\\Steam", false))
                    if (key != null) steam = Convert.ToString(key.GetValue("SteamPath"));
                if (String.IsNullOrWhiteSpace(steam)) return folders;
                steam = Path.GetFullPath(steam.Replace('/', '\\'));
                List<string> libraries = new List<string> { steam };
                string list = Path.Combine(steam, "steamapps", "libraryfolders.vdf");
                if (File.Exists(list))
                    foreach (System.Text.RegularExpressions.Match match in System.Text.RegularExpressions.Regex.Matches(
                                 File.ReadAllText(list), "\"path\"\\s+\"([^\"]+)\""))
                    {
                        try { libraries.Add(Path.GetFullPath(match.Groups[1].Value.Replace("\\\\", "\\"))); }
                        catch { }
                    }
                foreach (string library in libraries)
                {
                    folders.Add(library);
                    folders.Add(Path.Combine(library, "steamapps"));
                    folders.Add(Path.Combine(library, "steamapps", "common"));
                }
            }
            catch { }
            return folders;
        }

        private static bool IsProtectedCleanupBoundary(string directory, HashSet<string> boundaries)
        {
            string root = Path.GetPathRoot(directory);
            return String.IsNullOrEmpty(root) || PathsEqual(directory, root) || boundaries.Contains(directory);
        }

        private static void ValidateSafeUninstallTarget(string target)
        {
            string fullTarget = NormalizeCleanupDirectory(target);
            HashSet<string> boundaries = GetProtectedCleanupBoundaries();
            if (IsProtectedCleanupBoundary(fullTarget, boundaries))
                throw new InvalidOperationException(InstallerText.T("No se permite borrar una unidad ni una carpeta protegida de Windows o del usuario."));

            foreach (string boundary in boundaries)
            {
                if (IsPathWithinDirectory(boundary, fullTarget))
                    throw new InvalidOperationException(InstallerText.T("La carpeta elegida contiene una ubicación protegida de Windows o del usuario."));
            }

            string current = fullTarget;
            while (!String.IsNullOrEmpty(current) && !PathsEqual(current, Path.GetPathRoot(current)))
            {
                if (Directory.Exists(current) &&
                    (File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidOperationException(InstallerText.T("No se puede eliminar esta instalación a través de un vínculo del sistema."));
                DirectoryInfo parent = Directory.GetParent(current);
                if (parent == null) break;
                current = NormalizeCleanupDirectory(parent.FullName);
            }
        }

        private static List<string> GetSafeDirectoryCleanupCandidates(string directory, string stopAt)
        {
            List<string> candidates = new List<string>();
            if (String.IsNullOrWhiteSpace(directory)) return candidates;

            HashSet<string> boundaries = GetProtectedCleanupBoundaries();
            string current;
            try { current = NormalizeCleanupDirectory(directory); }
            catch { return candidates; }

            while (!String.IsNullOrEmpty(current) && !IsProtectedCleanupBoundary(current, boundaries))
            {
                try
                {
                    if (!Directory.Exists(current)) break;
                    if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0) break;
                }
                catch { break; } // cov-exclude: the folder was just found to exist: reading its attributes only fails if it vanished meanwhile

                candidates.Add(current);
                // above the folder only what the first installation created
                // (stopAt and the folders between): never a folder the user had
                if (String.IsNullOrEmpty(stopAt) || PathsEqual(current, stopAt) || !IsPathWithinDirectory(current, stopAt)) break;
                DirectoryInfo parent = Directory.GetParent(current);
                if (parent == null) break;
                string next;
                try { next = NormalizeCleanupDirectory(parent.FullName); }
                catch { break; } // cov-exclude: the parent of a full path is a full path
                if (PathsEqual(current, next)) break;
                current = next;
            }

            return candidates;
        }

        private static void RemoveEmptyInstallDirectoryAndParent(string target, string stopAt)
        {
            foreach (string directory in GetSafeDirectoryCleanupCandidates(target, stopAt))
            {
                try
                {
                    if (!Directory.Exists(directory)) continue;
                    if (Directory.GetFileSystemEntries(directory).Length != 0) break;
                    DeleteDirectory(directory, false);
                }
                catch { break; }
            }
        }

        private static void RemoveEmptyDirectoriesBelow(string directory)
        {
            string[] entries;
            try { entries = Directory.GetDirectories(directory); }
            catch { return; }
            foreach (string child in entries)
            {
                try
                {
                    FileAttributes attributes = File.GetAttributes(child);
                    if ((attributes & FileAttributes.ReparsePoint) != 0) continue;
                    RemoveEmptyDirectoriesBelow(child);
                    if (Directory.Exists(child) && Directory.GetFileSystemEntries(child).Length == 0)
                        DeleteDirectory(child, false);
                }
                catch { }
            }
        }

        private static bool IsMo2Running(string target)
        {
            string expected = Path.GetFullPath(Path.Combine(target, "ModOrganizer.exe"));
            foreach (Process process in ProcessesNamed("ModOrganizer"))
            {
                try
                {
                    if (PathsEqual(process.MainModule.FileName, expected)) return true;
                }
                catch { return true; }
                finally { process.Dispose(); }
            }
            return false;
        }

        private static bool TrySaveState(InstallState state)
        {
            try { SaveState(state); return true; }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not write the install record of '" + state.TargetDirectory + "' (status " + state.Status + ").", ex);
                return false;
            }
        }

        private const string StateAuthenticationKeyPath = "Software\\MO2 Revamped\\Installer";
        private const string StateAuthenticationKeyName = "StateAuthenticationKey";
        private static string ComputeStateAuthenticationTag(byte[] bytes, int start, byte[] key)
        {
            using (HMACSHA256 hmac = new HMACSHA256(key))
                return BytesToHex(hmac.ComputeHash(bytes, start, bytes.Length - start));
        }

        private static byte[] GetStateAuthenticationKey(bool create)
        {
            using (RegistryKey hive = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            {
                // Supply the descriptor at creation. Never reset an existing ACL or
                // rotate a key on access failure: other installations depend on it.
                using (RegistryKey existing = hive.OpenSubKey(StateAuthenticationKeyPath, false))
                {
                    if (existing == null)
                    {
                        if (!create) return null;
                        using (RegistryKey created = hive.CreateSubKey(StateAuthenticationKeyPath,
                            RegistryKeyPermissionCheck.ReadWriteSubTree, CreateStateAuthenticationKeySecurity()))
                            if (created == null) throw new IOException("No se pudo crear la clave de instalación.");
                    }
                }
                RegistryRights rights = RegistryRights.ReadPermissions | RegistryRights.QueryValues;
                if (create) rights |= RegistryRights.SetValue;
                using (RegistryKey store = hive.OpenSubKey(StateAuthenticationKeyPath,
                    create ? RegistryKeyPermissionCheck.ReadWriteSubTree : RegistryKeyPermissionCheck.ReadSubTree, rights))
                {
                    if (store == null || !IsSecureStateAuthenticationKey(store))
                        throw new UnauthorizedAccessException("Permisos inseguros en la clave del instalador. Se conservó su contenido.");
                    object value = store.GetValue(StateAuthenticationKeyName, null, RegistryValueOptions.DoNotExpandEnvironmentNames);
                    if (value == null && create)
                    {
                        byte[] generated = new byte[32];
                        using (RandomNumberGenerator random = RandomNumberGenerator.Create()) random.GetBytes(generated);
                        store.SetValue(StateAuthenticationKeyName, generated, RegistryValueKind.Binary);
                        value = store.GetValue(StateAuthenticationKeyName);
                    }
                    byte[] current = value as byte[];
                    if (current == null || current.Length != 32)
                        throw new InvalidDataException("La clave del instalador falta o es inválida.");
                    return current;
                }
            }
        }

        private static RegistrySecurity CreateStateAuthenticationKeySecurity()
        {
            SecurityIdentifier administrators = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
            SecurityIdentifier system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
            RegistrySecurity security = new RegistrySecurity();
            security.SetAccessRuleProtection(true, false);
            security.SetOwner(administrators);
            security.AddAccessRule(new RegistryAccessRule(administrators, RegistryRights.FullControl,
                InheritanceFlags.ContainerInherit, PropagationFlags.None, AccessControlType.Allow));
            security.AddAccessRule(new RegistryAccessRule(system, RegistryRights.FullControl,
                InheritanceFlags.ContainerInherit, PropagationFlags.None, AccessControlType.Allow));
            return security;
        }

        private static bool IsSecureStateAuthenticationKey(RegistryKey keyStore)
        {
            RegistrySecurity security = keyStore.GetAccessControl(AccessControlSections.Owner | AccessControlSections.Access);
            if (!security.AreAccessRulesProtected || !IsTrustedStateAuthenticationIdentity(security.GetOwner(typeof(SecurityIdentifier))))
                return false;
            AuthorizationRuleCollection rules = security.GetAccessRules(true, true, typeof(SecurityIdentifier));
            foreach (AuthorizationRule authorizationRule in rules)
            {
                RegistryAccessRule rule = authorizationRule as RegistryAccessRule;
                if (rule != null && rule.AccessControlType == AccessControlType.Allow &&
                    !IsTrustedStateAuthenticationIdentity(rule.IdentityReference)) return false;
            }
            return true;
        }

        private static bool IsTrustedStateAuthenticationIdentity(IdentityReference identity)
        {
            SecurityIdentifier sid = identity as SecurityIdentifier;
            if (sid == null) return false;
            return sid.IsWellKnown(WellKnownSidType.BuiltinAdministratorsSid) ||
                sid.IsWellKnown(WellKnownSidType.LocalSystemSid);
        }

        private static bool AuthenticateState
        {
            get {
#if INVENTORY_FIXTURES
                return false;
#else
                return !WineHost.NativeWine;
#endif
            }
        }

        private static string ReadInventory(string path)
        {
            byte[] record;
            using (FileStream input = SafeFiles.OpenInput(path))
            using (BinaryReader reader = new BinaryReader(input))
            {
                int length = checked((int)input.Length);
                record = reader.ReadBytes(length);
                if (record.Length != length) throw new EndOfStreamException();
            }
            if (!AuthenticateState) return Encoding.UTF8.GetString(record).TrimStart((char)0xfeff);
            // Old unsigned inventories never grant restore or delete rights.
            // Update can still detect the installation from its program markers.
            if (record.Length <= 65 || record[64] != 10) return null;
            byte[] key = GetStateAuthenticationKey(false);
            if (key == null || !HashEquals(Encoding.ASCII.GetString(record, 0, 64),
                                          ComputeStateAuthenticationTag(record, 65, key))) return null;
            return Encoding.UTF8.GetString(record, 65, record.Length - 65);
        }

        private static void SaveState(InstallState state)
        {
            string path = StatePathFor(state.TargetDirectory);
            CreateFolder(Path.GetDirectoryName(path));
            string temp = path + ".tmp";
            string inventory = Json.Serialize(state);
            if (AuthenticateState)
                inventory = ComputeStateAuthenticationTag(Encoding.UTF8.GetBytes(inventory), 0,
                                                          GetStateAuthenticationKey(true)) + "\n" + inventory;
            WriteText(temp, inventory, new UTF8Encoding(false));
            if (SafeFiles.RecoveryEntryExists(path))
            {
                try { SwapFile(temp, path, null, true); }
                catch { MoveOver(temp, path); }
            }
            else MoveFile(temp, path);
        }

        private static string StatePathFor(string target)
        {
            string root = Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), StateFolder, "state");
            return Path.Combine(root, TargetKey(target) + ".json");
        }

        private static string LegacyStatePathFor(string target)
        {
            string root = Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), LegacyStateFolder, "state");
            return Path.Combine(root, TargetKey(target) + ".json");
        }

        private static string BackupRoot(string target)
        {
            return Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), StateFolder, "backups", TargetKey(target));
        }

        private static string LegacyBackupRoot(string target)
        {
            return Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), LegacyStateFolder, "backups", TargetKey(target));
        }

        private static string BackupReviewMessage(string backup)
        {
            return String.Format(InstallerText.T("No se pudo verificar el inventario anterior. Se conserva una copia para revisión manual en {0}."), backup);
        }

        // Only a direct child recorded for this installation, never an
        // enclosing folder or an unidentified sibling of the current backup.
        private static void RemoveNamedBackup(string target, string backup)
        {
            if (String.IsNullOrWhiteSpace(backup)) return;
            string parent = Path.GetDirectoryName(Path.GetFullPath(backup).TrimEnd('\\'));
            if (!PathsEqual(parent, BackupRoot(target)) && !PathsEqual(parent, LegacyBackupRoot(target)))
                throw new InvalidOperationException(InstallerText.T("La ruta de copia de seguridad no pertenece a esta instalación."));
            if (SafeFiles.BackupDirectoryExists(backup)) DeleteDirectory(backup, true);
        }

        private static void CleanupBackup(string backupDirectory, string target)
        {
            if (String.IsNullOrWhiteSpace(backupDirectory)) return;
            string backup = Path.GetFullPath(backupDirectory).TrimEnd(Path.DirectorySeparatorChar);
            string[] allowedRootPaths = new string[] { BackupRoot(target), LegacyBackupRoot(target) };
            string matchedRootPath = null;
            foreach (string allowedRootPath in allowedRootPaths)
            {
                string fullRoot = Path.GetFullPath(allowedRootPath).TrimEnd(Path.DirectorySeparatorChar);
                if (backup.StartsWith(fullRoot + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                {
                    matchedRootPath = fullRoot;
                    break;
                }
            }
            if (matchedRootPath == null)
                throw new InvalidOperationException(InstallerText.T("La ruta de copia de seguridad no pertenece a esta instalación."));
            foreach (string allowedRootPath in allowedRootPaths)
            {
                string rootPath = Path.GetFullPath(allowedRootPath).TrimEnd(Path.DirectorySeparatorChar);
                if (SafeFiles.BackupDirectoryExists(rootPath)) DeleteDirectory(rootPath, true);
                string backupsDirectory = Path.GetDirectoryName(rootPath);
                RemoveEmptyRecoveryDirectory(backupsDirectory);
            }
        }

        private static bool IsBackupPathForTarget(string backupDirectory, string target)
        {
            try
            {
                string backup = Path.GetFullPath(backupDirectory).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
                string[] allowedRoots = new string[] { BackupRoot(target), LegacyBackupRoot(target) };
                foreach (string allowedRoot in allowedRoots)
                {
                    string root = Path.GetFullPath(allowedRoot).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
                    if (backup.StartsWith(root, StringComparison.OrdinalIgnoreCase)) return true;
                }
                return false;
            }
            catch { return false; }
        }

        private static void RemoveEmptyRecoveryDirectory(string path)
        {
            if (SafeFiles.BackupDirectoryExists(path) && !SafeFiles.RecoveryEntries(path, folders: null).Any())
                DeleteDirectory(path, false);
        }

        private static void DeleteState(string target)
        {
            string[] paths = new string[] { StatePathFor(target), LegacyStatePathFor(target) };
            foreach (string path in paths)
            {
                if (SafeFiles.RecoveryEntryExists(path)) DeleteFile(path);
                RemoveEmptyRecoveryDirectory(Path.GetDirectoryName(path));
            }
        }

        private static void CleanupInstallerDataRoot()
        {
            string[] roots = new string[] {
                Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), StateFolder),
                Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), LegacyStateFolder)
            };
            foreach (string root in roots)
            {
                try
                {
                    RemoveEmptyRecoveryDirectory(root);
                }
                catch { }
            }
        }

        private static string TargetKey(string target)
        {
            return HashBytes(Encoding.UTF8.GetBytes(Path.GetFullPath(target).TrimEnd('\\').ToLowerInvariant())).Substring(0, 32);
        }

        private static string UninstallSubKey(string target)
        {
            return UninstallKeyRoot + "MO2Revamped-" + TargetKey(target);
        }

#if INSTALLER_TEST
        private const string LegacyUninstallKeyRoot = "Software\\MO2 Fork Installer Test\\Uninstall\\";
#else
        private const string LegacyUninstallKeyRoot = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";
#endif

        private static string LegacyUninstallSubKey(string target)
        {
            return LegacyUninstallKeyRoot + "MO2ForkOptimizado-" + TargetKey(target);
        }

        // an installation whose program is gone for good: its folder was
        // deleted (on a drive that is there: one unplugged or a network share
        // not connected says nothing), or holds neither ModOrganizer.exe nor
        // unins000.exe and no uninstall waits to be repeated in it
        internal static bool IsGoneInstallation(string location)
        {
            return IsGoneInstallation(location, null);
        }

        // registeredSerial: the volume serial Windows' entry names, when known
        internal static bool IsGoneInstallation(string location, string registeredSerial)
        {
            try
            {
                string full = Path.GetFullPath(location).TrimEnd(Path.DirectorySeparatorChar);
                string root = Path.GetPathRoot(full);
                if (String.IsNullOrEmpty(root) || PathsEqual(full, root) || !Directory.Exists(root)) return false;
                if (OnAnotherVolume(full, LoadState(full), registeredSerial)) return false;
                if (!SafeFiles.RecoveryEntryExists(full)) return true;
                return !SafeFiles.RecoveryEntryExists(Path.Combine(full, "ModOrganizer.exe")) &&
                    !SafeFiles.RecoveryEntryExists(Path.Combine(full, UninstallerFileName)) &&
                    !HasRetryableRecord(full);
            }
            catch { return false; }
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool GetVolumeInformationW(string rootPathName, StringBuilder volumeName, int volumeNameSize,
            out uint volumeSerialNumber, out uint maximumComponentLength, out uint fileSystemFlags, StringBuilder fileSystemName, int fileSystemNameSize);

        // the serial number of the volume a path is on (8 hex digits), or ""
        // when Windows doesn't answer (the tests put their own here)
        internal static Func<string, string> VolumeSerial = WindowsVolumeSerial;
        private static string WindowsVolumeSerial(string path)
        {
            try
            {
                string root = Path.GetPathRoot(Path.GetFullPath(path));
                if (String.IsNullOrEmpty(root)) return "";
                if (!root.EndsWith("\\", StringComparison.Ordinal)) root += "\\";
                uint serial, maxComponent, flags;
                if (!GetVolumeInformationW(root, null, 0, out serial, out maxComponent, out flags, null, 0)) return "";
                return serial.ToString("X8");
            }
            catch { return ""; } // cov-exclude: a full path always has a root
        }

        // the drive letter of the folder now belongs to another volume than the
        // one the installation was made on (the record's or Windows' entry's
        // serial): the folder missing there says nothing about it
        private static bool OnAnotherVolume(string full, InstallState state, string registeredSerial)
        {
            string recorded = state != null && !String.IsNullOrEmpty(state.VolumeSerial) ? state.VolumeSerial : registeredSerial;
            if (String.IsNullOrEmpty(recorded)) return false;
            string now = VolumeSerial(full);
            return !String.IsNullOrEmpty(now) && !String.Equals(now, recorded, StringComparison.OrdinalIgnoreCase);
        }

        // The setup's own record and update backups of an installation whose
        // folder is gone, in %LOCALAPPDATA%\MO2 Revamped Installer (and the
        // earlier MO2 Fork Installer): nothing is left to update, restore or
        // uninstall with them, and a backup can take hundreds of MB. Only once
        // the folder itself is gone on a drive that is there (a folder still
        // holding the user's data keeps them, an unplugged drive says nothing),
        // and never when a backup holds anything that looks like a save: in
        // the doubt, kept. The program's own files in a backup (see
        // IsBackedUpProgramFile) are never taken for a save. The shortcuts the
        // record names into the folder that is gone go in any case. What is
        // removed or kept, and why, goes to the log; a failure too, never thrown.
        internal static void RemoveGoneInstallationData(string location)
        {
            try
            {
                // This path also runs outside Execute. On Windows, never
                // infer absence or copy and delete by unchecked path alone.
                if (!WineHost.NativeWine && !SafeFiles.Active)
                {
                    SetupDiagnostics.Info("Skipped recovery data cleanup because Windows could not verify file handles.");
                    return;
                }
                string full = Path.GetFullPath(location).TrimEnd(Path.DirectorySeparatorChar);
                string root = Path.GetPathRoot(full);
                if (String.IsNullOrEmpty(root) || PathsEqual(full, root) || !Directory.Exists(root) ||
                    SafeFiles.RecoveryEntryExists(full)) return;
                InstallState state = LoadState(full);
                // A stale Windows entry identifies the folder, but cannot tell
                // us whether a backup holds the only copy of a local edit.
                if (state == null)
                {
                    SetupDiagnostics.Info("Skipped recovery data cleanup for '" + full + "': no readable inventory.");
                    return;
                }
                if (OnAnotherVolume(full, state, null))
                {
                    SetupDiagnostics.Info("Kept the record and backups of the installation in '" + full + "': " + root + " is another volume now than the one it was installed on.");
                    return;
                }
                RemoveRecordedShortcuts(full, state);
                HashSet<string> programFiles = ProgramFilePaths(state);
                string[] backups = new string[] { BackupRoot(full), LegacyBackupRoot(full) };
                foreach (string backup in backups)
                {
                    if (!SafeFiles.BackupDirectoryExists(backup)) continue;
                    string save = SafeFiles.RecoveryEntries(backup, folders: false, recursive: true)
                        .FirstOrDefault(file => LooksLikeSave(PathInBackup(backup, file)) && !IsBackedUpProgramFile(PathInBackup(backup, file), programFiles));
                    if (save != null)
                    {
                        SetupDiagnostics.Info("Kept the record and backups of the installation in '" + full + "', which is gone: '" + save + "' may be a save.");
                        return;
                    }
                }
                // A moved installation no longer has a restore action. Do
                // not retire its only copy of a known local modification.
                string preservedEdits = PreserveReplacedEdits(state, full);
                if (preservedEdits != null)
                    SetupDiagnostics.Info("Preserved local edits from the previous backup in '" + preservedEdits + "'.");
                if (state.HasUnidentifiedBackups)
                {
                    if (!state.BackupNeedsReview) RemoveNamedBackup(full, state.BackupDirectory);
                    SetupDiagnostics.Info("Kept unidentified backups of the installation in '" + full + "'.");
                    DeleteState(full);
                    return;
                }
                foreach (string backup in backups)
                {
                    if (!SafeFiles.BackupDirectoryExists(backup)) continue;
                    DeleteDirectory(backup, true);
                    SetupDiagnostics.Info("Removed the backups in '" + backup + "'.");
                    RemoveEmptyRecoveryDirectory(Path.GetDirectoryName(backup));
                }
                DeleteState(full);
                CleanupInstallerDataRoot();
                SetupDiagnostics.Info("Removed the record and backups of the installation in '" + full + "', which is gone.");
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not remove the record or backups of an installation that is gone: " + location, ex); }
        }

        // a file's path in an update's backup below the folder of that update
        // (BackupRoot\<time>\<path in the installation>)
        private static string PathInBackup(string backupRoot, string file)
        {
            string relative = file.Substring(backupRoot.Length).TrimStart('\\', '/');
            int slash = relative.IndexOfAny(new char[] { '\\', '/' });
            return slash < 0 ? relative : relative.Substring(slash + 1);
        }

        // the program's own files by their path in the installation: what the
        // record names as installed program files (no data, no marker) and
        // what this setup's packages ship
        private static HashSet<string> ProgramFilePaths(InstallState state)
        {
            HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            if (state != null && state.Files != null)
                foreach (InstallFileState file in state.Files)
                    if (!String.IsNullOrEmpty(file.Path) && !file.IsUserData && !file.IsPortableMarker && !IsMigrationDataPath(file.Path))
                        paths.Add(file.Path.Replace('/', '\\'));
            HashSet<string> payload = KnownPayloadPaths();
            if (payload != null)
                foreach (string path in payload)
                    if (!IsMigrationDataPath(path)) paths.Add(path.Replace('/', '\\'));
            return paths;
        }

        // a file of an update's backup (its path in the installation) that is
        // one of the program's files, or Python's cache of one of its .py
        // (plugins\x\__pycache__\saves.cpython-312.pyc for plugins\x\saves.py)
        internal static bool IsBackedUpProgramFile(string relative, HashSet<string> programFiles)
        {
            if (String.IsNullOrEmpty(relative) || programFiles == null || programFiles.Count == 0) return false;
            string path = relative.Replace('/', '\\').TrimStart('\\');
            if (programFiles.Contains(path)) return true;
            if (!IsPythonCache(path)) return false;
            string name = Path.GetFileName(path);
            int dot = name.IndexOf('.');
            if (dot <= 0) return false;
            string folder = Path.GetDirectoryName(Path.GetDirectoryName(path));
            string source = name.Substring(0, dot) + ".py";
            return programFiles.Contains(String.IsNullOrEmpty(folder) ? source : folder + "\\" + source);
        }

        // a shortcut a record names that the setup may delete: a .lnk in the
        // folders it makes shortcuts in (the desktops and Start menus), reached
        // without a link. The record is in the user's AppData, which the user's
        // programs can change: any other path in it is never deleted.
        internal static bool IsShortcutPlace(string shortcut)
        {
            try
            {
                if (String.IsNullOrWhiteSpace(shortcut) || !Path.IsPathRooted(shortcut) ||
                    !String.Equals(Path.GetExtension(shortcut), ".lnk", StringComparison.OrdinalIgnoreCase)) return false;
                string full = Path.GetFullPath(shortcut);
                foreach (Environment.SpecialFolder place in new Environment.SpecialFolder[] { Environment.SpecialFolder.DesktopDirectory,
                    Environment.SpecialFolder.StartMenu, Environment.SpecialFolder.CommonDesktopDirectory, Environment.SpecialFolder.CommonStartMenu })
                {
                    string folder = FolderPath(place);
                    if (String.IsNullOrWhiteSpace(folder)) continue;
                    string root = NormalizeCleanupDirectory(folder);
                    if (!IsPathWithinDirectory(full, root)) continue;
                    for (string directory = Path.GetDirectoryName(full); directory != null && directory.Length > root.Length; directory = Path.GetDirectoryName(directory))
                        if (Directory.Exists(directory) && (File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0) return false;
                    return true;
                }
                return false;
            }
            catch { return false; }
        }

        // the shortcuts the record of an installation that is gone names, when
        // they lead into its folder to something that isn't there any more
        private static void RemoveRecordedShortcuts(string full, InstallState state)
        {
            if (state == null || state.ShortcutPaths == null) return;
            bool removed = false;
            foreach (string shortcut in state.ShortcutPaths)
            {
                try
                {
                    if (!IsShortcutPlace(shortcut) || !File.Exists(shortcut)) continue;
                    string linkTarget = GetShortcutTarget(shortcut);
                    if (String.IsNullOrEmpty(linkTarget) || !IsPathWithinDirectory(linkTarget, full) || File.Exists(linkTarget) || Directory.Exists(linkTarget))
                    {
                        SetupDiagnostics.Info("Kept the shortcut '" + shortcut + "': it leads to '" + linkTarget + "', not into the folder that is gone.");
                        continue;
                    }
                    FileAttributes attributes = File.GetAttributes(shortcut);
                    if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(shortcut, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(shortcut);
                    removed = true;
                    SetupDiagnostics.Info("Removed the shortcut '" + shortcut + "' to '" + linkTarget + "', which is gone.");
                }
                catch (Exception ex) { SetupDiagnostics.Error("Could not remove the shortcut '" + shortcut + "' of an installation that is gone.", ex); }
            }
            if (removed) RemoveEmptyStartMenuFolders();
        }

        private static readonly HashSet<string> SaveExtensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            ".sl2", ".co2", ".ess", ".fos", ".lsv", ".sav", ".skse", ".f4se", ".obse", ".nvse", ".fose", ".mwse", ".bak"
        };

        // a file of a game's save, by its name or folder
        private static bool LooksLikeSave(string path)
        {
            return SaveExtensions.Contains(Path.GetExtension(path)) || path.IndexOf("save", StringComparison.OrdinalIgnoreCase) >= 0;
        }

        // the records of installations that are gone whose Windows entry
        // already went (an earlier run kept them, or an uninstall left them):
        // the same check and cleanup as RemoveGoneInstallationData
        private static void RemoveGoneInstallationRecords()
        {
            try
            {
                List<string> registered = RegisteredInstallLocationsAnyState();
                List<string> targets = new List<string>();
                foreach (string folder in new string[] { StateFolder, LegacyStateFolder })
                {
                    string records = Path.Combine(FolderPath(Environment.SpecialFolder.LocalApplicationData), folder, "state");
                    if (!SafeFiles.BackupDirectoryExists(records)) continue;
                    foreach (string record in SafeFiles.RecoveryEntries(records, folders: false))
                    {
                        if (!record.EndsWith(".json", StringComparison.OrdinalIgnoreCase)) continue;
                        try
                        {
                            // The file contains the authentication tag as well
                            // as the JSON. An unsigned record must never grant
                            // permission to delete an installation's backups.
                            string inventory = ReadInventory(record);
                            if (inventory == null) continue;
                            InstallState state = Json.Deserialize<InstallState>(inventory);
                            string target = state == null ? null : state.TargetDirectory;
                            // a record names the folder its file name is the key of
                            if (String.IsNullOrWhiteSpace(target) || state.Files == null || !Path.IsPathRooted(target) ||
                                !String.Equals(Path.GetFileNameWithoutExtension(record), TargetKey(target), StringComparison.OrdinalIgnoreCase) ||
                                registered.Exists(location => PathsEqual(location, target)) ||
                                targets.Exists(known => PathsEqual(known, target))) continue;
                            targets.Add(target);
                        }
                        catch { } // a record that can't be read says nothing: left as it is
                    }
                }
                foreach (string target in targets)
                    if (IsGoneInstallation(target)) RemoveGoneInstallationData(target);
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not look for the records of installations that are gone.", ex); }
        }

        // Windows' entries of MO2 Revamped (and of its earlier name, "MO2 Fork")
        // whose installation is gone (see IsGoneInstallation): an entry that
        // can only answer "file not found". Only this setup's own keys, which
        // carry the hash of the folder they name, so another program's entry
        // is never touched. Returns the folders whose entry went; a failure
        // goes to the log only.
        internal static List<string> RemoveOrphanUninstallEntries()
        {
            List<string> removed = new List<string>();
            // the records whose entry went before: only when Windows' list could
            // be read, so a folder still listed is never taken for one without entry
            bool listRead = false;
            try
            {
                using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
                {
                    foreach (string keyRoot in new string[] { UninstallKeyRoot, LegacyUninstallKeyRoot }.Distinct(StringComparer.OrdinalIgnoreCase))
                    {
                        using (RegistryKey uninstall = root.OpenSubKey(keyRoot.TrimEnd('\\'), true))
                        {
                            if (uninstall == null) continue;
                            foreach (string name in uninstall.GetSubKeyNames())
                            {
                                string prefix = name.StartsWith("MO2Revamped-", StringComparison.OrdinalIgnoreCase) ? "MO2Revamped-"
                                    : name.StartsWith("MO2ForkOptimizado-", StringComparison.OrdinalIgnoreCase) ? "MO2ForkOptimizado-" : null;
                                if (prefix == null) continue;
                                string location, serial;
                                using (RegistryKey entry = uninstall.OpenSubKey(name, false))
                                {
                                    location = entry == null ? null : Convert.ToString(entry.GetValue("InstallLocation"));
                                    serial = entry == null ? null : Convert.ToString(entry.GetValue("VolumeSerial"));
                                }
                                try
                                {
                                    if (String.IsNullOrWhiteSpace(location) || !Path.IsPathRooted(location) ||
                                        !String.Equals(name.Substring(prefix.Length), TargetKey(location), StringComparison.OrdinalIgnoreCase) ||
                                        !IsGoneInstallation(location, serial)) continue;
                                    DeleteRegistryTree(uninstall, name);
                                    removed.Add(location);
                                    SetupDiagnostics.Info("Removed Windows' uninstall entry '" + name + "': the installation in '" + location + "' is gone.");
                                    RemoveProtectedUninstallerIfUnlisted(location);
                                    RemoveGoneInstallationData(location);
                                }
                                catch (Exception ex) { SetupDiagnostics.Error("Could not check or remove the uninstall entry '" + name + "'.", ex); }
                            }
                        }
                    }
                }
                listRead = true;
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not look for uninstall entries of installations that are gone.", ex); }
            if (listRead)
            {
                RemoveGoneInstallationRecords();
                RemoveUnlistedProtectedUninstallers();
            }
            return removed;
        }

        private const string ProjectPage = "https://github.com/ArialSenki/MO2-Revamped";

        // uninstaller: the protected copy (see InstallProtectedUninstaller), which
        // names the installation it removes on its command line
        private static void RegisterUninstallEntry(string target, string packageVersion, long installedBytes, bool eldenRingOnly, string uninstaller)
        {
            string normalizedTarget = Path.GetFullPath(target).TrimEnd('\\');
            string displayName = ChooseDisplayName(normalizedTarget, eldenRingOnly);
            using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
            using (RegistryKey key = CreateRegistryKey(root, UninstallSubKey(normalizedTarget)))
            {
                if (key == null) throw new InvalidOperationException(InstallerText.T("Windows no pudo registrar la opción de desinstalación."));
                string executable = Path.Combine(normalizedTarget, "ModOrganizer.exe");
                string uninstall = "\"" + uninstaller + "\" --uninstall \"" + normalizedTarget + "\"";
                key.SetValue("DisplayName", displayName, RegistryValueKind.String);
                key.SetValue("DisplayVersion", packageVersion, RegistryValueKind.String);
                key.SetValue("Publisher", "ArialSenki", RegistryValueKind.String);
                key.SetValue("InstallLocation", normalizedTarget, RegistryValueKind.String);
                // the volume it is on (see IsGoneInstallation)
                string serial = VolumeSerial(normalizedTarget);
                if (!String.IsNullOrEmpty(serial)) key.SetValue("VolumeSerial", serial, RegistryValueKind.String);
                key.SetValue("DisplayIcon", executable + ",0", RegistryValueKind.String);
                key.SetValue("UninstallString", uninstall, RegistryValueKind.String);
                // the default choice: the program goes, the mods and data stay
                key.SetValue("QuietUninstallString", uninstall + " /S", RegistryValueKind.String);
                key.SetValue("URLInfoAbout", ProjectPage, RegistryValueKind.String);
                key.SetValue("HelpLink", ProjectPage + "/issues", RegistryValueKind.String);
                key.SetValue("URLUpdateInfo", ProjectPage + "/releases", RegistryValueKind.String);
                int major, minor;
                if (TryReadMajorMinor(packageVersion, out major, out minor))
                {
                    key.SetValue("VersionMajor", major, RegistryValueKind.DWord);
                    key.SetValue("VersionMinor", minor, RegistryValueKind.DWord);
                }
                // the uninstaller carries no program files to repair with: a
                // repair is the setup's Update with the same version
                key.SetValue("NoModify", 1, RegistryValueKind.DWord);
                key.SetValue("NoRepair", 1, RegistryValueKind.DWord);
                key.SetValue("EstimatedSize", (int)Math.Min(Int32.MaxValue, installedBytes / 1024), RegistryValueKind.DWord);
                // the date of the first installation, kept by updates
                string installDate = Convert.ToString(key.GetValue("InstallDate"));
                if (String.IsNullOrWhiteSpace(installDate))
                    key.SetValue("InstallDate", DateTime.Now.ToString("yyyyMMdd"), RegistryValueKind.String);
            }
            try
            {
                using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
                using (RegistryKey legacy = root.OpenSubKey(LegacyUninstallSubKey(normalizedTarget), false))
                {
                    if (legacy != null && PathsEqual(Convert.ToString(legacy.GetValue("InstallLocation")), normalizedTarget))
                        DeleteRegistryTree(root, LegacyUninstallSubKey(normalizedTarget));
                }
            }
            catch { }
        }

        // "MO2 Revamped" for the first installation, and a name that tells
        // the others apart in Installed apps; an entry keeps the name it has
        private static string ChooseDisplayName(string normalizedTarget, bool eldenRingOnly)
        {
            string preferred = eldenRingOnly ? "MO2 Revamped – Elden Ring isolated" : "MO2 Revamped";
            List<string> takenByOthers = new List<string>();
            try
            {
                using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
                using (RegistryKey uninstall = root.OpenSubKey(UninstallKeyRoot.TrimEnd('\\'), false))
                {
                    if (uninstall != null)
                        foreach (string name in uninstall.GetSubKeyNames())
                        {
                            if (!name.StartsWith("MO2Revamped-", StringComparison.OrdinalIgnoreCase)) continue;
                            using (RegistryKey entry = uninstall.OpenSubKey(name, false))
                            {
                                if (entry == null) continue;
                                string location = Convert.ToString(entry.GetValue("InstallLocation"));
                                string displayName = Convert.ToString(entry.GetValue("DisplayName"));
                                if (PathsEqual(location, normalizedTarget))
                                {
                                    // the bare old name of a second installation is renamed below
                                    if (!String.IsNullOrWhiteSpace(displayName) && displayName.StartsWith("MO2 Revamped", StringComparison.Ordinal) &&
                                        !String.Equals(displayName, "MO2 Revamped", StringComparison.Ordinal))
                                        return displayName;
                                    continue;
                                }
                                if (!String.IsNullOrWhiteSpace(displayName)) takenByOthers.Add(displayName);
                            }
                        }
                }
            }
            catch { }
            if (!takenByOthers.Contains(preferred)) return preferred;
            return preferred + " (" + normalizedTarget + ")";
        }

        private static bool TryReadMajorMinor(string version, out int major, out int minor)
        {
            major = minor = 0;
            if (String.IsNullOrWhiteSpace(version)) return false;
            string[] parts = version.Split('-')[0].Split('.');
            return parts.Length >= 2 && Int32.TryParse(parts[0], out major) && Int32.TryParse(parts[1], out minor);
        }

        // -1, 0 or 1 for two release names such as 1.1.0-beta.8 and 1.1.0:
        // numbers first, then a release beats its pre-releases, which compare
        // part by part (beta.10 after beta.9)
        internal static int CompareReleaseVersions(string left, string right)
        {
            string[] a = (left ?? "").Trim().TrimStart('v', 'V').Split(new char[] { '-' }, 2);
            string[] b = (right ?? "").Trim().TrimStart('v', 'V').Split(new char[] { '-' }, 2);
            int result = CompareDotted(a[0], b[0], true);
            if (result != 0) return result;
            bool aPre = a.Length > 1 && a[1].Length > 0, bPre = b.Length > 1 && b[1].Length > 0;
            if (aPre != bPre) return aPre ? -1 : 1;
            return aPre ? CompareDotted(a[1], b[1], false) : 0;
        }

        private static int CompareDotted(string left, string right, bool padNumbers)
        {
            string[] a = left.Split('.'), b = right.Split('.');
            int count = Math.Max(a.Length, b.Length);
            for (int i = 0; i < count; i++)
            {
                string x = i < a.Length ? a[i] : (padNumbers ? "0" : null);
                string y = i < b.Length ? b[i] : (padNumbers ? "0" : null);
                if (x == null) return -1;
                if (y == null) return 1;
                long nx, ny;
                bool xNumber = Int64.TryParse(x, out nx), yNumber = Int64.TryParse(y, out ny);
                int part = xNumber && yNumber ? nx.CompareTo(ny)
                    : xNumber != yNumber ? (xNumber ? -1 : 1)
                    : String.Compare(x, y, StringComparison.OrdinalIgnoreCase);
                if (part != 0) return part < 0 ? -1 : 1;
            }
            return 0;
        }

        // A rollback with no known version must not read the discarded
        // release back from Windows if the registry could not be updated.
        // Old records without this marker retain the usual registry fallback.
        private static string KnownReleaseVersion(string target, InstallState state, bool completedOnly)
        {
            if (state != null)
            {
                if (!String.IsNullOrWhiteSpace(state.Version) &&
                    (!completedOnly || String.Equals(state.Status, "Completed", StringComparison.OrdinalIgnoreCase)))
                    return state.Version;
                if (state.RestoredVersionUnknown) return null;
            }
            return RegisteredDisplayVersion(target);
        }

        internal static string InstalledReleaseVersion(string target)
        {
            return KnownReleaseVersion(target, LoadState(target), false) ?? "";
        }

        private static string RegisteredDisplayVersion(string target)
        {
            try
            {
                string normalizedTarget = Path.GetFullPath(target).TrimEnd('\\');
                using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
                using (RegistryKey key = root.OpenSubKey(UninstallSubKey(normalizedTarget), false))
                {
                    if (key == null || !PathsEqual(Convert.ToString(key.GetValue("InstallLocation")), normalizedTarget)) return null;
                    string version = Convert.ToString(key.GetValue("DisplayVersion"));
                    return String.IsNullOrWhiteSpace(version) ? null : version;
                }
            }
            catch { return null; }
        }

        private static bool RestoreRegisteredDisplayVersion(string target, string version)
        {
            string normalizedTarget = Path.GetFullPath(target).TrimEnd('\\');
            using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
            using (RegistryKey key = root.OpenSubKey(UninstallSubKey(normalizedTarget), true))
            {
                if (key == null || !PathsEqual(Convert.ToString(key.GetValue("InstallLocation")), normalizedTarget)) return false;
                Changing("registry", key.Name);
                if (String.IsNullOrWhiteSpace(version)) key.DeleteValue("DisplayVersion", false);
                else key.SetValue("DisplayVersion", version, RegistryValueKind.String);
                int major, minor;
                if (TryReadMajorMinor(version, out major, out minor))
                {
                    key.SetValue("VersionMajor", major, RegistryValueKind.DWord);
                    key.SetValue("VersionMinor", minor, RegistryValueKind.DWord);
                }
                else
                {
                    key.DeleteValue("VersionMajor", false);
                    key.DeleteValue("VersionMinor", false);
                }
                return true;
            }
        }

        // the other standard installations Windows lists: they share the
        // instances in AppData\Local\MO2 Revamped with this one
        internal static List<string> OtherStandardInstallations(string target)
        {
            List<string> others = new List<string>();
            foreach (string location in RegisteredInstallLocations())
                if (!PathsEqual(location, target) && UsesRevampedGlobalData(location)) others.Add(location);
            return others;
        }

        internal static List<string> RegisteredInstallLocations()
        {
            return RegisteredInstallLocationsAnyState().Where(location => IsRevampedInstallation(location)).ToList();
        }

        // every folder an entry of this setup in Windows names, whatever is
        // in it now
        private static List<string> RegisteredInstallLocationsAnyState()
        {
            List<string> locations = new List<string>();
            try
            {
                using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
                using (RegistryKey uninstall = root.OpenSubKey(UninstallKeyRoot.TrimEnd('\\'), false))
                {
                    if (uninstall == null) return locations;
                    foreach (string name in uninstall.GetSubKeyNames())
                    {
                        if (!name.StartsWith("MO2Revamped-", StringComparison.OrdinalIgnoreCase) &&
                            !name.StartsWith("MO2ForkOptimizado-", StringComparison.OrdinalIgnoreCase)) continue;
                        using (RegistryKey entry = uninstall.OpenSubKey(name, false))
                        {
                            string location = entry == null ? null : Convert.ToString(entry.GetValue("InstallLocation"));
                            if (String.IsNullOrWhiteSpace(location)) continue;
                            if (!locations.Exists(existing => PathsEqual(existing, location))) locations.Add(location);
                        }
                    }
                }
            }
            catch { }
            return locations;
        }

        private static string RemoveUninstallEntry(string target)
        {
            bool removed;
            return RemoveUninstallEntry(target, out removed);
        }

        private static string RemoveUninstallEntry(string target, out bool removed)
        {
            removed = false;
            string[] subKeys = new string[] { UninstallSubKey(target), LegacyUninstallSubKey(target) };
            try
            {
                using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
                {
                    foreach (string subKey in subKeys)
                    {
                        using (RegistryKey key = root.OpenSubKey(subKey, false))
                        {
                            if (key == null) continue;
                            string registeredPath = Convert.ToString(key.GetValue("InstallLocation"));
                            if (!PathsEqual(registeredPath, target))
                                return InstallerText.T("La entrada de desinstalación no coincidía con esta carpeta.");
                        }
                        try { DeleteRegistryTree(root, subKey); removed = true; }
                        catch (ArgumentException) { } // cov-exclude: only when the key goes away between being opened just above and deleted
                    }
                }
                RemoveProtectedUninstallerIfUnlisted(target);
                return null;
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not remove the uninstall registry entry for '" + target + "'.", ex);
                return InstallerText.T("No se pudo quitar la entrada de desinstalación: ") + ex.Message;
            }
        }

        private static List<string> RemoveMo2UninstallEntriesForTarget(string target)
        {
            List<string> notes = new List<string>();
            string normalizedTarget;
            try { normalizedTarget = Path.GetFullPath(target).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar); }
            catch { return notes; }
#if INSTALLER_TEST
            string[] uninstallRootPaths = new string[] {
                "Software\\MO2 Revamped Installer Test\\Uninstall",
                "Software\\MO2 Revamped Installer Test\\LegacyUninstall",
                "Software\\MO2 Fork Installer Test\\Uninstall",
                "Software\\MO2 Fork Installer Test\\LegacyUninstall"
            };
            RegistryHive[] hives = new RegistryHive[] { RegistryHive.CurrentUser };
            RegistryView[] views = new RegistryView[] { RegistryView.Registry64 };
#else
            string[] uninstallRootPaths = new string[] { "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall" };
            RegistryHive[] hives = new RegistryHive[] { RegistryHive.CurrentUser, RegistryHive.LocalMachine };
            RegistryView[] views = new RegistryView[] { RegistryView.Registry64, RegistryView.Registry32 };
#endif
            foreach (RegistryHive hive in hives)
            {
                foreach (RegistryView view in views)
                {
                    foreach (string uninstallRootPath in uninstallRootPaths)
                    {
                        try
                        {
                            using (RegistryKey baseKey = RegistryBase(hive, view))
                            using (RegistryKey uninstallRoot = baseKey.OpenSubKey(uninstallRootPath, true))
                            {
                                if (uninstallRoot == null) continue;
                                foreach (string subKeyName in uninstallRoot.GetSubKeyNames())
                                {
                                    bool matches = false;
                                    using (RegistryKey entry = uninstallRoot.OpenSubKey(subKeyName, false))
                                    {
                                        if (entry == null) continue;
                                        string displayName = Convert.ToString(entry.GetValue("DisplayName")) ?? "";
                                        string installLocation = Convert.ToString(entry.GetValue("InstallLocation")) ?? "";
                                        string uninstallCommand = Convert.ToString(entry.GetValue("UninstallString")) ?? "";
                                        bool knownMo2Name = displayName.IndexOf("Mod Organizer", StringComparison.OrdinalIgnoreCase) >= 0 ||
                                            displayName.IndexOf("MO2 Revamped", StringComparison.OrdinalIgnoreCase) >= 0 ||
                                            displayName.IndexOf("MO2 Fork", StringComparison.OrdinalIgnoreCase) >= 0;
                                        matches = knownMo2Name &&
                                            (PathsEqual(installLocation, normalizedTarget) || UninstallCommandTargetsDirectory(uninstallCommand, normalizedTarget));
                                    }
                                    if (!matches) continue;
                                    try { DeleteRegistryTree(uninstallRoot, subKeyName); }
                                    catch (Exception ex)
                                    {
                                        SetupDiagnostics.Error("Could not remove MO2 uninstall registry entry '" + subKeyName + "'.", ex);
                                        notes.Add(InstallerText.T("entrada de MO2 ") + subKeyName + " (" + ex.Message + ")");
                                    }
                                }
                            }
                        }
                        catch
                        {
                            // Registry views can be unavailable on older Windows builds.
                        }
                    }
                }
            }
            RemoveProtectedUninstallerIfUnlisted(normalizedTarget);
            return notes;
        }

        // ---- the uninstaller Windows' entry runs, as administrator
        // The installation's own unins000.exe is in a folder its user can
        // change (see RestrictInstallFolder): with an administrator's password at
        // the elevation prompt, a file put there would run as that administrator.
        // Windows' entry runs a copy in Program Files\MO2 Revamped Setup\
        // Uninstallers\<TargetKey>, which only administrators, SYSTEM and
        // TrustedInstaller can change; the copy goes when the entry goes.
        internal const string ProtectedUninstallersFolderName = "Uninstallers";

        // Program Files\MO2 Revamped Setup\Uninstallers, or null when Windows
        // doesn't say where Program Files is
        internal static string ProtectedUninstallersRoot()
        {
            try
            {
                string programFiles = FolderPath(Environment.SpecialFolder.ProgramFiles);
                if (String.IsNullOrWhiteSpace(programFiles) || !Path.IsPathRooted(programFiles)) return null;
                return Path.Combine(NormalizeCleanupDirectory(programFiles), "MO2 Revamped Setup", ProtectedUninstallersFolderName);
            }
            catch { return null; }
        }

        internal static string ProtectedUninstallerPath(string target)
        {
            string root = ProtectedUninstallersRoot();
            return root == null ? null : Path.Combine(root, TargetKey(target), UninstallerFileName);
        }

        // a file of the protected uninstallers' folder (the one running, say)
        internal static bool IsProtectedUninstaller(string path)
        {
            string root = ProtectedUninstallersRoot();
            return root != null && !String.IsNullOrEmpty(path) && IsPathWithinDirectory(path, root);
        }

        // The copy is made from the unins000.exe just installed and checked
        // against the package's list, so a file the user put in the
        // installation meanwhile is never taken. Returns its path; throws,
        // saying why, when it can't be made safely (no entry is then written).
        private static string InstallProtectedUninstaller(string target, PayloadManifest manifest)
        {
            try
            {
                PayloadFile shipped = manifest == null || manifest.Files == null ? null : manifest.Files.FirstOrDefault(file => file != null &&
                    String.Equals((file.Path ?? "").Replace('/', '\\'), UninstallerFileName, StringComparison.OrdinalIgnoreCase));
                if (shipped == null || String.IsNullOrEmpty(shipped.Sha256))
                    throw new InvalidOperationException(UninstallerFileName + " is not in the package");
                // Wine prefixes are per user and Program Files has no Windows
                // administrator ACL. Only register this local copy in HKCU.
                if (WineHost.NativeWine)
                {
                    string local = SafeCombine(target, UninstallerFileName);
                    if (!HashEquals(HashFile(local), shipped.Sha256))
                        throw new InvalidOperationException(local + " is not the package's");
                    return local;
                }
                string executable = ProtectedUninstallerPath(target);
                if (executable == null) throw new InvalidOperationException("Program Files is unknown");
                string problem = PrepareProtectedFolder(Path.GetDirectoryName(executable));
                if (problem != null) throw new InvalidOperationException(problem);
                string temporary = executable + ".mo2setup.tmp";
                if (File.Exists(temporary)) DeleteFile(temporary);
                CopyFile(SafeCombine(target, UninstallerFileName), temporary, false);
                if (!HashEquals(HashFile(temporary), shipped.Sha256))
                {
                    DeleteFile(temporary);
                    throw new InvalidOperationException(Path.Combine(target, UninstallerFileName) + " is not the package's");
                }
                if (File.Exists(executable))
                {
                    FileAttributes attributes = File.GetAttributes(executable);
                    if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(executable, attributes & ~FileAttributes.ReadOnly);
                    DeleteFile(executable);
                }
                MoveFile(temporary, executable);
                string others = ChangeableByOthers(executable);
                if (others != null) throw new InvalidOperationException(executable + " (" + others + ")");
                SetupDiagnostics.Info("Windows' entry runs the protected uninstaller '" + executable + "'.");
                return executable;
            }
            catch (Exception error)
            {
                throw new InvalidOperationException(String.Format(InstallerText.T("no se pudo guardar una copia protegida del desinstalador en Program Files ({0})"), error.Message), error);
            }
        }

        // the folder for a protected uninstaller, made (with the folders between
        // Program Files and it), and why it isn't safe, or null: none of them
        // may be a link, and none (Program Files included) may be owned or
        // changeable by anyone but administrators, SYSTEM and TrustedInstaller.
        // Never repair a writable folder in place. Changing the ACL would
        // leave existing write handles and untrusted contents intact.
        internal static string PrepareProtectedFolder(string folder)
        {
            using (SafeFiles.Staging locks = new SafeFiles.Staging())
                return HoldProtectedFolder(locks, folder, true);
        }

        internal static string HoldProtectedFolder(SafeFiles.Staging locks, string folder, bool create, bool allowRead = true)
        {
            string programFiles = FolderPath(Environment.SpecialFolder.ProgramFiles);
            if (String.IsNullOrWhiteSpace(programFiles) || !Path.IsPathRooted(programFiles)) return "Program Files is unknown";
            programFiles = NormalizeCleanupDirectory(programFiles);
            string full = NormalizeCleanupDirectory(folder);
            if (!IsPathWithinDirectory(full, programFiles)) return full + " is not in " + programFiles;
            List<string> chain = new List<string>();
            for (string current = full; !PathsEqual(current, programFiles); current = Path.GetDirectoryName(current)) chain.Insert(0, current);
            chain.Insert(0, programFiles);
            try
            {
                foreach (string directory in chain)
                {
                    bool canCreate = create && !PathsEqual(directory, programFiles);
                    if (canCreate) Changing("write", directory);
                    if (File.Exists(directory)) return directory + " is a file";
                    try { locks.HoldFolder(directory, canCreate ? ProtectedFolderSecurity(allowRead) : null); }
                    catch (DirectoryNotFoundException) { return directory + " is missing"; }
                    string others = ChangeableByOthers(directory);
                    if (others != null) return directory + " (" + others + ")";
                }
            }
            catch (LinkRefusedException link) { return link.Message; }
            return null;
        }

        // Set the owner explicitly even on a system where the elevated
        // account, rather than Administrators, would own a new file.
        internal static DirectorySecurity ProtectedFolderSecurity(bool allowRead = true)
        {
            DirectorySecurity security = new DirectorySecurity();
            ProtectNewObject(security, InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit, allowRead);
            return security;
        }

        internal static byte[] ProtectedFileSecurity(bool allowRead)
        {
            FileSecurity security = new FileSecurity();
            ProtectNewObject(security, InheritanceFlags.None, allowRead);
            return security.GetSecurityDescriptorBinaryForm();
        }

        private static void ProtectNewObject(FileSystemSecurity security, InheritanceFlags inherited, bool allowRead)
        {
            security.SetAccessRuleProtection(true, false);
            security.SetOwner(new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null));
            foreach (WellKnownSidType account in new WellKnownSidType[] { WellKnownSidType.BuiltinAdministratorsSid, WellKnownSidType.LocalSystemSid })
                security.AddAccessRule(new FileSystemAccessRule(new SecurityIdentifier(account, null), FileSystemRights.FullControl, inherited, PropagationFlags.None, AccessControlType.Allow));
            if (allowRead)
                security.AddAccessRule(new FileSystemAccessRule(new SecurityIdentifier(WellKnownSidType.BuiltinUsersSid, null), FileSystemRights.ReadAndExecute, inherited, PropagationFlags.None, AccessControlType.Allow));
        }

        private const string TrustedInstallerSid = "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";

        // what lets an account change a file or folder, or what a folder holds:
        // write and append (add files and folders), extended attributes and
        // attributes, delete, delete inside, permissions, ownership, and the
        // generic all and write
        private const int ChangeRights = 0x2 | 0x4 | 0x10 | 0x40 | 0x100 | 0x10000 | 0x40000 | 0x80000 | 0x10000000 | 0x40000000;

        private static bool TrustedAccount(SecurityIdentifier account, bool asRule)
        {
            if (account.IsWellKnown(WellKnownSidType.BuiltinAdministratorsSid) || account.IsWellKnown(WellKnownSidType.LocalSystemSid) ||
                String.Equals(account.Value, TrustedInstallerSid, StringComparison.OrdinalIgnoreCase)) return true;
            // CREATOR OWNER and OWNER RIGHTS stand for the owner, checked on its own
            return asRule && (account.IsWellKnown(WellKnownSidType.CreatorOwnerSid) || String.Equals(account.Value, "S-1-3-4", StringComparison.Ordinal));
        }

        // the account other than administrators, SYSTEM and TrustedInstaller that
        // owns this file or folder or may change it, or null
        internal static string ChangeableByOthers(string path)
        {
            FileSystemSecurity security = Directory.Exists(path)
                ? (FileSystemSecurity)Directory.GetAccessControl(path, AccessControlSections.Owner | AccessControlSections.Access)
                : File.GetAccessControl(path, AccessControlSections.Owner | AccessControlSections.Access);
            SecurityIdentifier owner = security.GetOwner(typeof(SecurityIdentifier)) as SecurityIdentifier;
            if (owner == null) return "no owner";
            if (!TrustedAccount(owner, false)) return "owner " + owner.Value;
            if (new RawSecurityDescriptor(security.GetSecurityDescriptorBinaryForm(), 0).DiscretionaryAcl == null)
                return "no access restrictions";
            foreach (FileSystemAccessRule rule in security.GetAccessRules(true, true, typeof(SecurityIdentifier)))
            {
                if (rule.AccessControlType != AccessControlType.Allow || (rule.PropagationFlags & PropagationFlags.InheritOnly) != 0) continue;
                SecurityIdentifier account = rule.IdentityReference as SecurityIdentifier;
                if (account != null && TrustedAccount(account, true)) continue;
                if (((int)rule.FileSystemRights & ChangeRights) != 0) return rule.IdentityReference.Value + " may change it";
            }
            return null;
        }

        private static bool HasOwnUninstallEntry(string key)
        {
            using (RegistryKey root = RegistryBase(UninstallHive, RegistryView.Registry64))
            using (RegistryKey entry = root.OpenSubKey(UninstallKeyRoot + "MO2Revamped-" + key, false))
                return entry != null;
        }

        // the protected copy of an installation's uninstaller once Windows has
        // no entry of this setup for it (an entry left behind still runs it);
        // a failure goes to the log, and the next setup tries again
        private static void RemoveProtectedUninstallerIfUnlisted(string target)
        {
            try
            {
                if (WineHost.NativeWine) return;
                string executable = ProtectedUninstallerPath(target);
                if (executable == null) return;
                string folder = Path.GetDirectoryName(executable);
                if (!Directory.Exists(folder) || HasOwnUninstallEntry(Path.GetFileName(folder))) return;
                RemoveProtectedUninstallerFolder(folder);
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not remove the protected uninstaller of '" + target + "'.", ex); }
        }

        // A running image can be renamed on its own volume. Retire only our
        // own unregistered copy into a unique, administrator-only work folder.
        // The helper must never target the reusable installation path.
        private static bool RetireProtectedImage(string running, string folder)
        {
            if (WineHost.NativeWine || !InstallerBackend.IsElevated() ||
                !PathsEqual(running, Application.ExecutablePath) ||
                !PathsEqual(running, Path.Combine(folder, UninstallerFileName)) ||
                !PathsEqual(Path.GetDirectoryName(folder), ProtectedUninstallersRoot()) ||
                HasOwnUninstallEntry(Path.GetFileName(folder))) return false;
            SafeFiles.CheckPath(running);
            if (ChangeableByOthers(folder) != null || ChangeableByOthers(running) != null) return false;
            string work = InstallerBackend.CreateWorkFolder();
            string retired = Path.Combine(work, "retired-uninstaller.exe");
            if (!InstallerBackend.ScheduleExtractionCleanup(work, Process.GetCurrentProcess().Id))
            {
                Directory.Delete(work, false);
                return false;
            }
            Changing("delete", running);
            Changing("write", retired);
            File.Move(running, retired);
            SetupDiagnostics.Info("Retired the protected uninstaller into " + work);
            Directory.Delete(folder, false);
            return true;
        }

        private static void RemoveProtectedUninstallerFolder(string folder)
        {
            string root = ProtectedUninstallersRoot();
            if ((File.GetAttributes(folder) & FileAttributes.ReparsePoint) != 0)
            {
                DeleteFolderLink(folder);
                SetupDiagnostics.Info("Removed the link '" + folder + "' among the protected uninstallers.");
                return;
            }
            string running = RunningUninstaller();
            if (IsPathWithinDirectory(running, folder) && File.Exists(running))
            {
                if (RetireProtectedImage(running, folder)) return;
                if (ScheduleRunningUninstaller(running, null, folder, root))
                    SetupDiagnostics.Info("The protected uninstaller '" + running + "' runs this uninstall; it goes once it ends.");
                else
                    SetupDiagnostics.Info("WARNING: the protected uninstaller '" + running + "' runs this uninstall and its removal could not be scheduled; the next setup removes it.");
                return;
            }
            foreach (string entry in Directory.GetFileSystemEntries(folder))
            {
                FileAttributes attributes = File.GetAttributes(entry);
                if ((attributes & FileAttributes.Directory) != 0)
                {
                    if ((attributes & FileAttributes.ReparsePoint) != 0) DeleteFolderLink(entry);
                    else DeleteDirectory(entry, true);
                    continue;
                }
                if ((attributes & FileAttributes.ReadOnly) != 0) SetAttributes(entry, attributes & ~FileAttributes.ReadOnly);
                DeleteFile(entry);
            }
            DeleteDirectory(folder, false);
            SetupDiagnostics.Info("Removed the protected uninstaller in '" + folder + "'.");
            try { if (root != null && Directory.Exists(root) && Directory.GetFileSystemEntries(root).Length == 0) DeleteDirectory(root, false); }
            catch { } // cov-exclude: only when another setup writes there at the same moment
        }

        // the protected uninstallers Windows no longer lists (an uninstall by an
        // earlier setup, an entry deleted by hand, a removal that failed), never
        // one whose installation another setup is working on right now (it
        // holds that installation's lock while it makes the copy and its entry)
        private static void RemoveUnlistedProtectedUninstallers()
        {
            try
            {
                string root = ProtectedUninstallersRoot();
                if (root == null || !Directory.Exists(root) || (File.GetAttributes(root) & FileAttributes.ReparsePoint) != 0) return;
                foreach (string folder in Directory.GetDirectories(root))
                {
                    string key = Path.GetFileName(folder);
                    if (key.Length != 32 || !key.All(Uri.IsHexDigit)) continue;
                    try
                    {
                        using (System.Threading.Mutex gate = TargetGate(key))
                        {
                            bool owned;
                            try { owned = gate.WaitOne(0); }
                            catch (System.Threading.AbandonedMutexException) { owned = true; } // cov-exclude: only when a setup was killed while holding it
                            if (!owned) continue;
                            try { if (!HasOwnUninstallEntry(key)) RemoveProtectedUninstallerFolder(folder); }
                            finally { gate.ReleaseMutex(); }
                        }
                    }
                    catch (Exception ex) { SetupDiagnostics.Error("Could not check or remove the protected uninstaller in '" + folder + "'.", ex); }
                }
            }
            catch (Exception ex) { SetupDiagnostics.Error("Could not look for protected uninstallers Windows no longer lists.", ex); }
        }

        private static bool UninstallCommandTargetsDirectory(string command, string target)
        {
            if (String.IsNullOrWhiteSpace(command)) return false;
            string trimmed = command.Trim();
            string executable;
            if (trimmed.StartsWith("\"", StringComparison.Ordinal))
            {
                int endQuote = trimmed.IndexOf('"', 1);
                if (endQuote <= 1) return false;
                executable = trimmed.Substring(1, endQuote - 1);
            }
            else
            {
                int firstSpace = trimmed.IndexOf(' ');
                executable = firstSpace < 0 ? trimmed : trimmed.Substring(0, firstSpace);
            }
            try
            {
                string fullExecutable = Path.GetFullPath(executable);
                return PathsEqual(Path.GetDirectoryName(fullExecutable), target);
            }
            catch { return false; }
        }

        // PyQt6's type stubs and 2.5.2's PyQt 6.7.1 modules that the build no
        // longer makes (their Qt libraries aren't shipped), and the .pyc of the
        // single-file plugins in plugins\, which MO2 evaluates from source
        private static readonly string[] ObsoletePyQtModules =
        {
            "QAxContainer", "QtBluetooth", "QtMultimedia", "QtMultimediaWidgets", "QtNfc", "QtPdf",
            "QtPdfWidgets", "QtQuick3D", "QtRemoteObjects", "QtSensors", "QtSerialPort",
            "QtSpatialAudio", "QtTextToSpeech"
        };

        private static readonly string[] ObsoleteOmodLibraries =
        {
            "OMODFramework.dll", "OMODFramework.Scripting.dll", "RtfPipe.dll",
            "ICSharpCode.SharpZipLib.dll", "System.Drawing.Common.dll"
        };

        // Original FOMOD builds and pre-isolation Revamped builds. Never
        // infer ownership from a plugin's filename, version or Qt ID alone.
        private static readonly HashSet<string> LegacyFomodHashes = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "AA47047B9BA16A8F2F8844F297AF449A0ABA20DF790631FF4588A57AAB2E967D",
            "EAEACD78C9853DAB4656CB7F1869F0072068820E4FAF10E25A6B01B765526E2E",
            "FED89CAF613DB4071FD9AA973360199C9797F9681A850F36C816A74100424D1C",
            "E2AC46D1FB13962FE6F2BEBF3E2628CA06BE483A3B5496B83D5D83C91459C58A"
        };

        private static List<string> ObsoleteProgramFiles(string target)
        {
            List<string> found = new List<string>();
            string pyqt = Path.Combine(target, @"plugins\plugin_python\libs\PyQt6");
            if (Directory.Exists(pyqt))
            {
                foreach (string file in Directory.GetFiles(pyqt, "*.pyi"))
                    found.Add(@"plugins\plugin_python\libs\PyQt6\" + Path.GetFileName(file));
                foreach (string module in ObsoletePyQtModules)
                    if (File.Exists(Path.Combine(pyqt, module + ".pyd")))
                        found.Add(@"plugins\plugin_python\libs\PyQt6\" + module + ".pyd");
            }
            // the OMOD installer's .NET libraries moved to installer_omod\dotnet\
            // with it; its stand-in is installer_omod\installer_omod.dll
            foreach (string library in ObsoleteOmodLibraries)
                if (File.Exists(Path.Combine(target, @"plugins\installer_omod\" + library)))
                    found.Add(@"plugins\installer_omod\" + library);
            // Qt's OpenSSL backend, which releases before 1.1.0-beta.20 shipped: with it
            // Qt took OpenSSL over Windows' own TLS (signing in to Nexus failed, MO 2403)
            if (File.Exists(Path.Combine(target, @"dlls\tls\qopensslbackend.dll")))
                found.Add(@"dlls\tls\qopensslbackend.dll");
            string rootCache = Path.Combine(target, @"plugins\__pycache__");
            if (Directory.Exists(rootCache))
                foreach (string file in Directory.GetFiles(rootCache, "*.pyc"))
                    found.Add(@"plugins\__pycache__\" + Path.GetFileName(file));
            return found;
        }

        internal static string SafeCombine(string root, string relative)
        {
            if (!IsSafeRelativePath(relative)) throw new InvalidOperationException(InstallerText.T("Ruta de archivo no válida: ") + relative);
            string fullRoot = Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            string full = Path.GetFullPath(Path.Combine(fullRoot, relative.Replace('/', '\\')));
            if (!full.StartsWith(fullRoot, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException(InstallerText.T("La ruta de archivo sale de su carpeta: ") + relative); // cov-exclude: every part made of dots or spaces is refused before, so a relative path can't climb out of the folder
            // a junction or link inside the folder would carry the write or the
            // deletion somewhere else
            for (string directory = Path.GetDirectoryName(full);
                 directory != null && directory.Length >= fullRoot.Length;
                 directory = Path.GetDirectoryName(directory))
            {
                if (Directory.Exists(directory) && (File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidOperationException(InstallerText.T("La ruta de archivo sale de su carpeta: ") + relative);
            }
            return full;
        }

        private static bool IsSafeRelativePath(string path)
        {
            if (String.IsNullOrWhiteSpace(path) || Path.IsPathRooted(path)) return false;
            string normalized = path.Replace('/', '\\');
            string[] parts = normalized.Split('\\');
            foreach (string part in parts)
                // only dots and spaces (".. "): Windows may take it for the
                // parent, and with long paths on .NET no longer folds it
                if (part.Length == 0 || part.Trim(' ', '.').Length == 0 || part.IndexOf(':') >= 0) return false;
            return true;
        }

        private static string HashFile(string path)
        {
            return InputHash(path);
        }

        private static string HashBytes(byte[] bytes)
        {
            using (SHA256 sha = SHA256.Create()) return BytesToHex(sha.ComputeHash(bytes));
        }

        private static string BytesToHex(byte[] bytes)
        {
            StringBuilder output = new StringBuilder(bytes.Length * 2);
            for (int i = 0; i < bytes.Length; i++) output.Append(bytes[i].ToString("X2"));
            return output.ToString();
        }

        private static bool HashEquals(string a, string b)
        {
            return !String.IsNullOrEmpty(a) && !String.IsNullOrEmpty(b) && String.Equals(a, b, StringComparison.OrdinalIgnoreCase);
        }

        private static bool PathsEqual(string a, string b)
        {
            if (String.IsNullOrEmpty(a) || String.IsNullOrEmpty(b)) return false;
            try
            {
                return String.Equals(Path.GetFullPath(a).TrimEnd('\\'), Path.GetFullPath(b).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);
            }
            catch { return false; }
        }

        private static string FormatBytes(long value)
        {
            return String.Format("{0:0.0} GB", value / 1073741824.0);
        }

        private static void Report(BackgroundWorker worker, int percent, string message)
        {
            SetupDiagnostics.Progress(percent, message);
            if (worker != null && worker.WorkerReportsProgress)
                worker.ReportProgress(Math.Max(0, Math.Min(100, percent)), message);
        }

        private sealed class CopyEntry
        {
            public string Expected;
            public string SourcePath;
            public string RelativePath;
            public byte[] Data;
        }

        // the package files of a run (Entries, by path) and the ZIPs they are read from
        private sealed class PayloadBundle : IDisposable
        {
            public readonly Dictionary<string, ZipArchiveEntry> Entries = new Dictionary<string, ZipArchiveEntry>(StringComparer.OrdinalIgnoreCase);
            private readonly List<IDisposable> open = new List<IDisposable>();

            // the entries of an embedded ZIP, by path
            public Dictionary<string, ZipArchiveEntry> Open(string resource)
            {
                Stream stream = PayloadResource(resource);
                if (stream == null) throw new InvalidOperationException(InstallerText.T("Falta el paquete de archivos integrado en el instalador."));
                open.Add(stream);
                ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Read, true);
                open.Insert(0, archive);
                Dictionary<string, ZipArchiveEntry> entries = new Dictionary<string, ZipArchiveEntry>(StringComparer.OrdinalIgnoreCase);
                foreach (ZipArchiveEntry entry in archive.Entries)
                {
                    string path = entry.FullName.Replace('/', '\\');
                    if (!IsSafeRelativePath(path) || entries.ContainsKey(path))
                        throw new InvalidOperationException(InstallerText.T("El paquete contiene una ruta duplicada o no válida."));
                    entries.Add(path, entry);
                }
                return entries;
            }

            public void Dispose()
            {
                foreach (IDisposable item in open) item.Dispose();
                open.Clear();
            }
        }
    }
}
