// MO2 Revamped: the installer's Visual C++ runtime check (not shipped), part of install_test.
// No network: the "download" is a small server on this PC's loopback that serves Microsoft's
// own installer as the PC already has it (Package Cache), and Microsoft's installer is never run: the
// setup's RunInstaller is answered here, and its own Run is tried on this test's copy that only
// waits and exits. Wine's DLLs are real Microsoft DLLs copied to the test's own folders.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Text;
using System.Threading;
using Microsoft.Win32;

internal static partial class UninstallTest
{
    private const string VcKey = @"SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\";

    private sealed class MiniServer : IDisposable
    {
        private readonly TcpListener listener;
        private readonly Func<string, KeyValuePair<int, byte[]>> answer;
        public int Port;
        public int Hits;

        public MiniServer(Func<string, KeyValuePair<int, byte[]>> answer)
        {
            this.answer = answer;
            listener = new TcpListener(IPAddress.Loopback, 0);
            listener.Start();
            Port = ((IPEndPoint)listener.LocalEndpoint).Port;
            Thread thread = new Thread(Serve);
            thread.IsBackground = true;
            thread.Start();
        }

        private void Serve()
        {
            while (true)
            {
                TcpClient client;
                try { client = listener.AcceptTcpClient(); }
                catch { return; }
                try
                {
                    using (client)
                    {
                        NetworkStream stream = client.GetStream();
                        StringBuilder head = new StringBuilder();
                        byte[] one = new byte[1];
                        while (!head.ToString().EndsWith("\r\n\r\n") && stream.Read(one, 0, 1) == 1) head.Append((char)one[0]);
                        string path = head.ToString().Split(' ')[1];
                        Interlocked.Increment(ref Hits);
                        KeyValuePair<int, byte[]> reply = answer(path);
                        byte[] header = Encoding.ASCII.GetBytes("HTTP/1.1 " + reply.Key + " Test\r\nContent-Length: " + reply.Value.Length + "\r\nConnection: close\r\n\r\n");
                        stream.Write(header, 0, header.Length);
                        stream.Write(reply.Value, 0, reply.Value.Length);
                    }
                }
                catch { }
            }
        }

        public void Dispose() { listener.Stop(); }
    }

