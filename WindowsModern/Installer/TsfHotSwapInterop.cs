//
// TsfHotSwapInterop.cs
// Canonical Single Source of Truth (SSOT) for Windows 11 TSF live hot-swap,
// cross-session / AppContainer eviction signaling, and atomic Admin-ACL directory creation.
// Pure .NET Framework 4.8 BCL (mscorlib + System) so it compiles identically in:
//   - KeyKeyWin-Setup-*.exe (csc.exe)
//   - KeyKeyUninstall.exe (csc.exe)
//   - Install-KeyKeyWin.ps1 / Uninstall-KeyKeyWin.ps1 (PowerShell Add-Type -Path)
// KeyKeyWin created by Keith Li. MIT License.
//

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using Microsoft.Win32;

namespace KeyKeyWinNative
{
    public static class InputTipInterop
    {
        [DllImport("input.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        public static extern bool InstallLayoutOrTip(string psz, uint dwFlags);

        [DllImport("input.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        public static extern bool InstallLayoutOrTipUserReg(
            string pszUserReg,
            string pszSystemReg,
            string pszSoftwareReg,
            string psz,
            uint dwFlags);
    }

    public static class ShellAssocInterop
    {
        [DllImport("shell32.dll")]
        public static extern void SHChangeNotify(int wEventId, uint uFlags, IntPtr dwItem1, IntPtr dwItem2);
    }

    public static class PendingFileOps
    {
        [DllImport("kernel32.dll", EntryPoint = "MoveFileExW", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool MoveFileExRename(string lpExistingFileName, string lpNewFileName, int dwFlags);

        [DllImport("kernel32.dll", EntryPoint = "MoveFileExW", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern bool MoveFileExDeleteOnReboot(string lpExistingFileName, IntPtr lpNewFileName, int dwFlags);
    }

    public sealed class TargetUserContext
    {
        public string CurrentSid;
        public string Sid;
        public string AppData;
    }

    public sealed class CinAssociationSnapshot
    {
        public int Captured;
        public int KeyExisted;
        public string ProgId = "";
        public int HadContentType;
        public string ContentType = "";
        public int ContentTypeKind = (int)RegistryValueKind.String;
        public int HadPerceivedType;
        public string PerceivedType = "";
        public int PerceivedTypeKind = (int)RegistryValueKind.String;
        public int OpenWithExisted;
    }

    public sealed class RemoveInstallTreeResult
    {
        public int RebootScheduledCount;
        public string QuarantineDir = "";
        public bool InstallDirRemoved = true;
    }

    public sealed class UninstallMachineResult
    {
        public int RebootScheduledCount;
        public string QuarantineDir = "";
        public bool InstallDirRemoved = true;
        public bool UserDataRemoved;
        public string UserDataDir = "";
        public string EffectiveInstallDir = "";
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct TF_INPUTPROCESSORPROFILE
    {
        public uint dwProfileType;
        public ushort langid;
        public Guid clsid;
        public Guid guidProfile;
        public Guid catid;
        public IntPtr hklSubstitute;
        public uint dwCaps;
        public IntPtr hkl;
        public uint dwFlags;
    }

    public sealed class TipSessionSnapshot
    {
        public int ActiveLangId;
        public bool HadHkTip;
        public bool HadTwTip;
        public bool HadGenuineTwProfile;
        public string PreferredLangTag;
        public bool ReleaseTimedOut;
    }

    public static class TsfHotSwapInterop
    {
        public const string TipClsidStr = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C101}";
        public const string TipProfileGuidStr = "{B87C6A12-3D49-4B7E-9A51-7F2B4E91C102}";
        public const string TipId = "0404:" + TipClsidStr + TipProfileGuidStr;
        public const string LegacyTipIdHk = "0C04:" + TipClsidStr + TipProfileGuidStr;
        public const string TipIdHk = LegacyTipIdHk;
        public const string TipIdTw = TipId;
        public const string MsQuickHkTipId = "0404:{531FDEBF-9B4C-4A43-A2AA-960E8FCDC732}{6024B45F-5C54-11D4-B921-0080C882687E}";
        public const string MsBopomofoTwTipId = "0404:{B115690A-EA02-48D5-A231-E3578D2FDF80}{B2F9C502-1742-11D4-9790-0080C882687E}";
        public const string EvictRuntimeEventName = @"Local\KeyKeyWin_EvictRuntimeEvent";
        public const string EvictActiveMarkerFileName = ".keykey_evict_active";

        private static readonly Regex ExperimentalRotatedClsidExactRegex = new Regex(
            @"^\{B87C6A12-3D49-4F52-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\}$",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);
        private static readonly Regex ExperimentalRotatedClsidMatchRegex = new Regex(
            @"\{B87C6A12-3D49-4F52-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\}",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);

        private static readonly Guid ClsidTfInputProcessorProfiles = new Guid("33C53A50-F456-4884-B049-85FD643ECFED");
        private static readonly Guid ClsidKeyKeyTextService = new Guid("B87C6A12-3D49-4B7E-9A51-7F2B4E91C101");
        private static readonly Guid GuidKeyKeyProfile = new Guid("B87C6A12-3D49-4B7E-9A51-7F2B4E91C102");
        private static readonly Guid GuidTfcatTipKeyboard = new Guid("34745C63-B2F0-4784-8B67-5E12C8701A31");

        private static bool IsExperimentalRotatedClsid(string s)
        {
            return !string.IsNullOrWhiteSpace(s) && ExperimentalRotatedClsidExactRegex.IsMatch(s.Trim());
        }

        private static bool ContainsKeyKeyOrExperimentalClsid(string s)
        {
            if (string.IsNullOrEmpty(s)) return false;
            return s.IndexOf(TipClsidStr, StringComparison.OrdinalIgnoreCase) >= 0 ||
                   ExperimentalRotatedClsidMatchRegex.IsMatch(s);
        }

        private const uint TfProfileTypeInputProcessor = 0x0001;
        private const uint TfRipFlagFreeUnusedLibraries = 0x00000001;
        private const uint TfIppmfForSession = 0x20000000;
        private const uint TfIppmfEnableProfile = 0x00000001;
        private const uint TfIppFlagEnabled = 0x00000002;
        private const uint IlotUninstall = 0x00000001;
        private const uint IlotNoApplyToCurrentSession = 0x00000020;
        private const ushort ImageFileMachineArm64 = 0xAA64;

        [DllImport("kernel32.dll", EntryPoint = "GetCurrentProcess", ExactSpelling = true)]
        private static extern IntPtr GetCurrentProcessForArch();

        [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool IsWow64Process2(IntPtr hProcess, out ushort pProcessMachine, out ushort pNativeMachine);

        // Detects true Windows on ARM (ARM64) hardware even when invoked from an x64-emulated
        // .NET Framework 4.8 process where PROCESSOR_ARCHITECTURE reports AMD64.
        public static bool IsHostArm64()
        {
            try
            {
                ushort procMachine;
                ushort nativeMachine;
                if (IsWow64Process2(GetCurrentProcessForArch(), out procMachine, out nativeMachine))
                {
                    return nativeMachine == ImageFileMachineArm64;
                }
            }
            catch (EntryPointNotFoundException)
            {
            }
            catch
            {
            }
            return false;
        }

        // Fail-closed guard for optional ARM64X forwarder sibling DLLs (KeyKeyTSF_arm64.dll + KeyKeyTSF_x64.dll).
        // Standard x64 packages contain neither file (hasArm64Pair = false). Experimental ARM64 packages require
        // both non-empty sibling DLLs and an ARM64 Windows host (ARM64X PE cannot load on standard x64 Windows).
        public static void ValidateOptionalArm64PayloadForHost(string sourceDir, bool isHostArm64, out bool hasArm64Pair)
        {
            hasArm64Pair = false;
            if (string.IsNullOrWhiteSpace(sourceDir))
                throw new ArgumentException("Source directory must not be empty.", "sourceDir");

            string cleanSourceDir = Path.GetFullPath(sourceDir);
            string arm64Dll = Path.Combine(cleanSourceDir, "KeyKeyTSF_arm64.dll");
            string x64Dll = Path.Combine(cleanSourceDir, "KeyKeyTSF_x64.dll");
            bool hasArm64File = File.Exists(arm64Dll);
            bool hasX64File = File.Exists(x64Dll);
            if (!hasArm64File && !hasX64File)
            {
                return;
            }

            if (!hasArm64File || !hasX64File ||
                new FileInfo(arm64Dll).Length <= 0 ||
                new FileInfo(x64Dll).Length <= 0)
            {
                throw new FileNotFoundException(
                    "Incomplete experimental ARM64 package: both KeyKeyTSF_arm64.dll and KeyKeyTSF_x64.dll must be present and non-empty alongside KeyKeyTSF64.dll.");
            }

            if (!isHostArm64)
            {
                throw new PlatformNotSupportedException(
                    "This experimental ARM64 build is for Windows 11 on ARM (ARM64) PCs only and cannot run on standard x64 PCs. Please download the standard x64 KeyKeyWin-Setup installer instead.");
            }

            hasArm64Pair = true;
        }

        [ComImport]
        [Guid("71C6E74C-0F28-11D8-A82A-00065B84435C")]
        [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface ITfInputProcessorProfileMgr
        {
            [PreserveSig]
            int ActivateProfile(uint dwProfileType, ushort langid, ref Guid clsid, ref Guid guidProfile, IntPtr hkl, uint dwFlags);

            [PreserveSig]
            int DeactivateProfile(uint dwProfileType, ushort langid, ref Guid clsid, ref Guid guidProfile, IntPtr hkl, uint dwFlags);

            [PreserveSig]
            int GetProfile(uint dwProfileType, ushort langid, ref Guid clsid, ref Guid guidProfile, IntPtr hkl, out TF_INPUTPROCESSORPROFILE pProfile);

            [PreserveSig]
            int EnumProfiles(ushort langid, out IntPtr ppEnum);

            [PreserveSig]
            int ReleaseInputProcessor(ref Guid rclsid, uint dwFlags);

            [PreserveSig]
            int RegisterProfile(
                ref Guid rclsid,
                ushort langid,
                ref Guid guidProfile,
                [MarshalAs(UnmanagedType.LPWStr)] string pchDesc,
                uint cchDesc,
                [MarshalAs(UnmanagedType.LPWStr)] string pchIconFile,
                uint cchFile,
                uint uIconIndex,
                IntPtr hklsubstitute,
                uint dwPreferredLayout,
                int bEnabledByDefault,
                uint dwFlags);

            [PreserveSig]
            int UnregisterProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile, uint dwFlags);

            [PreserveSig]
            int GetActiveProfile(ref Guid catid, out TF_INPUTPROCESSORPROFILE pProfile);
        }

        [ComImport]
        [Guid("1F02B6C5-7842-4EE6-8A0B-9A24183A95CA")]
        [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface ITfInputProcessorProfiles
        {
            [PreserveSig] int Register(ref Guid rclsid);
            [PreserveSig] int Unregister(ref Guid rclsid);
            [PreserveSig] int AddLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile, [MarshalAs(UnmanagedType.LPWStr)] string pchDesc, uint cchDesc, [MarshalAs(UnmanagedType.LPWStr)] string pchIconFile, uint cchFile, uint uIconIndex);
            [PreserveSig] int RemoveLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile);
            [PreserveSig] int EnumInputProcessorInfo(out IntPtr ppEnum);
            [PreserveSig] int GetDefaultLanguageProfile(ushort langid, ref Guid catid, out Guid pclsid, out Guid pguidProfile);
            [PreserveSig] int SetDefaultLanguageProfile(ushort langid, ref Guid rclsid, ref Guid guidProfiles);
            [PreserveSig] int ActivateLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfiles);
            [PreserveSig] int GetActiveLanguageProfile(ref Guid rclsid, out ushort plangid, out Guid pguidProfile);
            [PreserveSig] int GetLanguageProfileDescription(ref Guid rclsid, ushort langid, ref Guid guidProfile, out IntPtr pbstrProfile);
            [PreserveSig] int GetCurrentLanguage(out ushort plangid);
            [PreserveSig] int ChangeCurrentLanguage(ushort langid);
            [PreserveSig] int GetLanguageList(out IntPtr ppLangId, out uint pulCount);
            [PreserveSig] int EnumLanguageProfiles(ushort langid, out IntPtr ppEnum);
            [PreserveSig] int EnableLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile, int fEnable);
            [PreserveSig] int IsEnabledLanguageProfile(ref Guid rclsid, ushort langid, ref Guid guidProfile, out int pfEnable);
            [PreserveSig] int EnableLanguageProfileByDefault(ref Guid rclsid, ushort langid, ref Guid guidProfile, int fEnable);
            [PreserveSig] int SubstituteKeyboardLayout(ref Guid rclsid, ushort langid, ref Guid guidProfile, IntPtr hKL);
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct SECURITY_ATTRIBUTES
        {
            public int nLength;
            public IntPtr lpSecurityDescriptor;
            public int bInheritHandle;
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool CreateDirectoryW(string lpPathName, ref SECURITY_ATTRIBUTES lpSecurityAttributes);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr CreateFileW(
            string lpFileName,
            uint dwDesiredAccess,
            uint dwShareMode,
            IntPtr lpSecurityAttributes,
            uint dwCreationDisposition,
            uint dwFlagsAndAttributes,
            IntPtr hTemplateFile);

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern IntPtr LocalFree(IntPtr hMem);

        [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool ConvertStringSecurityDescriptorToSecurityDescriptorW(
            string StringSecurityDescriptor,
            uint StringSDRevision,
            out IntPtr SecurityDescriptor,
            IntPtr SecurityDescriptorSize);

        [DllImport("advapi32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool GetSecurityDescriptorSacl(
            IntPtr pSecurityDescriptor,
            out bool lpbSaclPresent,
            out IntPtr pSacl,
            out bool lpbSaclDefaulted);

        [DllImport("advapi32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern uint SetNamedSecurityInfoW(
            string pObjectName,
            int ObjectType,
            uint SecurityInfo,
            IntPtr psidOwner,
            IntPtr psidGroup,
            IntPtr pDacl,
            IntPtr pSacl);

        [DllImport("advapi32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern uint GetNamedSecurityInfoW(
            string pObjectName,
            int ObjectType,
            uint SecurityInfo,
            IntPtr ppsidOwner,
            IntPtr ppsidGroup,
            IntPtr ppDacl,
            IntPtr ppSacl,
            out IntPtr ppSecurityDescriptor);

        [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool ConvertSecurityDescriptorToStringSecurityDescriptorW(
            IntPtr SecurityDescriptor,
            uint RequestedStringSDRevision,
            uint SecurityInformation,
            out IntPtr StringSecurityDescriptor,
            IntPtr StringSecurityDescriptorLen);

        private const int SeFileObject = 1;
        private const uint LabelSecurityInformation = 0x00000010u;
        private const uint SddlRevision1 = 1u;

        public static void CloseNativeHandle(IntPtr handle)
        {
            if (handle != IntPtr.Zero && handle != new IntPtr(-1))
            {
                try { CloseHandle(handle); } catch { }
            }
        }

        public static string ReadSddl(string path, uint secInfo)
        {
            if (string.IsNullOrWhiteSpace(path)) return "";
            IntPtr sd = IntPtr.Zero;
            if (GetNamedSecurityInfoW(path, SeFileObject, secInfo, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, out sd) != 0 ||
                sd == IntPtr.Zero)
            {
                return "";
            }
            try
            {
                IntPtr pStr = IntPtr.Zero;
                if (!ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SddlRevision1, secInfo, out pStr, IntPtr.Zero) ||
                    pStr == IntPtr.Zero)
                {
                    return "";
                }
                try
                {
                    return Marshal.PtrToStringUni(pStr) ?? "";
                }
                finally
                {
                    LocalFree(pStr);
                }
            }
            finally
            {
                LocalFree(sd);
            }
        }

        public static void SetMandatoryIntegrityLabel(string path, string sddlSacl)
        {
            if (string.IsNullOrWhiteSpace(path))
                throw new ArgumentException("Target path must not be empty.", "path");
            if (string.IsNullOrWhiteSpace(sddlSacl))
                throw new ArgumentException("SDDL label string must not be empty.", "sddlSacl");

            IntPtr pSd = IntPtr.Zero;
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddlSacl, SddlRevision1, out pSd, IntPtr.Zero) ||
                pSd == IntPtr.Zero)
            {
                int err = Marshal.GetLastWin32Error();
                throw new InvalidOperationException("Failed to parse SDDL mandatory label '" + sddlSacl + "' (Win32 " + err + ").");
            }
            try
            {
                bool saclPresent;
                IntPtr pSacl;
                bool saclDefaulted;
                if (!GetSecurityDescriptorSacl(pSd, out saclPresent, out pSacl, out saclDefaulted) ||
                    !saclPresent || pSacl == IntPtr.Zero)
                {
                    int err = Marshal.GetLastWin32Error();
                    throw new InvalidOperationException("Failed to extract SACL from SDDL '" + sddlSacl + "' (Win32 " + err + ").");
                }
                uint status = SetNamedSecurityInfoW(
                    path,
                    SeFileObject,
                    LabelSecurityInformation,
                    IntPtr.Zero,
                    IntPtr.Zero,
                    IntPtr.Zero,
                    pSacl);
                if (status != 0)
                {
                    throw new InvalidOperationException(
                        "SetNamedSecurityInfoW failed setting mandatory label '" + sddlSacl + "' on '" + path + "' (Win32 " + status + ").");
                }
            }
            finally
            {
                LocalFree(pSd);
            }
        }

        [DllImport("kernel32.dll", EntryPoint = "MoveFileExW", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool MoveFileExRename(string lpExistingFileName, string lpNewFileName, int dwFlags);

        [DllImport("kernel32.dll", EntryPoint = "MoveFileExW", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool MoveFileExDeleteOnReboot(string lpExistingFileName, IntPtr lpNewFileName, int dwFlags);

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern uint GetCurrentProcessId();

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern bool ProcessIdToSessionId(uint dwProcessId, out uint pSessionId);

        [DllImport("input.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern bool InstallLayoutOrTip(string psz, uint dwFlags);

        [DllImport("input.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern bool InstallLayoutOrTipUserReg(
            string pszUserReg,
            string pszSystemReg,
            string pszSoftwareReg,
            string psz,
            uint dwFlags);

        [DllImport("ole32.dll", ExactSpelling = true)]
        private static extern void CoFreeUnusedLibrariesEx(uint dwUnloadDelay, uint dwReserved);

        private delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern IntPtr FindWindowExW(IntPtr hwndParent, IntPtr hwndChildAfter, string lpszClass, string lpszWindow);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern int GetClassNameW(IntPtr hWnd, StringBuilder lpClassName, int nMaxCount);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern bool IsWindowVisible(IntPtr hWnd);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern bool ShowWindowAsync(IntPtr hWnd, int nCmdShow);

        [DllImport("user32.dll", ExactSpelling = true)]
        private static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern bool PostMessageW(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

        private static readonly string[] s_popupWindowClassNames = new string[]
        {
            "KeyKeyWin.TSF.FloatingBar",
            "KeyKeyWin.TSF.CandidateWindow",
            "KeyKeyWin.TSF.NotifyWindow",
            "KeyKeyWin.TSF.InputBuffer",
            "KeyKeyWin.TSF.PunctuationKeyboard",
            "KeyKeyWinSymbolWindowClass"
        };

        private static bool IsKeyKeyPopupClassName(string className)
        {
            if (string.IsNullOrEmpty(className)) return false;
            for (int i = 0; i < s_popupWindowClassNames.Length; ++i)
            {
                if (string.Equals(className, s_popupWindowClassNames[i], StringComparison.Ordinal))
                {
                    return true;
                }
            }
            return false;
        }

        // Cross-process async hide sweep across all desktop and higher Z-order bands (including Band 6)
        // so orphaned/zombie v1.0.4 popup windows vanish immediately on upgrade or uninstall.
        public static int DismissAllKeyKeyPopupWindows(int restrictToProcessId = 0)
        {
            int hiddenCount = 0;
            var visited = new HashSet<long>();
            try
            {
                var sb = new StringBuilder(128);
                EnumWindows((hwnd, lp) =>
                {
                    try
                    {
                        long key = hwnd.ToInt64();
                        if (!visited.Add(key)) return true;
                        sb.Length = 0;
                        int len = GetClassNameW(hwnd, sb, sb.Capacity);
                        if (len <= 0 || !IsKeyKeyPopupClassName(sb.ToString())) return true;
                        if (restrictToProcessId != 0)
                        {
                            uint pid;
                            GetWindowThreadProcessId(hwnd, out pid);
                            if (pid != (uint)restrictToProcessId) return true;
                        }
                        if (IsWindowVisible(hwnd))
                        {
                            if (ShowWindowAsync(hwnd, 0))
                            {
                                hiddenCount++;
                            }
                        }
                    }
                    catch { }
                    return true;
                }, IntPtr.Zero);
            }
            catch { }

            try
            {
                for (int i = 0; i < s_popupWindowClassNames.Length; ++i)
                {
                    string cls = s_popupWindowClassNames[i];
                    IntPtr prev = IntPtr.Zero;
                    for (int guard = 0; guard < 512; ++guard)
                    {
                        IntPtr found = FindWindowExW(IntPtr.Zero, prev, cls, null);
                        if (found == IntPtr.Zero) break;
                        prev = found;
                        try
                        {
                            if (!visited.Add(found.ToInt64())) continue;
                            if (restrictToProcessId != 0)
                            {
                                uint pid;
                                GetWindowThreadProcessId(found, out pid);
                                if (pid != (uint)restrictToProcessId) continue;
                            }
                            if (IsWindowVisible(found))
                            {
                                if (ShowWindowAsync(found, 0))
                                {
                                    hiddenCount++;
                                }
                            }
                        }
                        catch { }
                    }
                }
            }
            catch { }

            return hiddenCount;
        }

        // Non-blocking asynchronous wake for BOTH visible and hidden top-level GUI windows plus
        // HWND_MESSAGE windows (such as hidden TSF CicLoaderWndClass / MSCTFIME UI STA threads inside
        // explorer.exe and tray apps) in the current desktop session so idle message loops process
        // TSF deactivation, destroy evicted popups, and drop DllRefCount to 0 without blocking on hung apps.
        public static void WakeSessionGuiThreadsForHotSwap()
        {
            uint currentSessionId = 0;
            bool hasSession = false;
            try
            {
                hasSession = ProcessIdToSessionId(GetCurrentProcessId(), out currentSessionId);
            }
            catch { }

            var visited = new HashSet<long>();
            try
            {
                EnumWindows((hwnd, lp) =>
                {
                    try
                    {
                        if (!visited.Add(hwnd.ToInt64())) return true;
                        if (hasSession)
                        {
                            uint pid;
                            GetWindowThreadProcessId(hwnd, out pid);
                            uint winSession;
                            if (pid == 0 || !ProcessIdToSessionId(pid, out winSession) || winSession != currentSessionId)
                            {
                                return true;
                            }
                        }
                        PostMessageW(hwnd, 0x0000 /*WM_NULL*/, IntPtr.Zero, IntPtr.Zero);
                    }
                    catch { }
                    return true;
                }, IntPtr.Zero);
            }
            catch { }

            try
            {
                IntPtr hwndMessage = new IntPtr(-3); // HWND_MESSAGE
                IntPtr prev = IntPtr.Zero;
                for (int guard = 0; guard < 1024; ++guard)
                {
                    IntPtr found = FindWindowExW(hwndMessage, prev, null, null);
                    if (found == IntPtr.Zero) break;
                    prev = found;
                    try
                    {
                        if (!visited.Add(found.ToInt64())) continue;
                        if (hasSession)
                        {
                            uint pid;
                            GetWindowThreadProcessId(found, out pid);
                            uint winSession;
                            if (pid == 0 || !ProcessIdToSessionId(pid, out winSession) || winSession != currentSessionId)
                            {
                                continue;
                            }
                        }
                        PostMessageW(found, 0x0000 /*WM_NULL*/, IntPtr.Zero, IntPtr.Zero);
                    }
                    catch { }
                }
            }
            catch { }
        }

        private static readonly object s_tipMutationGate = new object();

        public static bool InstallLayoutOrTipSafe(string tipId, uint dwFlags)
        {
            if (string.IsNullOrWhiteSpace(tipId)) return false;
            try
            {
                lock (s_tipMutationGate)
                {
                    return InstallLayoutOrTip(tipId, dwFlags);
                }
            }
            catch
            {
                return false;
            }
        }

        public static bool InstallLayoutOrTipUserRegSafe(string userRegPath, string tipId, uint dwFlags)
        {
            if (string.IsNullOrWhiteSpace(userRegPath) || string.IsNullOrWhiteSpace(tipId)) return false;
            try
            {
                return InstallLayoutOrTipUserReg(userRegPath, "SYSTEM", "SOFTWARE", tipId, dwFlags);
            }
            catch
            {
                return false;
            }
        }

        private static void RunSta(Action action)
        {
            var t = new Thread(() =>
            {
                try { action(); } catch { }
            });
            t.IsBackground = true;
            t.SetApartmentState(ApartmentState.STA);
            t.Start();
            t.Join(5000);
        }

        public static EventWaitHandleSecurity BuildCrossSessionEvictEventSecurity()
        {
            var evSec = new EventWaitHandleSecurity();
            evSec.AddAccessRule(new EventWaitHandleAccessRule(
                new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null),
                EventWaitHandleRights.FullControl, AccessControlType.Allow));
            evSec.AddAccessRule(new EventWaitHandleAccessRule(
                new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null),
                EventWaitHandleRights.FullControl, AccessControlType.Allow));
            try
            {
                var curUser = WindowsIdentity.GetCurrent().User;
                if (curUser != null)
                {
                    evSec.AddAccessRule(new EventWaitHandleAccessRule(
                        curUser, EventWaitHandleRights.FullControl, AccessControlType.Allow));
                }
            }
            catch { }
            // Grant Authenticated Users FullControl so CreateEventW (EVENT_ALL_ACCESS) and
            // Over-the-Shoulder UAC callers in the same interactive session never hit ACCESS_DENIED.
            evSec.AddAccessRule(new EventWaitHandleAccessRule(
                new SecurityIdentifier(WellKnownSidType.AuthenticatedUserSid, null),
                EventWaitHandleRights.FullControl, AccessControlType.Allow));
            evSec.AddAccessRule(new EventWaitHandleAccessRule(
                new SecurityIdentifier("S-1-15-2-1"),
                EventWaitHandleRights.Synchronize, AccessControlType.Allow));
            return evSec;
        }

        private static void BeginEvictionSignal(string userKeyKeyDir, out EventWaitHandle evictEvent, out string markerPath)
        {
            evictEvent = null;
            markerPath = null;
            try
            {
                EventWaitHandleSecurity evSec = BuildCrossSessionEvictEventSecurity();
                bool createdNew;
                evictEvent = new EventWaitHandle(
                    true, EventResetMode.ManualReset, EvictRuntimeEventName, out createdNew, evSec);
                evictEvent.Set();
            }
            catch
            {
                try
                {
                    evictEvent = EventWaitHandle.OpenExisting(
                        EvictRuntimeEventName,
                        EventWaitHandleRights.Modify | EventWaitHandleRights.Synchronize);
                    evictEvent.Set();
                }
                catch
                {
                    try
                    {
                        evictEvent = new EventWaitHandle(
                            true, EventResetMode.ManualReset, EvictRuntimeEventName);
                        evictEvent.Set();
                    }
                    catch { }
                }
            }

            // AppContainer-readable transient marker (only written if userKeyKeyDir already exists;
            // never creates %APPDATA%\KeyKey during clean-PC or -RemoveUserData uninstall).
            if (!string.IsNullOrWhiteSpace(userKeyKeyDir))
            {
                try
                {
                    if (Directory.Exists(userKeyKeyDir))
                    {
                        string candidate = Path.Combine(userKeyKeyDir, EvictActiveMarkerFileName);
                        WriteUtf8MarkerAtomic(candidate, DateTime.UtcNow.Ticks.ToString(CultureInfo.InvariantCulture));
                        markerPath = candidate;
                    }
                }
                catch { }
            }
        }

        private static int s_atomicMarkerSeq = 0;

        // Self-contained atomic UTF-8 marker writer (compiles standalone under Add-Type with zero PlistStore dependency).
        private static void WriteUtf8MarkerAtomic(string targetPath, string content)
        {
            if (string.IsNullOrWhiteSpace(targetPath))
            {
                throw new ArgumentException("Target marker path is empty.", "targetPath");
            }
            string dir = Path.GetDirectoryName(targetPath);
            if (!string.IsNullOrEmpty(dir) && !Directory.Exists(dir))
            {
                Directory.CreateDirectory(dir);
            }
            int seq = Interlocked.Increment(ref s_atomicMarkerSeq);
            string ext = Path.GetExtension(targetPath);
            string fileName = Path.GetFileName(targetPath);
            string stem = Path.GetFileNameWithoutExtension(targetPath);
            string tmpName = !string.IsNullOrEmpty(ext) && !string.IsNullOrEmpty(stem)
                ? stem + ".tmp." + GetCurrentProcessId().ToString(CultureInfo.InvariantCulture) + "." + seq.ToString(CultureInfo.InvariantCulture) + ext
                : fileName + "." + GetCurrentProcessId().ToString(CultureInfo.InvariantCulture) + "." + seq.ToString(CultureInfo.InvariantCulture) + ".tmp";
            string tmpPath = string.IsNullOrEmpty(dir) ? tmpName : Path.Combine(dir, tmpName);
            try
            {
                File.WriteAllText(tmpPath, content ?? string.Empty, new UTF8Encoding(false));
                if (!MoveFileExRename(tmpPath, targetPath, 0x1 /*MOVEFILE_REPLACE_EXISTING*/))
                {
                    if (File.Exists(targetPath))
                    {
                        File.Replace(tmpPath, targetPath, null, true);
                    }
                    else
                    {
                        File.Move(tmpPath, targetPath);
                    }
                }
            }
            catch
            {
                try { if (File.Exists(tmpPath)) File.Delete(tmpPath); } catch { }
                throw;
            }
        }

        private static void EndEvictionSignal(EventWaitHandle evictEvent, string markerPath)
        {
            if (evictEvent != null)
            {
                try { evictEvent.Reset(); } catch { }
                try { evictEvent.Dispose(); } catch { }
            }
            if (!string.IsNullOrEmpty(markerPath))
            {
                try
                {
                    if (File.Exists(markerPath))
                    {
                        File.Delete(markerPath);
                    }
                }
                catch { }
            }
        }

        private static void ProbeUserProfileRegistry(TipSessionSnapshot snap)
        {
            try
            {
                using (RegistryKey upKey = Registry.CurrentUser.OpenSubKey(@"Control Panel\International\User Profile", false))
                {
                    if (upKey == null) return;
                    foreach (string subName in upKey.GetSubKeyNames())
                    {
                        bool isHk = Regex.IsMatch(subName, @"^zh-(Hant-)?(HK|MO)$", RegexOptions.IgnoreCase);
                        bool isTw = Regex.IsMatch(subName, @"^zh-(Hant-)?TW$", RegexOptions.IgnoreCase);
                        if (!isHk && !isTw) continue;
                        using (RegistryKey langSub = upKey.OpenSubKey(subName, false))
                        {
                            if (langSub == null) continue;
                            foreach (string valName in langSub.GetValueNames())
                            {
                                if (ContainsKeyKeyOrExperimentalClsid(valName))
                                {
                                    if (valName.StartsWith("0C04:", StringComparison.OrdinalIgnoreCase))
                                    {
                                        snap.HadHkTip = true;
                                    }
                                    if (valName.StartsWith("0404:", StringComparison.OrdinalIgnoreCase))
                                    {
                                        snap.HadTwTip = true;
                                    }
                                    if (isHk && !valName.StartsWith("0404:", StringComparison.OrdinalIgnoreCase))
                                    {
                                        snap.HadHkTip = true;
                                    }
                                    if (isTw)
                                    {
                                        snap.HadTwTip = true;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            catch { }
        }

        public static TipSessionSnapshot SnapshotCurrentUserTipState()
        {
            var snap = new TipSessionSnapshot();
            snap.PreferredLangTag = DetectActiveTraditionalChineseLang(Registry.CurrentUser);
            snap.HadGenuineTwProfile = HasGenuineTwProfile(Registry.CurrentUser);
            ProbeUserProfileRegistry(snap);
            RunSta(() =>
            {
                object rawMgr = null;
                try
                {
                    Type comType = Type.GetTypeFromCLSID(ClsidTfInputProcessorProfiles, false);
                    if (comType == null) return;
                    rawMgr = Activator.CreateInstance(comType);
                    var profMgr = rawMgr as ITfInputProcessorProfileMgr;
                    if (profMgr == null) return;

                    Guid catKeyboard = GuidTfcatTipKeyboard;
                    TF_INPUTPROCESSORPROFILE activeProf;
                    if (profMgr.GetActiveProfile(ref catKeyboard, out activeProf) == 0 &&
                        activeProf.clsid == ClsidKeyKeyTextService)
                    {
                        int detectedLang = (activeProf.langid == 0x0404 || activeProf.langid == 0x0C04)
                            ? (int)activeProf.langid
                            : 0x0C04;
                        snap.ActiveLangId = detectedLang;
                        if (detectedLang == 0x0C04) snap.HadHkTip = true;
                        if (detectedLang == 0x0404) snap.HadTwTip = true;
                    }
                }
                catch { }
                finally
                {
                    if (rawMgr != null) { try { Marshal.ReleaseComObject(rawMgr); } catch { } }
                }
            });
            return snap;
        }

        // Safely deactivates and unloads in-process KeyKeyTSF DLLs in the interactive user's session
        // BEFORE UAC elevation (WITHOUT calling ILOT_UNINSTALL, so input.dll's process-static
        // GUID_TFCAT_TIP_KEYBOARD cache is never primed before elevated COM/CTF registration).
        public static TipSessionSnapshot PreEvictLoadedKeyKeyRuntime(string userKeyKeyDir = null)
        {
            TipSessionSnapshot snap = SnapshotCurrentUserTipState();
            EventWaitHandle evictEvent = null;
            string markerPath = null;
            try
            {
                BeginEvictionSignal(userKeyKeyDir, out evictEvent, out markerPath);
                RunSta(() =>
                {
                    object rawMgr = null;
                    try
                    {
                        Type comType = Type.GetTypeFromCLSID(ClsidTfInputProcessorProfiles, false);
                        if (comType == null) return;
                        rawMgr = Activator.CreateInstance(comType);
                        var profMgr = rawMgr as ITfInputProcessorProfileMgr;
                        if (profMgr == null) return;

                        Guid clsid = ClsidKeyKeyTextService;
                        Guid guidProfile = GuidKeyKeyProfile;
                        lock (s_tipMutationGate)
                        {
                            try { profMgr.DeactivateProfile(TfProfileTypeInputProcessor, 0x0C04, ref clsid, ref guidProfile, IntPtr.Zero, TfIppmfForSession); } catch { }
                            try { profMgr.DeactivateProfile(TfProfileTypeInputProcessor, 0x0404, ref clsid, ref guidProfile, IntPtr.Zero, TfIppmfForSession); } catch { }
                        }
                        DismissAllKeyKeyPopupWindows(0);
                        WakeSessionGuiThreadsForHotSwap();
                        Thread.Sleep(80);
                        lock (s_tipMutationGate)
                        {
                            try { profMgr.ReleaseInputProcessor(ref clsid, TfRipFlagFreeUnusedLibraries); } catch { }
                        }
                        try { CoFreeUnusedLibrariesEx(0, 0); } catch { }
                    }
                    catch { }
                    finally
                    {
                        if (rawMgr != null) { try { Marshal.ReleaseComObject(rawMgr); } catch { } }
                    }
                });
                DismissAllKeyKeyPopupWindows(0);
                WakeSessionGuiThreadsForHotSwap();
                Thread.Sleep(120);
            }
            finally
            {
                EndEvictionSignal(evictEvent, markerPath);
            }
            return snap;
        }

        public static void RestorePreEvictedSession(TipSessionSnapshot snap)
        {
            if (snap == null) return;
            if (snap.ActiveLangId == 0x0C04 || snap.ActiveLangId == 0x0404)
            {
                ReactivateKeyKeyTip((ushort)snap.ActiveLangId);
            }
        }

        public static TipSessionSnapshot ReleaseActiveKeyKeyTipWithSnapshot(
            string tipIdHk,
            string tipIdTw,
            string userKeyKeyDir = null,
            TipSessionSnapshot priorSnapshot = null)
        {
            var merged = new TipSessionSnapshot
            {
                ActiveLangId = priorSnapshot != null ? priorSnapshot.ActiveLangId : 0,
                HadHkTip = priorSnapshot != null && priorSnapshot.HadHkTip,
                HadTwTip = priorSnapshot != null && priorSnapshot.HadTwTip,
                HadGenuineTwProfile = (priorSnapshot != null && priorSnapshot.HadGenuineTwProfile) ||
                                      HasGenuineTwProfile(Registry.CurrentUser),
                PreferredLangTag = (priorSnapshot != null && !string.IsNullOrWhiteSpace(priorSnapshot.PreferredLangTag))
                    ? priorSnapshot.PreferredLangTag
                    : DetectActiveTraditionalChineseLang(Registry.CurrentUser)
            };
            ProbeUserProfileRegistry(merged);

            int activeLang = merged.ActiveLangId;
            EventWaitHandle evictEvent = null;
            string markerPath = null;
            try
            {
                BeginEvictionSignal(userKeyKeyDir, out evictEvent, out markerPath);

                int fallbackClaimed = 0;
                int tipHkUninstalled = 0;
                int tipTwUninstalled = 0;
                int hadHkInt = merged.HadHkTip ? 1 : 0;
                int hadTwInt = merged.HadTwTip ? 1 : 0;

                RunSta(() =>
                {
                    object rawMgr = null;
                    ITfInputProcessorProfileMgr profMgr = null;
                    try
                    {
                        try
                        {
                            Type comType = Type.GetTypeFromCLSID(ClsidTfInputProcessorProfiles, false);
                            if (comType != null)
                            {
                                rawMgr = Activator.CreateInstance(comType);
                                profMgr = rawMgr as ITfInputProcessorProfileMgr;
                            }
                        }
                        catch { }

                        if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0)
                        {
                            return;
                        }

                        Guid clsid = ClsidKeyKeyTextService;
                        Guid guidProfile = GuidKeyKeyProfile;
                        if (profMgr != null)
                        {
                            Guid catKeyboard = GuidTfcatTipKeyboard;
                            TF_INPUTPROCESSORPROFILE prof;
                            if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                            if (profMgr.GetActiveProfile(ref catKeyboard, out prof) == 0 &&
                                prof.clsid == ClsidKeyKeyTextService &&
                                Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) == 0)
                            {
                                int detectedLang = (prof.langid == 0x0404 || prof.langid == 0x0C04) ? (int)prof.langid : 0x0C04;
                                Interlocked.CompareExchange(ref activeLang, detectedLang, 0);
                                if (detectedLang == 0x0C04) Interlocked.Exchange(ref hadHkInt, 1);
                                if (detectedLang == 0x0404) Interlocked.Exchange(ref hadTwInt, 1);
                            }

                            lock (s_tipMutationGate)
                            {
                                if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                                try { profMgr.DeactivateProfile(TfProfileTypeInputProcessor, 0x0C04, ref clsid, ref guidProfile, IntPtr.Zero, TfIppmfForSession); } catch { }
                                if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                                try { profMgr.DeactivateProfile(TfProfileTypeInputProcessor, 0x0404, ref clsid, ref guidProfile, IntPtr.Zero, TfIppmfForSession); } catch { }
                            }
                        }

                        lock (s_tipMutationGate)
                        {
                            if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                            if (Interlocked.CompareExchange(ref tipHkUninstalled, 1, 0) == 0)
                            {
                                try { InstallLayoutOrTip(tipIdHk, IlotUninstall); } catch { }
                            }
                        }

                        lock (s_tipMutationGate)
                        {
                            if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                            if (Interlocked.CompareExchange(ref tipTwUninstalled, 1, 0) == 0)
                            {
                                try { InstallLayoutOrTip(tipIdTw, IlotUninstall); } catch { }
                            }
                        }

                        DismissAllKeyKeyPopupWindows(0);
                        WakeSessionGuiThreadsForHotSwap();
                        Thread.Sleep(80);
                        WakeSessionGuiThreadsForHotSwap();

                        if (profMgr != null)
                        {
                            lock (s_tipMutationGate)
                            {
                                if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                                try { profMgr.ReleaseInputProcessor(ref clsid, TfRipFlagFreeUnusedLibraries); } catch { }
                            }
                            try { CoFreeUnusedLibrariesEx(0, 0); } catch { }
                            WakeSessionGuiThreadsForHotSwap();
                            // Bounded settle passes give shell tray COM proxies time to drop their
                            // final references before ReactivateKeyKeyTip loads the new runtime DLL.
                            for (int settlePass = 0; settlePass < 2; ++settlePass)
                            {
                                Thread.Sleep(80);
                                WakeSessionGuiThreadsForHotSwap();
                                lock (s_tipMutationGate)
                                {
                                    if (Interlocked.CompareExchange(ref fallbackClaimed, 0, 0) != 0) return;
                                    try { profMgr.ReleaseInputProcessor(ref clsid, TfRipFlagFreeUnusedLibraries); } catch { }
                                }
                                try { CoFreeUnusedLibrariesEx(0, 0); } catch { }
                            }
                        }
                    }
                    catch { }
                    finally
                    {
                        if (rawMgr != null) { try { Marshal.ReleaseComObject(rawMgr); } catch { } }
                    }
                });

                // Claim fallback with a bounded 1000 ms wait on s_tipMutationGate so a hung STA uninstall
                // never stalls setup/uninstall indefinitely, while ensuring we NEVER enable 0404 if an
                // in-flight STA uninstall missed the deadline and could still complete later.
                Interlocked.Exchange(ref fallbackClaimed, 1);
                bool fallbackGateTaken = false;
                try
                {
                    Monitor.TryEnter(s_tipMutationGate, 1000, ref fallbackGateTaken);
                    if (fallbackGateTaken)
                    {
                        if (Interlocked.CompareExchange(ref tipHkUninstalled, 1, 0) == 0)
                        {
                            try { InstallLayoutOrTip(tipIdHk, IlotUninstall); } catch { }
                        }
                        if (Interlocked.CompareExchange(ref tipTwUninstalled, 1, 0) == 0)
                        {
                            try { InstallLayoutOrTip(tipIdTw, IlotUninstall); } catch { }
                        }
                    }
                    else
                    {
                        merged.ReleaseTimedOut = true;
                    }
                }
                finally
                {
                    if (fallbackGateTaken)
                    {
                        Monitor.Exit(s_tipMutationGate);
                    }
                }
                DismissAllKeyKeyPopupWindows(0);
                Thread.Sleep(120);

                merged.ActiveLangId = Interlocked.CompareExchange(ref activeLang, 0, 0);
                merged.HadHkTip = Interlocked.CompareExchange(ref hadHkInt, 0, 0) != 0;
                merged.HadTwTip = Interlocked.CompareExchange(ref hadTwInt, 0, 0) != 0;
            }
            finally
            {
                EndEvictionSignal(evictEvent, markerPath);
            }
            return merged;
        }

        public static int ReleaseActiveKeyKeyTip(string tipIdHk, string tipIdTw)
        {
            return ReleaseActiveKeyKeyTipWithSnapshot(tipIdHk, tipIdTw, null, null).ActiveLangId;
        }

        public static int ReleaseActiveKeyKeyTip(string tipIdHk, string tipIdTw, string userKeyKeyDir)
        {
            return ReleaseActiveKeyKeyTipWithSnapshot(tipIdHk, tipIdTw, userKeyKeyDir, null).ActiveLangId;
        }

        public static void FlushUninstalledTipFromLiveSession(
            string tipIdHk,
            string tipIdTw,
            string userKeyKeyDir = null)
        {
            ReleaseActiveKeyKeyTipWithSnapshot(tipIdHk, tipIdTw, userKeyKeyDir, null);
        }

        private static bool IsHkFamilyLangTag(string tag)
        {
            if (string.IsNullOrWhiteSpace(tag)) return false;
            return Regex.IsMatch(tag, @"^zh-(Hant-)?(HK|MO)$", RegexOptions.IgnoreCase) ||
                   string.Equals(tag, "zh-Hant", StringComparison.OrdinalIgnoreCase);
        }

        private static bool IsTwFamilyLangTag(string tag)
        {
            if (string.IsNullOrWhiteSpace(tag)) return false;
            return Regex.IsMatch(tag, @"^zh-(Hant-)?TW$", RegexOptions.IgnoreCase);
        }

        private static bool ContainsIgnoreCase(IList<string> items, string value)
        {
            if (items == null) return false;
            foreach (string s in items)
            {
                if (string.Equals(s, value, StringComparison.OrdinalIgnoreCase)) return true;
            }
            return false;
        }

        private static string DetectActiveTraditionalChineseLang(RegistryKey userHiveRoot)
        {
            try
            {
                using (RegistryKey upKey = userHiveRoot.OpenSubKey(@"Control Panel\International\User Profile", false))
                {
                    if (upKey == null) return null;
                    var langs = new List<string>();
                    object rawLangs = upKey.GetValue("Languages", null);
                    if (rawLangs is string[])
                    {
                        foreach (string s in (string[])rawLangs)
                        {
                            if (!string.IsNullOrWhiteSpace(s)) langs.Add(s);
                        }
                    }
                    else if (rawLangs is string && !string.IsNullOrWhiteSpace((string)rawLangs))
                    {
                        langs.Add((string)rawLangs);
                    }
                    string foundTw = null;
                    foreach (string l in langs)
                    {
                        if (IsHkFamilyLangTag(l)) return l;
                        if (foundTw == null && IsTwFamilyLangTag(l)) foundTw = l;
                    }
                    return foundTw;
                }
            }
            catch { }
            return null;
        }

        // One-pass cleanup of leftover experimental {B87C6A12-3D49-4F52-*} keys in a user hive.
        private static void CleanupExperimentalRotatedClsidsInUserHive(RegistryKey userHiveRoot)
        {
            if (userHiveRoot == null) return;
            string[] userCtfClsidParents = new[]
            {
                @"Software\Microsoft\CTF\TIP",
                @"Software\Microsoft\CTF\Assemblies\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}",
                @"Software\Microsoft\CTF\Assemblies\0x00000c04\{34745C63-B2F0-4784-8B67-5E12C8701A31}"
            };
            for (int pi = 0; pi < userCtfClsidParents.Length; ++pi)
            {
                try
                {
                    using (RegistryKey parentKey = userHiveRoot.OpenSubKey(userCtfClsidParents[pi], true))
                    {
                        if (parentKey == null) continue;
                        foreach (string childName in parentKey.GetSubKeyNames())
                        {
                            if (IsExperimentalRotatedClsid(childName))
                            {
                                try { parentKey.DeleteSubKeyTree(childName, false); } catch { }
                            }
                        }
                    }
                }
                catch { }
            }
            try
            {
                using (RegistryKey sortKey = userHiveRoot.OpenSubKey(
                    @"Software\Microsoft\CTF\SortOrder\AssemblyItem\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}", true))
                {
                    if (sortKey != null)
                    {
                        foreach (string itemSub in sortKey.GetSubKeyNames())
                        {
                            bool isExp = false;
                            using (RegistryKey itemKey = sortKey.OpenSubKey(itemSub, false))
                            {
                                if (itemKey != null)
                                {
                                    string c = itemKey.GetValue("CLSID", "") as string;
                                    isExp = IsExperimentalRotatedClsid(c);
                                }
                            }
                            if (isExp)
                            {
                                try { sortKey.DeleteSubKeyTree(itemSub, false); } catch { }
                            }
                        }
                    }
                }
            }
            catch { }
        }

        // Pure registry-hive helper for universal additive 0x0404 Traditional Chinese TIP enablement.
        // Never calls Set-WinUserLanguageList / RemoveInputsForAllLanguagesInternal() / ILOT_CLEANINSTALL,
        // preserving both Windows 11 built-in Quick (0404:{531FDEBF-...}) and modded XP Quick (0404:E0xx0404).
        // Testable hermetically on any scratch RegistryKey without touching live HKCU.
        public static void PrepareUserProfileHiveForAdditive0404(
            RegistryKey userHiveRoot,
            out bool hadLegacy0C04,
            out bool addedZhHkEntry,
            string preferredTargetSubName = null)
        {
            hadLegacy0C04 = false;
            addedZhHkEntry = false;
            if (userHiveRoot == null)
            {
                throw new ArgumentNullException("userHiveRoot");
            }

            CleanupExperimentalRotatedClsidsInUserHive(userHiveRoot);

            int? existingAddedMarker = null;
            using (RegistryKey stateKeyRead = userHiveRoot.OpenSubKey(@"Software\KeyKeyWin", false))
            {
                if (stateKeyRead != null)
                {
                    object rawMarker = stateKeyRead.GetValue("AddedZhHkLanguageEntry", null);
                    if (rawMarker != null)
                    {
                        try { existingAddedMarker = Convert.ToInt32(rawMarker); } catch { }
                    }
                }
            }

            using (RegistryKey upKey = userHiveRoot.CreateSubKey(@"Control Panel\International\User Profile"))
            {
                if (upKey == null)
                {
                    throw new IOException(@"Failed to open or create Control Panel\International\User Profile.");
                }

                string imo = upKey.GetValue("InputMethodOverride", "") as string;
                if (!string.IsNullOrWhiteSpace(imo) &&
                    ContainsKeyKeyOrExperimentalClsid(imo) &&
                    !string.Equals(imo, TipId, StringComparison.OrdinalIgnoreCase))
                {
                    if (imo.StartsWith("0C04:", StringComparison.OrdinalIgnoreCase))
                    {
                        hadLegacy0C04 = true;
                    }
                    upKey.SetValue("InputMethodOverride", TipId, RegistryValueKind.String);
                }

                var languages = new List<string>();
                object rawLangs = upKey.GetValue("Languages", null);
                if (rawLangs is string[])
                {
                    foreach (string s in (string[])rawLangs)
                    {
                        if (!string.IsNullOrWhiteSpace(s)) languages.Add(s);
                    }
                }
                else if (rawLangs is string && !string.IsNullOrWhiteSpace((string)rawLangs))
                {
                    languages.Add((string)rawLangs);
                }

                // Sweep legacy 0C04:{CLSID} and any leftover experimental 0404:{B87C6A12-3D49-4F52-*} values
                // from ALL HK/TW subkeys (primary and mirrored), preserving KeyKey's exact Win+Space slot order.
                string legacyOwnedHkSub = null;
                var migratedOrderBySub = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
                foreach (string subName in upKey.GetSubKeyNames())
                {
                    bool isHk = IsHkFamilyLangTag(subName);
                    bool isTw = IsTwFamilyLangTag(subName);
                    if (!isHk && !isTw) continue;
                    using (RegistryKey langSub = upKey.OpenSubKey(subName, true))
                    {
                        if (langSub == null) continue;
                        foreach (string valName in langSub.GetValueNames())
                        {
                            if (!ContainsKeyKeyOrExperimentalClsid(valName)) continue;
                            if (string.Equals(valName, TipId, StringComparison.OrdinalIgnoreCase)) continue;

                            bool isLegacy0C04 = valName.StartsWith("0C04:", StringComparison.OrdinalIgnoreCase);
                            object rawOrd = langSub.GetValue(valName, null);
                            if (rawOrd != null)
                            {
                                try
                                {
                                    int ord = Convert.ToInt32(rawOrd);
                                    if (ord > 0)
                                    {
                                        int existingOrd;
                                        if (!migratedOrderBySub.TryGetValue(subName, out existingOrd) || ord < existingOrd)
                                        {
                                            migratedOrderBySub[subName] = ord;
                                        }
                                    }
                                }
                                catch { }
                            }
                            langSub.DeleteValue(valName, false);
                            if (isLegacy0C04)
                            {
                                hadLegacy0C04 = true;
                                if (isHk && legacyOwnedHkSub == null) legacyOwnedHkSub = subName;
                            }
                        }
                    }

                    string mirrorSubPath = @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\" + subName;
                    try
                    {
                        using (RegistryKey mirrorSub = userHiveRoot.OpenSubKey(mirrorSubPath, true))
                        {
                            if (mirrorSub != null)
                            {
                                foreach (string valName in mirrorSub.GetValueNames())
                                {
                                    if (ContainsKeyKeyOrExperimentalClsid(valName) &&
                                        !string.Equals(valName, TipId, StringComparison.OrdinalIgnoreCase))
                                    {
                                        mirrorSub.DeleteValue(valName, false);
                                    }
                                }
                            }
                        }
                    }
                    catch { }
                }

                // Match active Traditional Chinese entries strictly from Languages (REG_MULTI_SZ) first,
                // so orphaned/unlisted empty subkeys never hijack a zh-Hant-TW user or hide a stripped Languages entry.
                string activeHkSub = null;
                string activeTwSub = null;
                foreach (string l in languages)
                {
                    if (activeHkSub == null && IsHkFamilyLangTag(l)) activeHkSub = l;
                    if (activeTwSub == null && IsTwFamilyLangTag(l)) activeTwSub = l;
                }

                string targetSubName;
                bool targetIsHkFamily;
                if (activeHkSub != null)
                {
                    targetSubName = activeHkSub;
                    targetIsHkFamily = true;
                }
                else if (!string.IsNullOrWhiteSpace(preferredTargetSubName) && IsHkFamilyLangTag(preferredTargetSubName))
                {
                    targetSubName = preferredTargetSubName;
                    targetIsHkFamily = true;
                }
                else if (activeTwSub != null)
                {
                    targetSubName = activeTwSub;
                    targetIsHkFamily = false;
                }
                else if (!string.IsNullOrWhiteSpace(preferredTargetSubName) && IsTwFamilyLangTag(preferredTargetSubName))
                {
                    targetSubName = preferredTargetSubName;
                    targetIsHkFamily = false;
                }
                else if (legacyOwnedHkSub != null)
                {
                    targetSubName = legacyOwnedHkSub;
                    targetIsHkFamily = true;
                }
                else
                {
                    targetSubName = "zh-Hant-HK";
                    targetIsHkFamily = true;
                    addedZhHkEntry = true;
                }

                if (!ContainsIgnoreCase(languages, targetSubName))
                {
                    languages.Add(targetSubName);
                    upKey.SetValue("Languages", languages.ToArray(), RegistryValueKind.MultiString);
                }

                if (!existingAddedMarker.HasValue)
                {
                    using (RegistryKey stateKeyWrite = userHiveRoot.CreateSubKey(@"Software\KeyKeyWin"))
                    {
                        if (stateKeyWrite != null)
                        {
                            stateKeyWrite.SetValue("AddedZhHkLanguageEntry", addedZhHkEntry ? 1 : 0, RegistryValueKind.DWord);
                        }
                    }
                }

                using (RegistryKey targetSub = upKey.CreateSubKey(targetSubName))
                {
                    if (targetSub != null)
                    {
                        if (targetIsHkFamily)
                        {
                            bool hasOther0C04Tip = false;
                            foreach (string valName in targetSub.GetValueNames())
                            {
                                if (valName.StartsWith("0C04:", StringComparison.OrdinalIgnoreCase))
                                {
                                    hasOther0C04Tip = true;
                                    break;
                                }
                            }
                            if (!hasOther0C04Tip)
                            {
                                targetSub.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                            }
                            if (targetSub.GetValue("CachedLanguageName", null) == null &&
                                Regex.IsMatch(targetSubName, @"^zh-(Hant-)?HK$", RegexOptions.IgnoreCase))
                            {
                                targetSub.SetValue("CachedLanguageName", "@Winlangdb.dll,-1566", RegistryValueKind.String);
                            }
                        }

                        // Preserve existing TIP order if already present or migrated from a prior entry;
                        // otherwise append at maxOrder + 1 so MS Quick (=1) and XP Quick (=2) keep their exact positions.
                        int desiredOrder = 0;
                        object existingTipVal = targetSub.GetValue(TipId, null);
                        if (existingTipVal != null)
                        {
                            try
                            {
                                int parsed = Convert.ToInt32(existingTipVal);
                                if (parsed > 0) desiredOrder = parsed;
                            }
                            catch { }
                        }
                        if (desiredOrder <= 0)
                        {
                            int migratedOrd;
                            if (migratedOrderBySub.TryGetValue(targetSubName, out migratedOrd) && migratedOrd > 0)
                            {
                                desiredOrder = migratedOrd;
                            }
                        }
                        if (desiredOrder <= 0)
                        {
                            int maxOrder = 0;
                            foreach (string valName in targetSub.GetValueNames())
                            {
                                if (!Regex.IsMatch(valName, @"^[0-9A-Fa-f]{4}:")) continue;
                                if (string.Equals(valName, TipId, StringComparison.OrdinalIgnoreCase)) continue;
                                object rawOrd = targetSub.GetValue(valName, null);
                                if (rawOrd != null)
                                {
                                    try
                                    {
                                        int ord = Convert.ToInt32(rawOrd);
                                        if (ord > maxOrder) maxOrder = ord;
                                    }
                                    catch { }
                                }
                            }
                            desiredOrder = maxOrder + 1;
                        }
                        targetSub.SetValue(TipId, desiredOrder, RegistryValueKind.DWord);
                    }
                }
            }
        }

        public static bool IsFixedReadyNtfsRoot(string pathRoot)
        {
            if (string.IsNullOrWhiteSpace(pathRoot)) return false;
            try
            {
                var di = new DriveInfo(pathRoot);
                return di.IsReady &&
                       di.DriveType == DriveType.Fixed &&
                       string.Equals(di.DriveFormat, "NTFS", StringComparison.OrdinalIgnoreCase);
            }
            catch
            {
                return false;
            }
        }

        private static bool IsCurrentProcessElevatedAdminOrSystem()
        {
            using (WindowsIdentity id = WindowsIdentity.GetCurrent())
            {
                if (id == null) return false;
                var system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
                if (id.User != null && id.User.Equals(system)) return true;
                return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
            }
        }

        private static bool IsTrustedElevatedOrAdminOwnerSid(SecurityIdentifier ownerSid)
        {
            if (ownerSid == null) return false;
            var admins = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
            var system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
            if (ownerSid.Equals(admins) || ownerSid.Equals(system)) return true;
            using (WindowsIdentity id = WindowsIdentity.GetCurrent())
            {
                if (id == null) return false;
                bool isElevated = (id.User != null && id.User.Equals(system)) ||
                                  new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
                if (!isElevated) return false;
                return (id.User != null && ownerSid.Equals(id.User)) ||
                       (id.Owner != null && ownerSid.Equals(id.Owner));
            }
        }

        // Pure DirectorySecurity validator: requires owner in Builtin\Administrators or NT AUTHORITY\SYSTEM,
        // inheritance-protected DACL permitting exclusively those two principals (Allow-only), and
        // non-InheritOnly FullControl on the directory itself for both principals.
        public static bool IsStrictlyAdminAndSystemOwnedAndProtectedSecurity(DirectorySecurity acl, out string rejectionReason)
        {
            rejectionReason = null;
            if (acl == null)
            {
                rejectionReason = "Directory security descriptor is null.";
                return false;
            }
            var admins = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
            var system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
            var ownerSid = acl.GetOwner(typeof(SecurityIdentifier)) as SecurityIdentifier;
            if (ownerSid == null || (!ownerSid.Equals(admins) && !ownerSid.Equals(system)))
            {
                rejectionReason = "Owner (" + (ownerSid != null ? ownerSid.Value : "null") + ") is neither Administrators nor SYSTEM.";
                return false;
            }
            if (!acl.AreAccessRulesProtected)
            {
                rejectionReason = "Directory DACL is not inheritance-protected.";
                return false;
            }
            AuthorizationRuleCollection rules = acl.GetAccessRules(true, true, typeof(SecurityIdentifier));
            bool hasAdminFull = false;
            bool hasSystemFull = false;
            foreach (AuthorizationRule rawRule in rules)
            {
                var rule = rawRule as FileSystemAccessRule;
                var sid = rawRule != null ? (rawRule.IdentityReference as SecurityIdentifier) : null;
                if (rule == null || sid == null ||
                    rule.AccessControlType != AccessControlType.Allow ||
                    (!sid.Equals(admins) && !sid.Equals(system)))
                {
                    rejectionReason = "Directory DACL permits or denies an unexpected principal or rule.";
                    return false;
                }
                bool appliesToThisDirectory = (rule.PropagationFlags & PropagationFlags.InheritOnly) == 0;
                if (appliesToThisDirectory &&
                    (rule.FileSystemRights & FileSystemRights.FullControl) == FileSystemRights.FullControl)
                {
                    if (sid.Equals(admins)) hasAdminFull = true;
                    if (sid.Equals(system)) hasSystemFull = true;
                }
            }
            if (!hasAdminFull || !hasSystemFull)
            {
                rejectionReason = "Directory DACL is missing required Administrators/SYSTEM FullControl entries.";
                return false;
            }
            return true;
        }

        // Verifies that dirPath is a non-reparse directory owned by Builtin\Administrators or
        // NT AUTHORITY\SYSTEM with an inheritance-protected DACL granting access exclusively to
        // those two principals (each with non-InheritOnly FullControl). Avoids path-based SetAccessControl (CWE-282 / CWE-367).
        public static bool IsStrictlyAdminAndSystemOwnedAndProtected(string dirPath, out string rejectionReason)
        {
            rejectionReason = null;
            try
            {
                if (string.IsNullOrWhiteSpace(dirPath) || !Directory.Exists(dirPath))
                {
                    rejectionReason = "Directory does not exist.";
                    return false;
                }
                FileAttributes attrs = File.GetAttributes(dirPath);
                if ((attrs & FileAttributes.Directory) == 0 || (attrs & FileAttributes.ReparsePoint) != 0)
                {
                    rejectionReason = "Target is not a non-reparse directory.";
                    return false;
                }
                DirectorySecurity acl = Directory.GetAccessControl(
                    dirPath,
                    AccessControlSections.Owner | AccessControlSections.Access);
                if (!IsStrictlyAdminAndSystemOwnedAndProtectedSecurity(acl, out rejectionReason))
                {
                    return false;
                }
                if ((File.GetAttributes(dirPath) & FileAttributes.ReparsePoint) != 0)
                {
                    rejectionReason = "Target resolved to a reparse point.";
                    return false;
                }
                return true;
            }
            catch (Exception ex)
            {
                rejectionReason = ex.Message;
                return false;
            }
        }

        public static void TryDeleteEmptyNonReparseDirectory(string dirPath)
        {
            try
            {
                if (Directory.Exists(dirPath) &&
                    (File.GetAttributes(dirPath) & FileAttributes.ReparsePoint) == 0 &&
                    Directory.GetFileSystemEntries(dirPath).Length == 0)
                {
                    Directory.Delete(dirPath, false);
                }
            }
            catch { }
        }

        private static void SweepChildQuarantineDirectories(string fullBase, string normExclude, bool requireAdminOwner)
        {
            foreach (string childDir in Directory.GetDirectories(fullBase, "KeyKeyWin-PendingDelete-*", SearchOption.TopDirectoryOnly))
            {
                try
                {
                    string candFull = Path.GetFullPath(childDir).TrimEnd('\\', '/');
                    if (!string.IsNullOrEmpty(normExclude) &&
                        string.Equals(candFull, normExclude, StringComparison.OrdinalIgnoreCase))
                    {
                        continue;
                    }
                    FileAttributes childAttrs = File.GetAttributes(candFull);
                    if ((childAttrs & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
                    {
                        continue;
                    }
                    if (requireAdminOwner)
                    {
                        string childReason;
                        if (!IsStrictlyAdminAndSystemOwnedAndProtected(candFull, out childReason))
                        {
                            continue;
                        }
                    }
                    foreach (string filePath in Directory.GetFiles(candFull, "*", SearchOption.TopDirectoryOnly))
                    {
                        try
                        {
                            if ((File.GetAttributes(filePath) & FileAttributes.ReparsePoint) != 0)
                            {
                                continue;
                            }
                            try { File.SetAttributes(filePath, FileAttributes.Normal); } catch { }
                            File.Delete(filePath);
                        }
                        catch { }
                    }
                    TryDeleteEmptyNonReparseDirectory(candFull);
                }
                catch { }
            }
        }

        private static bool IsMissingDirectoryRetryable(string fullBase, IOException ex)
        {
            return !Directory.Exists(fullBase) ||
                   (ex != null && ex.Message != null && ex.Message.IndexOf("(Win32 3)", StringComparison.Ordinal) >= 0);
        }

        private static void CreateOrAcceptTrustedDedicatedContainer(string fullBase)
        {
            bool created = false;
            try
            {
                CreateAdminOnlyDirectory(fullBase);
                created = true;
            }
            catch (IOException)
            {
                if (!Directory.Exists(fullBase))
                {
                    throw;
                }
            }
            string reason;
            if (IsStrictlyAdminAndSystemOwnedAndProtected(fullBase, out reason))
            {
                return;
            }
            if (!Directory.Exists(fullBase))
            {
                throw new DirectoryNotFoundException("Dedicated quarantine base '" + fullBase + "' disappeared during validation.");
            }
            if (created)
            {
                TryDeleteEmptyNonReparseDirectory(fullBase);
            }
            throw new UnauthorizedAccessException("Refusing dedicated quarantine base '" + fullBase + "': " + reason);
        }

        // Creates (atomically via CreateDirectoryW) or validates an existing dedicated
        // KeyKeyWin-PendingDelete container, rejecting reparse points and any directory not
        // strictly owned by and locked to Builtin\Administrators or NT AUTHORITY\SYSTEM (CWE-282 / CWE-367).
        // Safely upgrades an empty, non-reparse, trusted-admin-owned legacy (<= 1.0.8) inherited-ACL container
        // by deleting it and atomically recreating it via CreateDirectoryW (never path-based SetAccessControl).
        public static void EnsureTrustedDedicatedQuarantineContainer(string qBase)
        {
            if (string.IsNullOrWhiteSpace(qBase))
            {
                throw new ArgumentException("Quarantine base path must not be empty.", "qBase");
            }
            string fullBase = Path.GetFullPath(qBase);
            if (File.Exists(fullBase))
            {
                throw new IOException("Refusing dedicated quarantine base '" + fullBase + "' because a file exists at that path.");
            }
            if (!Directory.Exists(fullBase))
            {
                CreateOrAcceptTrustedDedicatedContainer(fullBase);
                return;
            }
            string reason;
            if (IsStrictlyAdminAndSystemOwnedAndProtected(fullBase, out reason))
            {
                return;
            }
            if (!Directory.Exists(fullBase))
            {
                throw new DirectoryNotFoundException("Dedicated quarantine base '" + fullBase + "' disappeared during validation.");
            }
            FileAttributes legacyAttrs = File.GetAttributes(fullBase);
            if ((legacyAttrs & (FileAttributes.Directory | FileAttributes.ReparsePoint)) == FileAttributes.Directory)
            {
                SecurityIdentifier legacyOwner = null;
                try
                {
                    DirectorySecurity ownerAcl = Directory.GetAccessControl(fullBase, AccessControlSections.Owner);
                    legacyOwner = ownerAcl.GetOwner(typeof(SecurityIdentifier)) as SecurityIdentifier;
                }
                catch
                {
                    if (!Directory.Exists(fullBase))
                    {
                        throw new DirectoryNotFoundException("Dedicated quarantine base '" + fullBase + "' disappeared while inspecting owner.");
                    }
                }
                if (IsTrustedElevatedOrAdminOwnerSid(legacyOwner))
                {
                    try
                    {
                        SweepChildQuarantineDirectories(fullBase, "", true);
                        if ((File.GetAttributes(fullBase) & FileAttributes.ReparsePoint) == 0 &&
                            Directory.GetFileSystemEntries(fullBase).Length == 0)
                        {
                            Directory.Delete(fullBase, false);
                            CreateOrAcceptTrustedDedicatedContainer(fullBase);
                            return;
                        }
                    }
                    catch (UnauthorizedAccessException)
                    {
                        throw;
                    }
                    catch (Exception ex)
                    {
                        if (!Directory.Exists(fullBase))
                        {
                            if (ex is DirectoryNotFoundException)
                            {
                                throw;
                            }
                            throw new DirectoryNotFoundException("Dedicated quarantine base '" + fullBase + "' disappeared during legacy container upgrade.", ex);
                        }
                        string postReason;
                        if (IsStrictlyAdminAndSystemOwnedAndProtected(fullBase, out postReason))
                        {
                            return;
                        }
                        reason = postReason + " (legacy upgrade failed: " + ex.Message + ")";
                    }
                }
            }
            throw new UnauthorizedAccessException("Refusing dedicated quarantine base '" + fullBase + "': " + reason);
        }

        // Canonical SSOT for creating a KeyKeyWin-PendingDelete-* child directory under baseDir.
        // Retries up to 3 times if a concurrent sweep or detached cleanup worker deletes an empty
        // dedicated container before child creation, then re-verifies baseDir while pinned non-empty.
        // Returns an optional no-FILE_SHARE_DELETE directory pin handle so concurrent sweeps cannot
        // delete the freshly created empty child directory before the caller finishes MoveFileExRename.
        public static string CreateProtectedQuarantineChildDirectory(string baseDir, bool applyAdminOnlyAcl = true)
        {
            IntPtr pinHandle;
            string qDir = CreateProtectedQuarantineChildDirectory(baseDir, applyAdminOnlyAcl, out pinHandle);
            CloseNativeHandle(pinHandle);
            return qDir;
        }

        public static string CreateProtectedQuarantineChildDirectory(string baseDir, bool applyAdminOnlyAcl, out IntPtr pinnedDirHandle)
        {
            pinnedDirHandle = IntPtr.Zero;
            if (string.IsNullOrWhiteSpace(baseDir))
            {
                throw new ArgumentException("Quarantine base path must not be empty.", "baseDir");
            }
            string fullBase = Path.GetFullPath(baseDir);
            string baseLeaf = Path.GetFileName(fullBase.TrimEnd('\\', '/'));
            bool isDedicatedContainer = string.Equals(baseLeaf, "KeyKeyWin-PendingDelete", StringComparison.OrdinalIgnoreCase);

            for (int attempt = 0; attempt < 3; ++attempt)
            {
                try
                {
                    if (applyAdminOnlyAcl && isDedicatedContainer)
                    {
                        EnsureTrustedDedicatedQuarantineContainer(fullBase);
                    }
                    else
                    {
                        if (File.Exists(fullBase))
                        {
                            throw new IOException("Refusing quarantine base directory '" + fullBase + "' because a non-directory entry exists there.");
                        }
                        if (!Directory.Exists(fullBase))
                        {
                            Directory.CreateDirectory(fullBase);
                        }
                        FileAttributes baseAttrs = File.GetAttributes(fullBase);
                        if ((baseAttrs & FileAttributes.Directory) == 0)
                        {
                            throw new IOException("Refusing quarantine base directory '" + fullBase + "' because a non-directory entry exists there.");
                        }
                        if ((baseAttrs & FileAttributes.ReparsePoint) != 0)
                        {
                            throw new IOException("Refusing quarantine base directory '" + fullBase + "' because it is a reparse point.");
                        }
                    }
                }
                catch (IOException ex)
                {
                    if (attempt < 2 && IsMissingDirectoryRetryable(fullBase, ex))
                    {
                        continue;
                    }
                    throw;
                }

                string qDir = Path.Combine(fullBase, "KeyKeyWin-PendingDelete-" + Guid.NewGuid().ToString("N"));
                IntPtr localPin = IntPtr.Zero;
                try
                {
                    if (applyAdminOnlyAcl)
                    {
                        CreateAdminOnlyDirectory(qDir);
                    }
                    else
                    {
                        Directory.CreateDirectory(qDir);
                        if ((File.GetAttributes(qDir) & FileAttributes.ReparsePoint) != 0)
                        {
                            throw new IOException("Newly created quarantine directory is unexpectedly a reparse point: " + qDir);
                        }
                    }

                    // Pin qDir immediately without FILE_SHARE_DELETE so concurrent SweepStaleQuarantineDirectories
                    // cannot delete this freshly created empty child before MoveFileExRename populates it.
                    localPin = CreateFileW(
                        qDir,
                        0x00100001u /*FILE_LIST_DIRECTORY | SYNCHRONIZE*/,
                        0x00000003u /*FILE_SHARE_READ | FILE_SHARE_WRITE (no FILE_SHARE_DELETE)*/,
                        IntPtr.Zero,
                        3u /*OPEN_EXISTING*/,
                        0x02000000u /*FILE_FLAG_BACKUP_SEMANTICS*/,
                        IntPtr.Zero);
                    if (localPin == new IntPtr(-1))
                    {
                        localPin = IntPtr.Zero;
                    }
                }
                catch (IOException ex)
                {
                    CloseNativeHandle(localPin);
                    localPin = IntPtr.Zero;
                    if (attempt < 2 && IsMissingDirectoryRetryable(fullBase, ex))
                    {
                        continue;
                    }
                    throw;
                }

                bool pinTransferred = false;
                try
                {
                    if ((File.GetAttributes(fullBase) & FileAttributes.ReparsePoint) != 0)
                    {
                        CloseNativeHandle(localPin);
                        localPin = IntPtr.Zero;
                        TryDeleteEmptyNonReparseDirectory(qDir);
                        throw new UnauthorizedAccessException("Refusing quarantine base directory '" + fullBase + "' because it resolved to a reparse point.");
                    }
                    if (applyAdminOnlyAcl && isDedicatedContainer)
                    {
                        string pinnedReason;
                        if (!IsStrictlyAdminAndSystemOwnedAndProtected(fullBase, out pinnedReason))
                        {
                            CloseNativeHandle(localPin);
                            localPin = IntPtr.Zero;
                            TryDeleteEmptyNonReparseDirectory(qDir);
                            if (!Directory.Exists(fullBase))
                            {
                                if (attempt < 2)
                                {
                                    continue;
                                }
                                throw new DirectoryNotFoundException("Dedicated quarantine base '" + fullBase + "' disappeared during post-pin verification.");
                            }
                            throw new UnauthorizedAccessException("Refusing dedicated quarantine base '" + fullBase + "': " + pinnedReason);
                        }
                    }
                    pinnedDirHandle = localPin;
                    pinTransferred = true;
                    return qDir;
                }
                catch (IOException ex)
                {
                    CloseNativeHandle(localPin);
                    localPin = IntPtr.Zero;
                    TryDeleteEmptyNonReparseDirectory(qDir);
                    if (attempt < 2 && IsMissingDirectoryRetryable(fullBase, ex))
                    {
                        continue;
                    }
                    throw;
                }
                finally
                {
                    if (!pinTransferred && localPin != IntPtr.Zero)
                    {
                        CloseNativeHandle(localPin);
                        localPin = IntPtr.Zero;
                        TryDeleteEmptyNonReparseDirectory(qDir);
                    }
                }
            }

            throw new IOException("Failed to create quarantine child directory under '" + fullBase + "' after retries.");
        }

        // Non-recursive, junction-safe stale KeyKeyWin-PendingDelete-* sweep shared by install and uninstall scripts.
        // When requireAdminOwner is true, validates strict Administrators/SYSTEM ownership and protected DACL on
        // dedicated KeyKeyWin-PendingDelete containers (not shared %SystemRoot%\Temp) and every child before deleting.
        public static void SweepStaleQuarantineDirectories(string baseDir, string excludeDir = null, bool requireAdminOwner = true)
        {
            try
            {
                if (string.IsNullOrWhiteSpace(baseDir))
                {
                    string sysRoot = Environment.GetEnvironmentVariable("SystemRoot");
                    if (string.IsNullOrWhiteSpace(sysRoot)) sysRoot = @"C:\Windows";
                    baseDir = Path.Combine(sysRoot, "Temp");
                }
                string fullBase = Path.GetFullPath(baseDir);
                if (!Directory.Exists(fullBase) || File.Exists(fullBase))
                {
                    return;
                }
                FileAttributes baseAttrs = File.GetAttributes(fullBase);
                if ((baseAttrs & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory)
                {
                    return;
                }
                string baseLeaf = Path.GetFileName(fullBase.TrimEnd('\\', '/'));
                bool isDedicatedContainer = string.Equals(baseLeaf, "KeyKeyWin-PendingDelete", StringComparison.OrdinalIgnoreCase);
                if (requireAdminOwner && isDedicatedContainer)
                {
                    string baseReason;
                    if (!IsStrictlyAdminAndSystemOwnedAndProtected(fullBase, out baseReason))
                    {
                        return;
                    }
                }
                string normExclude = string.IsNullOrWhiteSpace(excludeDir)
                    ? ""
                    : Path.GetFullPath(excludeDir).TrimEnd('\\', '/');

                SweepChildQuarantineDirectories(fullBase, normExclude, requireAdminOwner);

                if (isDedicatedContainer)
                {
                    string outerReason;
                    if (!requireAdminOwner || IsStrictlyAdminAndSystemOwnedAndProtected(fullBase, out outerReason))
                    {
                        TryDeleteEmptyNonReparseDirectory(fullBase);
                    }
                }
            }
            catch { }
        }

        // Atomically retires a locked/memory-mapped file onto the same NTFS volume into an admin-only
        // %SystemRoot%\Temp\KeyKeyWin-PendingDelete-* (or <DriveRoot>\KeyKeyWin-PendingDelete on other
        // ready fixed NTFS volumes) quarantine folder and schedules reboot deletion,
        // preventing in-place Copy-Item overwrites of mapped files (such as top-level KeyKeyLexicon.klm).
        public static bool TryRetireLockedFileOnVolume(string filePath)
        {
            return TryRetireLockedFileOnVolume(filePath, null, true, false);
        }

        public static bool TryRetireLockedFileOnVolume(
            string filePath,
            string overrideCrossDriveBaseForTest,
            bool applyAdminOnlyAcl,
            bool skipRebootScheduleForTest)
        {
            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath))
            {
                return true;
            }
            try
            {
                string fullPath = Path.GetFullPath(filePath);
                string qBase;
                bool isDedicatedCrossDriveBase;
                if (!string.IsNullOrWhiteSpace(overrideCrossDriveBaseForTest))
                {
                    qBase = Path.GetFullPath(overrideCrossDriveBaseForTest);
                    isDedicatedCrossDriveBase = true;
                }
                else
                {
                    string sysRoot = Environment.GetEnvironmentVariable("SystemRoot");
                    if (string.IsNullOrWhiteSpace(sysRoot)) sysRoot = @"C:\Windows";
                    qBase = Path.Combine(sysRoot, "Temp");
                    string fileRoot = Path.GetPathRoot(fullPath);
                    string baseRoot = Path.GetPathRoot(qBase);
                    if (string.IsNullOrWhiteSpace(fileRoot))
                    {
                        return false;
                    }
                    isDedicatedCrossDriveBase = !string.Equals(fileRoot, baseRoot, StringComparison.OrdinalIgnoreCase);
                    if (isDedicatedCrossDriveBase)
                    {
                        if (!IsFixedReadyNtfsRoot(fileRoot))
                        {
                            return false;
                        }
                        // Same-volume fallback under file's own root when installed on a non-system ready fixed NTFS drive
                        qBase = Path.Combine(fileRoot, "KeyKeyWin-PendingDelete");
                    }
                }

                string qDir;
                IntPtr qPin = IntPtr.Zero;
                bool retiredIntoDedicatedBase = isDedicatedCrossDriveBase;
                try
                {
                    qDir = CreateProtectedQuarantineChildDirectory(qBase, applyAdminOnlyAcl, out qPin);
                }
                catch (Exception ex)
                {
                    CloseNativeHandle(qPin);
                    qPin = IntPtr.Zero;
                    if (!isDedicatedCrossDriveBase || !(ex is UnauthorizedAccessException || ex is IOException))
                    {
                        throw;
                    }
                    string parentDir = Path.GetDirectoryName(fullPath);
                    if (string.IsNullOrWhiteSpace(parentDir) || !Directory.Exists(parentDir) ||
                        (File.GetAttributes(parentDir) & FileAttributes.ReparsePoint) != 0)
                    {
                        throw;
                    }
                    retiredIntoDedicatedBase = false;
                    qBase = parentDir;
                    string fallbackQDir = Path.Combine(parentDir, "KeyKeyWin-PendingDelete-" + Guid.NewGuid().ToString("N"));
                    if (applyAdminOnlyAcl)
                    {
                        CreateAdminOnlyDirectory(fallbackQDir);
                    }
                    else
                    {
                        Directory.CreateDirectory(fallbackQDir);
                        if ((File.GetAttributes(fallbackQDir) & FileAttributes.ReparsePoint) != 0)
                        {
                            throw new IOException("Newly created fallback quarantine directory is unexpectedly a reparse point: " + fallbackQDir);
                        }
                    }
                    qDir = fallbackQDir;
                    qPin = CreateFileW(
                        qDir,
                        0x00100001u,
                        0x00000003u,
                        IntPtr.Zero,
                        3u,
                        0x02000000u,
                        IntPtr.Zero);
                    if (qPin == new IntPtr(-1)) qPin = IntPtr.Zero;
                }

                string destPath = null;
                bool moved = false;
                try
                {
                    destPath = Path.Combine(qDir, "locked-" + Path.GetFileName(fullPath) + ".pending");
                    try { File.SetAttributes(fullPath, FileAttributes.Normal); } catch { }
                    moved = MoveFileExRename(fullPath, destPath, 0x1 /*MOVEFILE_REPLACE_EXISTING*/);
                }
                finally
                {
                    CloseNativeHandle(qPin);
                    qPin = IntPtr.Zero;
                }
                if (moved)
                {
                    if (!skipRebootScheduleForTest)
                    {
                        MoveFileExDeleteOnReboot(destPath, IntPtr.Zero, 0x4 /*MOVEFILE_DELAY_UNTIL_REBOOT*/);
                        MoveFileExDeleteOnReboot(qDir, IntPtr.Zero, 0x4 /*MOVEFILE_DELAY_UNTIL_REBOOT*/);
                        if (retiredIntoDedicatedBase)
                        {
                            MoveFileExDeleteOnReboot(qBase, IntPtr.Zero, 0x4 /*MOVEFILE_DELAY_UNTIL_REBOOT*/);
                        }
                    }
                    return true;
                }
                TryDeleteEmptyNonReparseDirectory(qDir);
                if (retiredIntoDedicatedBase)
                {
                    string outerReason;
                    if (!applyAdminOnlyAcl || IsStrictlyAdminAndSystemOwnedAndProtected(qBase, out outerReason))
                    {
                        TryDeleteEmptyNonReparseDirectory(qBase);
                    }
                }
            }
            catch { }
            return !File.Exists(filePath);
        }

        private static bool HasNonKeyKeyTipValues(RegistryKey subKey)
        {
            if (subKey == null) return false;
            foreach (string valName in subKey.GetValueNames())
            {
                if (!Regex.IsMatch(valName, @"^[0-9A-Fa-f]{4}:")) continue;
                if (ContainsKeyKeyOrExperimentalClsid(valName)) continue;
                return true;
            }
            return false;
        }

        // Captures whether a genuine Taiwan profile existed BEFORE any TIP teardown (either having
        // non-KeyKey TIPs in primary/mirror subkeys or a pre-existing CachedLanguageName).
        public static bool HasGenuineTwProfile(RegistryKey userHiveRoot)
        {
            if (userHiveRoot == null) return false;
            try
            {
                using (RegistryKey upKey = userHiveRoot.OpenSubKey(@"Control Panel\International\User Profile", false))
                {
                    if (upKey == null) return false;
                    var twTags = new List<string>();
                    object rawLangs = upKey.GetValue("Languages", null);
                    if (rawLangs is string[])
                    {
                        foreach (string s in (string[])rawLangs)
                        {
                            if (IsTwFamilyLangTag(s) && !ContainsIgnoreCase(twTags, s)) twTags.Add(s);
                        }
                    }
                    else if (rawLangs is string && IsTwFamilyLangTag((string)rawLangs))
                    {
                        twTags.Add((string)rawLangs);
                    }
                    foreach (string twName in twTags)
                    {
                        using (RegistryKey twSub = upKey.OpenSubKey(twName, false))
                        {
                            if (twSub != null)
                            {
                                if (HasNonKeyKeyTipValues(twSub)) return true;
                                string cachedName = twSub.GetValue("CachedLanguageName", "") as string;
                                if (!string.IsNullOrWhiteSpace(cachedName)) return true;
                            }
                        }
                        string mirrorPath = @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\" + twName;
                        using (RegistryKey mirrorSub = userHiveRoot.OpenSubKey(mirrorPath, false))
                        {
                            if (HasNonKeyKeyTipValues(mirrorSub)) return true;
                        }
                    }
                }
            }
            catch { }
            return false;
        }

        // Prunes a phantom zh-Hant-TW profile synthesized by Windows input.dll!InstallLayoutOrTip("0404:...", 0)
        // when an active HK-family profile already owns KeyKey's 0x0404 TIP (TransientLangId = 0x0404).
        // Inspects BOTH primary and mirrored TW subkeys BEFORE deleting anything, strictly preserving standalone
        // zh-Hant-TW users and any genuine TW profile with other TIPs or a pre-teardown CachedLanguageName.
        public static bool PruneSynthesizedDuplicateTwProfile(RegistryKey userHiveRoot, bool hadGenuineTwBefore = false)
        {
            if (userHiveRoot == null) return false;
            try
            {
                using (RegistryKey upKey = userHiveRoot.OpenSubKey(@"Control Panel\International\User Profile", true))
                {
                    if (upKey == null) return false;

                    var languages = new List<string>();
                    object rawLangs = upKey.GetValue("Languages", null);
                    if (rawLangs is string[])
                    {
                        foreach (string s in (string[])rawLangs)
                        {
                            if (!string.IsNullOrWhiteSpace(s)) languages.Add(s);
                        }
                    }
                    else if (rawLangs is string && !string.IsNullOrWhiteSpace((string)rawLangs))
                    {
                        languages.Add((string)rawLangs);
                    }

                    string activeHkSub = null;
                    foreach (string l in languages)
                    {
                        if (IsHkFamilyLangTag(l))
                        {
                            activeHkSub = l;
                            break;
                        }
                    }
                    if (string.IsNullOrEmpty(activeHkSub))
                    {
                        return false;
                    }

                    bool hkOwnsTip = false;
                    using (RegistryKey hkSub = upKey.OpenSubKey(activeHkSub, false))
                    {
                        if (hkSub != null && hkSub.GetValue(TipId, null) != null)
                        {
                            hkOwnsTip = true;
                        }
                    }
                    if (!hkOwnsTip)
                    {
                        return false;
                    }

                    var candidateTwNames = new List<string>();
                    foreach (string subName in upKey.GetSubKeyNames())
                    {
                        if (IsTwFamilyLangTag(subName) && !ContainsIgnoreCase(candidateTwNames, subName))
                        {
                            candidateTwNames.Add(subName);
                        }
                    }
                    foreach (string l in languages)
                    {
                        if (IsTwFamilyLangTag(l) && !ContainsIgnoreCase(candidateTwNames, l))
                        {
                            candidateTwNames.Add(l);
                        }
                    }
                    if (candidateTwNames.Count == 0)
                    {
                        return false;
                    }

                    var prunedTwNames = new List<string>();
                    foreach (string twName in candidateTwNames)
                    {
                        bool canPrune = true;
                        string mirrorPath = @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\" + twName;

                        using (RegistryKey twSub = upKey.OpenSubKey(twName, false))
                        {
                            if (twSub != null)
                            {
                                bool hasOtherTip = HasNonKeyKeyTipValues(twSub);
                                string cachedName = twSub.GetValue("CachedLanguageName", "") as string;
                                if (hasOtherTip || (hadGenuineTwBefore && !string.IsNullOrWhiteSpace(cachedName)))
                                {
                                    canPrune = false;
                                }
                            }
                        }

                        if (canPrune)
                        {
                            using (RegistryKey mirrorSub = userHiveRoot.OpenSubKey(mirrorPath, false))
                            {
                                if (HasNonKeyKeyTipValues(mirrorSub))
                                {
                                    canPrune = false;
                                }
                            }
                        }

                        if (!canPrune)
                        {
                            continue;
                        }

                        try { upKey.DeleteSubKeyTree(twName, false); } catch { }
                        try { userHiveRoot.DeleteSubKeyTree(mirrorPath, false); } catch { }
                        prunedTwNames.Add(twName);
                    }

                    if (prunedTwNames.Count == 0)
                    {
                        return false;
                    }

                    var filtered = new List<string>();
                    foreach (string l in languages)
                    {
                        if (!ContainsIgnoreCase(prunedTwNames, l))
                        {
                            filtered.Add(l);
                        }
                    }
                    if (filtered.Count >= 1 && filtered.Count < languages.Count)
                    {
                        upKey.SetValue("Languages", filtered.ToArray(), RegistryValueKind.MultiString);
                    }
                    return true;
                }
            }
            catch { }
            return false;
        }

        private static void EnsureCanonicalTipEnabledInTsf()
        {
            RunSta(() =>
            {
                object rawMgr = null;
                try
                {
                    Type comType = Type.GetTypeFromCLSID(ClsidTfInputProcessorProfiles, false);
                    if (comType == null) return;
                    rawMgr = Activator.CreateInstance(comType);
                    var profMgr = rawMgr as ITfInputProcessorProfileMgr;
                    Guid clsid = ClsidKeyKeyTextService;
                    Guid guidProfile = GuidKeyKeyProfile;
                    bool alreadyEnabled = false;
                    if (profMgr != null)
                    {
                        TF_INPUTPROCESSORPROFILE prof;
                        if (profMgr.GetProfile(TfProfileTypeInputProcessor, 0x0404, ref clsid, ref guidProfile, IntPtr.Zero, out prof) == 0 &&
                            (prof.dwFlags & TfIppFlagEnabled) != 0)
                        {
                            alreadyEnabled = true;
                        }
                    }
                    if (!alreadyEnabled)
                    {
                        var profiles = rawMgr as ITfInputProcessorProfiles;
                        if (profiles != null)
                        {
                            profiles.EnableLanguageProfile(ref clsid, 0x0404, ref guidProfile, 1);
                        }
                    }
                }
                catch { }
                finally
                {
                    if (rawMgr != null) { try { Marshal.ReleaseComObject(rawMgr); } catch { } }
                }
            });
        }

        public static bool ShouldReactivateTipAfterEnable(TipSessionSnapshot snap, bool forceActivateInSession)
        {
            if (forceActivateInSession)
            {
                return true;
            }
            return snap != null && snap.ActiveLangId != 0;
        }

        // Reconciles HKCU\Control Panel\International\User Profile\InputMethodOverride after
        // ReleaseActiveKeyKeyTipWithSnapshot's ILOT_UNINSTALL call, which causes Windows input.dll
        // to synthesize "0409:00000409" and strand newly launched processes in US English.
        public static void ReconcilePostUninstallInputMethodOverride(
            RegistryKey userHiveRoot,
            bool hadImoBefore,
            string origImo,
            bool willReactivateKeyKey)
        {
            if (userHiveRoot == null) return;
            try
            {
                using (RegistryKey upKey = userHiveRoot.OpenSubKey(@"Control Panel\International\User Profile", true))
                {
                    if (upKey == null) return;
                    string curImo = upKey.GetValue("InputMethodOverride", "") as string;
                    if (hadImoBefore && !string.IsNullOrWhiteSpace(origImo) && ContainsKeyKeyOrExperimentalClsid(origImo))
                    {
                        if (!string.Equals(curImo, TipId, StringComparison.OrdinalIgnoreCase))
                        {
                            upKey.SetValue("InputMethodOverride", TipId, RegistryValueKind.String);
                        }
                        return;
                    }
                    if (!hadImoBefore && !string.IsNullOrWhiteSpace(curImo) &&
                        !ContainsKeyKeyOrExperimentalClsid(curImo))
                    {
                        upKey.DeleteValue("InputMethodOverride", false);
                        return;
                    }
                    if (willReactivateKeyKey &&
                        string.Equals(curImo, "0409:00000409", StringComparison.OrdinalIgnoreCase))
                    {
                        upKey.DeleteValue("InputMethodOverride", false);
                    }
                }
            }
            catch { }
        }

        // Canonical SSOT additive TIP enablement for both current interactive user and loaded foreign SIDs.
        public static bool EnableKeyKeyTipForUser(
            string resolvedSid,
            bool isCurrentUser,
            string userKeyKeyDir = null,
            TipSessionSnapshot preSnap = null,
            bool forceActivateInSession = false)
        {
            if (isCurrentUser)
            {
                bool hadImoBefore = false;
                string origImo = null;
                try
                {
                    using (RegistryKey upBefore = Registry.CurrentUser.OpenSubKey(@"Control Panel\International\User Profile", false))
                    {
                        if (upBefore != null)
                        {
                            object rawImo = upBefore.GetValue("InputMethodOverride", null);
                            if (rawImo is string)
                            {
                                hadImoBefore = true;
                                origImo = (string)rawImo;
                            }
                        }
                    }
                }
                catch { }
                bool hadGenuineTwBefore = (preSnap != null && preSnap.HadGenuineTwProfile) ||
                                          HasGenuineTwProfile(Registry.CurrentUser);
                string priorLangTag = DetectActiveTraditionalChineseLang(Registry.CurrentUser);
                if (string.IsNullOrWhiteSpace(priorLangTag) && preSnap != null && !string.IsNullOrWhiteSpace(preSnap.PreferredLangTag))
                {
                    priorLangTag = preSnap.PreferredLangTag;
                }
                TipSessionSnapshot snap = null;
                try
                {
                    snap = ReleaseActiveKeyKeyTipWithSnapshot(LegacyTipIdHk, TipId, userKeyKeyDir, preSnap);
                }
                catch { }
                if (snap != null && snap.HadGenuineTwProfile)
                {
                    hadGenuineTwBefore = true;
                }

                if (snap != null && snap.ReleaseTimedOut)
                {
                    return false;
                }

                if (string.IsNullOrWhiteSpace(priorLangTag) && snap != null && !string.IsNullOrWhiteSpace(snap.PreferredLangTag))
                {
                    priorLangTag = snap.PreferredLangTag;
                }

                bool hadLegacy0C04 = (snap != null && snap.HadHkTip);
                if (string.IsNullOrWhiteSpace(priorLangTag) && hadLegacy0C04)
                {
                    priorLangTag = "zh-Hant-HK";
                }
                bool addedZhHk = false;
                bool hiveHadLegacy = false;
                PrepareUserProfileHiveForAdditive0404(Registry.CurrentUser, out hiveHadLegacy, out addedZhHk, priorLangTag);
                if (hiveHadLegacy) hadLegacy0C04 = true;

                if (hadLegacy0C04)
                {
                    InstallLayoutOrTipSafe(LegacyTipIdHk, IlotUninstall);
                    // Re-ensure Languages + TransientLangId = 0x0404 + TipId in case ILOT_UNINSTALL cleared zh-Hant-HK.
                    bool unusedLegacy;
                    bool unusedAdded;
                    string restoreTag = !string.IsNullOrWhiteSpace(priorLangTag) ? priorLangTag : "zh-Hant-HK";
                    PrepareUserProfileHiveForAdditive0404(Registry.CurrentUser, out unusedLegacy, out unusedAdded, restoreTag);
                }

                bool nativeOk = InstallLayoutOrTipSafe(TipId, 0);
                if (nativeOk)
                {
                    PruneSynthesizedDuplicateTwProfile(Registry.CurrentUser, hadGenuineTwBefore);
                    EnsureCanonicalTipEnabledInTsf();
                    bool shouldReactivate = ShouldReactivateTipAfterEnable(snap, forceActivateInSession);
                    ReconcilePostUninstallInputMethodOverride(
                        Registry.CurrentUser, hadImoBefore, origImo, shouldReactivate);
                    if (shouldReactivate)
                    {
                        try { ReactivateKeyKeyTip(0x0404); } catch { }
                    }
                }
                return nativeOk;
            }

            if (string.IsNullOrWhiteSpace(resolvedSid))
            {
                return false;
            }

            using (RegistryKey userHive = Registry.Users.OpenSubKey(resolvedSid, true))
            {
                if (userHive == null)
                {
                    throw new InvalidOperationException(
                        "Cannot enable KeyKey TIP ('" + TipId + "') for user SID '" + resolvedSid +
                        "' because registry hive HKEY_USERS\\" + resolvedSid +
                        " is not loaded. Sign in as that user and re-run installation.");
                }

                bool foreignHadGenuineTwBefore = HasGenuineTwProfile(userHive);
                string priorLangTag = DetectActiveTraditionalChineseLang(userHive);
                var subsWithTipBefore = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                var origTransientLangIds = new Dictionary<string, KeyValuePair<object, RegistryValueKind>>(StringComparer.OrdinalIgnoreCase);
                var subsWithoutTransientBefore = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                var subsWithoutCachedLangNameBefore = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                bool hadLanguagesValBefore = false;
                RegistryValueKind origLanguagesKind = RegistryValueKind.MultiString;
                string[] origLanguages = null;
                string origImo = null;
                bool hadImoBefore = false;
                bool hadZhHkSubBefore = false;
                bool hadAddedMarkerBefore = false;
                object origAddedMarker = null;
                var origLegacyEntries = new List<KeyValuePair<string, KeyValuePair<string, object>>>();

                using (RegistryKey stateCheck = userHive.OpenSubKey(@"Software\KeyKeyWin", false))
                {
                    if (stateCheck != null)
                    {
                        origAddedMarker = stateCheck.GetValue("AddedZhHkLanguageEntry", null);
                        hadAddedMarkerBefore = (origAddedMarker != null);
                    }
                }
                using (RegistryKey upCheck = userHive.OpenSubKey(@"Control Panel\International\User Profile", false))
                {
                    if (upCheck != null)
                    {
                        object rawLangsBefore = upCheck.GetValue("Languages", null);
                        if (rawLangsBefore is string[])
                        {
                            hadLanguagesValBefore = true;
                            origLanguagesKind = upCheck.GetValueKind("Languages");
                            origLanguages = (string[])rawLangsBefore;
                        }
                        else if (rawLangsBefore is string)
                        {
                            hadLanguagesValBefore = true;
                            origLanguagesKind = upCheck.GetValueKind("Languages");
                            origLanguages = new string[] { (string)rawLangsBefore };
                        }
                        object rawImoBefore = upCheck.GetValue("InputMethodOverride", null);
                        if (rawImoBefore is string)
                        {
                            hadImoBefore = true;
                            origImo = (string)rawImoBefore;
                        }
                        foreach (string subName in upCheck.GetSubKeyNames())
                        {
                            if (string.Equals(subName, "zh-Hant-HK", StringComparison.OrdinalIgnoreCase))
                            {
                                hadZhHkSubBefore = true;
                            }
                            if (!IsHkFamilyLangTag(subName) && !IsTwFamilyLangTag(subName)) continue;
                            using (RegistryKey sub = upCheck.OpenSubKey(subName, false))
                            {
                                if (sub == null) continue;
                                if (sub.GetValue(TipId, null) != null)
                                {
                                    subsWithTipBefore.Add(subName);
                                }
                                object rawTrans = sub.GetValue("TransientLangId", null);
                                if (rawTrans != null)
                                {
                                    origTransientLangIds[subName] = new KeyValuePair<object, RegistryValueKind>(
                                        rawTrans, sub.GetValueKind("TransientLangId"));
                                }
                                else
                                {
                                    subsWithoutTransientBefore.Add(subName);
                                }
                                if (sub.GetValue("CachedLanguageName", null) == null)
                                {
                                    subsWithoutCachedLangNameBefore.Add(subName);
                                }
                                foreach (string valName in sub.GetValueNames())
                                {
                                    if (ContainsKeyKeyOrExperimentalClsid(valName) &&
                                        !string.Equals(valName, TipId, StringComparison.OrdinalIgnoreCase))
                                    {
                                        origLegacyEntries.Add(new KeyValuePair<string, KeyValuePair<string, object>>(
                                            subName, new KeyValuePair<string, object>(valName, sub.GetValue(valName, 1))));
                                    }
                                }
                            }
                        }
                    }
                }

                bool hadLegacy0C04 = false;
                bool addedZhHk = false;
                bool uninstalledLegacy0C04 = false;

                Func<string> rollbackForeignHive = () =>
                {
                    string rollbackNote = "";
                    try
                    {
                        using (RegistryKey upRollback = userHive.OpenSubKey(@"Control Panel\International\User Profile", true))
                        {
                            if (upRollback != null)
                            {
                                foreach (string subName in upRollback.GetSubKeyNames())
                                {
                                    if (!IsHkFamilyLangTag(subName) && !IsTwFamilyLangTag(subName)) continue;
                                    using (RegistryKey sub = upRollback.OpenSubKey(subName, true))
                                    {
                                        if (sub == null) continue;
                                        if (!subsWithTipBefore.Contains(subName))
                                        {
                                            sub.DeleteValue(TipId, false);
                                        }
                                        KeyValuePair<object, RegistryValueKind> savedTrans;
                                        if (origTransientLangIds.TryGetValue(subName, out savedTrans))
                                        {
                                            sub.SetValue("TransientLangId", savedTrans.Key, savedTrans.Value);
                                        }
                                        else if (subsWithoutTransientBefore.Contains(subName))
                                        {
                                            sub.DeleteValue("TransientLangId", false);
                                        }
                                        if (subsWithoutCachedLangNameBefore.Contains(subName))
                                        {
                                            sub.DeleteValue("CachedLanguageName", false);
                                        }
                                    }
                                }
                                if (hadLanguagesValBefore)
                                {
                                    if (origLanguagesKind == RegistryValueKind.String || origLanguagesKind == RegistryValueKind.ExpandString)
                                    {
                                        string singleLang = (origLanguages != null && origLanguages.Length > 0) ? origLanguages[0] : "";
                                        upRollback.SetValue("Languages", singleLang, origLanguagesKind);
                                    }
                                    else
                                    {
                                        upRollback.SetValue("Languages", origLanguages ?? new string[0], origLanguagesKind);
                                    }
                                }
                                else
                                {
                                    upRollback.DeleteValue("Languages", false);
                                }
                                if (!hadZhHkSubBefore)
                                {
                                    try { upRollback.DeleteSubKeyTree("zh-Hant-HK", false); } catch { }
                                }
                                if (hadImoBefore)
                                {
                                    upRollback.SetValue("InputMethodOverride", origImo, RegistryValueKind.String);
                                }
                                else
                                {
                                    upRollback.DeleteValue("InputMethodOverride", false);
                                }
                                foreach (KeyValuePair<string, KeyValuePair<string, object>> leg in origLegacyEntries)
                                {
                                    using (RegistryKey sub = upRollback.CreateSubKey(leg.Key))
                                    {
                                        if (sub != null)
                                        {
                                            sub.SetValue(leg.Value.Key, leg.Value.Value ?? 1, RegistryValueKind.DWord);
                                        }
                                    }
                                }
                            }
                        }
                        using (RegistryKey stateRollback = userHive.OpenSubKey(@"Software\KeyKeyWin", true))
                        {
                            if (stateRollback != null)
                            {
                                if (hadAddedMarkerBefore)
                                {
                                    stateRollback.SetValue("AddedZhHkLanguageEntry", origAddedMarker, RegistryValueKind.DWord);
                                }
                                else
                                {
                                    stateRollback.DeleteValue("AddedZhHkLanguageEntry", false);
                                }
                            }
                        }
                        if (uninstalledLegacy0C04)
                        {
                            bool legRestored = InstallLayoutOrTipUserRegSafe(resolvedSid, LegacyTipIdHk, IlotNoApplyToCurrentSession);
                            if (!legRestored)
                            {
                                rollbackNote = " Restoring legacy 0C04 KeyKey profile also failed.";
                            }
                        }
                    }
                    catch (Exception rbEx)
                    {
                        rollbackNote = " Rollback error: " + rbEx.Message;
                    }
                    return rollbackNote;
                };

                bool nativeUserOk = false;
                try
                {
                    PrepareUserProfileHiveForAdditive0404(userHive, out hadLegacy0C04, out addedZhHk, priorLangTag);

                    if (hadLegacy0C04)
                    {
                        uninstalledLegacy0C04 = true;
                        InstallLayoutOrTipUserRegSafe(resolvedSid, LegacyTipIdHk, IlotUninstall | IlotNoApplyToCurrentSession);
                        bool unusedLegacy;
                        bool unusedAdded;
                        string restoreTag = !string.IsNullOrWhiteSpace(priorLangTag) ? priorLangTag : "zh-Hant-HK";
                        PrepareUserProfileHiveForAdditive0404(userHive, out unusedLegacy, out unusedAdded, restoreTag);
                    }

                    nativeUserOk = InstallLayoutOrTipUserRegSafe(resolvedSid, TipId, IlotNoApplyToCurrentSession);
                    if (nativeUserOk)
                    {
                        PruneSynthesizedDuplicateTwProfile(userHive, foreignHadGenuineTwBefore);
                    }
                }
                catch (Exception mutEx)
                {
                    string rollbackNote = rollbackForeignHive();
                    throw new InvalidOperationException(
                        "Failed while preparing/enabling KeyKey TIP ('" + TipId + "') for user SID '" + resolvedSid +
                        "': " + mutEx.Message + rollbackNote,
                        mutEx);
                }

                if (!nativeUserOk)
                {
                    string rollbackNote = rollbackForeignHive();
                    throw new InvalidOperationException(
                        "Failed to enable KeyKey TIP ('" + TipId + "') for user SID '" + resolvedSid +
                        "' via InstallLayoutOrTipUserReg." + rollbackNote +
                        " Sign in as that user and add KeyKey in Settings > Time & language > Language & region.");
                }
                return true;
            }
        }

        public static void ReactivateKeyKeyTip(ushort langId)
        {
            RunSta(() =>
            {
                object rawMgr = null;
                try
                {
                    Type comType = Type.GetTypeFromCLSID(ClsidTfInputProcessorProfiles, false);
                    if (comType != null)
                    {
                        rawMgr = Activator.CreateInstance(comType);
                        Guid clsid = ClsidKeyKeyTextService;
                        Guid guidProfile = GuidKeyKeyProfile;
                        var profiles = rawMgr as ITfInputProcessorProfiles;
                        if (profiles != null)
                        {
                            try { profiles.SetDefaultLanguageProfile(langId, ref clsid, ref guidProfile); } catch { }
                        }
                        var profMgr = rawMgr as ITfInputProcessorProfileMgr;
                        if (profMgr != null)
                        {
                            profMgr.ActivateProfile(
                                TfProfileTypeInputProcessor,
                                langId,
                                ref clsid,
                                ref guidProfile,
                                IntPtr.Zero,
                                TfIppmfForSession | TfIppmfEnableProfile);
                        }
                    }
                }
                catch { }
                finally
                {
                    if (rawMgr != null) { try { Marshal.ReleaseComObject(rawMgr); } catch { } }
                }
            });
        }

        public static DirectorySecurity BuildAdminOnlyDirectorySecurity()
        {
            return BuildAdminOnlyDirectorySecurity(false);
        }

        public static DirectorySecurity BuildAdminOnlyDirectorySecurity(bool includeExplicitOwner)
        {
            var sec = new DirectorySecurity();
            sec.SetAccessRuleProtection(true, false);
            var admins = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
            var system = new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null);
            if (includeExplicitOwner)
            {
                bool isSystem = false;
                using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                {
                    if (id != null && id.User != null && id.User.Equals(system))
                    {
                        isSystem = true;
                    }
                }
                sec.SetOwner(isSystem ? system : admins);
            }
            sec.AddAccessRule(new FileSystemAccessRule(
                admins,
                FileSystemRights.FullControl,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                AccessControlType.Allow));
            sec.AddAccessRule(new FileSystemAccessRule(
                system,
                FileSystemRights.FullControl,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                AccessControlType.Allow));
            return sec;
        }

        private static bool TryCreateNewDirectoryWithSecurity(string dirPath, DirectorySecurity security, out int win32Error)
        {
            win32Error = 0;
            byte[] sdBytes = security.GetSecurityDescriptorBinaryForm();
            IntPtr pSd = Marshal.AllocHGlobal(sdBytes.Length);
            try
            {
                Marshal.Copy(sdBytes, 0, pSd, sdBytes.Length);
                var sa = new SECURITY_ATTRIBUTES
                {
                    nLength = Marshal.SizeOf(typeof(SECURITY_ATTRIBUTES)),
                    lpSecurityDescriptor = pSd,
                    bInheritHandle = 0
                };
                if (!CreateDirectoryW(dirPath, ref sa))
                {
                    win32Error = Marshal.GetLastWin32Error();
                    return false;
                }
            }
            finally
            {
                Marshal.FreeHGlobal(pSd);
            }

            if ((File.GetAttributes(dirPath) & FileAttributes.ReparsePoint) != 0)
            {
                throw new IOException("Newly created directory is unexpectedly a reparse point: " + dirPath);
            }
            return true;
        }

        // Atomically creates a brand-new directory via Win32 CreateDirectoryW with the supplied
        // SECURITY_DESCRIPTOR. Unlike Directory.CreateDirectory(path, ds), CreateDirectoryW fails
        // with ERROR_ALREADY_EXISTS (183) if an unprivileged user pre-created or planted a junction
        // at dirPath, eliminating pre-creation TOCTOU in %ProgramData%.
        public static void CreateNewDirectoryWithSecurity(string dirPath, DirectorySecurity security)
        {
            if (string.IsNullOrWhiteSpace(dirPath))
            {
                throw new ArgumentException("Directory path must not be empty.", "dirPath");
            }
            if (security == null)
            {
                throw new ArgumentNullException("security");
            }
            int err;
            if (!TryCreateNewDirectoryWithSecurity(dirPath, security, out err))
            {
                throw new IOException("CreateDirectoryW failed for '" + dirPath + "' (Win32 " + err + ").");
            }
        }

        public static void CreateAdminOnlyDirectory(string dirPath)
        {
            if (string.IsNullOrWhiteSpace(dirPath))
            {
                throw new ArgumentException("Directory path must not be empty.", "dirPath");
            }
            if (IsCurrentProcessElevatedAdminOrSystem())
            {
                int err;
                if (TryCreateNewDirectoryWithSecurity(dirPath, BuildAdminOnlyDirectorySecurity(true), out err))
                {
                    return;
                }
                if (err != 1307 /*ERROR_INVALID_OWNER*/)
                {
                    throw new IOException("CreateDirectoryW failed for '" + dirPath + "' (Win32 " + err + ").");
                }
            }
            CreateNewDirectoryWithSecurity(dirPath, BuildAdminOnlyDirectorySecurity(false));
        }

        // Canonical Win32 CommandLineToArgvW argument quoter (handles spaces, embedded quotes, and
        // trailing backslashes like C:\KeyKey\ without escaping the closing quote).
        public static string QuoteCommandLineArg(string val)
        {
            if (string.IsNullOrEmpty(val)) return "\"\"";
            var sb = new StringBuilder();
            sb.Append('"');
            int backslashes = 0;
            for (int i = 0; i < val.Length; ++i)
            {
                char ch = val[i];
                if (ch == '\\')
                {
                    backslashes++;
                }
                else if (ch == '"')
                {
                    sb.Append('\\', backslashes * 2 + 1);
                    sb.Append('"');
                    backslashes = 0;
                }
                else
                {
                    if (backslashes > 0)
                    {
                        sb.Append('\\', backslashes);
                        backslashes = 0;
                    }
                    sb.Append(ch);
                }
            }
            if (backslashes > 0)
            {
                sb.Append('\\', backslashes * 2);
            }
            sb.Append('"');
            return sb.ToString();
        }

        private static readonly Guid ClsidShellLink = new Guid("00021401-0000-0000-C000-000000000046");
        private const uint TokenQuery = 0x0008;
        private const string UninstallRegistrySubKey = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\KeyKeyWin";

        [ComImport]
        [Guid("000214F9-0000-0000-C000-000000000046")]
        [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IShellLinkW
        {
            [PreserveSig] int GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszFile, int cch, IntPtr pfd, uint fFlags);
            [PreserveSig] int GetIDList(out IntPtr ppidl);
            [PreserveSig] int SetIDList(IntPtr pidl);
            [PreserveSig] int GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszName, int cch);
            [PreserveSig] int SetDescription([MarshalAs(UnmanagedType.LPWStr)] string pszName);
            [PreserveSig] int GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszDir, int cch);
            [PreserveSig] int SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string pszDir);
            [PreserveSig] int GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszArgs, int cch);
            [PreserveSig] int SetArguments([MarshalAs(UnmanagedType.LPWStr)] string pszArgs);
            [PreserveSig] int GetHotkey(out ushort pwHotkey);
            [PreserveSig] int SetHotkey(ushort wHotkey);
            [PreserveSig] int GetShowCmd(out int piShowCmd);
            [PreserveSig] int SetShowCmd(int iShowCmd);
            [PreserveSig] int GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszIconPath, int cch, out int piIcon);
            [PreserveSig] int SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string pszIconPath, int iIcon);
            [PreserveSig] int SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string pszPathRel, uint dwReserved);
            [PreserveSig] int Resolve(IntPtr hwnd, uint fFlags);
            [PreserveSig] int SetPath([MarshalAs(UnmanagedType.LPWStr)] string pszFile);
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool CreateHardLinkW(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);

        [DllImport("wtsapi32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool WTSQuerySessionInformationW(
            IntPtr hServer,
            int sessionId,
            int wtsInfoClass,
            out IntPtr ppBuffer,
            out int pBytesReturned);

        [DllImport("wtsapi32.dll", ExactSpelling = true)]
        private static extern void WTSFreeMemory(IntPtr pMemory);

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern IntPtr GetCurrentProcess();

        [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr OpenProcess(uint dwDesiredAccess, bool bInheritHandle, int dwProcessId);

        [DllImport("advapi32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool OpenProcessToken(IntPtr ProcessHandle, uint DesiredAccess, out IntPtr TokenHandle);

        [StructLayout(LayoutKind.Sequential)]
        private struct LUID
        {
            public uint LowPart;
            public int HighPart;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct LUID_AND_ATTRIBUTES
        {
            public LUID Luid;
            public uint Attributes;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct PRIVILEGE_SET
        {
            public uint PrivilegeCount;
            public uint Control;
            public LUID_AND_ATTRIBUTES Privilege;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct TOKEN_PRIVILEGES
        {
            public uint PrivilegeCount;
            public LUID Luid;
            public uint Attributes;
        }

        private const uint PRIVILEGE_SET_ALL_NECESSARY = 1;

        [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern bool LookupPrivilegeValueW(string lpSystemName, string lpName, out LUID lpLuid);

        [DllImport("advapi32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool AdjustTokenPrivileges(
            IntPtr TokenHandle,
            bool DisableAllPrivileges,
            ref TOKEN_PRIVILEGES NewState,
            uint BufferLength,
            out TOKEN_PRIVILEGES PreviousState,
            out uint ReturnLength);

        [DllImport("advapi32.dll", EntryPoint = "AdjustTokenPrivileges", SetLastError = true, ExactSpelling = true)]
        private static extern bool AdjustTokenPrivilegesNoPrev(
            IntPtr TokenHandle,
            bool DisableAllPrivileges,
            ref TOKEN_PRIVILEGES NewState,
            uint BufferLength,
            IntPtr PreviousState,
            IntPtr ReturnLength);

        [DllImport("advapi32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool PrivilegeCheck(
            IntPtr ClientToken,
            ref PRIVILEGE_SET RequiredPrivileges,
            out int pfResult);

        [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool CloseHandle(IntPtr hObject);

        private const int WtsUserName = 5;
        private const int WtsDomainName = 7;
        private const uint ProcessQueryLimitedInformation = 0x1000;
        private const uint TokenAdjustPrivileges = 0x0020;
        private const uint SePrivilegeEnabled = 0x00000002;

        public static bool IsCurrentProcessPrivilegeEnabled(string privilegeName)
        {
            if (string.IsNullOrWhiteSpace(privilegeName)) return false;
            IntPtr tokenHandle = IntPtr.Zero;
            try
            {
                if (!OpenProcessToken(GetCurrentProcess(), TokenQuery, out tokenHandle) || tokenHandle == IntPtr.Zero)
                {
                    tokenHandle = IntPtr.Zero;
                    return false;
                }
                LUID luid;
                if (!LookupPrivilegeValueW(null, privilegeName, out luid))
                {
                    return false;
                }
                PRIVILEGE_SET ps = new PRIVILEGE_SET
                {
                    PrivilegeCount = 1,
                    Control = PRIVILEGE_SET_ALL_NECESSARY,
                    Privilege = new LUID_AND_ATTRIBUTES
                    {
                        Luid = luid,
                        Attributes = 0
                    }
                };
                int enabledFlag = 0;
                if (!PrivilegeCheck(tokenHandle, ref ps, out enabledFlag))
                {
                    return false;
                }
                return enabledFlag != 0;
            }
            catch
            {
                return false;
            }
            finally
            {
                if (tokenHandle != IntPtr.Zero)
                {
                    try { CloseHandle(tokenHandle); } catch { }
                }
            }
        }

        private static bool TryEnableCurrentProcessPrivilege(
            string privilegeName,
            out IntPtr tokenHandle,
            out TOKEN_PRIVILEGES previousState,
            out bool mustRestore)
        {
            tokenHandle = IntPtr.Zero;
            previousState = new TOKEN_PRIVILEGES();
            mustRestore = false;
            try
            {
                if (!OpenProcessToken(GetCurrentProcess(), TokenAdjustPrivileges | TokenQuery, out tokenHandle) || tokenHandle == IntPtr.Zero)
                {
                    tokenHandle = IntPtr.Zero;
                    return false;
                }
                LUID luid;
                if (!LookupPrivilegeValueW(null, privilegeName, out luid))
                {
                    CloseHandle(tokenHandle);
                    tokenHandle = IntPtr.Zero;
                    return false;
                }
                TOKEN_PRIVILEGES newState = new TOKEN_PRIVILEGES
                {
                    PrivilegeCount = 1,
                    Luid = luid,
                    Attributes = SePrivilegeEnabled
                };
                uint returnLen = 0;
                bool ok = AdjustTokenPrivileges(
                    tokenHandle,
                    false,
                    ref newState,
                    (uint)Marshal.SizeOf(typeof(TOKEN_PRIVILEGES)),
                    out previousState,
                    out returnLen);
                int err = Marshal.GetLastWin32Error();
                if (!ok || err != 0)
                {
                    CloseHandle(tokenHandle);
                    tokenHandle = IntPtr.Zero;
                    return false;
                }
                mustRestore = (previousState.PrivilegeCount > 0);
                return true;
            }
            catch
            {
                if (tokenHandle != IntPtr.Zero)
                {
                    try { CloseHandle(tokenHandle); } catch { }
                    tokenHandle = IntPtr.Zero;
                }
                return false;
            }
        }

        private static bool RestoreCurrentProcessPrivilege(IntPtr tokenHandle, ref TOKEN_PRIVILEGES previousState, bool mustRestore)
        {
            if (tokenHandle == IntPtr.Zero) return !mustRestore;
            try
            {
                if (!mustRestore || previousState.PrivilegeCount == 0)
                {
                    return true;
                }
                bool ok = AdjustTokenPrivilegesNoPrev(tokenHandle, false, ref previousState, 0, IntPtr.Zero, IntPtr.Zero);
                int err = Marshal.GetLastWin32Error();
                if (!ok || err != 0)
                {
                    try
                    {
                        Console.Error.WriteLine(
                            "[KeyKeyInstall] Warning: RestoreCurrentProcessPrivilege failed (Win32 error " +
                            err.ToString(CultureInfo.InvariantCulture) + ").");
                    }
                    catch { }
                    return false;
                }
                return true;
            }
            catch (Exception ex)
            {
                try { Console.Error.WriteLine("[KeyKeyInstall] Warning: RestoreCurrentProcessPrivilege threw: " + ex.Message); } catch { }
                return false;
            }
            finally
            {
                try { CloseHandle(tokenHandle); } catch { }
            }
        }

        public static string VerifyProcessPrivilegeEnableAndRestoreRoundTrip()
        {
            string[] candidates = new string[]
            {
                "SeRestorePrivilege",
                "SeTakeOwnershipPrivilege",
                "SeIncreaseWorkingSetPrivilege",
                "SeTimeZonePrivilege",
                "SeShutdownPrivilege",
                "SeUndockPrivilege"
            };
            for (int i = 0; i < candidates.Length; ++i)
            {
                string cand = candidates[i];
                if (IsCurrentProcessPrivilegeEnabled(cand))
                {
                    continue;
                }
                IntPtr tok = IntPtr.Zero;
                TOKEN_PRIVILEGES prev = new TOKEN_PRIVILEGES();
                bool mustRestore = false;
                if (!TryEnableCurrentProcessPrivilege(cand, out tok, out prev, out mustRestore))
                {
                    continue;
                }
                try
                {
                    if (!mustRestore || prev.PrivilegeCount != 1)
                    {
                        throw new InvalidOperationException(
                            "TryEnableCurrentProcessPrivilege('" + cand + "') did not capture a restorable previous state.");
                    }
                    if (!IsCurrentProcessPrivilegeEnabled(cand))
                    {
                        throw new InvalidOperationException(
                            "TryEnableCurrentProcessPrivilege('" + cand + "') returned true, but PrivilegeCheck still reports disabled.");
                    }
                    IntPtr tokToRestore = tok;
                    tok = IntPtr.Zero;
                    bool restored = RestoreCurrentProcessPrivilege(tokToRestore, ref prev, mustRestore);
                    if (!restored)
                    {
                        throw new InvalidOperationException(
                            "RestoreCurrentProcessPrivilege('" + cand + "') returned false.");
                    }
                    if (IsCurrentProcessPrivilegeEnabled(cand))
                    {
                        throw new InvalidOperationException(
                            "RestoreCurrentProcessPrivilege('" + cand + "') left privilege enabled on the process token.");
                    }
                    return cand;
                }
                finally
                {
                    if (tok != IntPtr.Zero)
                    {
                        RestoreCurrentProcessPrivilege(tok, ref prev, mustRestore);
                    }
                }
            }
            throw new InvalidOperationException(
                "VerifyProcessPrivilegeEnableAndRestoreRoundTrip could not find any disabled privilege on the current process token to enable and restore.");
        }

        private static void RunStaThrowing(Action action)
        {
            Exception captured = null;
            var t = new Thread(() =>
            {
                try
                {
                    action();
                }
                catch (Exception ex)
                {
                    captured = ex;
                }
            });
            t.IsBackground = true;
            t.SetApartmentState(ApartmentState.STA);
            t.Start();
            if (!t.Join(60000))
            {
                throw new TimeoutException("STA COM operation timed out.");
            }
            if (captured != null)
            {
                throw new InvalidOperationException(captured.Message, captured);
            }
        }

        // Creates a Windows .lnk shortcut directly through Shell COM IShellLinkW + IPersistFile
        // (zero Windows Script Host / wshom.ocx dependency).
        public static void CreateShortcutLnk(
            string shortcutPath,
            string targetPath,
            string workingDirectory,
            string iconPath,
            int iconIndex,
            string description)
        {
            if (string.IsNullOrWhiteSpace(shortcutPath))
                throw new ArgumentException("Shortcut path must not be empty.", "shortcutPath");
            if (string.IsNullOrWhiteSpace(targetPath))
                throw new ArgumentException("Target path must not be empty.", "targetPath");

            string parentDir = Path.GetDirectoryName(shortcutPath);
            if (!string.IsNullOrEmpty(parentDir))
            {
                Directory.CreateDirectory(parentDir);
            }

            RunStaThrowing(() =>
            {
                object rawLink = null;
                try
                {
                    Type shellLinkType = Type.GetTypeFromCLSID(ClsidShellLink, true);
                    rawLink = Activator.CreateInstance(shellLinkType);
                    var link = (IShellLinkW)rawLink;
                    Marshal.ThrowExceptionForHR(link.SetPath(targetPath));
                    if (!string.IsNullOrEmpty(workingDirectory))
                    {
                        Marshal.ThrowExceptionForHR(link.SetWorkingDirectory(workingDirectory));
                    }
                    if (!string.IsNullOrEmpty(iconPath))
                    {
                        Marshal.ThrowExceptionForHR(link.SetIconLocation(iconPath, iconIndex));
                    }
                    if (!string.IsNullOrEmpty(description))
                    {
                        Marshal.ThrowExceptionForHR(link.SetDescription(description));
                    }
                    var persist = (IPersistFile)rawLink;
                    persist.Save(shortcutPath, true);
                }
                finally
                {
                    if (rawLink != null)
                    {
                        try { Marshal.FinalReleaseComObject(rawLink); } catch { }
                    }
                }
            });
        }

        public static string ReadShortcutTargetForTest(
            string shortcutPath,
            out string workingDir,
            out string description,
            out string iconPath,
            out int iconIndex)
        {
            string targetOut = "";
            string workOut = "";
            string descOut = "";
            string iconOut = "";
            int idxOut = 0;

            RunStaThrowing(() =>
            {
                object rawLink = null;
                try
                {
                    Type shellLinkType = Type.GetTypeFromCLSID(ClsidShellLink, true);
                    rawLink = Activator.CreateInstance(shellLinkType);
                    var persist = (IPersistFile)rawLink;
                    persist.Load(shortcutPath, 0);
                    var link = (IShellLinkW)rawLink;
                    var sbTarget = new StringBuilder(1024);
                    var sbWork = new StringBuilder(1024);
                    var sbDesc = new StringBuilder(1024);
                    var sbIcon = new StringBuilder(1024);
                    Marshal.ThrowExceptionForHR(link.GetPath(sbTarget, sbTarget.Capacity, IntPtr.Zero, 0));
                    Marshal.ThrowExceptionForHR(link.GetWorkingDirectory(sbWork, sbWork.Capacity));
                    Marshal.ThrowExceptionForHR(link.GetDescription(sbDesc, sbDesc.Capacity));
                    int iIdx;
                    Marshal.ThrowExceptionForHR(link.GetIconLocation(sbIcon, sbIcon.Capacity, out iIdx));
                    targetOut = sbTarget.ToString();
                    workOut = sbWork.ToString();
                    descOut = sbDesc.ToString();
                    iconOut = sbIcon.ToString();
                    idxOut = iIdx;
                }
                finally
                {
                    if (rawLink != null)
                    {
                        try { Marshal.FinalReleaseComObject(rawLink); } catch { }
                    }
                }
            });

            workingDir = workOut;
            description = descOut;
            iconPath = iconOut;
            iconIndex = idxOut;
            return targetOut;
        }

        private static string TryQueryWtsSessionString(int sessionId, int infoClass)
        {
            IntPtr pBuf = IntPtr.Zero;
            int bytes = 0;
            try
            {
                if (!WTSQuerySessionInformationW(IntPtr.Zero, sessionId, infoClass, out pBuf, out bytes) ||
                    pBuf == IntPtr.Zero || bytes <= 0)
                {
                    return null;
                }
                string val = Marshal.PtrToStringUni(pBuf);
                return string.IsNullOrWhiteSpace(val) ? null : val.Trim();
            }
            catch
            {
                return null;
            }
            finally
            {
                if (pBuf != IntPtr.Zero)
                {
                    try { WTSFreeMemory(pBuf); } catch { }
                }
            }
        }

        // Resolves the interactive desktop session owner's SID without WMI or PROCESS_ALL_ACCESS:
        // primary path uses inbox wtsapi32!WTSQuerySessionInformationW (works across Over-the-Shoulder
        // UAC without SeDebugPrivilege and never opens explorer.exe); fallback opens explorer.exe
        // strictly with least-privilege PROCESS_QUERY_LIMITED_INFORMATION (0x1000).
        public static string TryResolveDesktopExplorerOwnerSid()
        {
            int mySessionId;
            try
            {
                mySessionId = Process.GetCurrentProcess().SessionId;
            }
            catch
            {
                return null;
            }

            try
            {
                string userName = TryQueryWtsSessionString(mySessionId, WtsUserName);
                if (!string.IsNullOrWhiteSpace(userName))
                {
                    string domainName = TryQueryWtsSessionString(mySessionId, WtsDomainName);
                    NTAccount account = !string.IsNullOrWhiteSpace(domainName)
                        ? new NTAccount(domainName, userName)
                        : new NTAccount(userName);
                    var sid = account.Translate(typeof(SecurityIdentifier)) as SecurityIdentifier;
                    if (sid != null && !string.IsNullOrWhiteSpace(sid.Value))
                    {
                        return sid.Value;
                    }
                }
            }
            catch { }

            Process[] explorers = null;
            try
            {
                explorers = Process.GetProcessesByName("explorer");
            }
            catch
            {
                return null;
            }

            string foundSid = null;
            for (int i = 0; i < explorers.Length; ++i)
            {
                Process proc = explorers[i];
                try
                {
                    if (foundSid == null && proc.SessionId == mySessionId)
                    {
                        IntPtr hProc = IntPtr.Zero;
                        IntPtr hToken = IntPtr.Zero;
                        try
                        {
                            hProc = OpenProcess(ProcessQueryLimitedInformation, false, proc.Id);
                            if (hProc != IntPtr.Zero && OpenProcessToken(hProc, TokenQuery, out hToken) && hToken != IntPtr.Zero)
                            {
                                using (var wi = new WindowsIdentity(hToken))
                                {
                                    if (wi.User != null && !string.IsNullOrWhiteSpace(wi.User.Value))
                                    {
                                        foundSid = wi.User.Value;
                                    }
                                }
                            }
                        }
                        catch { }
                        finally
                        {
                            if (hToken != IntPtr.Zero)
                            {
                                try { CloseHandle(hToken); } catch { }
                            }
                            if (hProc != IntPtr.Zero)
                            {
                                try { CloseHandle(hProc); } catch { }
                            }
                        }
                    }
                }
                catch { }
                finally
                {
                    try { proc.Dispose(); } catch { }
                }
            }
            return foundSid;
        }

        private static bool IsValidRootedFileSystemPath(string path)
        {
            if (string.IsNullOrWhiteSpace(path) || path.IndexOf('%') >= 0)
            {
                return false;
            }
            return Regex.IsMatch(path, @"^([A-Za-z]:[\\/]|\\\\[^\\/])");
        }

        private static string ExpandNonUserEnvVars(string raw, HashSet<string> userScopedVars, string userProfileReplacement)
        {
            if (string.IsNullOrWhiteSpace(raw)) return raw;
            return Regex.Replace(raw, @"%([^%]+)%", m =>
            {
                string varName = m.Groups[1].Value;
                if (userProfileReplacement != null &&
                    string.Equals(varName, "USERPROFILE", StringComparison.OrdinalIgnoreCase))
                {
                    return userProfileReplacement;
                }
                if (userScopedVars.Contains(varName.ToUpperInvariant()))
                {
                    return m.Value;
                }
                string val = Environment.GetEnvironmentVariable(varName);
                return val != null ? val : m.Value;
            });
        }

        public static string ResolveRoamingAppDataForSid(string sid)
        {
            if (string.IsNullOrWhiteSpace(sid))
            {
                return null;
            }

            string callerTokenSid = "";
            using (WindowsIdentity curId = WindowsIdentity.GetCurrent())
            {
                if (curId != null && curId.User != null)
                {
                    callerTokenSid = curId.User.Value;
                }
            }
            bool isSameSid = string.Equals(sid, callerTokenSid, StringComparison.OrdinalIgnoreCase);
            var userScopedVars = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            {
                "USERPROFILE", "APPDATA", "LOCALAPPDATA", "HOME", "TEMP", "TMP"
            };
            if (!isSameSid)
            {
                userScopedVars.Add("HOMEDRIVE");
                userScopedVars.Add("HOMEPATH");
                userScopedVars.Add("USERNAME");
            }

            string rawProfilePath = null;
            using (RegistryKey hklm64 = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey profRegKey = hklm64.OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList\" + sid, false))
            {
                if (profRegKey != null)
                {
                    rawProfilePath = profRegKey.GetValue(
                        "ProfileImagePath", null, RegistryValueOptions.DoNotExpandEnvironmentNames) as string;
                }
            }
            if (string.IsNullOrWhiteSpace(rawProfilePath))
            {
                return null;
            }

            string expandedProfile = ExpandNonUserEnvVars(rawProfilePath, userScopedVars, null);
            if (!IsValidRootedFileSystemPath(expandedProfile))
            {
                return null;
            }

            string candidateAppData = null;
            RegistryKey usfRegKey = null;
            try
            {
                usfRegKey = Registry.Users.OpenSubKey(
                    sid + @"\Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders", false);
                if (usfRegKey == null && isSameSid)
                {
                    usfRegKey = Registry.CurrentUser.OpenSubKey(
                        @"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders", false);
                }
                if (usfRegKey != null)
                {
                    string rawAppData = usfRegKey.GetValue(
                        "AppData", null, RegistryValueOptions.DoNotExpandEnvironmentNames) as string;
                    if (!string.IsNullOrWhiteSpace(rawAppData))
                    {
                        string expandedAppData = ExpandNonUserEnvVars(rawAppData, userScopedVars, expandedProfile);
                        if (IsValidRootedFileSystemPath(expandedAppData) && Directory.Exists(expandedAppData))
                        {
                            candidateAppData = expandedAppData;
                        }
                    }
                }
            }
            catch { }
            finally
            {
                if (usfRegKey != null) usfRegKey.Dispose();
            }

            if (string.IsNullOrWhiteSpace(candidateAppData))
            {
                string fallbackAppData = Path.Combine(expandedProfile, @"AppData\Roaming");
                if (Directory.Exists(fallbackAppData))
                {
                    candidateAppData = fallbackAppData;
                }
            }
            return candidateAppData;
        }

        public static TargetUserContext ResolveTargetUserContext(string requestedSid, string requestedAppData)
        {
            string currentSid = "";
            using (WindowsIdentity curId = WindowsIdentity.GetCurrent())
            {
                if (curId != null && curId.User != null)
                {
                    currentSid = curId.User.Value;
                }
            }
            string envAppData = Environment.GetEnvironmentVariable("APPDATA") ?? "";

            if (!string.IsNullOrWhiteSpace(requestedSid))
            {
                if (!string.IsNullOrWhiteSpace(requestedAppData))
                {
                    return new TargetUserContext
                    {
                        CurrentSid = currentSid,
                        Sid = requestedSid,
                        AppData = requestedAppData
                    };
                }
                if (string.Equals(requestedSid, currentSid, StringComparison.OrdinalIgnoreCase))
                {
                    string canonicalCurrent = ResolveRoamingAppDataForSid(currentSid);
                    return new TargetUserContext
                    {
                        CurrentSid = currentSid,
                        Sid = currentSid,
                        AppData = !string.IsNullOrWhiteSpace(canonicalCurrent) ? canonicalCurrent : envAppData
                    };
                }
                string resolvedForeign = ResolveRoamingAppDataForSid(requestedSid);
                if (string.IsNullOrWhiteSpace(resolvedForeign))
                {
                    throw new InvalidOperationException(
                        "Cannot resolve Roaming AppData directory for TargetUserSid '" + requestedSid +
                        "'. Supply -TargetUserAppData explicitly.");
                }
                return new TargetUserContext
                {
                    CurrentSid = currentSid,
                    Sid = requestedSid,
                    AppData = resolvedForeign
                };
            }

            if (!string.IsNullOrWhiteSpace(requestedAppData))
            {
                return new TargetUserContext
                {
                    CurrentSid = currentSid,
                    Sid = currentSid,
                    AppData = requestedAppData
                };
            }

            string resolvedSid = currentSid;
            string canonicalCurAppData = ResolveRoamingAppDataForSid(currentSid);
            string resolvedAppData = !string.IsNullOrWhiteSpace(canonicalCurAppData) ? canonicalCurAppData : envAppData;

            try
            {
                string ownerSid = TryResolveDesktopExplorerOwnerSid();
                if (!string.IsNullOrWhiteSpace(ownerSid) &&
                    !string.Equals(ownerSid, currentSid, StringComparison.OrdinalIgnoreCase))
                {
                    string candidateAppData = ResolveRoamingAppDataForSid(ownerSid);
                    if (!string.IsNullOrWhiteSpace(candidateAppData))
                    {
                        resolvedSid = ownerSid;
                        resolvedAppData = candidateAppData;
                    }
                }
            }
            catch { }

            return new TargetUserContext
            {
                CurrentSid = currentSid,
                Sid = resolvedSid,
                AppData = resolvedAppData
            };
        }

        private static int RunSystemTool(string exePath, string arguments, out string combinedOutput)
        {
            var sbOut = new StringBuilder();
            var sbErr = new StringBuilder();
            var psi = new ProcessStartInfo
            {
                FileName = exePath,
                Arguments = arguments,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System)
            };
            // Never propagate a potentially malformed %LIB% into child system tools.
            psi.EnvironmentVariables.Remove("LIB");

            using (var p = new Process { StartInfo = psi })
            {
                p.OutputDataReceived += (s, e) => { if (e.Data != null) lock (sbOut) sbOut.AppendLine(e.Data); };
                p.ErrorDataReceived += (s, e) => { if (e.Data != null) lock (sbErr) sbErr.AppendLine(e.Data); };
                if (!p.Start())
                {
                    combinedOutput = "Failed to start " + exePath;
                    return -1;
                }
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                p.WaitForExit();
                string errText = sbErr.ToString().Trim();
                string outText = sbOut.ToString().Trim();
                combinedOutput = !string.IsNullOrEmpty(errText) ? errText : outText;
                return p.ExitCode;
            }
        }

        private static readonly SecurityIdentifier AppPackagesSid = new SecurityIdentifier("S-1-15-2-1");
        private static readonly SecurityIdentifier RestrictedAppPackagesSid = new SecurityIdentifier("S-1-15-2-2");

        private static bool IsReparsePointPath(string path)
        {
            try
            {
                return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0;
            }
            catch
            {
                return false;
            }
        }

        private static void GrantDirectorySidAccess(
            string dirPath,
            SecurityIdentifier sid,
            FileSystemRights rights,
            InheritanceFlags inheritance,
            PropagationFlags propagation,
            bool strict)
        {
            try
            {
                if (string.IsNullOrWhiteSpace(dirPath) || !Directory.Exists(dirPath) || IsReparsePointPath(dirPath))
                {
                    return;
                }
                DirectorySecurity ds = Directory.GetAccessControl(dirPath, AccessControlSections.Access);
                ds.AddAccessRule(new FileSystemAccessRule(sid, rights, inheritance, propagation, AccessControlType.Allow));
                Directory.SetAccessControl(dirPath, ds);
            }
            catch (Exception ex)
            {
                if (strict)
                {
                    throw new InvalidOperationException("Failed granting ACL rights for '" + sid.Value + "' on directory '" + dirPath + "': " + ex.Message, ex);
                }
            }
        }

        private static void GrantFileSidAccess(string filePath, SecurityIdentifier sid, FileSystemRights rights, bool strict)
        {
            try
            {
                if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath) || IsReparsePointPath(filePath))
                {
                    return;
                }
                FileSecurity fs = File.GetAccessControl(filePath, AccessControlSections.Access);
                fs.AddAccessRule(new FileSystemAccessRule(sid, rights, AccessControlType.Allow));
                File.SetAccessControl(filePath, fs);
            }
            catch (Exception ex)
            {
                if (strict)
                {
                    throw new InvalidOperationException("Failed granting ACL rights for '" + sid.Value + "' on file '" + filePath + "': " + ex.Message, ex);
                }
            }
        }

        private static bool HasExplicitSidRule(FileSystemSecurity sec, SecurityIdentifier targetSid)
        {
            AuthorizationRuleCollection rules = sec.GetAccessRules(true, false, typeof(SecurityIdentifier));
            foreach (AuthorizationRule raw in rules)
            {
                if (raw != null && targetSid.Equals(raw.IdentityReference))
                {
                    return true;
                }
            }
            return false;
        }

        private static void PurgeSidAccessRulesTree(string rootDirPath, SecurityIdentifier sid)
        {
            if (string.IsNullOrWhiteSpace(rootDirPath) || !Directory.Exists(rootDirPath) || IsReparsePointPath(rootDirPath))
            {
                return;
            }
            DirectorySecurity rootSec = Directory.GetAccessControl(rootDirPath, AccessControlSections.Access);
            if (HasExplicitSidRule(rootSec, sid))
            {
                rootSec.PurgeAccessRules(sid);
                Directory.SetAccessControl(rootDirPath, rootSec);
            }

            var pendingDirs = new Queue<string>();
            pendingDirs.Enqueue(rootDirPath);
            while (pendingDirs.Count > 0)
            {
                string curDir = pendingDirs.Dequeue();
                string[] subDirs = Directory.GetDirectories(curDir);
                for (int i = 0; i < subDirs.Length; ++i)
                {
                    string sd = subDirs[i];
                    if (IsReparsePointPath(sd)) continue;
                    DirectorySecurity subSec = Directory.GetAccessControl(sd, AccessControlSections.Access);
                    if (HasExplicitSidRule(subSec, sid))
                    {
                        subSec.PurgeAccessRules(sid);
                        Directory.SetAccessControl(sd, subSec);
                    }
                    pendingDirs.Enqueue(sd);
                }
                string[] files = Directory.GetFiles(curDir);
                for (int i = 0; i < files.Length; ++i)
                {
                    string fp = files[i];
                    if (IsReparsePointPath(fp)) continue;
                    FileSecurity fileSec = File.GetAccessControl(fp, AccessControlSections.Access);
                    if (HasExplicitSidRule(fileSec, sid))
                    {
                        fileSec.PurgeAccessRules(sid);
                        File.SetAccessControl(fp, fileSec);
                    }
                }
            }
        }

        // Transfers file/directory ownership to targetSid across a non-reparse directory tree.
        // Explicitly enables SeRestorePrivilege + SeTakeOwnershipPrivilege for Over-the-Shoulder UAC
        // (where assigning ownership to another SID otherwise fails with Win32 1307 ERROR_INVALID_OWNER)
        // and restores prior token privileges in finally.
        public static void TryTransferTreeOwnerToSid(string rootDirPath, SecurityIdentifier targetSid)
        {
            if (string.IsNullOrWhiteSpace(rootDirPath) || targetSid == null ||
                !Directory.Exists(rootDirPath) || IsReparsePointPath(rootDirPath))
            {
                return;
            }

            IntPtr restoreTok = IntPtr.Zero;
            TOKEN_PRIVILEGES restorePrev = new TOKEN_PRIVILEGES();
            bool restoreNeedsReset = false;
            IntPtr takeOwnTok = IntPtr.Zero;
            TOKEN_PRIVILEGES takeOwnPrev = new TOKEN_PRIVILEGES();
            bool takeOwnNeedsReset = false;
            int failureCount = 0;
            string firstFailure = null;
            try
            {
                TryEnableCurrentProcessPrivilege("SeRestorePrivilege", out restoreTok, out restorePrev, out restoreNeedsReset);
                TryEnableCurrentProcessPrivilege("SeTakeOwnershipPrivilege", out takeOwnTok, out takeOwnPrev, out takeOwnNeedsReset);

                var pending = new Queue<string>();
                pending.Enqueue(rootDirPath);
                while (pending.Count > 0)
                {
                    string cur = pending.Dequeue();
                    try
                    {
                        DirectorySecurity ds = new DirectorySecurity();
                        ds.SetOwner(targetSid);
                        Directory.SetAccessControl(cur, ds);
                    }
                    catch (Exception ex)
                    {
                        failureCount++;
                        if (firstFailure == null) firstFailure = cur + " (" + ex.Message + ")";
                    }

                    string[] subDirs;
                    try { subDirs = Directory.GetDirectories(cur); } catch { continue; }
                    for (int i = 0; i < subDirs.Length; ++i)
                    {
                        if (!IsReparsePointPath(subDirs[i])) pending.Enqueue(subDirs[i]);
                    }
                    string[] files;
                    try { files = Directory.GetFiles(cur); } catch { continue; }
                    for (int i = 0; i < files.Length; ++i)
                    {
                        if (IsReparsePointPath(files[i])) continue;
                        try
                        {
                            FileSecurity fs = new FileSecurity();
                            fs.SetOwner(targetSid);
                            File.SetAccessControl(files[i], fs);
                        }
                        catch (Exception ex)
                        {
                            failureCount++;
                            if (firstFailure == null) firstFailure = files[i] + " (" + ex.Message + ")";
                        }
                    }
                }
                if (failureCount > 0)
                {
                    try
                    {
                        Console.Error.WriteLine(
                            "[KeyKeyInstall] Warning: ownership transfer to '" + targetSid.Value + "' had " +
                            failureCount.ToString(CultureInfo.InvariantCulture) + " error(s); first: " + firstFailure);
                    }
                    catch { }
                }
            }
            catch (Exception ex)
            {
                try { Console.Error.WriteLine("[KeyKeyInstall] Warning: TryTransferTreeOwnerToSid failed: " + ex.Message); } catch { }
            }
            finally
            {
                RestoreCurrentProcessPrivilege(takeOwnTok, ref takeOwnPrev, takeOwnNeedsReset);
                RestoreCurrentProcessPrivilege(restoreTok, ref restorePrev, restoreNeedsReset);
            }
        }

        private static void SetMandatoryLabelTree(string rootDirPath, string dirSddl, string fileSddl)
        {
            if (string.IsNullOrWhiteSpace(rootDirPath) || !Directory.Exists(rootDirPath) || IsReparsePointPath(rootDirPath))
            {
                return;
            }
            var pending = new Queue<string>();
            pending.Enqueue(rootDirPath);
            while (pending.Count > 0)
            {
                string cur = pending.Dequeue();
                SetMandatoryIntegrityLabel(cur, dirSddl);
                string[] subDirs = Directory.GetDirectories(cur);
                for (int i = 0; i < subDirs.Length; ++i)
                {
                    if (!IsReparsePointPath(subDirs[i])) pending.Enqueue(subDirs[i]);
                }
                string[] files = Directory.GetFiles(cur);
                for (int i = 0; i < files.Length; ++i)
                {
                    if (!IsReparsePointPath(files[i]))
                    {
                        SetMandatoryIntegrityLabel(files[i], fileSddl);
                    }
                }
            }
        }

        public static void CreateHardLinkOrCopy(string linkPath, string existingTargetPath)
        {
            if (string.IsNullOrWhiteSpace(linkPath))
                throw new ArgumentException("Link path must not be empty.", "linkPath");
            if (string.IsNullOrWhiteSpace(existingTargetPath) || !File.Exists(existingTargetPath))
                throw new FileNotFoundException("Hard link target does not exist.", existingTargetPath);

            string parentDir = Path.GetDirectoryName(linkPath);
            if (!string.IsNullOrEmpty(parentDir))
            {
                Directory.CreateDirectory(parentDir);
            }

            if (File.Exists(linkPath))
            {
                try { File.Delete(linkPath); } catch { }
            }
            if (File.Exists(linkPath))
            {
                // Never overwrite a live memory-mapped KLM in-place; move it aside into a same-volume quarantine folder first.
                if (!TryRetireLockedFileOnVolume(linkPath))
                {
                    throw new IOException("Could not remove or quarantine existing locked file '" + linkPath + "' before linking new runtime.");
                }
            }
            if (!CreateHardLinkW(linkPath, existingTargetPath, IntPtr.Zero))
            {
                if (File.Exists(linkPath))
                {
                    throw new IOException("Cannot stage '" + linkPath + "' because a locked file still occupies the destination path.");
                }
                File.Copy(existingTargetPath, linkPath, true);
            }
        }

        // Configures narrowed AppContainer ACLs + Low/Medium Mandatory Integrity Labels on %APPDATA%\KeyKey
        // using 100% native .NET DirectorySecurity/FileSecurity and Win32 advapi32!SetNamedSecurityInfoW (zero child processes).
        public static void InitializeUserDataPermissions(string userDataDir, string targetSid, string currentSid)
        {
            if (string.IsNullOrWhiteSpace(userDataDir))
                throw new ArgumentException("User data directory must not be empty.", "userDataDir");

            string mandarinUserDir = Path.Combine(userDataDir, "OVIMMandarinPackage");
            string dataTablesUserDir = Path.Combine(userDataDir, "DataTables");
            Directory.CreateDirectory(mandarinUserDir);
            Directory.CreateDirectory(Path.Combine(dataTablesUserDir, "Generic"));

            if (!string.IsNullOrWhiteSpace(targetSid) &&
                !string.Equals(targetSid, currentSid, StringComparison.OrdinalIgnoreCase))
            {
                var targetUserSid = new SecurityIdentifier(targetSid.Trim());
                GrantDirectorySidAccess(
                    userDataDir,
                    targetUserSid,
                    FileSystemRights.FullControl,
                    InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                    PropagationFlags.None,
                    true);
                // Under Over-the-Shoulder UAC, transfer file ownership to the desktop user so Medium-IL
                // File.Replace() in KeyKeySetup / KeyKeyPreferences never hits owner-metadata ACL friction.
                TryTransferTreeOwnerToSid(userDataDir, targetUserSid);
            }

            PurgeSidAccessRulesTree(userDataDir, AppPackagesSid);

            DirectorySecurity rootSec = Directory.GetAccessControl(userDataDir, AccessControlSections.Access);
            rootSec.AddAccessRule(new FileSystemAccessRule(
                AppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                AccessControlType.Allow));
            rootSec.AddAccessRule(new FileSystemAccessRule(
                AppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize | FileSystemRights.WriteData | FileSystemRights.DeleteSubdirectoriesAndFiles,
                InheritanceFlags.None,
                PropagationFlags.None,
                AccessControlType.Allow));
            rootSec.AddAccessRule(new FileSystemAccessRule(
                AppPackagesSid,
                FileSystemRights.Modify | FileSystemRights.Synchronize,
                InheritanceFlags.ObjectInherit,
                PropagationFlags.NoPropagateInherit | PropagationFlags.InheritOnly,
                AccessControlType.Allow));
            Directory.SetAccessControl(userDataDir, rootSec);

            SetMandatoryIntegrityLabel(userDataDir, "S:(ML;OINP;NW;;;LW)");
            string[] directRootFiles = Directory.GetFiles(userDataDir);
            for (int i = 0; i < directRootFiles.Length; ++i)
            {
                if (!IsReparsePointPath(directRootFiles[i]))
                {
                    SetMandatoryIntegrityLabel(directRootFiles[i], "S:(ML;;NW;;;LW)");
                }
            }

            SetMandatoryLabelTree(dataTablesUserDir, "S:(ML;OICI;NW;;;ME)", "S:(ML;;NW;;;ME)");

            GrantDirectorySidAccess(
                mandarinUserDir,
                AppPackagesSid,
                FileSystemRights.Modify | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                true);
            SetMandatoryLabelTree(mandarinUserDir, "S:(ML;OICI;NW;;;LW)", "S:(ML;;NW;;;LW)");
        }

        // Revokes ALL APPLICATION PACKAGES (S-1-15-2-1) ACEs and resets every directory and preserved file
        // under %APPDATA%\KeyKey back to Medium Mandatory Integrity Level using native Win32/BCL APIs.
        public static void ResetUserDataPermissions(string userDataDir)
        {
            if (string.IsNullOrWhiteSpace(userDataDir) || !Directory.Exists(userDataDir))
            {
                return;
            }
            PurgeSidAccessRulesTree(userDataDir, AppPackagesSid);
            SetMandatoryLabelTree(userDataDir, "S:(ML;OICI;NW;;;ME)", "S:(ML;;NW;;;ME)");
        }

        public static CinAssociationSnapshot ReadCinSnapshotFromUninstallKey(RegistryKey uninstRegRead)
        {
            var snap = new CinAssociationSnapshot();
            if (uninstRegRead == null) return snap;

            const RegistryValueOptions noExpand = RegistryValueOptions.DoNotExpandEnvironmentNames;
            object rawCap = uninstRegRead.GetValue("PreviousCinSnapshotCaptured", null, noExpand);
            if (rawCap != null) snap.Captured = Convert.ToInt32(rawCap, CultureInfo.InvariantCulture);
            object rawEx = uninstRegRead.GetValue("PreviousCinKeyExisted", null, noExpand);
            if (rawEx != null) snap.KeyExisted = Convert.ToInt32(rawEx, CultureInfo.InvariantCulture);
            object rawProg = uninstRegRead.GetValue("PreviousCinProgId", null, noExpand);
            if (rawProg != null) snap.ProgId = Convert.ToString(rawProg, CultureInfo.InvariantCulture) ?? "";
            object rawHadCt = uninstRegRead.GetValue("PreviousCinHadContentType", null, noExpand);
            if (rawHadCt != null) snap.HadContentType = Convert.ToInt32(rawHadCt, CultureInfo.InvariantCulture);
            object rawCt = uninstRegRead.GetValue("PreviousCinContentType", null, noExpand);
            if (rawCt != null) snap.ContentType = Convert.ToString(rawCt, CultureInfo.InvariantCulture) ?? "";
            object rawCtKind = uninstRegRead.GetValue("PreviousCinContentTypeKind", null, noExpand);
            if (rawCtKind != null) snap.ContentTypeKind = Convert.ToInt32(rawCtKind, CultureInfo.InvariantCulture);
            object rawHadPt = uninstRegRead.GetValue("PreviousCinHadPerceivedType", null, noExpand);
            if (rawHadPt != null) snap.HadPerceivedType = Convert.ToInt32(rawHadPt, CultureInfo.InvariantCulture);
            object rawPt = uninstRegRead.GetValue("PreviousCinPerceivedType", null, noExpand);
            if (rawPt != null) snap.PerceivedType = Convert.ToString(rawPt, CultureInfo.InvariantCulture) ?? "";
            object rawPtKind = uninstRegRead.GetValue("PreviousCinPerceivedTypeKind", null, noExpand);
            if (rawPtKind != null) snap.PerceivedTypeKind = Convert.ToInt32(rawPtKind, CultureInfo.InvariantCulture);
            object rawOw = uninstRegRead.GetValue("PreviousCinOpenWithExisted", null, noExpand);
            if (rawOw != null) snap.OpenWithExisted = Convert.ToInt32(rawOw, CultureInfo.InvariantCulture);
            return snap;
        }

        public static void SaveCinSnapshotToUninstallKey(CinAssociationSnapshot snapshot)
        {
            if (snapshot == null) throw new ArgumentNullException("snapshot");
            using (RegistryKey hklm64 = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey uKey = hklm64.CreateSubKey(UninstallRegistrySubKey))
            {
                if (uKey == null)
                {
                    throw new InvalidOperationException("Could not open HKLM\\" + UninstallRegistrySubKey + " for writing.");
                }
                uKey.SetValue("PreviousCinKeyExisted", snapshot.KeyExisted, RegistryValueKind.DWord);
                uKey.SetValue("PreviousCinHadContentType", snapshot.HadContentType, RegistryValueKind.DWord);
                uKey.SetValue("PreviousCinHadPerceivedType", snapshot.HadPerceivedType, RegistryValueKind.DWord);
                uKey.SetValue("PreviousCinOpenWithExisted", snapshot.OpenWithExisted, RegistryValueKind.DWord);
                if (!string.IsNullOrWhiteSpace(snapshot.ProgId))
                {
                    uKey.SetValue("PreviousCinProgId", snapshot.ProgId, RegistryValueKind.String);
                }
                else
                {
                    uKey.DeleteValue("PreviousCinProgId", false);
                }
                if (snapshot.HadContentType == 1)
                {
                    uKey.SetValue("PreviousCinContentType", snapshot.ContentType ?? "", RegistryValueKind.String);
                    uKey.SetValue("PreviousCinContentTypeKind", snapshot.ContentTypeKind, RegistryValueKind.DWord);
                }
                else
                {
                    uKey.DeleteValue("PreviousCinContentType", false);
                    uKey.DeleteValue("PreviousCinContentTypeKind", false);
                }
                if (snapshot.HadPerceivedType == 1)
                {
                    uKey.SetValue("PreviousCinPerceivedType", snapshot.PerceivedType ?? "", RegistryValueKind.String);
                    uKey.SetValue("PreviousCinPerceivedTypeKind", snapshot.PerceivedTypeKind, RegistryValueKind.DWord);
                }
                else
                {
                    uKey.DeleteValue("PreviousCinPerceivedType", false);
                    uKey.DeleteValue("PreviousCinPerceivedTypeKind", false);
                }
                // Commit Captured=1 only AFTER every snapshot payload field is durable.
                uKey.SetValue("PreviousCinSnapshotCaptured", snapshot.Captured, RegistryValueKind.DWord);
            }
        }

        public static CinAssociationSnapshot RegisterCinAssociation(
            RegistryKey classesRoot,
            string prefExePath,
            CinAssociationSnapshot existingSnapshot,
            Action<CinAssociationSnapshot> onBeforeMutate)
        {
            if (classesRoot == null) throw new ArgumentNullException("classesRoot");
            if (string.IsNullOrWhiteSpace(prefExePath)) throw new ArgumentException("Preferences executable path must not be empty.", "prefExePath");

            var snap = new CinAssociationSnapshot
            {
                Captured = 1,
                KeyExisted = 0,
                ProgId = "",
                HadContentType = 0,
                ContentType = "",
                ContentTypeKind = (int)RegistryValueKind.String,
                HadPerceivedType = 0,
                PerceivedType = "",
                PerceivedTypeKind = (int)RegistryValueKind.String,
                OpenWithExisted = 0
            };

            if (existingSnapshot != null && existingSnapshot.Captured == 1)
            {
                snap.KeyExisted = existingSnapshot.KeyExisted;
                snap.ProgId = existingSnapshot.ProgId ?? "";
                snap.HadContentType = existingSnapshot.HadContentType;
                snap.ContentType = existingSnapshot.ContentType ?? "";
                snap.ContentTypeKind = existingSnapshot.ContentTypeKind;
                snap.HadPerceivedType = existingSnapshot.HadPerceivedType;
                snap.PerceivedType = existingSnapshot.PerceivedType ?? "";
                snap.PerceivedTypeKind = existingSnapshot.PerceivedTypeKind;
                snap.OpenWithExisted = existingSnapshot.OpenWithExisted;
            }
            else
            {
                string priorProg = (existingSnapshot != null && existingSnapshot.ProgId != null) ? existingSnapshot.ProgId : "";
                using (RegistryKey existingCinKey = classesRoot.OpenSubKey(".cin", false))
                {
                    if (existingCinKey != null)
                    {
                        const RegistryValueOptions noExpand = RegistryValueOptions.DoNotExpandEnvironmentNames;
                        string existingDefault = Convert.ToString(existingCinKey.GetValue("", "", noExpand), CultureInfo.InvariantCulture) ?? "";
                        bool isAlreadyKeyKey = string.Equals(existingDefault, "KeyKeyWin.CinFile", StringComparison.OrdinalIgnoreCase);
                        if (isAlreadyKeyKey)
                        {
                            snap.ProgId = priorProg;
                            snap.KeyExisted = !string.IsNullOrWhiteSpace(priorProg) ? 1 : 0;
                        }
                        else
                        {
                            snap.KeyExisted = 1;
                            snap.ProgId = !string.IsNullOrWhiteSpace(existingDefault) ? existingDefault : priorProg;
                            object ctVal = existingCinKey.GetValue("Content Type", null, noExpand);
                            if (ctVal != null)
                            {
                                snap.HadContentType = 1;
                                snap.ContentType = Convert.ToString(ctVal, CultureInfo.InvariantCulture) ?? "";
                                snap.ContentTypeKind = (int)existingCinKey.GetValueKind("Content Type");
                            }
                            object ptVal = existingCinKey.GetValue("PerceivedType", null, noExpand);
                            if (ptVal != null)
                            {
                                snap.HadPerceivedType = 1;
                                snap.PerceivedType = Convert.ToString(ptVal, CultureInfo.InvariantCulture) ?? "";
                                snap.PerceivedTypeKind = (int)existingCinKey.GetValueKind("PerceivedType");
                            }
                            using (RegistryKey owKey = existingCinKey.OpenSubKey("OpenWithProgids", false))
                            {
                                if (owKey != null)
                                {
                                    snap.OpenWithExisted = 1;
                                }
                            }
                        }
                    }
                    else if (!string.IsNullOrWhiteSpace(priorProg))
                    {
                        snap.KeyExisted = 1;
                        snap.ProgId = priorProg;
                    }
                }
            }

            if (onBeforeMutate != null)
            {
                onBeforeMutate(snap);
            }

            using (RegistryKey progKey = classesRoot.CreateSubKey("KeyKeyWin.CinFile"))
            {
                if (progKey == null) throw new InvalidOperationException("Failed to create KeyKeyWin.CinFile ProgId key.");
                progKey.SetValue("", "KeyKey Input Method Table");
                progKey.SetValue("AlwaysShowExt", "");
                using (RegistryKey iconKey = progKey.CreateSubKey("DefaultIcon"))
                {
                    if (iconKey != null) iconKey.SetValue("", prefExePath + ",0");
                }
                using (RegistryKey cmdKey = progKey.CreateSubKey(@"shell\open\command"))
                {
                    if (cmdKey != null) cmdKey.SetValue("", QuoteCommandLineArg(prefExePath) + " \"%1\"");
                }
            }

            using (RegistryKey cinKey = classesRoot.CreateSubKey(".cin"))
            {
                if (cinKey == null) throw new InvalidOperationException("Failed to create .cin extension key.");
                cinKey.SetValue("", "KeyKeyWin.CinFile");
                cinKey.SetValue("Content Type", "text/plain");
                cinKey.SetValue("PerceivedType", "text");
                using (RegistryKey owSub = cinKey.CreateSubKey("OpenWithProgids"))
                {
                    if (owSub != null) owSub.SetValue("KeyKeyWin.CinFile", "");
                }
            }

            return snap;
        }

        public static void RegisterUiHostAutorun(RegistryKey baseRoot, string uiHostExePath)
        {
            if (baseRoot == null) throw new ArgumentNullException("baseRoot");
            if (string.IsNullOrWhiteSpace(uiHostExePath)) throw new ArgumentException("UI host executable path must not be empty.", "uiHostExePath");

            using (RegistryKey runKey = baseRoot.CreateSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Run"))
            {
                if (runKey == null) throw new InvalidOperationException("Failed to open Run autorun registry key.");
                runKey.SetValue("KeyKeyUIHost", QuoteCommandLineArg(uiHostExePath) + " --background", RegistryValueKind.String);
            }
        }

        public static bool TestRegisteredInprocServer(RegistryView view, string expectedPath)
        {
            try
            {
                // Verify explicit HKLM\SOFTWARE\Classes\CLSID (never merged HKCR) so stale HKCU\Software\Classes
                // shadow keys cannot mask machine-wide registration errors.
                using (RegistryKey root = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, view))
                using (RegistryKey sub = root.OpenSubKey(@"SOFTWARE\Classes\CLSID\" + TipClsidStr + @"\InprocServer32", false))
                {
                    if (sub == null) return false;
                    string actual = sub.GetValue("") as string;
                    return string.Equals(actual, expectedPath, StringComparison.OrdinalIgnoreCase);
                }
            }
            catch
            {
                return false;
            }
        }

        public static void RemoveExperimentalRotatedKeyKeyMachineKeys()
        {
            RegistryView[] views = new[] { RegistryView.Registry64, RegistryView.Registry32 };
            string[] parents = new[] { @"SOFTWARE\Classes\CLSID", @"SOFTWARE\Microsoft\CTF\TIP" };
            for (int vi = 0; vi < views.Length; ++vi)
            {
                try
                {
                    using (RegistryKey hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, views[vi]))
                    {
                        for (int pi = 0; pi < parents.Length; ++pi)
                        {
                            try
                            {
                                using (RegistryKey parent = hklm.OpenSubKey(parents[pi], false))
                                {
                                    if (parent == null) continue;
                                    string[] children = parent.GetSubKeyNames();
                                    for (int ci = 0; ci < children.Length; ++ci)
                                    {
                                        if (IsExperimentalRotatedClsid(children[ci]))
                                        {
                                            try { hklm.DeleteSubKeyTree(parents[pi] + "\\" + children[ci], false); } catch { }
                                        }
                                    }
                                }
                            }
                            catch { }
                        }
                    }
                }
                catch { }
            }

            try
            {
                using (RegistryKey hklm64 = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey uKey = hklm64.OpenSubKey(UninstallRegistrySubKey, true))
                {
                    if (uKey != null)
                    {
                        uKey.DeleteValue("ActiveTipClsid", false);
                    }
                }
            }
            catch { }
        }

        public static bool IsRuntimeDirectoryUnused(string dirPath)
        {
            if (string.IsNullOrWhiteSpace(dirPath) || !Directory.Exists(dirPath))
            {
                return false;
            }
            FileInfo[] files;
            try
            {
                files = new DirectoryInfo(dirPath).GetFiles("*", SearchOption.AllDirectories);
            }
            catch
            {
                return false;
            }
            for (int i = 0; i < files.Length; ++i)
            {
                try
                {
                    using (FileStream fs = File.Open(files[i].FullName, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
                    {
                    }
                }
                catch
                {
                    return false;
                }
            }
            return true;
        }

        public static void StopInstalledKeyKeyPreferences(string rootInstallDir)
        {
            if (string.IsNullOrWhiteSpace(rootInstallDir)) return;
            string prefix = rootInstallDir.TrimEnd('\\', '/') + "\\";
            Process[] procs;
            try { procs = Process.GetProcessesByName("KeyKeyPreferences"); } catch { return; }
            for (int i = 0; i < procs.Length; ++i)
            {
                using (Process p = procs[i])
                {
                    try
                    {
                        string pPath = p.MainModule != null ? p.MainModule.FileName : null;
                        if (!string.IsNullOrWhiteSpace(pPath) &&
                            pPath.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                        {
                            if (p.CloseMainWindow())
                            {
                                p.WaitForExit(1500);
                            }
                            if (!p.HasExited)
                            {
                                p.Kill();
                                p.WaitForExit(1000);
                            }
                        }
                    }
                    catch { }
                }
            }
        }

        public static void StopRetiredKeyKeyUiHost(string rootInstallDir, string keepExePath)
        {
            if (string.IsNullOrWhiteSpace(rootInstallDir)) return;
            string prefix = rootInstallDir.TrimEnd('\\', '/') + "\\";
            Process[] procs;
            try { procs = Process.GetProcessesByName("KeyKeyUIHost"); } catch { return; }
            for (int i = 0; i < procs.Length; ++i)
            {
                using (Process p = procs[i])
                {
                    try
                    {
                        string pPath = p.MainModule != null ? p.MainModule.FileName : null;
                        if (!string.IsNullOrWhiteSpace(pPath) &&
                            pPath.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                        {
                            if (!string.IsNullOrWhiteSpace(keepExePath) &&
                                string.Equals(pPath, keepExePath, StringComparison.OrdinalIgnoreCase))
                            {
                                continue;
                            }
                            p.Kill();
                            p.WaitForExit(1000);
                        }
                    }
                    catch { }
                }
            }
        }

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr CreateBoundaryDescriptorW(string Name, uint Flags);

        [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern bool AddSIDToBoundaryDescriptor(ref IntPtr BoundaryDescriptor, byte[] RequiredSid);

        [DllImport("kernel32.dll", ExactSpelling = true)]
        private static extern void DeleteBoundaryDescriptor(IntPtr BoundaryDescriptor);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr CreatePrivateNamespaceW(IntPtr lpPrivateNamespaceAttributes, IntPtr lpBoundaryDescriptor, string lpAliasPrefix);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
        private static extern IntPtr OpenPrivateNamespaceW(IntPtr lpBoundaryDescriptor, string lpAliasPrefix);

        [DllImport("kernel32.dll", SetLastError = true, ExactSpelling = true)]
        private static extern byte ClosePrivateNamespace(IntPtr Handle, uint Flags);

        private const string AdminLifecycleBoundaryName = "KeyKeyWinLifecycleBd_v1";
        private const string UserLifecycleBoundaryName = "KeyKeyWinLifecycleBdUser_v1";
        private const string AdminPrivateNamespaceSddl = "D:P(A;;GA;;;BA)(A;;GA;;;SY)";

        public sealed class InstallLifecycleLock : IDisposable
        {
            private Mutex _mutex;
            private IntPtr _namespaceHandle;
            private bool _held;
            private bool _disposed;

            internal InstallLifecycleLock(Mutex mutex, IntPtr namespaceHandle, bool held)
            {
                _mutex = mutex;
                _namespaceHandle = namespaceHandle;
                _held = held;
            }

            public void Dispose()
            {
                if (_disposed) return;
                _disposed = true;
                if (_mutex != null)
                {
                    if (_held)
                    {
                        try { _mutex.ReleaseMutex(); } catch { }
                        _held = false;
                    }
                    try { _mutex.Dispose(); } catch { }
                    _mutex = null;
                }
                if (_namespaceHandle != IntPtr.Zero)
                {
                    try { ClosePrivateNamespace(_namespaceHandle, 0); } catch { }
                    _namespaceHandle = IntPtr.Zero;
                }
            }
        }

        private static bool IsCurrentTokenAdminOrSystem()
        {
            try
            {
                using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                {
                    if (id == null) return false;
                    if (id.User != null && id.User.IsWellKnown(WellKnownSidType.LocalSystemSid)) return true;
                    return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
                }
            }
            catch
            {
                return false;
            }
        }

        // Proves in non-elevated self-tests that unprivileged processes cannot pre-create or squat
        // the elevated Admin-SID-bound private namespace (kernel enforces ERROR_ACCESS_DENIED = 5).
        public static bool TryProbeAdminLifecycleNamespaceAccessForTest(out int win32Error)
        {
            win32Error = 0;
            IntPtr bd = CreateBoundaryDescriptorW(AdminLifecycleBoundaryName, 0);
            if (bd == IntPtr.Zero)
            {
                win32Error = Marshal.GetLastWin32Error();
                return false;
            }
            try
            {
                var adminSid = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                byte[] sidBytes = new byte[adminSid.BinaryLength];
                adminSid.GetBinaryForm(sidBytes, 0);
                if (!AddSIDToBoundaryDescriptor(ref bd, sidBytes))
                {
                    win32Error = Marshal.GetLastWin32Error();
                    return false;
                }
                string alias = "KKNsProbe_" + Guid.NewGuid().ToString("N");
                IntPtr ns = CreatePrivateNamespaceW(IntPtr.Zero, bd, alias);
                if (ns == IntPtr.Zero)
                {
                    win32Error = Marshal.GetLastWin32Error();
                    return false;
                }
                ClosePrivateNamespace(ns, 0);
                return true;
            }
            finally
            {
                DeleteBoundaryDescriptor(bd);
            }
        }

        private static IntPtr OpenOrCreatePrivateLifecycleNamespace(
            SecurityIdentifier boundarySid,
            string boundaryName,
            string uniqueAlias,
            bool applyAdminSddl)
        {
            IntPtr bd = CreateBoundaryDescriptorW(boundaryName, 0);
            if (bd == IntPtr.Zero) return IntPtr.Zero;
            IntPtr pSd = IntPtr.Zero;
            IntPtr pSa = IntPtr.Zero;
            try
            {
                byte[] sidBytes = new byte[boundarySid.BinaryLength];
                boundarySid.GetBinaryForm(sidBytes, 0);
                if (!AddSIDToBoundaryDescriptor(ref bd, sidBytes))
                {
                    return IntPtr.Zero;
                }

                if (applyAdminSddl)
                {
                    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                        AdminPrivateNamespaceSddl, SddlRevision1, out pSd, IntPtr.Zero) || pSd == IntPtr.Zero)
                    {
                        return IntPtr.Zero;
                    }
                    var sa = new SECURITY_ATTRIBUTES
                    {
                        nLength = Marshal.SizeOf(typeof(SECURITY_ATTRIBUTES)),
                        lpSecurityDescriptor = pSd,
                        bInheritHandle = 0
                    };
                    pSa = Marshal.AllocHGlobal(sa.nLength);
                    Marshal.StructureToPtr(sa, pSa, false);
                }

                for (int attempt = 0; attempt < 3; ++attempt)
                {
                    IntPtr ns = CreatePrivateNamespaceW(pSa, bd, uniqueAlias);
                    if (ns != IntPtr.Zero) return ns;
                    int err = Marshal.GetLastWin32Error();
                    if (err == 183 /* ERROR_ALREADY_EXISTS */)
                    {
                        ns = OpenPrivateNamespaceW(bd, uniqueAlias);
                        if (ns != IntPtr.Zero) return ns;
                        int openErr = Marshal.GetLastWin32Error();
                        if (openErr == 2 /* ERROR_FILE_NOT_FOUND */ && attempt < 2)
                        {
                            continue;
                        }
                        return IntPtr.Zero;
                    }
                    return IntPtr.Zero;
                }
                return IntPtr.Zero;
            }
            finally
            {
                if (pSa != IntPtr.Zero) Marshal.FreeHGlobal(pSa);
                if (pSd != IntPtr.Zero) LocalFree(pSd);
                DeleteBoundaryDescriptor(bd);
            }
        }

        // Serializes InstallMachinePackage, UninstallMachinePackage, and post-exit --cleanup-worker qe/qd deletion
        // inside a SID-bound Windows Private Namespace so unprivileged processes cannot pre-create/squat the lock name
        // before first use and zero lock files remain on disk after uninstall.
        public static InstallLifecycleLock TryAcquireInstallLifecycleLock(int timeoutMs, out bool acquired)
        {
            acquired = false;
            IntPtr nsHandle = IntPtr.Zero;
            Mutex mutex = null;
            try
            {
                bool isAdminOrSystem = IsCurrentTokenAdminOrSystem();
                SecurityIdentifier boundarySid;
                string boundaryName;
                if (isAdminOrSystem)
                {
                    boundarySid = new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null);
                    boundaryName = AdminLifecycleBoundaryName;
                }
                else
                {
                    using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                    {
                        boundarySid = (id != null) ? id.User : null;
                    }
                    if (boundarySid == null) return null;
                    boundaryName = UserLifecycleBoundaryName;
                }

                string alias = "KKPrivNs_" + Guid.NewGuid().ToString("N");
                nsHandle = OpenOrCreatePrivateLifecycleNamespace(boundarySid, boundaryName, alias, isAdminOrSystem);
                if (nsHandle == IntPtr.Zero)
                {
                    return null;
                }

                string mutexName = alias + @"\InstallLifecycle_v1";
                if (isAdminOrSystem)
                {
                    var mSec = new MutexSecurity();
                    mSec.SetAccessRuleProtection(true, false);
                    mSec.AddAccessRule(new MutexAccessRule(
                        new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null),
                        MutexRights.FullControl,
                        AccessControlType.Allow));
                    mSec.AddAccessRule(new MutexAccessRule(
                        new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null),
                        MutexRights.FullControl,
                        AccessControlType.Allow));
                    bool createdNew;
                    mutex = new Mutex(false, mutexName, out createdNew, mSec);
                }
                else
                {
                    bool createdLocal;
                    mutex = new Mutex(false, mutexName, out createdLocal);
                }

                try
                {
                    acquired = mutex.WaitOne(timeoutMs, false);
                }
                catch (AbandonedMutexException)
                {
                    acquired = true;
                }

                if (!acquired)
                {
                    mutex.Dispose();
                    ClosePrivateNamespace(nsHandle, 0);
                    return null;
                }
                return new InstallLifecycleLock(mutex, nsHandle, true);
            }
            catch
            {
                if (mutex != null)
                {
                    try { mutex.Dispose(); } catch { }
                }
                if (nsHandle != IntPtr.Zero)
                {
                    try { ClosePrivateNamespace(nsHandle, 0); } catch { }
                }
                acquired = false;
                return null;
            }
        }

        // Canonical elevated machine installation orchestrator shared by KeyKeyWin-Setup-*.exe
        // (direct compiled execution with zero hidden scripting, runtime compilation, WSH, WMI, or shell-host kills)
        // and Install-KeyKeyWin.ps1.
        public static string InstallMachinePackage(
            string sourceDir,
            string installDir,
            string displayVersion,
            string targetUserSid,
            string targetUserAppData,
            bool skipLanguageListUpdate,
            Action<string> ensureSmartCantonesePlistDefaults)
        {
            bool lifeHeld;
            using (InstallLifecycleLock lifeLock = TryAcquireInstallLifecycleLock(120000, out lifeHeld))
            {
                if (!lifeHeld || lifeLock == null)
                {
                    throw new TimeoutException("Another KeyKeyWin installation or uninstallation is currently in progress.");
                }
                return InstallMachinePackageCore(
                    sourceDir,
                    installDir,
                    displayVersion,
                    targetUserSid,
                    targetUserAppData,
                    skipLanguageListUpdate,
                    ensureSmartCantonesePlistDefaults);
            }
        }

        private static string InstallMachinePackageCore(
            string sourceDir,
            string installDir,
            string displayVersion,
            string targetUserSid,
            string targetUserAppData,
            bool skipLanguageListUpdate,
            Action<string> ensureSmartCantonesePlistDefaults)
        {
            if (string.IsNullOrWhiteSpace(sourceDir))
                throw new ArgumentException("Source directory must not be empty.", "sourceDir");
            if (string.IsNullOrWhiteSpace(installDir))
                throw new ArgumentException("Install directory must not be empty.", "installDir");
            if (string.IsNullOrWhiteSpace(displayVersion))
                throw new ArgumentException("Display version must not be empty.", "displayVersion");

            string cleanSourceDir = Path.GetFullPath(sourceDir);
            string cleanInstallDir = Path.GetFullPath(installDir);
            if (cleanInstallDir.Length > 3)
            {
                cleanInstallDir = cleanInstallDir.TrimEnd('\\', '/');
            }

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
            for (int i = 0; i < required.Length; ++i)
            {
                string fullRel = Path.Combine(cleanSourceDir, required[i]);
                if (!File.Exists(fullRel) || new FileInfo(fullRel).Length <= 0)
                {
                    throw new FileNotFoundException("Missing or empty package file: " + required[i] + " in " + cleanSourceDir, fullRel);
                }
            }

            bool hasArm64Pair;
            ValidateOptionalArm64PayloadForHost(cleanSourceDir, IsHostArm64(), out hasArm64Pair);

            string prevDll64 = null;
            string prevDll32 = null;
            CinAssociationSnapshot existingCinSnapshot = new CinAssociationSnapshot();
            using (RegistryKey hklm64Read = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey uninstRegRead = hklm64Read.OpenSubKey(UninstallRegistrySubKey, false))
            {
                if (uninstRegRead != null)
                {
                    string activeRt = uninstRegRead.GetValue("ActiveRuntimeDir", "") as string;
                    if (!string.IsNullOrWhiteSpace(activeRt))
                    {
                        string cand64 = Path.Combine(activeRt, "KeyKeyTSF64.dll");
                        string cand32 = Path.Combine(activeRt, "KeyKeyTSF32.dll");
                        if (File.Exists(cand64)) prevDll64 = cand64;
                        if (File.Exists(cand32)) prevDll32 = cand32;
                    }
                    existingCinSnapshot = ReadCinSnapshotFromUninstallKey(uninstRegRead);
                }
            }

            // Use a versioned runtime folder inside cleanInstallDir so upgrading never collides with DLLs locked by open apps.
            string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture);
            string runtimeDir = Path.Combine(cleanInstallDir, "runtime-" + stamp);
            if (Directory.Exists(runtimeDir))
            {
                runtimeDir = runtimeDir + "-" + GetCurrentProcessId().ToString(CultureInfo.InvariantCulture);
            }
            Directory.CreateDirectory(Path.Combine(runtimeDir, "Databases"));

            File.Copy(Path.Combine(cleanSourceDir, "KeyKeyTSF64.dll"), Path.Combine(runtimeDir, "KeyKeyTSF64.dll"), true);
            if (hasArm64Pair)
            {
                File.Copy(Path.Combine(cleanSourceDir, "KeyKeyTSF_arm64.dll"), Path.Combine(runtimeDir, "KeyKeyTSF_arm64.dll"), true);
                File.Copy(Path.Combine(cleanSourceDir, "KeyKeyTSF_x64.dll"), Path.Combine(runtimeDir, "KeyKeyTSF_x64.dll"), true);
            }
            File.Copy(Path.Combine(cleanSourceDir, "KeyKeyTSF32.dll"), Path.Combine(runtimeDir, "KeyKeyTSF32.dll"), true);
            File.Copy(Path.Combine(cleanSourceDir, "KeyKeyPhraseHelper.dll"), Path.Combine(runtimeDir, "KeyKeyPhraseHelper.dll"), true);
            File.Copy(Path.Combine(cleanSourceDir, "KeyKeyPreferences.exe"), Path.Combine(runtimeDir, "KeyKeyPreferences.exe"), true);
            File.Copy(Path.Combine(cleanSourceDir, "KeyKeyUIHost.exe"), Path.Combine(runtimeDir, "KeyKeyUIHost.exe"), true);
            string optKeyKeyDb = Path.Combine(cleanSourceDir, @"Databases\KeyKey.db");
            if (File.Exists(optKeyKeyDb))
            {
                File.Copy(optKeyKeyDb, Path.Combine(runtimeDir, @"Databases\KeyKey.db"), true);
            }
            File.Copy(Path.Combine(cleanSourceDir, @"Databases\KeyKeyLexicon.klm"), Path.Combine(runtimeDir, @"Databases\KeyKeyLexicon.klm"), true);
            File.Copy(Path.Combine(cleanSourceDir, "LICENSE.txt"), Path.Combine(runtimeDir, "LICENSE.txt"), true);
            File.Copy(Path.Combine(cleanSourceDir, "THIRD_PARTY_NOTICES.md"), Path.Combine(runtimeDir, "THIRD_PARTY_NOTICES.md"), true);

            // Pre-stage compiled top-level uninstaller and legal notices before switching COM registration
            // so copy failures leave the previous runtime active and registered (zero scripts in Program Files).
            File.Copy(Path.Combine(cleanSourceDir, "KeyKeyUninstall.exe"), Path.Combine(cleanInstallDir, "KeyKeyUninstall.exe"), true);
            File.Copy(Path.Combine(cleanSourceDir, "LICENSE.txt"), Path.Combine(cleanInstallDir, "LICENSE.txt"), true);
            File.Copy(Path.Combine(cleanSourceDir, "THIRD_PARTY_NOTICES.md"), Path.Combine(cleanInstallDir, "THIRD_PARTY_NOTICES.md"), true);

            // Retire legacy top-level scripts left by <= v1.0.20 upgrades.
            string[] legacyTopScripts = new[] { "Uninstall-KeyKeyWin.ps1", "TsfHotSwapInterop.cs", "Install-KeyKeyWin.ps1", "Install-KeyKeyWin.cmd" };
            for (int i = 0; i < legacyTopScripts.Length; ++i)
            {
                try
                {
                    string legacyPath = Path.Combine(cleanInstallDir, legacyTopScripts[i]);
                    if (File.Exists(legacyPath) && !IsReparsePointPath(legacyPath))
                    {
                        File.Delete(legacyPath);
                    }
                }
                catch { }
            }

            // Grant Read+Execute to ALL APPLICATION PACKAGES (S-1-15-2-1) strictly via native .NET ACL APIs.
            GrantDirectorySidAccess(
                cleanInstallDir,
                AppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                true);
            string[] topFiles = new[] { "KeyKeyUninstall.exe", "LICENSE.txt", "THIRD_PARTY_NOTICES.md" };
            for (int i = 0; i < topFiles.Length; ++i)
            {
                string topPath = Path.Combine(cleanInstallDir, topFiles[i]);
                if (File.Exists(topPath))
                {
                    GrantFileSidAccess(topPath, AppPackagesSid, FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize, true);
                }
            }
            GrantDirectorySidAccess(
                runtimeDir,
                AppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                true);
            GrantDirectorySidAccess(
                runtimeDir,
                RestrictedAppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                false);

            // Stage top-level InstallDir\Databases\KeyKeyLexicon.klm via NTFS hard link (0 extra disk bytes, copy fallback).
            string topDbDir = Path.Combine(cleanInstallDir, "Databases");
            Directory.CreateDirectory(topDbDir);
            string rtKlmPath = Path.Combine(runtimeDir, @"Databases\KeyKeyLexicon.klm");
            string topKlmPath = Path.Combine(topDbDir, "KeyKeyLexicon.klm");
            CreateHardLinkOrCopy(topKlmPath, rtKlmPath);
            GrantDirectorySidAccess(
                topDbDir,
                AppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                true);
            GrantDirectorySidAccess(
                topDbDir,
                RestrictedAppPackagesSid,
                FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize,
                InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit,
                PropagationFlags.None,
                false);

            // Configure %APPDATA%\KeyKey defaults and ACLs before switching COM registration.
            TargetUserContext targetCtx = ResolveTargetUserContext(targetUserSid, targetUserAppData);
            if (string.IsNullOrWhiteSpace(targetCtx.AppData))
            {
                throw new InvalidOperationException("Cannot resolve target user Roaming AppData directory for SID '" + targetCtx.Sid + "'.");
            }
            string userDataDir = Path.Combine(targetCtx.AppData, "KeyKey");
            if (ensureSmartCantonesePlistDefaults != null)
            {
                try
                {
                    ensureSmartCantonesePlistDefaults(userDataDir);
                }
                catch (Exception plistEx)
                {
                    try { Console.Error.WriteLine("[KeyKeyInstall] Warning: SmartCantonese.plist default normalization failed: " + plistEx.Message); } catch { }
                }
            }
            InitializeUserDataPermissions(userDataDir, targetCtx.Sid, targetCtx.CurrentSid);

            // Register 64-bit and 32-bit (WOW64) TSF COM servers and verify InprocServer32 before switching active runtime.
            string dll64 = Path.Combine(runtimeDir, "KeyKeyTSF64.dll");
            string dll32 = Path.Combine(runtimeDir, "KeyKeyTSF32.dll");
            string winDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
            string regsvr64 = Path.Combine(winDir, @"System32\regsvr32.exe");
            string regsvr32 = Path.Combine(winDir, @"SysWOW64\regsvr32.exe");

            try
            {
                string regOut64;
                int rc64 = RunSystemTool(regsvr64, "/s " + QuoteCommandLineArg(dll64), out regOut64);
                if (rc64 != 0)
                {
                    throw new InvalidOperationException("regsvr32 (x64) failed with exit code " + rc64);
                }
                if (!TestRegisteredInprocServer(RegistryView.Registry64, dll64))
                {
                    throw new InvalidOperationException("HKLM\\SOFTWARE\\Classes\\CLSID\\" + TipClsidStr + "\\InprocServer32 (x64) verification failed for '" + dll64 + "'");
                }

                if (File.Exists(regsvr32))
                {
                    string regOut32;
                    int rc32 = RunSystemTool(regsvr32, "/s " + QuoteCommandLineArg(dll32), out regOut32);
                    if (rc32 != 0)
                    {
                        throw new InvalidOperationException("regsvr32 (x86) failed with exit code " + rc32);
                    }
                    if (!TestRegisteredInprocServer(RegistryView.Registry32, dll32))
                    {
                        throw new InvalidOperationException("HKLM\\SOFTWARE\\Classes\\WOW6432Node\\CLSID\\" + TipClsidStr + "\\InprocServer32 (x86) verification failed for '" + dll32 + "'");
                    }
                }
            }
            catch
            {
                try
                {
                    string ignoredOut;
                    if (!string.IsNullOrEmpty(prevDll64) && File.Exists(prevDll64))
                    {
                        RunSystemTool(regsvr64, "/s " + QuoteCommandLineArg(prevDll64), out ignoredOut);
                    }
                    if (!string.IsNullOrEmpty(prevDll32) && File.Exists(prevDll32) && File.Exists(regsvr32))
                    {
                        RunSystemTool(regsvr32, "/s " + QuoteCommandLineArg(prevDll32), out ignoredOut);
                    }
                    if (Directory.Exists(runtimeDir))
                    {
                        Directory.Delete(runtimeDir, true);
                    }
                }
                catch { }
                throw;
            }

            RemoveExperimentalRotatedKeyKeyMachineKeys();

            // Create Start Menu shortcut for Preferences & Phrase Editor via pure Win32 IShellLinkW COM.
            string prefExe = Path.Combine(runtimeDir, "KeyKeyPreferences.exe");
            string startMenuDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                @"Microsoft\Windows\Start Menu\Programs\KeyKey");
            CreateShortcutLnk(
                Path.Combine(startMenuDir, "KeyKey Preferences.lnk"),
                prefExe,
                runtimeDir,
                prefExe,
                0,
                "KeyKey Preferences and User Phrase Editor (Windows 11)");

            // Register Windows Explorer .cin double-click association via 64-bit HKLM, persisting snapshot first.
            CinAssociationSnapshot cinSnapshot;
            using (RegistryKey hklm64Classes = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey classesSubKey = hklm64Classes.CreateSubKey(@"Software\Classes"))
            {
                cinSnapshot = RegisterCinAssociation(
                    classesSubKey,
                    prefExe,
                    existingCinSnapshot,
                    SaveCinSnapshotToUninstallKey);
            }
            ShellAssocInterop.SHChangeNotify(0x08000000, 0, IntPtr.Zero, IntPtr.Zero);

            string uiHostPath = Path.Combine(runtimeDir, "KeyKeyUIHost.exe");
            using (RegistryKey hklm64Run = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            {
                RegisterUiHostAutorun(hklm64Run, uiHostPath);
            }

            // Record complete Windows 11 Installed Apps metadata in 64-bit HKLM.
            string uninstallExe = Path.Combine(cleanInstallDir, "KeyKeyUninstall.exe");
            long runtimeBytes = 0;
            try
            {
                foreach (FileInfo fi in new DirectoryInfo(runtimeDir).GetFiles("*", SearchOption.AllDirectories))
                {
                    runtimeBytes += fi.Length;
                }
            }
            catch { }
            int estimatedSizeKb = (int)Math.Max(1L, (runtimeBytes + 1023L) / 1024L);
            string uninstallCmd = QuoteCommandLineArg(uninstallExe);
            string quietUninstallCmd = QuoteCommandLineArg(uninstallExe) + " --quiet";

            using (RegistryKey hklm64Uninst = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey uKey = hklm64Uninst.CreateSubKey(UninstallRegistrySubKey))
            {
                if (uKey == null)
                {
                    throw new InvalidOperationException("Failed to create HKLM\\" + UninstallRegistrySubKey);
                }
                uKey.SetValue("DisplayName", "KeyKey for Windows 11", RegistryValueKind.String);
                uKey.SetValue("DisplayVersion", displayVersion, RegistryValueKind.String);
                uKey.SetValue("Publisher", "Keith Li", RegistryValueKind.String);
                uKey.SetValue("DisplayIcon", prefExe + ",0", RegistryValueKind.String);
                uKey.SetValue("InstallLocation", cleanInstallDir, RegistryValueKind.String);
                uKey.SetValue("InstallDate", DateTime.Now.ToString("yyyyMMdd", CultureInfo.InvariantCulture), RegistryValueKind.String);
                uKey.SetValue("EstimatedSize", estimatedSizeKb, RegistryValueKind.DWord);
                uKey.SetValue("NoModify", 1, RegistryValueKind.DWord);
                uKey.SetValue("NoRepair", 1, RegistryValueKind.DWord);
                uKey.SetValue("URLInfoAbout", "https://github.com/keithligh/KeyKeyWin", RegistryValueKind.String);
                uKey.SetValue("ActiveRuntimeDir", runtimeDir, RegistryValueKind.String);
                uKey.SetValue("UninstallString", uninstallCmd, RegistryValueKind.String);
                uKey.SetValue("QuietUninstallString", quietUninstallCmd, RegistryValueKind.String);
            }
            if (cinSnapshot != null)
            {
                SaveCinSnapshotToUninstallKey(cinSnapshot);
            }

            if (!skipLanguageListUpdate)
            {
                bool isCurrentUser = string.Equals(targetCtx.CurrentSid, targetCtx.Sid, StringComparison.OrdinalIgnoreCase);
                bool nativeOk = EnableKeyKeyTipForUser(targetCtx.Sid, isCurrentUser, userDataDir, null);
                if (!nativeOk)
                {
                    throw new InvalidOperationException(
                        "Failed to enable KeyKey TIP ('" + TipId + "') for user SID '" + targetCtx.Sid +
                        "' (isCurrentUser=" + isCurrentUser + ").");
                }
            }

            // Stop only KeyKey's own user-mode helpers; never force-kill inbox shell search hosts.
            StopInstalledKeyKeyPreferences(cleanInstallDir);
            StopRetiredKeyKeyUiHost(cleanInstallDir, uiHostPath);

            try
            {
                string[] dirs = Directory.GetDirectories(cleanInstallDir, "runtime-*");
                for (int i = 0; i < dirs.Length; ++i)
                {
                    if (string.Equals(dirs[i], runtimeDir, StringComparison.OrdinalIgnoreCase)) continue;
                    if (IsRuntimeDirectoryUnused(dirs[i]))
                    {
                        try { Directory.Delete(dirs[i], true); } catch { }
                    }
                    else
                    {
                        // Mark still-mapped retired runtime directories so AppContainer hosts evict on next Deactivate/SharedInstance.
                        try
                        {
                            string evictFile = Path.Combine(dirs[i], ".keykey_evicted");
                            WriteUtf8MarkerAtomic(evictFile, "1");
                            GrantFileSidAccess(evictFile, AppPackagesSid, FileSystemRights.ReadAndExecute | FileSystemRights.Synchronize, false);
                        }
                        catch { }
                    }
                }
            }
            catch { }

            // Best-effort sweep of unlocked temporary pending-delete quarantine folders and sweeper binaries left by prior uninstalls.
            try
            {
                SweepStaleUninstStagingAndSweeperFiles();
                string sysTemp = Path.Combine(winDir, "Temp");
                SweepStaleQuarantineDirectories(sysTemp, null, true);
                string instRoot = Path.GetPathRoot(Path.GetFullPath(cleanInstallDir));
                string sysTempRoot = Path.GetPathRoot(Path.GetFullPath(sysTemp));
                if (!string.IsNullOrWhiteSpace(instRoot) &&
                    !string.Equals(instRoot, sysTempRoot, StringComparison.OrdinalIgnoreCase) &&
                    IsFixedReadyNtfsRoot(instRoot))
                {
                    string crossQRoot = Path.Combine(instRoot, "KeyKeyWin-PendingDelete");
                    SweepStaleQuarantineDirectories(crossQRoot, null, true);
                }
            }
            catch { }

            return runtimeDir;
        }

        // =========================================================================
        // Canonical Compiled Machine Uninstaller & Symmetry Helpers (SSOT)
        // =========================================================================

        private static bool MatchesTipClsidOrKeyKey(string valueName, string explicitTipClsid)
        {
            if (string.IsNullOrEmpty(valueName)) return false;
            if (!string.IsNullOrWhiteSpace(explicitTipClsid) &&
                valueName.IndexOf(explicitTipClsid, StringComparison.OrdinalIgnoreCase) >= 0)
            {
                return true;
            }
            return ContainsKeyKeyOrExperimentalClsid(valueName);
        }

        public static string[] GetKeyKeyOwnedUserProfileLangSubKeys(RegistryKey userHiveRoot, string tipClsid)
        {
            if (userHiveRoot == null) return new string[0];
            var owned = new List<string>();
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            string[] profileRoots = new string[]
            {
                @"Control Panel\International\User Profile",
                @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile"
            };
            for (int ri = 0; ri < profileRoots.Length; ++ri)
            {
                using (RegistryKey upKey = userHiveRoot.OpenSubKey(profileRoots[ri], false))
                {
                    if (upKey == null) continue;
                    string[] subNames = upKey.GetSubKeyNames();
                    for (int i = 0; i < subNames.Length; ++i)
                    {
                        string subName = subNames[i];
                        if (!IsHkFamilyLangTag(subName) && !IsTwFamilyLangTag(subName)) continue;
                        if (seen.Contains(subName)) continue;
                        using (RegistryKey langSub = upKey.OpenSubKey(subName, false))
                        {
                            if (langSub == null) continue;
                            string[] valNames = langSub.GetValueNames();
                            for (int vi = 0; vi < valNames.Length; ++vi)
                            {
                                if (MatchesTipClsidOrKeyKey(valNames[vi], tipClsid))
                                {
                                    seen.Add(subName);
                                    owned.Add(subName);
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            return owned.ToArray();
        }

        private static string[] ReadUserProfileLanguages(RegistryKey userHiveRoot)
        {
            if (userHiveRoot == null) return new string[0];
            using (RegistryKey upKey = userHiveRoot.OpenSubKey(@"Control Panel\International\User Profile", false))
            {
                if (upKey == null) return new string[0];
                object rawLangs = upKey.GetValue("Languages", null);
                var result = new List<string>();
                if (rawLangs is string[])
                {
                    string[] arr = (string[])rawLangs;
                    for (int i = 0; i < arr.Length; ++i)
                    {
                        if (!string.IsNullOrEmpty(arr[i])) result.Add(arr[i]);
                    }
                }
                else if (rawLangs is string && !string.IsNullOrWhiteSpace((string)rawLangs))
                {
                    result.Add((string)rawLangs);
                }
                return result.ToArray();
            }
        }

        private static void InsertLanguagePreservingOrder(List<string> langList, string langTag, string[] preTearDownLanguages)
        {
            if (string.IsNullOrWhiteSpace(langTag) || ContainsIgnoreCase(langList, langTag)) return;
            if (preTearDownLanguages != null && preTearDownLanguages.Length > 0)
            {
                int origIdx = -1;
                for (int i = 0; i < preTearDownLanguages.Length; ++i)
                {
                    if (string.Equals(preTearDownLanguages[i], langTag, StringComparison.OrdinalIgnoreCase))
                    {
                        origIdx = i;
                        break;
                    }
                }
                if (origIdx >= 0)
                {
                    for (int p = origIdx - 1; p >= 0; --p)
                    {
                        for (int li = 0; li < langList.Count; ++li)
                        {
                            if (string.Equals(langList[li], preTearDownLanguages[p], StringComparison.OrdinalIgnoreCase))
                            {
                                langList.Insert(li + 1, langTag);
                                return;
                            }
                        }
                    }
                    for (int n = origIdx + 1; n < preTearDownLanguages.Length; ++n)
                    {
                        for (int li = 0; li < langList.Count; ++li)
                        {
                            if (string.Equals(langList[li], preTearDownLanguages[n], StringComparison.OrdinalIgnoreCase))
                            {
                                langList.Insert(li, langTag);
                                return;
                            }
                        }
                    }
                }
            }
            langList.Add(langTag);
        }

        private sealed class FallbackTipTarget
        {
            public string SubName;
            public string Tip;
            public bool IsHk;
        }

        public static void RepairKeyKeyUserHiveLanguageState(
            RegistryKey userHiveRoot,
            string tipClsid,
            int addedZhHk = 0,
            int addedZhTw = 0,
            string fallbackHkTip = "",
            string fallbackTwTip = "",
            string foreignUserSid = "",
            string[] preRemovedLangSubKeys = null,
            string[] pendingFallbackSubKeys = null,
            string[] preTearDownLanguages = null)
        {
            if (userHiveRoot == null) throw new ArgumentNullException("userHiveRoot");

            if (!string.IsNullOrWhiteSpace(tipClsid))
            {
                try { userHiveRoot.DeleteSubKeyTree(@"Software\Microsoft\CTF\TIP\" + tipClsid, false); } catch { }
            }
            string[] ctfParents = new[]
            {
                @"Software\Microsoft\CTF\TIP",
                @"Software\Microsoft\CTF\Assemblies\0x00000404\{34745C63-B2F0-4784-8B67-5E12C8701A31}",
                @"Software\Microsoft\CTF\Assemblies\0x00000c04\{34745C63-B2F0-4784-8B67-5E12C8701A31}"
            };
            for (int pi = 0; pi < ctfParents.Length; ++pi)
            {
                try
                {
                    using (RegistryKey ctfParent = userHiveRoot.OpenSubKey(ctfParents[pi], true))
                    {
                        if (ctfParent == null) continue;
                        string[] children = ctfParent.GetSubKeyNames();
                        for (int ci = 0; ci < children.Length; ++ci)
                        {
                            string childName = children[ci];
                            bool matchesExplicit = !string.IsNullOrWhiteSpace(tipClsid) &&
                                                   string.Equals(childName, tipClsid, StringComparison.OrdinalIgnoreCase);
                            if (matchesExplicit ||
                                string.Equals(childName, TipClsidStr, StringComparison.OrdinalIgnoreCase) ||
                                IsExperimentalRotatedClsid(childName))
                            {
                                try { ctfParent.DeleteSubKeyTree(childName, false); } catch { }
                            }
                        }
                    }
                }
                catch { }
            }

            using (RegistryKey upKey = userHiveRoot.OpenSubKey(@"Control Panel\International\User Profile", true))
            {
                if (upKey == null) return;

                string imo = Convert.ToString(upKey.GetValue("InputMethodOverride", ""), CultureInfo.InvariantCulture) ?? "";
                if (!string.IsNullOrWhiteSpace(imo) && MatchesTipClsidOrKeyKey(imo, tipClsid))
                {
                    upKey.DeleteValue("InputMethodOverride", false);
                }

                var langList = new List<string>();
                object rawLangs = upKey.GetValue("Languages", null);
                if (rawLangs is string[])
                {
                    string[] arr = (string[])rawLangs;
                    for (int i = 0; i < arr.Length; ++i)
                    {
                        if (!string.IsNullOrEmpty(arr[i])) langList.Add(arr[i]);
                    }
                }
                else if (rawLangs is string && !string.IsNullOrWhiteSpace((string)rawLangs))
                {
                    langList.Add((string)rawLangs);
                }

                bool hasPreloadImm320404 = false;
                using (RegistryKey preloadKey = userHiveRoot.OpenSubKey(@"Keyboard Layout\Preload", false))
                {
                    if (preloadKey != null)
                    {
                        string[] pNames = preloadKey.GetValueNames();
                        for (int i = 0; i < pNames.Length; ++i)
                        {
                            string pVal = Convert.ToString(preloadKey.GetValue(pNames[i], ""), CultureInfo.InvariantCulture) ?? "";
                            if (Regex.IsMatch(pVal, @"^[Ee][0-9A-Fa-f]{3}0404$"))
                            {
                                hasPreloadImm320404 = true;
                                break;
                            }
                        }
                    }
                }

                var allSubNameSet = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                var allSubNameList = new List<string>();
                Action<string[]> addCandidates = arr =>
                {
                    if (arr == null) return;
                    for (int ci = 0; ci < arr.Length; ++ci)
                    {
                        string s = arr[ci];
                        if (!string.IsNullOrWhiteSpace(s) && allSubNameSet.Add(s))
                        {
                            allSubNameList.Add(s);
                        }
                    }
                };
                addCandidates(upKey.GetSubKeyNames());
                try
                {
                    using (RegistryKey mirrorRoot = userHiveRoot.OpenSubKey(
                        @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile", false))
                    {
                        if (mirrorRoot != null) addCandidates(mirrorRoot.GetSubKeyNames());
                    }
                }
                catch { }
                addCandidates(preRemovedLangSubKeys);
                addCandidates(pendingFallbackSubKeys);

                string[] allSubNames = allSubNameList.ToArray();
                bool hasHkFamilyProfile = false;
                for (int i = 0; i < allSubNames.Length; ++i)
                {
                    if (IsHkFamilyLangTag(allSubNames[i]))
                    {
                        hasHkFamilyProfile = true;
                        break;
                    }
                }
                if (!hasHkFamilyProfile)
                {
                    for (int i = 0; i < langList.Count; ++i)
                    {
                        if (IsHkFamilyLangTag(langList[i]))
                        {
                            hasHkFamilyProfile = true;
                            break;
                        }
                    }
                }

                var removedLangs = new List<string>();
                var fallbackTargets = new List<FallbackTipTarget>();
                for (int si = 0; si < allSubNames.Length; ++si)
                {
                    string subName = allSubNames[si];
                    bool isHk = IsHkFamilyLangTag(subName);
                    bool isTw = IsTwFamilyLangTag(subName);
                    if (!isHk && !isTw) continue;

                    string fbTip = isHk ? fallbackHkTip : fallbackTwTip;
                    var survivingTipIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                    bool removedKeyKeyTip = false;
                    bool isPendingFallback = false;

                    if (preRemovedLangSubKeys != null)
                    {
                        for (int k = 0; k < preRemovedLangSubKeys.Length; ++k)
                        {
                            if (string.Equals(preRemovedLangSubKeys[k], subName, StringComparison.OrdinalIgnoreCase))
                            {
                                removedKeyKeyTip = true;
                                break;
                            }
                        }
                    }
                    if (pendingFallbackSubKeys != null)
                    {
                        for (int k = 0; k < pendingFallbackSubKeys.Length; ++k)
                        {
                            if (string.Equals(pendingFallbackSubKeys[k], subName, StringComparison.OrdinalIgnoreCase))
                            {
                                isPendingFallback = true;
                                break;
                            }
                        }
                    }

                    using (RegistryKey langSub = upKey.OpenSubKey(subName, true))
                    {
                        if (langSub != null)
                        {
                            string[] valNames = langSub.GetValueNames();
                            for (int vi = 0; vi < valNames.Length; ++vi)
                            {
                                if (MatchesTipClsidOrKeyKey(valNames[vi], tipClsid))
                                {
                                    langSub.DeleteValue(valNames[vi], false);
                                    removedKeyKeyTip = true;
                                }
                            }
                            string[] remainingNames = langSub.GetValueNames();
                            for (int vi = 0; vi < remainingNames.Length; ++vi)
                            {
                                string vName = remainingNames[vi];
                                if (Regex.IsMatch(vName, @"^[0-9A-Fa-f]{4}:"))
                                {
                                    if (isPendingFallback && !string.IsNullOrWhiteSpace(fbTip) &&
                                        string.Equals(vName, fbTip, StringComparison.OrdinalIgnoreCase))
                                    {
                                        continue;
                                    }
                                    survivingTipIds.Add(vName);
                                }
                            }
                        }
                    }

                    try
                    {
                        using (RegistryKey mirrorSub = userHiveRoot.OpenSubKey(
                            @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\" + subName, true))
                        {
                            if (mirrorSub != null)
                            {
                                string[] mNames = mirrorSub.GetValueNames();
                                for (int vi = 0; vi < mNames.Length; ++vi)
                                {
                                    if (MatchesTipClsidOrKeyKey(mNames[vi], tipClsid))
                                    {
                                        mirrorSub.DeleteValue(mNames[vi], false);
                                        removedKeyKeyTip = true;
                                    }
                                }
                                string[] mirrorRemaining = mirrorSub.GetValueNames();
                                for (int vi = 0; vi < mirrorRemaining.Length; ++vi)
                                {
                                    string mvName = mirrorRemaining[vi];
                                    if (Regex.IsMatch(mvName, @"^[0-9A-Fa-f]{4}:"))
                                    {
                                        if (isPendingFallback && !string.IsNullOrWhiteSpace(fbTip) &&
                                            string.Equals(mvName, fbTip, StringComparison.OrdinalIgnoreCase))
                                        {
                                            continue;
                                        }
                                        survivingTipIds.Add(mvName);
                                    }
                                }
                            }
                        }
                    }
                    catch { }

                    int remainingTips = survivingTipIds.Count;
                    if (hasPreloadImm320404 && (isHk || !hasHkFamilyProfile))
                    {
                        remainingTips++;
                    }

                    int otherLangCount = 0;
                    for (int li = 0; li < langList.Count; ++li)
                    {
                        if (!string.Equals(langList[li], subName, StringComparison.OrdinalIgnoreCase) &&
                            !ContainsIgnoreCase(removedLangs, langList[li]))
                        {
                            otherLangCount++;
                        }
                    }

                    bool wasActiveLanguage = ContainsIgnoreCase(langList, subName) ||
                        (preTearDownLanguages != null && ContainsIgnoreCase(preTearDownLanguages, subName)) ||
                        isPendingFallback;
                    bool canPrune = (otherLangCount >= 1) && ((isHk && addedZhHk == 1) || (isTw && addedZhTw == 1));
                    if (remainingTips == 0)
                    {
                        if ((canPrune && !isPendingFallback) || (!wasActiveLanguage && otherLangCount >= 1 && removedKeyKeyTip))
                        {
                            removedLangs.Add(subName);
                        }
                        else if (((removedKeyKeyTip || isPendingFallback) && (wasActiveLanguage || otherLangCount == 0)) ||
                                 (otherLangCount == 0 && ContainsIgnoreCase(langList, subName)))
                        {
                            if (!string.IsNullOrWhiteSpace(fbTip))
                            {
                                fallbackTargets.Add(new FallbackTipTarget { SubName = subName, Tip = fbTip, IsHk = isHk });
                            }
                        }
                    }
                }

                if (removedLangs.Count > 0)
                {
                    var filtered = new List<string>();
                    for (int li = 0; li < langList.Count; ++li)
                    {
                        if (!ContainsIgnoreCase(removedLangs, langList[li]))
                        {
                            filtered.Add(langList[li]);
                        }
                    }
                    if (filtered.Count >= 1)
                    {
                        if (filtered.Count < langList.Count)
                        {
                            upKey.SetValue("Languages", filtered.ToArray(), RegistryValueKind.MultiString);
                            try
                            {
                                using (RegistryKey mirrorRootW = userHiveRoot.OpenSubKey(
                                    @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile", true))
                                {
                                    if (mirrorRootW != null && mirrorRootW.GetValue("Languages", null) != null)
                                    {
                                        mirrorRootW.SetValue("Languages", filtered.ToArray(), RegistryValueKind.MultiString);
                                    }
                                }
                            }
                            catch { }
                            langList = filtered;
                        }
                        for (int ri = 0; ri < removedLangs.Count; ++ri)
                        {
                            string rem = removedLangs[ri];
                            try { upKey.DeleteSubKeyTree(rem, false); } catch { }
                            try
                            {
                                userHiveRoot.DeleteSubKeyTree(
                                    @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile\" + rem,
                                    false);
                            }
                            catch { }
                        }
                    }
                }

                var failedFallbackSubKeys = new List<string>();
                for (int fi = 0; fi < fallbackTargets.Count; ++fi)
                {
                    FallbackTipTarget fb = fallbackTargets[fi];
                    bool shouldRestoreMembership =
                        ContainsIgnoreCase(preTearDownLanguages, fb.SubName) ||
                        ContainsIgnoreCase(pendingFallbackSubKeys, fb.SubName) ||
                        langList.Count == 0;
                    if (!ContainsIgnoreCase(langList, fb.SubName) && shouldRestoreMembership)
                    {
                        InsertLanguagePreservingOrder(langList, fb.SubName, preTearDownLanguages);
                        upKey.SetValue("Languages", langList.ToArray(), RegistryValueKind.MultiString);
                        try
                        {
                            using (RegistryKey mirrorRootW = userHiveRoot.OpenSubKey(
                                @"Software\Microsoft\Windows\CurrentVersion\Control Panel\International\User Profile", true))
                            {
                                if (mirrorRootW != null && mirrorRootW.GetValue("Languages", null) != null)
                                {
                                    mirrorRootW.SetValue("Languages", langList.ToArray(), RegistryValueKind.MultiString);
                                }
                            }
                        }
                        catch { }
                    }
                    using (RegistryKey langSub = upKey.CreateSubKey(fb.SubName))
                    {
                        if (langSub != null)
                        {
                            if (fb.IsHk)
                            {
                                langSub.SetValue("TransientLangId", 0x0404, RegistryValueKind.DWord);
                            }
                            langSub.SetValue(fb.Tip, 1, RegistryValueKind.DWord);
                        }
                    }
                    if (!string.IsNullOrWhiteSpace(foreignUserSid))
                    {
                        bool fbOk = InputTipInterop.InstallLayoutOrTipUserReg(
                            foreignUserSid, "SYSTEM", "SOFTWARE", fb.Tip, IlotNoApplyToCurrentSession);
                        if (!fbOk) failedFallbackSubKeys.Add(fb.SubName);
                    }
                    else if (string.Equals(userHiveRoot.Name, "HKEY_CURRENT_USER", StringComparison.OrdinalIgnoreCase))
                    {
                        bool fbOk = InputTipInterop.InstallLayoutOrTip(fb.Tip, 0);
                        if (!fbOk) failedFallbackSubKeys.Add(fb.SubName);
                    }
                }

                if (failedFallbackSubKeys.Count > 0)
                {
                    using (RegistryKey retryKey = userHiveRoot.CreateSubKey(@"Software\KeyKeyWin"))
                    {
                        if (retryKey != null)
                        {
                            retryKey.SetValue("PendingFallbackSubKeys", failedFallbackSubKeys.ToArray(), RegistryValueKind.MultiString);
                        }
                    }
                    throw new InvalidOperationException(
                        "Native fallback TIP installation failed for language(s): " +
                        string.Join(", ", failedFallbackSubKeys.ToArray()) +
                        ". Retaining recovery markers so uninstall can be retried.");
                }
            }
        }

        public static void RestoreCinAssociation(RegistryKey classesRoot, CinAssociationSnapshot snapshot)
        {
            if (classesRoot == null) throw new ArgumentNullException("classesRoot");
            try { classesRoot.DeleteSubKeyTree("KeyKeyWin.CinFile", false); } catch { }

            bool captured = snapshot != null && snapshot.Captured == 1;
            string prevProgId = (snapshot != null && snapshot.ProgId != null) ? snapshot.ProgId : "";
            int prevKeyExisted = captured ? snapshot.KeyExisted : (!string.IsNullOrWhiteSpace(prevProgId) ? 1 : 0);
            int prevOpenWithExisted = captured ? snapshot.OpenWithExisted : 0;
            int prevHadContentType = captured ? snapshot.HadContentType : -1;
            string prevContentType = (captured && snapshot.ContentType != null) ? snapshot.ContentType : "";
            RegistryValueKind prevContentTypeKind = captured
                ? (RegistryValueKind)snapshot.ContentTypeKind
                : RegistryValueKind.String;
            int prevHadPerceivedType = captured ? snapshot.HadPerceivedType : 0;
            string prevPerceivedType = (captured && snapshot.PerceivedType != null) ? snapshot.PerceivedType : "";
            RegistryValueKind prevPerceivedTypeKind = captured
                ? (RegistryValueKind)snapshot.PerceivedTypeKind
                : RegistryValueKind.String;

            bool deleteCinRoot = false;
            using (RegistryKey cinExtReg = classesRoot.OpenSubKey(".cin", true))
            {
                if (cinExtReg == null) return;
                const RegistryValueOptions noExpand = RegistryValueOptions.DoNotExpandEnvironmentNames;
                bool owEmpty = false;
                using (RegistryKey cinOpenWithKey = cinExtReg.OpenSubKey("OpenWithProgids", true))
                {
                    if (cinOpenWithKey != null)
                    {
                        cinOpenWithKey.DeleteValue("KeyKeyWin.CinFile", false);
                        if (cinOpenWithKey.ValueCount == 0 && cinOpenWithKey.SubKeyCount == 0 && prevOpenWithExisted != 1)
                        {
                            owEmpty = true;
                        }
                    }
                }
                if (owEmpty)
                {
                    try { cinExtReg.DeleteSubKeyTree("OpenWithProgids", false); } catch { }
                }

                string currentDefault = Convert.ToString(cinExtReg.GetValue("", "", noExpand), CultureInfo.InvariantCulture) ?? "";
                bool ownedByKeyKeyOrEmpty = string.IsNullOrWhiteSpace(currentDefault) ||
                    string.Equals(currentDefault, "KeyKeyWin.CinFile", StringComparison.OrdinalIgnoreCase);

                if (ownedByKeyKeyOrEmpty)
                {
                    if (!string.IsNullOrWhiteSpace(prevProgId))
                    {
                        cinExtReg.SetValue("", prevProgId);
                    }
                    else
                    {
                        cinExtReg.DeleteValue("", false);
                    }

                    object curPt = cinExtReg.GetValue("PerceivedType", null, noExpand);
                    if (curPt != null && string.Equals(Convert.ToString(curPt, CultureInfo.InvariantCulture), "text", StringComparison.OrdinalIgnoreCase))
                    {
                        if (prevHadPerceivedType == 1)
                        {
                            cinExtReg.SetValue("PerceivedType", prevPerceivedType, prevPerceivedTypeKind);
                        }
                        else
                        {
                            cinExtReg.DeleteValue("PerceivedType", false);
                        }
                    }

                    object curCt = cinExtReg.GetValue("Content Type", null, noExpand);
                    if (curCt != null && string.Equals(Convert.ToString(curCt, CultureInfo.InvariantCulture), "text/plain", StringComparison.OrdinalIgnoreCase))
                    {
                        if (prevHadContentType == 1)
                        {
                            cinExtReg.SetValue("Content Type", prevContentType, prevContentTypeKind);
                        }
                        else if (prevHadContentType == 0 || (prevHadContentType == -1 && prevKeyExisted == 0))
                        {
                            cinExtReg.DeleteValue("Content Type", false);
                        }
                    }
                }

                if (prevKeyExisted == 0 && cinExtReg.SubKeyCount == 0 && cinExtReg.ValueCount == 0)
                {
                    deleteCinRoot = true;
                }
            }

            if (deleteCinRoot)
            {
                try { classesRoot.DeleteSubKeyTree(".cin", false); } catch { }
            }
        }

        public static void ClearUserExplorerCinCache(RegistryKey userHiveRoot)
        {
            if (userHiveRoot == null) return;
            using (RegistryKey feKey = userHiveRoot.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.cin", true))
            {
                if (feKey == null) return;
                using (RegistryKey owKey = feKey.OpenSubKey("OpenWithProgids", true))
                {
                    if (owKey != null) owKey.DeleteValue("KeyKeyWin.CinFile", false);
                }
                using (RegistryKey owlKey = feKey.OpenSubKey("OpenWithList", true))
                {
                    if (owlKey != null)
                    {
                        string mru = Convert.ToString(owlKey.GetValue("MRUList", ""), CultureInfo.InvariantCulture) ?? "";
                        bool mruChanged = false;
                        string[] vNames = owlKey.GetValueNames();
                        for (int i = 0; i < vNames.Length; ++i)
                        {
                            string vName = vNames[i];
                            if (string.Equals(vName, "MRUList", StringComparison.OrdinalIgnoreCase)) continue;
                            string vVal = Convert.ToString(owlKey.GetValue(vName, ""), CultureInfo.InvariantCulture) ?? "";
                            if (vVal.IndexOf("KeyKeyPreferences.exe", StringComparison.OrdinalIgnoreCase) >= 0)
                            {
                                owlKey.DeleteValue(vName, false);
                                if (vName.Length == 1 && mru.IndexOf(vName, StringComparison.OrdinalIgnoreCase) >= 0)
                                {
                                    var sb = new StringBuilder(mru.Length);
                                    for (int c = 0; c < mru.Length; ++c)
                                    {
                                        if (!string.Equals(mru[c].ToString(), vName, StringComparison.OrdinalIgnoreCase))
                                        {
                                            sb.Append(mru[c]);
                                        }
                                    }
                                    mru = sb.ToString();
                                    mruChanged = true;
                                }
                            }
                        }
                        if (mruChanged)
                        {
                            owlKey.SetValue("MRUList", mru);
                        }
                    }
                }
                bool deleteUc = false;
                using (RegistryKey ucKey = feKey.OpenSubKey("UserChoice", false))
                {
                    if (ucKey != null)
                    {
                        string ucProg = Convert.ToString(ucKey.GetValue("ProgId", ""), CultureInfo.InvariantCulture) ?? "";
                        if (string.Equals(ucProg, "KeyKeyWin.CinFile", StringComparison.OrdinalIgnoreCase))
                        {
                            deleteUc = true;
                        }
                    }
                }
                if (deleteUc)
                {
                    try { feKey.DeleteSubKeyTree("UserChoice", false); } catch { }
                }
            }
        }

        public static void RemoveUiHostAutorun(params RegistryKey[] baseRoots)
        {
            if (baseRoots == null) return;
            for (int i = 0; i < baseRoots.Length; ++i)
            {
                RegistryKey root = baseRoots[i];
                if (root == null) continue;
                try
                {
                    using (RegistryKey runKey = root.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Run", true))
                    {
                        if (runKey != null)
                        {
                            runKey.DeleteValue("KeyKeyUIHost", false);
                        }
                    }
                }
                catch { }
            }
        }

        public static void SweepKeyKeyMachineComAndCtfRegistry(string tipClsid)
        {
            var failures = new List<string>();
            RegistryView[] views = new[] { RegistryView.Registry64, RegistryView.Registry32 };
            string[] parents = new[] { @"SOFTWARE\Classes\CLSID", @"SOFTWARE\Microsoft\CTF\TIP" };
            for (int vi = 0; vi < views.Length; ++vi)
            {
                try
                {
                    using (RegistryKey hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, views[vi]))
                    {
                        for (int pi = 0; pi < parents.Length; ++pi)
                        {
                            var targets = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                            if (!string.IsNullOrWhiteSpace(tipClsid)) targets.Add(tipClsid);
                            try
                            {
                                using (RegistryKey parent = hklm.OpenSubKey(parents[pi], false))
                                {
                                    if (parent != null)
                                    {
                                        string[] children = parent.GetSubKeyNames();
                                        for (int ci = 0; ci < children.Length; ++ci)
                                        {
                                            if (IsExperimentalRotatedClsid(children[ci])) targets.Add(children[ci]);
                                        }
                                    }
                                }
                            }
                            catch { }

                            foreach (string clsidItem in targets)
                            {
                                string subPath = parents[pi] + "\\" + clsidItem;
                                bool exists = false;
                                using (RegistryKey probe = hklm.OpenSubKey(subPath, false))
                                {
                                    exists = (probe != null);
                                }
                                if (exists)
                                {
                                    try
                                    {
                                        hklm.DeleteSubKeyTree(subPath, false);
                                    }
                                    catch (Exception ex)
                                    {
                                        failures.Add("HKLM(" + views[vi] + ")\\" + subPath + ": " + ex.Message);
                                    }
                                }
                            }
                        }
                    }
                }
                catch (Exception ex)
                {
                    failures.Add("HKLM(" + views[vi] + "): " + ex.Message);
                }
            }
            if (failures.Count > 0)
            {
                throw new InvalidOperationException(
                    "Failed to remove residual COM/CTF registry key(s): " + string.Join("; ", failures.ToArray()) +
                    ". Retaining uninstall entry so cleanup can be retried.");
            }
        }

        private static void ReadUserKeyKeyMarkers(
            RegistryKey userHiveRoot,
            out int addedZhHk,
            out int addedZhTw,
            out string[] pendingFallback)
        {
            addedZhHk = 0;
            addedZhTw = 0;
            pendingFallback = new string[0];
            using (RegistryKey stateKey = userHiveRoot.OpenSubKey(@"Software\KeyKeyWin", false))
            {
                if (stateKey == null) return;
                object rawHk = stateKey.GetValue("AddedZhHkLanguageEntry", null);
                if (rawHk != null)
                {
                    try { addedZhHk = Convert.ToInt32(rawHk, CultureInfo.InvariantCulture); } catch { }
                }
                object rawTw = stateKey.GetValue("AddedZhTwLanguageEntry", null);
                if (rawTw != null)
                {
                    try { addedZhTw = Convert.ToInt32(rawTw, CultureInfo.InvariantCulture); } catch { }
                }
                object rawPend = stateKey.GetValue("PendingFallbackSubKeys", null);
                if (rawPend is string[])
                {
                    var list = new List<string>();
                    string[] arr = (string[])rawPend;
                    for (int i = 0; i < arr.Length; ++i)
                    {
                        if (!string.IsNullOrWhiteSpace(arr[i])) list.Add(arr[i]);
                    }
                    pendingFallback = list.ToArray();
                }
            }
        }

        public static void DisableKeyKeyUserTip(string resolvedSid, string userKeyKeyDir = "")
        {
            string currentSid = "";
            using (WindowsIdentity id = WindowsIdentity.GetCurrent())
            {
                if (id != null && id.User != null) currentSid = id.User.Value;
            }

            if (string.Equals(currentSid, resolvedSid, StringComparison.OrdinalIgnoreCase))
            {
                int addedZhHk, addedZhTw;
                string[] pendingFallback;
                ReadUserKeyKeyMarkers(Registry.CurrentUser, out addedZhHk, out addedZhTw, out pendingFallback);

                string[] preOwned = GetKeyKeyOwnedUserProfileLangSubKeys(Registry.CurrentUser, TipClsidStr);
                string[] preLangs = ReadUserProfileLanguages(Registry.CurrentUser);
                try
                {
                    ReleaseActiveKeyKeyTip(TipIdHk, TipIdTw, userKeyKeyDir);
                }
                catch
                {
                    InputTipInterop.InstallLayoutOrTip(TipIdHk, IlotUninstall);
                    InputTipInterop.InstallLayoutOrTip(TipIdTw, IlotUninstall);
                }

                RepairKeyKeyUserHiveLanguageState(
                    Registry.CurrentUser,
                    TipClsidStr,
                    addedZhHk,
                    addedZhTw,
                    MsQuickHkTipId,
                    MsBopomofoTwTipId,
                    "",
                    preOwned,
                    pendingFallback,
                    preLangs);

                try { Registry.CurrentUser.DeleteSubKeyTree(@"Software\KeyKeyWin", false); } catch { }
            }
            else if (!string.IsNullOrWhiteSpace(resolvedSid))
            {
                using (RegistryKey userHiveKey = Registry.Users.OpenSubKey(resolvedSid, true))
                {
                    if (userHiveKey != null)
                    {
                        int addedZhHk, addedZhTw;
                        string[] pendingFallback;
                        ReadUserKeyKeyMarkers(userHiveKey, out addedZhHk, out addedZhTw, out pendingFallback);
                        string[] preOwned = GetKeyKeyOwnedUserProfileLangSubKeys(userHiveKey, TipClsidStr);
                        string[] preLangs = ReadUserProfileLanguages(userHiveKey);

                        InputTipInterop.InstallLayoutOrTipUserReg(resolvedSid, "SYSTEM", "SOFTWARE", TipIdHk, IlotUninstall | IlotNoApplyToCurrentSession);
                        InputTipInterop.InstallLayoutOrTipUserReg(resolvedSid, "SYSTEM", "SOFTWARE", TipIdTw, IlotUninstall | IlotNoApplyToCurrentSession);

                        RepairKeyKeyUserHiveLanguageState(
                            userHiveKey,
                            TipClsidStr,
                            addedZhHk,
                            addedZhTw,
                            MsQuickHkTipId,
                            MsBopomofoTwTipId,
                            resolvedSid,
                            preOwned,
                            pendingFallback,
                            preLangs);

                        try { userHiveKey.DeleteSubKeyTree(@"Software\KeyKeyWin", false); } catch { }
                    }
                    else
                    {
                        InputTipInterop.InstallLayoutOrTipUserReg(resolvedSid, "SYSTEM", "SOFTWARE", TipIdHk, IlotUninstall | IlotNoApplyToCurrentSession);
                        InputTipInterop.InstallLayoutOrTipUserReg(resolvedSid, "SYSTEM", "SOFTWARE", TipIdTw, IlotUninstall | IlotNoApplyToCurrentSession);
                    }
                }
            }
        }

        public static string[] ResolveActiveRegisteredTsfDlls(
            string activeRuntimeDir,
            string rootInstallDir,
            string dllName,
            RegistryView regView,
            string clsidStr)
        {
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var resolved = new List<string>();
            Action<string> tryAdd = candidate =>
            {
                if (string.IsNullOrWhiteSpace(candidate)) return;
                try
                {
                    string full = Path.GetFullPath(candidate);
                    if (File.Exists(full) && seen.Add(full)) resolved.Add(full);
                }
                catch { }
            };

            try
            {
                using (RegistryKey hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, regView))
                using (RegistryKey sub = hklm.OpenSubKey(@"SOFTWARE\Classes\CLSID\" + clsidStr + @"\InprocServer32", false))
                {
                    if (sub != null) tryAdd(sub.GetValue("", "") as string);
                }
            }
            catch { }

            if (!string.IsNullOrWhiteSpace(activeRuntimeDir) && Directory.Exists(activeRuntimeDir))
            {
                tryAdd(Path.Combine(activeRuntimeDir, dllName));
            }

            if (resolved.Count == 0 && !string.IsNullOrWhiteSpace(rootInstallDir) && Directory.Exists(rootInstallDir))
            {
                try
                {
                    FileInfo newest = null;
                    FileInfo[] matches = new DirectoryInfo(rootInstallDir).GetFiles(dllName, SearchOption.AllDirectories);
                    for (int i = 0; i < matches.Length; ++i)
                    {
                        if (newest == null || matches[i].LastWriteTimeUtc > newest.LastWriteTimeUtc)
                        {
                            newest = matches[i];
                        }
                    }
                    if (newest != null) tryAdd(newest.FullName);
                }
                catch { }
            }

            return resolved.ToArray();
        }

        public static string ResolveQuarantineBaseDir(
            string targetInstallDir = "",
            string explicitQuarantineRoot = "",
            string systemTempDir = "")
        {
            if (!string.IsNullOrWhiteSpace(explicitQuarantineRoot))
            {
                return Path.GetFullPath(explicitQuarantineRoot);
            }
            string sysTemp;
            if (!string.IsNullOrWhiteSpace(systemTempDir))
            {
                sysTemp = Path.GetFullPath(systemTempDir);
            }
            else
            {
                string winDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
                if (string.IsNullOrWhiteSpace(winDir)) winDir = @"C:\Windows";
                sysTemp = Path.GetFullPath(Path.Combine(winDir, "Temp"));
            }
            if (string.IsNullOrWhiteSpace(targetInstallDir))
            {
                return sysTemp;
            }
            string fullInstall = Path.GetFullPath(targetInstallDir);
            string installRoot = Path.GetPathRoot(fullInstall);
            string tempRoot = Path.GetPathRoot(sysTemp);
            if (string.IsNullOrWhiteSpace(installRoot) ||
                string.Equals(installRoot, tempRoot, StringComparison.OrdinalIgnoreCase))
            {
                return sysTemp;
            }
            if (IsFixedReadyNtfsRoot(installRoot))
            {
                return Path.Combine(installRoot, "KeyKeyWin-PendingDelete");
            }
            return sysTemp;
        }

        private static void CollectTreeItemsDeepestFirst(string rootDir, List<FileSystemInfo> output)
        {
            var stack = new Stack<DirectoryInfo>();
            stack.Push(new DirectoryInfo(rootDir));
            while (stack.Count > 0)
            {
                DirectoryInfo cur = stack.Pop();
                FileSystemInfo[] entries;
                try { entries = cur.GetFileSystemInfos(); } catch { continue; }
                for (int i = 0; i < entries.Length; ++i)
                {
                    FileSystemInfo item = entries[i];
                    output.Add(item);
                    var sub = item as DirectoryInfo;
                    if (sub != null && (sub.Attributes & FileAttributes.ReparsePoint) == 0)
                    {
                        stack.Push(sub);
                    }
                }
            }
            output.Sort((a, b) => b.FullName.Length.CompareTo(a.FullName.Length));
        }

        private static void CollectFilesRecursive(string rootDir, List<FileInfo> output)
        {
            var stack = new Stack<DirectoryInfo>();
            stack.Push(new DirectoryInfo(rootDir));
            while (stack.Count > 0)
            {
                DirectoryInfo cur = stack.Pop();
                FileInfo[] files;
                try { files = cur.GetFiles(); } catch { files = new FileInfo[0]; }
                for (int i = 0; i < files.Length; ++i) output.Add(files[i]);
                DirectoryInfo[] dirs;
                try { dirs = cur.GetDirectories(); } catch { dirs = new DirectoryInfo[0]; }
                for (int i = 0; i < dirs.Length; ++i)
                {
                    if ((dirs[i].Attributes & FileAttributes.ReparsePoint) == 0) stack.Push(dirs[i]);
                }
            }
        }

        private static void TryDeleteFileOrDirBestEffort(FileSystemInfo item)
        {
            try
            {
                if (item is DirectoryInfo)
                {
                    if (Directory.Exists(item.FullName))
                    {
                        Directory.Delete(item.FullName, (item.Attributes & FileAttributes.ReparsePoint) == 0);
                    }
                }
                else if (File.Exists(item.FullName))
                {
                    try { File.SetAttributes(item.FullName, FileAttributes.Normal); } catch { }
                    File.Delete(item.FullName);
                }
            }
            catch { }
        }

        public static RemoveInstallTreeResult RemoveKeyKeyInstallTree(
            string targetInstallDir,
            string quarantineBaseDir = "",
            string deferredCallerExe = "",
            bool applyAdminAcl = true,
            bool skipRebootScheduleForTest = false,
            Action<string> warningSink = null)
        {
            var result = new RemoveInstallTreeResult
            {
                RebootScheduledCount = 0,
                QuarantineDir = "",
                InstallDirRemoved = true
            };

            if (string.IsNullOrWhiteSpace(targetInstallDir) || !Directory.Exists(targetInstallDir))
            {
                return result;
            }

            string fullInstall = Path.GetFullPath(targetInstallDir);
            if (fullInstall.Length > 3) fullInstall = fullInstall.TrimEnd('\\', '/');

            string normalizedDeferredExe = !string.IsNullOrWhiteSpace(deferredCallerExe)
                ? Path.GetFullPath(deferredCallerExe)
                : "";

            // Pass 1: delete all unlocked files and subdirectories (deepest first).
            var pass1Items = new List<FileSystemInfo>();
            CollectTreeItemsDeepestFirst(fullInstall, pass1Items);
            for (int i = 0; i < pass1Items.Count; ++i)
            {
                TryDeleteFileOrDirBestEffort(pass1Items[i]);
            }
            try { if (Directory.Exists(fullInstall)) Directory.Delete(fullInstall, true); } catch { }
            if (!Directory.Exists(fullInstall))
            {
                return result;
            }

            // Pass 2: quarantine still-mapped DLLs / running caller EXEs onto the same NTFS volume so
            // targetInstallDir can be deleted immediately without waiting for reboot.
            string effectiveQBase = ResolveQuarantineBaseDir(fullInstall, quarantineBaseDir);
            string installRoot = Path.GetPathRoot(fullInstall);
            string qBaseRoot = Path.GetPathRoot(effectiveQBase);
            bool sameVolume = !string.IsNullOrWhiteSpace(installRoot) &&
                              string.Equals(installRoot, qBaseRoot, StringComparison.OrdinalIgnoreCase);
            bool isDedicatedQBase = string.Equals(
                Path.GetFileName(effectiveQBase.TrimEnd('\\', '/')),
                "KeyKeyWin-PendingDelete",
                StringComparison.OrdinalIgnoreCase);

            string quarantineDir = "";
            var quarantinedFiles = new List<string>();
            if (sameVolume)
            {
                var lockedFiles = new List<FileInfo>();
                CollectFilesRecursive(fullInstall, lockedFiles);
                if (lockedFiles.Count > 0)
                {
                    IntPtr qPin = IntPtr.Zero;
                    try
                    {
                        quarantineDir = CreateProtectedQuarantineChildDirectory(effectiveQBase, applyAdminAcl, out qPin);
                    }
                    catch (Exception ex)
                    {
                        CloseNativeHandle(qPin);
                        qPin = IntPtr.Zero;
                        if (warningSink != null)
                        {
                            warningSink("Could not create quarantine directory under '" + effectiveQBase + "' (" + ex.Message + "); falling back to in-place reboot deletion.");
                        }
                        quarantineDir = "";
                    }
                    if (!string.IsNullOrWhiteSpace(quarantineDir))
                    {
                        try
                        {
                            int fileIdx = 0;
                            for (int i = 0; i < lockedFiles.Count; ++i)
                            {
                                FileInfo lf = lockedFiles[i];
                                if (!File.Exists(lf.FullName)) continue;
                                try { File.SetAttributes(lf.FullName, FileAttributes.Normal); } catch { }
                                string destName = "locked-" + fileIdx.ToString(CultureInfo.InvariantCulture) + "-" + lf.Name + ".pending";
                                string destPath = Path.Combine(quarantineDir, destName);
                                if (PendingFileOps.MoveFileExRename(lf.FullName, destPath, 0x1))
                                {
                                    quarantinedFiles.Add(destPath);
                                    fileIdx++;
                                }
                            }
                        }
                        finally
                        {
                            CloseNativeHandle(qPin);
                            qPin = IntPtr.Zero;
                        }

                        if (quarantinedFiles.Count == 0)
                        {
                            TryDeleteEmptyNonReparseDirectory(quarantineDir);
                            quarantineDir = "";
                            if (isDedicatedQBase)
                            {
                                TryDeleteEmptyNonReparseDirectory(effectiveQBase);
                            }
                        }
                        else
                        {
                            var emptyDirs = new List<FileSystemInfo>();
                            CollectTreeItemsDeepestFirst(fullInstall, emptyDirs);
                            for (int i = 0; i < emptyDirs.Count; ++i) TryDeleteFileOrDirBestEffort(emptyDirs[i]);
                            try { if (Directory.Exists(fullInstall)) Directory.Delete(fullInstall, true); } catch { }

                            result.QuarantineDir = quarantineDir;
                            if (!skipRebootScheduleForTest)
                            {
                                var qTargets = new List<string>(quarantinedFiles);
                                qTargets.Add(quarantineDir);
                                if (isDedicatedQBase) qTargets.Add(effectiveQBase);
                                for (int i = 0; i < qTargets.Count; ++i)
                                {
                                    string qt = qTargets[i];
                                    if (File.Exists(qt) || Directory.Exists(qt))
                                    {
                                        if (PendingFileOps.MoveFileExDeleteOnReboot(qt, IntPtr.Zero, 0x4))
                                        {
                                            result.RebootScheduledCount++;
                                        }
                                        else
                                        {
                                            int qErr = Marshal.GetLastWin32Error();
                                            if ((File.Exists(qt) || Directory.Exists(qt)) && qErr != 2 && warningSink != null)
                                            {
                                                warningSink("Could not schedule reboot removal for quarantined item '" + qt + "' (Win32 error " + qErr + "); temporary file remains under '" + quarantineDir + "'.");
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Pass 3: Cross-volume fallback (or directory still held by an external process CWD).
            if (Directory.Exists(fullInstall))
            {
                var remainingItems = new List<FileSystemInfo>();
                CollectTreeItemsDeepestFirst(fullInstall, remainingItems);
                // Files before directories, deepest first.
                remainingItems.Sort((a, b) =>
                {
                    bool aIsFile = !(a is DirectoryInfo);
                    bool bIsFile = !(b is DirectoryInfo);
                    if (aIsFile != bIsFile) return aIsFile ? -1 : 1;
                    return b.FullName.Length.CompareTo(a.FullName.Length);
                });

                bool hasNonSelfRemaining = false;
                for (int i = 0; i < remainingItems.Count; ++i)
                {
                    if (string.IsNullOrWhiteSpace(normalizedDeferredExe) ||
                        !string.Equals(Path.GetFullPath(remainingItems[i].FullName), normalizedDeferredExe, StringComparison.OrdinalIgnoreCase))
                    {
                        hasNonSelfRemaining = true;
                        break;
                    }
                }

                if (hasNonSelfRemaining || string.IsNullOrWhiteSpace(normalizedDeferredExe))
                {
                    if (!skipRebootScheduleForTest)
                    {
                        var targets = new List<string>();
                        for (int i = 0; i < remainingItems.Count; ++i) targets.Add(remainingItems[i].FullName);
                        targets.Add(fullInstall);

                        var failedTargets = new List<string>();
                        for (int i = 0; i < targets.Count; ++i)
                        {
                            string targetPath = targets[i];
                            if (File.Exists(targetPath) || Directory.Exists(targetPath))
                            {
                                if (PendingFileOps.MoveFileExDeleteOnReboot(targetPath, IntPtr.Zero, 0x4))
                                {
                                    result.RebootScheduledCount++;
                                }
                                else
                                {
                                    int win32Err = Marshal.GetLastWin32Error();
                                    if ((File.Exists(targetPath) || Directory.Exists(targetPath)) && win32Err != 2)
                                    {
                                        failedTargets.Add(targetPath + " (Win32 error " + win32Err + ")");
                                    }
                                }
                            }
                        }
                        if (failedTargets.Count > 0)
                        {
                            throw new IOException(
                                "Could neither delete nor schedule reboot removal for in-use files: " +
                                string.Join("; ", failedTargets.ToArray()) +
                                ". Retaining uninstall entry so removal can be retried.");
                        }
                    }
                }
            }

            result.InstallDirRemoved = !Directory.Exists(fullInstall);
            return result;
        }

        // Non-recursive, Admin-ACL-verified sweep of stale %ProgramData%\KeyKeyWin-Uninst-* and
        // %ProgramData%\KeyKeyWin-Sweep-* directories. Never follows reparse points and never
        // deletes directories owned by non-administrators when requireAdminAcl is true (CWE-282 / CWE-367).
        public static void SweepStaleUninstStagingAndSweeperFiles(
            string excludeStageDir = "",
            string overrideRootForTest = null,
            bool requireAdminAcl = true)
        {
            try
            {
                string normExclude = string.IsNullOrWhiteSpace(excludeStageDir)
                    ? ""
                    : Path.GetFullPath(excludeStageDir).TrimEnd('\\', '/');
                var activeDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (string procName in new[] { "KeyKeyUninstall", "KeyKeyUninstSweep" })
                {
                    try
                    {
                        Process[] procs = Process.GetProcessesByName(procName);
                        for (int i = 0; i < procs.Length; ++i)
                        {
                            using (Process p = procs[i])
                            {
                                try
                                {
                                    string mPath = p.MainModule != null ? p.MainModule.FileName : null;
                                    if (!string.IsNullOrWhiteSpace(mPath))
                                    {
                                        activeDirs.Add(Path.GetDirectoryName(Path.GetFullPath(mPath)).TrimEnd('\\', '/'));
                                    }
                                }
                                catch { }
                            }
                        }
                    }
                    catch { }
                }

                string sweepRoot = !string.IsNullOrWhiteSpace(overrideRootForTest)
                    ? Path.GetFullPath(overrideRootForTest)
                    : Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
                if (string.IsNullOrWhiteSpace(sweepRoot) || !Directory.Exists(sweepRoot) || IsReparsePointPath(sweepRoot))
                {
                    return;
                }

                string[] patterns = new[] { "KeyKeyWin-Uninst-*", "KeyKeyWin-Sweep-*" };
                DateTime[] cutoffs = new[] { DateTime.UtcNow.AddMinutes(-10), DateTime.UtcNow.AddMinutes(-5) };
                for (int pi = 0; pi < patterns.Length; ++pi)
                {
                    string[] dirs;
                    try { dirs = Directory.GetDirectories(sweepRoot, patterns[pi]); }
                    catch { continue; }
                    for (int i = 0; i < dirs.Length; ++i)
                    {
                        try
                        {
                            string candFull = Path.GetFullPath(dirs[i]).TrimEnd('\\', '/');
                            if (!string.IsNullOrEmpty(normExclude) &&
                                string.Equals(candFull, normExclude, StringComparison.OrdinalIgnoreCase)) continue;
                            if (activeDirs.Contains(candFull)) continue;
                            FileAttributes attrs = File.GetAttributes(candFull);
                            if ((attrs & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != FileAttributes.Directory) continue;
                            if (Directory.GetLastWriteTimeUtc(candFull) > cutoffs[pi]) continue;
                            if (requireAdminAcl)
                            {
                                string reason;
                                if (!IsStrictlyAdminAndSystemOwnedAndProtected(candFull, out reason)) continue;
                            }
                            string[] topFiles = Directory.GetFiles(candFull, "*", SearchOption.TopDirectoryOnly);
                            for (int fi = 0; fi < topFiles.Length; ++fi)
                            {
                                try
                                {
                                    if ((File.GetAttributes(topFiles[fi]) & FileAttributes.ReparsePoint) == 0)
                                    {
                                        try { File.SetAttributes(topFiles[fi], FileAttributes.Normal); } catch { }
                                        File.Delete(topFiles[fi]);
                                    }
                                }
                                catch { }
                            }
                            TryDeleteEmptyNonReparseDirectory(candFull);
                        }
                        catch { }
                    }
                }
            }
            catch { }
        }

        // Canonical elevated machine uninstallation orchestrator shared by KeyKeyUninstall.exe
        // (100% compiled C#, zero scripting / zero console spawns) and Uninstall-KeyKeyWin.ps1.
        public static UninstallMachineResult UninstallMachinePackage(
            string installDir,
            bool explicitInstallDir,
            string targetUserSid,
            string targetUserAppData,
            bool skipLanguageListUpdate,
            bool removeUserData,
            string quietSelfExe = "",
            string quarantineRoot = "",
            string excludeStageDir = "",
            Action<string> warningSink = null)
        {
            bool lifeHeld;
            using (InstallLifecycleLock lifeLock = TryAcquireInstallLifecycleLock(120000, out lifeHeld))
            {
                if (!lifeHeld || lifeLock == null)
                {
                    throw new TimeoutException("Another KeyKeyWin installation or uninstallation is currently in progress.");
                }
                return UninstallMachinePackageCore(
                    installDir,
                    explicitInstallDir,
                    targetUserSid,
                    targetUserAppData,
                    skipLanguageListUpdate,
                    removeUserData,
                    quietSelfExe,
                    quarantineRoot,
                    excludeStageDir,
                    warningSink);
            }
        }

        internal static bool ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(
            int exitCode,
            bool bitnessComClsidExists,
            bool tipTreeExists64,
            bool tipTreeExists32)
        {
            return exitCode == 5 && !bitnessComClsidExists && !tipTreeExists64 && !tipTreeExists32;
        }

        private static bool IsTsfBitnessAlreadyUnregisteredInRegistry(RegistryView view, string clsidStr)
        {
            try
            {
                bool comExists = false;
                using (RegistryKey hklmView = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, view))
                using (RegistryKey clsidKey = hklmView.OpenSubKey(@"SOFTWARE\Classes\CLSID\" + clsidStr, false))
                {
                    comExists = (clsidKey != null);
                }

                bool tip64Exists = false;
                using (RegistryKey hklm64 = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                using (RegistryKey tipKey = hklm64.OpenSubKey(@"SOFTWARE\Microsoft\CTF\TIP\" + clsidStr, false))
                {
                    tip64Exists = (tipKey != null);
                }

                bool tip32Exists = false;
                using (RegistryKey hklm32 = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry32))
                using (RegistryKey tipKey = hklm32.OpenSubKey(@"SOFTWARE\Microsoft\CTF\TIP\" + clsidStr, false))
                {
                    tip32Exists = (tipKey != null);
                }

                return ShouldAcceptRegsvr32Exit5AsAlreadyUnregistered(5, comExists, tip64Exists, tip32Exists);
            }
            catch
            {
                return false;
            }
        }

        private static UninstallMachineResult UninstallMachinePackageCore(
            string installDir,
            bool explicitInstallDir,
            string targetUserSid,
            string targetUserAppData,
            bool skipLanguageListUpdate,
            bool removeUserData,
            string quietSelfExe,
            string quarantineRoot,
            string excludeStageDir,
            Action<string> warningSink)
        {
            string winDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
            if (string.IsNullOrWhiteSpace(winDir)) winDir = @"C:\Windows";
            try { Environment.CurrentDirectory = winDir; } catch { }

            string runtimeDir = null;
            string regInstallLocation = null;
            CinAssociationSnapshot cinSnapshot = new CinAssociationSnapshot();
            using (RegistryKey hklm64Read = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey uninstRegRead = hklm64Read.OpenSubKey(UninstallRegistrySubKey, false))
            {
                if (uninstRegRead != null)
                {
                    string rtVal = uninstRegRead.GetValue("ActiveRuntimeDir", "") as string;
                    if (!string.IsNullOrWhiteSpace(rtVal)) runtimeDir = rtVal;
                    string locVal = uninstRegRead.GetValue("InstallLocation", "") as string;
                    if (!string.IsNullOrWhiteSpace(locVal)) regInstallLocation = locVal;
                    cinSnapshot = ReadCinSnapshotFromUninstallKey(uninstRegRead);
                }
            }

            string effectiveInstallDir = installDir;
            if (!explicitInstallDir && !string.IsNullOrWhiteSpace(regInstallLocation))
            {
                effectiveInstallDir = regInstallLocation;
            }
            if (string.IsNullOrWhiteSpace(effectiveInstallDir))
            {
                effectiveInstallDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "KeyKeyWin");
            }
            effectiveInstallDir = Path.GetFullPath(effectiveInstallDir);
            if (effectiveInstallDir.Length > 3) effectiveInstallDir = effectiveInstallDir.TrimEnd('\\', '/');

            string[] dll64List = ResolveActiveRegisteredTsfDlls(runtimeDir, effectiveInstallDir, "KeyKeyTSF64.dll", RegistryView.Registry64, TipClsidStr);
            string[] dll32List = ResolveActiveRegisteredTsfDlls(runtimeDir, effectiveInstallDir, "KeyKeyTSF32.dll", RegistryView.Registry32, TipClsidStr);

            TargetUserContext targetCtx = ResolveTargetUserContext(targetUserSid, targetUserAppData);
            string userDataDir = Path.Combine(targetCtx.AppData, "KeyKey");
            if (!skipLanguageListUpdate)
            {
                DisableKeyKeyUserTip(targetCtx.Sid, userDataDir);
            }

            string regsvr64 = Path.Combine(winDir, @"System32\regsvr32.exe");
            string regsvr32 = Path.Combine(winDir, @"SysWOW64\regsvr32.exe");
            for (int i = 0; i < dll64List.Length; ++i)
            {
                if (File.Exists(dll64List[i]))
                {
                    string regOut;
                    int rc = RunSystemTool(regsvr64, "/s /u " + QuoteCommandLineArg(dll64List[i]), out regOut);
                    if (rc != 0 && !(rc == 5 && IsTsfBitnessAlreadyUnregisteredInRegistry(RegistryView.Registry64, TipClsidStr)))
                    {
                        throw new InvalidOperationException(
                            "Failed to unregister 64-bit TSF DLL '" + dll64List[i] +
                            "' (regsvr32 exit code " + rc + "). Aborting before deleting files or uninstall metadata.");
                    }
                }
            }
            for (int i = 0; i < dll32List.Length; ++i)
            {
                if (File.Exists(dll32List[i]))
                {
                    if (!File.Exists(regsvr32))
                    {
                        throw new FileNotFoundException(
                            "Cannot unregister 32-bit TSF DLL '" + dll32List[i] + "' because '" + regsvr32 + "' was not found.",
                            regsvr32);
                    }
                    string regOut;
                    int rc = RunSystemTool(regsvr32, "/s /u " + QuoteCommandLineArg(dll32List[i]), out regOut);
                    if (rc != 0 && !(rc == 5 && IsTsfBitnessAlreadyUnregisteredInRegistry(RegistryView.Registry32, TipClsidStr)))
                    {
                        throw new InvalidOperationException(
                            "Failed to unregister 32-bit TSF DLL '" + dll32List[i] +
                            "' (regsvr32 exit code " + rc + "). Aborting before deleting files or uninstall metadata.");
                    }
                }
            }

            SweepKeyKeyMachineComAndCtfRegistry(TipClsidStr);
            StopInstalledKeyKeyPreferences(effectiveInstallDir);
            StopRetiredKeyKeyUiHost(effectiveInstallDir, null);

            bool userDataRemoved = false;
            if (Directory.Exists(userDataDir))
            {
                if (removeUserData)
                {
                    try { PurgeSidAccessRulesTree(userDataDir, AppPackagesSid); } catch { }
                    if (!string.Equals(Path.GetFileName(userDataDir.TrimEnd('\\', '/')), "KeyKey", StringComparison.OrdinalIgnoreCase))
                    {
                        throw new InvalidOperationException(
                            "Refusing to remove unexpected user data path '" + userDataDir + "'. Retaining uninstall entry so cleanup can be retried.");
                    }
                    try
                    {
                        Directory.Delete(userDataDir, true);
                    }
                    catch (Exception ex)
                    {
                        throw new IOException(
                            "Failed to remove user data directory '" + userDataDir + "': " + ex.Message +
                            ". Close applications holding KeyKey user databases and retry uninstall; retaining uninstall entry so cleanup can be retried.",
                            ex);
                    }
                    if (Directory.Exists(userDataDir))
                    {
                        throw new IOException(
                            "User data directory '" + userDataDir + "' still exists after removal attempt. Retaining uninstall entry so cleanup can be retried.");
                    }
                    userDataRemoved = true;
                }
                else
                {
                    string[] markers = new[] { EvictActiveMarkerFileName, ".keykey_reload_gen" };
                    for (int i = 0; i < markers.Length; ++i)
                    {
                        string mf = Path.Combine(userDataDir, markers[i]);
                        if (File.Exists(mf))
                        {
                            try { File.Delete(mf); } catch { }
                        }
                    }
                    ResetUserDataPermissions(userDataDir);
                }
            }

            if (removeUserData && !string.IsNullOrWhiteSpace(targetCtx.AppData))
            {
                try
                {
                    string appDataParent = Path.GetDirectoryName(targetCtx.AppData.TrimEnd('\\', '/'));
                    if (!string.IsNullOrWhiteSpace(appDataParent))
                    {
                        string localTempFallback = Path.Combine(appDataParent, @"Local\Temp\KeyKeyAppContainer");
                        if (Directory.Exists(localTempFallback) && !IsReparsePointPath(localTempFallback))
                        {
                            try { Directory.Delete(localTempFallback, true); } catch { }
                        }
                        string localKeyKeyWinDir = Path.Combine(appDataParent, @"Local\KeyKeyWin");
                        string localUpdatesDir = Path.Combine(localKeyKeyWinDir, "Updates");
                        if (Directory.Exists(localUpdatesDir) && !IsReparsePointPath(localUpdatesDir))
                        {
                            try { Directory.Delete(localUpdatesDir, true); } catch { }
                        }
                        if (Directory.Exists(localKeyKeyWinDir) && !IsReparsePointPath(localKeyKeyWinDir))
                        {
                            TryDeleteEmptyNonReparseDirectory(localKeyKeyWinDir);
                        }
                        string pkgRoot = Path.Combine(appDataParent, @"Local\Packages");
                        if (Directory.Exists(pkgRoot))
                        {
                            string[] pkgs = Directory.GetDirectories(pkgRoot);
                            for (int i = 0; i < pkgs.Length; ++i)
                            {
                                string acFallback = Path.Combine(pkgs[i], @"AC\Temp\KeyKeyAppContainer");
                                if (Directory.Exists(acFallback) && !IsReparsePointPath(acFallback))
                                {
                                    try { Directory.Delete(acFallback, true); } catch { }
                                }
                            }
                        }
                    }
                }
                catch { }
            }

            string startMenuDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
                @"Microsoft\Windows\Start Menu\Programs\KeyKey");
            if (Directory.Exists(startMenuDir))
            {
                try { Directory.Delete(startMenuDir, true); } catch { }
            }

            using (RegistryKey hklm64Cin = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey classesSub = hklm64Cin.OpenSubKey(@"Software\Classes", true))
            {
                if (classesSub != null)
                {
                    RestoreCinAssociation(classesSub, cinSnapshot);
                }
            }

            using (RegistryKey hklm64RunDel = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            using (RegistryKey hklm32RunDel = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry32))
            {
                RemoveUiHostAutorun(hklm64RunDel, hklm32RunDel);
            }

            if (!string.IsNullOrWhiteSpace(targetCtx.Sid))
            {
                bool sameUser = string.Equals(targetCtx.Sid, targetCtx.CurrentSid, StringComparison.OrdinalIgnoreCase);
                RegistryKey userHiveForCin = null;
                try
                {
                    userHiveForCin = sameUser
                        ? Registry.CurrentUser
                        : Registry.Users.OpenSubKey(targetCtx.Sid, true);
                    if (userHiveForCin != null)
                    {
                        ClearUserExplorerCinCache(userHiveForCin);
                        RemoveUiHostAutorun(userHiveForCin);
                    }
                }
                finally
                {
                    if (userHiveForCin != null && !sameUser) userHiveForCin.Dispose();
                }
            }
            ShellAssocInterop.SHChangeNotify(0x08000000, 0, IntPtr.Zero, IntPtr.Zero);

            SweepStaleUninstStagingAndSweeperFiles(excludeStageDir);

            string sysTempRoot = Path.Combine(winDir, "Temp");
            string effectiveQuarantineRoot = ResolveQuarantineBaseDir(effectiveInstallDir, quarantineRoot, sysTempRoot);
            SweepStaleQuarantineDirectories(sysTempRoot, null, true);
            if (!string.Equals(effectiveQuarantineRoot, sysTempRoot, StringComparison.OrdinalIgnoreCase))
            {
                SweepStaleQuarantineDirectories(effectiveQuarantineRoot, null, true);
            }

            RemoveInstallTreeResult treeResult = RemoveKeyKeyInstallTree(
                effectiveInstallDir,
                effectiveQuarantineRoot,
                quietSelfExe,
                true,
                false,
                warningSink);

            using (RegistryKey hklm64Del = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
            {
                try { hklm64Del.DeleteSubKeyTree(UninstallRegistrySubKey, false); } catch { }
            }

            return new UninstallMachineResult
            {
                RebootScheduledCount = treeResult.RebootScheduledCount,
                QuarantineDir = treeResult.QuarantineDir,
                InstallDirRemoved = treeResult.InstallDirRemoved,
                UserDataRemoved = userDataRemoved,
                UserDataDir = userDataDir,
                EffectiveInstallDir = effectiveInstallDir
            };
        }

        // =========================================================================
        // Pure Managed PE Header CheckSum & Section Entropy Hygiene Helpers
        // =========================================================================

        public static uint ComputePeHeaderCheckSum(byte[] peBytes, out int checkSumFieldOffset, out uint existingHeaderSum)
        {
            if (peBytes == null || peBytes.Length < 0x100)
                throw new InvalidDataException("PE buffer is too small.");
            if (peBytes[0] != 0x4D || peBytes[1] != 0x5A)
                throw new InvalidDataException("Missing DOS MZ signature.");

            int peOff = BitConverter.ToInt32(peBytes, 0x3C);
            if (peOff < 0 || peOff + 24 + 68 > peBytes.Length)
                throw new InvalidDataException("PE header offset out of range.");
            if (peBytes[peOff] != 0x50 || peBytes[peOff + 1] != 0x45 || peBytes[peOff + 2] != 0 || peBytes[peOff + 3] != 0)
                throw new InvalidDataException("Missing PE\\0\\0 signature.");

            checkSumFieldOffset = peOff + 24 + 64;
            existingHeaderSum = BitConverter.ToUInt32(peBytes, checkSumFieldOffset);

            ulong sum = 0;
            int len = peBytes.Length;
            int limit = len - (len & 1);
            for (int i = 0; i < limit; i += 2)
            {
                int b0 = (i >= checkSumFieldOffset && i < checkSumFieldOffset + 4) ? 0 : peBytes[i];
                int b1 = (i + 1 >= checkSumFieldOffset && i + 1 < checkSumFieldOffset + 4) ? 0 : peBytes[i + 1];
                sum += (ulong)(b0 | (b1 << 8));
                if (sum > 0xFFFFFFFFUL)
                {
                    sum = (sum & 0xFFFFFFFFUL) + (sum >> 32);
                }
            }
            if ((len & 1) != 0)
            {
                int lastIdx = len - 1;
                int bLast = (lastIdx >= checkSumFieldOffset && lastIdx < checkSumFieldOffset + 4) ? 0 : peBytes[lastIdx];
                sum += (ulong)bLast;
            }
            sum = (sum & 0xFFFFUL) + (sum >> 16);
            sum = (sum & 0xFFFFUL) + (sum >> 16);
            return (uint)((sum & 0xFFFFUL) + (ulong)(uint)len);
        }

        public static uint StampPeHeaderCheckSum(string pePath)
        {
            if (string.IsNullOrWhiteSpace(pePath) || !File.Exists(pePath))
                throw new FileNotFoundException("PE binary not found.", pePath);

            byte[] bytes = File.ReadAllBytes(pePath);
            int chkOff;
            uint existing;
            uint computed = ComputePeHeaderCheckSum(bytes, out chkOff, out existing);
            if (computed == 0)
                throw new InvalidDataException("Computed zero PE checksum for '" + pePath + "'.");
            if (existing != computed)
            {
                byte[] chkBytes = BitConverter.GetBytes(computed);
                Buffer.BlockCopy(chkBytes, 0, bytes, chkOff, 4);
                int verifyOff;
                uint verifyHeader;
                uint verifyComputed = ComputePeHeaderCheckSum(bytes, out verifyOff, out verifyHeader);
                if (verifyHeader != computed || verifyComputed != computed)
                    throw new InvalidDataException("PE checksum post-write verification mismatch for '" + pePath + "'.");
                File.WriteAllBytes(pePath, bytes);
            }
            return computed;
        }

        public static bool VerifyPeHeaderCheckSum(string pePath, out uint headerSum, out uint computedSum)
        {
            byte[] bytes = File.ReadAllBytes(pePath);
            int chkOff;
            computedSum = ComputePeHeaderCheckSum(bytes, out chkOff, out headerSum);
            return headerSum != 0 && headerSum == computedSum;
        }

        public static void InspectPeSectionHygiene(
            string pePath,
            out long endOfSectionsOffset,
            out uint sizeOfCode,
            out uint debugDirSize,
            out double maxSectionEntropy,
            out string maxEntropySectionName)
        {
            byte[] bytes = File.ReadAllBytes(pePath);
            if (bytes.Length < 0x100 || bytes[0] != 0x4D || bytes[1] != 0x5A)
                throw new InvalidDataException("Invalid DOS MZ header: " + pePath);
            int peOff = BitConverter.ToInt32(bytes, 0x3C);
            if (peOff < 0 || peOff + 24 > bytes.Length ||
                bytes[peOff] != 0x50 || bytes[peOff + 1] != 0x45 || bytes[peOff + 2] != 0 || bytes[peOff + 3] != 0)
                throw new InvalidDataException("Invalid PE signature: " + pePath);

            ushort numSections = BitConverter.ToUInt16(bytes, peOff + 6);
            ushort optHeaderSize = BitConverter.ToUInt16(bytes, peOff + 20);
            ushort optMagic = BitConverter.ToUInt16(bytes, peOff + 24);
            sizeOfCode = BitConverter.ToUInt32(bytes, peOff + 24 + 4);
            int ddOff = (optMagic == 0x20B) ? (peOff + 24 + 112) : (peOff + 24 + 96);
            debugDirSize = (ddOff + 6 * 8 + 8 <= bytes.Length)
                ? BitConverter.ToUInt32(bytes, ddOff + 6 * 8 + 4)
                : 0u;

            int secBase = peOff + 24 + optHeaderSize;
            endOfSectionsOffset = 0;
            maxSectionEntropy = 0.0;
            maxEntropySectionName = "";
            int[] counts = new int[256];
            for (int i = 0; i < numSections; ++i)
            {
                int o = secBase + (i * 40);
                if (o + 40 > bytes.Length) break;
                string secName = Encoding.ASCII.GetString(bytes, o, 8).TrimEnd('\0');
                uint rawSize = BitConverter.ToUInt32(bytes, o + 16);
                uint rawPtr = BitConverter.ToUInt32(bytes, o + 20);
                if (rawSize > 0)
                {
                    long end = (long)rawPtr + (long)rawSize;
                    if (end > endOfSectionsOffset) endOfSectionsOffset = end;
                    if (end <= bytes.Length)
                    {
                        Array.Clear(counts, 0, 256);
                        int startIdx = (int)rawPtr;
                        int endIdx = (int)end;
                        for (int p = startIdx; p < endIdx; ++p) counts[bytes[p]]++;
                        double ent = 0.0;
                        double total = (double)rawSize;
                        for (int b = 0; b < 256; ++b)
                        {
                            if (counts[b] > 0)
                            {
                                double pr = (double)counts[b] / total;
                                ent -= pr * (Math.Log(pr) / Math.Log(2.0));
                            }
                        }
                        if (ent > maxSectionEntropy)
                        {
                            maxSectionEntropy = ent;
                            maxEntropySectionName = secName;
                        }
                    }
                }
            }
        }

        private static void WriteAsciiField(byte[] dst, int offset, int length, string text)
        {
            byte[] ascii = Encoding.ASCII.GetBytes(text);
            int n = Math.Min(ascii.Length, length);
            Buffer.BlockCopy(ascii, 0, dst, offset, n);
        }

        private static int ReadExactStreamBytes(Stream s, byte[] buf, int count)
        {
            int total = 0;
            while (total < count)
            {
                int n = s.Read(buf, total, count - total);
                if (n <= 0) break;
                total += n;
            }
            return total;
        }

        private static long ParseTarOctal(byte[] hdr, int offset, int length)
        {
            int end = offset + length;
            int idx = offset;
            while (idx < end && (hdr[idx] == 0x20 || hdr[idx] == 0x00)) idx++;
            long val = 0;
            bool anyDigit = false;
            while (idx < end && hdr[idx] != 0x00 && hdr[idx] != 0x20)
            {
                byte b = hdr[idx++];
                if (b < (byte)'0' || b > (byte)'7')
                {
                    throw new InvalidDataException("Invalid octal digit in POSIX tar header.");
                }
                anyDigit = true;
                val = (val * 8L) + (long)(uint)(b - (byte)'0');
            }
            if (!anyDigit)
            {
                throw new InvalidDataException("Empty octal field in POSIX tar header.");
            }
            return val;
        }

        // Standard, unencrypted POSIX USTAR .tar.gz writer (deterministic mtime=0, pure System.dll GZipStream).
        public static void WriteDirectoryToTarGz(string sourceDir, string outTarGzPath)
        {
            if (string.IsNullOrWhiteSpace(sourceDir) || !Directory.Exists(sourceDir))
            {
                throw new DirectoryNotFoundException("Tar.gz source directory not found: " + sourceDir);
            }
            if (string.IsNullOrWhiteSpace(outTarGzPath))
            {
                throw new ArgumentException("Output .tar.gz path must not be empty.", "outTarGzPath");
            }

            string fullSrc = Path.GetFullPath(sourceDir).TrimEnd('\\', '/');
            string fullSrcPrefix = fullSrc + "\\";
            string[] absFiles = Directory.GetFiles(fullSrc, "*", SearchOption.AllDirectories);
            if (absFiles.Length == 0)
            {
                throw new InvalidOperationException("Cannot pack empty payload directory: " + fullSrc);
            }

            var relList = new List<KeyValuePair<string, string>>(absFiles.Length);
            for (int i = 0; i < absFiles.Length; ++i)
            {
                string abs = Path.GetFullPath(absFiles[i]);
                if (!abs.StartsWith(fullSrcPrefix, StringComparison.OrdinalIgnoreCase))
                {
                    throw new InvalidOperationException("Source file escapes source root: " + abs);
                }
                string rel = abs.Substring(fullSrcPrefix.Length).Replace('\\', '/');
                byte[] relUtf8 = Encoding.UTF8.GetBytes(rel);
                if (relUtf8.Length == 0 || relUtf8.Length > 100)
                {
                    throw new InvalidOperationException("Tar USTAR relative path exceeds 100 UTF-8 bytes: " + rel);
                }
                relList.Add(new KeyValuePair<string, string>(rel, abs));
            }
            relList.Sort((a, b) => string.CompareOrdinal(a.Key, b.Key));

            string outParent = Path.GetDirectoryName(Path.GetFullPath(outTarGzPath));
            if (!string.IsNullOrEmpty(outParent))
            {
                Directory.CreateDirectory(outParent);
            }

            byte[] ioBuf = new byte[65536];
            byte[] zeroPad = new byte[1024];
            using (var outFs = new FileStream(outTarGzPath, FileMode.Create, FileAccess.Write, FileShare.None))
            {
                using (var gz = new GZipStream(outFs, CompressionMode.Compress, true))
                {
                    for (int i = 0; i < relList.Count; ++i)
                    {
                        string rel = relList[i].Key;
                        string abs = relList[i].Value;
                        long fileLen = new FileInfo(abs).Length;
                        if (fileLen < 0 || fileLen > (256L * 1024L * 1024L))
                        {
                            throw new InvalidOperationException("Payload file size out of supported range: " + rel);
                        }

                        byte[] hdr = new byte[512];
                        byte[] nameBytes = Encoding.UTF8.GetBytes(rel);
                        Buffer.BlockCopy(nameBytes, 0, hdr, 0, nameBytes.Length);
                        WriteAsciiField(hdr, 100, 8, "0000644\0");
                        WriteAsciiField(hdr, 108, 8, "0000000\0");
                        WriteAsciiField(hdr, 116, 8, "0000000\0");
                        WriteAsciiField(hdr, 124, 12, Convert.ToString(fileLen, 8).PadLeft(11, '0') + "\0");
                        WriteAsciiField(hdr, 136, 12, "00000000000\0");
                        for (int c = 148; c < 156; ++c) hdr[c] = 0x20;
                        hdr[156] = (byte)'0';
                        WriteAsciiField(hdr, 257, 6, "ustar\0");
                        WriteAsciiField(hdr, 263, 2, "00");

                        int sum = 0;
                        for (int b = 0; b < 512; ++b) sum += hdr[b];
                        WriteAsciiField(hdr, 148, 6, Convert.ToString(sum, 8).PadLeft(6, '0'));
                        hdr[154] = 0x00;
                        hdr[155] = 0x20;

                        gz.Write(hdr, 0, 512);

                        long written = 0;
                        using (var inFs = new FileStream(abs, FileMode.Open, FileAccess.Read, FileShare.Read))
                        {
                            int n;
                            while ((n = inFs.Read(ioBuf, 0, ioBuf.Length)) > 0)
                            {
                                gz.Write(ioBuf, 0, n);
                                written += n;
                            }
                        }
                        if (written != fileLen)
                        {
                            throw new IOException("Payload file length changed while packing: " + rel);
                        }

                        int pad = (int)((512L - (fileLen % 512L)) % 512L);
                        if (pad > 0)
                        {
                            gz.Write(zeroPad, 0, pad);
                        }
                    }

                    // Standard two 512-byte NUL end-of-archive blocks.
                    gz.Write(zeroPad, 0, 1024);
                }
                outFs.Flush(true);
            }
        }

        // Strict POSIX USTAR .tar.gz extractor with header checksum, typeflag allowlist,
        // CWE-22 Tar-Slip canonicalization, and CWE-409 decompression-bomb caps.
        public static void ExtractTarGzToDirectorySafe(Stream boundedTarGzStream, string destinationDir)
        {
            if (boundedTarGzStream == null) throw new ArgumentNullException("boundedTarGzStream");
            if (string.IsNullOrWhiteSpace(destinationDir)) throw new ArgumentException("Destination directory required.", "destinationDir");

            string fullDest = Path.GetFullPath(destinationDir);
            Directory.CreateDirectory(fullDest);
            string fullDestPrefix = fullDest.EndsWith("\\", StringComparison.Ordinal) ? fullDest : (fullDest + "\\");

            const int maxEntries = 256;
            const long maxSingleFileBytes = 256L * 1024L * 1024L;
            const long maxTotalBytes = 512L * 1024L * 1024L;

            int entryCount = 0;
            long totalExtracted = 0;
            byte[] hdr = new byte[512];
            byte[] ioBuf = new byte[65536];
            byte[] padBuf = new byte[512];

            using (var gz = new GZipStream(boundedTarGzStream, CompressionMode.Decompress, true))
            {
                while (true)
                {
                    int got = ReadExactStreamBytes(gz, hdr, 512);
                    if (got == 0)
                    {
                        break;
                    }
                    if (got != 512)
                    {
                        throw new InvalidDataException("Truncated POSIX tar header block (" + got + " bytes).");
                    }

                    bool allZero = true;
                    for (int i = 0; i < 512; ++i)
                    {
                        if (hdr[i] != 0)
                        {
                            allZero = false;
                            break;
                        }
                    }
                    if (allZero)
                    {
                        break;
                    }

                    entryCount++;
                    if (entryCount > maxEntries)
                    {
                        throw new InvalidDataException("Tar.gz archive exceeded maximum entry limit (" + maxEntries + ").");
                    }

                    if (hdr[257] != (byte)'u' || hdr[258] != (byte)'s' || hdr[259] != (byte)'t' ||
                        hdr[260] != (byte)'a' || hdr[261] != (byte)'r')
                    {
                        throw new InvalidDataException("Invalid POSIX ustar header magic in payload archive.");
                    }

                    long storedSum = ParseTarOctal(hdr, 148, 8);
                    long computedSum = 0;
                    for (int i = 0; i < 512; ++i)
                    {
                        computedSum += (i >= 148 && i < 156) ? 0x20L : (long)hdr[i];
                    }
                    if (storedSum != computedSum)
                    {
                        throw new InvalidDataException("POSIX tar header checksum mismatch.");
                    }

                    byte typeFlag = hdr[156];
                    if (typeFlag != 0 && typeFlag != (byte)'0' && typeFlag != (byte)'5')
                    {
                        throw new InvalidDataException("Blocked unsupported or unsafe tar entry typeflag: 0x" + typeFlag.ToString("X2", CultureInfo.InvariantCulture));
                    }

                    int nameLen = 0;
                    while (nameLen < 100 && hdr[nameLen] != 0) nameLen++;
                    string rawName = Encoding.UTF8.GetString(hdr, 0, nameLen);
                    if (string.IsNullOrWhiteSpace(rawName) ||
                        rawName.StartsWith("/", StringComparison.Ordinal) ||
                        rawName.StartsWith("\\", StringComparison.Ordinal) ||
                        rawName.IndexOf(':') >= 0)
                    {
                        throw new InvalidOperationException("Blocked unsafe tar entry path: " + rawName);
                    }

                    string normalized = rawName.Replace('/', '\\').TrimEnd('\\');
                    string[] segments = normalized.Split('\\');
                    for (int s = 0; s < segments.Length; ++s)
                    {
                        if (segments[s].Length == 0 || segments[s] == "." || segments[s] == "..")
                        {
                            throw new InvalidOperationException("Blocked unsafe tar entry path segment: " + rawName);
                        }
                    }

                    string targetPath = Path.GetFullPath(Path.Combine(fullDest, normalized));
                    if (!targetPath.StartsWith(fullDestPrefix, StringComparison.OrdinalIgnoreCase))
                    {
                        throw new InvalidOperationException("Blocked tar-slip entry path: " + rawName);
                    }

                    long entrySize = ParseTarOctal(hdr, 124, 12);
                    if (entrySize < 0 || entrySize > maxSingleFileBytes || (totalExtracted + entrySize) > maxTotalBytes)
                    {
                        throw new InvalidDataException("Tar.gz entry size out of allowed bounds: " + rawName + " (" + entrySize + " B).");
                    }

                    if (typeFlag == (byte)'5')
                    {
                        if (entrySize != 0)
                        {
                            throw new InvalidDataException("Tar directory entry must have zero size: " + rawName);
                        }
                        Directory.CreateDirectory(targetPath);
                        continue;
                    }

                    string parent = Path.GetDirectoryName(targetPath);
                    if (!string.IsNullOrEmpty(parent))
                    {
                        Directory.CreateDirectory(parent);
                    }

                    using (var dst = new FileStream(targetPath, FileMode.Create, FileAccess.Write, FileShare.None))
                    {
                        long remaining = entrySize;
                        while (remaining > 0)
                        {
                            int want = (remaining > ioBuf.Length) ? ioBuf.Length : (int)remaining;
                            int n = gz.Read(ioBuf, 0, want);
                            if (n <= 0)
                            {
                                throw new InvalidDataException("Unexpected EOF while extracting tar entry: " + rawName);
                            }
                            dst.Write(ioBuf, 0, n);
                            remaining -= n;
                            totalExtracted += n;
                        }
                    }

                    int pad = (int)((512L - (entrySize % 512L)) % 512L);
                    if (pad > 0)
                    {
                        int padRead = ReadExactStreamBytes(gz, padBuf, pad);
                        if (padRead != pad)
                        {
                            throw new InvalidDataException("Truncated tar block padding after entry: " + rawName);
                        }
                    }
                }
            }

            if (entryCount == 0)
            {
                throw new InvalidDataException("Payload tar.gz archive contained zero entries.");
            }
        }

        // Detects any trailing ZIP End-of-Central-Directory marker (PK\x05\x06) that causes AV scanners
        // to classify an executable as a (ZipSfx) self-extracting dropper container.
        public static bool HasTrailingZipEocdSignature(string filePath, int tailWindowBytes = 65792)
        {
            if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath))
            {
                return false;
            }
            using (var fs = new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            {
                int window = (int)Math.Min(fs.Length, (long)Math.Max(22, tailWindowBytes));
                if (window < 4) return false;
                fs.Seek(fs.Length - window, SeekOrigin.Begin);
                byte[] tail = new byte[window];
                int got = ReadExactStreamBytes(fs, tail, window);
                for (int i = 0; i <= got - 4; ++i)
                {
                    if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 && tail[i + 3] == 0x06)
                    {
                        return true;
                    }
                }
                return false;
            }
        }
    }
}
