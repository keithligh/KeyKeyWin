//
// KeyKeySetup.cs
// Self-contained single-file Per-Monitor-DPI-V2 Windows 11 GUI Installer for KeyKeyWin.
// - Launches asInvoker in the real desktop user's session so personalization writes to the user's
//   own %APPDATA%\KeyKey and Win+Space activation takes effect live without sign-out.
// - Spawns itself elevated (--elevated-worker) to extract its verified PE EOF overlay payload
//   (KKTG2026 + SHA-256 + script-free POSIX USTAR KeyKeyPayload.tar.gz, zero EOF ZipSfx EOCD) directly into an Admin-only
//   %ProgramData%\KeyKeyWin-Setup-<guid> directory (zero %TEMP% or user-writable --install-dir
//   TOCTOU / CWE-377 / CWE-732) with strict Tar-Slip path canonicalization (CWE-22), executing
//   canonical COM/TSF/ACL installation directly in compiled C# via TsfHotSwapInterop.InstallMachinePackage
//   (zero hidden scripting, runtime compiler, WSH COM, WMI, or Windows shell-process termination).
//

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using KeyKeyPreferences;
using KeyKeyWinNative;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

[assembly: AssemblyTitle("KeyKey for Windows 11 Setup")]
[assembly: AssemblyDescription("KeyKey for Windows 11 Installer (x64 + x86 TSF + Cantonese & HK Suite)")]
[assembly: AssemblyCompany("KeyKeyWin")]
[assembly: AssemblyProduct("KeyKey for Windows 11")]
[assembly: AssemblyCopyright("KeyKeyWin created by Keith Li. MIT License.")]

namespace KeyKeyInstaller
{
    internal static class KeyKeySetupProgram
    {
        public const string ReleaseVersion = KeyKeyWinVersion.KeyKeyVersionInfo.ReleaseVersion;
#if KEYKEY_ARM64_EXPERIMENTAL
        internal static readonly bool IsExperimentalArm64Build = true;
#else
        internal static readonly bool IsExperimentalArm64Build = false;
#endif
        private static readonly byte[] PayloadOverlayMagic = Encoding.ASCII.GetBytes("KKTG2026");
        private const int PayloadOverlayHeaderSize = 48; // 8B magic + 8B Int64 length + 32B SHA-256
        private const string UninstallRegPath = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin";

        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            bool elevatedWorker = false;
            bool skipTipEnable = false;
            bool quiet = false;
            bool upgradeRequested = false;
            string installDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "KeyKeyWin");
            string targetSid = "";
            string targetAppData = "";
            string stageId = "";
            string expectedPayloadSha256 = "";
            string selfTestDir = null;
            string dumpPngDir = null;

