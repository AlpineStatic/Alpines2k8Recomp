using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Xml.Linq;

namespace Alpine.RecompSetup
{
    public sealed class DiscSource
    {
        public bool IsIso { get; set; }
        public string SourcePath { get; set; } = "";
        public long TotalBytes { get; set; }
        public string Summary { get; set; } = "";
    }

    public sealed class InstallResult
    {
        public string Status { get; set; } = "";
        public string Destination { get; set; } = "";
    }

    public static class Engine
    {
        public const string ExpectedXexSha256 = "981A57143B0A665B2220F72366E1368C5374B91C77A22D93945439D51A2CD28F";
        public const string ManifestFileName = "Alpines2k8Recomp.install.xml";
        public const string IconFileName = "Alpines2k8Recomp.ico";
        public const string ShortcutFileName = "Alpines2k8Recomp.lnk";
        public static readonly string[] RequiredDiscFiles = { "default.xex", "0A", "0B", "1A", "1B" };

        private const long MaxPayloadBytes = 256L * 1024 * 1024;
        private const int MaxPayloadEntries = 200;
        private const long ExtraSpaceMarginBytes = 128L * 1024 * 1024;

        static Engine()
        {
            AppContext.SetSwitch("Switch.System.IO.UseLegacyPathHandling", false);
            AppContext.SetSwitch("Switch.System.IO.BlockLongPaths", false);
        }

        public static string DefaultInstallFolder()
        {
            string localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            return Path.Combine(localAppData, "Alpines2k8Recomp");
        }

        public static DiscSource ValidateSource(string rawPath, CancellationToken ct = default)
        {
            string cleaned = (rawPath ?? "").Trim().Trim('"');
            if (cleaned.Length == 0)
                throw new IOException("Choose your All-Pro Football 2K8 Xbox 360 ISO or extracted disc folder.");

            string full = Path.GetFullPath(cleaned);
            if (File.Exists(full))
            {
                string ext = Path.GetExtension(full);
                if (string.Equals(ext, ".iso", StringComparison.OrdinalIgnoreCase))
                    return ValidateIsoSource(full, ct);

                string fileName = Path.GetFileName(full);
                if (string.Equals(fileName, "default.xex", StringComparison.OrdinalIgnoreCase))
                {
                    string? parent = Path.GetDirectoryName(full);
                    if (string.IsNullOrEmpty(parent))
                        throw new IOException("Could not resolve the extracted disc folder.");
                    return ValidateFolderSource(parent, ct);
                }

                throw new IOException("Select an Xbox 360 .iso file or default.xex inside an extracted disc folder.");
            }

            if (Directory.Exists(full))
                return ValidateFolderSource(full, ct);

            throw new IOException("The selected ISO or disc folder could not be found.");
        }

        private static DiscSource ValidateIsoSource(string isoPath, CancellationToken ct)
        {
            using (var image = new XdvdfsImage(isoPath))
            {
                var missing = new List<string>();
                long total = 0;
                XdvdfsEntry? xex = null;

                foreach (string name in RequiredDiscFiles)
                {
                    if (!image.TryGetFile(name, out XdvdfsEntry? entry) || entry == null)
                    {
                        missing.Add(name);
                    }
                    else
                    {
                        total += entry.Size;
                        if (string.Equals(name, "default.xex", StringComparison.OrdinalIgnoreCase))
                            xex = entry;
                    }
                }

                if (missing.Count > 0 || xex == null)
                    throw new IOException("ISO is missing required game files: " + string.Join(", ", missing) + ".");

                string hash = image.ComputeSha256(xex, ct);
                if (!string.Equals(hash, ExpectedXexSha256, StringComparison.OrdinalIgnoreCase))
                    throw new IOException("This ISO does not match All-Pro Football 2K8 (Xbox 360, USA, rev 0.0.0.2).");

                double gb = total / (1024.0 * 1024.0 * 1024.0);
                return new DiscSource
                {
                    IsIso = true,
                    SourcePath = isoPath,
                    TotalBytes = total,
                    Summary = "Verified Xbox 360 USA ISO (" + gb.ToString("0.00") + " GB to extract). Click Install."
                };
            }
        }