    private static void SetVc(RegistryView view, string architecture, object installed, object major, object minor, object build)
    {
        using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, view))
        using (RegistryKey key = machine.CreateSubKey(VcKey + architecture))
        {
            key.SetValue("Installed", installed);
            key.SetValue("Major", major);
            key.SetValue("Minor", minor);
            key.SetValue("Bld", build);
        }
    }

    private static void ClearVc()
    {
        foreach (RegistryView view in new[] { RegistryView.Registry64, RegistryView.Registry32 })
            using (RegistryKey machine = RegistryFor(RegistryHive.LocalMachine, view)) machine.DeleteSubKeyTree("SOFTWARE", false);
    }

    private static string EnsureVc(bool needX86, Action<string> report, out bool restart)
    {
        MethodInfo method = SetupType("VcRuntime").GetMethod("Ensure", BindingFlags.Public | BindingFlags.Static);
        object[] args = { needX86, report, false };
        try
        {
            string text = (string)method.Invoke(null, args);
            restart = (bool)args[2];
            return text;
        }
        catch (TargetInvocationException error) { throw error.InnerException; }
    }

    private static string FirstFile(string folder, string pattern)
    {
        try { return Directory.GetFiles(folder, pattern, SearchOption.AllDirectories).FirstOrDefault(); }
        catch { return null; }
    }

    private static Version FileVersionOf(string path)
    {
        FileVersionInfo info = FileVersionInfo.GetVersionInfo(path);
        return new Version(info.FileMajorPart, info.FileMinorPart, info.FileBuildPart);
    }

    // No download, signature service, registry or process. The callbacks mark
    // the same boundaries as Verify, the progress report and RunInstaller.
    private static void BkVcRetention()
    {
        Type vc = SetupType("VcRuntime");
        string folder = P("stage", "vc");
        string file = Write(Path.Combine(folder, "vc_redist.x86.exe"), "synthetic");
        List<string> steps = new List<string>();
        Action<string, string> observe = delegate (string stage, string path)
        {
            steps.Add(stage);
            Expect(PathsEqual(path, file) && Text(file) == "synthetic" && HeldForReading(file) &&
                OpenAccessError(folder, DeleteAccess) == SharingViolation, "VC x86 file and directory held during " + stage);
        };
        Action<string> verify = path => observe("verification", path);
        Action report = () => observe("progress", file);
        int attempts = 0;
        Func<string, int> run = delegate (string path)
        {
            observe(attempts == 0 ? "execution" : "retry", path);
            return ++attempts == 1 ? 1618 : 3010;
        };
        Func<bool> released = () => OpenAccessError(file, WriteDataAccess | DeleteAccess) == 0 && OpenAccessError(folder, DeleteAccess) == 0;
        int result = (int)CallOn(vc, "VerifyAndRunInstaller", file, verify, report, run);
        Expect(result == 3010 && steps.SequenceEqual(new[] { "verification", "progress", "execution", "retry" }) && released(),
            "VC retries once while held and releases both handles on return");
        steps.Clear();
        Action<string> refuse = path => { throw new InvalidDataException("synthetic refusal"); };
        Exception error = ThrowsOn(vc, "VerifyAndRunInstaller", file, refuse, report, run);
        Expect(error is InvalidDataException && steps.Count == 0 && released(), "VC verification failure releases both handles without starting anything");
        Func<string, int> timeout = path => { throw new TimeoutException("synthetic timeout"); };
        error = ThrowsOn(vc, "VerifyAndRunInstaller", file, verify, null, timeout);
        Expect(error is TimeoutException && steps.SequenceEqual(new[] { "verification" }) && released(),
            "VC execution failure releases both handles without a progress callback");
    }

    private static void BkVcRuntime()
    {
        Type vc = SetupType("VcRuntime");
        FieldInfo runInstaller = StaticField(vc, "RunInstaller"), linkFor = StaticField(vc, "LinkFor"), trusted = StaticField(vc, "TrustedSource");
        object originalRun = runInstaller.GetValue(null), originalLink = linkFor.GetValue(null), originalTrusted = trusted.GetValue(null);
        try { BkVcRuntimeBody(vc, runInstaller, linkFor, trusted); }
        finally
        {
            runInstaller.SetValue(null, originalRun);
            linkFor.SetValue(null, originalLink);
            trusted.SetValue(null, originalTrusted);
            Environment.SetEnvironmentVariable("MO2R_FAKE_EXIT", null);
            Environment.SetEnvironmentVariable("MO2R_FAKE_SLEEP", null);
            StaticField(vc, "InstallTimeoutMs").SetValue(null, 600000);
        }
    }

    private static void CheckArm64RuntimeHeader(Type vc, string path)
    {
        // A PE header fixture, never loaded. Only an ARM64 host may use the
        // hybrid DLL for x64. The host argument does not change this machine.
        byte[] image = new byte[1024];
        using (BinaryWriter w = new BinaryWriter(new MemoryStream(image)))
        {
            w.Write((ushort)0x5A4D);
            w.Seek(60, SeekOrigin.Begin); w.Write(64);
            w.Write(0x4550); w.Write((ushort)0xAA64); w.Write((ushort)1);
            w.Seek(84, SeekOrigin.Begin); w.Write((ushort)240); w.Write((ushort)0x2000);
            w.Write((ushort)0x020B);
            w.Seek(88 + 56, SeekOrigin.Begin); w.Write(0x2000);
            w.Seek(88 + 108, SeekOrigin.Begin); w.Write(16);
            w.Seek(88 + 192, SeekOrigin.Begin); w.Write(0x1000); w.Write(232);
            w.Seek(328 + 12, SeekOrigin.Begin); w.Write(0x1000); w.Write(512); w.Write(512);
            w.Seek(512, SeekOrigin.Begin); w.Write(232);
            w.Seek(512 + 224, SeekOrigin.Begin); w.Write(256); w.Write((ushort)1);
            w.Seek(768, SeekOrigin.Begin); w.Write(1); w.Write(20); w.Write(6L); w.Write(8);
            File.WriteAllBytes(path, image);
            Expect(!(bool)CallOn(vc, "HasRuntimeArchitecture", path, "x64", true), "plain ARM64 is not x64");
            w.Seek(512 + 200, SeekOrigin.Begin); w.Write(0x1140L);
        }
        File.WriteAllBytes(path, image);
        Expect((bool)CallOn(vc, "HasRuntimeArchitecture", path, "x64", true) &&
               !(bool)CallOn(vc, "HasRuntimeArchitecture", path, "x64", false) &&
               !(bool)CallOn(vc, "HasRuntimeArchitecture", path, "x86", true), "ARM64X only for x64 on ARM64");
        image[776] = 7;
        File.WriteAllBytes(path, image);
        Expect(!(bool)CallOn(vc, "HasRuntimeArchitecture", path, "x64", true), "missing ARM64X fixup");
    }

    private static void BkVcRuntimeBody(Type vc, FieldInfo runInstaller, FieldInfo linkFor, FieldInfo trusted)
    {
        // which versions are installed, in either view of the registry
        Expect(CallOn(vc, "InstalledVersion", "x64") == null && !(bool)CallOn(vc, "IsCurrent", "x64"), "nothing installed");
        SetVc(RegistryView.Registry64, "x64", 1, 14, 40, 33807);
        Expect(CallOn(vc, "InstalledVersion", "x64").Equals(new Version(14, 40, 33807)) && !(bool)CallOn(vc, "IsCurrent", "x64"), "14.40 is installed, and older than what the binaries are built with");
        SetVc(RegistryView.Registry32, "x64", 1, 14, 44, 0);
        Expect(!(bool)CallOn(vc, "IsCurrent", "x64"), "stale registry after x64 uninstall: files missing");
        SetVc(RegistryView.Registry32, "x86", 0, 14, 50, 0);
        Expect(CallOn(vc, "InstalledVersion", "x86") == null, "a runtime that says it isn't installed");
        SetVc(RegistryView.Registry32, "x86", 1, "not a number", 1, 1);
        SetVc(RegistryView.Registry64, "x86", 1, 14, 31, 31103);
        Expect(CallOn(vc, "InstalledVersion", "x86").Equals(new Version(14, 31, 31103)), "a value that can't be read is said and skipped");
        ClearVc();

        // Copies in the test directories stand in for the installed Windows runtime.
        string[] names = { "vcruntime140.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll", "msvcp140_atomic_wait.dll", "vcomp140.dll", "concrt140.dll", "vcruntime140_1.dll" };
        string system = FolderFor(Environment.SpecialFolder.System), systemX86 = FolderFor(Environment.SpecialFolder.SystemX86);
        Directory.CreateDirectory(system);
        Directory.CreateDirectory(systemX86);
        CheckArm64RuntimeHeader(vc, Path.Combine(system, "arm64-header.bin"));
        Version oldest64 = null, oldest86 = null;
        foreach (string name in names)
        {
            string real = Path.Combine(Environment.SystemDirectory, name);
            File.Copy(real, Path.Combine(system, name), true);
            Version version = FileVersionOf(real);
            if (oldest64 == null || version < oldest64) oldest64 = version;
            string real86 = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.SystemX86), name);
            if (name != "vcruntime140_1.dll" && File.Exists(real86))
            {
                File.Copy(real86, Path.Combine(systemX86, name), true);
                version = FileVersionOf(real86);
                if (oldest86 == null || version < oldest86) oldest86 = version;
            }
        }
        SetVc(RegistryView.Registry64, "x64", 1, 14, 40, 33807);
        SetVc(RegistryView.Registry32, "x64", 1, 14, 44, 0);
        Expect(CallOn(vc, "InstalledVersion", "x64").Equals(new Version(14, 44, 0)) && (bool)CallOn(vc, "IsCurrent", "x64"), "the newer of the two views");
        SetVc(RegistryView.Registry32, "x86", 1, 14, 52, 37029);
        string missing86 = Path.Combine(systemX86, "msvcp140.dll");
        File.Move(missing86, missing86 + ".saved");
        Expect(!(bool)CallOn(vc, "IsCurrent", "x86") && (bool)CallOn(vc, "IsCurrent", "x64"),
               "partial x86 install with a current registry value does not affect x64");
        File.Move(missing86 + ".saved", missing86);
        Expect((bool)CallOn(vc, "IsCurrent", "x86"), "x86 detected after restoring its DLL");
        // A current version resource is not enough if the wrong DLL was copied.
        string dll64 = Path.Combine(system, "msvcp140.dll");
        foreach (bool replace86 in new[] { true, false })
        {
            string target = replace86 ? missing86 : dll64;
            string source = replace86 ? dll64 : missing86;
            string arch = replace86 ? "x86" : "x64";
            File.Move(target, target + ".saved");
            try
            {
                File.Copy(source, target);
                Expect(!(bool)CallOn(vc, "IsCurrent", arch) && (bool)CallOn(vc, "IsCurrent", replace86 ? "x64" : "x86"),
                       "wrong architecture invalidates only " + arch);
            }
            finally
            {
                File.Delete(target);
                File.Move(target + ".saved", target);
            }
            Expect((bool)CallOn(vc, "IsCurrent", arch), arch + " detected after restoring its own DLL");
        }
        ClearVc();

        // Wine: Microsoft's DLLs copied into the prefix count, Wine's own don't
        SetWine(true);
        Expect(CallOn(vc, "InstalledVersion", "x64").Equals(oldest64) && CallOn(vc, "InstalledVersion", "x86").Equals(oldest86), "Microsoft's DLLs in the prefix: their oldest version " + oldest64);
        SetVc(RegistryView.Registry64, "x64", 1, 14, 20, 1);
        Expect(CallOn(vc, "InstalledVersion", "x64").Equals(oldest64), "an old registry entry doesn't hide newer DLLs");
        SetVc(RegistryView.Registry64, "x64", 1, 14, 99, 1);
        Expect(CallOn(vc, "InstalledVersion", "x64").Equals(new Version(14, 99, 1)), "a current entry is not second-guessed");
        ClearVc();
        string one = Path.Combine(system, "msvcp140_1.dll");
        byte[] good = File.ReadAllBytes(one);
        File.Delete(one);
        Expect(CallOn(vc, "InstalledVersion", "x64") == null, "one DLL missing: not installed");
        File.WriteAllBytes(one, Encoding.ASCII.GetBytes("MZ" + new String(' ', 60) + "Wine placeholder DLL"));
        Expect(CallOn(vc, "InstalledVersion", "x64") == null, "Wine's own DLL doesn't count");
        File.WriteAllText(one, "no version resource in this file");
        Expect(CallOn(vc, "InstalledVersion", "x64") == null, "a file without a version: not installed");
        File.WriteAllBytes(one, good);
        using (new FileStream(one, FileMode.Open, FileAccess.Read, FileShare.None))
            Expect(CallOn(vc, "InstalledVersion", "x64") == null, "a DLL that can't be opened: said, not installed");
        Expect(CallOn(vc, "InstalledVersion", "x64").Equals(oldest64), "and back");

        // Wine: the overrides that make it load Microsoft's DLLs, only when the runtime is current
        bool restart;
        Expect(EnsureVc(true, null, out restart) == null && !restart, "current in the prefix: nothing to install");
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey key = user.OpenSubKey(@"Software\Wine\DllOverrides"))
            Expect(key != null && (string)key.GetValue("vcruntime140") == "native,builtin" && (string)key.GetValue("concrt140") == "native,builtin" && key.GetValueNames().Length == 9, "Wine is told to use Microsoft's DLLs");
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey key = user.OpenSubKey(@"Software\Wine\DllOverrides", true))
        {
            key.SetValue("vcruntime140", "builtin");
            key.DeleteValue("msvcp140");
            key.SetValue("*vcomp140", "builtin");
            key.DeleteValue("vcomp140");
        }
        Expect(EnsureVc(false, null, out restart) == null, "again");
        using (RegistryKey user = RegistryFor(RegistryHive.CurrentUser, RegistryView.Default))
        using (RegistryKey key = user.OpenSubKey(@"Software\Wine\DllOverrides"))
            Expect((string)key.GetValue("vcruntime140") == "builtin" && (string)key.GetValue("msvcp140") == "native,builtin" && key.GetValue("vcomp140") == null, "what the user set is kept, the rest filled in");
        EnsureVc(false, null, out restart);
        registryReadOnly = true;
        Expect(EnsureVc(false, null, out restart) == null, "a registry that can't be written: said, the runtime is still fine");
        registryReadOnly = false;
        SetWine(false);
        ClearVc();

        // the check of Microsoft's own installer
        string x64Real = FirstFile(@"C:\ProgramData\Package Cache", "VC_redist.x64.exe"), x86Real = FirstFile(@"C:\ProgramData\Package Cache", "VC_redist.x86.exe");
        string coreLib = FirstFile(@"C:\Program Files\dotnet\shared\Microsoft.NETCore.App", "System.Private.CoreLib.dll");
        string dotnetHost = @"C:\Program Files\dotnet\dotnet.exe";
        string signedByOthers = @"C:\Program Files\Python312\python.exe";
        if (!File.Exists(signedByOthers))
            signedByOthers = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                          @"Programs\Python\Python312\python.exe");
        string microsoftOther = FirstFile(@"C:\Program Files (x86)\Microsoft\EdgeWebView", "msedgewebview2.exe") ?? FirstFile(@"C:\Program Files (x86)\Microsoft Visual Studio\Installer", "setup.exe");
        Expect(x64Real != null && x86Real != null && coreLib != null && File.Exists(dotnetHost) && File.Exists(signedByOthers) && microsoftOther != null, "this PC has what the checks need (VC_redist x64 and x86 in Package Cache, .NET, Python, WebView2)");
        if (x64Real == null || x86Real == null || coreLib == null || microsoftOther == null || !File.Exists(signedByOthers)) return;
        Expect(ThrowsOn(vc, "Verify", x64Real) == null, "Microsoft's own installer passes");
        Exception error = ThrowsOn(vc, "Verify", Write(P("vc", "plain.exe"), "not signed"));
        Expect(error != null && Contains(error.Message, "firma válida"), "an unsigned file is refused");
        error = ThrowsOn(vc, "Verify", dotnetHost);
        Expect(error != null && Contains(error.Message, "no está firmado por Microsoft"), "a file signed by Microsoft, but not as the company: refused");
        error = ThrowsOn(vc, "Verify", signedByOthers);
        Expect(error != null && Contains(error.Message, "no está firmado por Microsoft"), "a valid signature of somebody else: refused");
        error = ThrowsOn(vc, "Verify", coreLib);
        Expect(error != null && Contains(error.Message, "no está firmado por Microsoft"), "Microsoft's .NET signature isn't the company's: refused");
        error = ThrowsOn(vc, "Verify", microsoftOther);
        Expect(error != null && Contains(error.Message, "no es el instalador de Visual C++"), "a file of Microsoft that isn't the runtime's installer: refused: " + (error == null ? "no error" : error.Message));
        Expect(Contains((string)CallOn(vc, "NativeVersionString", x64Real, "ProductName"), "Visual C++") && CallOn(vc, "NativeVersionString", x64Real, "NoSuchField") == null &&
            CallOn(vc, "NativeVersionString", P("vc", "plain.exe"), "ProductName") == null, "a version resource read natively: the field, a field that isn't there, a file without");
        foreach (string good2 in new[] { "https://microsoft.com/x", "https://download.visualstudio.microsoft.com/a.exe", "https://AKA.MS.microsoft.com/y" })
            Expect((bool)CallOn(vc, "IsMicrosoftDownload", new Uri(good2)), "Microsoft's own servers: " + good2);
        foreach (string bad in new[] { "http://download.microsoft.com/a.exe", "https://microsoft.com.evil.example/a.exe", "https://evilmicrosoft.com/a.exe", "https://example.com/microsoft.com" })
            Expect(!(bool)CallOn(vc, "IsMicrosoftDownload", new Uri(bad)), "never what only looks like Microsoft: " + bad);

        // Microsoft's installer is run with its arguments, and waited for
        string fake = P("vc", "vc_redist.x64.exe");
        File.Copy(Process.GetCurrentProcess().MainModule.FileName, fake, true);
        Environment.SetEnvironmentVariable("MO2R_FAKE_EXIT", "7");
        Expect((int)CallOn(vc, "Run", fake) == 7, "its exit code is given back");
        Environment.SetEnvironmentVariable("MO2R_FAKE_SLEEP", "4000");
        StaticField(vc, "InstallTimeoutMs").SetValue(null, 700);
        error = ThrowsOn(vc, "Run", fake);
        Expect(error is TimeoutException && Contains(error.Message, "no terminó a tiempo"), "one that doesn't end: left running, said as a timeout");
        Environment.SetEnvironmentVariable("MO2R_FAKE_SLEEP", null);
        Environment.SetEnvironmentVariable("MO2R_FAKE_EXIT", null);
        StaticField(vc, "InstallTimeoutMs").SetValue(null, 600000);
        Thread.Sleep(4500);

        // the whole check, with a server of its own
        byte[] bytes64 = File.ReadAllBytes(x64Real), bytes86 = File.ReadAllBytes(x86Real);
        string route = "/ok";
        Func<string, KeyValuePair<int, byte[]>> reply = delegate (string path)
        {
            if (path.StartsWith("/ok")) return new KeyValuePair<int, byte[]>(200, path.Contains("x86") ? bytes86 : bytes64);
            if (path.StartsWith("/empty")) return new KeyValuePair<int, byte[]>(204, new byte[0]);
            if (path.StartsWith("/junk")) return new KeyValuePair<int, byte[]>(200, Encoding.ASCII.GetBytes("this is not an installer"));
            return new KeyValuePair<int, byte[]>(404, new byte[0]);
        };
        MiniServer server = new MiniServer(reply);
        try
        {
            linkFor.SetValue(null, new Func<string, string>(architecture => "http://127.0.0.1:" + server.Port + route + "-" + architecture + ".exe"));
            List<string> calls = new List<string>();
            Func<int> exitCode = () => 0;
            bool register = true;
            runInstaller.SetValue(null, new Func<string, int>(delegate (string path)
            {
                calls.Add(Path.GetFileName(path));
                int code = exitCode();
                if (register && (code == 0 || code == 1638)) SetVc(RegistryView.Registry64, Path.GetFileName(path).Contains("x86") ? "x86" : "x64", 1, 14, 50, 1);
                return code;
            }));
            string work = Path.Combine(P("tmp"), "MO2 Revamped Setup");
            int baseline = Directory.Exists(work) ? Directory.GetDirectories(work).Length : 0;
            Func<int> leftovers = () => (Directory.Exists(work) ? Directory.GetDirectories(work).Length : 0) - baseline;
            List<string> said = new List<string>();
            Action<string> report = said.Add;

            SetVc(RegistryView.Registry64, "x64", 1, 14, 50, 1);
            SetVc(RegistryView.Registry64, "x86", 1, 14, 50, 1);
            Expect(EnsureVc(true, report, out restart) == null && server.Hits == 0 && said.Count == 0, "both current: nothing downloaded");
            ClearVc();

            // the sites it accepts: not this one
            string text = EnsureVc(true, report, out restart);
            Expect(text != null && Contains(text, "no vino de los servidores de Microsoft") && Contains(text, "x64, x86") && Contains(text, "https://aka.ms/vc14/vc_redist.x64.exe") && Contains(text, "https://aka.ms/vc14/vc_redist.x86.exe") && calls.Count == 0 && leftovers() == 0, "a download from anywhere else: refused, said with Microsoft's links, folder removed: " + text + leftovers());
            trusted.SetValue(null, new Func<Uri, bool>(address => address.Host == "127.0.0.1"));

            // Both redistributables uninstalled, but Windows still advertises
            // the old version. A successful exit alone cannot repair missing files.
            SetVc(RegistryView.Registry64, "x64", 1, 14, 52, 37029);
            SetVc(RegistryView.Registry32, "x86", 1, 14, 52, 37029);
            File.Move(one, one + ".saved");
            File.Move(missing86, missing86 + ".saved");
            text = EnsureVc(true, null, out restart);
            Expect(text != null && calls.SequenceEqual(new[] { "vc_redist.x64.exe", "vc_redist.x86.exe" }),
                   "stale registry: both attempted and a no-op installer cannot claim success");
            calls.Clear();
            exitCode = delegate
            {
                string dll = calls.Last().Contains("x86") ? missing86 : one;
                File.Move(dll + ".saved", dll);
                return 0;
            };
            Expect(EnsureVc(true, null, out restart) == null && !restart && calls.Count == 2,
                   "stale registry: both files restored and rechecked");
            exitCode = () => 0;
            calls.Clear();
            ClearVc();

            said.Clear();
            server.Hits = 0;
            text = EnsureVc(true, report, out restart);
            Expect(text == null && !restart && calls.SequenceEqual(new[] { "vc_redist.x64.exe", "vc_redist.x86.exe" }) && server.Hits == 2 && leftovers() == 0, "both missing: both downloaded, verified, run, and the folder removed: " + text + " " + String.Join(",", calls.ToArray()) + " " + server.Hits + " " + leftovers());
            Expect(said.Count == 4 && said[0].Contains("(x64)") && said[1].Contains("(x64)") && said[2].Contains("(x86)"), "the progress says each step: " + String.Join(" | ", said.ToArray()));
            ClearVc();
            calls.Clear();
            Expect(EnsureVc(false, null, out restart) == null && calls.SequenceEqual(new[] { "vc_redist.x64.exe" }), "without 32-bit games only x64, and no one to tell");
            ClearVc();
            calls.Clear();

            exitCode = () => 3010;
            register = false;
            Expect(EnsureVc(false, null, out restart) == null && restart, "3010: installed, a restart is wanted");
            ClearVc();
            exitCode = () => 1638;
            register = true;
            Expect(EnsureVc(false, null, out restart) == null && !restart, "1638: a newer one was already there");
            ClearVc();
            exitCode = () => 5;
            text = EnsureVc(false, null, out restart);
            Expect(text != null && Contains(text, "el instalador de Microsoft terminó con el código 5") && Contains(text, "(x64)"), "another exit code: failed, with it: " + text);
            ClearVc();
            exitCode = () => 0;
            register = false;
            text = EnsureVc(false, null, out restart);
            Expect(text != null && Contains(text, "Windows no lo registra después de instalarlo"), "run, but Windows doesn't list it: failed");
            ClearVc();
            register = true;
            calls.Clear();
            int attempts = 0;
            exitCode = () => ++attempts == 1 ? 1618 : 0;
            Expect(EnsureVc(false, null, out restart) == null && calls.Count == 2, "1618: another installation is running, once more after it");
            ClearVc();
            calls.Clear();
            runInstaller.SetValue(null, new Func<string, int>(delegate (string path) { calls.Add(path); throw new TimeoutException("the installer did not end"); }));
            server.Hits = 0;
            text = EnsureVc(true, null, out restart);
            Expect(text != null && Contains(text, "x64, x86") && Contains(text, "the installer did not end") && calls.Count == 1 && server.Hits == 1, "an installer that doesn't end: the other one is not tried");
            ClearVc();

            route = "/empty";
            server.Hits = 0;
            text = EnsureVc(true, null, out restart);
            Expect(text != null && Contains(text, "la descarga respondió 204") && server.Hits == 2, "an answer that isn't a download: refused");
            route = "/junk";
            text = EnsureVc(false, null, out restart);
            Expect(text != null && Contains(text, "firma válida"), "a download that isn't signed: refused");
            route = "/missing";
            server.Hits = 0;
            text = EnsureVc(true, null, out restart);
            Expect(text != null && Contains(text, "404") && server.Hits == 2, "a page that isn't there: said, the other tried");
            route = "/ok";
            server.Dispose();
            text = EnsureVc(true, null, out restart);
            Expect(text != null && Contains(text, "x64, x86") && leftovers() == 0, "no server: both failed, after one try: " + text);

            // Program Files that can't be used for the download: said
            elevated = true;
            File.WriteAllText(P("vc", "afile"), "x");
            folderOverride[Environment.SpecialFolder.ProgramFiles] = P("vc", "afile", "below");
            text = EnsureVc(true, null, out restart);
            Expect(text != null && Contains(text, "carpeta de trabajo protegida") && Contains(text, "x64, x86"), "no protected folder to download into: nothing downloaded, said");
            folderOverride.Remove(Environment.SpecialFolder.ProgramFiles);
            elevated = false;
        }
        finally { server.Dispose(); }
        ClearVc();
    }
}