            for (int i = 0; i < args.Length; ++i)
            {
                string a = args[i];
                if (string.Equals(a, "--elevated-worker", StringComparison.OrdinalIgnoreCase))
                    elevatedWorker = true;
                else if (string.Equals(a, "--skip-tip-enable", StringComparison.OrdinalIgnoreCase))
                    skipTipEnable = true;
                else if (string.Equals(a, "--quiet", StringComparison.OrdinalIgnoreCase) || string.Equals(a, "/S", StringComparison.OrdinalIgnoreCase))
                    quiet = true;
                else if (string.Equals(a, "--upgrade", StringComparison.OrdinalIgnoreCase))
                    upgradeRequested = true;
                else if (string.Equals(a, "--install-dir", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    installDir = args[++i];
                else if (string.Equals(a, "--target-sid", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    targetSid = args[++i];
                else if (string.Equals(a, "--target-appdata", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    targetAppData = args[++i];
                else if (string.Equals(a, "--stage-id", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    stageId = args[++i];
                else if (string.Equals(a, "--payload-sha256", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    expectedPayloadSha256 = args[++i];
                else if (string.Equals(a, "--self-test", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    selfTestDir = args[++i];
                else if (string.Equals(a, "--dump-ui-pngs", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    dumpPngDir = args[++i];
            }

            if (!string.IsNullOrEmpty(selfTestDir))
            {
                return RunSelfTest(selfTestDir);
            }
            if (!string.IsNullOrEmpty(dumpPngDir))
            {
                return RunDumpUiPngs(dumpPngDir);
            }

            if (elevatedWorker)
            {
                return RunElevatedWorker(installDir, targetSid, targetAppData, stageId, skipTipEnable, expectedPayloadSha256);
            }

            string currentProcSid = "";
            try { currentProcSid = WindowsIdentity.GetCurrent().User.Value; } catch { }
            string callerSid = !string.IsNullOrWhiteSpace(targetSid) ? targetSid : currentProcSid;
            bool isTargetCurrentUser = string.IsNullOrWhiteSpace(callerSid) ||
                string.Equals(callerSid, currentProcSid, StringComparison.OrdinalIgnoreCase);
            string callerAppData = !string.IsNullOrWhiteSpace(targetAppData)
                ? targetAppData
                : (isTargetCurrentUser ? WinFormsDpiHelper.ResolveCanonicalRoamingAppData() : "");

            if (quiet)
            {
                if (IsExperimentalArm64Build && !TsfHotSwapInterop.IsHostArm64())
                {
                    Console.Error.WriteLine(
                        "This experimental ARM64 installer is for Windows 11 on ARM (ARM64) PCs only and cannot run on standard x64 PCs. Please download the standard x64 KeyKeyWin-Setup installer instead.");
                    return 1;
                }
                string userCfgDir = !string.IsNullOrWhiteSpace(callerAppData) ? Path.Combine(callerAppData, "KeyKey") : null;
                TipSessionSnapshot preSnap = null;
                if (isTargetCurrentUser && HasExistingInstallation())
                {
                    try { preSnap = TsfHotSwapInterop.PreEvictLoadedKeyKeyRuntime(userCfgDir); } catch { }
                }
                string errText;
                int rc = LaunchElevatedInstall(installDir, callerSid, callerAppData, isTargetCurrentUser, out errText);
                if (rc == 0)
                {
                    if (!string.IsNullOrWhiteSpace(userCfgDir))
                    {
                        try
                        {
                            EnsureSmartCantoneseDefaults(userCfgDir, null);
                            PlistStore.SignalConfigReload(userCfgDir);
                        }
                        catch
                        {
                        }
                    }
                    if (isTargetCurrentUser)
                    {
                        string enableErr;
                        if (!EnableUserTipInLiveSession(preSnap, userCfgDir, out enableErr))
                        {
                            if (!string.IsNullOrWhiteSpace(enableErr))
                            {
                                Console.Error.WriteLine(enableErr);
                            }
                            rc = 1;
                        }
                        else
                        {
                            StartInstalledUiHostIfNonAdmin(installDir);
                        }
                    }
                }
                else
                {
                    if (isTargetCurrentUser)
                    {
                        try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                    }
                    if (!string.IsNullOrWhiteSpace(errText))
                    {
                        Console.Error.WriteLine(errText);
                    }
                }
                return rc;
            }

            using (var wizard = new SetupWizardForm(installDir, callerSid, callerAppData, null, null, upgradeRequested))
            {
                Application.Run(wizard);
                return wizard.CompletedSuccessfully ? 0 : 1602;
            }
        }

        private static bool IsAdministrator()
        {
            try
            {
                using (var id = WindowsIdentity.GetCurrent())
                {
                    return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
                }
            }
            catch
            {
                return false;
            }
        }

        private sealed class BoundedReadOnlyFileStream : Stream
        {
            private readonly Stream _inner;
            private readonly long _baseOffset;
            private readonly long _length;
            private long _position;

            public BoundedReadOnlyFileStream(Stream inner, long baseOffset, long length)
            {
                _inner = inner;
                _baseOffset = baseOffset;
                _length = length;
                _position = 0;
                _inner.Seek(_baseOffset, SeekOrigin.Begin);
            }

            public override bool CanRead { get { return true; } }
            public override bool CanSeek { get { return true; } }
            public override bool CanWrite { get { return false; } }
            public override long Length { get { return _length; } }

            public override long Position
            {
                get { return _position; }
                set { Seek(value, SeekOrigin.Begin); }
            }

            public override void Flush() { }

            public override int Read(byte[] buffer, int offset, int count)
            {
                if (_position >= _length || count <= 0) return 0;
                long remaining = _length - _position;
                int toRead = (count > remaining) ? (int)remaining : count;
                if (_inner.Position != _baseOffset + _position)
                {
                    _inner.Seek(_baseOffset + _position, SeekOrigin.Begin);
                }
                int read = _inner.Read(buffer, offset, toRead);
                _position += read;
                return read;
            }

            public override long Seek(long offset, SeekOrigin origin)
            {
                long target;
                switch (origin)
                {
                    case SeekOrigin.Begin: target = offset; break;
                    case SeekOrigin.Current: target = _position + offset; break;
                    case SeekOrigin.End: target = _length + offset; break;
                    default: throw new ArgumentOutOfRangeException("origin");
                }
                if (target < 0) throw new IOException("Attempted to seek before start of overlay payload.");
                _position = target;
                if (_position <= _length)
                {
                    _inner.Seek(_baseOffset + _position, SeekOrigin.Begin);
                }
                return _position;
            }

            public override void SetLength(long value) { throw new NotSupportedException(); }
            public override void Write(byte[] buffer, int offset, int count) { throw new NotSupportedException(); }
        }

        private static void ReadExactBytes(Stream stream, byte[] buffer, int count, string context)
        {
            int offset = 0;
            while (offset < count)
            {
                int n = stream.Read(buffer, offset, count - offset);
                if (n <= 0) throw new InvalidDataException("Unexpected EOF while reading " + context + ".");
                offset += n;
            }
        }

        internal static void LocateOverlayPayload(FileStream fs, out long payloadOffset, out long payloadLength, out byte[] expectedSha256)
        {
            if (fs.Length < 0x100)
                throw new InvalidDataException("Installer executable is truncated.");

            byte[] dos = new byte[0x40];
            fs.Seek(0, SeekOrigin.Begin);
            ReadExactBytes(fs, dos, dos.Length, "DOS header");
            if (dos[0] != 0x4D || dos[1] != 0x5A)
                throw new InvalidDataException("Installer executable missing DOS MZ header.");

            int peOff = BitConverter.ToInt32(dos, 0x3C);
            if (peOff < 0 || peOff + 24 > fs.Length)
                throw new InvalidDataException("Installer PE header offset out of range.");

            byte[] coff = new byte[24];
            fs.Seek(peOff, SeekOrigin.Begin);
            ReadExactBytes(fs, coff, coff.Length, "COFF header");
            if (coff[0] != 0x50 || coff[1] != 0x45 || coff[2] != 0 || coff[3] != 0)
                throw new InvalidDataException("Installer executable missing PE signature.");

            ushort numSections = BitConverter.ToUInt16(coff, 6);
            ushort optHeaderSize = BitConverter.ToUInt16(coff, 20);
            long secTableOff = (long)peOff + 24L + (long)optHeaderSize;
            int secTableLen = (int)numSections * 40;
            if (numSections == 0 || secTableOff + secTableLen > fs.Length)
                throw new InvalidDataException("Installer PE section table out of range.");

            byte[] secBytes = new byte[secTableLen];
            fs.Seek(secTableOff, SeekOrigin.Begin);
            ReadExactBytes(fs, secBytes, secBytes.Length, "PE section table");

            long endOfSections = 0;
            for (int i = 0; i < numSections; ++i)
            {
                int o = i * 40;
                uint rawSize = BitConverter.ToUInt32(secBytes, o + 16);
                uint rawPtr = BitConverter.ToUInt32(secBytes, o + 20);
                if (rawSize > 0)
                {
                    long end = (long)rawPtr + (long)rawSize;
                    if (end > endOfSections) endOfSections = end;
                }
            }

            if (endOfSections <= 0 || endOfSections + PayloadOverlayHeaderSize > fs.Length)
                throw new InvalidDataException("Installer PE EOF overlay payload header is missing.");

            byte[] hdr = new byte[PayloadOverlayHeaderSize];
            fs.Seek(endOfSections, SeekOrigin.Begin);
            ReadExactBytes(fs, hdr, hdr.Length, "KKTG2026 overlay header");
            for (int i = 0; i < PayloadOverlayMagic.Length; ++i)
            {
                if (hdr[i] != PayloadOverlayMagic[i])
                    throw new InvalidDataException("Installer PE EOF overlay payload magic mismatch (expected KKTG2026).");
            }

            payloadLength = BitConverter.ToInt64(hdr, 8);
            payloadOffset = endOfSections + PayloadOverlayHeaderSize;
            if (payloadLength <= 0 || payloadOffset < 0 || payloadOffset > fs.Length || payloadLength > fs.Length - payloadOffset)
                throw new InvalidDataException("Installer PE EOF overlay payload length out of range (" + payloadLength + ").");

            expectedSha256 = new byte[32];
            Buffer.BlockCopy(hdr, 16, expectedSha256, 0, 32);
        }

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern IntPtr GetCurrentProcess();

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern uint K32GetMappedFileNameW(
            IntPtr hProcess,
            IntPtr lpv,
            [Out] char[] lpFilename,
            uint nSize);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern SafeFileHandle CreateFileW(
            string lpFileName,
            uint dwDesiredAccess,
            uint dwShareMode,
            IntPtr lpSecurityAttributes,
            uint dwCreationDisposition,
            uint dwFlagsAndAttributes,
            IntPtr hTemplateFile);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern uint GetFinalPathNameByHandleW(
            SafeFileHandle hFile,
            [Out] char[] lpszFilePath,
            uint cchFilePath,
            uint dwFlags);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr LoadLibraryExW(string lpLibFileName, IntPtr hFile, uint dwFlags);

        [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool FreeLibrary(IntPtr hLibModule);

        internal static string QueryMappedModuleNtPath(IntPtr moduleBase)
        {
            if (moduleBase == IntPtr.Zero)
                throw new InvalidOperationException("Mapped module base pointer is null.");
            char[] buf = new char[4096];
            uint n = K32GetMappedFileNameW(GetCurrentProcess(), moduleBase, buf, (uint)buf.Length);
            if (n == 0)
            {
                int err = Marshal.GetLastWin32Error();
                throw new Win32Exception(err, "K32GetMappedFileNameW failed (Win32 " + err + ").");
            }
            if (n >= (uint)buf.Length)
            {
                throw new PathTooLongException("Mapped module NT device path exceeded buffer length.");
            }
            string ntPath = new string(buf, 0, (int)n);
            if (!ntPath.StartsWith("\\", StringComparison.Ordinal))
            {
                throw new InvalidOperationException("Unexpected mapped module NT path format: " + ntPath);
            }
            return ntPath;
        }

        // Opens the exact NTFS file backing the kernel-mapped SEC_IMAGE module (immune to NTFS same-volume
        // File.Move pathname substitution while running), pinning it with FILE_SHARE_READ only (omitting
        // FILE_SHARE_DELETE) and verifying both live NT path stability and in-memory PE COFF header identity.
        internal static FileStream OpenVerifiedMappedModuleStream(IntPtr moduleBase)
        {
            if (moduleBase == IntPtr.Zero)
                throw new InvalidOperationException("Cannot open mapped module stream for null module handle.");

            if (Marshal.ReadByte(moduleBase, 0) != 0x4D || Marshal.ReadByte(moduleBase, 1) != 0x5A)
                throw new InvalidDataException("Mapped module image missing DOS MZ header.");
            int memPeOff = Marshal.ReadInt32(moduleBase, 0x3C);
            if (memPeOff < 0x40 || memPeOff > 0x10000)
                throw new InvalidDataException("Mapped module image PE header offset out of range.");
            byte[] memCoff = new byte[24];
            Marshal.Copy(IntPtr.Add(moduleBase, memPeOff), memCoff, 0, 24);
            if (memCoff[0] != 0x50 || memCoff[1] != 0x45 || memCoff[2] != 0 || memCoff[3] != 0)
                throw new InvalidDataException("Mapped module image missing PE signature.");

            int lastErr = 0;
            for (int attempt = 0; attempt < 4; ++attempt)
            {
                string ntPath1 = QueryMappedModuleNtPath(moduleBase);
                SafeFileHandle handle = CreateFileW(
                    @"\\?\GLOBALROOT" + ntPath1,
                    0x80000000u /* GENERIC_READ */,
                    0x00000001u /* FILE_SHARE_READ only: omits FILE_SHARE_WRITE and FILE_SHARE_DELETE */,
                    IntPtr.Zero,
                    3u /* OPEN_EXISTING */,
                    0x00000080u /* FILE_ATTRIBUTE_NORMAL */,
                    IntPtr.Zero);
                if (handle == null || handle.IsInvalid)
                {
                    lastErr = Marshal.GetLastWin32Error();
                    if (handle != null) handle.Dispose();
                    if (attempt < 3)
                    {
                        Thread.Sleep(15);
                        continue;
                    }
                    throw new Win32Exception(lastErr, "Could not open pinned mapped image handle (Win32 " + lastErr + ").");
                }

                // Now that handle omits FILE_SHARE_DELETE, re-query the kernel SEC_IMAGE path to guarantee
                // no rename raced between ntPath1 lookup and CreateFileW acquisition.
                string ntPath2;
                try
                {
                    ntPath2 = QueryMappedModuleNtPath(moduleBase);
                }
                catch
                {
                    handle.Dispose();
                    throw;
                }
                if (!string.Equals(ntPath1, ntPath2, StringComparison.OrdinalIgnoreCase))
                {
                    handle.Dispose();
                    continue;
                }

                FileStream fs = new FileStream(handle, FileAccess.Read);
                try
                {
                    if (fs.Length < (long)memPeOff + 24L)
                        throw new InvalidDataException("Opened mapped image stream is truncated.");
                    byte[] diskDos = new byte[0x40];
                    fs.Seek(0, SeekOrigin.Begin);
                    ReadExactBytes(fs, diskDos, diskDos.Length, "opened image DOS header");
                    if (diskDos[0] != 0x4D || diskDos[1] != 0x5A || BitConverter.ToInt32(diskDos, 0x3C) != memPeOff)
                        throw new InvalidDataException("Opened image DOS/PE offset does not match running SEC_IMAGE.");
                    byte[] diskCoff = new byte[24];
                    fs.Seek(memPeOff, SeekOrigin.Begin);
                    ReadExactBytes(fs, diskCoff, diskCoff.Length, "opened image COFF header");
                    int coffDiff = 0;
                    for (int bi = 0; bi < 24; ++bi)
                    {
                        coffDiff |= (diskCoff[bi] ^ memCoff[bi]);
                    }
                    if (coffDiff != 0)
                        throw new InvalidDataException("Opened image COFF header does not match running SEC_IMAGE.");
                    fs.Seek(0, SeekOrigin.Begin);
                    return fs;
                }
                catch
                {
                    fs.Dispose();
                    throw;
                }
            }
            throw new IOException("Failed to pin running mapped image after concurrent rename attempts.");
        }

        internal static string TryGetWin32PathFromHandle(SafeFileHandle handle)
        {
            if (handle == null || handle.IsInvalid) return null;
            try
            {
                char[] buf = new char[4096];
                uint n = GetFinalPathNameByHandleW(handle, buf, (uint)buf.Length, 0);
                if (n == 0 || n >= (uint)buf.Length) return null;
                string raw = new string(buf, 0, (int)n);
                if (raw.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase))
                {
                    return @"\\" + raw.Substring(8);
                }
                if (raw.StartsWith(@"\\?\", StringComparison.Ordinal))
                {
                    return raw.Substring(4);
                }
                return raw;
            }
            catch
            {
                return null;
            }
        }

        private static string FormatHexUpper(byte[] bytes)
        {
            var sb = new StringBuilder(bytes.Length * 2);
            for (int i = 0; i < bytes.Length; ++i)
            {
                sb.Append(bytes[i].ToString("X2", CultureInfo.InvariantCulture));
            }
            return sb.ToString();
        }

        private static byte[] ParseExactSha256Hex(string hex)
        {
            if (string.IsNullOrWhiteSpace(hex))
                throw new InvalidDataException("Expected payload SHA-256 hex string is empty.");
            string trimmed = hex.Trim();
            if (trimmed.Length != 64)
                throw new InvalidDataException("Expected payload SHA-256 hex length must be 64 characters.");
            byte[] result = new byte[32];
            for (int i = 0; i < 32; ++i)
            {
                int hi = ParseHexNibble(trimmed[i * 2]);
                int lo = ParseHexNibble(trimmed[i * 2 + 1]);
                if (hi < 0 || lo < 0)
                    throw new InvalidDataException("Expected payload SHA-256 contains invalid hex character.");
                result[i] = (byte)((hi << 4) | lo);
            }
            return result;
        }

        private static int ParseHexNibble(char c)
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
            return -1;
        }

        internal static void ExtractEmbeddedPayloadSafe(string destinationDir, string requiredPayloadSha256Hex = null)
        {
            string fullDest = Path.GetFullPath(destinationDir);
            Directory.CreateDirectory(fullDest);

            IntPtr selfModule = GetModuleHandleW(null);
            using (var fs = OpenVerifiedMappedModuleStream(selfModule))
            {
                long payloadOffset;
                long payloadLength;
                byte[] expectedSha256;
                LocateOverlayPayload(fs, out payloadOffset, out payloadLength, out expectedSha256);

                if (!string.IsNullOrWhiteSpace(requiredPayloadSha256Hex))
                {
                    byte[] requiredSha256 = ParseExactSha256Hex(requiredPayloadSha256Hex);
                    int reqDiff = 0;
                    for (int i = 0; i < 32; ++i)
                    {
                        reqDiff |= (expectedSha256[i] ^ requiredSha256[i]);
                    }
                    if (reqDiff != 0)
                    {
                        throw new InvalidDataException("Installer payload digest does not match pre-elevation SHA-256.");
                    }
                }

                // Stream-verify SHA-256 across the exact PE EOF overlay payload bounds before inflating tar.gz entries.
                using (var sha = SHA256.Create())
                {
                    byte[] buf = new byte[65536];
                    long remaining = payloadLength;
                    fs.Seek(payloadOffset, SeekOrigin.Begin);
                    while (remaining > 0)
                    {
                        int want = (remaining > buf.Length) ? buf.Length : (int)remaining;
                        int n = fs.Read(buf, 0, want);
                        if (n <= 0) throw new InvalidDataException("Unexpected EOF while verifying overlay payload hash.");
                        sha.TransformBlock(buf, 0, n, null, 0);
                        remaining -= n;
                    }
                    sha.TransformFinalBlock(new byte[0], 0, 0);
                    byte[] actualSha256 = sha.Hash;
                    if (actualSha256 == null || actualSha256.Length != 32)
                        throw new InvalidDataException("Failed to compute overlay payload SHA-256.");
                    int diff = 0;
                    for (int i = 0; i < 32; ++i)
                    {
                        diff |= (actualSha256[i] ^ expectedSha256[i]);
                    }
                    if (diff != 0)
                        throw new InvalidDataException("Installer payload integrity check failed (SHA-256 mismatch). Please re-download KeyKeyWin Setup.");
                }

                using (var boundedStream = new BoundedReadOnlyFileStream(fs, payloadOffset, payloadLength))
                {
                    TsfHotSwapInterop.ExtractTarGzToDirectorySafe(boundedStream, fullDest);
                }
            }
        }

        internal static bool IsValidStageId(string id)
        {
            if (string.IsNullOrEmpty(id) || id.Length != 32)
            {
                return false;
            }
            for (int i = 0; i < id.Length; ++i)
            {
                char c = id[i];
                bool isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
                if (!isHex)
                {
                    return false;
                }
            }
            return true;
        }

        internal static DirectorySecurity BuildAdminOnlyDirectorySecurity()
        {
            return TsfHotSwapInterop.BuildAdminOnlyDirectorySecurity();
        }

        internal static DirectorySecurity BuildAdminWriteCallerReadDirectorySecurity(string callerSid)
        {
            DirectorySecurity sec = BuildAdminOnlyDirectorySecurity();
            if (!string.IsNullOrWhiteSpace(callerSid))
            {
                try
                {
                    var userSid = new SecurityIdentifier(callerSid.Trim());
                    // Strictly Read + Synchronize + Delete (zero WriteData / CreateFiles / CreateDirectories /
                    // AppendData / ChangePermissions) so the caller can read and clean up error.txt without
                    // ever being able to plant symlinks, junctions, or files inside the Admin-owned folder.
                    sec.AddAccessRule(new FileSystemAccessRule(
                        userSid,
                        FileSystemRights.Read | FileSystemRights.Synchronize | FileSystemRights.Delete,
                        InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                        PropagationFlags.None,
                        AccessControlType.Allow));
                }
                catch
                {
                }
            }
            return sec;
        }

        internal static FileSecurity BuildAdminWriteCallerReadFileSecurity(string callerSid)
        {
            var sec = new FileSecurity();
            sec.SetAccessRuleProtection(true, false);
            var admins = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
            var system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
            sec.AddAccessRule(new FileSystemAccessRule(admins, FileSystemRights.FullControl, AccessControlType.Allow));
            sec.AddAccessRule(new FileSystemAccessRule(system, FileSystemRights.FullControl, AccessControlType.Allow));
            if (!string.IsNullOrWhiteSpace(callerSid))
            {
                try
                {
                    var userSid = new SecurityIdentifier(callerSid.Trim());
                    sec.AddAccessRule(new FileSystemAccessRule(
                        userSid,
                        FileSystemRights.Read | FileSystemRights.Synchronize | FileSystemRights.Delete,
                        AccessControlType.Allow));
                }
                catch
                {
                }
            }
            return sec;
        }

        internal static void CreateNewDirectoryWithSecurity(string dirPath, DirectorySecurity security)
        {
            TsfHotSwapInterop.CreateNewDirectoryWithSecurity(dirPath, security);
        }

        internal static void CreateAdminOnlyDirectory(string dirPath)
        {
            TsfHotSwapInterop.CreateAdminOnlyDirectory(dirPath);
        }

        internal static string GetSetupErrorDirectory(string stageId)
        {
            if (!IsValidStageId(stageId))
            {
                return "";
            }
            string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
            return Path.Combine(progData, "KeyKeyWin-SetupErr-" + stageId);
        }

        private static void SweepStaleErrorDirectories()
        {
            try
            {
                string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
                DateTime cutoffUtc = DateTime.UtcNow.AddHours(-1);
                var adminsSid = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                var systemSid = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
                const string prefix = "KeyKeyWin-SetupErr-";
                foreach (string dir in Directory.GetDirectories(progData, prefix + "*"))
                {
                    try
                    {
                        string name = Path.GetFileName(dir);
                        if (string.IsNullOrEmpty(name) || !name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                        {
                            continue;
                        }
                        string suffix = name.Substring(prefix.Length);
                        if (!IsValidStageId(suffix))
                        {
                            continue;
                        }
                        var info = new DirectoryInfo(dir);
                        if ((info.Attributes & FileAttributes.ReparsePoint) != 0 || info.CreationTimeUtc >= cutoffUtc)
                        {
                            continue;
                        }
                        IdentityReference owner = Directory.GetAccessControl(dir, AccessControlSections.Owner).GetOwner(typeof(SecurityIdentifier));
                        if (owner == null || (!owner.Equals(adminsSid) && !owner.Equals(systemSid)))
                        {
                            continue;
                        }
                        // Re-lock strictly to Admins+SYSTEM before unlinking so non-admin Delete rights cannot race cleanup.
                        Directory.SetAccessControl(dir, BuildAdminOnlyDirectorySecurity());
                        string errFile = Path.Combine(dir, "error.txt");
                        if (File.Exists(errFile) && (File.GetAttributes(errFile) & FileAttributes.ReparsePoint) == 0)
                        {
                            File.Delete(errFile);
                        }
                        Directory.Delete(dir, false);
                    }
                    catch
                    {
                    }
                }
            }
            catch
            {
            }
        }

        private static int RunElevatedWorker(string installDir, string targetSid, string targetAppData, string stageId, bool skipTipEnable, string expectedPayloadSha256)
        {
            if (!IsAdministrator())
            {
                WriteErrLog(stageId, targetSid, "Administrator privileges are required to register KeyKey TSF services.");
                return 5;
            }

            string cleanInstallDir = Path.GetFullPath(installDir);
            string progData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
            string stagingDir = Path.Combine(progData, "KeyKeyWin-Setup-" + Guid.NewGuid().ToString("N"));
            try
            {
                CreateAdminOnlyDirectory(stagingDir);
                ExtractEmbeddedPayloadSafe(stagingDir, expectedPayloadSha256);

                TsfHotSwapInterop.InstallMachinePackage(
                    stagingDir,
                    cleanInstallDir,
                    ReleaseVersion,
                    targetSid,
                    targetAppData,
                    skipTipEnable,
                    dir => EnsureSmartCantoneseDefaults(dir, null));
                return 0;
            }
            catch (Exception ex)
            {
                WriteErrLog(stageId, targetSid, ex.Message);
                return 1;
            }
            finally
            {
                try
                {
                    if (Directory.Exists(stagingDir))
                    {
                        Directory.Delete(stagingDir, true);
                    }
                }
                catch
                {
                }
            }
        }

        private static void WriteErrLog(string stageId, string targetSid, string message)
        {
            if (!IsValidStageId(stageId)) return;
            try
            {
                SweepStaleErrorDirectories();
                string errDir = GetSetupErrorDirectory(stageId);
                if (string.IsNullOrEmpty(errDir))
                {
                    return;
                }
                // Step 1: Atomically create errDir with Admin+SYSTEM-only ACL (fails on ERROR_ALREADY_EXISTS).
                // Non-admin callers have ZERO access until error.txt is written, flushed, and closed.
                CreateAdminOnlyDirectory(errDir);
                string errFile = Path.Combine(errDir, "error.txt");
                byte[] utf8 = new UTF8Encoding(false).GetBytes(message ?? "");
                using (var fs = new FileStream(errFile, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    fs.Write(utf8, 0, utf8.Length);
                    fs.Flush(true);
                }
                // Step 2: Only after error.txt is sealed, grant the non-admin caller Read + Synchronize + Delete.
                File.SetAccessControl(errFile, BuildAdminWriteCallerReadFileSecurity(targetSid));
                Directory.SetAccessControl(errDir, BuildAdminWriteCallerReadDirectorySecurity(targetSid));
            }
            catch
            {
            }
        }

        internal static int LaunchElevatedInstall(string installDir, string callerSid, string callerAppData, bool skipTipEnable, out string errorText)
        {
            errorText = "";
            string stageId = Guid.NewGuid().ToString("N");
            string errDir = GetSetupErrorDirectory(stageId);
            string errFile = string.IsNullOrEmpty(errDir) ? "" : Path.Combine(errDir, "error.txt");
            try
            {
                // Hold a FILE_SHARE_READ-only handle (omitting FILE_SHARE_DELETE) on the running SEC_IMAGE file
                // across UAC elevation and elevated worker completion so no same-volume NTFS File.Move race
                // can substitute the installer executable, and pass the verified payload SHA-256 to the worker.
                using (FileStream pinnedSelf = OpenVerifiedMappedModuleStream(GetModuleHandleW(null)))
                {
                    long ignoredOff;
                    long ignoredLen;
                    byte[] preUacSha256;
                    LocateOverlayPayload(pinnedSelf, out ignoredOff, out ignoredLen, out preUacSha256);
                    string preUacShaHex = FormatHexUpper(preUacSha256);

                    string launchExe = TryGetWin32PathFromHandle(pinnedSelf.SafeFileHandle);
                    if (string.IsNullOrWhiteSpace(launchExe))
                    {
                        throw new InvalidOperationException("Could not resolve verified Win32 path for pinned installer image.");
                    }

                    var sb = new StringBuilder();
                    sb.Append("--elevated-worker --install-dir ").Append(QuoteArg(installDir));
                    if (skipTipEnable) sb.Append(" --skip-tip-enable");
                    if (!string.IsNullOrWhiteSpace(callerSid)) sb.Append(" --target-sid ").Append(QuoteArg(callerSid));
                    if (!string.IsNullOrWhiteSpace(callerAppData)) sb.Append(" --target-appdata ").Append(QuoteArg(callerAppData));
                    sb.Append(" --stage-id ").Append(stageId);
                    sb.Append(" --payload-sha256 ").Append(preUacShaHex);

                    var psi = new ProcessStartInfo
                    {
                        FileName = launchExe,
                        Arguments = sb.ToString(),
                        UseShellExecute = true,
                        Verb = "runas",
                        WindowStyle = ProcessWindowStyle.Hidden
                    };
                    using (Process p = Process.Start(psi))
                    {
                        if (p == null)
                        {
                            errorText = "Failed to start elevated setup worker.";
                            return 1;
                        }
                        p.WaitForExit();
                        if (p.ExitCode != 0 && !string.IsNullOrEmpty(errFile) && File.Exists(errFile))
                        {
                            errorText = File.ReadAllText(errFile, Encoding.UTF8).Trim();
                        }
                        return p.ExitCode;
                    }
                }
            }
            catch (System.ComponentModel.Win32Exception ex)
            {
                if (ex.NativeErrorCode == 1223)
                {
                    errorText = "CANCELLED";
                    return 1223;
                }
                errorText = ex.Message;
                return 1;
            }
            catch (Exception ex)
            {
                if (ex is IOException || ex is InvalidDataException || ex is InvalidOperationException || ex is UnauthorizedAccessException)
                {
                    errorText = ex.Message;
                    return 1;
                }
                throw;
            }
            finally
            {
                try { if (!string.IsNullOrEmpty(errFile) && File.Exists(errFile)) File.Delete(errFile); } catch { }
                try { if (!string.IsNullOrEmpty(errDir) && Directory.Exists(errDir)) Directory.Delete(errDir, false); } catch { }
            }
        }

        internal static bool EnableUserTipInLiveSession(
            TipSessionSnapshot preSnap,
            string userKeyKeyDir,
            out string enableError,
            bool forceActivateInSession = false)
        {
            enableError = "";
            // Hot-swap KeyKey live in the non-elevated desktop user's session via unified additive 0x0404
            // TsfHotSwapInterop.EnableKeyKeyTipForUser (never calls Set-WinUserLanguageList -Force, so
            // pre-existing Windows 11 Microsoft Quick and modded XP Old Quick 0404:E0xx0404 survive intact).
            bool nativeOk = false;
            string detail = "input.dll!InstallLayoutOrTip returned FALSE or previous session release timed out";
            try
            {
                nativeOk = TsfHotSwapInterop.EnableKeyKeyTipForUser(null, true, userKeyKeyDir, preSnap, forceActivateInSession);
            }
            catch (Exception ex)
            {
                detail = ex.Message;
                nativeOk = false;
            }

            if (!nativeOk)
            {
                if (preSnap != null && preSnap.ActiveLangId == 0x0404)
                {
                    try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                }
                enableError =
                    "KeyKey machine installation succeeded, but enabling KeyKey in your Windows input profile failed (" +
                    detail +
                    "). Please retry installation, or add KeyKey in Settings > Time & language > Language & region.";
                return false;
            }

            try { PlistStore.SignalConfigReload(userKeyKeyDir); } catch { }
            return true;
        }

        internal static void EnsureSmartCantoneseDefaults(string userConfigDir, string optionalScheme)
        {
            if (string.IsNullOrWhiteSpace(userConfigDir))
            {
                return;
            }
            Directory.CreateDirectory(userConfigDir);
            string cantoPath = PlistStore.PathForModule(userConfigDir, "SmartCantonese");
            PlistDocument cantoDoc = PlistStore.Load(cantoPath);
            if (!string.IsNullOrEmpty(optionalScheme))
            {
                cantoDoc.SetString("RomanizationScheme", optionalScheme);
            }
            else if (!cantoDoc.Strings.ContainsKey("RomanizationScheme"))
            {
                cantoDoc.SetString("RomanizationScheme", "NewYale");
            }
            // Strip legacy ShowCandidateListWithSpace and retired EnableInitialAbbreviations residue
            // and explicitly seed Space=NextPage (Cantonese multi-page default) and the 3 SmartCantonese
            // helper toggles (true) when unset (preserving any explicit user-saved choice).
            cantoDoc.Strings.Remove("ShowCandidateListWithSpace");
            cantoDoc.Strings.Remove("EnableInitialAbbreviations");
            if (!cantoDoc.Strings.ContainsKey("UseSpaceAsFirstCandidateSelectionKey"))
            {
                cantoDoc.SetBool("UseSpaceAsFirstCandidateSelectionKey", PlistStore.DefaultUseSpaceAsFirstCandidate);
            }
            if (!cantoDoc.Strings.ContainsKey("FuzzyLazySounds"))
            {
                cantoDoc.SetBool("FuzzyLazySounds", PlistStore.DefaultSmartCantoneseFuzzyLazySounds);
            }
            if (!cantoDoc.Strings.ContainsKey("EnablePhonologicalAbbreviations"))
            {
                cantoDoc.SetBool("EnablePhonologicalAbbreviations", PlistStore.DefaultSmartCantonesePhonologicalAbbrev);
            }
            if (!cantoDoc.Strings.ContainsKey("EnableMixedPhonologicalAbbreviations"))
            {
                cantoDoc.SetBool("EnableMixedPhonologicalAbbreviations", PlistStore.DefaultSmartCantoneseMixedAbbrev);
            }
            PlistStore.SaveAtomic(cantoPath, cantoDoc);
        }

        internal static bool ValidateCinFile(string cinPath, out string errorMessage)
        {
            errorMessage = "";
            if (string.IsNullOrWhiteSpace(cinPath))
            {
                return true;
            }
            if (!File.Exists(cinPath))
            {
                errorMessage = "Selected .cin file does not exist: " + cinPath;
                return false;
            }
            CinTableInfo info;
            string normalized;
            if (!CinHelper.TryParseAndNormalize(cinPath, out info, out normalized, out errorMessage) || info == null)
            {
                if (string.IsNullOrWhiteSpace(errorMessage))
                {
                    errorMessage = "Invalid .cin input method table.";
                }
                return false;
            }
            return true;
        }

        internal static void ApplyUserPersonalization(
            string userConfigDir,
            string uiLanguage,
            string primaryIm,
            string cantoScheme,
            string themeMode,
            string customCinPath,
            out string importedCinModuleId)
        {
            importedCinModuleId = null;
            Directory.CreateDirectory(userConfigDir);

            string generalPath = PlistStore.PathForModule(userConfigDir);
            PlistDocument generalDoc = PlistStore.Load(generalPath);

            if (!string.IsNullOrWhiteSpace(customCinPath))
            {
                if (!File.Exists(customCinPath))
                {
                    throw new FileNotFoundException("Selected custom .cin file was not found.", customCinPath);
                }
                CinTableInfo imported;
                string err;
                if (!CinHelper.InstallCinHeadless(userConfigDir, customCinPath, out imported, out err) || imported == null)
                {
                    throw new InvalidOperationException("Failed to import custom .cin table: " + (string.IsNullOrWhiteSpace(err) ? "Invalid .cin format." : err));
                }
                importedCinModuleId = imported.ModuleId;
                generalDoc = PlistStore.Load(generalPath);
            }

            string effectivePrimary = !string.IsNullOrEmpty(importedCinModuleId) ? importedCinModuleId : primaryIm;
            generalDoc.SetString("UiLanguage", uiLanguage);
            generalDoc.SetString("PrimaryInputMethod", effectivePrimary);
            generalDoc.SetString("Win11ThemeMode", themeMode);
            if (!generalDoc.Strings.ContainsKey("ShouldUseNotifyWindow"))
                generalDoc.SetBool("ShouldUseNotifyWindow", false);
            if (!generalDoc.Strings.ContainsKey("ShouldPlaySoundOnTypingError"))
                generalDoc.SetBool("ShouldPlaySoundOnTypingError", true);
            if (!generalDoc.Strings.ContainsKey("OneKeyTriggerKey"))
                generalDoc.SetString("OneKeyTriggerKey", "");
            if (!generalDoc.Strings.ContainsKey("IgnoreShiftAsAlphanumericModeToggleKey"))
                generalDoc.SetBool("IgnoreShiftAsAlphanumericModeToggleKey", true);
            if (!generalDoc.Strings.ContainsKey("ToggleFullWidthWithShiftSpace"))
                generalDoc.SetBool("ToggleFullWidthWithShiftSpace", false);
            if (!generalDoc.Strings.ContainsKey("ChineseConverterToggleKey"))
                generalDoc.SetString("ChineseConverterToggleKey", "");
            if (!generalDoc.Strings.ContainsKey("RepeatLastCommitTextKey"))
                generalDoc.SetString("RepeatLastCommitTextKey", "");

            // On fresh setup (absent ModulesSuppressedFromUI), hide legacy single-char Generic-NewYale-cin
            // unless it is the chosen/preserved primary IM; honor existing saved lists unchanged on upgrades.
            List<string> sup = generalDoc.Arrays.ContainsKey("ModulesSuppressedFromUI")
                ? generalDoc.GetArray("ModulesSuppressedFromUI")
                : new List<string> { "Generic-NewYale-cin" };
            sup.RemoveAll(x => string.Equals(x, effectivePrimary, StringComparison.OrdinalIgnoreCase));
            generalDoc.SetArray("ModulesSuppressedFromUI", sup);

            PlistStore.SaveAtomic(generalPath, generalDoc);

            EnsureSmartCantoneseDefaults(userConfigDir, cantoScheme);

            PlistStore.SignalConfigReload(userConfigDir);
        }

        internal static bool HasExistingInstallation()
        {
            try
            {
                using (RegistryKey baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey k = baseKey.OpenSubKey(UninstallRegPath, false))
                {
                    if (k != null)
                    {
                        string activeRt = k.GetValue("ActiveRuntimeDir") as string;
                        return !string.IsNullOrWhiteSpace(activeRt);
                    }
                }
            }
            catch
            {
            }
            return false;
        }

        internal static string SanitizeInstalledVersion(string raw)
        {
            if (string.IsNullOrWhiteSpace(raw))
            {
                return "";
            }
            string trimmed = raw.Trim();
            if (trimmed.Length > 1 && (trimmed[0] == 'v' || trimmed[0] == 'V'))
            {
                trimmed = trimmed.Substring(1);
            }
            var sb = new StringBuilder(Math.Min(32, trimmed.Length));
            for (int i = 0; i < trimmed.Length && sb.Length < 32; ++i)
            {
                char c = trimmed[i];
                bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_';
                if (!ok)
                {
                    return "";
                }
                sb.Append(c);
            }
            return sb.ToString();
        }

        internal static string GetInstalledVersion()
        {
            try
            {
                using (RegistryKey baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey k = baseKey.OpenSubKey(UninstallRegPath, false))
                {
                    if (k != null)
                    {
                        string activeRt = k.GetValue("ActiveRuntimeDir") as string;
                        if (string.IsNullOrWhiteSpace(activeRt))
                        {
                            return "";
                        }
                        string dispVer = k.GetValue("DisplayVersion") as string;
                        return SanitizeInstalledVersion(dispVer);
                    }
                }
            }
            catch
            {
            }
            return "";
        }

        internal static string ResolveInstalledPreferencesExe(string fallbackInstallDir)
        {
            return ResolveInstalledRuntimeExe(fallbackInstallDir, "KeyKeyPreferences.exe");
        }

        internal static string ResolveInstalledRuntimeExe(string fallbackInstallDir, string exeName)
        {
            try
            {
                using (RegistryKey baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey k = baseKey.OpenSubKey(UninstallRegPath, false))
                {
                    if (k != null)
                    {
                        string activeRt = k.GetValue("ActiveRuntimeDir") as string;
                        if (!string.IsNullOrWhiteSpace(activeRt))
                        {
                            string candidate = Path.Combine(activeRt, exeName);
                            if (File.Exists(candidate)) return candidate;
                        }
                    }
                }
            }
            catch
            {
            }
            if (!string.IsNullOrWhiteSpace(fallbackInstallDir) && Directory.Exists(fallbackInstallDir))
            {
                string[] dirs = Directory.GetDirectories(fallbackInstallDir, "runtime-*");
                Array.Sort(dirs, StringComparer.OrdinalIgnoreCase);
                for (int i = dirs.Length - 1; i >= 0; --i)
                {
                    string candidate = Path.Combine(dirs[i], exeName);
                    if (File.Exists(candidate)) return candidate;
                }
            }
            return null;
        }

        internal static List<string> DetectAppsHoldingStaleKeyKeyRuntime(string installDir)
        {
            var found = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            string activeRt = null;
            try
            {
                using (RegistryKey baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey k = baseKey.OpenSubKey(UninstallRegPath, false))
                {
                    if (k != null)
                    {
                        activeRt = k.GetValue("ActiveRuntimeDir") as string;
                    }
                }
            }
            catch
            {
            }
            string normActive = "";
            if (!string.IsNullOrWhiteSpace(activeRt))
            {
                try { normActive = Path.GetFullPath(activeRt).TrimEnd('\\', '/') + "\\"; }
                catch { normActive = ""; }
            }
            if (string.IsNullOrEmpty(normActive))
            {
                return new List<string>();
            }
            string normInstall = "";
            if (!string.IsNullOrWhiteSpace(installDir))
            {
                try { normInstall = Path.GetFullPath(installDir).TrimEnd('\\', '/') + "\\"; }
                catch { normInstall = ""; }
            }

            int selfPid = 0;
            try { selfPid = Process.GetCurrentProcess().Id; } catch { }
            var ignored = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "KeyKeySetup", "KeyKeyUninstall", "KeyKeyUIHost", "KeyKeyPreferences", "Idle", "System"
            };

            Process[] procs = null;
            try { procs = Process.GetProcesses(); } catch { return new List<string>(); }
            foreach (Process proc in procs)
            {
                try
                {
                    using (proc)
                    {
                        if (proc.Id == selfPid) continue;
                        string pname = proc.ProcessName;
                        if (string.IsNullOrWhiteSpace(pname) || ignored.Contains(pname) || found.Contains(pname))
                        {
                            continue;
                        }
                        ProcessModuleCollection mods = proc.Modules;
                        foreach (ProcessModule mod in mods)
                        {
                            try
                            {
                                string modPath = mod.FileName;
                                if (string.IsNullOrEmpty(modPath)) continue;
                                string leaf = Path.GetFileName(modPath);
                                bool isTsfDll = string.Equals(leaf, "KeyKeyTSF64.dll", StringComparison.OrdinalIgnoreCase) ||
                                                string.Equals(leaf, "KeyKeyTSF_arm64.dll", StringComparison.OrdinalIgnoreCase) ||
                                                string.Equals(leaf, "KeyKeyTSF_x64.dll", StringComparison.OrdinalIgnoreCase) ||
                                                string.Equals(leaf, "KeyKeyTSF32.dll", StringComparison.OrdinalIgnoreCase) ||
                                                (!string.IsNullOrEmpty(normInstall) &&
                                                 modPath.StartsWith(normInstall, StringComparison.OrdinalIgnoreCase) &&
                                                 leaf.IndexOf("KeyKeyTSF", StringComparison.OrdinalIgnoreCase) >= 0);
                                if (!isTsfDll) continue;
                                string fullMod = Path.GetFullPath(modPath);
                                if (string.IsNullOrEmpty(normActive) ||
                                    !fullMod.StartsWith(normActive, StringComparison.OrdinalIgnoreCase))
                                {
                                    found.Add(pname);
                                    break;
                                }
                            }
                            catch
                            {
                            }
                        }
                    }
                }
                catch
                {
                }
            }

            var list = new List<string>(found);
            list.Sort(StringComparer.OrdinalIgnoreCase);
            return list;
        }

        internal static string FormatStaleAppsSummary(IList<string> apps, string lang)
        {
            if (apps == null || apps.Count == 0)
            {
                return "";
            }
            int showCount = Math.Min(5, apps.Count);
            var shown = new string[showCount];
            for (int i = 0; i < showCount; ++i)
            {
                shown[i] = apps[i];
            }
            string summary = string.Join(", ", shown);
            if (apps.Count > 5)
            {
                if (lang == "en")
                    summary += " (+" + (apps.Count - 5) + " more)";
                else if (lang == "zh-CN")
                    summary += " 等共 " + apps.Count + " 个程序";
                else
                    summary += " 等共 " + apps.Count + " 個程式";
            }
            return summary;
        }

        internal static void StartInstalledUiHostIfNonAdmin(string fallbackInstallDir)
        {
            if (IsAdministrator())
            {
                return;
            }
            try
            {
                string uiHostExe = ResolveInstalledRuntimeExe(fallbackInstallDir, "KeyKeyUIHost.exe");
                if (!string.IsNullOrWhiteSpace(uiHostExe) && File.Exists(uiHostExe))
                {
                    Process.Start(new ProcessStartInfo
                    {
                        FileName = uiHostExe,
                        Arguments = "--background",
                        WorkingDirectory = Path.GetDirectoryName(uiHostExe) ?? fallbackInstallDir,
                        UseShellExecute = false,
                        CreateNoWindow = true
                    });
                }
            }
            catch
            {
            }
        }

        internal static string QuoteArg(string val)
        {
            return TsfHotSwapInterop.QuoteCommandLineArg(val);
        }

        private static int RunSelfTest(string isolatedDir)
        {
            try
            {
                if (Directory.Exists(isolatedDir)) Directory.Delete(isolatedDir, true);
                Directory.CreateDirectory(isolatedDir);

                // 1. Verify PE EOF overlay KeyKeyPayload.tar.gz extraction, zero EOF ZipSfx EOCD marker,
                //    zero script files, required bundle files, KeyKeyRunUiHostW export, valid PE checksums, and low entropy.
                string extractDir = Path.Combine(isolatedDir, "payload");
                ExtractEmbeddedPayloadSafe(extractDir);
                string[] required = new[]
                {
                    "KeyKeyTSF64.dll",
                    "KeyKeyTSF32.dll",
                    "KeyKeyPhraseHelper.dll",
                    "KeyKeyPreferences.exe",
                    "KeyKeyUIHost.exe",
                    "KeyKeyUninstall.exe",
                    @"Databases\KeyKeyLexicon.klm",
                    "LICENSE.txt",
                    "THIRD_PARTY_NOTICES.md"
                };
                foreach (string rel in required)
                {
                    string fp = Path.Combine(extractDir, rel);
                    if (!File.Exists(fp) || new FileInfo(fp).Length <= 0)
                        throw new Exception("Overlay payload missing required file: " + rel);
                }
                if (File.Exists(Path.Combine(extractDir, @"Databases\KeyKey.db")))
                    throw new Exception("Overlay payload should be slim .klm-only (found KeyKey.db).");
                if (File.Exists(Path.Combine(extractDir, @"DataTables\Relaxhk.cin"))
                    || File.Exists(Path.Combine(extractDir, @"DataTables\NewYale.cin")))
                    throw new Exception("Overlay payload must not duplicate built-in Relaxhk.cin/NewYale.cin (already embedded in KeyKeyLexicon.klm).");

                var forbiddenExts = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
                {
                    ".ps1", ".cmd", ".bat", ".vbs", ".js", ".cs"
                };
                foreach (string extractedFile in Directory.GetFiles(extractDir, "*", SearchOption.AllDirectories))
                {
                    string ext = Path.GetExtension(extractedFile);
                    if (forbiddenExts.Contains(ext))
                        throw new Exception("Setup overlay payload must not contain script/source file: " + extractedFile);
                }

                string setupSelfPath = Assembly.GetExecutingAssembly().Location;
                uint setupHdrSum, setupCompSum;
                if (!TsfHotSwapInterop.VerifyPeHeaderCheckSum(setupSelfPath, out setupHdrSum, out setupCompSum))
                    throw new Exception("Setup PE checksum invalid: header=0x" + setupHdrSum.ToString("X8") + " computed=0x" + setupCompSum.ToString("X8"));

                long endOfSections;
                uint sizeOfCode;
                uint debugDirSize;
                double maxSectionEntropy;
                string maxEntSecName;
                TsfHotSwapInterop.InspectPeSectionHygiene(
                    setupSelfPath, out endOfSections, out sizeOfCode, out debugDirSize, out maxSectionEntropy, out maxEntSecName);
                long setupFileLen = new FileInfo(setupSelfPath).Length;
                if (endOfSections >= setupFileLen)
                    throw new Exception("Expected Setup payload in PE EOF overlay beyond endOfSections=" + endOfSections + " (fileLen=" + setupFileLen + ").");
                if (sizeOfCode >= 2u * 1024u * 1024u)
                    throw new Exception("Setup SizeOfCode unexpectedly bloated (" + sizeOfCode + " B; payload must remain in PE EOF overlay).");
                if (maxSectionEntropy >= 6.6)
                    throw new Exception("Setup PE section '" + maxEntSecName + "' entropy too high (" + maxSectionEntropy.ToString("0.0000", CultureInfo.InvariantCulture) + " >= 6.6).");
                if (TsfHotSwapInterop.HasTrailingZipEocdSignature(setupSelfPath))
                    throw new Exception("Setup executable contains a trailing ZIP EOCD (PK\\x05\\x06) marker that triggers (ZipSfx) AV classification.");

                string[] extractedBinaries = IsExperimentalArm64Build
                    ? new[]
                    {
                        "KeyKeyTSF64.dll",
                        "KeyKeyTSF_arm64.dll",
                        "KeyKeyTSF_x64.dll",
                        "KeyKeyTSF32.dll",
                        "KeyKeyPhraseHelper.dll",
                        "KeyKeyPreferences.exe",
                        "KeyKeyUIHost.exe",
                        "KeyKeyUninstall.exe"
                    }
                    : new[]
                    {
                        "KeyKeyTSF64.dll",
                        "KeyKeyTSF32.dll",
                        "KeyKeyPhraseHelper.dll",
                        "KeyKeyPreferences.exe",
                        "KeyKeyUIHost.exe",
                        "KeyKeyUninstall.exe"
                    };
                if (!IsExperimentalArm64Build)
                {
                    if (File.Exists(Path.Combine(extractDir, "KeyKeyTSF_arm64.dll")) ||
                        File.Exists(Path.Combine(extractDir, "KeyKeyTSF_x64.dll")))
                    {
                        throw new Exception("Standard x64 Setup payload must not include experimental ARM64 sibling DLLs.");
                    }
                }
                else
                {
                    foreach (string armSib in new[] { "KeyKeyTSF_arm64.dll", "KeyKeyTSF_x64.dll" })
                    {
                        string armSibPath = Path.Combine(extractDir, armSib);
                        if (!File.Exists(armSibPath) || new FileInfo(armSibPath).Length <= 0)
                            throw new Exception("Experimental ARM64 Setup payload missing required sibling binary: " + armSib);
                    }
                }
                foreach (string binRel in extractedBinaries)
                {
                    uint binHdr, binComp;
                    string binPath = Path.Combine(extractDir, binRel);
                    if (!TsfHotSwapInterop.VerifyPeHeaderCheckSum(binPath, out binHdr, out binComp))
                        throw new Exception("Extracted binary '" + binRel + "' has invalid PE checksum: header=0x" + binHdr.ToString("X8") + " computed=0x" + binComp.ToString("X8"));
                }

                // 1a. Verify extracted KeyKeyTSF64.dll exports DllGetClassObject + KeyKeyRunUiHostW
                //     (with LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR = 0x100 so ARM64X forwarder finds sibling DLLs)
                //     and verify ExtractTarGzToDirectorySafe rejects Tar-Slip (../) and symlink (typeflag '2') entries.
                IntPtr hTsfCheck = LoadLibraryExW(
                    Path.Combine(extractDir, "KeyKeyTSF64.dll"),
                    IntPtr.Zero,
                    0x00000100u /* LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR */ | 0x00001000u /* LOAD_LIBRARY_SEARCH_DEFAULT_DIRS */);
                if (hTsfCheck == IntPtr.Zero)
                    throw new Exception("Failed to load extracted KeyKeyTSF64.dll (Win32 " + Marshal.GetLastWin32Error() + ").");
                try
                {
                    if (GetProcAddress(hTsfCheck, "DllGetClassObject") == IntPtr.Zero)
                        throw new Exception("Extracted KeyKeyTSF64.dll is missing required export DllGetClassObject.");
                    if (GetProcAddress(hTsfCheck, "KeyKeyRunUiHostW") == IntPtr.Zero)
                        throw new Exception("Extracted KeyKeyTSF64.dll is missing required export KeyKeyRunUiHostW.");
                }
                finally
                {
                    FreeLibrary(hTsfCheck);
                }

                // 1a-arm64. Verify ValidateOptionalArm64PayloadForHost fail-closed contract across all 6 branches.
                {
                    string armValRoot = Path.Combine(isolatedDir, "arm64_payload_guard");
                    string stdDir = Path.Combine(armValRoot, "std");
                    string pairDir = Path.Combine(armValRoot, "pair");
                    string halfDir = Path.Combine(armValRoot, "half");
                    string emptyDir = Path.Combine(armValRoot, "empty_sib");
                    Directory.CreateDirectory(stdDir);
                    Directory.CreateDirectory(pairDir);
                    Directory.CreateDirectory(halfDir);
                    Directory.CreateDirectory(emptyDir);
                    File.WriteAllText(Path.Combine(pairDir, "KeyKeyTSF_arm64.dll"), "arm64", new UTF8Encoding(false));
                    File.WriteAllText(Path.Combine(pairDir, "KeyKeyTSF_x64.dll"), "x64", new UTF8Encoding(false));
                    File.WriteAllText(Path.Combine(halfDir, "KeyKeyTSF_arm64.dll"), "arm64", new UTF8Encoding(false));
                    File.WriteAllText(Path.Combine(emptyDir, "KeyKeyTSF_arm64.dll"), "arm64", new UTF8Encoding(false));
                    File.WriteAllBytes(Path.Combine(emptyDir, "KeyKeyTSF_x64.dll"), new byte[0]);

                    bool gotPair;
                    TsfHotSwapInterop.ValidateOptionalArm64PayloadForHost(stdDir, false, out gotPair);
                    if (gotPair) throw new Exception("Standard payload on x64 unexpectedly reported hasArm64Pair=true.");
                    TsfHotSwapInterop.ValidateOptionalArm64PayloadForHost(stdDir, true, out gotPair);
                    if (gotPair) throw new Exception("Standard payload on ARM64 unexpectedly reported hasArm64Pair=true.");
                    TsfHotSwapInterop.ValidateOptionalArm64PayloadForHost(pairDir, true, out gotPair);
                    if (!gotPair) throw new Exception("Complete ARM64 payload on ARM64 host did not report hasArm64Pair=true.");

                    bool x64Blocked = false;
                    try { TsfHotSwapInterop.ValidateOptionalArm64PayloadForHost(pairDir, false, out gotPair); }
                    catch (PlatformNotSupportedException) { x64Blocked = true; }
                    if (!x64Blocked) throw new Exception("ValidateOptionalArm64PayloadForHost failed to reject ARM64 payload on x64 host.");

                    bool halfBlocked = false;
                    try { TsfHotSwapInterop.ValidateOptionalArm64PayloadForHost(halfDir, true, out gotPair); }
                    catch (FileNotFoundException) { halfBlocked = true; }
                    if (!halfBlocked) throw new Exception("ValidateOptionalArm64PayloadForHost failed to reject half-pair ARM64 payload.");

                    bool emptyBlocked = false;
                    try { TsfHotSwapInterop.ValidateOptionalArm64PayloadForHost(emptyDir, true, out gotPair); }
                    catch (FileNotFoundException) { emptyBlocked = true; }
                    if (!emptyBlocked) throw new Exception("ValidateOptionalArm64PayloadForHost failed to reject 0-byte ARM64 sibling DLL.");
                }

                Func<string, byte, byte[]> makeBadTarGz = (entryName, typeFlag) =>
                {
                    byte[] hdr = new byte[512];
                    byte[] nb = Encoding.UTF8.GetBytes(entryName);
                    Buffer.BlockCopy(nb, 0, hdr, 0, Math.Min(nb.Length, 100));
                    byte[] mode = Encoding.ASCII.GetBytes("0000644\0"); Buffer.BlockCopy(mode, 0, hdr, 100, mode.Length);
                    byte[] zero8 = Encoding.ASCII.GetBytes("0000000\0"); Buffer.BlockCopy(zero8, 0, hdr, 108, zero8.Length); Buffer.BlockCopy(zero8, 0, hdr, 116, zero8.Length);
                    byte[] sz = Encoding.ASCII.GetBytes("00000000000\0"); Buffer.BlockCopy(sz, 0, hdr, 124, sz.Length); Buffer.BlockCopy(sz, 0, hdr, 136, sz.Length);
                    for (int c = 148; c < 156; ++c) hdr[c] = 0x20;
                    hdr[156] = typeFlag;
                    byte[] ustar = Encoding.ASCII.GetBytes("ustar\0"); Buffer.BlockCopy(ustar, 0, hdr, 257, ustar.Length);
                    hdr[263] = (byte)'0'; hdr[264] = (byte)'0';
                    int sum = 0;
                    for (int b = 0; b < 512; ++b) sum += hdr[b];
                    byte[] sumB = Encoding.ASCII.GetBytes(Convert.ToString(sum, 8).PadLeft(6, '0'));
                    Buffer.BlockCopy(sumB, 0, hdr, 148, 6);
                    hdr[154] = 0; hdr[155] = 0x20;
                    using (var ms = new MemoryStream())
                    {
                        using (var gz = new GZipStream(ms, CompressionMode.Compress, true))
                        {
                            gz.Write(hdr, 0, 512);
                            gz.Write(new byte[1024], 0, 1024);
                        }
                        return ms.ToArray();
                    }
                };
                string tarNegDir = Path.Combine(isolatedDir, "tar_neg");
                bool slipBlocked = false;
                try
                {
                    using (var ms = new MemoryStream(makeBadTarGz("../escape.txt", (byte)'0')))
                    {
                        TsfHotSwapInterop.ExtractTarGzToDirectorySafe(ms, tarNegDir);
                    }
                }
                catch (InvalidOperationException) { slipBlocked = true; }
                catch (InvalidDataException) { slipBlocked = true; }
                if (!slipBlocked || File.Exists(Path.Combine(isolatedDir, "escape.txt")))
                    throw new Exception("ExtractTarGzToDirectorySafe failed to reject Tar-Slip ../escape.txt entry.");

                bool symlinkBlocked = false;
                try
                {
                    using (var ms = new MemoryStream(makeBadTarGz("badlink", (byte)'2')))
                    {
                        TsfHotSwapInterop.ExtractTarGzToDirectorySafe(ms, tarNegDir);
                    }
                }
                catch (InvalidDataException) { symlinkBlocked = true; }
                if (!symlinkBlocked)
                    throw new Exception("ExtractTarGzToDirectorySafe failed to reject symlink typeflag '2' entry.");

                // 1b. Live NTFS SEC_IMAGE rename-and-substitute TOCTOU proof: map a probe x64 PE with a KKTG2026
                //     overlay, rename it aside while mapped, place a trojan substitute at the original pathname,
                //     and verify OpenVerifiedMappedModuleStream reads the true moved image and blocks further renames.
                string probeSrcDll = Path.Combine(extractDir, "KeyKeyPhraseHelper.dll");
                string probePath = Path.Combine(isolatedDir, "toctou_probe.dll");
                string probeMoved = Path.Combine(isolatedDir, "toctou_probe.dll.moved");
                File.Copy(probeSrcDll, probePath, true);
                byte[] realPayload = Encoding.UTF8.GetBytes("KEYKEY_REAL_OVERLAY_PAYLOAD_2026");
                byte[] realSha;
                using (var shaProbe = SHA256.Create())
                {
                    realSha = shaProbe.ComputeHash(realPayload);
                }
                using (var ap = new FileStream(probePath, FileMode.Append, FileAccess.Write, FileShare.None))
                {
                    byte[] lenB = BitConverter.GetBytes((long)realPayload.Length);
                    ap.Write(PayloadOverlayMagic, 0, PayloadOverlayMagic.Length);
                    ap.Write(lenB, 0, lenB.Length);
                    ap.Write(realSha, 0, realSha.Length);
                    ap.Write(realPayload, 0, realPayload.Length);
                    ap.Flush(true);
                }
                IntPtr hProbe = LoadLibraryExW(probePath, IntPtr.Zero, 0x00000001u /* DONT_RESOLVE_DLL_REFERENCES */);
                if (hProbe == IntPtr.Zero)
                    throw new Exception("LoadLibraryExW failed on toctou_probe.dll (Win32 " + Marshal.GetLastWin32Error() + ").");
                try
                {
                    File.Move(probePath, probeMoved);
                    File.Copy(probeSrcDll, probePath, true);
                    byte[] trojanPayload = Encoding.UTF8.GetBytes("TROJAN_SUBSTITUTE_OVERLAY");
                    byte[] trojanSha;
                    using (var shaTroj = SHA256.Create())
                    {
                        trojanSha = shaTroj.ComputeHash(trojanPayload);
                    }
                    using (var tp = new FileStream(probePath, FileMode.Append, FileAccess.Write, FileShare.None))
                    {
                        byte[] lenT = BitConverter.GetBytes((long)trojanPayload.Length);
                        tp.Write(PayloadOverlayMagic, 0, PayloadOverlayMagic.Length);
                        tp.Write(lenT, 0, lenT.Length);
                        tp.Write(trojanSha, 0, trojanSha.Length);
                        tp.Write(trojanPayload, 0, trojanPayload.Length);
                        tp.Flush(true);
                    }

                    using (FileStream verifiedFs = OpenVerifiedMappedModuleStream(hProbe))
                    {
                        long pOff, pLen;
                        byte[] gotSha;
                        LocateOverlayPayload(verifiedFs, out pOff, out pLen, out gotSha);
                        if (pLen != realPayload.Length || !string.Equals(FormatHexUpper(gotSha), FormatHexUpper(realSha), StringComparison.Ordinal))
                            throw new Exception("OpenVerifiedMappedModuleStream opened substitute pathname instead of kernel-mapped moved image!");

                        bool secondMoveBlocked = false;
                        try
                        {
                            File.Move(probeMoved, probeMoved + ".2");
                        }
                        catch (IOException)
                        {
                            secondMoveBlocked = true;
                        }
                        if (!secondMoveBlocked)
                            throw new Exception("OpenVerifiedMappedModuleStream failed to block File.Move while FILE_SHARE_READ-only handle was open!");
                    }
                }
                finally
                {
                    FreeLibrary(hProbe);
                }

                // 1c. Verify --payload-sha256 mismatch is rejected before tar.gz extraction.
                bool badShaRejected = false;
                try
                {
                    ExtractEmbeddedPayloadSafe(Path.Combine(isolatedDir, "bad_sha_dest"), new string('0', 64));
                }
                catch (InvalidDataException)
                {
                    badShaRejected = true;
                }
                if (!badShaRejected)
                    throw new Exception("ExtractEmbeddedPayloadSafe did not reject a mismatched requiredPayloadSha256Hex!");

                // 2. Verify stale-runtime detector contract once, then trilingual wizard instantiation across
                //    zh-HK, zh-CN, en + sandbox Enter safety + recursive zero-clip layout verification across
                //    live DPI and simulated 100%..200% scales.
                var probeEmpty = DetectAppsHoldingStaleKeyKeyRuntime("");
                if (probeEmpty == null)
                {
                    throw new Exception("DetectAppsHoldingStaleKeyKeyRuntime returned null.");
                }
                float?[] dpiScales = new float?[] { null, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
                foreach (string loc in new[] { "zh-HK", "zh-CN", "en" })
                {
                    for (int si = 0; si < dpiScales.Length; ++si)
                    {
                        using (var wiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", isolatedDir, loc, dpiScales[si], false, null, false, false))
                        {
                            if (wiz.Text.Length == 0) throw new Exception("Empty setup wizard title for " + loc);
                            if (!wiz.IsSandboxMultilineAcceptsReturnForTest())
                                throw new Exception("Setup sandbox TextBox must be Multiline + AcceptsReturn (" + loc + ").");
                            wiz.VerifyAllStepsLayoutForTest();
                        }
                        using (var wizStdArm = new SetupWizardForm(isolatedDir, "S-1-5-21-0", isolatedDir, loc, dpiScales[si], false, null, true, false))
                        {
                            wizStdArm.VerifyArm64NoticeStep0ForTest("std-on-arm64", true, true);
                        }
                        using (var wizExpArm = new SetupWizardForm(isolatedDir, "S-1-5-21-0", isolatedDir, loc, dpiScales[si], false, null, true, true))
                        {
                            wizExpArm.VerifyArm64NoticeStep0ForTest("exp-on-arm64", true, true);
                        }
                        using (var wizExpX64 = new SetupWizardForm(isolatedDir, "S-1-5-21-0", isolatedDir, loc, dpiScales[si], false, null, false, true))
                        {
                            wizExpX64.VerifyArm64NoticeStep0ForTest("exp-on-x64-blocked", true, false);
                        }
                    }
                }

                // 2b. Verify Win32 QuoteArg escapes trailing backslashes cleanly
                if (QuoteArg(@"C:\Program Files\KeyKeyWin\") != "\"C:\\Program Files\\KeyKeyWin\\\\\"")
                    throw new Exception("Setup QuoteArg failed to escape trailing backslash: " + QuoteArg(@"C:\Program Files\KeyKeyWin\"));

                // 3. Verify personalization + custom .cin pre-import into isolated user dir (and strict rejection on invalid .cin)
                string userCfgDir = Path.Combine(isolatedDir, "user_keykey");
                string badCin = Path.Combine(isolatedDir, "Broken.cin");
                File.WriteAllText(badCin, "%gen_inp\n%ename Broken\n", new UTF8Encoding(false));
                string badCinErr;
                if (ValidateCinFile(badCin, out badCinErr))
                    throw new Exception("ValidateCinFile unexpectedly accepted .cin with zero %chardef entries.");
                bool badCinThrew = false;
                try
                {
                    string unusedId;
                    ApplyUserPersonalization(userCfgDir, "zh-HK", "SmartCantonese", "Yale", "Classic", badCin, out unusedId);
                }
                catch (InvalidOperationException)
                {
                    badCinThrew = true;
                }
                if (!badCinThrew)
                    throw new Exception("ApplyUserPersonalization silently swallowed invalid .cin error instead of throwing.");
                string sampleCin = Path.Combine(isolatedDir, "MyHK.cin");
                File.WriteAllText(
                    sampleCin,
                    "%gen_inp\n%ename MyHK\n%cname \u9999\u6E2F\u81EA\u8A02\n%selkey 123456789\n%keyname begin\na \u65E5\n%keyname end\n%chardef begin\na \u65E5\n%chardef end\n",
                    new UTF8Encoding(false));

                string importedId;
                ApplyUserPersonalization(userCfgDir, "zh-HK", "SmartCantonese", "Yale", "Classic", sampleCin, out importedId);
                if (importedId != "Generic-MyHK-cin")
                    throw new Exception("Setup personalization failed to import custom .cin: " + importedId);

                PlistDocument genDoc = PlistStore.Load(PlistStore.PathForModule(userCfgDir));
                if (genDoc.GetString("PrimaryInputMethod") != "Generic-MyHK-cin" ||
                    genDoc.GetString("Win11ThemeMode") != "Classic" ||
                    genDoc.GetString("UiLanguage") != "zh-HK" ||
                    genDoc.GetString("OneKeyTriggerKey", "BAD") != "" ||
                    genDoc.GetBool("IgnoreShiftAsAlphanumericModeToggleKey", false) != true ||
                    genDoc.GetBool("ToggleFullWidthWithShiftSpace", true) != false ||
                    genDoc.GetString("ChineseConverterToggleKey", "BAD") != "" ||
                    genDoc.GetString("RepeatLastCommitTextKey", "BAD") != "")
                    throw new Exception("Personalization plist values mismatch.");

                if (!genDoc.GetArray("ModulesSuppressedFromUI").Contains("Generic-NewYale-cin"))
                    throw new Exception("Fresh personalization did not suppress Generic-NewYale-cin by default.");

                PlistDocument myHkDoc = PlistStore.Load(PlistStore.PathForModule(userCfgDir, "Generic-MyHK-cin"));
                if (myHkDoc.GetBool("ComposeWhileTyping", true) ||
                    myHkDoc.GetInt("MaximumRadicalLength", 0) != 20)
                    throw new Exception("Imported custom .cin plist did not default ComposeWhileTyping=false and MaximumRadicalLength=20.");

                PlistDocument cantoDoc = PlistStore.Load(PlistStore.PathForModule(userCfgDir, "SmartCantonese"));
                if (cantoDoc.GetString("RomanizationScheme") != "Yale" ||
                    cantoDoc.GetBool("UseSpaceAsFirstCandidateSelectionKey", true) != false ||
                    cantoDoc.GetBool("FuzzyLazySounds", false) != true ||
                    cantoDoc.GetBool("EnablePhonologicalAbbreviations", false) != true ||
                    cantoDoc.GetBool("EnableMixedPhonologicalAbbreviations", false) != true ||
                    cantoDoc.Strings.ContainsKey("EnableInitialAbbreviations"))
                    throw new Exception("SmartCantonese personalization did not persist Yale with Space=NextPage, FuzzyLazySounds=true, EnablePhonologicalAbbreviations=true, EnableMixedPhonologicalAbbreviations=true, and stripped retired abbrev key.");

                // 3b. Verify TF_INPUTPROCESSORPROFILE struct marshaling size matches Windows SDK msctf.h
                int expectedProfileSize = (IntPtr.Size == 8) ? 88 : 68;
                int actualProfileSize = Marshal.SizeOf(typeof(KeyKeyWinNative.TF_INPUTPROCESSORPROFILE));
                if (actualProfileSize != expectedProfileSize)
                    throw new Exception("TF_INPUTPROCESSORPROFILE size mismatch: expected " + expectedProfileSize + ", got " + actualProfileSize);

                // 3c. Verify EnsureSmartCantoneseDefaults strips legacy ShowCandidateListWithSpace & retired
                //     EnableInitialAbbreviations, seeds Space=false and the 3 Cantonese helpers=true when absent
                //     even for non-Cantonese primary IMs, and preserves explicit user-saved values (including false).
                string legacyDir = Path.Combine(isolatedDir, "user_legacy_canto");
                Directory.CreateDirectory(legacyDir);
                string legacyCantoPath = PlistStore.PathForModule(legacyDir, "SmartCantonese");
                PlistDocument legacySeed = new PlistDocument();
                legacySeed.SetBool("ShowCandidateListWithSpace", true);
                legacySeed.SetBool("EnableInitialAbbreviations", true);
                PlistStore.SaveAtomic(legacyCantoPath, legacySeed);
                string unusedLegacy;
                ApplyUserPersonalization(legacyDir, "zh-HK", "Generic-simplex5-hk-cin", "", "Auto", "", out unusedLegacy);
                PlistDocument legacyAfter = PlistStore.Load(legacyCantoPath);
                if (legacyAfter.Strings.ContainsKey("ShowCandidateListWithSpace") ||
                    legacyAfter.Strings.ContainsKey("EnableInitialAbbreviations") ||
                    legacyAfter.GetString("RomanizationScheme", "") != "NewYale" ||
                    !legacyAfter.Strings.ContainsKey("UseSpaceAsFirstCandidateSelectionKey") ||
                    legacyAfter.GetBool("UseSpaceAsFirstCandidateSelectionKey", true) != false ||
                    !legacyAfter.Strings.ContainsKey("FuzzyLazySounds") ||
                    legacyAfter.GetBool("FuzzyLazySounds", false) != true ||
                    !legacyAfter.Strings.ContainsKey("EnablePhonologicalAbbreviations") ||
                    legacyAfter.GetBool("EnablePhonologicalAbbreviations", false) != true ||
                    !legacyAfter.Strings.ContainsKey("EnableMixedPhonologicalAbbreviations") ||
                    legacyAfter.GetBool("EnableMixedPhonologicalAbbreviations", false) != true)
                    throw new Exception("EnsureSmartCantoneseDefaults failed to strip legacy keys or seed RomanizationScheme=NewYale / Space=false / FuzzyLazySounds=true / EnablePhonologicalAbbreviations=true / EnableMixedPhonologicalAbbreviations=true.");

                legacyAfter.SetString("RomanizationScheme", "Yale");
                legacyAfter.SetBool("UseSpaceAsFirstCandidateSelectionKey", true);
                legacyAfter.SetBool("FuzzyLazySounds", false);
                legacyAfter.SetBool("EnablePhonologicalAbbreviations", false);
                legacyAfter.SetBool("EnableMixedPhonologicalAbbreviations", false);
                PlistStore.SaveAtomic(legacyCantoPath, legacyAfter);
                ApplyUserPersonalization(legacyDir, "zh-HK", "Generic-simplex5-hk-cin", "", "Auto", "", out unusedLegacy);
                PlistDocument legacyPreserved = PlistStore.Load(legacyCantoPath);
                if (legacyPreserved.GetString("RomanizationScheme", "") != "Yale" ||
                    legacyPreserved.GetBool("UseSpaceAsFirstCandidateSelectionKey", false) != true ||
                    legacyPreserved.GetBool("FuzzyLazySounds", true) != false ||
                    legacyPreserved.GetBool("EnablePhonologicalAbbreviations", true) != false ||
                    legacyPreserved.GetBool("EnableMixedPhonologicalAbbreviations", true) != false ||
                    legacyPreserved.Strings.ContainsKey("EnableInitialAbbreviations"))
                    throw new Exception("EnsureSmartCantoneseDefaults overwrote explicit user-saved SmartCantonese preferences.");

                // Native Apple XML plist <false/> / <true/> booleans must also survive upgrade untouched.
                File.WriteAllText(
                    legacyCantoPath,
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>" +
                    "<key>RomanizationScheme</key><string>Yale</string>" +
                    "<key>UseSpaceAsFirstCandidateSelectionKey</key><true/>" +
                    "<key>FuzzyLazySounds</key><false/>" +
                    "<key>EnablePhonologicalAbbreviations</key><false></false>" +
                    "<key>EnableMixedPhonologicalAbbreviations</key><true></true>" +
                    "</dict></plist>\n",
                    new UTF8Encoding(false));
                ApplyUserPersonalization(legacyDir, "zh-HK", "Generic-simplex5-hk-cin", "", "Auto", "", out unusedLegacy);
                PlistDocument nativeBoolPreserved = PlistStore.Load(legacyCantoPath);
                if (nativeBoolPreserved.GetString("RomanizationScheme", "") != "Yale" ||
                    nativeBoolPreserved.GetBool("UseSpaceAsFirstCandidateSelectionKey", false) != true ||
                    nativeBoolPreserved.GetBool("FuzzyLazySounds", true) != false ||
                    nativeBoolPreserved.GetBool("EnablePhonologicalAbbreviations", true) != false ||
                    nativeBoolPreserved.GetBool("EnableMixedPhonologicalAbbreviations", false) != true)
                    throw new Exception("EnsureSmartCantoneseDefaults overwrote native XML <true/> / <false/> SmartCantonese values.");

                // 4. Verify RelaxHK, Quick 3 & Cangjie 3 primary-IM personalization
                string rhkDir = Path.Combine(isolatedDir, "user_relaxhk");
                string unusedRhk;
                ApplyUserPersonalization(rhkDir, "zh-HK", "Generic-Relaxhk-cin", "", "Auto", "", out unusedRhk);
                if (PlistStore.Load(PlistStore.PathForModule(rhkDir)).GetString("PrimaryInputMethod") != "Generic-Relaxhk-cin")
                    throw new Exception("RelaxHK personalization did not set PrimaryInputMethod=Generic-Relaxhk-cin.");
                string nyAppData = Path.Combine(isolatedDir, "user_newyale_appdata");
                string nyDir = Path.Combine(nyAppData, "KeyKey");
                Directory.CreateDirectory(nyDir);
                PlistDocument nyUpgSeed = new PlistDocument();
                nyUpgSeed.SetString("PrimaryInputMethod", "Generic-NewYale-cin");
                PlistStore.SaveAtomic(PlistStore.PathForModule(nyDir), nyUpgSeed);
                using (var nyUpgWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", nyAppData, null, 1.0f))
                {
                    string selIm, selScheme, selTheme;
                    nyUpgWiz.GetResolvedPersonalizationForTest(out selIm, out selScheme, out selTheme);
                    if (selIm != "Generic-NewYale-cin")
                        throw new Exception("Upgrade SetupWizardForm did not preserve Generic-NewYale-cin: " + selIm);
                }
                string unusedNy;
                ApplyUserPersonalization(nyDir, "zh-HK", "Generic-NewYale-cin", "", "Auto", "", out unusedNy);
                PlistDocument nySaved = PlistStore.Load(PlistStore.PathForModule(nyDir));
                if (nySaved.GetString("PrimaryInputMethod") != "Generic-NewYale-cin" ||
                    nySaved.GetArray("ModulesSuppressedFromUI").Contains("Generic-NewYale-cin"))
                    throw new Exception("NewYale personalization did not preserve PrimaryInputMethod=Generic-NewYale-cin without suppressing it.");
                string q3Dir = Path.Combine(isolatedDir, "user_quick3");
                string unusedQ3;
                ApplyUserPersonalization(q3Dir, "zh-HK", "Generic-simplex-cin", "", "Auto", "", out unusedQ3);
                if (PlistStore.Load(PlistStore.PathForModule(q3Dir)).GetString("PrimaryInputMethod") != "Generic-simplex-cin")
                    throw new Exception("Quick 3 personalization did not set PrimaryInputMethod=Generic-simplex-cin.");

                string cj3Dir = Path.Combine(isolatedDir, "user_cj3");
                string unusedCj3;
                ApplyUserPersonalization(cj3Dir, "zh-HK", "Generic-cj-cin", "", "Auto", "", out unusedCj3);
                if (PlistStore.Load(PlistStore.PathForModule(cj3Dir)).GetString("PrimaryInputMethod") != "Generic-cj-cin")
                    throw new Exception("Cangjie 3 personalization did not set PrimaryInputMethod=Generic-cj-cin.");

                // 5. Verify Wave 1 C-M1 / C-M2 Admin-only staging ACL, caller read/delete error ACL, and stageId validation
                if (!IsValidStageId("0123456789abcdefABCDEF0123456789"))
                    throw new Exception("IsValidStageId rejected valid 32-hex GUID.");
                foreach (string badId in new[] { "", "short", "..\\evil", "C:\\Windows\\win.ini", "0123456789abcdef0123456789abcdeg" })
                {
                    if (IsValidStageId(badId))
                        throw new Exception("IsValidStageId accepted unsafe stageId: " + badId);
                    if (!string.IsNullOrEmpty(GetSetupErrorDirectory(badId)))
                        throw new Exception("GetSetupErrorDirectory returned non-empty path for unsafe stageId: " + badId);
                }

                DirectorySecurity adminSec = BuildAdminOnlyDirectorySecurity();
                if (!adminSec.AreAccessRulesProtected)
                    throw new Exception("BuildAdminOnlyDirectorySecurity must protect ACL against inheritance.");
                var adminsSid = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                var systemSid = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
                AuthorizationRuleCollection adminRules = adminSec.GetAccessRules(true, false, typeof(SecurityIdentifier));
                if (adminRules.Count != 2)
                    throw new Exception("BuildAdminOnlyDirectorySecurity expected exactly 2 rules (Admins + SYSTEM), got " + adminRules.Count);
                foreach (FileSystemAccessRule rule in adminRules)
                {
                    bool allowedSid = rule.IdentityReference.Equals(adminsSid) || rule.IdentityReference.Equals(systemSid);
                    if (!allowedSid || rule.AccessControlType != AccessControlType.Allow)
                        throw new Exception("Unexpected ACL rule in BuildAdminOnlyDirectorySecurity: " + rule.IdentityReference);
                }

                string sampleCallerSid = "S-1-5-21-3623811015-3361044348-30300820-1013";
                DirectorySecurity errSec = BuildAdminWriteCallerReadDirectorySecurity(sampleCallerSid);
                if (!errSec.AreAccessRulesProtected)
                    throw new Exception("BuildAdminWriteCallerReadDirectorySecurity must protect ACL against inheritance.");
                var callerSidObj = new SecurityIdentifier(sampleCallerSid);
                bool sawCallerRule = false;
                FileSystemRights forbiddenCallerWrites =
                    FileSystemRights.WriteData | FileSystemRights.CreateFiles |
                    FileSystemRights.AppendData | FileSystemRights.CreateDirectories |
                    FileSystemRights.WriteAttributes | FileSystemRights.WriteExtendedAttributes |
                    FileSystemRights.ChangePermissions | FileSystemRights.TakeOwnership;
                foreach (FileSystemAccessRule rule in errSec.GetAccessRules(true, false, typeof(SecurityIdentifier)))
                {
                    if (rule.IdentityReference.Equals(callerSidObj))
                    {
                        sawCallerRule = true;
                        if ((rule.FileSystemRights & forbiddenCallerWrites) != 0)
                            throw new Exception("Caller error-dir ACL must not grant any write/create rights: " + rule.FileSystemRights);
                        if ((rule.FileSystemRights & FileSystemRights.Read) == 0 ||
                            (rule.FileSystemRights & FileSystemRights.Delete) == 0)
                            throw new Exception("Caller error-dir ACL must grant Read and Delete: " + rule.FileSystemRights);
                    }
                    else if (!rule.IdentityReference.Equals(adminsSid) && !rule.IdentityReference.Equals(systemSid))
                    {
                        throw new Exception("Unexpected SID in BuildAdminWriteCallerReadDirectorySecurity: " + rule.IdentityReference);
                    }
                }
                if (!sawCallerRule)
                    throw new Exception("BuildAdminWriteCallerReadDirectorySecurity omitted caller Read/Delete rule.");

                FileSecurity errFileSec = BuildAdminWriteCallerReadFileSecurity(sampleCallerSid);
                if (!errFileSec.AreAccessRulesProtected)
                    throw new Exception("BuildAdminWriteCallerReadFileSecurity must protect ACL against inheritance.");
                bool sawCallerFileRule = false;
                foreach (FileSystemAccessRule rule in errFileSec.GetAccessRules(true, false, typeof(SecurityIdentifier)))
                {
                    if (rule.IdentityReference.Equals(callerSidObj))
                    {
                        sawCallerFileRule = true;
                        if ((rule.FileSystemRights & forbiddenCallerWrites) != 0)
                            throw new Exception("Caller error.txt ACL must not grant any write/create rights: " + rule.FileSystemRights);
                        if ((rule.FileSystemRights & FileSystemRights.Read) == 0 ||
                            (rule.FileSystemRights & FileSystemRights.Delete) == 0)
                            throw new Exception("Caller error.txt ACL must grant Read and Delete: " + rule.FileSystemRights);
                    }
                }
                if (!sawCallerFileRule)
                    throw new Exception("BuildAdminWriteCallerReadFileSecurity omitted caller Read/Delete rule.");

                // Verify atomic CreateNewDirectoryWithSecurity rejects pre-existing directories (Win32 ERROR_ALREADY_EXISTS)
                string atomicTestDir = Path.Combine(isolatedDir, "atomic_dir_check");
                var currentUserSid = WindowsIdentity.GetCurrent().User;
                var testSec = new DirectorySecurity();
                testSec.SetAccessRuleProtection(true, false);
                testSec.AddAccessRule(new FileSystemAccessRule(
                    currentUserSid,
                    FileSystemRights.FullControl,
                    InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                    PropagationFlags.None,
                    AccessControlType.Allow));
                CreateNewDirectoryWithSecurity(atomicTestDir, testSec);
                bool rejectedExisting = false;
                try
                {
                    CreateNewDirectoryWithSecurity(atomicTestDir, testSec);
                }
                catch (IOException)
                {
                    rejectedExisting = true;
                }
                if (!rejectedExisting)
                    throw new Exception("CreateNewDirectoryWithSecurity silently succeeded on an already-existing directory (TOCTOU regression).");

                // 6. Verify Wave 2B C-M3: DetectInitialLanguage honors saved UiLanguage and returns "en" on non-Chinese locales,
                //    and SetupWizardForm pre-populates & preserves existing user preferences (SidneyLau, Dark, custom .cin) on upgrade.
                if (SetupWizardForm.DetectInitialLanguageForCulture(Path.Combine(isolatedDir, "no_existing_prefs"), "en-US") != "en" ||
                    SetupWizardForm.DetectInitialLanguageForCulture(Path.Combine(isolatedDir, "no_existing_prefs"), "ja-JP") != "en" ||
                    SetupWizardForm.DetectInitialLanguageForCulture(Path.Combine(isolatedDir, "no_existing_prefs"), "zh-HK") != "zh-HK" ||
                    SetupWizardForm.DetectInitialLanguageForCulture(Path.Combine(isolatedDir, "no_existing_prefs"), "zh-CN") != "zh-CN")
                {
                    throw new Exception("DetectInitialLanguageForCulture failed non-Chinese -> 'en' or Chinese locale mapping.");
                }
                string upgAppData = Path.Combine(isolatedDir, "upgrade_appdata");
                string upgKeyKey = Path.Combine(upgAppData, "KeyKey");
                Directory.CreateDirectory(upgKeyKey);
                var upgGen = new PlistDocument();
                upgGen.SetString("UiLanguage", "en");
                upgGen.SetString("PrimaryInputMethod", "SmartCantonese");
                upgGen.SetString("Win11ThemeMode", "Dark");
                PlistStore.SaveAtomic(PlistStore.PathForModule(upgKeyKey), upgGen);
                var upgCanto = new PlistDocument();
                upgCanto.SetString("RomanizationScheme", "SidneyLau");
                PlistStore.SaveAtomic(PlistStore.PathForModule(upgKeyKey, "SmartCantonese"), upgCanto);
                if (SetupWizardForm.DetectInitialLanguageForCulture(upgAppData, "zh-HK") != "en")
                    throw new Exception("DetectInitialLanguageForCulture did not honor saved UiLanguage='en' over zh-HK OS culture.");
                using (var upgWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", upgAppData, null, 1.0f))
                {
                    string selIm, selScheme, selTheme;
                    upgWiz.GetResolvedPersonalizationForTest(out selIm, out selScheme, out selTheme);
                    if (selIm != "SmartCantonese" || selScheme != "SidneyLau" || selTheme != "Dark")
                        throw new Exception("Upgrade SetupWizardForm did not preserve SidneyLau/Dark preferences: im=" + selIm + ", scheme=" + selScheme + ", theme=" + selTheme);
                }

                string upgCinAppData = Path.Combine(isolatedDir, "upgrade_cin_appdata");
                string upgCinKeyKey = Path.Combine(upgCinAppData, "KeyKey");
                Directory.CreateDirectory(upgCinKeyKey);
                var upgCinGen = new PlistDocument();
                upgCinGen.SetString("PrimaryInputMethod", "Generic-MyCustom-cin");
                upgCinGen.SetString("Win11ThemeMode", "Classic");
                PlistStore.SaveAtomic(PlistStore.PathForModule(upgCinKeyKey), upgCinGen);
                using (var upgCinWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", upgCinAppData, "zh-HK", 1.0f))
                {
                    string selIm, selScheme, selTheme;
                    upgCinWiz.GetResolvedPersonalizationForTest(out selIm, out selScheme, out selTheme);
                    if (selIm != "Generic-MyCustom-cin" || selTheme != "Classic")
                        throw new Exception("Upgrade SetupWizardForm clobbered custom .cin PrimaryInputMethod or Classic theme: im=" + selIm + ", theme=" + selTheme);
                }

                // Verify SmartCantonese.plist EduHK scheme is preserved even when PrimaryInputMethod is absent
                string upgSchemeOnlyAppData = Path.Combine(isolatedDir, "upgrade_scheme_only_appdata");
                string upgSchemeOnlyKeyKey = Path.Combine(upgSchemeOnlyAppData, "KeyKey");
                Directory.CreateDirectory(upgSchemeOnlyKeyKey);
                var upgEduCanto = new PlistDocument();
                upgEduCanto.SetString("RomanizationScheme", "EduHK");
                PlistStore.SaveAtomic(PlistStore.PathForModule(upgSchemeOnlyKeyKey, "SmartCantonese"), upgEduCanto);
                using (var upgEduWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", upgSchemeOnlyAppData, "zh-HK", 1.0f))
                {
                    string selIm, selScheme, selTheme;
                    upgEduWiz.GetResolvedPersonalizationForTest(out selIm, out selScheme, out selTheme);
                    if (selIm != "SmartCantonese" || selScheme != "EduHK")
                        throw new Exception("Upgrade SetupWizardForm clobbered EduHK when PrimaryInputMethod was absent: im=" + selIm + ", scheme=" + selScheme);
                }

                // Verify fresh SetupWizardForm defaults to SmartCantonese + NewYale, orders Gen 3 ahead of Gen 5,
                // and keeps HanyuPinyin ahead of Jyutping (with Jyutping last).
                using (var freshWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", Path.Combine(isolatedDir, "fresh_wizard_appdata"), "zh-HK", 1.0f))
                {
                    string fIm, fScheme, fTheme;
                    freshWiz.GetResolvedPersonalizationForTest(out fIm, out fScheme, out fTheme);
                    if (fIm != "SmartCantonese" || fScheme != "NewYale" || fTheme != "Auto")
                        throw new Exception("Fresh SetupWizardForm did not default to SmartCantonese/NewYale/Auto: im=" + fIm + ", scheme=" + fScheme + ", theme=" + fTheme);
                    if (!freshWiz.AreGen3RadiosAheadOfGen5ForTest())
                        throw new Exception("SetupWizardForm must order Quick 3 / Cangjie 3 ahead of Quick 5 / Cangjie 5.");
                    if (!freshWiz.IsHanyuPinyinAheadOfJyutpingForTest())
                        throw new Exception("SetupWizardForm must keep HanyuPinyin ahead of Jyutping (Jyutping last).");
                }

                // Verify upgrade preserves existing HanyuPinyin selection cleanly
                string upgPyAppData = Path.Combine(isolatedDir, "upgrade_pinyin_appdata");
                string upgPyKeyKey = Path.Combine(upgPyAppData, "KeyKey");
                Directory.CreateDirectory(upgPyKeyKey);
                var upgPyGen = new PlistDocument();
                upgPyGen.SetString("PrimaryInputMethod", "HanyuPinyin");
                PlistStore.SaveAtomic(PlistStore.PathForModule(upgPyKeyKey), upgPyGen);
                using (var upgPyWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", upgPyAppData, "zh-HK", 1.0f))
                {
                    string pIm, pScheme, pTheme;
                    upgPyWiz.GetResolvedPersonalizationForTest(out pIm, out pScheme, out pTheme);
                    if (pIm != "HanyuPinyin")
                        throw new Exception("Upgrade SetupWizardForm did not preserve HanyuPinyin PrimaryInputMethod: im=" + pIm);
                }

                // Verify upgrade preserves existing BlendedMixed selection cleanly
                string upgMixAppData = Path.Combine(isolatedDir, "upgrade_blended_appdata");
                string upgMixKeyKey = Path.Combine(upgMixAppData, "KeyKey");
                Directory.CreateDirectory(upgMixKeyKey);
                var upgMixGen = new PlistDocument();
                upgMixGen.SetString("PrimaryInputMethod", "BlendedMixed");
                PlistStore.SaveAtomic(PlistStore.PathForModule(upgMixKeyKey), upgMixGen);
                using (var upgMixWiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", upgMixAppData, "zh-HK", 1.0f))
                {
                    string mIm, mScheme, mTheme;
                    upgMixWiz.GetResolvedPersonalizationForTest(out mIm, out mScheme, out mTheme);
                    if (mIm != "BlendedMixed")
                        throw new Exception("Upgrade SetupWizardForm did not preserve BlendedMixed PrimaryInputMethod: im=" + mIm);
                }

                // 7. Verify SanitizeInstalledVersion and upgrade-mode 1-click Step 0 state
                if (SanitizeInstalledVersion("v1.0.2") != "1.0.2" ||
                    SanitizeInstalledVersion(" 1.0.3 ") != "1.0.3" ||
                    SanitizeInstalledVersion("1.0.2;evil") != "" ||
                    SanitizeInstalledVersion("..\\bad") != "")
                {
                    throw new Exception("SanitizeInstalledVersion failed safe version filtering assertions.");
                }
                using (var upgStep0Wiz = new SetupWizardForm(isolatedDir, "S-1-5-21-0", upgAppData, "zh-HK", 1.0f, true, "1.0.2"))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(upgStep0Wiz);
                        if (!upgStep0Wiz.IsUpgradeModeActiveForTest() || !upgStep0Wiz.IsCustomizeButtonVisibleForTest())
                        {
                            throw new Exception("SetupWizardForm in upgrade mode did not expose direct Step 0 Upgrade Now + Customize Settings CTA.");
                        }
                    }
                    finally
                    {
                        upgStep0Wiz.Hide();
                    }
                }

                // 8. Verify universal additive 0x0404 user-profile coexistence across 8 isolated hive scenarios
                //    (never wipes Windows 11 MS Quick or modded XP Quick E0200404; cleanly migrates v1.0.3 0C04).
                string hiveTestRoot = @"Software\KeyKeyWinSetupCoexistTest_" + Guid.NewGuid().ToString("N");
                try
                {
                    // 8a. zh-Hant-HK with built-in MS Quick + modded XP Quick (Preload E0200404)
                    using (RegistryKey h1 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseA_HkQuickAndXp"))
                    {
                        using (RegistryKey up = h1.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK"))
                            {
                                hk.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                hk.SetValue(TsfHotSwapInterop.MsQuickHkTipId, 1, RegistryValueKind.DWord);
                                hk.SetValue("0404:E0200404", 2, RegistryValueKind.DWord);
                            }
                        }
                        using (RegistryKey pl = h1.CreateSubKey(@"Keyboard Layout\Preload"))
                        {
                            pl.SetValue("1", "00000409", RegistryValueKind.String);
                            pl.SetValue("2", "E0200404", RegistryValueKind.String);
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h1, out hadLeg, out addedHk);
                        if (hadLeg || addedHk)
                            throw new Exception("CaseA expected hadLegacy0C04=false and addedZhHk=false.");
                        using (RegistryKey hk = h1.OpenSubKey(@"Control Panel\International\User Profile\zh-Hant-HK", false))
                        {
                            if (hk == null ||
                                Convert.ToInt32(hk.GetValue("TransientLangId", 0)) != 0x0404 ||
                                Convert.ToInt32(hk.GetValue(TsfHotSwapInterop.MsQuickHkTipId, 0)) != 1 ||
                                Convert.ToInt32(hk.GetValue("0404:E0200404", 0)) != 2 ||
                                Convert.ToInt32(hk.GetValue(TsfHotSwapInterop.TipId, 0)) != 3)
                            {
                                throw new Exception("CaseA did not preserve MS Quick (=1) + XP Quick (=2) alongside appended 0404 KeyKey (=3).");
                            }
                        }
                        using (RegistryKey pl = h1.OpenSubKey(@"Keyboard Layout\Preload", false))
                        {
                            if (pl == null || !string.Equals(pl.GetValue("2", "") as string, "E0200404", StringComparison.OrdinalIgnoreCase))
                                throw new Exception("CaseA modified Keyboard Layout\\Preload E0200404.");
                        }
                        using (RegistryKey st = h1.OpenSubKey(@"Software\KeyKeyWin", false))
                        {
                            if (st == null || Convert.ToInt32(st.GetValue("AddedZhHkLanguageEntry", -1)) != 0)
                                throw new Exception("CaseA expected AddedZhHkLanguageEntry=0.");
                        }
                    }

                    // 8b. v1.0.3 upgrade migration: legacy 0C04:KeyKey + missing TransientLangId -> migrated to 0404 + TransientLangId=0x0404
                    using (RegistryKey h2 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseB_Legacy0C04Upgrade"))
                    {
                        using (RegistryKey up = h2.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                            up.SetValue("InputMethodOverride", TsfHotSwapInterop.LegacyTipIdHk, RegistryValueKind.String);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK"))
                            {
                                hk.SetValue(TsfHotSwapInterop.LegacyTipIdHk, 1, RegistryValueKind.DWord);
                            }
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h2, out hadLeg, out addedHk);
                        if (!hadLeg || addedHk)
                            throw new Exception("CaseB expected hadLegacy0C04=true and addedZhHk=false.");
                        using (RegistryKey up = h2.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            if (!string.Equals(up.GetValue("InputMethodOverride", "") as string, TsfHotSwapInterop.TipId, StringComparison.OrdinalIgnoreCase))
                                throw new Exception("CaseB failed to migrate InputMethodOverride from 0C04 to 0404.");
                            using (RegistryKey hk = up.OpenSubKey("zh-Hant-HK", false))
                            {
                                if (hk == null ||
                                    hk.GetValue(TsfHotSwapInterop.LegacyTipIdHk, null) != null ||
                                    hk.GetValue(TsfHotSwapInterop.TipId, null) == null ||
                                    Convert.ToInt32(hk.GetValue("TransientLangId", 0)) != 0x0404)
                                {
                                    throw new Exception("CaseB failed to clean 0C04, restore TransientLangId=0x0404, or add 0404 KeyKey.");
                                }
                            }
                        }
                    }

                    // 8c. zh-TW user: attaches 0404 KeyKey under zh-TW without creating zh-Hant-HK and keeps MS Bopomofo
                    using (RegistryKey h3 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseC_ZhTwPreserved"))
                    {
                        using (RegistryKey up = h3.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW" }, RegistryValueKind.MultiString);
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 1, RegistryValueKind.DWord);
                            }
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h3, out hadLeg, out addedHk);
                        if (hadLeg || addedHk)
                            throw new Exception("CaseC expected hadLegacy0C04=false and addedZhHk=false.");
                        using (RegistryKey up = h3.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            if (up.OpenSubKey("zh-Hant-HK", false) != null)
                                throw new Exception("CaseC unexpectedly created zh-Hant-HK on a zh-Hant-TW profile.");
                            using (RegistryKey tw = up.OpenSubKey("zh-Hant-TW", false))
                            {
                                if (tw == null ||
                                    tw.GetValue(TsfHotSwapInterop.MsBopomofoTwTipId, null) == null ||
                                    tw.GetValue(TsfHotSwapInterop.TipId, null) == null)
                                {
                                    throw new Exception("CaseC failed to preserve MS Bopomofo alongside 0404 KeyKey under zh-Hant-TW.");
                                }
                            }
                        }
                    }

                    // 8d. Pure en-US PC: seeds zh-Hant-HK with TransientLangId=0x0404 + AddedZhHkLanguageEntry=1 (zero zh-TW)
                    using (RegistryKey h4 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseD_EnUsOnly"))
                    {
                        using (RegistryKey up = h4.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US" }, RegistryValueKind.MultiString);
                            using (RegistryKey en = up.CreateSubKey("en-US"))
                            {
                                en.SetValue("0409:00000409", 1, RegistryValueKind.DWord);
                            }
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h4, out hadLeg, out addedHk);
                        if (hadLeg || !addedHk)
                            throw new Exception("CaseD expected hadLegacy0C04=false and addedZhHk=true.");
                        using (RegistryKey up = h4.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            if (langs == null || langs.Length != 2 || langs[0] != "en-US" || langs[1] != "zh-Hant-HK")
                                throw new Exception("CaseD expected Languages=['en-US','zh-Hant-HK'].");
                            if (up.OpenSubKey("zh-TW", false) != null || up.OpenSubKey("zh-Hant-TW", false) != null)
                                throw new Exception("CaseD unexpectedly created a zh-TW duplicate.");
                            using (RegistryKey hk = up.OpenSubKey("zh-Hant-HK", false))
                            {
                                if (hk == null ||
                                    Convert.ToInt32(hk.GetValue("TransientLangId", 0)) != 0x0404 ||
                                    hk.GetValue(TsfHotSwapInterop.TipId, null) == null)
                                {
                                    throw new Exception("CaseD failed to seed zh-Hant-HK with TransientLangId=0x0404 and 0404 KeyKey.");
                                }
                            }
                        }
                        using (RegistryKey st = h4.OpenSubKey(@"Software\KeyKeyWin", false))
                        {
                            if (st == null || Convert.ToInt32(st.GetValue("AddedZhHkLanguageEntry", -1)) != 1)
                                throw new Exception("CaseD expected AddedZhHkLanguageEntry=1.");
                        }
                    }

                    // 8e. zh-Hant-TW user with an unlisted/orphaned empty zh-Hant-HK subkey:
                    //     must attach 0404 KeyKey (=2) to active zh-Hant-TW without hijacking Languages or touching orphaned zh-Hant-HK.
                    using (RegistryKey h5 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseE_OrphanedHkSubOnTwUser"))
                    {
                        using (RegistryKey up = h5.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW" }, RegistryValueKind.MultiString);
                            using (RegistryKey orphanHk = up.CreateSubKey("zh-Hant-HK")) { }
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 1, RegistryValueKind.DWord);
                            }
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h5, out hadLeg, out addedHk);
                        if (hadLeg || addedHk)
                            throw new Exception("CaseE expected hadLegacy0C04=false and addedZhHk=false.");
                        using (RegistryKey up = h5.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            if (langs == null || langs.Length != 2 || langs[0] != "en-US" || langs[1] != "zh-Hant-TW")
                                throw new Exception("CaseE unexpectedly altered Languages on zh-Hant-TW user with orphaned zh-Hant-HK subkey.");
                            using (RegistryKey orphanHk = up.OpenSubKey("zh-Hant-HK", false))
                            {
                                if (orphanHk != null && orphanHk.GetValue(TsfHotSwapInterop.TipId, null) != null)
                                    throw new Exception("CaseE erroneously wrote KeyKey into orphaned unlisted zh-Hant-HK subkey.");
                            }
                            using (RegistryKey tw = up.OpenSubKey("zh-Hant-TW", false))
                            {
                                if (tw == null ||
                                    Convert.ToInt32(tw.GetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 0)) != 1 ||
                                    Convert.ToInt32(tw.GetValue(TsfHotSwapInterop.TipId, 0)) != 2)
                                {
                                    throw new Exception("CaseE did not append KeyKey (=2) under active zh-Hant-TW alongside MS Bopomofo (=1).");
                                }
                            }
                        }
                    }

                    // 8f. v1.0.3 upgrade where ILOT_UNINSTALL stripped zh-Hant-HK from Languages while leaving an empty subkey:
                    //     must restore zh-Hant-HK back into Languages with TransientLangId=0x0404 and TipId=1.
                    using (RegistryKey h6 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseF_StrippedLanguagesHkRestore"))
                    {
                        using (RegistryKey up = h6.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US" }, RegistryValueKind.MultiString);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK")) { }
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h6, out hadLeg, out addedHk, "zh-Hant-HK");
                        if (addedHk)
                            throw new Exception("CaseF expected addedZhHk=false when restoring preferred zh-Hant-HK.");
                        using (RegistryKey up = h6.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            if (langs == null || langs.Length != 2 || langs[0] != "en-US" || langs[1] != "zh-Hant-HK")
                                throw new Exception("CaseF failed to restore zh-Hant-HK into Languages REG_MULTI_SZ.");
                            using (RegistryKey hk = up.OpenSubKey("zh-Hant-HK", false))
                            {
                                if (hk == null ||
                                    Convert.ToInt32(hk.GetValue("TransientLangId", 0)) != 0x0404 ||
                                    Convert.ToInt32(hk.GetValue(TsfHotSwapInterop.TipId, 0)) != 1)
                                {
                                    throw new Exception("CaseF failed to restore TransientLangId=0x0404 and TipId=1 on zh-Hant-HK.");
                                }
                            }
                        }
                    }

                    // 8g. Sole-zh-Hant-TW upgrade where ILOT_UNINSTALL stripped zh-Hant-TW from Languages:
                    //     must restore zh-Hant-TW into Languages without migrating user to zh-Hant-HK.
                    using (RegistryKey h7 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseG_SoleZhTwUpgradeRestore"))
                    {
                        using (RegistryKey up = h7.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US" }, RegistryValueKind.MultiString);
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h7, out hadLeg, out addedHk, "zh-Hant-TW");
                        if (addedHk)
                            throw new Exception("CaseG expected addedZhHk=false when restoring sole zh-Hant-TW.");
                        using (RegistryKey up = h7.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            if (langs == null || langs.Length != 2 || langs[0] != "en-US" || langs[1] != "zh-Hant-TW")
                                throw new Exception("CaseG failed to restore zh-Hant-TW into Languages without creating zh-Hant-HK.");
                            if (up.OpenSubKey("zh-Hant-HK", false) != null)
                                throw new Exception("CaseG unexpectedly created zh-Hant-HK during sole-zh-Hant-TW restore.");
                            using (RegistryKey tw = up.OpenSubKey("zh-Hant-TW", false))
                            {
                                if (tw == null || Convert.ToInt32(tw.GetValue(TsfHotSwapInterop.TipId, 0)) != 1)
                                    throw new Exception("CaseG failed to re-add 0404 KeyKey under restored zh-Hant-TW.");
                            }
                        }
                    }
                    // 8h. Dual HK+TW upgrade where ILOT_UNINSTALL stripped zh-Hant-HK while zh-Hant-TW remained:
                    //     must restore saved zh-Hant-HK into Languages rather than dropping HK and moving to zh-Hant-TW.
                    using (RegistryKey h8 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseH_DualHkTwUpgradeRestoresHk"))
                    {
                        using (RegistryKey up = h8.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW" }, RegistryValueKind.MultiString);
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 1, RegistryValueKind.DWord);
                            }
                        }
                        bool hadLeg, addedHk;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h8, out hadLeg, out addedHk, "zh-Hant-HK");
                        if (addedHk)
                            throw new Exception("CaseH expected addedZhHk=false when restoring saved zh-Hant-HK alongside zh-Hant-TW.");
                        using (RegistryKey up = h8.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            bool hasHk = false, hasTw = false;
                            if (langs != null)
                            {
                                foreach (string l in langs)
                                {
                                    if (string.Equals(l, "zh-Hant-HK", StringComparison.OrdinalIgnoreCase)) hasHk = true;
                                    if (string.Equals(l, "zh-Hant-TW", StringComparison.OrdinalIgnoreCase)) hasTw = true;
                                }
                            }
                            if (!hasHk || !hasTw)
                                throw new Exception("CaseH failed to restore zh-Hant-HK while preserving zh-Hant-TW in Languages.");
                            using (RegistryKey hk = up.OpenSubKey("zh-Hant-HK", false))
                            {
                                if (hk == null ||
                                    Convert.ToInt32(hk.GetValue("TransientLangId", 0)) != 0x0404 ||
                                    Convert.ToInt32(hk.GetValue(TsfHotSwapInterop.TipId, 0)) != 1)
                                {
                                    throw new Exception("CaseH failed to restore TransientLangId=0x0404 and 0404 KeyKey under zh-Hant-HK.");
                                }
                            }
                            using (RegistryKey tw = up.OpenSubKey("zh-Hant-TW", false))
                            {
                                if (tw == null || Convert.ToInt32(tw.GetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 0)) != 1)
                                    throw new Exception("CaseH unexpectedly altered zh-Hant-TW MS Bopomofo.");
                            }
                        }
                    }

                    // 8i. Phantom zh-Hant-TW synthesized by input.dll (no CachedLanguageName, KeyKey-only) alongside zh-Hant-HK -> pruned cleanly
                    using (RegistryKey h9 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseI_PrunePhantomZhTw"))
                    {
                        using (RegistryKey up = h9.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK"))
                            {
                                hk.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                hk.SetValue("CachedLanguageName", "@Winlangdb.dll,-1566", RegistryValueKind.String);
                                hk.SetValue(TsfHotSwapInterop.TipId, 1, RegistryValueKind.DWord);
                            }
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.TipId, 1, RegistryValueKind.DWord);
                            }
                        }
                        bool pruned = TsfHotSwapInterop.PruneSynthesizedDuplicateTwProfile(h9, true);
                        if (!pruned)
                            throw new Exception("CaseI failed to prune phantom nameless KeyKey-only zh-Hant-TW alongside zh-Hant-HK.");
                        using (RegistryKey up = h9.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            if (langs == null || langs.Length != 2 ||
                                !string.Equals(langs[0], "en-US", StringComparison.OrdinalIgnoreCase) ||
                                !string.Equals(langs[1], "zh-Hant-HK", StringComparison.OrdinalIgnoreCase))
                                throw new Exception("CaseI did not leave clean Languages={en-US, zh-Hant-HK}.");
                            using (RegistryKey tw = up.OpenSubKey("zh-Hant-TW", false))
                            {
                                if (tw != null)
                                    throw new Exception("CaseI failed to delete phantom zh-Hant-TW subkey.");
                            }
                        }
                    }

                    // 8j. Genuine zh-Hant-TW (with MS Bopomofo OR standalone without zh-Hant-HK) -> strictly preserved
                    using (RegistryKey h10 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseJ_PreserveGenuineZhTw"))
                    {
                        using (RegistryKey up = h10.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK"))
                            {
                                hk.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                hk.SetValue(TsfHotSwapInterop.TipId, 1, RegistryValueKind.DWord);
                            }
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 1, RegistryValueKind.DWord);
                                tw.SetValue(TsfHotSwapInterop.TipId, 2, RegistryValueKind.DWord);
                            }
                        }
                        if (TsfHotSwapInterop.PruneSynthesizedDuplicateTwProfile(h10, false))
                            throw new Exception("CaseJ unexpectedly pruned genuine zh-Hant-TW containing MS Bopomofo.");
                        using (RegistryKey tw = h10.OpenSubKey(@"Control Panel\International\User Profile\zh-Hant-TW", false))
                        {
                            if (tw == null || Convert.ToInt32(tw.GetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 0)) != 1)
                                throw new Exception("CaseJ damaged genuine zh-Hant-TW subkey.");
                        }
                    }
                    using (RegistryKey h11 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseK_StandaloneZhTw"))
                    {
                        using (RegistryKey up = h11.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW" }, RegistryValueKind.MultiString);
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.TipId, 1, RegistryValueKind.DWord);
                            }
                        }
                        if (TsfHotSwapInterop.PruneSynthesizedDuplicateTwProfile(h11, false))
                            throw new Exception("CaseK unexpectedly pruned standalone zh-Hant-TW user.");
                    }

                    // 8l. Mirrored TW profile holding sibling MS Bopomofo preserves primary TW subkey and Languages untouched
                    using (RegistryKey h12 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseL_MirrorSiblingTipPreserved"))
                    {
                        using (RegistryKey up = h12.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-TW", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK"))
                            {
                                hk.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                hk.SetValue(TsfHotSwapInterop.TipId, 1, RegistryValueKind.DWord);
                            }
                            using (RegistryKey tw = up.CreateSubKey("zh-Hant-TW"))
                            {
                                tw.SetValue(TsfHotSwapInterop.TipId, 1, RegistryValueKind.DWord);
                            }
                        }
                        using (RegistryKey mir = h12.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\zh-Hant-TW"))
                        {
                            mir.SetValue(TsfHotSwapInterop.MsBopomofoTwTipId, 1, RegistryValueKind.DWord);
                        }
                        if (TsfHotSwapInterop.PruneSynthesizedDuplicateTwProfile(h12, false))
                            throw new Exception("CaseL unexpectedly pruned zh-Hant-TW when mirrored profile held MS Bopomofo.");
                        using (RegistryKey up = h12.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            string[] langs = up.GetValue("Languages", null) as string[];
                            using (RegistryKey tw = up.OpenSubKey("zh-Hant-TW", false))
                            {
                                if (tw == null || langs == null || langs.Length != 3)
                                    throw new Exception("CaseL damaged primary zh-Hant-TW or Languages when mirror held MS Bopomofo.");
                            }
                        }
                    }

                    // 8m. One-pass cleanup of leftover experimental {B87C6A12-3D49-4F52-*} keys heals User Profile,
                    //     InputMethodOverride, CTF\TIP, and SortOrder\AssemblyItem onto canonical fixed CLSID while
                    //     preserving MS Quick (=1), modded XP Quick (=3), and inheriting slot=2.
                    const string expClsid = "{B87C6A12-3D49-4F52-9D65-0C3AC0B2849F}";
                    const string expTipId = "0404:" + expClsid + TsfHotSwapInterop.TipProfileGuidStr;
                    using (RegistryKey h13 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseM_CleanExperimentalRotatedClsid"))
                    {
                        using (RegistryKey expCtf = h13.CreateSubKey(@"Software\Microsoft\CTF\TIP\" + expClsid)) { }
                        using (RegistryKey sort0 = h13.CreateSubKey(@"Software\Microsoft\CTF\SortOrder\AssemblyItem\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}\00000000"))
                        {
                            sort0.SetValue("CLSID", TsfHotSwapInterop.TipClsidStr, RegistryValueKind.String);
                        }
                        using (RegistryKey sort1 = h13.CreateSubKey(@"Software\Microsoft\CTF\SortOrder\AssemblyItem\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}\00000001"))
                        {
                            sort1.SetValue("CLSID", expClsid, RegistryValueKind.String);
                        }
                        using (RegistryKey up = h13.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("Languages", new[] { "en-US", "zh-Hant-HK" }, RegistryValueKind.MultiString);
                            up.SetValue("InputMethodOverride", expTipId, RegistryValueKind.String);
                            using (RegistryKey hk = up.CreateSubKey("zh-Hant-HK"))
                            {
                                hk.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                                hk.SetValue(TsfHotSwapInterop.MsQuickHkTipId, 1, RegistryValueKind.DWord);
                                hk.SetValue(expTipId, 2, RegistryValueKind.DWord);
                                hk.SetValue("0404:E0200404", 3, RegistryValueKind.DWord);
                            }
                        }
                        bool hadLegM, addedHkM;
                        TsfHotSwapInterop.PrepareUserProfileHiveForAdditive0404(h13, out hadLegM, out addedHkM, null);
                        if (hadLegM || addedHkM)
                            throw new Exception("CaseM expected hadLegacy0C04=false and addedZhHk=false.");
                        if (h13.OpenSubKey(@"Software\Microsoft\CTF\TIP\" + expClsid, false) != null)
                            throw new Exception("CaseM failed to clean leftover experimental Software\\Microsoft\\CTF\\TIP\\<expClsid>.");
                        if (h13.OpenSubKey(@"Software\Microsoft\CTF\SortOrder\AssemblyItem\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}\00000001", false) != null)
                            throw new Exception("CaseM failed to remove stale experimental SortOrder\\AssemblyItem entry.");
                        if (h13.OpenSubKey(@"Software\Microsoft\CTF\SortOrder\AssemblyItem\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}\00000000", false) == null)
                            throw new Exception("CaseM unexpectedly deleted canonical SortOrder\\AssemblyItem entry.");
                        using (RegistryKey up = h13.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            if (!string.Equals(up.GetValue("InputMethodOverride", "") as string, TsfHotSwapInterop.TipId, StringComparison.OrdinalIgnoreCase))
                                throw new Exception("CaseM did not migrate experimental InputMethodOverride back to canonical TipId.");
                            using (RegistryKey hk = up.OpenSubKey("zh-Hant-HK", false))
                            {
                                if (hk == null ||
                                    hk.GetValue(expTipId, null) != null ||
                                    Convert.ToInt32(hk.GetValue(TsfHotSwapInterop.MsQuickHkTipId, 0)) != 1 ||
                                    Convert.ToInt32(hk.GetValue(TsfHotSwapInterop.TipId, 0)) != 2 ||
                                    Convert.ToInt32(hk.GetValue("0404:E0200404", 0)) != 3)
                                {
                                    throw new Exception("CaseM failed to heal experimental CLSID into canonical slot=2 while preserving MS Quick (=1) and XP Quick (=3).");
                                }
                            }
                        }
                    }

                    // 8n. Post-ILOT_UNINSTALL InputMethodOverride reconciliation (v1.0.35):
                    //     (A) no prior override + ILOT_UNINSTALL synthesized 0409:00000409 -> deleted;
                    //     (B) prior KeyKey override replaced by 0409:00000409 -> restored to canonical TipId;
                    //     (C) prior 0409:00000409 + interactive/active reactivation -> deleted;
                    //     (D) prior 0409:00000409 + quiet non-reactivating install -> preserved untouched.
                    using (RegistryKey h14 = Registry.CurrentUser.CreateSubKey(hiveTestRoot + @"\CaseN_ReconcilePostUninstallImo"))
                    {
                        using (RegistryKey up = h14.CreateSubKey(@"Control Panel\International\User Profile"))
                        {
                            up.SetValue("InputMethodOverride", "0409:00000409", RegistryValueKind.String);
                        }
                        TsfHotSwapInterop.ReconcilePostUninstallInputMethodOverride(h14, false, null, false);
                        using (RegistryKey up = h14.OpenSubKey(@"Control Panel\International\User Profile", true))
                        {
                            if (up.GetValue("InputMethodOverride", null) != null)
                                throw new Exception("CaseN-A failed to delete ILOT_UNINSTALL-synthesized 0409:00000409.");
                            up.SetValue("InputMethodOverride", "0409:00000409", RegistryValueKind.String);
                        }
                        TsfHotSwapInterop.ReconcilePostUninstallInputMethodOverride(h14, true, TsfHotSwapInterop.TipId, true);
                        using (RegistryKey up = h14.OpenSubKey(@"Control Panel\International\User Profile", true))
                        {
                            if (!string.Equals(up.GetValue("InputMethodOverride", "") as string, TsfHotSwapInterop.TipId, StringComparison.OrdinalIgnoreCase))
                                throw new Exception("CaseN-B failed to restore prior KeyKey InputMethodOverride.");
                            up.SetValue("InputMethodOverride", "0409:00000409", RegistryValueKind.String);
                        }
                        TsfHotSwapInterop.ReconcilePostUninstallInputMethodOverride(h14, true, "0409:00000409", true);
                        using (RegistryKey up = h14.OpenSubKey(@"Control Panel\International\User Profile", true))
                        {
                            if (up.GetValue("InputMethodOverride", null) != null)
                                throw new Exception("CaseN-C failed to clear 0409:00000409 when reactivating KeyKey.");
                            up.SetValue("InputMethodOverride", "0409:00000409", RegistryValueKind.String);
                        }
                        TsfHotSwapInterop.ReconcilePostUninstallInputMethodOverride(h14, true, "0409:00000409", false);
                        using (RegistryKey up = h14.OpenSubKey(@"Control Panel\International\User Profile", false))
                        {
                            if (!string.Equals(up.GetValue("InputMethodOverride", "") as string, "0409:00000409", StringComparison.OrdinalIgnoreCase))
                                throw new Exception("CaseN-D unexpectedly altered deliberate quiet-install 0409:00000409 override.");
                        }
                    }
                }
                finally
                {
                    try { Registry.CurrentUser.DeleteSubKeyTree(hiveTestRoot, false); } catch { }
                }

                // 9. Hermetic self-test for TsfHotSwapInterop.DismissAllKeyKeyPopupWindows:
                //    create 2 visible off-screen dummy KeyKeyWin.TSF.FloatingBar windows in this process
                //    and confirm both are hidden immediately without touching any other process.
                VerifyDismissAllKeyKeyPopupWindowsSelfTest();

                // 10. Hermetic self-test for native compiled installer SSOT helpers:
                //     IShellLinkW .lnk shortcut round-trip, CreateHardLinkOrCopy, and SID Roaming AppData lookup.
                string lnkTargetDir = Path.Combine(isolatedDir, "lnk_target");
                Directory.CreateDirectory(lnkTargetDir);
                string lnkTargetExe = Path.Combine(lnkTargetDir, "KeyKeyPreferences.exe");
                File.WriteAllText(lnkTargetExe, "dummy-target", new UTF8Encoding(false));
                string lnkPath = Path.Combine(isolatedDir, "shortcut_out", "KeyKey Preferences.lnk");
                string expectedDesc = "KeyKey Preferences and User Phrase Editor (Windows 11)";
                TsfHotSwapInterop.CreateShortcutLnk(lnkPath, lnkTargetExe, lnkTargetDir, lnkTargetExe, 0, expectedDesc);
                if (!File.Exists(lnkPath) || new FileInfo(lnkPath).Length <= 0)
                    throw new Exception("CreateShortcutLnk did not write a non-empty .lnk file.");
                string readWork, readDesc, readIcon;
                int readIconIdx;
                string readTarget = TsfHotSwapInterop.ReadShortcutTargetForTest(lnkPath, out readWork, out readDesc, out readIcon, out readIconIdx);
                if (!string.Equals(Path.GetFullPath(readTarget), Path.GetFullPath(lnkTargetExe), StringComparison.OrdinalIgnoreCase) ||
                    !string.Equals(Path.GetFullPath(readWork), Path.GetFullPath(lnkTargetDir), StringComparison.OrdinalIgnoreCase) ||
                    readDesc != expectedDesc ||
                    !string.Equals(Path.GetFullPath(readIcon), Path.GetFullPath(lnkTargetExe), StringComparison.OrdinalIgnoreCase) ||
                    readIconIdx != 0)
                {
                    throw new Exception(
                        "IShellLinkW shortcut round-trip mismatch: target='" + readTarget +
                        "', work='" + readWork + "', desc='" + readDesc + "', icon='" + readIcon + "," + readIconIdx + "'.");
                }

                string hlSrc = Path.Combine(isolatedDir, "hl_src.bin");
                string hlDst = Path.Combine(isolatedDir, "hl_dst_dir", "hl_dst.bin");
                File.WriteAllText(hlSrc, "keykey-hardlink-check", new UTF8Encoding(false));
                TsfHotSwapInterop.CreateHardLinkOrCopy(hlDst, hlSrc);
                if (!File.Exists(hlDst) || File.ReadAllText(hlDst, Encoding.UTF8) != "keykey-hardlink-check")
                    throw new Exception("CreateHardLinkOrCopy failed content parity verification.");

                string selfSid = WindowsIdentity.GetCurrent().User.Value;
                string resolvedAppData = TsfHotSwapInterop.ResolveRoamingAppDataForSid(selfSid);
                if (string.IsNullOrWhiteSpace(resolvedAppData) || !Directory.Exists(resolvedAppData))
                    throw new Exception("ResolveRoamingAppDataForSid failed to resolve current user's Roaming AppData: '" + resolvedAppData + "'");
                string sessionOwnerSid = TsfHotSwapInterop.TryResolveDesktopExplorerOwnerSid();
                if (Process.GetCurrentProcess().SessionId > 0)
                {
                    if (string.IsNullOrWhiteSpace(sessionOwnerSid))
                        throw new Exception("TryResolveDesktopExplorerOwnerSid returned empty in interactive desktop session.");
                    var parsedSessionSid = new SecurityIdentifier(sessionOwnerSid);
                    if (!string.Equals(parsedSessionSid.Value, sessionOwnerSid, StringComparison.OrdinalIgnoreCase))
                        throw new Exception("TryResolveDesktopExplorerOwnerSid returned malformed SID: " + sessionOwnerSid);
                }
                TargetUserContext selfCtx = TsfHotSwapInterop.ResolveTargetUserContext("", "");
                if (selfCtx == null || string.IsNullOrWhiteSpace(selfCtx.Sid) || string.IsNullOrWhiteSpace(selfCtx.AppData) || !Directory.Exists(selfCtx.AppData))
                    throw new Exception("ResolveTargetUserContext failed for current desktop user.");

                // 11. Verify TsfHotSwapInterop.ShouldReactivateTipAfterEnable across quiet vs interactive installs
                var snapInactive = new TipSessionSnapshot();
                snapInactive.ActiveLangId = 0;
                var snapActive = new TipSessionSnapshot();
                snapActive.ActiveLangId = 0x0404;
                if (TsfHotSwapInterop.ShouldReactivateTipAfterEnable(snapInactive, false) != false ||
                    TsfHotSwapInterop.ShouldReactivateTipAfterEnable(null, false) != false ||
                    TsfHotSwapInterop.ShouldReactivateTipAfterEnable(snapActive, false) != true ||
                    TsfHotSwapInterop.ShouldReactivateTipAfterEnable(snapInactive, true) != true ||
                    TsfHotSwapInterop.ShouldReactivateTipAfterEnable(null, true) != true)
                {
                    throw new Exception("ShouldReactivateTipAfterEnable failed quiet vs interactive activation policy checks.");
                }

                Directory.Delete(isolatedDir, true);
                Console.WriteLine("KeyKeyWin-Setup self-test PASSED (KKTG2026 .tar.gz PE EOF overlay & SHA-256 verified, zero ZipSfx EOCD, Tar-Slip/symlink guards, KeyKeyRunUiHostW export, zero scripts in payload, valid PE checksums & low section entropy, 3 locales x 6 DPI scales zero-clip fresh & upgrade layout, HK personalization, .cin pre-import, 13-scenario additive 0x0404 coexistence & cleanup, popup sweep, IShellLinkW/hardlink/WTS-SID/AppData SSOT).");
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("KeyKeyWin-Setup self-test FAILED: " + ex);
                return 1;
            }
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct SelfTestWndClassEx
        {
            public uint cbSize;
            public uint style;
            public IntPtr lpfnWndProc;
            public int cbClsExtra;
            public int cbWndExtra;
            public IntPtr hInstance;
            public IntPtr hIcon;
            public IntPtr hCursor;
            public IntPtr hbrBackground;
            public string lpszMenuName;
            public string lpszClassName;
            public IntPtr hIconSm;
        }

        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern ushort RegisterClassExW(ref SelfTestWndClassEx lpwcx);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool UnregisterClassW(string lpClassName, IntPtr hInstance);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr CreateWindowExW(
            uint dwExStyle,
            string lpClassName,
            string lpWindowName,
            uint dwStyle,
            int x, int y, int nWidth, int nHeight,
            IntPtr hWndParent,
            IntPtr hMenu,
            IntPtr hInstance,
            IntPtr lpParam);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern bool DestroyWindow(IntPtr hWnd);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern bool IsWindowVisible(IntPtr hWnd);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern IntPtr GetModuleHandleW(string lpModuleName);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, ExactSpelling = true)]
        private static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

        private static void VerifyDismissAllKeyKeyPopupWindowsSelfTest()
        {
            const string kTestClass = "KeyKeyWin.TSF.FloatingBar";
            IntPtr hInst = GetModuleHandleW(null);
            IntPtr hUser32 = GetModuleHandleW("user32.dll");
            IntPtr pDefWndProc = GetProcAddress(hUser32, "DefWindowProcW");
            if (pDefWndProc == IntPtr.Zero)
            {
                throw new Exception("Could not resolve DefWindowProcW for popup sweep self-test.");
            }

            var wc = new SelfTestWndClassEx
            {
                cbSize = (uint)Marshal.SizeOf(typeof(SelfTestWndClassEx)),
                lpfnWndProc = pDefWndProc,
                hInstance = hInst,
                lpszClassName = kTestClass
            };
            ushort atom = RegisterClassExW(ref wc);
            bool registeredHere = (atom != 0);
            if (!registeredHere && Marshal.GetLastWin32Error() != 1410) // ERROR_CLASS_ALREADY_EXISTS
            {
                throw new Exception("RegisterClassExW failed in popup sweep self-test (Win32 " + Marshal.GetLastWin32Error() + ").");
            }

            IntPtr h1 = IntPtr.Zero;
            IntPtr h2 = IntPtr.Zero;
            try
            {
                const uint wsEx = 0x00000080 | 0x08000000; // WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE
                const uint wsPopup = 0x80000000;
                h1 = CreateWindowExW(wsEx, kTestClass, "", wsPopup, -32000, -32000, 100, 34, IntPtr.Zero, IntPtr.Zero, hInst, IntPtr.Zero);
                h2 = CreateWindowExW(wsEx, kTestClass, "", wsPopup, -32000, -31940, 100, 34, IntPtr.Zero, IntPtr.Zero, hInst, IntPtr.Zero);
                if (h1 == IntPtr.Zero || h2 == IntPtr.Zero)
                {
                    throw new Exception("CreateWindowExW failed for dummy FloatingBar windows.");
                }
                ShowWindow(h1, 8); // SW_SHOWNA
                ShowWindow(h2, 8);
                Application.DoEvents();
                if (!IsWindowVisible(h1) || !IsWindowVisible(h2))
                {
                    throw new Exception("Dummy FloatingBar windows failed to become visible before sweep.");
                }

                int hidden = TsfHotSwapInterop.DismissAllKeyKeyPopupWindows(Process.GetCurrentProcess().Id);
                for (int i = 0; i < 20 && (IsWindowVisible(h1) || IsWindowVisible(h2)); ++i)
                {
                    Application.DoEvents();
                    Thread.Sleep(10);
                }
                if (hidden < 2 || IsWindowVisible(h1) || IsWindowVisible(h2))
                {
                    throw new Exception("DismissAllKeyKeyPopupWindows failed to hide dummy FloatingBar windows (hidden=" + hidden + ", vis1=" + IsWindowVisible(h1) + ", vis2=" + IsWindowVisible(h2) + ").");
                }
            }
            finally
            {
                if (h1 != IntPtr.Zero) DestroyWindow(h1);
                if (h2 != IntPtr.Zero) DestroyWindow(h2);
                if (registeredHere) UnregisterClassW(kTestClass, hInst);
            }
        }

        private static int RunDumpUiPngs(string outDir)
        {
            string tempDir = Path.Combine(Path.GetTempPath(), "KeyKeySetupPngDump_" + Process.GetCurrentProcess().Id);
            try
            {
                if (Directory.Exists(tempDir)) Directory.Delete(tempDir, true);
                Directory.CreateDirectory(tempDir);
                Directory.CreateDirectory(outDir);
                var locales = new[]
                {
                    new KeyValuePair<string, string>("zh-HK", "zhHK"),
                    new KeyValuePair<string, string>("en", "en")
                };
                foreach (var pair in locales)
                {
                    using (var wiz = new SetupWizardForm(tempDir, "S-1-5-21-0", tempDir, pair.Key, 1.5f, false, null, false, false))
                    {
                        wiz.DumpUiAuditPngsForTest(outDir, pair.Value);
                    }
                    using (var wizExpArm = new SetupWizardForm(tempDir, "S-1-5-21-0", tempDir, pair.Key, 1.5f, false, null, true, true))
                    {
                        wizExpArm.DumpStep0PngForTest(outDir, "setup_" + pair.Value + "_150_step0_arm64_exp.png");
                    }
                    using (var wizExpBlk = new SetupWizardForm(tempDir, "S-1-5-21-0", tempDir, pair.Key, 1.5f, false, null, false, true))
                    {
                        wizExpBlk.DumpStep0PngForTest(outDir, "setup_" + pair.Value + "_150_step0_arm64_blocked.png");
                    }
                    using (var wizStdArm = new SetupWizardForm(tempDir, "S-1-5-21-0", tempDir, pair.Key, 1.5f, false, null, true, false))
                    {
                        wizStdArm.DumpStep0PngForTest(outDir, "setup_" + pair.Value + "_150_step0_std_on_arm64.png");
                    }
                }
                Console.WriteLine("Dumped KeyKeySetup 150%-DPI PNGs to: " + outDir);
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("KeyKeySetup --dump-ui-pngs FAILED: " + ex);
                return 1;
            }
            finally
            {
                try { if (Directory.Exists(tempDir)) Directory.Delete(tempDir, true); } catch { }
            }
        }

        private sealed class GradientBannerTablePanel : TableLayoutPanel
        {
            public GradientBannerTablePanel()
            {
                DoubleBuffered = true;
                ResizeRedraw = true;
            }

            protected override void OnPaintBackground(PaintEventArgs e)
            {
                Rectangle r = ClientRectangle;
                if (r.Width <= 0 || r.Height <= 0)
                {
                    base.OnPaintBackground(e);
                    return;
                }
                using (var br = new LinearGradientBrush(new Point(0, 0), new Point(r.Width, r.Height),
                    Color.FromArgb(91, 33, 148), Color.FromArgb(59, 17, 102)))
                {
                    e.Graphics.FillRectangle(br, r);
                }
            }
        }

        private sealed class SetupWizardForm : SimulatedTestAwareForm
        {
            private readonly string _installDir;
            private readonly string _callerSid;
            private readonly string _callerAppData;
            private readonly float? _testDpiScale;
            private readonly bool _isExperimentalArm64Build;
            private readonly bool _isHostArm64;
            private readonly WinFormsDpiHelper.DpiFontBag _fonts = new WinFormsDpiHelper.DpiFontBag();
            private float _scale;
            private string _lang;
            private int _step;
            private bool _installing;
            private bool _isExistingInstall;
            private string _installedVersion;
            private int _installOriginStep = 1;
            private bool _wasUpgrade;
            private bool _loadingExistingPrefs;
            private bool _userChangedIm;
            private bool _userChangedTheme;
            private string _preservedPrimaryIm;
            private string _preservedCantoScheme;
            private string _preservedThemeMode;
            private List<string> _staleLoadedApps;

            private Icon _appIcon;
            private Bitmap _heroEmblem;
            private PictureBox _picEmblem;

            private Label _lblBannerTitle;
            private Label _lblBannerSub;
            private ComboBox _cmbLang;
            private Panel _contentHost;
            private Button _btnCustomize;
            private Button _btnBack;
            private Button _btnNext;
            private Button _btnCancel;

            // Step 1
            private Panel _stepWelcome;
            private Label _lblWelcomeLead;
            private Label _lblArm64Notice;
            private TextBox _txtLicense;
            private LinkLabel _lnkWelcomeCredit;

            // Step 2
            private Panel _stepPersonalize;
            private GroupBox _grpIm;
            private RadioButton _rbNewYale;
            private RadioButton _rbYale;
            private RadioButton _rbRelaxHk;
            private RadioButton _rbQuick5;
            private RadioButton _rbCj5;
            private RadioButton _rbQuick3;
            private RadioButton _rbCj3;
            private RadioButton _rbBlendedMixed;
            private RadioButton _rbStroke5;
            private RadioButton _rbBpmf;
            private RadioButton _rbHanyuPinyin;
            private RadioButton _rbJyutping;
            private GroupBox _grpTheme;
            private RadioButton _rbThemeAuto;
            private RadioButton _rbThemeClassic;
            private GroupBox _grpCin;
            private TextBox _txtCinPath;
            private Button _btnBrowseCin;

            // Step 3
            private Panel _stepProgress;
            private Label _lblProgressMsg;
            private ProgressBar _progressBar;

            // Step 4
            private Panel _stepFinish;
            private Label _lblFinishTitle;
            private Label _lblRebootNotice;
            private Label _lblFinishGuide;
            private GroupBox _grpSandbox;
            private TextBox _txtSandbox;
            private CheckBox _chkOpenPrefs;
            private LinkLabel _lnkFinishCredit;

            public bool CompletedSuccessfully { get; private set; }

            public SetupWizardForm(
                string installDir,
                string callerSid,
                string callerAppData,
                string forceLang = null,
                float? testDpiScale = null,
                bool forceUpgradeMode = false,
                string simulatedInstalledVersionForTest = null,
                bool? simulatedHostArm64ForTest = null,
                bool? simulatedExperimentalBuildForTest = null)
                : base(testDpiScale.HasValue)
            {
                _installDir = installDir;
                _callerSid = callerSid;
                _callerAppData = callerAppData;
                _testDpiScale = testDpiScale;
                _isExperimentalArm64Build = simulatedExperimentalBuildForTest.HasValue
                    ? simulatedExperimentalBuildForTest.Value
                    : IsExperimentalArm64Build;
                _isHostArm64 = simulatedHostArm64ForTest.HasValue
                    ? simulatedHostArm64ForTest.Value
                    : TsfHotSwapInterop.IsHostArm64();
                _lang = !string.IsNullOrEmpty(forceLang) ? forceLang : DetectInitialLanguage(callerAppData);

                if (simulatedInstalledVersionForTest != null)
                {
                    _installedVersion = SanitizeInstalledVersion(simulatedInstalledVersionForTest);
                    _isExistingInstall = forceUpgradeMode || !string.IsNullOrEmpty(_installedVersion);
                }
                else if (testDpiScale.HasValue && !forceUpgradeMode)
                {
                    _installedVersion = "";
                    _isExistingInstall = false;
                }
                else
                {
                    _installedVersion = GetInstalledVersion();
                    _isExistingInstall = forceUpgradeMode || !string.IsNullOrEmpty(_installedVersion) || HasExistingInstallation();
                }

                InitializeUi();
                if (_chkOpenPrefs != null)
                {
                    _chkOpenPrefs.Checked = !_isExistingInstall;
                }
                LoadExistingPreferencesFromDisk();
                ApplyLocalization();
                ShowStep(0);
            }

            private int S(int px96) { return WinFormsDpiHelper.Scale(px96, _scale); }
            private Size SSize(int w96, int h96) { return WinFormsDpiHelper.ScaleSize(w96, h96, _scale); }
            private Padding SPad(int l, int t, int r, int b) { return WinFormsDpiHelper.ScalePadding(l, t, r, b, _scale); }
            private Font F(float sizePt, FontStyle style = FontStyle.Regular) { return _fonts.Create("Microsoft JhengHei UI", sizePt, _scale, style); }

            private void RefreshBannerEmblem()
            {
                if (_picEmblem == null) return;
                Bitmap next = RenderEmblem(Math.Max(32, S(52)));
                Bitmap prev = _heroEmblem;
                _heroEmblem = next;
                _picEmblem.Size = SSize(52, 52);
                _picEmblem.Image = next;
                if (prev != null) prev.Dispose();
            }

            protected override void OnDpiChanged(DpiChangedEventArgs e)
            {
                base.OnDpiChanged(e);
                if (_testDpiScale.HasValue) return;
                WinFormsDpiHelper.HandleFormDpiChanged(this, e, ref _scale, _fonts, 0, 0, () =>
                {
                    RefreshBannerEmblem();
                    WinFormsDpiHelper.FitComboBoxWidth(_cmbLang, _scale, 148, 260, Font);
                });
            }

            internal static string DetectInitialLanguageForCulture(string callerAppData, string uiCultureName)
            {
                if (!string.IsNullOrWhiteSpace(callerAppData))
                {
                    try
                    {
                        string generalPlist = PlistStore.PathForModule(Path.Combine(callerAppData, "KeyKey"));
                        if (File.Exists(generalPlist))
                        {
                            PlistDocument doc = PlistStore.Load(generalPlist);
                            string saved = doc.GetString("UiLanguage", "");
                            if (!string.IsNullOrWhiteSpace(saved))
                            {
                                return WinFormsDpiHelper.NormalizeUiLanguage(saved);
                            }
                        }
                    }
                    catch
                    {
                    }
                }
                string ui = uiCultureName ?? "";
                if (ui.StartsWith("zh-CN", StringComparison.OrdinalIgnoreCase) ||
                    ui.StartsWith("zh-SG", StringComparison.OrdinalIgnoreCase) ||
                    ui.StartsWith("zh-Hans", StringComparison.OrdinalIgnoreCase))
                    return "zh-CN";
                if (ui.StartsWith("zh", StringComparison.OrdinalIgnoreCase))
                    return "zh-HK";
                return "en";
            }

            private static string DetectInitialLanguage(string callerAppData = "")
            {
                return DetectInitialLanguageForCulture(callerAppData, CultureInfo.CurrentUICulture.Name);
            }

            private void LoadExistingPreferencesFromDisk()
            {
                if (string.IsNullOrWhiteSpace(_callerAppData)) return;
                string userCfgDir = Path.Combine(_callerAppData, "KeyKey");
                string generalPath = PlistStore.PathForModule(userCfgDir);
                string cantoPath = PlistStore.PathForModule(userCfgDir, "SmartCantonese");
                if (!File.Exists(generalPath) && !File.Exists(cantoPath)) return;

                _loadingExistingPrefs = true;
                try
                {
                    PlistDocument genDoc = File.Exists(generalPath) ? PlistStore.Load(generalPath) : null;
                    PlistDocument cantoDoc = File.Exists(cantoPath) ? PlistStore.Load(cantoPath) : null;

                    string existingIm = genDoc != null ? genDoc.GetString("PrimaryInputMethod", "") : "";
                    string existingScheme = cantoDoc != null ? cantoDoc.GetString("RomanizationScheme", "") : "";
                    string existingTheme = genDoc != null ? genDoc.GetString("Win11ThemeMode", "") : "";

                    if (!string.IsNullOrWhiteSpace(existingIm))
                    {
                        _preservedPrimaryIm = existingIm;
                        _rbNewYale.Checked = false;
                        _rbYale.Checked = false;
                        _rbRelaxHk.Checked = false;
                        _rbQuick3.Checked = false;
                        _rbCj3.Checked = false;
                        _rbQuick5.Checked = false;
                        _rbCj5.Checked = false;
                        _rbBlendedMixed.Checked = false;
                        _rbStroke5.Checked = false;
                        _rbBpmf.Checked = false;
                        _rbHanyuPinyin.Checked = false;
                        _rbJyutping.Checked = false;

                        if (string.Equals(existingIm, "SmartCantonese", StringComparison.Ordinal))
                        {
                            if (string.Equals(existingScheme, "Jyutping", StringComparison.OrdinalIgnoreCase))
                            {
                                _rbJyutping.Checked = true;
                            }
                            else if (string.Equals(existingScheme, "Yale", StringComparison.OrdinalIgnoreCase))
                            {
                                _rbYale.Checked = true;
                            }
                            else if (string.Equals(existingScheme, "SidneyLau", StringComparison.OrdinalIgnoreCase) ||
                                     string.Equals(existingScheme, "EduHK", StringComparison.OrdinalIgnoreCase))
                            {
                                _preservedCantoScheme = existingScheme;
                                _rbNewYale.Checked = true;
                            }
                            else
                            {
                                _rbNewYale.Checked = true;
                            }
                        }
                        else if (string.Equals(existingIm, "Generic-Relaxhk-cin", StringComparison.Ordinal))
                            _rbRelaxHk.Checked = true;
                        else if (string.Equals(existingIm, "Generic-simplex-cin", StringComparison.Ordinal))
                            _rbQuick3.Checked = true;
                        else if (string.Equals(existingIm, "Generic-cj-cin", StringComparison.Ordinal))
                            _rbCj3.Checked = true;
                        else if (string.Equals(existingIm, "Generic-simplex5-hk-cin", StringComparison.Ordinal))
                            _rbQuick5.Checked = true;
                        else if (string.Equals(existingIm, "Generic-cj5-hk-cin", StringComparison.Ordinal))
                            _rbCj5.Checked = true;
                        else if (string.Equals(existingIm, "BlendedMixed", StringComparison.Ordinal))
                            _rbBlendedMixed.Checked = true;
                        else if (string.Equals(existingIm, "Generic-stroke5-cin", StringComparison.Ordinal))
                            _rbStroke5.Checked = true;
                        else if (string.Equals(existingIm, "HanyuPinyin", StringComparison.Ordinal))
                            _rbHanyuPinyin.Checked = true;
                        else if (string.Equals(existingIm, "SmartMandarin", StringComparison.Ordinal))
                            _rbBpmf.Checked = true;
                    }
                    else if (!string.IsNullOrWhiteSpace(existingScheme))
                    {
                        _preservedPrimaryIm = PlistStore.DefaultPrimaryInputMethod;
                        _preservedCantoScheme = existingScheme;
                        if (string.Equals(existingScheme, "Jyutping", StringComparison.OrdinalIgnoreCase))
                        {
                            _rbJyutping.Checked = true;
                        }
                        else if (string.Equals(existingScheme, "Yale", StringComparison.OrdinalIgnoreCase))
                        {
                            _rbYale.Checked = true;
                        }
                    }

                    if (!string.IsNullOrWhiteSpace(existingTheme))
                    {
                        _preservedThemeMode = existingTheme;
                        if (string.Equals(existingTheme, "Classic", StringComparison.OrdinalIgnoreCase))
                        {
                            _rbThemeClassic.Checked = true;
                        }
                        else
                        {
                            _rbThemeAuto.Checked = true;
                        }
                    }
                }
                catch
                {
                }
                finally
                {
                    _loadingExistingPrefs = false;
                }
            }

            private void ResolveSelectedPersonalization(out string primaryIm, out string cantoScheme, out string themeMode)
            {
                if (!_userChangedIm && !string.IsNullOrWhiteSpace(_preservedPrimaryIm))
                {
                    primaryIm = _preservedPrimaryIm;
                    if (string.Equals(primaryIm, "SmartCantonese", StringComparison.Ordinal))
                    {
                        cantoScheme = !string.IsNullOrWhiteSpace(_preservedCantoScheme)
                            ? _preservedCantoScheme
                            : (_rbJyutping.Checked ? "Jyutping" : (_rbYale.Checked ? "Yale" : "NewYale"));
                    }
                    else
                    {
                        cantoScheme = "";
                    }
                }
                else
                {
                    primaryIm = "SmartCantonese";
                    cantoScheme = "NewYale";
                    if (_rbYale.Checked) { primaryIm = "SmartCantonese"; cantoScheme = "Yale"; }
                    else if (_rbRelaxHk.Checked) { primaryIm = "Generic-Relaxhk-cin"; cantoScheme = ""; }
                    else if (_rbQuick3.Checked) { primaryIm = "Generic-simplex-cin"; cantoScheme = ""; }
                    else if (_rbCj3.Checked) { primaryIm = "Generic-cj-cin"; cantoScheme = ""; }
                    else if (_rbQuick5.Checked) { primaryIm = "Generic-simplex5-hk-cin"; cantoScheme = ""; }
                    else if (_rbCj5.Checked) { primaryIm = "Generic-cj5-hk-cin"; cantoScheme = ""; }
                    else if (_rbBlendedMixed.Checked) { primaryIm = "BlendedMixed"; cantoScheme = ""; }
                    else if (_rbStroke5.Checked) { primaryIm = "Generic-stroke5-cin"; cantoScheme = ""; }
                    else if (_rbHanyuPinyin.Checked) { primaryIm = "HanyuPinyin"; cantoScheme = ""; }
                    else if (_rbBpmf.Checked) { primaryIm = "SmartMandarin"; cantoScheme = ""; }
                    else if (_rbJyutping.Checked) { primaryIm = "SmartCantonese"; cantoScheme = "Jyutping"; }
                }

                if (!_userChangedTheme && !string.IsNullOrWhiteSpace(_preservedThemeMode))
                {
                    themeMode = _preservedThemeMode;
                }
                else
                {
                    themeMode = _rbThemeClassic.Checked ? "Classic" : "Auto";
                }
            }

            internal void GetResolvedPersonalizationForTest(out string primaryIm, out string cantoScheme, out string themeMode)
            {
                ResolveSelectedPersonalization(out primaryIm, out cantoScheme, out themeMode);
            }

            internal bool AreGen3RadiosAheadOfGen5ForTest()
            {
                var grid = _rbQuick3 != null ? (_rbQuick3.Parent as TableLayoutPanel) : null;
                return grid != null &&
                       grid.GetRow(_rbQuick3) < grid.GetRow(_rbQuick5) &&
                       grid.GetRow(_rbCj3) < grid.GetRow(_rbCj5);
            }

            internal bool IsHanyuPinyinAheadOfJyutpingForTest()
            {
                var grid = _rbHanyuPinyin != null ? (_rbHanyuPinyin.Parent as TableLayoutPanel) : null;
                if (grid == null || _rbJyutping == null || _rbBlendedMixed == null || _rbRelaxHk == null) return false;
                int pyOrder = grid.GetRow(_rbHanyuPinyin) * 2 + grid.GetColumn(_rbHanyuPinyin);
                int jpOrder = grid.GetRow(_rbJyutping) * 2 + grid.GetColumn(_rbJyutping);
                int mixOrder = grid.GetRow(_rbBlendedMixed) * 2 + grid.GetColumn(_rbBlendedMixed);
                int relaxOrder = grid.GetRow(_rbRelaxHk) * 2 + grid.GetColumn(_rbRelaxHk);
                return mixOrder < relaxOrder && mixOrder < jpOrder && pyOrder < jpOrder && jpOrder == 11;
            }

            private string T(string hk, string cn, string en)
            {
                if (_lang == "en") return en;
                if (_lang == "zh-CN") return cn;
                return hk;
            }

            private static Bitmap RenderEmblem(int px)
            {
                var bmp = new Bitmap(px, px, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
                using (Graphics g = Graphics.FromImage(bmp))
                {
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
                    g.Clear(Color.Transparent);
                    float s = px;
                    var outer = new RectangleF(s * 0.04f, s * 0.04f, s * 0.92f, s * 0.92f);
                    using (var p = Rounded(outer, s * 0.22f))
                    using (var br = new SolidBrush(Color.FromArgb(245, 255, 255, 255)))
                        g.FillPath(br, p);
                    using (var font = new Font("Segoe UI", s * 0.56f, FontStyle.Bold, GraphicsUnit.Pixel))
                    using (var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                    using (var fg = new SolidBrush(Color.FromArgb(88, 28, 135)))
                        g.DrawString("K", font, fg, new RectangleF(0, s * 0.02f, s, s), sf);
                }
                return bmp;
            }

            private static GraphicsPath Rounded(RectangleF r, float radius)
            {
                float d = Math.Min(radius * 2f, Math.Min(r.Width, r.Height));
                var p = new GraphicsPath();
                p.AddArc(r.Left, r.Top, d, d, 180, 90);
                p.AddArc(r.Right - d, r.Top, d, d, 270, 90);
                p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
                p.AddArc(r.Left, r.Bottom - d, d, d, 90, 90);
                p.CloseFigure();
                return p;
            }

            private void InitializeUi()
            {
                AutoScaleMode = AutoScaleMode.None;
                _scale = WinFormsDpiHelper.GetDpiScale(this, _testDpiScale);
                Font = F(9.5f);
                FormBorderStyle = FormBorderStyle.FixedDialog;
                MaximizeBox = false;
                StartPosition = FormStartPosition.CenterScreen;
                ClientSize = WinFormsDpiHelper.ClampClientSizeToWorkingArea(this, SSize(728, 604), _scale, _testDpiScale.HasValue);
                BackColor = Color.FromArgb(248, 250, 252);

                _appIcon = WinFormsDpiHelper.LoadAppIcon(typeof(WinFormsDpiHelper).Assembly);
                if (_appIcon != null) Icon = _appIcon;

                var root = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 3, Margin = new Padding(0), Padding = new Padding(0) };
                root.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                root.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                root.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
                root.RowStyles.Add(new RowStyle(SizeType.AutoSize));

                // Royal-plum hero banner (intrinsic AutoSize; never clips title or subtitle at any DPI)
                var bannerGrid = new GradientBannerTablePanel
                {
                    Dock = DockStyle.Fill,
                    AutoSize = true,
                    ColumnCount = 3,
                    RowCount = 1,
                    Margin = new Padding(0),
                    Padding = SPad(18, 14, 18, 14)
                };
                bannerGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
                bannerGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                bannerGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
                bannerGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));

                _heroEmblem = RenderEmblem(Math.Max(32, S(52)));
                _picEmblem = new PictureBox
                {
                    Image = _heroEmblem,
                    Size = SSize(52, 52),
                    SizeMode = PictureBoxSizeMode.Zoom,
                    BackColor = Color.Transparent,
                    Anchor = AnchorStyles.Left,
                    Margin = SPad(0, 2, 14, 2)
                };
                bannerGrid.Controls.Add(_picEmblem, 0, 0);

                var titleStack = new TableLayoutPanel
                {
                    Dock = DockStyle.Fill,
                    AutoSize = true,
                    ColumnCount = 1,
                    RowCount = 2,
                    BackColor = Color.Transparent,
                    Margin = new Padding(0),
                    Padding = new Padding(0)
                };
                titleStack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                titleStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                titleStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _lblBannerTitle = new Label
                {
                    Font = F(13.5f, FontStyle.Bold),
                    ForeColor = Color.White,
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    BackColor = Color.Transparent,
                    Margin = SPad(0, 0, 10, 3)
                };
                _lblBannerSub = new Label
                {
                    Font = F(9.25f),
                    ForeColor = Color.FromArgb(228, 214, 245),
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    BackColor = Color.Transparent,
                    Margin = SPad(0, 0, 10, 0)
                };
                titleStack.Controls.Add(_lblBannerTitle, 0, 0);
                titleStack.Controls.Add(_lblBannerSub, 0, 1);
                bannerGrid.Controls.Add(titleStack, 1, 0);

                _cmbLang = new ComboBox
                {
                    DropDownStyle = ComboBoxStyle.DropDownList,
                    Anchor = AnchorStyles.Right,
                    Margin = SPad(8, 0, 0, 0)
                };
                _cmbLang.Items.AddRange(new object[]
                {
                    new KeyValuePair<string, string>("zh-HK", "繁體中文"),
                    new KeyValuePair<string, string>("zh-CN", "简体中文"),
                    new KeyValuePair<string, string>("en", "English")
                });
                _cmbLang.DisplayMember = "Value";
                SelectLangCombo(_lang);
                _cmbLang.SelectedIndexChanged += (s, e) =>
                {
                    if (_cmbLang.SelectedItem is KeyValuePair<string, string>)
                    {
                        _lang = ((KeyValuePair<string, string>)_cmbLang.SelectedItem).Key;
                        ApplyLocalization();
                    }
                };
                bannerGrid.Controls.Add(_cmbLang, 2, 0);
                root.Controls.Add(bannerGrid, 0, 0);

                // Content host
                _contentHost = new Panel { Dock = DockStyle.Fill, Padding = SPad(20, 14, 20, 10), BackColor = Color.FromArgb(248, 250, 252) };
                BuildSteps();
                root.Controls.Add(_contentHost, 0, 1);

                // Footer bar
                var footer = new Panel { Dock = DockStyle.Fill, AutoSize = true, BackColor = Color.FromArgb(241, 245, 249), Padding = SPad(18, 10, 18, 12) };
                footer.Paint += (s, e) =>
                {
                    using (var pen = new Pen(Color.FromArgb(216, 222, 232)))
                        e.Graphics.DrawLine(pen, 0, 0, footer.Width, 0);
                };
                var btnBar = new FlowLayoutPanel { Dock = DockStyle.Fill, FlowDirection = FlowDirection.RightToLeft, AutoSize = true, WrapContents = false };
                _btnCancel = new Button { UseMnemonic = false, AutoSize = true, MinimumSize = SSize(96, 34), Padding = SPad(10, 2, 10, 2), Margin = SPad(6, 0, 0, 0) };
                _btnNext = new Button { UseMnemonic = false, AutoSize = true, MinimumSize = SSize(116, 34), Padding = SPad(12, 2, 12, 2), Margin = SPad(6, 0, 0, 0) };
                _btnBack = new Button { UseMnemonic = false, AutoSize = true, MinimumSize = SSize(96, 34), Padding = SPad(10, 2, 10, 2), Margin = new Padding(0) };
                _btnCustomize = new Button { UseMnemonic = false, AutoSize = true, MinimumSize = SSize(124, 34), Padding = SPad(10, 2, 10, 2), Margin = new Padding(0), Visible = false };

                _btnCancel.Click += (s, e) => { if (!_installing) Close(); };
                _btnBack.Click += (s, e) => { if (_step > 0 && !_installing) ShowStep(_step - 1); };
                _btnCustomize.Click += (s, e) => { if (_step == 0 && !_installing) ShowStep(1); };
                _btnNext.Click += OnNextClicked;

                btnBar.Controls.Add(_btnCancel);
                btnBar.Controls.Add(_btnNext);
                btnBar.Controls.Add(_btnBack);
                btnBar.Controls.Add(_btnCustomize);
                footer.Controls.Add(btnBar);
                root.Controls.Add(footer, 0, 2);

                AcceptButton = _btnNext;
                CancelButton = _btnCancel;
                Controls.Add(root);
                WinFormsDpiHelper.FitComboBoxWidth(_cmbLang, _scale, 148, 260, Font);
            }

            private void SelectLangCombo(string key)
            {
                for (int i = 0; i < _cmbLang.Items.Count; ++i)
                {
                    if (_cmbLang.Items[i] is KeyValuePair<string, string> && ((KeyValuePair<string, string>)_cmbLang.Items[i]).Key == key)
                    {
                        _cmbLang.SelectedIndex = i;
                        return;
                    }
                }
            }

            private LinkLabel CreateAuthorCreditLink(Padding margin)
            {
                var lnk = new LinkLabel
                {
                    LinkColor = Color.FromArgb(109, 40, 217),
                    ActiveLinkColor = Color.FromArgb(88, 28, 135),
                    VisitedLinkColor = Color.FromArgb(109, 40, 217),
                    ForeColor = Color.FromArgb(71, 85, 105),
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    Margin = margin
                };
                lnk.LinkClicked += (s, e) =>
                {
                    string url = e.Link != null ? (e.Link.LinkData as string) : null;
                    if (!string.IsNullOrEmpty(url))
                    {
                        try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true }); }
                        catch { }
                    }
                };
                return lnk;
            }

            private void UpdateAuthorCreditLink(LinkLabel lnk)
            {
                if (lnk == null) return;
                string prefix = T(
                    "KeyKeyWin 由 Keith Li 創作，歡迎於 ",
                    "KeyKeyWin 由 Keith Li 创作，欢迎在 ",
                    "KeyKeyWin created by Keith Li, follow me on ");
                string linkedInDisplay = "LinkedIn";
                string mid = T(" 或 ", " 或 ", " or ");
                string siteDisplay = "keithli.com";
                string suffix = T(" 追蹤我", " 关注我", "");
                lnk.Text = prefix + linkedInDisplay + mid + siteDisplay + suffix;
                lnk.Links.Clear();
                lnk.Links.Add(prefix.Length, linkedInDisplay.Length, "https://www.linkedin.com/in/keithlihk/");
                lnk.Links.Add(prefix.Length + linkedInDisplay.Length + mid.Length, siteDisplay.Length, "https://keithli.com/");
            }

            private void BuildSteps()
            {
                // Step 0: Welcome & License
                _stepWelcome = new Panel { Dock = DockStyle.Fill };
                var wGrid = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4 };
                wGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                wGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                wGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                wGrid.RowStyles.Add(new RowStyle(SizeType.Percent, 100f));
                wGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _lblWelcomeLead = new Label { AutoSize = true, UseMnemonic = false, Dock = DockStyle.Fill, Margin = SPad(0, 0, 0, 10) };
                _lblArm64Notice = new Label
                {
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    Font = F(9f, FontStyle.Bold),
                    BackColor = Color.FromArgb(254, 243, 199),
                    ForeColor = Color.FromArgb(146, 64, 14),
                    BorderStyle = BorderStyle.FixedSingle,
                    Padding = SPad(10, 7, 10, 7),
                    Margin = SPad(0, 0, 0, 10),
                    Visible = false
                };
                _txtLicense = new TextBox
                {
                    Dock = DockStyle.Fill,
                    Multiline = true,
                    ReadOnly = true,
                    ScrollBars = ScrollBars.Vertical,
                    BackColor = Color.White,
                    BorderStyle = BorderStyle.FixedSingle,
                    Font = F(9.5f)
                };
                _lnkWelcomeCredit = CreateAuthorCreditLink(SPad(0, 8, 0, 0));
                wGrid.Controls.Add(_lblWelcomeLead, 0, 0);
                wGrid.Controls.Add(_lblArm64Notice, 0, 1);
                wGrid.Controls.Add(_txtLicense, 0, 2);
                wGrid.Controls.Add(_lnkWelcomeCredit, 0, 3);
                _stepWelcome.Controls.Add(wGrid);

                // Step 1: HK Personalize
                _stepPersonalize = new Panel { Dock = DockStyle.Fill, AutoScroll = true };
                var pStack = new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 1, RowCount = 3 };
                pStack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                pStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                pStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                pStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));

                _grpIm = new WinFormsDpiHelper.WidthAwareGroupBox { Dock = DockStyle.Top, AutoSize = true, Padding = SPad(12, 8, 12, 10), Margin = SPad(0, 0, 0, 10) };
                var imGrid = new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2, RowCount = 6 };
                imGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50f));
                imGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50f));
                imGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                imGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                imGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                imGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                imGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                imGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _rbNewYale = new RadioButton { AutoSize = true, Checked = true, Margin = SPad(4, 2, 8, 2) };
                _rbYale = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbRelaxHk = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbQuick5 = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbCj5 = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbQuick3 = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbCj3 = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbBlendedMixed = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbStroke5 = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbBpmf = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbHanyuPinyin = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                _rbJyutping = new RadioButton { AutoSize = true, Margin = SPad(4, 2, 8, 2) };
                EventHandler onImRadioChanged = (s, e) =>
                {
                    var rb = s as RadioButton;
                    if (!_loadingExistingPrefs && rb != null && rb.Checked)
                    {
                        _userChangedIm = true;
                    }
                };
                foreach (var rb in new[] { _rbNewYale, _rbYale, _rbBlendedMixed, _rbRelaxHk, _rbQuick3, _rbCj3, _rbQuick5, _rbCj5, _rbStroke5, _rbBpmf, _rbHanyuPinyin, _rbJyutping })
                {
                    rb.CheckedChanged += onImRadioChanged;
                }
                imGrid.Controls.Add(_rbNewYale, 0, 0);
                imGrid.Controls.Add(_rbYale, 1, 0);
                imGrid.Controls.Add(_rbBlendedMixed, 0, 1);
                imGrid.Controls.Add(_rbRelaxHk, 1, 1);
                imGrid.Controls.Add(_rbQuick3, 0, 2);
                imGrid.Controls.Add(_rbCj3, 1, 2);
                imGrid.Controls.Add(_rbQuick5, 0, 3);
                imGrid.Controls.Add(_rbCj5, 1, 3);
                imGrid.Controls.Add(_rbStroke5, 0, 4);
                imGrid.Controls.Add(_rbBpmf, 1, 4);
                imGrid.Controls.Add(_rbHanyuPinyin, 0, 5);
                imGrid.Controls.Add(_rbJyutping, 1, 5);
                _grpIm.Controls.Add(imGrid);
                pStack.Controls.Add(_grpIm, 0, 0);

                _grpTheme = new WinFormsDpiHelper.WidthAwareGroupBox { Dock = DockStyle.Top, AutoSize = true, Padding = SPad(12, 8, 12, 10), Margin = SPad(0, 0, 0, 10) };
                var thStack = new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 1, RowCount = 2 };
                thStack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                thStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                thStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _rbThemeAuto = new RadioButton { AutoSize = true, Checked = true, Margin = SPad(4, 4, 8, 4) };
                _rbThemeClassic = new RadioButton { AutoSize = true, Margin = SPad(4, 4, 8, 4) };
                EventHandler onThemeRadioChanged = (s, e) =>
                {
                    var rb = s as RadioButton;
                    if (!_loadingExistingPrefs && rb != null && rb.Checked)
                    {
                        _userChangedTheme = true;
                    }
                };
                _rbThemeAuto.CheckedChanged += onThemeRadioChanged;
                _rbThemeClassic.CheckedChanged += onThemeRadioChanged;
                thStack.Controls.Add(_rbThemeAuto, 0, 0);
                thStack.Controls.Add(_rbThemeClassic, 0, 1);
                _grpTheme.Controls.Add(thStack);
                pStack.Controls.Add(_grpTheme, 0, 1);

                _grpCin = new WinFormsDpiHelper.WidthAwareGroupBox { Dock = DockStyle.Top, AutoSize = true, Padding = SPad(12, 8, 12, 12), Margin = SPad(0, 0, 0, 4) };
                var cinGrid = new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2, RowCount = 1 };
                cinGrid.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                cinGrid.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
                cinGrid.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _txtCinPath = new TextBox { Dock = DockStyle.Fill, ReadOnly = true, BackColor = Color.White, Margin = SPad(4, 5, 8, 4) };
                _btnBrowseCin = new Button { AutoSize = true, MinimumSize = SSize(132, 30), Padding = SPad(8, 2, 8, 2) };
                _btnBrowseCin.Click += (s, e) =>
                {
                    using (var ofd = new OpenFileDialog { Filter = "CIN Input Method Tables (*.cin)|*.cin|All Files (*.*)|*.*" })
                    {
                        if (ofd.ShowDialog(this) == DialogResult.OK)
                        {
                            _txtCinPath.Text = ofd.FileName;
                        }
                    }
                };
                cinGrid.Controls.Add(_txtCinPath, 0, 0);
                cinGrid.Controls.Add(_btnBrowseCin, 1, 0);
                _grpCin.Controls.Add(cinGrid);
                pStack.Controls.Add(_grpCin, 0, 2);
                _stepPersonalize.Controls.Add(pStack);

                // Step 2: Installing Progress
                _stepProgress = new Panel { Dock = DockStyle.Fill };
                var progStack = new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 1, RowCount = 2, Padding = SPad(0, 56, 0, 0) };
                progStack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                progStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                progStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _lblProgressMsg = new Label { AutoSize = true, UseMnemonic = false, Dock = DockStyle.Fill, Font = F(10.5f), Margin = SPad(0, 0, 0, 16) };
                _progressBar = new ProgressBar { Dock = DockStyle.Top, Style = ProgressBarStyle.Marquee, Height = S(24) };
                progStack.Controls.Add(_lblProgressMsg, 0, 0);
                progStack.Controls.Add(_progressBar, 0, 1);
                _stepProgress.Controls.Add(progStack);

                // Step 3: Finish & Live Sandbox
                _stepFinish = new Panel { Dock = DockStyle.Fill, AutoScroll = true };
                var fStack = new TableLayoutPanel { Dock = DockStyle.Top, AutoSize = true, ColumnCount = 1, RowCount = 6 };
                fStack.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100f));
                fStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                fStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                fStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                fStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                fStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                fStack.RowStyles.Add(new RowStyle(SizeType.AutoSize));
                _lblFinishTitle = new Label { Font = F(12f, FontStyle.Bold), ForeColor = Color.FromArgb(22, 101, 52), AutoSize = true, UseMnemonic = false, Dock = DockStyle.Fill, Margin = SPad(0, 0, 0, 8) };
                _lblRebootNotice = new Label
                {
                    AutoSize = true,
                    UseMnemonic = false,
                    Dock = DockStyle.Fill,
                    Font = F(9.5f, FontStyle.Bold),
                    BackColor = Color.FromArgb(254, 243, 199),
                    ForeColor = Color.FromArgb(146, 64, 14),
                    BorderStyle = BorderStyle.FixedSingle,
                    Padding = SPad(10, 7, 10, 7),
                    Margin = SPad(0, 0, 0, 10)
                };
                _lblFinishGuide = new Label { AutoSize = true, UseMnemonic = false, Dock = DockStyle.Fill, ForeColor = Color.FromArgb(51, 65, 85), Margin = SPad(0, 0, 0, 12) };
                _grpSandbox = new WinFormsDpiHelper.WidthAwareGroupBox { Dock = DockStyle.Top, AutoSize = true, Padding = SPad(12, 8, 12, 12), Margin = SPad(0, 0, 0, 12) };
                _txtSandbox = new TextBox
                {
                    Dock = DockStyle.Top,
                    Multiline = true,
                    AcceptsReturn = true,
                    ScrollBars = ScrollBars.Vertical,
                    Height = S(68),
                    Font = F(12f)
                };
                _grpSandbox.Controls.Add(_txtSandbox);
                _chkOpenPrefs = new CheckBox { AutoSize = true, Checked = true, Margin = SPad(2, 2, 2, 4) };
                _lnkFinishCredit = CreateAuthorCreditLink(SPad(2, 6, 2, 2));
                fStack.Controls.Add(_lblFinishTitle, 0, 0);
                fStack.Controls.Add(_lblRebootNotice, 0, 1);
                fStack.Controls.Add(_lblFinishGuide, 0, 2);
                fStack.Controls.Add(_grpSandbox, 0, 3);
                fStack.Controls.Add(_chkOpenPrefs, 0, 4);
                fStack.Controls.Add(_lnkFinishCredit, 0, 5);
                _stepFinish.Controls.Add(fStack);

                _contentHost.Controls.Add(_stepWelcome);
                _contentHost.Controls.Add(_stepPersonalize);
                _contentHost.Controls.Add(_stepProgress);
                _contentHost.Controls.Add(_stepFinish);
            }

            private bool IsSameVersionReinstall()
            {
                return _isExistingInstall &&
                       !string.IsNullOrEmpty(_installedVersion) &&
                       string.Equals(_installedVersion, ReleaseVersion, StringComparison.OrdinalIgnoreCase);
            }

            private bool IsBlockedByArchMismatch()
            {
                return _isExperimentalArm64Build && !_isHostArm64;
            }

            private void ApplyLocalization()
            {
                if (_isExperimentalArm64Build)
                {
                    Text = _isExistingInstall
                        ? T("升級 KeyKey for Windows 11（實驗性 ARM64）", "升级 KeyKey for Windows 11（实验性 ARM64）", "Upgrade KeyKey for Windows 11 (Experimental ARM64)")
                        : T("安裝 KeyKey for Windows 11（實驗性 ARM64）", "安装 KeyKey for Windows 11（实验性 ARM64）", "KeyKey for Windows 11 Setup (Experimental ARM64)");
                    _lblBannerTitle.Text = "KeyKey for Windows 11  (v" + ReleaseVersion + " · ARM64 Experimental)";
                }
                else
                {
                    Text = _isExistingInstall
                        ? T("升級 KeyKey for Windows 11", "升级 KeyKey for Windows 11", "Upgrade KeyKey for Windows 11")
                        : T("安裝 KeyKey for Windows 11", "安装 KeyKey for Windows 11", "KeyKey for Windows 11 Setup");
                    _lblBannerTitle.Text = "KeyKey for Windows 11  (v" + ReleaseVersion + ")";
                }
                _lblBannerSub.Text = T(
                    "向經典 KeyKey 致敬：粵語優先的全套繁體中文輸入法",
                    "向经典 KeyKey 致敬：粤语优先的全套繁体中文输入法",
                    "Classic KeyKey reborn for Windows 11: Cantonese-first Traditional Chinese IME");

                if (_lblArm64Notice != null)
                {
                    if (IsBlockedByArchMismatch())
                    {
                        _lblArm64Notice.BackColor = Color.FromArgb(254, 226, 226);
                        _lblArm64Notice.ForeColor = Color.FromArgb(153, 27, 27);
                        _lblArm64Notice.Text = T(
                            "架構不符：此「實驗性 ARM64」安裝程式僅適用於 Windows 11 on ARM (ARM64) 電腦，無法在標準 x64 電腦安裝。請改為下載標準版 KeyKeyWin-Setup-" + ReleaseVersion + ".exe。",
                            "架构不符：此“实验性 ARM64”安装程序仅适用于 Windows 11 on ARM (ARM64) 电脑，无法在标准 x64 电脑安装。请改为下载标准版 KeyKeyWin-Setup-" + ReleaseVersion + ".exe。",
                            "Architecture Mismatch: This Experimental ARM64 installer is for Windows 11 on ARM (ARM64) PCs only and cannot run on standard x64 PCs. Please download the standard KeyKeyWin-Setup-" + ReleaseVersion + ".exe release instead.");
                        _lblArm64Notice.Visible = true;
                    }
                    else if (_isExperimentalArm64Build && _isHostArm64)
                    {
                        _lblArm64Notice.BackColor = Color.FromArgb(254, 243, 199);
                        _lblArm64Notice.ForeColor = Color.FromArgb(146, 64, 14);
                        _lblArm64Notice.Text = T(
                            "實驗性 ARM64 版本（非官方支援）：作者手邊沒有 Windows ARM64 實體機可供本地測試，因此此實驗版本並無官方支援，更新頻率亦會較標準 x64 版本低。歡迎社群朋友與貢獻者於 GitHub Issue #48 協助測試及回饋意見。",
                            "实验性 ARM64 版本（非官方支持）：作者手边没有 Windows ARM64 实体机可供本地测试，因此此实验版本并无官方支持，更新频率亦会较标准 x64 版本低。欢迎社区朋友与贡献者在 GitHub Issue #48 协助测试及反馈意见。",
                            "Experimental ARM64 Build (Unofficial / Not Officially Supported): The author does not have Windows on ARM hardware for local testing, so this build is experimental and updated less frequently than x64 releases. Community testers & contributors are welcome to share feedback on GitHub Issue #48.");
                        _lblArm64Notice.Visible = true;
                    }
                    else if (!_isExperimentalArm64Build && _isHostArm64)
                    {
                        _lblArm64Notice.BackColor = Color.FromArgb(254, 243, 199);
                        _lblArm64Notice.ForeColor = Color.FromArgb(146, 64, 14);
                        _lblArm64Notice.Text = T(
                            "偵測到 Windows on ARM (ARM64) 電腦：此標準 x64 版本僅適用於模擬執行的 x64／x86 應用程式。如需於原生 ARM64 應用程式使用，請前往 GitHub Releases 試用非官方的「實驗性 ARM64」預覽版（歡迎於 Issue #48 回饋）。",
                            "检测到 Windows on ARM (ARM64) 电脑：此标准 x64 版本仅适用于模拟执行的 x64／x86 应用程序。如需在原生 ARM64 应用程序使用，请前往 GitHub Releases 试用非官方的“实验性 ARM64”预览版（欢迎在 Issue #48 反馈）。",
                            "Windows on ARM (ARM64) PC Detected: This standard x64 installer works in emulated x64/x86 apps only. For native ARM64 apps, please try the opt-in Experimental ARM64 Pre-release on GitHub Releases (unofficial, community-tested via Issue #48).");
                        _lblArm64Notice.Visible = true;
                    }
                    else
                    {
                        _lblArm64Notice.Text = "";
                        _lblArm64Notice.Visible = false;
                    }
                }

                if (IsSameVersionReinstall())
                {
                    _lblWelcomeLead.Text = T(
                        "偵測到已安裝相同版本 KeyKey v" + ReleaseVersion + "。您可立即重新安裝或修復引擎，所有個人詞庫、自訂 .cin 碼表與偏好設定都會 100% 保留。完成後請重新啟動 Windows，以確保 KeyKeyWin 正常運作。",
                        "检测到已安装相同版本 KeyKey v" + ReleaseVersion + "。您可立即重新安装或修复引擎，所有个人词库、自定义 .cin 码表与偏好设置都会 100% 保留。完成后请重新启动 Windows，以确保 KeyKeyWin 正常运作。",
                        "KeyKey v" + ReleaseVersion + " is already installed. You can reinstall or repair the engine now while preserving 100% of your user phrases, custom .cin tables, and preferences. Please reboot Windows after setup completes so KeyKeyWin operates properly.");
                }
                else if (_isExistingInstall && !string.IsNullOrEmpty(_installedVersion))
                {
                    _lblWelcomeLead.Text = T(
                        "偵測到已安裝 KeyKey v" + _installedVersion + "，準備升級至 v" + ReleaseVersion + "。您的個人詞庫、粵語常用詞頻、自訂 .cin 碼表與偏好設定將 100% 完整保留。升級完成後請重新啟動 Windows，以確保 KeyKeyWin 正常運作。",
                        "检测到已安装 KeyKey v" + _installedVersion + "，准备升级至 v" + ReleaseVersion + "。您的个人词库、粤语常用词频、自定义 .cin 码表与偏好设置将 100% 完整保留。升级完成后请重新启动 Windows，以确保 KeyKeyWin 正常运作。",
                        "Detected KeyKey v" + _installedVersion + ", ready to upgrade to v" + ReleaseVersion + ". All your user phrases, Cantonese frequencies, custom .cin tables, and preferences are 100% preserved. Please reboot Windows after upgrading so KeyKeyWin operates properly.");
                }
                else if (_isExistingInstall)
                {
                    _lblWelcomeLead.Text = T(
                        "偵測到已安裝舊版 KeyKey，準備升級至 v" + ReleaseVersion + "。您的個人詞庫、粵語常用詞頻、自訂 .cin 碼表與偏好設定將 100% 完整保留。升級完成後請重新啟動 Windows，以確保 KeyKeyWin 正常運作。",
                        "检测到已安装旧版 KeyKey，准备升级至 v" + ReleaseVersion + "。您的个人词库、粤语常用词频、自定义 .cin 码表与偏好设置将 100% 完整保留。升级完成后请重新启动 Windows，以确保 KeyKeyWin 正常运作。",
                        "Detected an existing KeyKey installation, ready to upgrade to v" + ReleaseVersion + ". All your user phrases, Cantonese frequencies, custom .cin tables, and preferences are 100% preserved. Please reboot Windows after upgrading so KeyKeyWin operates properly.");
                }
                else
                {
                    _lblWelcomeLead.Text = T(
                        "歡迎安裝 KeyKey！安裝完成後請重新啟動 Windows，再按 Win + Space 切換使用，以確保 KeyKeyWin 在所有應用程式中正常運作。",
                        "欢迎安装 KeyKey！安装完成后请重新启动 Windows，再按 Win + Space 切换使用，以确保 KeyKeyWin 在所有应用程序中正常运作。",
                        "Welcome to KeyKey! After setup completes, please reboot Windows and press Win + Space to select KeyKey so it operates properly across all apps.");
                }
                _txtLicense.Text = T(
                    "KeyKey for Windows 11（v" + ReleaseVersion + "）\r\n" +
                    "KeyKeyWin 由 Keith Li 創作\r\n" +
                    "授權條款：MIT 開源軟件（輸入法引擎 100% 離線、零追蹤、無廣告）\r\n\r\n" +
                    "為香港及經典 KeyKey 愛好者精心打造：\r\n" +
                    "• 智慧粵語：預設採用跨習慣新耶魯 (NewYale)，並支援耶魯、劉錫祥、教院及香港粵拼 (Jyutping，排最後)，可自選空白鍵送出候選字或翻頁。\r\n" +
                    "• 鬆馳耶魯 (RelaxHK)：內建 Keith Li 基於耶魯個人持續修訂的 .cin，具備寬鬆拼法容錯，接受多種常見廣東話懶音變體。\r\n" +
                    "• 新耶魯 (NewYale)：內建跨習慣單字香港粵語 .cin，融合耶魯、劉錫祥、傳統香港人名／地名、教院、廣東拼音（粵拼排最後）。\r\n" +
                    "• 香港速成五代、倉頡五代（香港字形）、經典 KeyKey 速成三代、倉頡三代與五筆畫。\r\n" +
                    "• 原汁原味 .cin 自訂碼表支援：於檔案總管雙擊任何有效的 .cin 檔案即可匯入。\r\n" +
                    "• 完整保留關聯詞、反查字根、符號表、漢語拼音（普通話繁體）與好打注音。\r\n\r\n" +
                    "開源詞庫與資料來源（詳見 THIRD_PARTY_NOTICES.md）：\r\n" +
                    "• RelaxHK 鬆馳耶魯個人碼表（Keith Li，MIT）及新耶魯 NewYale 跨習慣粵語碼表（Keith Li，MIT 編譯／CC-BY-4.0 衍生）\r\n" +
                    "• Rime Cantonese / CanCLID 粵語詞庫（CC-BY-4.0）\r\n" +
                    "• YuetYam 粵語頻率與五筆畫資料集（CC0-1.0）\r\n" +
                    "• Jackchows 香港倉頡五代碼表（MIT）及 OpenVanilla 倉頡／速成三代與注音碼表（MIT）\r\n" +
                    "• Unicode 16.0.0 Unihan（Unicode-3.0）、McBopomofo 繁體中文語料庫（MIT）、OpenFormosa / ChiaKey-Lexicon 雙詞語料（CC0-1.0 / CC-BY-4.0）及 OpenCC 繁簡／香港字形詞表（Apache-2.0）",

                    "KeyKey for Windows 11（v" + ReleaseVersion + "）\r\n" +
                    "KeyKeyWin 由 Keith Li 创作\r\n" +
                    "许可协议：MIT 开源软件（输入法引擎 100% 离线、零追踪、无广告）\r\n\r\n" +
                    "为香港及经典 KeyKey 爱好者重新打造：\r\n" +
                    "• 智慧粤语：默认采用跨习惯新耶鲁 (NewYale)，并支持耶鲁、刘锡祥、教院及香港粤拼 (Jyutping，排最后)，可自选空格键送出候选字或翻页。\r\n" +
                    "• 松驰耶鲁 (RelaxHK)：内置 Keith Li 基于耶鲁个人持续修订的 .cin，具备宽松拼法容错，接受多种常见广东话懒音变体。\r\n" +
                    "• 新耶鲁 (NewYale)：内置跨习惯单字香港粤语 .cin，融合耶鲁、刘锡祥、传统香港人名／地名、教院、广东拼音（粤拼排最后）。\r\n" +
                    "• 香港速成五代、仓颉五代（香港字形）、经典 KeyKey 速成三代、仓颉三代与五笔画。\r\n" +
                    "• 原汁原味 .cin 自定义码表支持：在资源管理器双击任意有效的 .cin 文件即可导入。\r\n" +
                    "• 完整保留关联词、反查字根、符号表、汉语拼音（普通话繁体）与好打注音。\r\n\r\n" +
                    "开源词库与数据来源（详见 THIRD_PARTY_NOTICES.md）：\r\n" +
                    "• RelaxHK 松驰耶鲁个人码表（Keith Li，MIT）及新耶鲁 NewYale 跨习惯粤语码表（Keith Li，MIT 编译／CC-BY-4.0 衍生）\r\n" +
                    "• Rime Cantonese / CanCLID 粤语词库（CC-BY-4.0）\r\n" +
                    "• YuetYam 粤语频率与五笔画数据集（CC0-1.0）\r\n" +
                    "• Jackchows 香港仓颉五代码表（MIT）及 OpenVanilla 仓颉／速成三代与注音码表（MIT）\r\n" +
                    "• Unicode 16.0.0 Unihan（Unicode-3.0）、McBopomofo 繁体中文语料库（MIT）、OpenFormosa / ChiaKey-Lexicon 双词语料（CC0-1.0 / CC-BY-4.0）及 OpenCC 繁简／香港字形词表（Apache-2.0）",

                    "KeyKey for Windows 11 (v" + ReleaseVersion + ")\r\n" +
                    "KeyKeyWin created by Keith Li\r\n" +
                    "License: MIT Open-Source Software (100% offline IME engine, zero telemetry)\r\n\r\n" +
                    "Crafted for Hong Kong typists and longtime KeyKey fans:\r\n" +
                    "• Smart Cantonese: NewYale multi-habit (default), Yale, Sidney Lau, EduHK, and LSHK Jyutping (last) with configurable Space key (send candidate or next page).\r\n" +
                    "• RelaxHK Cantonese (鬆馳耶魯): Bundled Keith Li's personal Yale-derived Cantonese .cin with relaxed spelling tolerance accepting common lazy-sound (懶音) variants.\r\n" +
                    "• NewYale Cantonese (新耶魯): Bundled multi-habit Hong Kong Cantonese single-character .cin uniting Yale, Sidney Lau, traditional HK personal/place-name spellings, EduHK, Guangdong, and Jyutping (lowest priority).\r\n" +
                    "• Hong Kong Quick 5 & Cangjie 5, classic KeyKey Quick 3 & Cangjie 3, and 5-Stroke.\r\n" +
                    "• Authentic Generic .cin table support: double-click any valid .cin file in Explorer to import.\r\n" +
                    "• Classic Associated Phrases, Reverse Lookup, Symbol Picker, Hanyu Pinyin (Traditional), and Smart Bopomofo Phonetic.\r\n\r\n" +
                    "Open-Source Lexicon & Corpus Attributions (see THIRD_PARTY_NOTICES.md):\r\n" +
                    "• RelaxHK Cantonese .cin (Keith Li, MIT) · NewYale Cantonese .cin (Keith Li, MIT / CC-BY-4.0) · Rime Cantonese / CanCLID (CC-BY-4.0) · YuetYam Cantonese & 5-Stroke (CC0-1.0)\r\n" +
                    "• Jackchows Cangjie 5 Hong Kong (MIT) · OpenVanilla Cangjie/Quick 3 & BPMF (MIT)\r\n" +
                    "• Unicode 16.0.0 Unihan (Unicode-3.0) · McBopomofo (MIT) · OpenFormosa / ChiaKey-Lexicon (CC0-1.0 / CC-BY-4.0) · OpenCC (Apache-2.0)");

                _grpIm.Text = T("選擇您的預設主要輸入法（可隨時在偏好設定新增或切換）", "选择您的默认主要输入法（可随时在偏好设置新增或切换）", "Choose Your Default Primary Input Method");
                _rbNewYale.Text = T("智慧粵語：新耶魯（跨習慣，推薦）", "智慧粤语：新耶鲁（跨习惯，推荐）", "Smart Cantonese: NewYale (Recommended)");
                _rbYale.Text = T("智慧粵語：傳統耶魯 (Yale)", "智慧粤语：传统耶鲁 (Yale)", "Smart Cantonese: Classic Yale");
                _rbRelaxHk.Text = T("鬆馳耶魯 (RelaxHK .cin)", "松驰耶鲁 (RelaxHK .cin)", "RelaxHK Cantonese (.cin)");
                _rbQuick3.Text = T("速成三代（經典 KeyKey）", "速成三代（经典 KeyKey）", "Quick 3 (Classic KeyKey)");
                _rbCj3.Text = T("倉頡三代（經典 KeyKey）", "仓颉三代（经典 KeyKey）", "Cangjie 3 (Classic KeyKey)");
                _rbQuick5.Text = T("速成五代（香港，預設常用字置頂）", "速成五代（香港，默认常用字置顶）", "Quick 5 (HK, MRU enabled)");
                _rbCj5.Text = T("倉頡五代（香港字形）", "仓颉五代（香港字形）", "Cangjie 5 (HK glyphs)");
                _rbBlendedMixed.Text = T("混合輸入（倉頡＋粵語＋英譯）", "混合输入（仓颉＋粤语＋英译）", "Mixed (Cangjie + Cantonese + EN)");
                _rbStroke5.Text = T("五筆畫（hspnz / wsadz / jkluio）", "五笔画（hspnz / wsadz / jkluio）", "5-Stroke (hspnz / wsadz / jkluio)");
                _rbBpmf.Text = T("好打注音 (Smart Phonetic)", "好打注音 (Smart Phonetic)", "Smart Bopomofo Phonetic");
                _rbHanyuPinyin.Text = T("漢語拼音（普通話繁體）", "汉语拼音（普通话繁体）", "Hanyu Pinyin (Traditional)");
                _rbJyutping.Text = T("智慧粵語：香港粵拼 (Jyutping)", "智慧粤语：香港粤拼 (Jyutping)", "Smart Cantonese: LSHK Jyutping");

                _grpTheme.Text = T("候選字視窗配色風格", "候选字窗口配色风格", "Candidate Window Theme");
                _rbThemeAuto.Text = T("Windows 11 自動深淺色 (Fluent Auto)", "Windows 11 自动深浅色 (Fluent Auto)", "Windows 11 Auto Light/Dark (Fluent)");
                _rbThemeClassic.Text = T("經典 KeyKey 紫黑主題 (Classic Purple)", "经典 KeyKey 紫黑主题 (Classic Purple)", "Classic KeyKey Purple Dark");

                _grpCin.Text = T("（可選）立即匯入您的自訂 .cin 表格", "（可选）立即导入您的自定义 .cin 码表", "(Optional) Pre-Import Your Custom .cin Table");
                _btnBrowseCin.Text = T("選擇 .cin 檔案...", "选择 .cin 文件...", "Browse .cin...");

                _lblProgressMsg.Text = (_isExistingInstall || _wasUpgrade)
                    ? T(
                        "正在升級 KeyKey 輸入法引擎，請於系統提示按「是」...",
                        "正在升级 KeyKey 输入法引擎，请在系统提示按“是”...",
                        "Upgrading KeyKey IME engine (please approve the Windows prompt)...")
                    : T(
                        "正在安裝 KeyKey，請於系統提示按「是」...",
                        "正在安装 KeyKey，请在系统提示按“是”...",
                        "Installing KeyKey (please approve the Windows prompt)...");

                _lblFinishTitle.Text = _wasUpgrade
                    ? T("升級完成！請重新啟動 Windows 以讓 KeyKey v" + ReleaseVersion + " 正常運作。", "升级完成！请重新启动 Windows 以让 KeyKey v" + ReleaseVersion + " 正常运作。", "Upgrade Complete! Please reboot Windows for KeyKey v" + ReleaseVersion + " to operate properly.")
                    : T("安裝完成！請重新啟動 Windows 以讓 KeyKey 正常運作。", "安装完成！请重新启动 Windows 以让 KeyKey 正常运作。", "Installation Complete! Please reboot Windows for KeyKey to operate properly.");
                _lblRebootNotice.Text = T(
                    "重要提示：本版本安裝／升級後需要重新啟動 Windows，以確保所有系統視窗與應用程式載入新版 KeyKeyWin 引擎並正常運作。",
                    "重要提示：本版本安装／升级后需要重新启动 Windows，以确保所有系统窗口与应用程序加载新版 KeyKeyWin 引擎并正常运作。",
                    "Important: Please reboot Windows after installing or upgrading so every app loads the new KeyKeyWin engine and operates properly.");
                if (_staleLoadedApps != null && _staleLoadedApps.Count > 0)
                {
                    string appList = FormatStaleAppsSummary(_staleLoadedApps, _lang);
                    _lblRebootNotice.Text += T(
                        "\n目前仍載入舊版 KeyKey DLL 的開啟中程式：" + appList + "（請關閉重開上述程式或重新啟動 Windows 才會套用新版；新開啟的程式如記事本可立即使用新版）。",
                        "\n当前仍加载旧版 KeyKey DLL 的已打开程序：" + appList + "（请关闭重开上述程序或重新启动 Windows 才会应用新版；新打开的程序如记事本可立即使用新版）。",
                        "\nStill holding the previous KeyKey DLL: " + appList + " (close and reopen those apps or reboot Windows to load the new engine; newly launched apps such as a fresh Notepad use it immediately).");
                }
                _lblFinishGuide.Text = T(
                    "快速上手：\n" +
                    "• 重新啟動電腦後按 Win + Space 切換至「KeyKey」，工作列會顯示輸入模式圖示（粵／鬆／耶／速／倉／筆／拼／注）\n" +
                    "• 點按浮動列 [中/英] 切換中英 · 點按 [半/全] 切換全／半形 · 按 Ctrl + \\ 切換模組\n" +
                    "• 任何時候在檔案總管雙擊有效的 .cin 檔案即可匯入自訂輸入法表格",
                    "快速上手：\n" +
                    "• 重新启动电脑后按 Win + Space 切换至“KeyKey”，任务栏会显示输入模式图标（粤／松／耶／速／仓／笔／拼／注）\n" +
                    "• 点按浮动栏 [中/英] 切换中英 · 点按 [半/全] 切换全／半角 · 按 Ctrl + \\ 切换模块\n" +
                    "• 任何时候在资源管理器双击有效的 .cin 文件即可导入自定义输入法码表",
                    "Quick Start:\n" +
                    "• After rebooting Windows, press Win + Space to select 'KeyKey' (taskbar shows live mode glyph)\n" +
                    "• Click [中/英] for Chinese/English · Click [半/全] for Full/Half-width · Press Ctrl + \\ to cycle IMs\n" +
                    "• Double-click any valid .cin file in Windows Explorer anytime to import custom tables");
                _grpSandbox.Text = T("（選用）試打預覽區（建議重新啟動 Windows 後正常使用）", "（可选）试打预览区（建议重新启动 Windows 后正常使用）", "(Optional) Typing Preview (reboot Windows recommended for full operation)");
                _chkOpenPrefs.Text = T("完成後開啟 KeyKey 偏好設定", "完成后打开 KeyKey 偏好设置", "Open KeyKey Preferences after closing Setup");

                _btnCustomize.Text = T("自訂設定...", "自定义设置...", "Customize Settings...");
                _btnBack.Text = T("上一步", "上一步", "Back");
                _btnCancel.Text = T("取消", "取消", "Cancel");
                UpdateAuthorCreditLink(_lnkWelcomeCredit);
                UpdateAuthorCreditLink(_lnkFinishCredit);
                UpdateButtonsForStep();
                WinFormsDpiHelper.FitComboBoxWidth(_cmbLang, _scale, 148, 260, Font);
                PerformLayout();
            }

            private void ShowStep(int step)
            {
                _step = step;
                _stepWelcome.Visible = (step == 0);
                _stepPersonalize.Visible = (step == 1);
                _stepProgress.Visible = (step == 2);
                _stepFinish.Visible = (step == 3);
                _cmbLang.Enabled = (step < 2);
                UpdateAuthorCreditLink(_lnkWelcomeCredit);
                UpdateAuthorCreditLink(_lnkFinishCredit);
                UpdateButtonsForStep();
                if (step == 3)
                {
                    if (!_testDpiScale.HasValue && IsHandleCreated && Visible)
                    {
                        if (WindowState == FormWindowState.Minimized)
                        {
                            WindowState = FormWindowState.Normal;
                        }
                        bool prevTop = TopMost;
                        TopMost = true;
                        BringToFront();
                        Activate();
                        TopMost = prevTop;
                        _txtSandbox.Focus();
                    }
                }
            }

            private void UpdateButtonsForStep()
            {
                bool blocked = (_step == 0 && IsBlockedByArchMismatch());
                _btnCustomize.Visible = (_step == 0 && _isExistingInstall);
                _btnCustomize.Enabled = !_installing && !blocked;
                _btnBack.Visible = (_step == 1);
                _btnCancel.Visible = (_step < 3);
                _btnCancel.Enabled = !_installing;
                _btnNext.Enabled = !_installing && !blocked;
                if (_step == 0)
                {
                    if (IsSameVersionReinstall())
                        _btnNext.Text = T("重新安裝", "重新安装", "Reinstall Now");
                    else if (_isExistingInstall)
                        _btnNext.Text = T("立即升級", "立即升级", "Upgrade Now");
                    else
                        _btnNext.Text = T("下一步 >", "下一步 >", "Next >");
                }
                else if (_step == 1)
                {
                    if (IsSameVersionReinstall())
                        _btnNext.Text = T("重新安裝", "重新安装", "Reinstall Now");
                    else if (_isExistingInstall)
                        _btnNext.Text = T("立即升級", "立即升级", "Upgrade Now");
                    else
                        _btnNext.Text = T("立即安裝", "立即安装", "Install Now");
                }
                else if (_step == 2)
                {
                    if (IsSameVersionReinstall())
                        _btnNext.Text = T("重新安裝中...", "重新安装中...", "Reinstalling...");
                    else if (_isExistingInstall || _wasUpgrade)
                        _btnNext.Text = T("升級中...", "升级中...", "Upgrading...");
                    else
                        _btnNext.Text = T("安裝中...", "安装中...", "Installing...");
                }
                else
                {
                    _btnNext.Text = T("完成", "完成", "Finish");
                }
            }

            private async void OnNextClicked(object sender, EventArgs e)
            {
                if (_step == 0)
                {
                    if (IsBlockedByArchMismatch())
                    {
                        return;
                    }
                    if (_isExistingInstall)
                    {
                        _installOriginStep = 0;
                        await PerformInstallAsync();
                        return;
                    }
                    ShowStep(1);
                    return;
                }
                if (_step == 1)
                {
                    _installOriginStep = 1;
                    await PerformInstallAsync();
                    return;
                }
                if (_step == 3)
                {
                    if (_chkOpenPrefs.Checked)
                    {
                        string prefExe = ResolveInstalledPreferencesExe(_installDir);
                        if (!string.IsNullOrEmpty(prefExe) && File.Exists(prefExe))
                        {
                            try
                            {
                                Process.Start(new ProcessStartInfo
                                {
                                    FileName = prefExe,
                                    WorkingDirectory = Path.GetDirectoryName(prefExe) ?? _installDir,
                                    UseShellExecute = true
                                });
                            }
                            catch { }
                        }
                    }
                    Close();
                }
            }

            internal bool IsUpgradeModeActiveForTest()
            {
                return _isExistingInstall;
            }

            internal bool IsCustomizeButtonVisibleForTest()
            {
                return _btnCustomize != null && _btnCustomize.Visible;
            }

            internal void SetUpgradeModeForTest(bool isUpgrade)
            {
                _isExistingInstall = isUpgrade;
                _wasUpgrade = isUpgrade;
                ApplyLocalization();
            }

            internal bool IsSandboxMultilineAcceptsReturnForTest()
            {
                return _txtSandbox != null && _txtSandbox.Multiline && _txtSandbox.AcceptsReturn;
            }

            internal void VerifyAllStepsLayoutForTest()
            {
                Action<string> verifySteps = (tag) =>
                {
                    string scaleStr = _scale.ToString("0.00", CultureInfo.InvariantCulture);
                    for (int step = 0; step <= 3; ++step)
                    {
                        _isExistingInstall = false;
                        _installedVersion = "";
                        _wasUpgrade = false;
                        ApplyLocalization();
                        if (_cmbLang == null || _cmbLang.Items.Count < 1 ||
                            !(_cmbLang.Items[0] is KeyValuePair<string, string>) ||
                            !string.Equals(((KeyValuePair<string, string>)_cmbLang.Items[0]).Key, "zh-HK", StringComparison.Ordinal) ||
                            !string.Equals(((KeyValuePair<string, string>)_cmbLang.Items[0]).Value, "繁體中文", StringComparison.Ordinal))
                        {
                            throw new Exception("SetupWizardForm Traditional Chinese UI language label must be exact '繁體中文' for key 'zh-HK'.");
                        }
                        if (_lnkWelcomeCredit == null || _lnkWelcomeCredit.Text.IndexOf("Keith Li", StringComparison.Ordinal) < 0 ||
                            _lnkWelcomeCredit.Text.IndexOf("linkedin.com", StringComparison.OrdinalIgnoreCase) >= 0 ||
                            _lnkWelcomeCredit.Links.Count != 2 ||
                            !string.Equals(_lnkWelcomeCredit.Text.Substring(_lnkWelcomeCredit.Links[0].Start, _lnkWelcomeCredit.Links[0].Length), "LinkedIn", StringComparison.Ordinal) ||
                            !string.Equals(_lnkWelcomeCredit.Links[0].LinkData as string, "https://www.linkedin.com/in/keithlihk/", StringComparison.Ordinal) ||
                            !string.Equals(_lnkWelcomeCredit.Text.Substring(_lnkWelcomeCredit.Links[1].Start, _lnkWelcomeCredit.Links[1].Length), "keithli.com", StringComparison.Ordinal) ||
                            !string.Equals(_lnkWelcomeCredit.Links[1].LinkData as string, "https://keithli.com/", StringComparison.Ordinal) ||
                            _lnkFinishCredit == null || _lnkFinishCredit.Text.IndexOf("Keith Li", StringComparison.Ordinal) < 0 ||
                            _lnkFinishCredit.Text.IndexOf("linkedin.com", StringComparison.OrdinalIgnoreCase) >= 0 ||
                            _lnkFinishCredit.Links.Count != 2)
                        {
                            throw new Exception("SetupWizardForm Keith Li author credit LinkLabels missing or misconfigured at lang=" + _lang);
                        }
                        if (_lblFinishGuide == null ||
                            _lblFinishGuide.Text.IndexOf("\u4E00\u9EDE\u901A", StringComparison.Ordinal) >= 0 ||
                            _lblFinishGuide.Text.IndexOf("\u4E00\u70B9\u901A", StringComparison.Ordinal) >= 0 ||
                            _lblFinishGuide.Text.IndexOf("One-Key", StringComparison.OrdinalIgnoreCase) >= 0 ||
                            _lblFinishGuide.Text.IndexOf("\u55AE\u64CA Shift", StringComparison.Ordinal) >= 0 ||
                            _lblFinishGuide.Text.IndexOf("\u5355\u51FB Shift", StringComparison.Ordinal) >= 0 ||
                            _lblFinishGuide.Text.IndexOf("Tap Shift", StringComparison.OrdinalIgnoreCase) >= 0 ||
                            _lblFinishGuide.Text.IndexOf("Shift + Space", StringComparison.OrdinalIgnoreCase) >= 0)
                        {
                            throw new Exception("SetupWizardForm Quick Start must not advertise disabled-by-default One-Key, Shift toggle, or Shift+Space shortcut at lang=" + _lang);
                        }
                        if (_lblRebootNotice == null || string.IsNullOrWhiteSpace(_lblRebootNotice.Text) ||
                            _lblWelcomeLead == null ||
                            _lblWelcomeLead.Text.IndexOf("no reboot", StringComparison.OrdinalIgnoreCase) >= 0 ||
                            _lblWelcomeLead.Text.IndexOf("\u7121\u9700\u91CD\u65B0\u958B\u6A5F", StringComparison.Ordinal) >= 0)
                        {
                            throw new Exception("SetupWizardForm reboot notice missing or contradicted at lang=" + _lang);
                        }
                        ShowStep(step);
                        if (step == 3 && !_lblRebootNotice.Visible)
                        {
                            throw new Exception("SetupWizardForm _lblRebootNotice must be visible on Step 3 at lang=" + _lang);
                        }
                        PerformLayout();
                        Application.DoEvents();
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            this,
                            "SetupWizardForm[" + _lang + "," + tag + ",step=" + step + ",scale=" + scaleStr + "]",
                            _scale);
                    }
                    // Verify Upgrade mode (1.0.2 -> ReleaseVersion) on Step 0, Step 2, and Step 3
                    _isExistingInstall = true;
                    _installedVersion = "1.0.2";
                    _wasUpgrade = true;
                    ApplyLocalization();
                    foreach (int upgStep in new[] { 0, 2, 3 })
                    {
                        ShowStep(upgStep);
                        PerformLayout();
                        Application.DoEvents();
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            this,
                            "SetupWizardForm[" + _lang + "," + tag + ",step=" + upgStep + "-upgrade,scale=" + scaleStr + "]",
                            _scale);
                    }
                    // Verify Step 3 Finish Upgrade with 10 stale-DLL apps (5 shown + overflow suffix, no clipping at 1.0x..2.0x)
                    if (!string.IsNullOrEmpty(FormatStaleAppsSummary(null, _lang)) ||
                        FormatStaleAppsSummary(new[] { "a", "b", "c", "d", "e" }, _lang).IndexOf("+", StringComparison.Ordinal) >= 0)
                    {
                        throw new Exception("FormatStaleAppsSummary formatting regression at lang=" + _lang);
                    }
                    _staleLoadedApps = new List<string>
                    {
                        "Antigravity", "ChatGPT", "chrome", "conhost", "Docker Desktop",
                        "explorer", "FilmoraTray", "msedgewebview2", "msrdc", "ProtonVPN.Client"
                    };
                    ApplyLocalization();
                    string expectedOverflow = T("等共 10 個程式", "等共 10 个程序", "(+5 more)");
                    if (_lblRebootNotice.Text.IndexOf(expectedOverflow, StringComparison.Ordinal) < 0)
                    {
                        throw new Exception("SetupWizardForm stale-apps notice missing overflow marker '" + expectedOverflow + "' at lang=" + _lang);
                    }
                    ShowStep(3);
                    PerformLayout();
                    Application.DoEvents();
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "SetupWizardForm[" + _lang + "," + tag + ",step=3-stale-apps,scale=" + scaleStr + "]",
                        _scale);
                    _staleLoadedApps = null;

                    // Verify Same-version Reinstall mode on Step 0 and Step 1 (Customize Settings -> Reinstall Now)
                    _installedVersion = ReleaseVersion;
                    ApplyLocalization();
                    foreach (int reStep in new[] { 0, 1 })
                    {
                        ShowStep(reStep);
                        PerformLayout();
                        Application.DoEvents();
                        string expectedReinstallBtn = T("重新安裝", "重新安装", "Reinstall Now");
                        if (!string.Equals(_btnNext.Text, expectedReinstallBtn, StringComparison.Ordinal))
                        {
                            throw new Exception("SetupWizardForm same-version reinstall step " + reStep + " button text mismatch: got '" + _btnNext.Text + "', expected '" + expectedReinstallBtn + "'.");
                        }
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            this,
                            "SetupWizardForm[" + _lang + "," + tag + ",step=" + reStep + "-reinstall,scale=" + scaleStr + "]",
                            _scale);
                    }

                    _isExistingInstall = false;
                    _installedVersion = "";
                    _wasUpgrade = false;
                    ApplyLocalization();
                };

                try
                {
                    WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                    verifySteps("init");

                    // Regression test for DpiFontBag value-equality collisions:
                    // _lblProgressMsg (10.5pt @ 2.0x = 28px) == _txtSandbox (12.0pt @ 1.75x = 28px)
                    if (_testDpiScale.HasValue && Math.Abs(_testDpiScale.Value - 1.75f) < 0.01f)
                    {
                        WinFormsDpiHelper.RescaleFormForTest(this, 1.75f, 2.0f, ref _scale, _fonts, 0, 0, () =>
                        {
                            RefreshBannerEmblem();
                            WinFormsDpiHelper.FitComboBoxWidth(_cmbLang, _scale, 148, 260, Font);
                        });
                        Application.DoEvents();
                        if (Math.Abs(_lblProgressMsg.Font.Size - 28.0f) >= 0.05f || Math.Abs(_txtSandbox.Font.Size - 32.0f) >= 0.05f)
                        {
                            throw new Exception("SetupWizardForm 1.75x->2.0x font rescale mismatch: progress=" + _lblProgressMsg.Font.Size + "px, sandbox=" + _txtSandbox.Font.Size + "px");
                        }
                        verifySteps("rescale200");

                        WinFormsDpiHelper.RescaleFormForTest(this, 2.0f, 1.0f, ref _scale, _fonts, 0, 0, () =>
                        {
                            RefreshBannerEmblem();
                            WinFormsDpiHelper.FitComboBoxWidth(_cmbLang, _scale, 148, 260, Font);
                        });
                        Application.DoEvents();
                        if (Math.Abs(_lblProgressMsg.Font.Size - 14.0f) >= 0.05f || Math.Abs(_txtSandbox.Font.Size - 16.0f) >= 0.05f)
                        {
                            throw new Exception("SetupWizardForm 2.0x->1.0x font round-trip mismatch: progress=" + _lblProgressMsg.Font.Size + "px, sandbox=" + _txtSandbox.Font.Size + "px");
                        }
                        verifySteps("roundTrip100");
                    }
                }
                finally
                {
                    _staleLoadedApps = null;
                    Hide();
                }
            }

            internal void VerifyArm64NoticeStep0ForTest(string tag, bool expectNoticeVisible, bool expectNextEnabled)
            {
                try
                {
                    WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                    ShowStep(0);
                    PerformLayout();
                    Application.DoEvents();
                    if (_lblArm64Notice == null || _lblArm64Notice.Visible != expectNoticeVisible)
                        throw new Exception("SetupWizardForm[" + _lang + "," + tag + "] _lblArm64Notice.Visible mismatch: got " + (_lblArm64Notice != null && _lblArm64Notice.Visible));
                    if (_btnNext.Enabled != expectNextEnabled)
                        throw new Exception("SetupWizardForm[" + _lang + "," + tag + "] _btnNext.Enabled mismatch: got " + _btnNext.Enabled + ", expected " + expectNextEnabled);
                    if (!expectNextEnabled && _btnCustomize.Enabled)
                        throw new Exception("SetupWizardForm[" + _lang + "," + tag + "] _btnCustomize must be disabled when architecture-blocked.");
                    if (expectNoticeVisible && string.IsNullOrWhiteSpace(_lblArm64Notice.Text))
                        throw new Exception("SetupWizardForm[" + _lang + "," + tag + "] _lblArm64Notice text is empty.");
                    string scaleStr = _scale.ToString("0.00", CultureInfo.InvariantCulture);
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "SetupWizardForm[" + _lang + "," + tag + ",step=0,scale=" + scaleStr + "]",
                        _scale);
                }
                finally
                {
                    Hide();
                }
            }

