using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace Alpine.RecompSetup
{
    public sealed class XdvdfsEntry
    {
        public string Name { get; }
        public uint Sector { get; }
        public uint Size { get; }
        public bool IsDirectory { get; }
        public long Offset { get; }

        public XdvdfsEntry(string name, uint sector, uint size, bool isDirectory, long offset)
        {
            Name = name;
            Sector = sector;
            Size = size;
            IsDirectory = isDirectory;
            Offset = offset;
        }
    }

    public sealed class XdvdfsImage : IDisposable
    {
        private const int SectorSize = 2048;
        private const long VolumeDescriptorOffset = 0x10000L;
        private const int MaxDirectoryTableBytes = 64 * 1024 * 1024;
        private static readonly byte[] Magic = Encoding.ASCII.GetBytes("MICROSOFT*XBOX*MEDIA");
        private static readonly long[] CandidatePartitionBases =
        {
            0x00000000L, // Plain / trimmed XISO
            0x0FD90000L, // Redump XGD2 (standard Xbox 360 disc image)
            0x18300000L, // XGD1 / alternate Xbox 360 rip
            0x02080000L, // XGD3
        };

        private readonly FileStream _stream;
        private readonly long _partitionBase;
        private readonly Dictionary<string, XdvdfsEntry> _rootFiles = new Dictionary<string, XdvdfsEntry>(StringComparer.OrdinalIgnoreCase);

        public long PartitionBase => _partitionBase;
        public string IsoPath { get; }

        public XdvdfsImage(string isoPath)
        {
            IsoPath = isoPath;
            _stream = new FileStream(isoPath, FileMode.Open, FileAccess.Read, FileShare.Read, 65536);
            try
            {
                if (!TryFindPartition(out _partitionBase, out uint rootSector, out uint rootSize))
                {
                    if (LooksLikeIso9660())
                        throw new IOException("This looks like a PS3 or ISO9660 disc image, not an Xbox 360 ISO. Choose the Xbox 360 USA ISO or an extracted disc folder.");
                    throw new IOException("Could not find an Xbox 360 XDVDFS partition in this ISO.");
                }

                LoadRootDirectory(rootSector, rootSize);
            }
            catch
            {
                _stream.Dispose();
                throw;
            }
        }

        public bool TryGetFile(string name, out XdvdfsEntry? entry)
        {
            if (_rootFiles.TryGetValue(name, out XdvdfsEntry? found))
            {
                entry = found;
                return true;
            }
            entry = null;
            return false;
        }

        public string ComputeSha256(XdvdfsEntry entry, CancellationToken ct = default)
        {
            EnsureRange(entry.Offset, entry.Size, entry.Name);
            _stream.Seek(entry.Offset, SeekOrigin.Begin);

            byte[] buffer = new byte[1024 * 1024];
            long remaining = entry.Size;
            using (var sha = SHA256.Create())
            {
                while (remaining > 0)
                {
                    ct.ThrowIfCancellationRequested();
                    int toRead = (int)Math.Min(buffer.Length, remaining);
                    int read = _stream.Read(buffer, 0, toRead);
                    if (read <= 0)
                        throw new EndOfStreamException("Unexpected end of ISO while verifying " + entry.Name + ".");
                    sha.TransformBlock(buffer, 0, read, null, 0);
                    remaining -= read;
                }
                sha.TransformFinalBlock(Array.Empty<byte>(), 0, 0);
                byte[] hash = sha.Hash ?? throw new IOException("Could not compute SHA-256 hash.");
                return BitConverter.ToString(hash).Replace("-", "");
            }
        }

        public void ExtractFile(XdvdfsEntry entry, string destPath, Action<long, long>? onProgress, CancellationToken ct)
        {
            EnsureRange(entry.Offset, entry.Size, entry.Name);
            string? parent = Path.GetDirectoryName(destPath);
            if (!string.IsNullOrEmpty(parent))
                Directory.CreateDirectory(parent);

            string tmpPath = destPath + ".tmp";
            if (File.Exists(tmpPath))
                File.Delete(tmpPath);

            try
            {
                _stream.Seek(entry.Offset, SeekOrigin.Begin);
                byte[] buffer = new byte[4 * 1024 * 1024];
                long remaining = entry.Size;
                long written = 0;

                using (var output = new FileStream(tmpPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536))
                {
                    while (remaining > 0)
                    {
                        ct.ThrowIfCancellationRequested();
                        int toRead = (int)Math.Min(buffer.Length, remaining);
                        int read = _stream.Read(buffer, 0, toRead);
                        if (read <= 0)
                            throw new EndOfStreamException("Unexpected end of ISO while extracting " + entry.Name + ".");
                        output.Write(buffer, 0, read);
                        remaining -= read;
                        written += read;
                        onProgress?.Invoke(written, entry.Size);
                    }
                    output.Flush();
                }

                if (written != entry.Size)
                    throw new IOException("Extracted size mismatch for " + entry.Name + ".");

                if (File.Exists(destPath))
                    File.Delete(destPath);
                File.Move(tmpPath, destPath);
            }
            catch
            {
                try { if (File.Exists(tmpPath)) File.Delete(tmpPath); } catch { }
                throw;
            }
        }

        private bool TryFindPartition(out long partitionBase, out uint rootSector, out uint rootSize)
        {
            byte[] descriptor = new byte[SectorSize];
            foreach (long baseOffset in CandidatePartitionBases)
            {
                long vdOffset = baseOffset + VolumeDescriptorOffset;
                if (vdOffset + SectorSize > _stream.Length)
                    continue;

                _stream.Seek(vdOffset, SeekOrigin.Begin);
                if (!TryReadExact(descriptor, 0, SectorSize))
                    continue;

                if (!MatchesMagic(descriptor, 0) || !MatchesMagic(descriptor, SectorSize - Magic.Length))
                    continue;

                uint sector = BitConverter.ToUInt32(descriptor, 20);
                uint size = BitConverter.ToUInt32(descriptor, 24);
                if (size == 0 || size > MaxDirectoryTableBytes)
                    continue;

                long tableOffset = baseOffset + (long)sector * SectorSize;
                if (tableOffset < 0 || tableOffset + size > _stream.Length)
                    continue;

                partitionBase = baseOffset;
                rootSector = sector;
                rootSize = size;
                return true;
            }

            partitionBase = 0;
            rootSector = 0;
            rootSize = 0;
            return false;
        }

        private bool LooksLikeIso9660()
        {
            const long pvdOffset = 0x8000L;
            if (pvdOffset + 6 > _stream.Length)
                return false;

            byte[] header = new byte[6];
            _stream.Seek(pvdOffset, SeekOrigin.Begin);
            if (!TryReadExact(header, 0, 6))
                return false;

            return header[1] == (byte)'C' &&
                   header[2] == (byte)'D' &&
                   header[3] == (byte)'0' &&
                   header[4] == (byte)'0' &&
                   header[5] == (byte)'1';
        }

        private void LoadRootDirectory(uint rootSector, uint rootSize)
        {
            long tableOffset = _partitionBase + (long)rootSector * SectorSize;
            byte[] table = new byte[rootSize];
            _stream.Seek(tableOffset, SeekOrigin.Begin);
            if (!TryReadExact(table, 0, (int)rootSize))
                throw new EndOfStreamException("Could not read the Xbox 360 root directory table.");

            var stack = new Stack<int>();
            var visited = new HashSet<int>();
            stack.Push(0);

            while (stack.Count > 0)
            {
                int off = stack.Pop();
                if (off < 0 || off + 14 > table.Length || !visited.Add(off))
                    continue;

                ushort leftWord = BitConverter.ToUInt16(table, off);
                ushort rightWord = BitConverter.ToUInt16(table, off + 2);
                if (leftWord == 0xFFFF && rightWord == 0xFFFF)
                    continue;

                uint sector = BitConverter.ToUInt32(table, off + 4);
                uint size = BitConverter.ToUInt32(table, off + 8);
                byte attr = table[off + 12];
                byte nameLen = table[off + 13];

                if (nameLen > 0 && off + 14 + nameLen <= table.Length)
                {
                    string name = Encoding.ASCII.GetString(table, off + 14, nameLen);
                    bool isDir = (attr & 0x10) != 0;
                    if (!isDir && !_rootFiles.ContainsKey(name))
                    {
                        long fileOffset = _partitionBase + (long)sector * SectorSize;
                        _rootFiles[name] = new XdvdfsEntry(name, sector, size, false, fileOffset);
                    }
                }

                if (leftWord != 0 && leftWord != 0xFFFF)
                {
                    long leftOff = (long)leftWord * 4;
                    if (leftOff + 14 <= table.Length)
                        stack.Push((int)leftOff);
                }

                if (rightWord != 0 && rightWord != 0xFFFF)
                {
                    long rightOff = (long)rightWord * 4;
                    if (rightOff + 14 <= table.Length)
                        stack.Push((int)rightOff);
                }
            }
        }

        private void EnsureRange(long offset, long size, string name)
        {
            if (offset < 0 || size < 0 || offset + size > _stream.Length)
                throw new IOException("ISO entry " + name + " extends past the end of the image.");
        }

        private bool TryReadExact(byte[] buffer, int offset, int count)
        {
            int total = 0;
            while (total < count)
            {
                int read = _stream.Read(buffer, offset + total, count - total);
                if (read <= 0)
                    return false;
                total += read;
            }
            return true;
        }

        private static bool MatchesMagic(byte[] buffer, int offset)
        {
            for (int i = 0; i < Magic.Length; i++)
            {
                if (buffer[offset + i] != Magic[i])
                    return false;
            }
            return true;
        }

        public void Dispose()
        {
            _stream.Dispose();
        }
    }
}