        private static DiscSource ValidateFolderSource(string folderPath, CancellationToken ct)
        {
            string normalized = folderPath.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            var missing = new List<string>();
            long total = 0;

            foreach (string name in RequiredDiscFiles)
            {
                string filePath = Path.Combine(normalized, name);
                if (!File.Exists(filePath))
                    missing.Add(name);
                else
                    total += new FileInfo(filePath).Length;
            }

            if (missing.Count > 0)
                throw new IOException("Disc folder is missing required files: " + string.Join(", ", missing) + ".");

            string xexPath = Path.Combine(normalized, "default.xex");
            string hash = HashFileSha256(xexPath, ct);
            if (!string.Equals(hash, ExpectedXexSha256, StringComparison.OrdinalIgnoreCase))
                throw new IOException("This disc folder does not match All-Pro Football 2K8 (Xbox 360, USA, rev 0.0.0.2).");

            double gb = total / (1024.0 * 1024.0 * 1024.0);
            return new DiscSource
            {
                IsIso = false,
                SourcePath = normalized,
                TotalBytes = total,
                Summary = "Verified extracted USA disc folder (" + gb.ToString("0.00") + " GB). Click Install."
            };
        }

        public static string ValidateDestination(string rawPath)
        {
            string cleaned = (rawPath ?? "").Trim().Trim('"');
            if (cleaned.Length == 0)
                throw new IOException("Choose an install folder.");

            string full = Path.GetFullPath(cleaned).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            string? root = Path.GetPathRoot(full);
            if (string.IsNullOrEmpty(root))
                throw new IOException("Choose a valid install folder.");

            string normalizedRoot = root.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            if (string.Equals(full, normalizedRoot, StringComparison.OrdinalIgnoreCase))
                throw new IOException("Choose a subfolder instead of a drive root.");

            string windowsDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows)
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            if (!string.IsNullOrEmpty(windowsDir) &&
                (string.Equals(full, windowsDir, StringComparison.OrdinalIgnoreCase) ||
                 full.StartsWith(windowsDir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)))
            {
                throw new IOException("Cannot install inside the Windows folder.");
            }

            for (DirectoryInfo? ancestor = new DirectoryInfo(full); ancestor != null; ancestor = ancestor.Parent)
            {
                if (ancestor.Exists && (ancestor.Attributes & FileAttributes.ReparsePoint) != 0)
                    throw new IOException("Choose a real folder without linked parent folders.");
            }

            return full;
        }

        public static bool CanUninstall(string rawDest)
        {
            try
            {
                string dest = ValidateDestination(rawDest);
                if (!Directory.Exists(dest))
                    return false;
                return File.Exists(Path.Combine(dest, ManifestFileName)) ||
                       File.Exists(Path.Combine(dest, "apf2k8.exe"));
            }
            catch
            {
                return false;
            }
        }

        public static void EnsureGameClosed()
        {
            foreach (Process proc in Process.GetProcessesByName("apf2k8"))
            {
                using (proc)
                {
                    throw new IOException("Close All-Pro Football 2K8 (apf2k8.exe) before continuing.");
                }
            }
        }