            public void DumpStep0PngForTest(string outDir, string fileName)
            {
                Directory.CreateDirectory(outDir);
                try
                {
                    WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                    ShowStep(0);
                    PerformLayout();
                    Application.DoEvents();
                    using (var bmp = new Bitmap(Width, Height))
                    {
                        DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                        bmp.Save(Path.Combine(outDir, fileName), System.Drawing.Imaging.ImageFormat.Png);
                    }
                }
                finally
                {
                    Hide();
                }
            }

            public void DumpUiAuditPngsForTest(string outDir, string tag)
            {
                Directory.CreateDirectory(outDir);
                try
                {
                    WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                    int[] steps = new[] { 0, 1, 3 };
                    string[] names = new[] { "step0_welcome", "step1_personalize", "step3_finish" };
                    for (int i = 0; i < steps.Length; ++i)
                    {
                        ShowStep(steps[i]);
                        PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(Width, Height))
                        {
                            DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                            bmp.Save(Path.Combine(outDir, "setup_" + tag + "_150_" + names[i] + ".png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }

                    // Also dump Upgrade Mode Step 0 (1-click Upgrade Now) & Step 3 Finish Upgrade at 150% DPI
                    _isExistingInstall = true;
                    _installedVersion = "1.0.2";
                    _wasUpgrade = true;
                    ApplyLocalization();
                    int[] upgSteps = new[] { 0, 3 };
                    string[] upgNames = new[] { "step0_upgrade", "step3_finish_upgrade" };
                    for (int i = 0; i < upgSteps.Length; ++i)
                    {
                        ShowStep(upgSteps[i]);
                        PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(Width, Height))
                        {
                            DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                            bmp.Save(Path.Combine(outDir, "setup_" + tag + "_150_" + upgNames[i] + ".png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    _isExistingInstall = false;
                    _installedVersion = "";
                    _wasUpgrade = false;
                    ApplyLocalization();
                }
                finally
                {
                    Hide();
                }
            }

            protected override void OnFormClosing(FormClosingEventArgs e)
            {
                if (_installing && e.CloseReason == CloseReason.UserClosing)
                {
                    e.Cancel = true;
                    return;
                }
                base.OnFormClosing(e);
            }

            private async Task PerformInstallAsync()
            {
                string customCin = (_txtCinPath.Text ?? "").Trim();
                if (!string.IsNullOrEmpty(customCin))
                {
                    string cinErr;
                    if (!ValidateCinFile(customCin, out cinErr))
                    {
                        MessageBox.Show(
                            this,
                            T("自訂 .cin 表格驗證失敗：", "自定义 .cin 码表验证失败：", "Custom .cin table validation failed:") + "\n\n" + cinErr,
                            Text,
                            MessageBoxButtons.OK,
                            MessageBoxIcon.Warning);
                        return;
                    }
                }

                _installing = true;
                _wasUpgrade = _isExistingInstall || HasExistingInstallation();
                ApplyLocalization();
                ShowStep(2);

                string primaryIm;
                string cantoScheme;
                string themeMode;
                ResolveSelectedPersonalization(out primaryIm, out cantoScheme, out themeMode);
                string userCfgDir = !string.IsNullOrWhiteSpace(_callerAppData) ? Path.Combine(_callerAppData, "KeyKey") : null;

                string errDetail = "";
                List<string> detectedStaleApps = null;
                int rc = await Task.Run(() =>
                {
                    string procSid = "";
                    try { procSid = WindowsIdentity.GetCurrent().User.Value; } catch { }
                    bool isWizardTargetCurrentUser = string.IsNullOrWhiteSpace(_callerSid) ||
                        string.Equals(_callerSid, procSid, StringComparison.OrdinalIgnoreCase);

                    // On upgrade, pre-evict loaded DLLs before elevation (WITHOUT ILOT_UNINSTALL, so input.dll's
                    // process-static GUID_TFCAT_TIP_KEYBOARD cache is never primed before elevated registration);
                    // if UAC is cancelled or install fails, restore the active KeyKey session cleanly.
                    TipSessionSnapshot preSnap = null;
                    if (isWizardTargetCurrentUser && _wasUpgrade)
                    {
                        try { preSnap = TsfHotSwapInterop.PreEvictLoadedKeyKeyRuntime(userCfgDir); } catch { }
                    }

                    // Run elevated installation FIRST so canceling UAC never mutates %APPDATA%\KeyKey and
                    // TsfHotSwapInterop.InstallMachinePackage sets AppContainer ACLs + Low-IL inheritance before creating plists.
                    int workerRc = LaunchElevatedInstall(_installDir, _callerSid, _callerAppData, isWizardTargetCurrentUser, out errDetail);
                    if (workerRc != 0)
                    {
                        if (isWizardTargetCurrentUser)
                        {
                            try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                        }
                        return workerRc;
                    }

                    if (!string.IsNullOrWhiteSpace(userCfgDir))
                    {
                        try
                        {
                            string importedId;
                            ApplyUserPersonalization(userCfgDir, _lang, primaryIm, cantoScheme, themeMode, customCin, out importedId);
                        }
                        catch (Exception ex)
                        {
                            errDetail = ex.Message;
                            if (isWizardTargetCurrentUser)
                            {
                                try { TsfHotSwapInterop.RestorePreEvictedSession(preSnap); } catch { }
                            }
                            return 1;
                        }
                    }

                    if (isWizardTargetCurrentUser)
                    {
                        string enableErr;
                        if (!EnableUserTipInLiveSession(preSnap, userCfgDir, out enableErr, true))
                        {
                            errDetail = enableErr;
                            return 1;
                        }
                        StartInstalledUiHostIfNonAdmin(_installDir);
                    }
                    detectedStaleApps = DetectAppsHoldingStaleKeyKeyRuntime(_installDir);
                    return 0;
                });

                _installing = false;
                if (rc == 1223)
                {
                    ShowStep(_installOriginStep);
                    return;
                }
                if (rc != 0)
                {
                    MessageBox.Show(
                        this,
                        T("安裝失敗：", "安装失败：", "Installation failed:") + "\n\n" + errDetail,
                        Text,
                        MessageBoxButtons.OK,
                        MessageBoxIcon.Error);
                    ShowStep(_installOriginStep);
                    return;
                }

                _staleLoadedApps = detectedStaleApps;
                CompletedSuccessfully = true;
                ApplyLocalization();
                ShowStep(3);
            }

            protected override void Dispose(bool disposing)
            {
                base.Dispose(disposing);
                if (disposing)
                {
                    if (_heroEmblem != null) { _heroEmblem.Dispose(); _heroEmblem = null; }
                    if (_appIcon != null) { _appIcon.Dispose(); _appIcon = null; }
                    _fonts.Dispose();
                }
            }
        }
    }
}
