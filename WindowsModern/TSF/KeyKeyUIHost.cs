//
// KeyKeyUIHost.cs
// Thin .NET Framework 4.8 Medium-IL launcher for KeyKey Windows 11 Immersive UI Host.
// Delegates the session singleton Win32/Direct2D popup broker loop to KeyKeyTSF64.dll!KeyKeyRunUiHostW
// in the same directory so zero popup code is duplicated in a standalone native executable.
// KeyKeyWin created by Keith Li. MIT License.
//

using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;

[assembly: AssemblyTitle("KeyKey Windows 11 Immersive UI Host")]
[assembly: AssemblyDescription("KeyKey Windows 11 Medium-IL Immersive Popup UI Host")]
[assembly: AssemblyCompany("KeyKeyWin")]
[assembly: AssemblyProduct("KeyKey for Windows 11")]
[assembly: AssemblyCopyright("KeyKeyWin created by Keith Li. MIT License.")]
[assembly: AssemblyVersion("1.0.31.0")]
[assembly: AssemblyFileVersion("1.0.31.0")]
[assembly: AssemblyInformationalVersion("1.0.31-win11-2026")]

namespace KeyKeyUiHost
{
    internal static class Program
    {
        private const uint LOAD_LIBRARY_SEARCH_APPLICATION_DIR = 0x00000200u;
        private const uint LOAD_LIBRARY_SEARCH_SYSTEM32 = 0x00000800u;

        [DllImport("kernel32.dll", ExactSpelling = true, SetLastError = true)]
        private static extern bool SetDefaultDllDirectories(uint directoryFlags);

        [DllImport("KeyKeyTSF64.dll", CallingConvention = CallingConvention.StdCall, CharSet = CharSet.Unicode, ExactSpelling = true)]
        private static extern int KeyKeyRunUiHostW(string reservedCmdLine);

        [STAThread]
        private static int Main(string[] args)
        {
            try
            {
                SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            }
            catch
            {
            }

            string baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string tsfDll = Path.Combine(baseDir ?? string.Empty, "KeyKeyTSF64.dll");
            if (!File.Exists(tsfDll))
            {
                return 1;
            }

            return KeyKeyRunUiHostW(null);
        }
    }
}
