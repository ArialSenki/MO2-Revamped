using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace Mo2RevampedSetup
{
    // a change the setup refused because its path went through a link
    internal sealed class LinkRefusedException : IOException
    {
        internal LinkRefusedException(string message) : base(message) { }
    }

    // What the elevated setup reads, writes, renames and deletes, also in folders the
    // signed-in user can change (the installation, %LOCALAPPDATA%\MO2 Revamped
    // Installer, the desktops and Start menus), goes through handles instead
    // of paths, so nothing can be swapped between a check and its use:
    // - on native Windows the anchor is the drive or share root, never a
    //   user-selected installation folder or a redirected profile folder.
    // - every folder below it is opened from the handle of the one above
    //   without following links, and a junction or symbolic link there is
    //   refused (LinkRefusedException): nothing the setup writes or deletes
    //   below an anchor ever goes through one;
    // - the file or folder itself is opened from its folder's handle without
    //   following links (a link is deleted as the link only), and is deleted,
    //   renamed or written through that handle. A file with more than one name
    //   (a hard link) is never written: that name is replaced by a new file.
    // - data and metadata for a copy are read from one checked, single-link
    //   file handle. Only Wine may use the legacy path-based reader.
    internal static class SafeFiles
    {
        // tests: called once the folders on the way are open and checked, right
        // before the file itself is opened: where a swap would have to happen
#pragma warning disable 0649
        internal static Action<string> BeforeOpen;
#pragma warning restore 0649
        private static bool? available;
        private static readonly object Sync = new object();
        private static readonly List<string> trusted = new List<string>();
        private static readonly Dictionary<string, string> pinned = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        private static List<string> systemAnchors;

        internal static bool Active
        {
            get
            {
                if (available.HasValue) return available.Value;
                bool ok;
                string why = null;
                if (WineHost.IsRunning) { ok = false; why = "running under Wine"; }
                else
                {
                    try
                    {
                        using (SafeFileHandle temp = OpenAnchor(Normalize(Path.GetTempPath()))) ok = !temp.IsInvalid && AttributeTag(temp) != null;
                        if (!ok) why = "Windows did not answer the checks";
                    }
                    // cov-exclude-begin: only a Windows without these calls, or one that fails the first call
                    catch (EntryPointNotFoundException error) { ok = false; why = error.Message; }
                    catch (DllNotFoundException error) { ok = false; why = error.Message; }
                    catch (Exception error) { ok = false; why = error.Message; }
                    // cov-exclude-end
                }
                if (!ok) SetupDiagnostics.Info("Link checks are off (" + why + "): files are changed by their paths, links on the way are followed.");
                available = ok;
                return ok;
            }
        }

        // the installation this run works on: links in its own path are followed
        internal static void Trust(string folder)
        {
            try
            {
                string full = Normalize(folder);
                lock (Sync) if (!trusted.Exists(item => Same(item, full))) trusted.Add(full);
            }
            catch { }
        }

        // ---- the operations (SetupEngine's wrappers call these)

        internal static void CheckPath(string path)
        {
            if (!Active) return;
            string folder = Normalize(path);
            while (!Directory.Exists(folder)) folder = ParentOf(folder);
            using (SafeFileHandle checkedFolder = OpenFolder(folder, path)) { }
        }

        // A dated backup directory can itself reach MAX_PATH. Use the same
        // checked folder walk as OpenInput when Directory.Exists cannot see it.
        internal static bool BackupDirectoryExists(string path)
        {
            if (path.Length < 260 || !Active) return Directory.Exists(path);
            string full = Normalize(path);
            try { using (SafeFileHandle folder = OpenFolder(full, full)) return true; }
            catch (DirectoryNotFoundException) { return false; }
        }

        // A false negative here could retire a live installation's backups.
        // Check the name itself without following it. Unlike File.Exists and
        // Directory.Exists, only a missing path counts as absent on Windows.
        internal static bool RecoveryEntryExists(string path)
        {
            if (!Active) return Directory.Exists(path) || File.Exists(path);
            string full = Normalize(path);
            try
            {
                using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
                {
                    SafeFileHandle handle;
                    Check(Open(parent, LeafOf(full), ReadAttributes | Synchronize, ShareAll, FileOpen,
                        OpenReparsePoint | SynchronousIo, out handle), full, false, handle);
                    using (handle) return true;
                }
            }
            catch (FileNotFoundException) { return false; }
            catch (DirectoryNotFoundException) { return false; }
        }

        // Even a short backup root can contain paths Directory.EnumerateFiles
        // silently skips. Check every folder by handle before deciding that a
        // backup contains no saves. Refuse an incomplete walk through a link.
        internal static IEnumerable<string> RecoveryEntries(string path, bool? folders, bool recursive = false)
        {
            if (!Active)
            {
                IEnumerable<string> paths = !folders.HasValue ? Directory.EnumerateFileSystemEntries(path) :
                    folders.Value ? Directory.EnumerateDirectories(path) : Directory.EnumerateFiles(path, "*",
                        recursive ? SearchOption.AllDirectories : SearchOption.TopDirectoryOnly);
                foreach (string entry in paths) yield return entry;
                yield break;
            }
            Stack<string> pending = new Stack<string>();
            pending.Push(Normalize(path));
            while (pending.Count != 0)
            {
                string full = pending.Pop();
                List<KeyValuePair<string, uint>> entries;
                using (SafeFileHandle folder = OpenFolder(full, full, true)) entries = List(folder, full);
                foreach (KeyValuePair<string, uint> entry in entries)
                {
                    string child = Path.Combine(full, entry.Key);
                    if ((entry.Value & ReparsePointAttribute) != 0)
                    {
                        if (recursive) throw Refused(path, child);
                        if (folders.HasValue) continue; // links still count against emptiness
                    }
                    bool directory = (entry.Value & DirectoryAttribute) != 0;
                    if (directory && recursive) pending.Push(child);
                    if (!folders.HasValue || directory == folders.Value) yield return child;
                }
            }
        }

        internal static FileStream OpenInput(string path)
        {
            return OpenInputFile(path, false);
        }

        private static FileStream OpenInputFile(string path, bool staging)
        {
            if (!Active)
            {
                if (!WineHost.NativeWine) throw new InvalidOperationException("Windows could not verify file handles.");
                return new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            }
            string full = Normalize(path);
            using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
            {
                SafeFileHandle handle;
                Check(Open(parent, LeafOf(full), 0x80000000u | ReadAttributes | Synchronize, 1, FileOpen,
                    NonDirectoryFile | OpenReparsePoint | SynchronousIo, out handle), full, false, handle);
                try
                {
                    uint[] tag = AttributeTag(handle);
                    if (tag == null || IsLink(tag) || (staging && (tag[0] & ReparsePointAttribute) != 0) || Links(handle) != 1)
                        throw Refused(full, full);
                    return new FileStream(handle, FileAccess.Read);
                }
                catch { handle.Dispose(); throw; }
            }
        }

        // Keep the names of the setup's working directories stable while a
        // consumer uses paths (CreateProcess, Qt's loader or WinVerifyTrust).
        // Each component is opened from its parent without delete sharing.
        // A security descriptor is applied only on creation, never to an
        // existing folder whose earlier handles we cannot revoke.
        internal sealed class Staging : IDisposable
        {
            private readonly Dictionary<string, SafeFileHandle> folders =
                new Dictionary<string, SafeFileHandle>(StringComparer.OrdinalIgnoreCase);
            private readonly List<FileStream> files = new List<FileStream>();

            internal void HoldFolder(string path, DirectorySecurity security = null, bool createNew = false, bool createMissing = false)
            {
                if (WineHost.NativeWine) return;
                if (!Active) throw new IOException("Windows could not verify the setup's working folders.");
                string full = Normalize(path);
                string anchor = Path.GetPathRoot(full);
                SafeFileHandle current;
                if (!folders.TryGetValue(anchor, out current))
                {
                    current = OpenAnchor(anchor);
                    folders.Add(anchor, current);
                }
                string walked = anchor;
                foreach (string name in Below(anchor, full))
                {
                    walked = Path.Combine(walked, name);
                    bool last = Same(walked, full);
                    if (folders.TryGetValue(walked, out current))
                    {
                        if (last && createNew) throw new IOException(full + " already exists");
                        continue;
                    }
                    SafeFileHandle parent = folders[ParentOf(walked)];
                    byte[] descriptor = last && security != null ? security.GetSecurityDescriptorBinaryForm() : null;
                    uint disposition = last && createNew ? FileCreate : (createMissing || descriptor != null) ? FileOpenIf : FileOpen;
                    Check(Open(parent, name, ReadAttributes | ListDirectory | Synchronize, 3 /* share read/write */, disposition,
                        DirectoryFile | OpenReparsePoint | SynchronousIo, out current, descriptor), walked, true, current);
                    folders.Add(walked, current);
                    uint[] tag = AttributeTag(current);
                    if (tag == null || (tag[0] & ReparsePointAttribute) != 0) throw new LinkRefusedException(walked + " is a link");
                }
            }

            internal FileStream HoldFile(string path)
            {
                HoldFolder(Path.GetDirectoryName(path));
                FileStream file = OpenInputFile(path, true);
                files.Add(file);
                if (InstallerBackend.IsElevated() && SetupEngine.ChangeableByOthers(path) != null)
                    throw new UnauthorizedAccessException(path);
                return file;
            }

            // Create a unique log once. Later writes may open that name only
            // as a regular single-link file in the pinned directory.
            internal FileStream OpenLog(string path, bool create)
            {
                if (WineHost.NativeWine)
                    return new FileStream(path, create ? FileMode.CreateNew : FileMode.Append, FileAccess.Write, FileShare.Read);
                string full = Normalize(path);
                SafeFileHandle handle;
                Check(Open(folders[ParentOf(full)], LeafOf(full), GenericWrite | ReadAttributes | Synchronize, 1,
                    create ? FileCreate : FileOpen, NonDirectoryFile | OpenReparsePoint | SynchronousIo, out handle,
                    create && InstallerBackend.IsElevated() ? SetupEngine.ProtectedFileSecurity(true) : null),
                    full, false, handle);
                try
                {
                    uint[] tag = AttributeTag(handle);
                    if (tag == null || (tag[0] & ReparsePointAttribute) != 0 || Links(handle) != 1)
                        throw new IOException("Windows could not verify the setup log.");
                    return new FileStream(handle, FileAccess.Write);
                }
                catch { handle.Dispose(); throw; }
            }

            // Qt accepts one --host-lock per handle and clears inheritance
            // before starting any children. The window owns the inherited
            // copies until exit, even when its launcher has to exit first.
            internal void InheritInWindow(List<string> arguments, FileStream worker)
            {
                PassHandle(worker.SafeFileHandle, arguments);
                foreach (KeyValuePair<string, SafeFileHandle> folder in folders)
                    if (!Same(folder.Key, Path.GetPathRoot(folder.Key))) PassHandle(folder.Value, arguments);
                foreach (FileStream file in files)
                    if (file != worker) PassHandle(file.SafeFileHandle, arguments);
            }

            private static void PassHandle(SafeFileHandle handle, List<string> arguments)
            {
                if (!SetHandleInformation(handle, 1, 1)) throw new Win32Exception(Marshal.GetLastWin32Error());
                arguments.Add("--host-lock");
                arguments.Add(handle.DangerousGetHandle().ToInt64().ToString(System.Globalization.CultureInfo.InvariantCulture));
            }

            public void Dispose()
            {
                foreach (FileStream file in files) file.Dispose();
                files.Clear();
                foreach (SafeFileHandle folder in folders.Values) folder.Dispose();
                folders.Clear();
            }
        }

        internal static void Discard(FileStream stream, string path)
        {
            MarkDeleted(stream.SafeFileHandle, path);
        }

        internal static void Publish(FileStream stream, string destination, bool replace)
        {
            string full = Normalize(destination);
            using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
            {
                stream.Flush(true);
                int status = RenameTo(stream.SafeFileHandle, parent, LeafOf(full), replace);
                if (status < 0) throw Failure(status, full, false);
            }
        }

        internal static void DeleteFile(string path)
        {
            string full = Normalize(path);
            using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
            {
                Hook(full);
                SafeFileHandle handle;
                int status = Open(parent, LeafOf(full), Delete | ReadAttributes | Synchronize, ShareAll, FileOpen, NonDirectoryFile | OpenReparsePoint | SynchronousIo, out handle);
                if (status == NameNotFound) { handle.Dispose(); return; } // as File.Delete: a missing file is no error
                Check(status, full, false, handle);
                using (handle) MarkDeleted(handle, full);
            }
        }

        internal static void DeleteDirectory(string path, bool recursive)
        {
            string full = Normalize(path);
            using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
            {
                Hook(full);
                SafeFileHandle handle;
                uint access = Delete | ReadAttributes | Synchronize | (recursive ? ListDirectory : 0u);
                Check(Open(parent, LeafOf(full), access, ShareAll, FileOpen, DirectoryFile | OpenReparsePoint | SynchronousIo, out handle), full, true, handle);
                using (handle)
                {
                    uint[] tag = AttributeTag(handle);
                    if (recursive && tag != null && (tag[0] & ReparsePointAttribute) == 0) DeleteChildren(handle, full);
                    MarkDeleted(handle, full);
                }
            }
        }

        internal static void SetAttributes(string path, FileAttributes attributes)
        {
            string full = Normalize(path);
            using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
            {
                Hook(full);
                SafeFileHandle handle;
                Check(Open(parent, LeafOf(full), WriteAttributes | ReadAttributes | Synchronize, ShareAll, FileOpen, OpenReparsePoint | SynchronousIo, out handle), full, false, handle);
                using (handle) SetBasic(handle, full, (uint)attributes == 0 ? NormalAttribute : (uint)attributes, 0);
            }
        }

        internal static FileStream CreateStagedFile(string path)
        {
            SetupEngine.Changing("write", path);
            if (WineHost.NativeWine) return new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            if (!Active) throw new IOException("Windows could not verify the setup's working files.");
            return CreateFile(path, true, InstallerBackend.IsElevated() ? SetupEngine.ProtectedFileSecurity(false) : null);
        }

        // a file to write, empty: createNew refuses one that is there
        internal static FileStream Create(string path, bool createNew)
        {
            return CreateFile(path, createNew, null);
        }

        private static FileStream CreateFile(string path, bool createNew, byte[] descriptor)
        {
            string full = Normalize(path);
            using (SafeFileHandle parent = OpenFolder(ParentOf(full), full))
            {
                Hook(full);
                for (int attempt = 0; attempt < 3; attempt++)
                {
                    SafeFileHandle handle;
                    int status = Open(parent, LeafOf(full), GenericWrite | ReadAttributes | WriteAttributes | Delete | Synchronize, 0,
                        createNew || attempt > 0 ? FileCreate : FileOpenIf, NonDirectoryFile | OpenReparsePoint | SynchronousIo, out handle, descriptor);
                    Check(status, full, false, handle);
                    uint[] tag = AttributeTag(handle);
                    bool link = tag == null || IsLink(tag);
                    if (link || Links(handle) != 1)
                    {
                        // a link or a second name of another file: that name goes, never what it points to
                        try { if (!createNew) MarkDeleted(handle, full); }
                        finally { handle.Dispose(); }
                        if (createNew) throw Refused(full, full);
                        continue;
                    }
                    FileStream stream = new FileStream(handle, FileAccess.Write, 4096, false);
                    try { stream.SetLength(0); }
                    catch { stream.Dispose(); throw; } // cov-exclude: SetLength on a file just opened for writing fails only when the disk does
                    return stream;
                }
                throw Refused(full, full); // cov-exclude: each try replaces the link with a new file, so only a link put back three times in a row gets here
            }
        }

        // Check the source before opening or truncating the destination. A path
        // can name something else by the time the copy's metadata is needed.
        internal static void CopyFile(string source, string destination, bool overwrite)
        {
            using (FileStream input = OpenInput(source))
            {
                BasicInfo metadata;
                if (!GetFileInformationByHandleEx(input.SafeFileHandle, 0 /* FileBasicInfo */, out metadata, Marshal.SizeOf(typeof(BasicInfo))))
                    throw new IOException(new Win32Exception(Marshal.GetLastWin32Error()).Message + " (" + source + ")");
                using (FileStream output = Create(destination, !overwrite))
                {
                    input.CopyTo(output, 81920);
                    output.Flush();
                    const FileAttributes kept = FileAttributes.ReadOnly | FileAttributes.Hidden | FileAttributes.System | FileAttributes.Archive | FileAttributes.NotContentIndexed;
                    uint attributes = metadata.FileAttributes & (uint)kept;
                    SetBasic(output.SafeFileHandle, destination, attributes == 0 ? NormalAttribute : attributes, metadata.LastWriteTime);
                }
            }
        }

        // a file (or a file link itself) to another name; replace takes the place of one that is there
        internal static void Rename(string source, string destination, bool replace)
        {
            string from = Normalize(source), to = Normalize(destination);
            using (SafeFileHandle sourceParent = OpenFolder(ParentOf(from), from))
            using (SafeFileHandle destinationParent = OpenFolder(ParentOf(to), to))
            {
                Hook(from);
                SafeFileHandle handle;
                Check(Open(sourceParent, LeafOf(from), Delete | ReadAttributes | Synchronize, ShareAll, FileOpen, NonDirectoryFile | OpenReparsePoint | SynchronousIo, out handle), from, false, handle);
                using (handle)
                {
                    int status = RenameTo(handle, destinationParent, LeafOf(to), replace);
                    if (status == NotSameDevice)
                    {
                        handle.Dispose();
                        CopyFile(from, to, replace);
                        DeleteFile(from);
                        return;
                    }
                    if (status < 0) throw Failure(status, to, false);
                }
            }
        }

        internal static void CreateFolder(string path)
        {
            string full = Normalize(path);
            string anchor = AnchorFor(full, true);
            // the anchor's own path is the user's: made as Windows makes it
            if (!Directory.Exists(anchor)) Directory.CreateDirectory(anchor);
            SafeFileHandle current = OpenAnchor(anchor);
            try
            {
                string walked = anchor;
                foreach (string name in Below(anchor, full))
                {
                    walked = Path.Combine(walked, name);
                    SafeFileHandle next;
                    Check(Open(current, name, ReadAttributes | Synchronize, ShareAll, FileOpenIf, DirectoryFile | OpenReparsePoint | SynchronousIo, out next), walked, true, next);
                    current.Dispose();
                    current = next;
                    if (IsLink(AttributeTag(current))) throw Refused(full, walked);
                }
            }
            finally { current.Dispose(); }
        }

        // ---- folders: the anchor by its path, the rest from it

        private static SafeFileHandle OpenFolder(string folder, string forPath, bool list = false)
        {
            string anchor = AnchorFor(folder, true);
            SafeFileHandle current = OpenAnchor(anchor);
            try
            {
                string walked = anchor;
                foreach (string name in Below(anchor, folder))
                {
                    walked = Path.Combine(walked, name);
                    SafeFileHandle next;
                    uint access = ReadAttributes | Synchronize | (list && Same(walked, folder) ? ListDirectory : 0u);
                    Check(Open(current, name, access, ShareAll, FileOpen, DirectoryFile | OpenReparsePoint | SynchronousIo, out next), walked, true, next);
                    current.Dispose();
                    current = next;
                    if (IsLink(AttributeTag(current))) throw Refused(forPath, walked);
                }
                SafeFileHandle result = current;
                current = null;
                return result;
            }
            finally { if (current != null) current.Dispose(); }
        }

        private static SafeFileHandle OpenAnchor(string anchor)
        {
            string nt = anchor.StartsWith(@"\\", StringComparison.Ordinal) ? @"\??\UNC\" + anchor.Substring(2) : @"\??\" + anchor;
            SafeFileHandle handle;
            Check(Open(null, nt, ReadAttributes | Synchronize, ShareAll, FileOpen, DirectoryFile | SynchronousIo, out handle), anchor, true, handle);
            string final = FinalPath(handle);
            if (final != null)
            {
                string earlier;
                lock (Sync)
                {
                    if (!pinned.TryGetValue(anchor, out earlier)) pinned[anchor] = final;
                }
                if (earlier != null && !String.Equals(earlier, final, StringComparison.OrdinalIgnoreCase))
                {
                    handle.Dispose();
                    throw new LinkRefusedException(String.Format(InstallerText.T("No se cambió nada en {0}: esa carpeta ya no es la que era cuando empezó el instalador (se movió o se cambió por un vínculo del sistema). Cierra el instalador y vuelve a abrirlo."), anchor));
                }
            }
            return handle;
        }

        // the longest anchor that holds path (itself included when self)
        private static string AnchorFor(string path, bool self)
        {
            if (!WineHost.NativeWine) return Path.GetPathRoot(path);
            string best = null;
            foreach (string anchor in Anchors())
            {
                if (!(self && Same(path, anchor)) && !Under(path, anchor)) continue;
                if (best == null || anchor.Length > best.Length) best = anchor;
            }
            return best ?? Path.GetPathRoot(path);
        }

        private static List<string> Anchors()
        {
            lock (Sync)
            {
                if (systemAnchors == null)
                {
                    systemAnchors = new List<string>();
                    foreach (Environment.SpecialFolder folder in new Environment.SpecialFolder[]
                    {
                        Environment.SpecialFolder.LocalApplicationData, Environment.SpecialFolder.ApplicationData,
                        Environment.SpecialFolder.CommonApplicationData, Environment.SpecialFolder.DesktopDirectory,
                        Environment.SpecialFolder.CommonDesktopDirectory, Environment.SpecialFolder.StartMenu,
                        Environment.SpecialFolder.CommonStartMenu, Environment.SpecialFolder.ProgramFiles,
                        Environment.SpecialFolder.ProgramFilesX86
                    })
                    {
                        try
                        {
                            string path = Environment.GetFolderPath(folder);
                            if (!String.IsNullOrWhiteSpace(path)) systemAnchors.Add(Normalize(path));
                        }
                        catch { } // cov-exclude: Windows answers its own folders
                    }
                    try { systemAnchors.Add(Normalize(Path.GetTempPath())); }
                    catch { } // cov-exclude: Windows answers the temporary folder
                }
                List<string> all = new List<string>(trusted);
                all.AddRange(systemAnchors);
                return all;
            }
        }

        // ---- a folder's contents, deleted from its handle

        private static void DeleteChildren(SafeFileHandle folder, string folderPath)
        {
            foreach (KeyValuePair<string, uint> entry in List(folder, folderPath))
            {
                string childPath = Path.Combine(folderPath, entry.Key);
                Hook(childPath);
                bool plainFolder = (entry.Value & DirectoryAttribute) != 0 && (entry.Value & ReparsePointAttribute) == 0;
                SafeFileHandle child;
                Check(Open(folder, entry.Key, Delete | ReadAttributes | Synchronize | (plainFolder ? ListDirectory : 0u), ShareAll, FileOpen,
                    OpenReparsePoint | SynchronousIo | (plainFolder ? DirectoryFile : 0u), out child), childPath, plainFolder, child);
                using (child)
                {
                    uint[] tag = AttributeTag(child);
                    // what it is now, not what the listing said: a folder swapped for a link is deleted as the link
                    if (plainFolder && tag != null && (tag[0] & DirectoryAttribute) != 0 && (tag[0] & ReparsePointAttribute) == 0) DeleteChildren(child, childPath);
                    MarkDeleted(child, childPath);
                }
            }
        }

        private static List<KeyValuePair<string, uint>> List(SafeFileHandle folder, string folderPath)
        {
            List<KeyValuePair<string, uint>> entries = new List<KeyValuePair<string, uint>>();
            const int size = 65536;
            IntPtr buffer = Marshal.AllocHGlobal(size);
            try
            {
                bool first = true;
                while (true)
                {
                    if (!GetFileInformationByHandleEx(folder, first ? FileFullDirectoryRestartInfo : FileFullDirectoryInfo, buffer, size))
                    {
                        int error = Marshal.GetLastWin32Error();
                        if (error == 18) break; // ERROR_NO_MORE_FILES
                        throw new IOException(new Win32Exception(error).Message + " (" + folderPath + ")"); // cov-exclude: the listing of a folder just opened fails only when the disk does
                    }
                    first = false;
                    int offset = 0;
                    while (true)
                    {
                        IntPtr item = new IntPtr(buffer.ToInt64() + offset);
                        int next = Marshal.ReadInt32(item, 0);
                        uint attributes = (uint)Marshal.ReadInt32(item, 56);
                        int nameBytes = Marshal.ReadInt32(item, 60);
                        string name = Marshal.PtrToStringUni(new IntPtr(item.ToInt64() + 68), nameBytes / 2);
                        if (name != "." && name != "..") entries.Add(new KeyValuePair<string, uint>(name, attributes));
                        if (next == 0) break;
                        offset += next;
                    }
                }
            }
            finally { Marshal.FreeHGlobal(buffer); }
            return entries;
        }

        // ---- handles

        private static void MarkDeleted(SafeFileHandle handle, string path)
        {
            IntPtr flag = Marshal.AllocHGlobal(4);
            try
            {
                Marshal.WriteInt32(flag, 1);
                IoStatusBlock io;
                int status = NtSetInformationFile(handle, out io, flag, 1, FileDispositionInformation);
                if (status < 0) throw Failure(status, path, false);
            }
            finally { Marshal.FreeHGlobal(flag); }
        }

        // as MoveFileEx: over a file in use (open with delete sharing) the POSIX
        // way where Windows 10 1709+ and the file system have it, else the old way
        private static int RenameTo(SafeFileHandle handle, SafeFileHandle folder, string name, bool replace)
        {
            if (replace)
            {
                int status = RenameTo(handle, folder, name, 0x3 /* REPLACE_IF_EXISTS | POSIX_SEMANTICS */, FileRenameInformationEx);
                if (status >= 0 || status == NotSameDevice || status == NameCollision || RtlNtStatusToDosError(status) == 5) return status;
            }
            return RenameTo(handle, folder, name, replace ? 1 : 0, FileRenameInformation);
        }

        private static int RenameTo(SafeFileHandle handle, SafeFileHandle folder, string name, int flags, int infoClass)
        {
            // FILE_RENAME_INFORMATION: ReplaceIfExists, RootDirectory, FileNameLength, FileName
            int rootOffset = IntPtr.Size, lengthOffset = 2 * IntPtr.Size, nameOffset = lengthOffset + 4;
            byte[] nameBytes = Encoding.Unicode.GetBytes(name);
            int size = nameOffset + nameBytes.Length + 2;
            IntPtr buffer = Marshal.AllocHGlobal(size);
            bool added = false;
            try
            {
                for (int i = 0; i < size; i++) Marshal.WriteByte(buffer, i, 0);
                Marshal.WriteInt32(buffer, 0, flags);
                folder.DangerousAddRef(ref added);
                Marshal.WriteIntPtr(buffer, rootOffset, folder.DangerousGetHandle());
                Marshal.WriteInt32(buffer, lengthOffset, nameBytes.Length);
                Marshal.Copy(nameBytes, 0, new IntPtr(buffer.ToInt64() + nameOffset), nameBytes.Length);
                IoStatusBlock io;
                return NtSetInformationFile(handle, out io, buffer, size, infoClass);
            }
            finally
            {
                if (added) folder.DangerousRelease();
                Marshal.FreeHGlobal(buffer);
            }
        }

        private static void SetBasic(SafeFileHandle handle, string path, uint attributes, long lastWrite)
        {
            BasicInfo info = new BasicInfo { LastWriteTime = lastWrite, FileAttributes = attributes };
            if (!SetFileInformationByHandle(handle, 0 /* FileBasicInfo */, ref info, Marshal.SizeOf(typeof(BasicInfo))))
                throw new IOException(new Win32Exception(Marshal.GetLastWin32Error()).Message + " (" + path + ")"); // cov-exclude: setting the attributes of a handle opened for it fails only when the disk does
        }

        // attributes and reparse tag, or null
        private static uint[] AttributeTag(SafeFileHandle handle)
        {
            IntPtr buffer = Marshal.AllocHGlobal(8);
            try
            {
                if (!GetFileInformationByHandleEx(handle, 9 /* FileAttributeTagInfo */, buffer, 8)) return null;
                return new uint[] { (uint)Marshal.ReadInt32(buffer, 0), (uint)Marshal.ReadInt32(buffer, 4) };
            }
            finally { Marshal.FreeHGlobal(buffer); }
        }

        private static int Links(SafeFileHandle handle)
        {
            IntPtr buffer = Marshal.AllocHGlobal(24);
            try
            {
                if (!GetFileInformationByHandleEx(handle, 1 /* FileStandardInfo */, buffer, 24)) return -1;
                return Marshal.ReadInt32(buffer, 16);
            }
            finally { Marshal.FreeHGlobal(buffer); }
        }

        // a junction or a symbolic link (a name surrogate); OneDrive's and other placeholders are not
        private static bool IsLink(uint[] tag)
        {
            return tag == null || ((tag[0] & ReparsePointAttribute) != 0 && (tag[1] & 0x20000000) != 0);
        }

        private static string FinalPath(SafeFileHandle handle)
        {
            StringBuilder text = new StringBuilder(1024);
            int length = GetFinalPathNameByHandleW(handle, text, text.Capacity, 0);
            // cov-exclude-begin: the handle is of an anchor (a drive root or a share), whose final path is far under 1024 characters
            if (length > text.Capacity)
            {
                text = new StringBuilder(length + 1);
                length = GetFinalPathNameByHandleW(handle, text, text.Capacity, 0);
            }
            // cov-exclude-end
            return length > 0 && length < text.Capacity ? text.ToString(0, length) : null;
        }

        private static int Open(SafeFileHandle root, string name, uint access, uint share, uint disposition, uint options,
            out SafeFileHandle handle, byte[] descriptor = null)
        {
            IntPtr text = Marshal.StringToHGlobalUni(name);
            IntPtr unicode = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(UnicodeString)));
            bool added = false;
            GCHandle security = new GCHandle();
            try
            {
                UnicodeString value = new UnicodeString { Length = (ushort)(name.Length * 2), MaximumLength = (ushort)(name.Length * 2 + 2), Buffer = text };
                Marshal.StructureToPtr(value, unicode, false);
                ObjectAttributes attributes = new ObjectAttributes { Length = Marshal.SizeOf(typeof(ObjectAttributes)), ObjectName = unicode, Attributes = 0x40 /* OBJ_CASE_INSENSITIVE */ };
                if (descriptor != null)
                {
                    security = GCHandle.Alloc(descriptor, GCHandleType.Pinned);
                    attributes.SecurityDescriptor = security.AddrOfPinnedObject();
                }
                if (root != null)
                {
                    root.DangerousAddRef(ref added);
                    attributes.RootDirectory = root.DangerousGetHandle();
                }
                IoStatusBlock io;
                return NtCreateFile(out handle, access, ref attributes, out io, IntPtr.Zero, NormalAttribute, share, disposition, options, IntPtr.Zero, 0);
            }
            finally
            {
                if (security.IsAllocated) security.Free();
                if (added) root.DangerousRelease();
                Marshal.FreeHGlobal(unicode);
                Marshal.FreeHGlobal(text);
            }
        }

        private static void Check(int status, string path, bool folder, SafeFileHandle handle)
        {
            if (status >= 0) return;
            if (handle != null) handle.Dispose();
            throw Failure(status, path, folder);
        }

        // as .NET's own calls fail, so the setup's handling stays the same
        private static Exception Failure(int status, string path, bool folder)
        {
            int error = RtlNtStatusToDosError(status);
            if (error == 2) return folder ? (Exception)new DirectoryNotFoundException("Could not find a part of the path '" + path + "'.") : new FileNotFoundException("Could not find file '" + path + "'.", path);
            if (error == 3) return new DirectoryNotFoundException("Could not find a part of the path '" + path + "'.");
            if (error == 5) return new UnauthorizedAccessException("Access to the path '" + path + "' is denied.");
            return new IOException(new Win32Exception(error).Message + " (" + path + ")", unchecked((int)0x80070000) | error);
        }

        private static Exception Refused(string path, string link)
        {
            SetupDiagnostics.Info("Refused to change '" + path + "': '" + link + "' is a link (junction or symbolic link) below a folder the setup works in.");
            return new LinkRefusedException(String.Format(InstallerText.T("No se cambió {0}: {1} es un vínculo del sistema (una unión o un enlace simbólico), y el instalador no lo sigue cuando cambia archivos como administrador. Pon allí la carpeta real o quita el vínculo y vuelve a intentarlo."), path, link));
        }

        private static void Hook(string path)
        {
            Action<string> hook = BeforeOpen;
            if (hook != null) hook(path);
        }

        // ---- paths

        internal static string Normalize(string path)
        {
            string full = Path.GetFullPath(path);
            if (full.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase)) full = @"\\" + full.Substring(8);
            else if (full.StartsWith(@"\\?\", StringComparison.Ordinal)) full = full.Substring(4);
            string root = Path.GetPathRoot(full);
            return full.Length > root.Length ? full.TrimEnd('\\') : full;
        }

        private static string ParentOf(string full)
        {
            string parent = Path.GetDirectoryName(full);
            if (String.IsNullOrEmpty(parent)) throw new IOException("No folder above '" + full + "'.");
            return parent;
        }

        private static string LeafOf(string full) { return Path.GetFileName(full); }

        private static bool Same(string a, string b) { return String.Equals(a, b, StringComparison.OrdinalIgnoreCase); }

        private static bool Under(string path, string folder)
        {
            string prefix = folder.EndsWith("\\", StringComparison.Ordinal) ? folder : folder + "\\";
            return path.Length > prefix.Length && path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase);
        }

        private static string[] Below(string anchor, string path)
        {
            if (Same(anchor, path)) return new string[0];
            return path.Substring(anchor.Length).Split(new char[] { '\\' }, StringSplitOptions.RemoveEmptyEntries);
        }

        // ---- Windows

        private const uint Delete = 0x00010000, Synchronize = 0x00100000, ReadAttributes = 0x80, WriteAttributes = 0x100,
            ListDirectory = 0x1, GenericWrite = 0x40000000, ShareAll = 7;
        private const uint FileOpen = 1, FileCreate = 2, FileOpenIf = 3;
        private const uint DirectoryFile = 0x1, SynchronousIo = 0x20, NonDirectoryFile = 0x40, OpenReparsePoint = 0x00200000;
        private const uint DirectoryAttribute = 0x10, ReparsePointAttribute = 0x400, NormalAttribute = 0x80;
        private const int NameNotFound = unchecked((int)0xC0000034), NameCollision = unchecked((int)0xC0000035), NotSameDevice = unchecked((int)0xC00000D4);
        private const int FileRenameInformation = 10, FileDispositionInformation = 13, FileRenameInformationEx = 65;
        private const int FileFullDirectoryInfo = 14, FileFullDirectoryRestartInfo = 15;

        [StructLayout(LayoutKind.Sequential)]
        private struct UnicodeString { public ushort Length; public ushort MaximumLength; public IntPtr Buffer; }

        [StructLayout(LayoutKind.Sequential)]
        private struct ObjectAttributes
        {
            public int Length;
            public IntPtr RootDirectory;
            public IntPtr ObjectName;
            public uint Attributes;
            public IntPtr SecurityDescriptor;
            public IntPtr SecurityQualityOfService;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct IoStatusBlock { public IntPtr Status; public IntPtr Information; }

        [StructLayout(LayoutKind.Sequential)]
        private struct BasicInfo { public long CreationTime, LastAccessTime, LastWriteTime, ChangeTime; public uint FileAttributes; }

        [DllImport("ntdll.dll")]
        private static extern int NtCreateFile(out SafeFileHandle handle, uint access, ref ObjectAttributes attributes, out IoStatusBlock status,
            IntPtr allocationSize, uint fileAttributes, uint share, uint disposition, uint options, IntPtr eaBuffer, uint eaLength);

        [DllImport("ntdll.dll")]
        private static extern int NtSetInformationFile(SafeFileHandle handle, out IoStatusBlock status, IntPtr information, int length, int infoClass);

        [DllImport("ntdll.dll")]
        private static extern int RtlNtStatusToDosError(int status);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetHandleInformation(SafeFileHandle file, uint mask, uint flags);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetFileInformationByHandleEx(SafeFileHandle file, int infoClass, IntPtr buffer, int size);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetFileInformationByHandleEx(SafeFileHandle file, int infoClass, out BasicInfo info, int size);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetFileInformationByHandle(SafeFileHandle file, int infoClass, ref BasicInfo info, int size);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern int GetFinalPathNameByHandleW(SafeFileHandle file, StringBuilder path, int length, int flags);
    }
}