        public static InstallResult Install(
            string sourcePath,
            string destPath,
            bool createShortcuts,
            Action<string>? onStatus,
            CancellationToken ct = default)
        {
            onStatus?.Invoke("Checking disc source...");
            DiscSource source = ValidateSource(sourcePath, ct);
            string dest = ValidateDestination(destPath);
            EnsureGameClosed();

            string inputDir = Path.Combine(dest, "input");
            bool sourceIsDestInput = !source.IsIso &&
                string.Equals(
                    Path.GetFullPath(source.SourcePath).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
                    Path.GetFullPath(inputDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
                    StringComparison.OrdinalIgnoreCase);

            long requiredBytes = sourceIsDestInput ? ExtraSpaceMarginBytes : (source.TotalBytes + ExtraSpaceMarginBytes);
            CheckDiskSpace(dest, requiredBytes);

            Directory.CreateDirectory(dest);
            Directory.CreateDirectory(inputDir);
            Directory.CreateDirectory(Path.Combine(dest, "run"));
            Directory.CreateDirectory(Path.Combine(dest, "mods"));

            var installedFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            onStatus?.Invoke("Extracting Alpines2k8Recomp files...");
            ExtractPayload(dest, installedFiles, ct);
            WriteIcon(dest, installedFiles);

            if (!sourceIsDestInput)
            {
                if (source.IsIso)
                    ExtractIsoFiles(source, inputDir, dest, installedFiles, onStatus, ct);
                else
                    CopyDiscFiles(source, inputDir, dest, installedFiles, onStatus, ct);
            }
            else
            {
                foreach (string name in RequiredDiscFiles)
                    installedFiles.Add("input/" + name);
            }

            var createdShortcuts = new List<string>();
            if (createShortcuts)
            {
                onStatus?.Invoke("Creating shortcuts...");
                string targetCmd = Path.Combine(dest, "scripts", "play-1080p.cmd");
                string iconPath = Path.Combine(dest, "apf2k8.exe");

                string desktop = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
                if (!string.IsNullOrEmpty(desktop))
                {
                    string lnk = Path.Combine(desktop, ShortcutFileName);
                    CreateShortcut(lnk, targetCmd, dest, iconPath);
                    createdShortcuts.Add(lnk);
                }

                string programs = Environment.GetFolderPath(Environment.SpecialFolder.Programs);
                if (!string.IsNullOrEmpty(programs))
                {
                    string lnk = Path.Combine(programs, ShortcutFileName);
                    CreateShortcut(lnk, targetCmd, dest, iconPath);
                    createdShortcuts.Add(lnk);
                }
            }

            WriteManifest(dest, installedFiles, createdShortcuts);
            return new InstallResult
            {
                Destination = dest,
                Status = "Installed Alpines2k8Recomp. Launch it from the Desktop shortcut or scripts\\play-1080p.cmd."
            };
        }

        public static InstallResult Uninstall(string destPath, Action<string>? onStatus)
        {
            string dest = ValidateDestination(destPath);
            EnsureGameClosed();

            if (!Directory.Exists(dest))
                throw new IOException("The selected install folder does not exist.");

            string manifestPath = Path.Combine(dest, ManifestFileName);
            var filesToRemove = new List<string>();
            var shortcutsToRemove = new List<string>();

            if (File.Exists(manifestPath))
            {
                XDocument doc = XDocument.Load(manifestPath);
                XElement? root = doc.Root;
                if (root != null)
                {
                    foreach (XElement el in root.Elements("File"))
                    {
                        string rel = (string?)el.Attribute("path") ?? "";
                        if (rel.Length > 0)
                            filesToRemove.Add(rel);
                    }
                    foreach (XElement el in root.Elements("Shortcut"))
                    {
                        string lnk = (string?)el.Attribute("path") ?? "";
                        if (lnk.Length > 0)
                            shortcutsToRemove.Add(lnk);
                    }
                }
            }
            else
            {
                foreach (string rel in ListPayloadRelativePaths())
                    filesToRemove.Add(rel);
                filesToRemove.Add(IconFileName);
                foreach (string name in RequiredDiscFiles)
                    filesToRemove.Add("input/" + name);
            }

            onStatus?.Invoke("Removing installed files...");
            foreach (string lnk in shortcutsToRemove)
            {
                try
                {
                    if (File.Exists(lnk) && string.Equals(Path.GetExtension(lnk), ".lnk", StringComparison.OrdinalIgnoreCase))
                        File.Delete(lnk);
                }
                catch { }
            }

            foreach (string rel in filesToRemove)
            {
                string normalizedRel = rel.Replace('\\', '/');
                if (normalizedRel.StartsWith("run/user/", StringComparison.OrdinalIgnoreCase) ||
                    normalizedRel.StartsWith("mods/", StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }

                string target = SafeInside(dest, normalizedRel);
                if (File.Exists(target))
                    File.Delete(target);
            }

            if (File.Exists(manifestPath))
                File.Delete(manifestPath);

            RemoveEmptyDirectories(dest);

            bool hasSaves = Directory.Exists(Path.Combine(dest, "run", "user")) &&
                            Directory.EnumerateFileSystemEntries(Path.Combine(dest, "run", "user")).Any();
            bool hasMods = Directory.Exists(Path.Combine(dest, "mods")) &&
                           Directory.EnumerateFileSystemEntries(Path.Combine(dest, "mods")).Any();

            string note = (hasSaves || hasMods)
                ? "Uninstalled Alpines2k8Recomp. Your saves and mods were kept."
                : "Uninstalled Alpines2k8Recomp.";

            return new InstallResult { Destination = dest, Status = note };
        }

        public static string LicenseText()
        {
            var sb = new StringBuilder();
            using (Stream stream = GetResourceStream("Alpine.Payload"))
            using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
            {
                AppendZipText(zip, "THIRD_PARTY_LICENSES.md", sb);
                if (sb.Length > 0)
                    sb.AppendLine().AppendLine(new string('=', 60)).AppendLine();
                AppendZipText(zip, "LICENSE", sb);
            }
            string text = sb.ToString();
            return text.Length > 0 ? text.Replace("\r\n", "\n").Replace("\n", Environment.NewLine) : "License text not found.";
        }

        private static void AppendZipText(ZipArchive zip, string entryName, StringBuilder sb)
        {
            ZipArchiveEntry? entry = zip.Entries.FirstOrDefault(e => string.Equals(e.FullName.Replace('\\', '/'), entryName, StringComparison.OrdinalIgnoreCase));
            if (entry == null)
                return;
            using (var reader = new StreamReader(entry.Open(), Encoding.UTF8))
                sb.Append(reader.ReadToEnd());
        }

        private static List<string> ListPayloadRelativePaths()
        {
            var list = new List<string>();
            using (Stream stream = GetResourceStream("Alpine.Payload"))
            using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
            {
                foreach (ZipArchiveEntry entry in zip.Entries)
                {
                    if (entry.FullName.EndsWith("/", StringComparison.Ordinal) || entry.FullName.EndsWith("\\", StringComparison.Ordinal))
                        continue;
                    list.Add(entry.FullName.Replace('\\', '/'));
                }
            }
            return list;
        }

        private static void ExtractPayload(string dest, HashSet<string> installedFiles, CancellationToken ct)
        {
            using (Stream stream = GetResourceStream("Alpine.Payload"))
            using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
            {
                long totalBytes = 0;
                int count = 0;

                foreach (ZipArchiveEntry entry in zip.Entries)
                {
                    ct.ThrowIfCancellationRequested();
                    if (entry.FullName.EndsWith("/", StringComparison.Ordinal) || entry.FullName.EndsWith("\\", StringComparison.Ordinal))
                        continue;

                    string rel = entry.FullName.Replace('\\', '/');
                    if (rel.StartsWith("/", StringComparison.Ordinal) || rel.Contains(":") ||
                        rel.Split('/').Any(p => p == ".." || p == "." || p.Length == 0))
                    {
                        throw new IOException("Invalid path inside installer payload: " + rel);
                    }

                    count++;
                    totalBytes += entry.Length;
                    if (count > MaxPayloadEntries || totalBytes > MaxPayloadBytes)
                        throw new IOException("Installer payload exceeds expected limits.");

                    string target = SafeInside(dest, rel);
                    string? parent = Path.GetDirectoryName(target);
                    if (!string.IsNullOrEmpty(parent))
                        Directory.CreateDirectory(parent);

                    string tmp = target + ".tmp";
                    if (File.Exists(tmp))
                        File.Delete(tmp);

                    using (Stream input = entry.Open())
                    using (var output = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536))
                    {
                        input.CopyTo(output);
                    }

                    if (File.Exists(target))
                        File.Delete(target);
                    File.Move(tmp, target);
                    installedFiles.Add(rel);
                }
            }
        }

        private static void WriteIcon(string dest, HashSet<string> installedFiles)
        {
            string iconPath = SafeInside(dest, IconFileName);
            using (Stream stream = GetResourceStream("Alpine.Icon"))
            using (var output = new FileStream(iconPath, FileMode.Create, FileAccess.Write, FileShare.None))
            {
                stream.CopyTo(output);
            }
            installedFiles.Add(IconFileName);
        }

        private static void ExtractIsoFiles(
            DiscSource source,
            string inputDir,
            string dest,
            HashSet<string> installedFiles,
            Action<string>? onStatus,
            CancellationToken ct)
        {
            using (var image = new XdvdfsImage(source.SourcePath))
            {
                long doneBeforeFile = 0;
                int lastPct = -1;

                foreach (string name in RequiredDiscFiles)
                {
                    if (!image.TryGetFile(name, out XdvdfsEntry? entry) || entry == null)
                        throw new IOException("ISO is missing required file: " + name);

                    string target = SafeInside(dest, "input/" + name);
                    long capturedBefore = doneBeforeFile;
                    image.ExtractFile(entry, target, (fileDone, _) =>
                    {
                        int pct = source.TotalBytes > 0
                            ? (int)Math.Min(100, ((capturedBefore + fileDone) * 100L) / source.TotalBytes)
                            : 100;
                        if (pct != lastPct)
                        {
                            lastPct = pct;
                            onStatus?.Invoke("Extracting " + name + " (" + pct + "% overall)...");
                        }
                    }, ct);

                    doneBeforeFile += entry.Size;
                    installedFiles.Add("input/" + name);
                }
            }
        }

        private static void CopyDiscFiles(
            DiscSource source,
            string inputDir,
            string dest,
            HashSet<string> installedFiles,
            Action<string>? onStatus,
            CancellationToken ct)
        {
            byte[] buffer = new byte[4 * 1024 * 1024];
            long totalCopied = 0;
            int lastPct = -1;

            foreach (string name in RequiredDiscFiles)
            {
                string srcFile = Path.Combine(source.SourcePath, name);
                string dstFile = SafeInside(dest, "input/" + name);
                string tmpFile = dstFile + ".tmp";
                if (File.Exists(tmpFile))
                    File.Delete(tmpFile);

                try
                {
                    using (var input = new FileStream(srcFile, FileMode.Open, FileAccess.Read, FileShare.Read, 65536))
                    using (var output = new FileStream(tmpFile, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536))
                    {
                        int read;
                        while ((read = input.Read(buffer, 0, buffer.Length)) > 0)
                        {
                            ct.ThrowIfCancellationRequested();
                            output.Write(buffer, 0, read);
                            totalCopied += read;
                            int pct = source.TotalBytes > 0
                                ? (int)Math.Min(100, (totalCopied * 100L) / source.TotalBytes)
                                : 100;
                            if (pct != lastPct)
                            {
                                lastPct = pct;
                                onStatus?.Invoke("Copying " + name + " (" + pct + "% overall)...");
                            }
                        }
                        output.Flush();
                    }

                    if (File.Exists(dstFile))
                        File.Delete(dstFile);
                    File.Move(tmpFile, dstFile);
                    installedFiles.Add("input/" + name);
                }
                catch
                {
                    try { if (File.Exists(tmpFile)) File.Delete(tmpFile); } catch { }
                    throw;
                }
            }
        }

        private static void WriteManifest(string dest, HashSet<string> files, List<string> shortcuts)
        {
            var root = new XElement("Install",
                new XAttribute("product", "Alpines2k8Recomp"),
                new XAttribute("version", "0.5.0"),
                new XAttribute("utc", DateTime.UtcNow.ToString("o")));

            foreach (string rel in files.OrderBy(f => f, StringComparer.OrdinalIgnoreCase))
                root.Add(new XElement("File", new XAttribute("path", rel)));
            foreach (string lnk in shortcuts)
                root.Add(new XElement("Shortcut", new XAttribute("path", lnk)));

            new XDocument(root).Save(SafeInside(dest, ManifestFileName));
        }

        private static void CreateShortcut(string shortcutPath, string targetPath, string workingDir, string iconPath)
        {
            Type? shellType = Type.GetTypeFromProgID("WScript.Shell");
            if (shellType == null)
                return;

            object? shell = Activator.CreateInstance(shellType);
            if (shell == null)
                return;

            object? shortcut = shellType.InvokeMember("CreateShortcut", BindingFlags.InvokeMethod, null, shell, new object[] { shortcutPath });
            if (shortcut == null)
                return;

            Type scType = shortcut.GetType();
            scType.InvokeMember("TargetPath", BindingFlags.SetProperty, null, shortcut, new object[] { targetPath });
            scType.InvokeMember("WorkingDirectory", BindingFlags.SetProperty, null, shortcut, new object[] { workingDir });
            scType.InvokeMember("WindowStyle", BindingFlags.SetProperty, null, shortcut, new object[] { 7 });
            scType.InvokeMember("Description", BindingFlags.SetProperty, null, shortcut, new object[] { "All-Pro Football 2K8 Recomp" });
            scType.InvokeMember("IconLocation", BindingFlags.SetProperty, null, shortcut, new object[] { iconPath + ",0" });
            scType.InvokeMember("Save", BindingFlags.InvokeMethod, null, shortcut, null);
        }

        private static void CheckDiskSpace(string dest, long requiredBytes)
        {
            string? root = Path.GetPathRoot(dest);
            if (string.IsNullOrEmpty(root) || root.Length < 2 || root[1] != ':')
                return;

            var drive = new DriveInfo(root);
            if (drive.IsReady && drive.AvailableFreeSpace < requiredBytes)
            {
                double needGb = requiredBytes / (1024.0 * 1024.0 * 1024.0);
                double availGb = drive.AvailableFreeSpace / (1024.0 * 1024.0 * 1024.0);
                throw new IOException("Not enough free space on " + drive.Name + " (need " + needGb.ToString("0.0") + " GB, have " + availGb.ToString("0.0") + " GB).");
            }
        }

        private static void RemoveEmptyDirectories(string root)
        {
            if (!Directory.Exists(root))
                return;

            string[] dirs = Directory.GetDirectories(root, "*", SearchOption.AllDirectories)
                .OrderByDescending(d => d.Length)
                .ToArray();

            foreach (string dir in dirs)
            {
                try
                {
                    if (!Directory.EnumerateFileSystemEntries(dir).Any())
                        Directory.Delete(dir);
                }
                catch { }
            }

            try
            {
                if (!Directory.EnumerateFileSystemEntries(root).Any())
                    Directory.Delete(root);
            }
            catch { }
        }

        private static string SafeInside(string root, string relative)
        {
            string combined = Path.GetFullPath(Path.Combine(root, relative.Replace('/', Path.DirectorySeparatorChar)));
            string prefix = root.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;
            if (!combined.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                throw new IOException("A setup path escaped the install folder.");
            return combined;
        }

        private static string HashFileSha256(string path, CancellationToken ct)
        {
            byte[] buffer = new byte[1024 * 1024];
            using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 65536))
            using (var sha = SHA256.Create())
            {
                int read;
                while ((read = fs.Read(buffer, 0, buffer.Length)) > 0)
                {
                    ct.ThrowIfCancellationRequested();
                    sha.TransformBlock(buffer, 0, read, null, 0);
                }
                sha.TransformFinalBlock(Array.Empty<byte>(), 0, 0);
                byte[] hash = sha.Hash ?? throw new IOException("Could not compute SHA-256 hash.");
                return BitConverter.ToString(hash).Replace("-", "");
            }
        }

        private static Stream GetResourceStream(string logicalName)
        {
            return typeof(Engine).Assembly.GetManifestResourceStream(logicalName)
                ?? throw new IOException("Missing embedded installer resource: " + logicalName);
        }
    }
}
