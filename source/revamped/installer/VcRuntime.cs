using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;
using Microsoft.Win32;

namespace Mo2RevampedSetup
{
    // MO2, its plugins, LOOT and usvfs need the Microsoft Visual C++ 2015-2022
    // runtime installed in Windows. usvfs is loaded into the game, so a copy next
    // to MO2 doesn't help: 64-bit games need the x64 runtime and 32-bit ones
    // (Fallout 3, New Vegas, Oblivion...) the x86 one. When one is missing or
    // older than what the binaries were built with, Microsoft's own installer
    // is downloaded, its Microsoft signature checked, and run.
    internal static class VcRuntime
    {
        // the newest MSVC toolset the shipped binaries are built with: a runtime
        // older than the toolset may not run them (MSVC 14.44, VS 2022 17.14)
        internal static readonly Version Required = new Version(14, 44, 0);

        // Microsoft's permanent links to the latest supported redistributables
        internal const string LinkX64 = "https://aka.ms/vc14/vc_redist.x64.exe";
        internal const string LinkX86 = "https://aka.ms/vc14/vc_redist.x86.exe";

        private const int DownloadTimeoutMs = 120000;

        // what the installer's tests replace: the runtime's own installer,
        // where it is downloaded from and which sites are accepted, and the
        // waits
        internal static Func<string, int> RunInstaller = Run;
        internal static Func<string, string> LinkFor = architecture => architecture == "x86" ? LinkX86 : LinkX64;
        internal static Func<Uri, bool> TrustedSource = IsMicrosoftDownload;
        internal static int InstallTimeoutMs = 600000;
        internal static int RetryDelayMs = 30000;

        // the installed runtime of one architecture ("x64" or "x86"), or null
        public static Version InstalledVersion(string architecture)
        {
            Version best = null;
            foreach (RegistryView view in new RegistryView[] { RegistryView.Registry64, RegistryView.Registry32 })
            {
                try
                {
                    using (RegistryKey root = SetupEngine.RegistryBase(RegistryHive.LocalMachine, view))
                    using (RegistryKey key = root.OpenSubKey(@"SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\" + architecture, false))
                    {
                        if (key == null) continue;
                        if (Convert.ToInt32(key.GetValue("Installed", 0)) != 1) continue;
                        Version version = new Version(
                            Convert.ToInt32(key.GetValue("Major", 0)),
                            Convert.ToInt32(key.GetValue("Minor", 0)),
                            Convert.ToInt32(key.GetValue("Bld", 0)));
                        if (best == null || version > best) best = version;
                    }
                }
                catch (Exception ex)
                {
                    SetupDiagnostics.Error("Could not read the Visual C++ " + architecture + " runtime version.", ex);
                }
            }
            // Wine and Proton: winetricks (or protontricks) may have copied
            // Microsoft's DLLs into the prefix without the installer's registry
            // entry; Wine's own versions of them don't count, they lack newer
            // functions MO2 uses
            if ((best == null || best < Required) && WineHost.IsRunning)
            {
                Version files = RuntimeDllVersion(architecture, true);
                if (files != null && (best == null || files > best)) best = files;
            }
            // Windows can keep Installed=1 after both runtime MSIs are gone.
            // Check the files before skipping a download and again after setup.
            if (best != null && best >= Required && !WineHost.IsRunning)
            {
                Version files = RuntimeDllVersion(architecture, false);
                if (files == null || files < best) return files;
            }
            return best;
        }

        private static Version RuntimeDllVersion(string architecture, bool wine)
        {
            try
            {
                string folder = architecture == "x86"
                    ? SetupEngine.FolderPath(Environment.SpecialFolder.SystemX86)
                    : (Environment.Is64BitProcess
                        ? SetupEngine.FolderPath(Environment.SpecialFolder.System)
                        : Path.Combine(SetupEngine.FolderPath(Environment.SpecialFolder.Windows), "Sysnative")); // cov-exclude: the tests run as a 64-bit process
                // every one MO2, usvfs and the plugins import: a partial copy
                // from an old winetricks run doesn't count
                List<string> names = new List<string> {
                    "vcruntime140.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll",
                    "msvcp140_atomic_wait.dll", "vcomp140.dll", "concrt140.dll" };
                if (architecture != "x86") names.Add("vcruntime140_1.dll");
                bool arm64Host = !wine && architecture == "x64" && IsArm64Host();
                Version oldest = null;
                foreach (string name in names)
                {
                    string path = Path.Combine(folder, name);
                    if (!File.Exists(path) || (wine && IsWineDll(path)))
                    {
                        SetupDiagnostics.Info("Missing Visual C++ " + architecture + " runtime file: " + name);
                        return null;
                    }
                    if (!wine && !HasRuntimeArchitecture(path, architecture, arm64Host))
                    {
                        SetupDiagnostics.Info("Invalid Visual C++ " + architecture + " runtime DLL architecture: " + name);
                        return null;
                    }
                    Version version = NativeFileVersion(path);
                    if (version == null) return null;
                    if (oldest == null || version < oldest) oldest = version;
                }
                SetupDiagnostics.Info("Visual C++ " + architecture + " runtime DLLs: " + oldest + ".");
                return oldest;
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not read the Visual C++ " + architecture + " runtime DLLs.", ex);
                return null;
            }
        }

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern bool IsWow64Process2(IntPtr process, out ushort guest, out ushort native);

        private static bool IsArm64Host()
        {
            ushort guest, native;
            try { return IsWow64Process2(new IntPtr(-1), out guest, out native) && native == 0xAA64; }
            catch (EntryPointNotFoundException) { return false; }
        }

        // A DLL from the other system directory can have the same version
        // resource. Read the PE header without loading the file into setup.
        private static bool HasRuntimeArchitecture(string path, string architecture, bool arm64Host)
        {
            using (FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            using (BinaryReader reader = new BinaryReader(stream))
            {
                if (stream.Length < 64 || reader.ReadUInt16() != 0x5A4D) return false; // MZ
                stream.Position = 0x3C;
                long pe = reader.ReadInt32();
                // PE signature, 20-byte COFF header and the optional header's magic.
                if (pe < 64 || pe > stream.Length - 26) return false;
                stream.Position = pe;
                if (reader.ReadUInt32() != 0x00004550) return false;
                bool x86 = architecture == "x86";
                int machine = reader.ReadUInt16();
                bool hybrid = arm64Host && architecture == "x64" && machine == 0xAA64;
                if (!hybrid && machine != (x86 ? 0x014C : 0x8664)) return false;
                stream.Position = pe + 20;
                int size = reader.ReadUInt16();
                if (size < 2 || size > stream.Length - pe - 24) return false;
                if ((reader.ReadUInt16() & 0x2000) == 0) return false; // IMAGE_FILE_DLL
                if (reader.ReadUInt16() != (x86 ? 0x010B : 0x020B)) return false; // PE32 / PE32+
                return !hybrid || HasArm64XMetadata(reader, pe, size);
            }
        }

        // ARM64X uses the same machine as plain ARM64. Require both the hybrid
        // metadata pointer and an ARM64X fixup in the dynamic relocation table.
        private static bool HasArm64XMetadata(BinaryReader reader, long pe, int size)
        {
            Stream file = reader.BaseStream;
            long optional = pe + 24, sections = optional + size;
            file.Position = pe + 6;
            int count = reader.ReadUInt16();
            if (size < 200 || count > 96 || sections + count * 40 > file.Length) return false;
            file.Position = optional + 24;
            ulong imageBase = reader.ReadUInt64();
            file.Position = optional + 56;
            uint imageSize = reader.ReadUInt32();
            file.Position = optional + 108;
            if (reader.ReadUInt32() <= 10) return false;
            file.Position = optional + 112 + 10 * 8; // IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG
            long rva = reader.ReadUInt32();
            if (reader.ReadUInt32() < 232) return false;
            for (int i = 0; i < count; ++i)
            {
                file.Position = sections + i * 40 + 12;
                long offset = rva - reader.ReadUInt32();
                if (offset < 0 || offset + 232 > reader.ReadUInt32()) continue;
                long config = reader.ReadUInt32() + offset;
                if (config + 232 > file.Length) return false;
                file.Position = config;
                if (reader.ReadUInt32() < 232) return false;
                file.Position = config + 200; // IMAGE_LOAD_CONFIG_DIRECTORY64.CHPEMetadataPointer
                ulong pointer = reader.ReadUInt64();
                if (pointer <= imageBase || pointer - imageBase >= imageSize) return false;
                file.Position = config + 224;
                long table = reader.ReadUInt32();
                int section = reader.ReadUInt16();
                if (section < 1 || section > count) return false;
                file.Position = sections + (section - 1) * 40 + 16;
                long remaining = reader.ReadUInt32() - table;
                table += reader.ReadUInt32();
                if (remaining < 8 || table + 8 > file.Length) return false;
                file.Position = table;
                if (reader.ReadUInt32() != 1) return false;
                long length = reader.ReadUInt32();
                if (length > remaining - 8 || file.Position + length > file.Length) return false;
                long end = file.Position + length;
                while (end - file.Position >= 12)
                {
                    ulong symbol = reader.ReadUInt64();
                    uint bytes = reader.ReadUInt32();
                    if (bytes > end - file.Position) return false;
                    if (symbol == 6) return bytes >= 8; // IMAGE_DYNAMIC_RELOCATION_ARM64X
                    file.Position += bytes;
                }
                return false;
            }
            return false;
        }

        // Wine's own DLLs, and the placeholders it puts in system32 for them,
        // say so right after the DOS header
        private static bool IsWineDll(string path)
        {
            byte[] header = new byte[128];
            int read;
            using (FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                read = stream.Read(header, 0, header.Length);
            return System.Text.Encoding.ASCII.GetString(header, 0, read).IndexOf("Wine ", StringComparison.Ordinal) >= 0;
        }

        // major.minor.build of a file's fixed version, or null
        private static Version NativeFileVersion(string path)
        {
            IntPtr data = IntPtr.Zero;
            try
            {
                int ignored;
                int size = GetFileVersionInfoSizeW(path, out ignored);
                if (size <= 0) return null;
                data = Marshal.AllocHGlobal(size);
                if (!GetFileVersionInfoW(path, 0, size, data)) return null;
                IntPtr pointer;
                uint length;
                // VS_FIXEDFILEINFO: dwFileVersionMS at 8, dwFileVersionLS at 12
                if (!VerQueryValueW(data, @"\", out pointer, out length) || length < 16) return null;
                int ms = Marshal.ReadInt32(pointer, 8);
                int ls = Marshal.ReadInt32(pointer, 12);
                return new Version((ms >> 16) & 0xFFFF, ms & 0xFFFF, (ls >> 16) & 0xFFFF);
            }
            finally
            {
                if (data != IntPtr.Zero) Marshal.FreeHGlobal(data);
            }
        }

        public static bool IsCurrent(string architecture)
        {
            Version version = InstalledVersion(architecture);
            return version != null && version >= Required;
        }

        // Installs what is missing. Returns null when the runtime is ready (or
        // only a restart is left, then restartNeeded is set), otherwise the
        // text to show the user. Never throws: MO2 itself is already installed.
        public static string Ensure(bool needX86, Action<string> report, out bool restartNeeded)
        {
            string result = EnsureInstalled(needX86, report, out restartNeeded);
            // only with a current runtime: an older Microsoft DLL left by a
            // game would otherwise be loaded instead of Wine's newer one
            if (WineHost.IsRunning && result == null && IsCurrent("x64") && (!needX86 || IsCurrent("x86")))
                PreferMicrosoftDllsUnderWine();
            return result;
        }

        // Wine loads its own versions of these DLLs even when Microsoft's are
        // in the prefix, and some functions MO2 and usvfs use are only stubs
        // there that end the program. This is what winetricks' vcrun2022
        // sets: Microsoft's DLL when present, Wine's otherwise. A value the
        // user already set is kept
        private static readonly string[] WineOverrideDlls = new string[] {
            "concrt140", "msvcp140", "msvcp140_1", "msvcp140_2", "msvcp140_atomic_wait",
            "msvcp140_codecvt_ids", "vcomp140", "vcruntime140", "vcruntime140_1" };

        private static void PreferMicrosoftDllsUnderWine()
        {
            try
            {
                using (RegistryKey user = SetupEngine.RegistryBase(RegistryHive.CurrentUser, RegistryView.Default))
                using (RegistryKey key = CreateWineKey(user))
                {
                    List<string> set = new List<string>();
                    foreach (string dll in WineOverrideDlls)
                    {
                        if (key.GetValue(dll) != null || key.GetValue("*" + dll) != null) continue;
                        key.SetValue(dll, "native,builtin", RegistryValueKind.String);
                        set.Add(dll);
                    }
                    SetupDiagnostics.Info(set.Count == 0
                        ? "Wine DLL overrides for Visual C++ were already set."
                        : "Wine DLL overrides set to native,builtin: " + String.Join(", ", set.ToArray()) + ".");
                }
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not set Wine's DLL overrides for Visual C++.", ex);
            }
        }

        private static RegistryKey CreateWineKey(RegistryKey user)
        {
            SetupEngine.Changing("registry", user.Name + "\\Software\\Wine\\DllOverrides");
            return user.CreateSubKey(@"Software\Wine\DllOverrides");
        }

        private static string EnsureInstalled(bool needX86, Action<string> report, out bool restartNeeded)
        {
            restartNeeded = false;
            List<string> missing = new List<string>();
            foreach (string architecture in needX86 ? new string[] { "x64", "x86" } : new string[] { "x64" })
            {
                Version version = InstalledVersion(architecture);
                SetupDiagnostics.Info("Visual C++ " + architecture + " runtime: " +
                    (version == null ? "not installed" : version.ToString()) + ", needed " + Required + ".");
                if (version == null || version < Required) missing.Add(architecture);
            }
            if (missing.Count == 0) return null;

            // the setup runs elevated: the installer it runs must sit where only
            // administrators can write, not in the user's %TEMP%, where another
            // program of the user could swap it after the signature check
            string folder = null;
            List<string> failed = new List<string>();
            string reason = null;
            try
            {
                folder = InstallerBackend.CreateWorkFolder();
                // after a timeout (the installer still running) or a network
                // that doesn't answer, the other architecture is not tried: it
                // would only fail the same way, or wait minutes more
                bool stop = false;
                foreach (string architecture in missing)
                {
                    if (stop)
                    {
                        failed.Add(architecture);
                        continue;
                    }
                    try
                    {
                        if (report != null)
                            report(String.Format(InstallerText.T("Descargando Microsoft Visual C++ ({0})…"), architecture));
                        string installer;
                        try { installer = Download(architecture, folder); }
                        catch (WebException ex)
                        {
                            if (ex.Status == WebExceptionStatus.ConnectFailure ||
                                ex.Status == WebExceptionStatus.NameResolutionFailure ||
                                ex.Status == WebExceptionStatus.Timeout)
                                stop = true;
                            throw;
                        }
                        int exitCode = VerifyAndRunInstaller(installer, Verify, delegate
                        {
                            if (report != null)
                                report(String.Format(InstallerText.T("Instalando Microsoft Visual C++ ({0})…"), architecture));
                        }, RunInstaller);
                        SetupDiagnostics.Info("vc_redist." + architecture + ".exe finished with code " + exitCode + ".");
                        // 3010: installed, Windows wants a restart; 1638: a newer
                        // version was already there
                        bool restartThis = exitCode == 3010;
                        if (restartThis) restartNeeded = true;
                        else if (exitCode != 0 && exitCode != 1638)
                            throw new InvalidOperationException(String.Format(InstallerText.T("el instalador de Microsoft terminó con el código {0}"), exitCode));
                        if (!restartThis && !IsCurrent(architecture))
                            throw new InvalidOperationException(InstallerText.T("Windows no lo registra después de instalarlo"));
                    }
                    catch (TimeoutException ex)
                    {
                        SetupDiagnostics.Error("The Visual C++ " + architecture + " installer did not finish in time.", ex);
                        failed.Add(architecture);
                        if (reason == null) reason = ex.Message;
                        stop = true;
                    }
                    catch (Exception ex)
                    {
                        SetupDiagnostics.Error("Could not install the Visual C++ " + architecture + " runtime.", ex);
                        failed.Add(architecture);
                        if (reason == null) reason = ex.Message;
                    }
                }
            }
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not prepare the Visual C++ runtime download.", ex);
                failed = missing;
                reason = ex.Message;
            }
            finally
            {
                // a timed-out installer may still hold its file: the work folder
                // then stays, and the next setup removes it after a day
                if (folder != null)
                {
                    try { InstallerBackend.RemoveWorkFolder(folder); }
                    catch (Exception ex) { SetupDiagnostics.Error("Could not remove '" + folder + "'.", ex); } // cov-exclude: RemoveWorkFolder swallows what it can't remove
                }
            }
            if (failed.Count == 0) return null;

            List<string> links = new List<string>();
            foreach (string architecture in failed)
                links.Add(architecture == "x86" ? LinkX86 : LinkX64);
            return String.Format(
                InstallerText.T("No se pudo instalar Microsoft Visual C++ ({0}): {1}. MO2 lo necesita para arrancar y para cargar los mods en el juego. Instálalo desde la página de Microsoft: {2}"),
                String.Join(", ", failed.ToArray()), reason, String.Join("  ", links.ToArray()));
        }

        // WinVerifyTrust and CreateProcess both take paths. Keep the same
        // executable and directory names pinned from before verification
        // through completion, including the wait and any second attempt.
        private static int VerifyAndRunInstaller(string path, Action<string> verify, Action report, Func<string, int> run)
        {
            using (SafeFiles.Staging locks = new SafeFiles.Staging())
            {
                InstallerBackend.HoldWorkingFolder(locks, Path.GetDirectoryName(path), false);
                locks.HoldFile(path);
                verify(path);
                if (report != null) report();
                int code = run(path);
                if (code != 1618) return code;
                SetupDiagnostics.Info(Path.GetFileName(path) + ": another installation is running, retrying.");
                System.Threading.Thread.Sleep(RetryDelayMs);
                return run(path);
            }
        }

        internal static string Download(string architecture, string folder)
        {
            string url = LinkFor(architecture);
            string destination = Path.Combine(folder, "vc_redist." + architecture + ".exe");
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            HttpWebRequest request = (HttpWebRequest)WebRequest.Create(url);
            request.Timeout = DownloadTimeoutMs;
            request.ReadWriteTimeout = DownloadTimeoutMs;
            request.AllowAutoRedirect = true;
            request.UserAgent = "MO2RevampedSetup";
            using (HttpWebResponse response = (HttpWebResponse)request.GetResponse())
            {
                if (response.StatusCode != HttpStatusCode.OK)
                    throw new InvalidOperationException(String.Format(InstallerText.T("la descarga respondió {0}"), (int)response.StatusCode));
                // a redirect must end at Microsoft's own download servers
                if (!TrustedSource(response.ResponseUri))
                    throw new InvalidOperationException(InstallerText.T("la descarga no vino de los servidores de Microsoft"));
                using (SafeFiles.Staging locks = new SafeFiles.Staging())
                {
                    InstallerBackend.HoldWorkingFolder(locks, folder, false);
                    using (Stream input = response.GetResponseStream())
                    using (FileStream output = SafeFiles.CreateStagedFile(destination))
                        input.CopyTo(output);
                }
            }
            SetupDiagnostics.Info("Downloaded " + url + " (" + new FileInfo(destination).Length + " bytes).");
            return destination;
        }

        internal static bool IsMicrosoftDownload(Uri address)
        {
            string host = address.Host.ToLowerInvariant();
            return address.Scheme == Uri.UriSchemeHttps && (host == "microsoft.com" || host.EndsWith(".microsoft.com"));
        }

        // a valid Authenticode signature whose signer is Microsoft Corporation
        internal static void Verify(string path)
        {
            int trust = CheckSignature(path);
            if (trust != 0)
                throw new InvalidOperationException(String.Format(InstallerText.T("el archivo descargado no tiene una firma válida (0x{0:X8})"), trust));
            X509Certificate2 signer = new X509Certificate2(X509Certificate.CreateFromSignedFile(path));
            string subject = signer.Subject ?? "";
            // the exact organization and common name, not a substring that a
            // name like "Microsoft Corporation Ltd" or a quoted field would match
            if (!HasExactName(signer.SubjectName, "O=Microsoft Corporation") ||
                !String.Equals(signer.GetNameInfo(X509NameType.SimpleName, false), "Microsoft Corporation", StringComparison.Ordinal))
                throw new InvalidOperationException(InstallerText.T("el archivo descargado no está firmado por Microsoft"));
            // the .NET of Wine and Proton (Mono) can return no product name for
            // this installer; Windows' own version functions, which Wine has
            // too, read the same resource of the signed file
            FileVersionInfo info = FileVersionInfo.GetVersionInfo(path);
            string product = info.ProductName;
            if (!NamesVisualCpp(product))
            {
                string native = NativeVersionString(path, "ProductName");
                string description = NativeVersionString(path, "FileDescription");
                SetupDiagnostics.Info("Product name of " + Path.GetFileName(path) + ": .NET '" + product +
                    "', Windows '" + native + "', description '" + description + "'.");
                product = NamesVisualCpp(native) ? native : description;
            }
            if (!NamesVisualCpp(product))
                throw new InvalidOperationException(InstallerText.T("el archivo descargado no es el instalador de Visual C++"));
            SetupDiagnostics.Info("Verified " + Path.GetFileName(path) + ": " + subject + ", " + product + " " + info.ProductVersion + ".");
        }

        private static bool NamesVisualCpp(string name)
        {
            return name != null && name.IndexOf("Visual C++", StringComparison.OrdinalIgnoreCase) >= 0;
        }

        // one string of a file's version resource, in its first language, or null
        internal static string NativeVersionString(string path, string field)
        {
            // unmanaged: VerQueryValue returns pointers into the block
            IntPtr data = IntPtr.Zero;
            try
            {
                int ignored;
                int size = GetFileVersionInfoSizeW(path, out ignored);
                if (size <= 0) return null;
                data = Marshal.AllocHGlobal(size);
                if (!GetFileVersionInfoW(path, 0, size, data)) return null;
                IntPtr pointer;
                uint length;
                List<string> languages = new List<string>();
                if (VerQueryValueW(data, @"\VarFileInfo\Translation", out pointer, out length) && length >= 4)
                {
                    for (int offset = 0; offset + 4 <= length; offset += 4)
                    {
                        int language = Marshal.ReadInt16(pointer, offset) & 0xFFFF;
                        int codepage = Marshal.ReadInt16(pointer, offset + 2) & 0xFFFF;
                        languages.Add(language.ToString("X4") + codepage.ToString("X4"));
                    }
                }
                // US English in Unicode, what Microsoft's installers use
                languages.Add("040904B0");
                foreach (string language in languages)
                {
                    if (VerQueryValueW(data, @"\StringFileInfo\" + language + @"\" + field, out pointer, out length) &&
                        pointer != IntPtr.Zero && length > 0)
                        return Marshal.PtrToStringUni(pointer);
                }
            }
            // cov-exclude-begin: none of the Windows calls above throws: they answer 0 or false
            catch (Exception ex)
            {
                SetupDiagnostics.Error("Could not read the " + field + " of '" + path + "'.", ex);
            }
            // cov-exclude-end
            finally
            {
                if (data != IntPtr.Zero) Marshal.FreeHGlobal(data);
            }
            return null;
        }

        [DllImport("version.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern int GetFileVersionInfoSizeW(string path, out int handle);

        [DllImport("version.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern bool GetFileVersionInfoW(string path, int handle, int size, IntPtr data);

        [DllImport("version.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern bool VerQueryValueW(IntPtr block, string subBlock, out IntPtr buffer, out uint length);

        private static bool HasExactName(X500DistinguishedName name, string expected)
        {
            string decoded = name.Decode(X500DistinguishedNameFlags.UseNewLines | X500DistinguishedNameFlags.DoNotUseQuotes);
            foreach (string part in decoded.Split(new char[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries))
                if (String.Equals(part.Trim(), expected, StringComparison.Ordinal)) return true;
            return false;
        }

        // a timed-out installer is left running (killing it in the middle of
        // an MSI is worse) and reported as a TimeoutException
        private static int Run(string installer)
        {
            ProcessStartInfo start = new ProcessStartInfo(installer, "/install /quiet /norestart");
            start.UseShellExecute = false;
            start.CreateNoWindow = true;
            using (Process process = Process.Start(start))
            {
                if (!process.WaitForExit(InstallTimeoutMs))
                    throw new TimeoutException(InstallerText.T("el instalador de Microsoft no terminó a tiempo"));
                return process.ExitCode;
            }
        }

        private static int CheckSignature(string path)
        {
            IntPtr fileInfoPtr = IntPtr.Zero;
            IntPtr dataPtr = IntPtr.Zero;
            WinTrustFileInfo fileInfo = new WinTrustFileInfo();
            fileInfo.StructSize = (uint)Marshal.SizeOf(typeof(WinTrustFileInfo));
            fileInfo.FilePath = path;
            try
            {
                fileInfoPtr = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(WinTrustFileInfo)));
                Marshal.StructureToPtr(fileInfo, fileInfoPtr, false);
                WinTrustData data = new WinTrustData();
                data.StructSize = (uint)Marshal.SizeOf(typeof(WinTrustData));
                data.UIChoice = 2;           // WTD_UI_NONE
                data.RevocationChecks = 0;   // WTD_REVOKE_NONE
                data.UnionChoice = 1;        // WTD_CHOICE_FILE
                data.FileInfoPtr = fileInfoPtr;
                data.StateAction = 0;        // WTD_STATEACTION_IGNORE
                data.ProvFlags = 0x00000080; // WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT
                dataPtr = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(WinTrustData)));
                Marshal.StructureToPtr(data, dataPtr, false);
                Guid action = new Guid("00AAC56B-CD44-11d0-8CC2-00C04FC295EE"); // WINTRUST_ACTION_GENERIC_VERIFY_V2
                return WinVerifyTrust(new IntPtr(-1), ref action, dataPtr);
            }
            finally
            {
                if (dataPtr != IntPtr.Zero)
                {
                    Marshal.DestroyStructure(dataPtr, typeof(WinTrustData));
                    Marshal.FreeHGlobal(dataPtr);
                }
                if (fileInfoPtr != IntPtr.Zero)
                {
                    Marshal.DestroyStructure(fileInfoPtr, typeof(WinTrustFileInfo));
                    Marshal.FreeHGlobal(fileInfoPtr);
                }
            }
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct WinTrustFileInfo
        {
            public uint StructSize;
            [MarshalAs(UnmanagedType.LPWStr)] public string FilePath;
            public IntPtr FileHandle;
            public IntPtr KnownSubject;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct WinTrustData
        {
            public uint StructSize;
            public IntPtr PolicyCallbackData;
            public IntPtr SIPClientData;
            public uint UIChoice;
            public uint RevocationChecks;
            public uint UnionChoice;
            public IntPtr FileInfoPtr;
            public uint StateAction;
            public IntPtr StateData;
            [MarshalAs(UnmanagedType.LPWStr)] public string URLReference;
            public uint ProvFlags;
            public uint UIContext;
            public IntPtr SignatureSettings;
        }

        [DllImport("wintrust.dll", ExactSpelling = true, SetLastError = false, CharSet = CharSet.Unicode)]
        private static extern int WinVerifyTrust(IntPtr hwnd, ref Guid action, IntPtr data);
    }
}
