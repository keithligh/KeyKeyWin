using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Windows.Forms;

[assembly: AssemblyTitle("KeyKey Preferences")]
[assembly: AssemblyDescription("KeyKey Preferences and User Phrase Editor for Windows 11")]
[assembly: AssemblyCompany("KeyKeyWin")]
[assembly: AssemblyProduct("KeyKey for Windows 11")]
[assembly: AssemblyCopyright("KeyKeyWin created by Keith Li. MIT License.")]

namespace KeyKeyPreferences
{
    internal static class Program
    {
        internal const int WM_COPYDATA = 0x004A;
        internal const int WM_KEYDOWN = 0x0100;
        internal const int SW_RESTORE = 9;
        private const uint SMTO_ABORTIFHUNG = 0x0002;
        internal static readonly IntPtr IpcMagic = new IntPtr(0x4B4B5052); // 'KKPR'
        internal const string WindowPropTag = "KeyKeyWin.Preferences.WindowTag";
        private static readonly Guid ClsidTfThreadMgr = new Guid("529A9E6B-6587-4F23-AB9E-9C7D683E3C50");
        private const uint TfTmaeNoActivateTip = 0x00000001u;

        [ComImport, Guid("0AB198EF-6477-4EE8-8812-6780EDB82D5E"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface ITfThreadMgr2
        {
            [PreserveSig] int Activate(out uint ptid);
            [PreserveSig] int Deactivate();
            [PreserveSig] int CreateDocumentMgr(out IntPtr ppdim);
            [PreserveSig] int EnumDocumentMgrs(out IntPtr ppenum);
            [PreserveSig] int GetFocus(out IntPtr ppdimFocus);
            [PreserveSig] int SetFocus(IntPtr pdimFocus);
            [PreserveSig] int IsThreadFocus([MarshalAs(UnmanagedType.Bool)] out bool pfThreadFocus);
            [PreserveSig] int GetFunctionProvider(ref Guid clsid, out IntPtr ppFuncProv);
            [PreserveSig] int EnumFunctionProviders(out IntPtr ppenum);
            [PreserveSig] int GetGlobalCompartment(out IntPtr ppCompMgr);
            [PreserveSig] int ActivateEx(out uint ptid, uint dwFlags);
            [PreserveSig] int GetActiveFlags(out uint lpdwFlags);
        }

        private sealed class HermeticNoTipTsfScope : IDisposable
        {
            private readonly string _prevUserDir;
            private ITfThreadMgr2 _tm;
            private bool _activated;

            public HermeticNoTipTsfScope(string isolatedUserDir)
            {
                _prevUserDir = Environment.GetEnvironmentVariable("KEYKEYWIN_USER_DIR");
                if (!string.IsNullOrEmpty(isolatedUserDir))
                {
                    Environment.SetEnvironmentVariable("KEYKEYWIN_USER_DIR", isolatedUserDir);
                }
                try
                {
                    Type tmType = Type.GetTypeFromCLSID(ClsidTfThreadMgr, false);
                    if (tmType != null)
                    {
                        _tm = Activator.CreateInstance(tmType) as ITfThreadMgr2;
                        if (_tm != null)
                        {
                            uint tid;
                            if (_tm.ActivateEx(out tid, TfTmaeNoActivateTip) == 0)
                            {
                                _activated = true;
                            }
                        }
                    }
                }
                catch
                {
                    // Non-fatal on minimal headless environments lacking msctf.dll.
                }
            }

            public void Dispose()
            {
                if (_tm != null)
                {
                    if (_activated)
                    {
                        try { _tm.Deactivate(); } catch { }
                        _activated = false;
                    }
                    try { Marshal.ReleaseComObject(_tm); } catch { }
                    _tm = null;
                }
                Environment.SetEnvironmentVariable("KEYKEYWIN_USER_DIR", _prevUserDir);
            }
        }

        private delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

        [StructLayout(LayoutKind.Sequential)]
        internal struct COPYDATASTRUCT
        {
            public IntPtr dwData;
            public int cbData;
            public IntPtr lpData;
        }

        [DllImport("user32.dll")]
        private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        internal static extern IntPtr GetPropW(IntPtr hWnd, string lpString);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        internal static extern bool SetPropW(IntPtr hWnd, string lpString, IntPtr hData);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        internal static extern IntPtr RemovePropW(IntPtr hWnd, string lpString);

        [DllImport("user32.dll")]
        private static extern bool IsIconic(IntPtr hWnd);

        [DllImport("user32.dll")]
        private static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);

        [DllImport("user32.dll")]
        private static extern bool SetForegroundWindow(IntPtr hWnd);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr SendMessageTimeoutW(
            IntPtr hWnd,
            int msg,
            IntPtr wParam,
            ref COPYDATASTRUCT lParam,
            uint fuFlags,
            uint uTimeout,
            out IntPtr lpdwResult);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern IntPtr SendMessageW(IntPtr hWnd, int msg, IntPtr wParam, IntPtr lParam);

        internal static void SendKeyDownForTest(IntPtr hWnd, Keys key)
        {
            SendMessageW(hWnd, WM_KEYDOWN, new IntPtr((int)key), IntPtr.Zero);
        }

        private static IntPtr FindExistingPreferencesWindow()
        {
            IntPtr found = IntPtr.Zero;
            EnumWindows((hWnd, lParam) =>
            {
                if (GetPropW(hWnd, WindowPropTag) == new IntPtr(1))
                {
                    found = hWnd;
                    return false;
                }
                return true;
            }, IntPtr.Zero);
            return found;
        }

        private static bool TryAcquireMutex(Mutex mutex, int timeoutMs)
        {
            try
            {
                return mutex.WaitOne(timeoutMs, false);
            }
            catch (AbandonedMutexException)
            {
                // Previous owner terminated abnormally; this process now owns the mutex.
                return true;
            }
        }

        private static bool TryForwardToExistingInstance(string command)
        {
            IntPtr existing = FindExistingPreferencesWindow();
            if (existing == IntPtr.Zero)
            {
                return false;
            }

            byte[] payload = Encoding.UTF8.GetBytes(command ?? "OPEN:GENERAL");
            IntPtr unmanaged = Marshal.AllocHGlobal(payload.Length);
            bool accepted = false;
            try
            {
                Marshal.Copy(payload, 0, unmanaged, payload.Length);
                var cds = new COPYDATASTRUCT
                {
                    dwData = IpcMagic,
                    cbData = payload.Length,
                    lpData = unmanaged
                };
                IntPtr ack = IntPtr.Zero;
                IntPtr sent = SendMessageTimeoutW(existing, WM_COPYDATA, IntPtr.Zero, ref cds, SMTO_ABORTIFHUNG, 3000, out ack);
                accepted = (sent != IntPtr.Zero && ack != IntPtr.Zero);
            }
            finally
            {
                Marshal.FreeHGlobal(unmanaged);
            }

            if (accepted)
            {
                if (IsIconic(existing))
                {
                    ShowWindow(existing, SW_RESTORE);
                }
                SetForegroundWindow(existing);
            }
            return accepted;
        }

        private static string GetUserMutexName()
        {
            try
            {
                using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                {
                    if (id != null && id.User != null)
                    {
                        return "Local\\KeyKeyWin.Preferences.SingleInstance." + id.User.Value;
                    }
                }
            }
            catch
            {
            }
            return "Local\\KeyKeyWin.Preferences.SingleInstance";
        }

        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            bool openPhrases = false;
            bool openGeneric = false;
            bool openSnippets = false;
            bool openUpdate = false;
            string installCinHeadlessPath = null;
            string installCinUiPath = null;
            string selfTestDir = null;
            string dumpPngDir = null;

            for (int i = 0; i < args.Length; ++i)
            {
                string arg = args[i];
                if (string.Equals(arg, "/phrases", StringComparison.OrdinalIgnoreCase))
                {
                    openPhrases = true;
                }
                else if (string.Equals(arg, "/generic", StringComparison.OrdinalIgnoreCase))
                {
                    openGeneric = true;
                }
                else if (string.Equals(arg, "/snippets", StringComparison.OrdinalIgnoreCase))
                {
                    openSnippets = true;
                }
                else if (string.Equals(arg, "/update", StringComparison.OrdinalIgnoreCase))
                {
                    openUpdate = true;
                }
                else if (string.Equals(arg, "/install-cin", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    installCinHeadlessPath = args[++i];
                }
                else if (string.Equals(arg, "/install-cin-ui", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    installCinUiPath = args[++i];
                }
                else if (string.Equals(arg, "--self-test", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    selfTestDir = args[++i];
                }
                else if (string.Equals(arg, "--dump-ui-pngs", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                {
                    dumpPngDir = args[++i];
                }
                else if (!arg.StartsWith("/", StringComparison.Ordinal) &&
                         !arg.StartsWith("-", StringComparison.Ordinal) &&
                         string.Equals(Path.GetExtension(arg), ".cin", StringComparison.OrdinalIgnoreCase))
                {
                    // Explorer double-click association: KeyKeyPreferences.exe "%1"
                    installCinUiPath = arg;
                }
            }

            if (!string.IsNullOrEmpty(selfTestDir))
            {
                return RunSelfTest(selfTestDir);
            }
            if (!string.IsNullOrEmpty(dumpPngDir))
            {
                return RunDumpUiPngs(dumpPngDir);
            }

            string userDir = PlistStore.ResolveUserConfigDir();
            string systemDbPath = PlistStore.ResolveSystemDbPath();

            if (!string.IsNullOrEmpty(installCinHeadlessPath))
            {
                CinTableInfo installed;
                string err;
                if (CinHelper.InstallCinHeadless(userDir, installCinHeadlessPath, out installed, out err))
                {
                    return 0;
                }
                Console.Error.WriteLine("Failed to install .cin table: " + err);
                return 1;
            }

            bool ownsMutex = false;
            using (var singleInstanceMutex = new Mutex(false, GetUserMutexName()))
            {
                try
                {
                    ownsMutex = TryAcquireMutex(singleInstanceMutex, 0);
                    if (!ownsMutex)
                    {
                        string ipcCmd = !string.IsNullOrEmpty(installCinUiPath)
                            ? "IMPORT_CIN:" + Path.GetFullPath(installCinUiPath)
                            : (openUpdate ? "OPEN:UPDATE" : (openSnippets ? "OPEN:SNIPPETS" : (openGeneric ? "OPEN:GENERIC" : (openPhrases ? "OPEN:PHRASES" : "OPEN:GENERAL"))));

                        var sw = Stopwatch.StartNew();
                        while (sw.ElapsedMilliseconds < 5000)
                        {
                            if (TryForwardToExistingInstance(ipcCmd))
                            {
                                return 0;
                            }
                            ownsMutex = TryAcquireMutex(singleInstanceMutex, 50);
                            if (ownsMutex)
                            {
                                break;
                            }
                        }

                        if (!ownsMutex)
                        {
                            if (TryForwardToExistingInstance(ipcCmd))
                            {
                                return 0;
                            }
                            Console.Error.WriteLine("[KeyKeyPreferences] Another KeyKey Preferences instance owns the session and did not acknowledge IPC handoff.");
                            return 1;
                        }
                    }

                    if (!string.IsNullOrEmpty(installCinUiPath))
                    {
                        PlistDocument generalDoc = PlistStore.Load(PlistStore.PathForModule(userDir));
                        string uiLang = generalDoc.GetString("UiLanguage", "zh-HK");
                        CinTableInfo installed;
                        bool ok = CinHelper.InstallCinInteractive(null, userDir, installCinUiPath, uiLang, true, out installed);
                        return ok ? 0 : 1;
                    }

                    using (var form = new PreferencesForm(userDir, systemDbPath, openPhrases, null, openGeneric, null, openSnippets, openUpdate))
                    {
                        Application.Run(form);
                    }
                    return 0;
                }
                finally
                {
                    if (ownsMutex)
                    {
                        try { singleInstanceMutex.ReleaseMutex(); } catch { }
                    }
                }
            }
        }

        private static void WarmUpWinFormsAndGdiHost(string systemDb)
        {
            // Isolate one-time headless Windows cold-start initialization (GDI+, CJK FontCache,
            // System.Xml JIT, embedded Icon decode, SystemEvents, OleInitialize/RegisterDragDrop,
            // comctl32/uxtheme WinForms control classes, DataGridView, and PreferencesForm RyuJIT)
            // from the cold-directory PreferencesForm lazy-construction timing check.
            var warmSw = Stopwatch.StartNew();
            string warmDir = Path.Combine(
                Path.GetTempPath(),
                "KeyKeyPrefJitWarm_" + Process.GetCurrentProcess().Id + "_" + Guid.NewGuid().ToString("N"));
            string prevUserDir = Environment.GetEnvironmentVariable("KEYKEYWIN_USER_DIR");
            try
            {
                Directory.CreateDirectory(warmDir);
                Environment.SetEnvironmentVariable("KEYKEYWIN_USER_DIR", warmDir);
                using (var warmDgv = new DataGridView())
                {
                    var _ = warmDgv.Columns;
                }
                using (var warmPrefForm = new PreferencesForm(warmDir, systemDb, false))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(warmPrefForm);
                    }
                    finally
                    {
                        warmPrefForm.Hide();
                    }
                }
            }
            finally
            {
                Environment.SetEnvironmentVariable("KEYKEYWIN_USER_DIR", prevUserDir);
                try
                {
                    if (Directory.Exists(warmDir))
                        Directory.Delete(warmDir, true);
                }
                catch { }
            }
            warmSw.Stop();
            Console.WriteLine("[SelfTest] WinForms/GDI+/RyuJIT host warmup: " + warmSw.ElapsedMilliseconds + " ms");
        }

        private static int RunSelfTest(string isolatedDir)
        {
            using (new HermeticNoTipTsfScope(isolatedDir))
            try
            {
                string systemDb = PlistStore.ResolveSystemDbPath();
                string userDb = Path.Combine(isolatedDir, "OVIMMandarinPackage", "SmartMandarinUserData.db");

                // 0. Warm one-time OS/WinForms/GDI+/RyuJIT host services in a disposable temp dir,
                //    then recreate isolatedDir fresh and measure cold-directory PreferencesForm
                //    construction + handle creation while verifying lazy Tab 5/6 loading.
                WarmUpWinFormsAndGdiHost(systemDb);

                if (Directory.Exists(isolatedDir))
                    Directory.Delete(isolatedDir, true);
                Directory.CreateDirectory(isolatedDir);

                var coldSw = Stopwatch.StartNew();
                using (var coldForm = new PreferencesForm(isolatedDir, systemDb, false))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(coldForm);
                        coldSw.Stop();
                        Console.WriteLine("[SelfTest] PreferencesForm cold construction: " + coldSw.ElapsedMilliseconds + " ms");
                        if (coldSw.ElapsedMilliseconds >= 6000)
                            throw new Exception("PreferencesForm cold construction exceeded 6000 ms post-warmup CI ceiling: " + coldSw.ElapsedMilliseconds + " ms");
                        if (coldForm.IsPhraseGridLoadedForTest())
                            throw new Exception("Phrases tab should remain lazy (unloaded) on initial General tab open.");
                        if (coldForm.AreBuiltInSnippetsLoadedForTest())
                            throw new Exception("Snippets built-in categories should remain lazy (unloaded) on initial General tab open.");
                        if (!coldForm.SelectPageByIndexForTest(4) || !coldForm.IsPhraseGridLoadedForTest())
                            throw new Exception("Selecting Phrases tab did not lazily load the user phrase grid.");
                        if (coldForm.AreBuiltInSnippetsLoadedForTest())
                            throw new Exception("Selecting Phrases tab should not eagerly load Snippets built-in categories.");
                        if (!coldForm.SelectPageByIndexForTest(5) || !coldForm.AreBuiltInSnippetsLoadedForTest())
                            throw new Exception("Selecting Snippets tab did not lazily load built-in categories.");
                    }
                    finally
                    {
                        coldForm.Hide();
                    }
                }

                // 1. Verify Hong Kong primary, legacy zh-TW normalization, zh-CN, and en locales round-trip cleanly.
                string[] locales = new[] { "zh-HK", "zh-TW", "zh-CN", "en" };
                foreach (string loc in locales)
                {
                    using (var form = new PreferencesForm(isolatedDir, systemDb, false, loc, false))
                    {
                        if (form.Icon == null)
                            throw new Exception("PreferencesForm did not load embedded application Icon.");
                        using (var smIco = new System.Drawing.Icon(form.Icon, SystemInformation.SmallIconSize))
                        {
                            if (smIco.Handle == IntPtr.Zero)
                                throw new Exception("Embedded application Icon returned a null SmallIconSize handle.");
                        }
                        using (var ico16 = new System.Drawing.Icon(form.Icon, new System.Drawing.Size(16, 16)))
                        {
                            if (ico16.Handle == IntPtr.Zero || ico16.Width != 16 || ico16.Height != 16)
                                throw new Exception("Embedded multi-resolution KeyKey.ico did not resolve 16x16 frame cleanly: " + ico16.Size);
                        }
                        if (form.IsApplyEnabledForTest())
                            throw new Exception("Apply button should start disabled on clean load.");
                        for (int p = 0; p < 8; ++p)
                        {
                            if (!form.SelectPageByIndexForTest(p))
                                throw new Exception("Toolbar failed to switch to page index " + p);
                        }
                        if (!form.TestToolbarArrowNavigationForTest())
                            throw new Exception("Toolbar Left/Right arrow-key navigation failed (IsInputKey / WM_KEYDOWN).");
                        if (!form.TestSnippetDirtyStateForTest())
                            throw new Exception("Snippet Add/Reorder/Delete dirty-state tracking failed.");
                        if (!form.TestSandboxAndPreviewForTest())
                            throw new Exception("Live Typing Sandbox Multiline/AcceptsReturn or CandidatePreviewPanel render check failed.");
                        if (!form.TestInlineEnterSafetyForTest())
                            throw new Exception("Inline Enter-key safety failed.");
                        if (!form.TestKeyKeySoulAndHkFidelityUiForTest())
                            throw new Exception("KeyKey Soul & HK Fidelity UI checks failed (8-tab order, Mixed & Tables contextual binding, built-in symbols, Yale phrase editor).");
                        if (!form.TestRestoreDefaultsInMemoryForTest())
                            throw new Exception("Restore Defaults in-memory reset check failed.");
                        if (!form.TestAuthorCreditLinksForTest())
                            throw new Exception("About tab Keith Li author credit LinkLabel check failed.");
                        if (!form.SelectGenericModuleForTest("BlendedMixed") ||
                            !form.SelectGenericModuleForTest("Generic-Relaxhk-cin") ||
                            !form.SelectGenericModuleForTest("Generic-NewYale-cin") ||
                            !form.SelectGenericModuleForTest("Generic-cj5-hk-cin") ||
                            !form.SelectGenericModuleForTest("Generic-simplex5-hk-cin") ||
                            !form.SelectGenericModuleForTest("Generic-cj-cin") ||
                            !form.SelectGenericModuleForTest("Generic-simplex-cin") ||
                            !form.SelectGenericModuleForTest("Generic-stroke5-cin"))
                            throw new Exception("Mixed & Tables tab did not expose BlendedMixed, RelaxHK, NewYale, HK Gen 5, classic Gen 3, and 5-Stroke modules.");
                        form.SaveSettings();
                        if (form.IsApplyEnabledForTest())
                            throw new Exception("Apply button should reset to disabled after SaveSettings.");
                    }
                }

                string generalPlist = PlistStore.PathForModule(isolatedDir);
                if (!File.Exists(generalPlist))
                    throw new Exception("com.keykeywin.KeyKey.plist was not created.");
                if (!string.Equals(Path.GetFileName(generalPlist), "com.keykeywin.KeyKey.plist", StringComparison.Ordinal))
                    throw new Exception("Unexpected general plist filename: " + Path.GetFileName(generalPlist));

                var reloaded = PlistStore.Load(generalPlist);
                if (reloaded.GetString("PrimaryInputMethod") != PlistStore.DefaultPrimaryInputMethod)
                    throw new Exception("Unexpected PrimaryInputMethod after round-trip: " + reloaded.GetString("PrimaryInputMethod"));
                if (reloaded.GetString("OneKeyTriggerKey", "BAD") != "")
                    throw new Exception("OneKeyTriggerKey should default to empty string (disabled), got: " + reloaded.GetString("OneKeyTriggerKey", "BAD"));
                if (!reloaded.GetBool("IgnoreShiftAsAlphanumericModeToggleKey", false))
                    throw new Exception("IgnoreShiftAsAlphanumericModeToggleKey should default to true (disabled for 1st-time users).");
                if (reloaded.GetBool("CommitRawAsciiOnShiftToggle", true))
                    throw new Exception("CommitRawAsciiOnShiftToggle should default to false.");
                if (reloaded.GetBool("ToggleFullWidthWithShiftSpace", true))
                    throw new Exception("ToggleFullWidthWithShiftSpace should default to false (opt-in to prevent Shift+letter+Space rollover).");
                if (reloaded.GetString("ChineseConverterToggleKey", "BAD") != "")
                    throw new Exception("ChineseConverterToggleKey should default to empty string (disabled), got: " + reloaded.GetString("ChineseConverterToggleKey", "BAD"));
                if (reloaded.GetString("RepeatLastCommitTextKey", "BAD") != "")
                    throw new Exception("RepeatLastCommitTextKey should default to empty string (disabled), got: " + reloaded.GetString("RepeatLastCommitTextKey", "BAD"));
                if (reloaded.GetBool("ShouldUseNotifyWindow", true))
                    throw new Exception("ShouldUseNotifyWindow should default to false (quiet mode switches).");
                if (!reloaded.GetBool("ShouldShowFloatingBar", false))
                    throw new Exception("ShouldShowFloatingBar should default to true.");
                if (!reloaded.GetArray("ModulesSuppressedFromUI").Contains("Generic-NewYale-cin"))
                    throw new Exception("Fresh Preferences save should suppress Generic-NewYale-cin by default when PrimaryInputMethod != Generic-NewYale-cin.");
                var cantoDefaults = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "SmartCantonese"));
                if (cantoDefaults.GetString("RomanizationScheme", "") != "NewYale" ||
                    !cantoDefaults.GetBool("FuzzyLazySounds", false) ||
                    !cantoDefaults.GetBool("EnablePhonologicalAbbreviations", false) ||
                    !cantoDefaults.GetBool("EnableMixedPhonologicalAbbreviations", false) ||
                    cantoDefaults.Strings.ContainsKey("EnableInitialAbbreviations") ||
                    !cantoDefaults.GetBool("UseDynamicFrequency", false) ||
                    cantoDefaults.GetBool("AllowNumericToneInput", true) ||
                    cantoDefaults.GetBool("UseSpaceAsFirstCandidateSelectionKey", true) ||
                    cantoDefaults.GetString("CandidateSelectionKeys", "") != "1234567890")
                    throw new Exception("SmartCantonese defaults should have RomanizationScheme=NewYale, FuzzyLazySounds=true, EnablePhonologicalAbbreviations=true, EnableMixedPhonologicalAbbreviations=true, no retired EnableInitialAbbreviations key, UseDynamicFrequency=true, AllowNumericToneInput=false, UseSpaceAsFirstCandidateSelectionKey=false, and CandidateSelectionKeys=1234567890.");
                var blendedDefaults = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "BlendedMixed"));
                if (blendedDefaults.GetBool("UseSpaceAsFirstCandidateSelectionKey", true))
                    throw new Exception("BlendedMixed defaults should have UseSpaceAsFirstCandidateSelectionKey=false.");
                var pinyinDefaults = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "HanyuPinyin"));
                if (pinyinDefaults.GetBool("UseSpaceAsFirstCandidateSelectionKey", true))
                    throw new Exception("HanyuPinyin defaults should have UseSpaceAsFirstCandidateSelectionKey=false.");

                // 1b. Verify live UI language hot-swap on Apply, disabled ChineseConverterToggleKey, and auto-filled phrase reading.
                using (var langForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (!langForm.SelectPageByIndexForTest(4))
                        throw new Exception("Failed to select Phrases tab before language hot-swap.");
                    if (!langForm.TestAutoPhraseReadingAndAddForTest())
                        throw new Exception("Automatic human phrase reading pre-fill & live filter check failed.");
                    langForm.SetChineseConverterToggleKeyForTest("");
                    langForm.SetUiLanguageForTest("en");
                    langForm.SaveSettings();
                    string expectedEnTitle = "KeyKey Preferences (v" + UpdateChecker.GetCurrentVersion() + ")";
                    if (langForm.Text != expectedEnTitle)
                        throw new Exception("Live UI language Apply did not update window title to '" + expectedEnTitle + "': " + langForm.Text);
                    if (langForm.GetActivePageIndexForTest() != 4)
                        throw new Exception("Live UI language Apply did not preserve active tab index 4.");
                    if (langForm.IsApplyEnabledForTest())
                        throw new Exception("Apply button should remain disabled after live language rebuild.");
                }
                var afterLangSwap = PlistStore.Load(generalPlist);
                if (afterLangSwap.GetString("ChineseConverterToggleKey", "s") != "")
                    throw new Exception("Disabled ChineseConverterToggleKey=\"\" did not persist cleanly.");

                // 1b-2. Verify Issue #34 CommitRawAsciiOnShiftToggle UI coordination & persistence
                //       and Issue #41 non-destructive InitialInputMode lock/hint under Caps Lock toggle:
                //       enabling Caps Lock toggle locks _cmbInitialMode + shows hint while preserving
                //       InitialInputMode="English" in .plist; checking CommitRawAsciiOnShiftToggle
                //       auto-enables Shift toggle, disables Caps Lock toggle, and unlocks _cmbInitialMode.
                using (var shiftForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (shiftForm.IsShiftToggleCheckedForTest() || shiftForm.IsShiftCommitRawAsciiCheckedForTest())
                        throw new Exception("Shift toggle and CommitRawAsciiOnShiftToggle should initially be unchecked.");
                    if (!shiftForm.IsInitialModeComboEnabledForTest() || shiftForm.IsInitialModeCapsHintVisibleForTest())
                        throw new Exception("InitialInputMode combo should start enabled with Caps Lock hint hidden.");
                    shiftForm.SetInitialModeForTest("English");
                    shiftForm.SetCapsLockAlphaForTest(true);
                    if (shiftForm.IsInitialModeComboEnabledForTest() ||
                        !shiftForm.IsInitialModeCapsHintVisibleForTest() ||
                        shiftForm.GetInitialModeForTest() != "English")
                    {
                        throw new Exception("Enabling Caps Lock toggle must lock _cmbInitialMode, show hint, and preserve 'English'.");
                    }
                    shiftForm.SaveSettings();
                }
                var capsLockDoc = PlistStore.Load(generalPlist);
                if (!capsLockDoc.GetBool("EnablesCapsLockAsAlphanumericModeToggle", false) ||
                    capsLockDoc.GetString("InitialInputMode", "") != "English")
                {
                    throw new Exception("Saving with Caps Lock toggle active must preserve InitialInputMode='English' in .plist.");
                }
                using (var shiftForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (!shiftForm.IsCapsLockAlphaCheckedForTest() ||
                        shiftForm.IsInitialModeComboEnabledForTest() ||
                        !shiftForm.IsInitialModeCapsHintVisibleForTest() ||
                        shiftForm.GetInitialModeForTest() != "English")
                    {
                        throw new Exception("Reloading with Caps Lock toggle active did not restore locked _cmbInitialMode + hint + preserved 'English'.");
                    }
                    shiftForm.SetShiftCommitRawAsciiForTest(true);
                    if (!shiftForm.IsShiftToggleCheckedForTest() ||
                        !shiftForm.IsShiftCommitRawAsciiCheckedForTest() ||
                        shiftForm.IsCapsLockAlphaCheckedForTest() ||
                        !shiftForm.IsInitialModeComboEnabledForTest() ||
                        shiftForm.IsInitialModeCapsHintVisibleForTest() ||
                        shiftForm.GetInitialModeForTest() != "English")
                    {
                        throw new Exception("Checking CommitRawAsciiOnShiftToggle must auto-enable Shift toggle, disable Caps Lock toggle, unlock _cmbInitialMode, and preserve 'English'.");
                    }
                    shiftForm.SetInitialModeForTest("Chinese");
                    shiftForm.SaveSettings();
                }
                var shiftEnabledDoc = PlistStore.Load(generalPlist);
                if (shiftEnabledDoc.GetBool("IgnoreShiftAsAlphanumericModeToggleKey", true) ||
                    !shiftEnabledDoc.GetBool("CommitRawAsciiOnShiftToggle", false) ||
                    shiftEnabledDoc.GetBool("EnablesCapsLockAsAlphanumericModeToggle", true))
                {
                    throw new Exception("CommitRawAsciiOnShiftToggle=true coordination did not persist cleanly.");
                }
                using (var shiftReloadForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (!shiftReloadForm.IsShiftToggleCheckedForTest() || !shiftReloadForm.IsShiftCommitRawAsciiCheckedForTest())
                        throw new Exception("Reloading PreferencesForm did not restore Shift toggle + CommitRawAsciiOnShiftToggle checked state.");
                    shiftReloadForm.SetShiftToggleForTest(false);
                    if (shiftReloadForm.IsShiftCommitRawAsciiCheckedForTest())
                        throw new Exception("Unchecking Shift toggle must auto-uncheck CommitRawAsciiOnShiftToggle.");
                    shiftReloadForm.SaveSettings();
                }
                var shiftDisabledDoc = PlistStore.Load(generalPlist);
                if (!shiftDisabledDoc.GetBool("IgnoreShiftAsAlphanumericModeToggleKey", false) ||
                    shiftDisabledDoc.GetBool("CommitRawAsciiOnShiftToggle", true))
                {
                    throw new Exception("Disabling Shift toggle did not persist CommitRawAsciiOnShiftToggle=false.");
                }

                // 1b-3. Verify v1.1.2 ToggleFullWidthWithShiftSpace opt-in checkbox default=false and round-trip.
                using (var fwForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (fwForm.IsShiftSpaceFullWidthCheckedForTest())
                        throw new Exception("Shift+Space full-width toggle checkbox should default to unchecked.");
                    fwForm.SetShiftSpaceFullWidthForTest(true);
                    fwForm.SaveSettings();
                }
                if (!PlistStore.Load(generalPlist).GetBool("ToggleFullWidthWithShiftSpace", false))
                    throw new Exception("ToggleFullWidthWithShiftSpace=true did not persist cleanly.");
                using (var fwReload = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (!fwReload.IsShiftSpaceFullWidthCheckedForTest())
                        throw new Exception("Reloading PreferencesForm did not restore ToggleFullWidthWithShiftSpace=true.");
                    fwReload.SetShiftSpaceFullWidthForTest(false);
                    fwReload.SaveSettings();
                }
                if (PlistStore.Load(generalPlist).GetBool("ToggleFullWidthWithShiftSpace", true))
                    throw new Exception("ToggleFullWidthWithShiftSpace=false did not persist cleanly.");

                // 1b-4. Verify v1.1.4 AssociatedPhraseSpacePages (single-home Tab 0 gating & persistence)
                //       and ShowCantonesePronunciation (default=false + persistence round-trip).
                string cantoPlistPath = PlistStore.PathForModule(isolatedDir, "SmartCantonese");
                using (var v114Form = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (v114Form.IsAssociatedPhraseSpacePagesCheckedForTest() ||
                        v114Form.IsCantoShowPronunciationCheckedForTest())
                    {
                        throw new Exception("v1.1.4 opt-in checkboxes must default to unchecked.");
                    }
                    // Disable Associated Phrases -> Space-paging checkbox disables non-destructively.
                    v114Form.SetAssociatedPhraseEnabledForTest(false);
                    if (v114Form.IsAssociatedPhraseSpacePagesEnabledForTest())
                    {
                        throw new Exception("Disabling Associated Phrases must disable Space-paging checkbox.");
                    }
                    v114Form.SetAssociatedPhraseEnabledForTest(true);
                    if (!v114Form.IsAssociatedPhraseSpacePagesEnabledForTest())
                    {
                        throw new Exception("Enabling Associated Phrases must re-enable Space-paging checkbox.");
                    }
                    v114Form.SetAssociatedPhraseSpacePagesForTest(true);
                    v114Form.SetCantoShowPronunciationForTest(true);
                    v114Form.SaveSettings();
                }
                if (!PlistStore.Load(generalPlist).GetBool("AssociatedPhraseSpacePages", false))
                    throw new Exception("AssociatedPhraseSpacePages=true did not persist cleanly.");
                if (!PlistStore.Load(cantoPlistPath).GetBool("ShowCantonesePronunciation", false))
                    throw new Exception("ShowCantonesePronunciation=true did not persist cleanly.");
                using (var v114Reload = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (!v114Reload.IsAssociatedPhraseSpacePagesCheckedForTest() ||
                        !v114Reload.IsCantoShowPronunciationCheckedForTest())
                    {
                        throw new Exception("Reloading PreferencesForm did not restore v1.1.4 opt-in checkboxes.");
                    }
                    v114Reload.SetAssociatedPhraseSpacePagesForTest(false);
                    v114Reload.SetCantoShowPronunciationForTest(false);
                    v114Reload.SaveSettings();
                }
                if (PlistStore.Load(generalPlist).GetBool("AssociatedPhraseSpacePages", true))
                    throw new Exception("AssociatedPhraseSpacePages=false did not persist cleanly.");
                if (PlistStore.Load(cantoPlistPath).GetBool("ShowCantonesePronunciation", true))
                    throw new Exception("ShowCantonesePronunciation=false did not persist cleanly.");

                // 1c. Verify zero clipped/hidden controls across all 8 tabs + dialogs across all 3 locales,
                //     live host DPI, 1.0x (incl. live 1.0x->1.5x->1.0x rescale), fractional 1.5x, and max 2.0x.
                var layoutMatrix = new[]
                {
                    new KeyValuePair<string, float?>("zh-HK", null),
                    new KeyValuePair<string, float?>("zh-HK", 1.0f),
                    new KeyValuePair<string, float?>("zh-HK", 1.5f),
                    new KeyValuePair<string, float?>("zh-HK", 2.0f),
                    new KeyValuePair<string, float?>("en", 1.0f),
                    new KeyValuePair<string, float?>("en", 1.5f),
                    new KeyValuePair<string, float?>("en", 2.0f),
                    new KeyValuePair<string, float?>("zh-CN", 1.0f),
                    new KeyValuePair<string, float?>("zh-CN", 2.0f)
                };
                for (int si = 0; si < layoutMatrix.Length; ++si)
                {
                    using (var dpiForm = new PreferencesForm(isolatedDir, systemDb, false, layoutMatrix[si].Key, false, layoutMatrix[si].Value))
                    {
                        dpiForm.VerifyAllTabsAndDialogsLayoutForTest();
                    }
                }

                string cjPlist = PlistStore.PathForModule(isolatedDir, "Generic-cj-cin");
                var cjDoc = PlistStore.Load(cjPlist);
                if (!cjDoc.Strings.ContainsKey("ComposeWhileTyping") ||
                    !cjDoc.Strings.ContainsKey("UseDynamicFrequency") ||
                    !cjDoc.Strings.ContainsKey("ShouldCommitAtMaximumRadicalLength") ||
                    !cjDoc.Strings.ContainsKey("MatchOneChar") ||
                    !cjDoc.Strings.ContainsKey("MatchZeroOrMoreChar") ||
                    cjDoc.Strings.ContainsKey("AutoCompose") ||
                    cjDoc.Strings.ContainsKey("MatchZeroOrMoreWildcardCharacter") ||
                    cjDoc.Strings.ContainsKey("UseNumpadStrokeKeys"))
                {
                    throw new Exception("Generic-cj-cin plist did not write canonical OVIMGeneric keys.");
                }
                // 1c-2. Verify all 4 built-in CJ/Quick plists default UseCharactersSupportedByEncoding to "BIG5-HKSCS",
                //       non-CJ/Quick built-ins stay unfiltered "", and an explicit "" (All Unicode) override round-trips across reload.
                foreach (string cjOrQuickId in new[] { "Generic-cj-cin", "Generic-simplex-cin", "Generic-cj5-hk-cin", "Generic-simplex5-hk-cin" })
                {
                    var mdoc = PlistStore.Load(PlistStore.PathForModule(isolatedDir, cjOrQuickId));
                    if (mdoc.GetString("UseCharactersSupportedByEncoding", "MISSING") != "BIG5-HKSCS")
                    {
                        throw new Exception(cjOrQuickId + " must default UseCharactersSupportedByEncoding to BIG5-HKSCS, got: " + mdoc.GetString("UseCharactersSupportedByEncoding", "MISSING"));
                    }
                }
                foreach (string nonCjId in new[] { "Generic-Relaxhk-cin", "Generic-NewYale-cin", "Generic-stroke5-cin" })
                {
                    var ndoc = PlistStore.Load(PlistStore.PathForModule(isolatedDir, nonCjId));
                    if (ndoc.GetString("UseCharactersSupportedByEncoding", string.Empty) != string.Empty)
                    {
                        throw new Exception(nonCjId + " must keep UseCharactersSupportedByEncoding empty (All Unicode).");
                    }
                }
                using (var allUniForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    allUniForm.SelectPageByIndexForTest(2);
                    allUniForm.SelectGenericModuleForTest("Generic-cj-cin");
                    allUniForm.SetSelectedGenericCharSetForTest(string.Empty);
                    allUniForm.SaveSettings();
                }
                var cjAllUniDoc = PlistStore.Load(cjPlist);
                if (!cjAllUniDoc.Strings.ContainsKey("UseCharactersSupportedByEncoding") ||
                    cjAllUniDoc.GetString("UseCharactersSupportedByEncoding", "BAD") != string.Empty)
                {
                    throw new Exception("Explicit All Unicode ('') choice on Generic-cj-cin did not persist as empty string.");
                }
                using (var reloadAllUniForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    reloadAllUniForm.SelectPageByIndexForTest(2);
                    reloadAllUniForm.SelectGenericModuleForTest("Generic-cj-cin");
                    if (reloadAllUniForm.GetSelectedGenericCharSetForTest() != string.Empty)
                    {
                        throw new Exception("Reloading Generic-cj-cin clobbered explicit All Unicode ('') back to: " + reloadAllUniForm.GetSelectedGenericCharSetForTest());
                    }
                    reloadAllUniForm.SetSelectedGenericCharSetForTest("BIG5-HKSCS");
                    reloadAllUniForm.SaveSettings();
                }

                // 1d. Verify Generic-stroke5-cin defaults UseNumpadStrokeKeys=false and persists opt-in toggle cleanly.
                string st5Plist = PlistStore.PathForModule(isolatedDir, "Generic-stroke5-cin");
                var st5Doc = PlistStore.Load(st5Plist);
                if (st5Doc.GetBool("UseNumpadStrokeKeys", true))
                {
                    throw new Exception("Generic-stroke5-cin UseNumpadStrokeKeys should default to false.");
                }
                using (var st5Form = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    if (!st5Form.SelectPageByIndexForTest(2) ||
                        !st5Form.SelectGenericModuleForTest("Generic-stroke5-cin") ||
                        !st5Form.IsStroke5NumpadGroupVisibleForTest())
                    {
                        throw new Exception("Stroke5 G6 Numpad settings group did not appear on Mixed & Tables tab.");
                    }
                    st5Form.SetStroke5NumpadModeForTest(true);
                    st5Form.SaveSettings();
                }
                if (!PlistStore.Load(st5Plist).GetBool("UseNumpadStrokeKeys", false))
                {
                    throw new Exception("Generic-stroke5-cin UseNumpadStrokeKeys=true did not persist cleanly.");
                }
                using (var st5ResetForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                {
                    st5ResetForm.SelectPageByIndexForTest(2);
                    st5ResetForm.SelectGenericModuleForTest("Generic-stroke5-cin");
                    st5ResetForm.SetStroke5NumpadModeForTest(false);
                    st5ResetForm.SaveSettings();
                }
                if (PlistStore.Load(st5Plist).GetBool("UseNumpadStrokeKeys", true))
                {
                    throw new Exception("Generic-stroke5-cin UseNumpadStrokeKeys=false reset did not persist cleanly.");
                }

                // 1e. Verify AssociatedPhraseMode persistence ("Cantonese" default -> "Written" -> reset)
                //     and CustomAssociatedPhrases.txt parsing across UTF-8, UTF-16LE/BE, CP950, Plane-2 surrogate pairs,
                //     malformed rejection, atomic save, reload, and clear/reset.
                {
                    string parseErr;
                    string normOut;
                    int hCnt, tCnt;
                    if (PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes(""), out normOut, out hCnt, out tCnt, out parseErr))
                        throw new Exception("TryParseCustomAssociatedPhrasesBytes accepted empty file.");
                    if (PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes("我=\n"), out normOut, out hCnt, out tCnt, out parseErr))
                        throw new Exception("TryParseCustomAssociatedPhrasesBytes accepted empty-tail delimiter line.");
                    if (PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes("我\n"), out normOut, out hCnt, out tCnt, out parseErr))
                        throw new Exception("TryParseCustomAssociatedPhrasesBytes accepted lone single-character line.");
                    if (PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes("\u6211\u5011,\u5927\u5BB6\n"), out normOut, out hCnt, out tCnt, out parseErr))
                        throw new Exception("TryParseCustomAssociatedPhrasesBytes accepted embedded comma in single-phrase line.");

                    // Standard CSV (`head,t1,t2`), long >16-char CSV row, Chinese comma `，`, enumeration comma `、`, and round-trip idempotency
                    string csvSample = "\u6211,\u5011,\u570B,\u5BB6\n\u6211,\u5011,\u7684,\u89BA\u5F97,\u570B,\u60F3,\u662F,\u81EA\u5DF1,\u5728,\u4E0D\n\u4F60\uFF0C\u597D\uFF0C\u5011\n\u4ED6\u3001\u5011\u3001\u4EBA\n";
                    if (!PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes(csvSample), out normOut, out hCnt, out tCnt, out parseErr) ||
                        hCnt != 3 || tCnt != 14 ||
                        !normOut.Contains("\u6211\t\u5011,\u570B,\u5BB6,\u7684,\u89BA\u5F97,\u60F3,\u662F,\u81EA\u5DF1,\u5728,\u4E0D\n") ||
                        !normOut.Contains("\u4F60\t\u597D,\u5011\n") ||
                        !normOut.Contains("\u4ED6\t\u5011,\u4EBA\n"))
                    {
                        throw new Exception("CSV/Chinese-comma custom associated-phrase parse failed: " + parseErr);
                    }
                    string roundTripOut;
                    int rtHeads, rtTails;
                    if (!PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes(normOut), out roundTripOut, out rtHeads, out rtTails, out parseErr) ||
                        roundTripOut != normOut || rtHeads != hCnt || rtTails != tCnt)
                    {
                        throw new Exception("Normalized custom associated-phrase output did not round-trip idempotently: " + parseErr);
                    }

                    // Mixed UTF-8 (with BOM + comments + Format A + Format B + Plane-2 HKSCS surrogate pair 𨋢)
                    string utf8Sample = "\uFEFF# comment\n; comment\n// comment\n\u6211\t\u570B,\u5BB6\n\u6211\u5011\n\u642D\U000282E2\n\U000282E2\t\u9580\n";
                    if (!PlistStore.TryParseCustomAssociatedPhrasesBytes(Encoding.UTF8.GetBytes(utf8Sample), out normOut, out hCnt, out tCnt, out parseErr) ||
                        hCnt != 3 || tCnt != 5 || !normOut.Contains("\u6211\t\u570B,\u5BB6,\u5011") || !normOut.Contains("\U000282E2\t\u9580"))
                    {
                        throw new Exception("UTF-8/Plane-2 custom associated-phrase parse failed: " + parseErr);
                    }

                    // UTF-16LE with BOM
                    byte[] u16le = new UnicodeEncoding(false, true).GetPreamble();
                    byte[] u16leBody = new UnicodeEncoding(false, false).GetBytes("\u6211=\u5BB6,\u570B\n");
                    byte[] u16leFull = new byte[u16le.Length + u16leBody.Length];
                    Buffer.BlockCopy(u16le, 0, u16leFull, 0, u16le.Length);
                    Buffer.BlockCopy(u16leBody, 0, u16leFull, u16le.Length, u16leBody.Length);
                    if (!PlistStore.TryParseCustomAssociatedPhrasesBytes(u16leFull, out normOut, out hCnt, out tCnt, out parseErr) ||
                        hCnt != 1 || tCnt != 2 || !normOut.StartsWith("\u6211\t\u5BB6,\u570B"))
                    {
                        throw new Exception("UTF-16LE custom associated-phrase parse failed: " + parseErr);
                    }

                    // UTF-16BE with BOM
                    byte[] u16be = new UnicodeEncoding(true, true).GetPreamble();
                    byte[] u16beBody = new UnicodeEncoding(true, false).GetBytes("\u6211\u570B\n\u6211\u5BB6\n");
                    byte[] u16beFull = new byte[u16be.Length + u16beBody.Length];
                    Buffer.BlockCopy(u16be, 0, u16beFull, 0, u16be.Length);
                    Buffer.BlockCopy(u16beBody, 0, u16beFull, u16be.Length, u16beBody.Length);
                    if (!PlistStore.TryParseCustomAssociatedPhrasesBytes(u16beFull, out normOut, out hCnt, out tCnt, out parseErr) ||
                        hCnt != 1 || tCnt != 2 || !normOut.StartsWith("\u6211\t\u570B,\u5BB6"))
                    {
                        throw new Exception("UTF-16BE custom associated-phrase parse failed: " + parseErr);
                    }

                    // Big5/CP950 (`我` = 0xA7 0xDA, `家` = 0xAE 0x61, `國` = 0xB0 0xEA)
                    byte[] cp950Sample = new byte[] { 0xA7, 0xDA, (byte)'\t', 0xAE, 0x61, (byte)',', 0xB0, 0xEA, (byte)'\n' };
                    string cp950Path = Path.Combine(isolatedDir, "custom_assoc_cp950.txt");
                    File.WriteAllBytes(cp950Path, cp950Sample);

                    using (var assocForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                    {
                        if (assocForm.GetAssociatedPhraseModeForTest() != "Cantonese" ||
                            assocForm.GetCustomAssociatedPhraseHeadCountForTest() != 0)
                        {
                            throw new Exception("AssociatedPhraseMode should default to Cantonese with 0 custom heads.");
                        }
                        assocForm.SetAssociatedPhraseEnabledForTest(true);
                        assocForm.SetAssociatedPhraseModeForTest("Written");
                        if (!assocForm.TryStageCustomAssociatedPhrasesFileForTest(cp950Path, out parseErr) ||
                            assocForm.GetCustomAssociatedPhraseHeadCountForTest() != 1)
                        {
                            throw new Exception("Failed to stage CP950 custom associated-phrase file: " + parseErr);
                        }
                        assocForm.SaveSettings();
                    }

                    var savedGenAssoc = PlistStore.Load(PlistStore.PathForModule(isolatedDir));
                    string customOnDisk = PlistStore.PathForCustomAssociatedPhrases(isolatedDir);
                    if (savedGenAssoc.GetString("AssociatedPhraseMode", "") != "Written" ||
                        !File.Exists(customOnDisk) ||
                        !File.ReadAllText(customOnDisk, new UTF8Encoding(false)).Contains("\u6211\t\u5BB6,\u570B"))
                    {
                        throw new Exception("AssociatedPhraseMode=Written or CustomAssociatedPhrases.txt did not persist cleanly.");
                    }

                    using (var assocReload = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                    {
                        if (assocReload.GetAssociatedPhraseModeForTest() != "Written" ||
                            assocReload.GetCustomAssociatedPhraseHeadCountForTest() != 1)
                        {
                            throw new Exception("Reloaded PreferencesForm did not restore AssociatedPhraseMode=Written and custom assoc count.");
                        }
                        assocReload.ClearCustomAssociatedPhrasesForTest();
                        assocReload.SetAssociatedPhraseModeForTest("Cantonese");
                        assocReload.SaveSettings();
                    }

                    if (PlistStore.Load(PlistStore.PathForModule(isolatedDir)).GetString("AssociatedPhraseMode", "") != "Cantonese" ||
                        File.Exists(customOnDisk))
                    {
                        throw new Exception("Clearing CustomAssociatedPhrases.txt or resetting AssociatedPhraseMode did not persist.");
                    }

                    // Corrupt hand-edited CustomAssociatedPhrases.txt on disk must keep Reset enabled and delete cleanly.
                    File.WriteAllText(customOnDisk, "\u6211=\n", new UTF8Encoding(false));
                    using (var corruptForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false))
                    {
                        corruptForm.SetAssociatedPhraseEnabledForTest(true);
                        if (!corruptForm.IsClearCustomAssociatedPhrasesEnabledForTest())
                        {
                            throw new Exception("Reset buttons should stay enabled when an unreadable CustomAssociatedPhrases.txt exists on disk.");
                        }
                        corruptForm.ClearCustomAssociatedPhrasesForTest();
                        corruptForm.SaveSettings();
                    }
                    if (File.Exists(customOnDisk))
                    {
                        throw new Exception("Clearing a corrupt hand-edited CustomAssociatedPhrases.txt on disk did not remove the file.");
                    }

                    // < 4 MiB UTF-16LE CJK input that expands past 4 MiB normalized UTF-8 must be rejected cleanly.
                    {
                        var bigSb = new StringBuilder(5500 * 276);
                        string tailPrefix = new string('\u6587', 15);
                        for (int h = 0; h < 5500; ++h)
                        {
                            bigSb.Append((char)(0x4E00 + h));
                            bigSb.Append('\t');
                            for (int t = 0; t < 16; ++t)
                            {
                                if (t > 0) bigSb.Append(',');
                                bigSb.Append(tailPrefix);
                                bigSb.Append((char)(0x4E00 + t));
                            }
                            bigSb.Append('\n');
                        }
                        byte[] u16Preamble = new UnicodeEncoding(false, true).GetPreamble();
                        byte[] u16Body = new UnicodeEncoding(false, false).GetBytes(bigSb.ToString());
                        byte[] u16Oversized = new byte[u16Preamble.Length + u16Body.Length];
                        Buffer.BlockCopy(u16Preamble, 0, u16Oversized, 0, u16Preamble.Length);
                        Buffer.BlockCopy(u16Body, 0, u16Oversized, u16Preamble.Length, u16Body.Length);
                        if (u16Oversized.Length >= PlistStore.CustomAssociatedPhrasesMaxBytes)
                            throw new Exception("Test fixture unexpectedly exceeded 4 MiB raw input size: " + u16Oversized.Length);
                        if (PlistStore.TryParseCustomAssociatedPhrasesBytes(u16Oversized, out normOut, out hCnt, out tCnt, out parseErr))
                            throw new Exception("TryParseCustomAssociatedPhrasesBytes accepted UTF-16LE input whose normalized UTF-8 exceeds 4 MiB.");
                    }

                    // Empty-save deletion succeeds when absent, propagates persistent lock failure, and deletes once unlocked.
                    PlistStore.SaveCustomAssociatedPhrasesAtomic(isolatedDir, string.Empty);
                    PlistStore.SaveCustomAssociatedPhrasesAtomic(isolatedDir, "\u6211\t\u5011\n");
                    bool threwLockedDelete = false;
                    using (var lockStream = new FileStream(customOnDisk, FileMode.Open, FileAccess.Read, FileShare.None))
                    {
                        try
                        {
                            PlistStore.SaveCustomAssociatedPhrasesAtomic(isolatedDir, string.Empty);
                        }
                        catch (IOException)
                        {
                            threwLockedDelete = true;
                        }
                        catch (UnauthorizedAccessException)
                        {
                            threwLockedDelete = true;
                        }
                    }
                    if (!threwLockedDelete || !File.Exists(customOnDisk))
                    {
                        throw new Exception("SaveCustomAssociatedPhrasesAtomic swallowed locked deletion error or unexpectedly deleted locked file.");
                    }
                    PlistStore.SaveCustomAssociatedPhrasesAtomic(isolatedDir, string.Empty);
                    if (File.Exists(customOnDisk))
                    {
                        throw new Exception("SaveCustomAssociatedPhrasesAtomic did not delete unlocked CustomAssociatedPhrases.txt.");
                    }
                    try { File.Delete(cp950Path); } catch { }
                }

                // 2. Verify invalid .cin without %chardef is rejected cleanly.
                string invalidCin = Path.Combine(isolatedDir, "empty_bad.cin");
                File.WriteAllText(invalidCin, "%gen_inp\n%ename EmptyBad\n", new UTF8Encoding(false));
                if (PreferencesForm.InstallCinFile(isolatedDir, invalidCin))
                    throw new Exception("InstallCinFile unexpectedly accepted .cin with zero %chardef entries.");

                // 3. Verify valid UTF-8 and CP950 Big5 .cin import (including multi-word values with spaces).
                string hkCinSrc = Path.Combine(isolatedDir, "HK.cin");
                File.WriteAllText(
                    hkCinSrc,
                    "%gen_inp\n%ename HK\n%cname HK\n%selkey 123456789\n%keyname begin\nh h\nk k\n%keyname end\n%chardef begin\nhk 香港\nhk Hong Kong\nhk 許可\n%chardef end\n",
                    new UTF8Encoding(false));
                if (!PreferencesForm.InstallCinFile(isolatedDir, hkCinSrc))
                    throw new Exception("InstallCinFile returned false for HK.cin.");
                string installedHk = Path.Combine(isolatedDir, "DataTables", "Generic", "HK.cin");
                if (!File.Exists(installedHk))
                    throw new Exception("InstallCinFile did not install HK.cin into DataTables\\Generic\\.");
                var seededHkPlist = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "Generic-HK-cin"));
                if (!seededHkPlist.GetBool("UseDynamicFrequency", false) ||
                    seededHkPlist.GetBool("ComposeWhileTyping", true) ||
                    seededHkPlist.GetInt("MaximumRadicalLength", 0) != 20)
                    throw new Exception("Newly imported custom .cin did not default UseDynamicFrequency=true, ComposeWhileTyping=false, MaximumRadicalLength=20.");

                // Verify %auto_compose true & %max_keystroke 7 header directives are honored
                string headerCinSrc = Path.Combine(isolatedDir, "HeaderOverride.cin");
                File.WriteAllText(
                    headerCinSrc,
                    "%gen_inp\n%ename HeaderOverride\n%auto_compose true\n%max_keystroke 7\n%keyname begin\na a\n%keyname end\n%chardef begin\na 測\n%chardef end\n",
                    new UTF8Encoding(false));
                if (!PreferencesForm.InstallCinFile(isolatedDir, headerCinSrc))
                    throw new Exception("InstallCinFile failed for HeaderOverride.cin.");
                var headerOverridePlist = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "Generic-HeaderOverride-cin"));
                if (!headerOverridePlist.GetBool("ComposeWhileTyping", false) ||
                    headerOverridePlist.GetInt("MaximumRadicalLength", 0) != 7)
                    throw new Exception("HeaderOverride.cin did not honor %auto_compose true and %max_keystroke 7.");
                CinHelper.RemoveInstalledCin(isolatedDir, "Generic-HeaderOverride-cin");

                // Verify custom Cangjie .cin (name-detected & radical-detected) seeds OVIMGeneric *cj*cin defaults
                string namedCjSrc = Path.Combine(isolatedDir, "personal_cangjie.cin");
                File.WriteAllText(
                    namedCjSrc,
                    "%gen_inp\n%ename PersonalCangjie\n%cname 個人倉頡\n%keyname begin\na 日\nb 月\n%keyname end\n%chardef begin\nab 甲\nab 乙\n%chardef end\n",
                    new UTF8Encoding(false));
                if (!PreferencesForm.InstallCinFile(isolatedDir, namedCjSrc))
                    throw new Exception("InstallCinFile failed for personal_cangjie.cin.");
                var namedCjPlist = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "Generic-personal_cangjie-cin"));
                if (namedCjPlist.GetBool("ComposeWhileTyping", true) ||
                    namedCjPlist.GetInt("MaximumRadicalLength", 0) != 5 ||
                    !namedCjPlist.GetBool("SendFirstCandidateWithSpaceWithOnePageList", false))
                    throw new Exception("personal_cangjie.cin did not seed ComposeWhileTyping=false, MaximumRadicalLength=5, SendFirstCandidateWithSpaceWithOnePageList=true.");
                CinHelper.RemoveInstalledCin(isolatedDir, "Generic-personal_cangjie-cin");

                string radCjSrc = Path.Combine(isolatedDir, "my_personal_rad.cin");
                File.WriteAllText(
                    radCjSrc,
                    "%gen_inp\n%ename MyRad\n%cname 個人碼表\n%keyname begin\na 日\nb 月\nc 金\nd 木\ne 水\nf 火\ng 土\nh 竹\ni 戈\nj 十\nk 大\nl 中\nm 一\nn 弓\no 人\np 心\nq 手\nr 口\ns 尸\nt 廿\nu 山\nv 女\nw 田\ny 卜\n%keyname end\n%chardef begin\nabc 甲\nabc 乙\n%chardef end\n",
                    new UTF8Encoding(false));
                if (!PreferencesForm.InstallCinFile(isolatedDir, radCjSrc))
                    throw new Exception("InstallCinFile failed for my_personal_rad.cin.");
                var radCjPlist = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "Generic-my_personal_rad-cin"));
                if (radCjPlist.GetBool("ComposeWhileTyping", true) ||
                    radCjPlist.GetInt("MaximumRadicalLength", 0) != 5 ||
                    !radCjPlist.GetBool("SendFirstCandidateWithSpaceWithOnePageList", false) ||
                    radCjPlist.GetString("UseCharactersSupportedByEncoding", "BAD") != string.Empty)
                    throw new Exception("my_personal_rad.cin did not detect Cangjie radicals and seed *cj*cin defaults with unfiltered All Unicode encoding.");
                CinHelper.RemoveInstalledCin(isolatedDir, "Generic-my_personal_rad-cin");

                // CP950 Big5 .cin test (`香港` = 0xAD 0xBB 0xB4 0xE4)
                string big5CinSrc = Path.Combine(isolatedDir, "legacy_big5.cin");
                var big5Bytes = new List<byte>();
                big5Bytes.AddRange(Encoding.ASCII.GetBytes("%gen_inp\n%ename LegacyBig5\n%keyname begin\na a\n%keyname end\n%chardef begin\na "));
                big5Bytes.AddRange(new byte[] { 0xAD, 0xBB, 0xB4, 0xE4 });
                big5Bytes.AddRange(Encoding.ASCII.GetBytes("\n%chardef end\n"));
                File.WriteAllBytes(big5CinSrc, big5Bytes.ToArray());
                if (!PreferencesForm.InstallCinFile(isolatedDir, big5CinSrc))
                    throw new Exception("InstallCinFile failed on valid CP950 Big5 .cin.");
                string normalizedBig5 = File.ReadAllText(Path.Combine(isolatedDir, "DataTables", "Generic", "legacy_big5.cin"), new UTF8Encoding(false));
                if (!normalizedBig5.Contains("\u9999\u6E2F"))
                    throw new Exception("CP950 Big5 .cin was not decoded to UTF-8 香港.");

                // 4. Verify Screenshot 1 (Module Management) & Screenshot 2 (Generic tab settings) end-to-end,
                //    including preserving unsaved Module Management edits when importing another .cin in the same session!
                string extraCinSrc = Path.Combine(isolatedDir, "ExtraTmp.cin");
                File.WriteAllText(
                    extraCinSrc,
                    "%gen_inp\n%ename ExtraTmp\n%keyname begin\nz z\n%keyname end\n%chardef begin\nz 測試\n%chardef end\n",
                    new UTF8Encoding(false));

                using (var customForm = new PreferencesForm(isolatedDir, systemDb, false, "en", true))
                {
                    if (customForm.IsModuleEnabledForTest("Generic-NewYale-cin"))
                        throw new Exception("Generic-NewYale-cin should start unchecked by default.");

                    if (!customForm.SetModuleEnabledForTest("SmartCantonese", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-Relaxhk-cin", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-NewYale-cin", false) ||
                        !customForm.SetModuleEnabledForTest("SmartMandarin", false) ||
                        !customForm.SetModuleEnabledForTest("TraditionalMandarin", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-cj5-hk-cin", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-simplex5-hk-cin", false) ||
                        !customForm.SetModuleEnabledForTest("BlendedMixed", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-cj-cin", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-simplex-cin", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-stroke5-cin", false) ||
                        !customForm.SetModuleEnabledForTest("HanyuPinyin", false) ||
                        !customForm.SetModuleEnabledForTest("Generic-legacy_big5-cin", false))
                    {
                        throw new Exception("Failed to uncheck built-in/other modules in Module Management.");
                    }
                    // Attempting to uncheck the very last module (HK) must be blocked!
                    if (customForm.SetModuleEnabledForTest("Generic-HK-cin", false))
                    {
                        throw new Exception("Module Management allowed unchecking the final remaining module.");
                    }

                    // Importing a new .cin before clicking Apply/OK must preserve the unsaved unchecked built-ins!
                    if (!customForm.InstallCinAndRefreshForTest(extraCinSrc))
                    {
                        throw new Exception("InstallCinAndRefreshForTest failed for ExtraTmp.cin.");
                    }
                    if (customForm.IsModuleEnabledForTest("SmartCantonese") ||
                        customForm.IsModuleEnabledForTest("Generic-Relaxhk-cin") ||
                        customForm.IsModuleEnabledForTest("Generic-NewYale-cin") ||
                        customForm.IsModuleEnabledForTest("SmartMandarin") ||
                        customForm.IsModuleEnabledForTest("TraditionalMandarin") ||
                        customForm.IsModuleEnabledForTest("Generic-cj5-hk-cin") ||
                        customForm.IsModuleEnabledForTest("Generic-simplex5-hk-cin") ||
                        customForm.IsModuleEnabledForTest("BlendedMixed") ||
                        customForm.IsModuleEnabledForTest("Generic-cj-cin") ||
                        customForm.IsModuleEnabledForTest("Generic-simplex-cin") ||
                        customForm.IsModuleEnabledForTest("Generic-stroke5-cin") ||
                        customForm.IsModuleEnabledForTest("HanyuPinyin") ||
                        customForm.IsModuleEnabledForTest("Generic-legacy_big5-cin") ||
                        !customForm.IsModuleEnabledForTest("Generic-HK-cin") ||
                        !customForm.IsModuleEnabledForTest("Generic-ExtraTmp-cin"))
                    {
                        throw new Exception("RefreshAfterCinInventoryChanged discarded unsaved Module Management edits.");
                    }
                    if (!customForm.SetModuleEnabledForTest("Generic-ExtraTmp-cin", false))
                    {
                        throw new Exception("Failed to uncheck ExtraTmp after live import refresh.");
                    }

                    customForm.SetCtrlBackslashToggleForTest(false);
                    customForm.SetShiftUppercaseForTest(true);
                    customForm.SetOneKeyTriggerForTest("~");
                    customForm.SetRepeatCommitKeyForTest("r");
                    customForm.SetChineseConverterToggleKeyForTest("k");
                    customForm.SetPlayErrorSoundForTest(false);
                    customForm.SetShowFloatingBarForTest(false);
                    if (!customForm.IsApplyEnabledForTest())
                        throw new Exception("Apply button did not enable after modifying settings.");
                    customForm.SetCantoneseOptionsForTest("Yale", false, false, false);
                    customForm.SetCantoneseAdvancedForTest(true, true);
                    // Verify per-IME Space Key independence across Cantonese, Mixed Input, and Hanyu Pinyin:
                    customForm.SetPerImSpaceModesForTest(false, true, true);
                    if (!customForm.MatchesPerImSpaceModesForTest(false, true, true))
                        throw new Exception("Per-IME Space Key combos unexpectedly cross-synced across tabs.");
                    customForm.SetPerImSpaceModesForTest(true, true, false);
                    if (!customForm.MatchesPerImSpaceModesForTest(true, true, false))
                        throw new Exception("Per-IME Space Key combos failed to hold independent (true, true, false) state.");
                    customForm.SetHanyuPinyinOptionsForTest("234567890", "Punctuations-cj-halfwidth-cin", true, false, false, false);
                    if (customForm.IsEnableEnglishTranslationCheckedForTest())
                        throw new Exception("EnableEnglishTranslation should default to false in General tab.");
                    customForm.SetEnableEnglishTranslationForTest(true);
                    if (!customForm.IsEnableEnglishTranslationCheckedForTest())
                        throw new Exception("EnableEnglishTranslation toggle did not update General tab checkbox.");
                    customForm.SetBlendedMixedCangjieGenerationForTest("5");
                    string customEnSrc = Path.Combine(isolatedDir, "custom_en_import.txt");
                    File.WriteAllText(customEnSrc, "# comment\nbut\t點都好,但係\nmeeting=開會,會議\n", new UTF8Encoding(false));
                    string enErr;
                    if (!customForm.TryStageCustomEnglishTranslationFileForTest(customEnSrc, out enErr) ||
                        customForm.GetCustomEnglishTranslationWordCountForTest() != 2)
                        throw new Exception("TryStageCustomEnglishTranslationFileForTest failed: " + enErr);
                    customForm.SetReverseLookupForTest("ReverseLookup-Cantonese-Yale");
                    customForm.AddUserCannedSnippetForTest("\u81EA\u8A02\u7F50\u982D", false, "user@example.com");

                    if (!customForm.SelectGenericModuleForTest("Generic-HK-cin"))
                        throw new Exception("Generic tab did not list Generic-HK-cin.");
                    customForm.SetSelectedGenericOptionsForTest(20, false, true, false, true, false, "", "");
                    if (!customForm.TestCoreKeyKeyParityUiForTest())
                        throw new Exception("CoreKeyKeyParity UI checks failed (Shift/CapsLock exclusion, Cangjie punctuation/Big5, TraditionalMandarin independence, Appearance controls).");
                    customForm.SaveSettings();
                }

                var afterCustomSave = PlistStore.Load(generalPlist);
                if (afterCustomSave.GetString("PrimaryInputMethod") != "Generic-HK-cin")
                    throw new Exception("Unchecking built-in modules did not auto-switch PrimaryInputMethod to Generic-HK-cin: " + afterCustomSave.GetString("PrimaryInputMethod"));
                if (afterCustomSave.GetBool("ToggleInputMethodWithControlBackslash", true))
                    throw new Exception("ToggleInputMethodWithControlBackslash did not persist as false.");
                if (afterCustomSave.GetString("OneKeyTriggerKey", "`") != "~")
                    throw new Exception("OneKeyTriggerKey did not persist as ~.");
                if (afterCustomSave.GetString("RepeatLastCommitTextKey", "g") != "r")
                    throw new Exception("RepeatLastCommitTextKey did not persist as r.");
                if (afterCustomSave.GetString("ChineseConverterToggleKey", "s") != "k")
                    throw new Exception("ChineseConverterToggleKey did not persist as k.");
                if (afterCustomSave.GetBool("ShouldPlaySoundOnTypingError", true))
                    throw new Exception("ShouldPlaySoundOnTypingError did not persist as false.");
                if (afterCustomSave.GetBool("ShouldShowFloatingBar", true))
                    throw new Exception("ShouldShowFloatingBar did not persist as false.");
                if (!afterCustomSave.GetBool("ShouldUseTransparentStatusBar", false) ||
                    !afterCustomSave.GetBool("ShouldUseFloatingInputBuffer", false) ||
                    afterCustomSave.GetBool("KeyboardFormShouldFollowCursor", true) ||
                    afterCustomSave.GetString("HighlightColor", "") != "Blue" ||
                    afterCustomSave.GetString("CandidateWindowBackgroundColor", "") != "Black" ||
                    afterCustomSave.GetString("CandidateWindowTextColor", "") != "White" ||
                    afterCustomSave.Strings.ContainsKey("BackgroundColor") ||
                    afterCustomSave.Strings.ContainsKey("TextColor") ||
                    !afterCustomSave.GetArray("ActivatedAroundFilters").Contains("BopomofoCorrection"))
                    throw new Exception("CoreKeyKeyParity general/appearance/filter settings did not round-trip cleanly.");
                var smartDocCheck = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "SmartMandarin"));
                if (!smartDocCheck.GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false) ||
                    smartDocCheck.GetString("KeyboardLayout", "") != "ETen")
                    throw new Exception("SmartMandarin ShiftUppercase/KeyboardLayout did not persist.");
                var tradDocCheck = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "TraditionalMandarin"));
                if (tradDocCheck.GetString("KeyboardLayout", "") != "Hsu" ||
                    tradDocCheck.GetString("CandidateSelectionKeys", "") != "asdfghjkl" ||
                    tradDocCheck.GetString("UseCharactersSupportedByEncoding", "") != "BIG-5")
                    throw new Exception("TraditionalMandarin independent KeyboardLayout=Hsu / CandidateSelectionKeys=asdfghjkl / BIG-5 did not persist.");
                var cantoDocCheck = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "SmartCantonese"));
                if (cantoDocCheck.GetString("RomanizationScheme", "") != "Yale" ||
                    cantoDocCheck.GetBool("FuzzyLazySounds", true) ||
                    cantoDocCheck.GetBool("EnablePhonologicalAbbreviations", true) ||
                    cantoDocCheck.GetBool("EnableMixedPhonologicalAbbreviations", true) ||
                    cantoDocCheck.Strings.ContainsKey("EnableInitialAbbreviations") ||
                    !cantoDocCheck.GetBool("UseDynamicFrequency", false) ||
                    !cantoDocCheck.GetBool("AllowNumericToneInput", false) ||
                    !cantoDocCheck.GetBool("UseSpaceAsFirstCandidateSelectionKey", false))
                    throw new Exception("SmartCantonese plist did not round-trip Yale with explicit false fuzzy/phonological-abbrev/mixed-abbrev and true frequency/numeric-tone/space-mode settings cleanly.");
                var pinyinDocCheck = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "HanyuPinyin"));
                if (pinyinDocCheck.GetString("CandidateSelectionKeys", "") != "234567890" ||
                    pinyinDocCheck.GetString("UseOverrideTable", "") != "Punctuations-cj-halfwidth-cin" ||
                    !pinyinDocCheck.GetBool("AllowNumericToneInput", false) ||
                    pinyinDocCheck.GetBool("UseDynamicFrequency", true) ||
                    pinyinDocCheck.GetBool("UseSpaceAsFirstCandidateSelectionKey", true) ||
                    pinyinDocCheck.GetBool("ClearComposingTextWithEsc", true) ||
                    pinyinDocCheck.GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", true))
                    throw new Exception("HanyuPinyin plist did not round-trip selection/space/punctuation/tone/frequency/esc/shift settings cleanly.");
                if (!afterCustomSave.GetArray("ActivatedAroundFilters").Contains("ReverseLookup-Cantonese-Yale"))
                    throw new Exception("ReverseLookup-Cantonese-Yale did not persist in ActivatedAroundFilters.");
                var cannedCats = PlistStore.LoadUserCannedCategories(isolatedDir);
                if (cannedCats.Count != 1 || cannedCats[0].Name != "\u81EA\u8A02\u7F50\u982D" || !cannedCats[0].Items.Contains("user@example.com"))
                    throw new Exception("UserCannedMessages.plist did not round-trip custom snippets.");
                var supArr = afterCustomSave.GetArray("ModulesSuppressedFromUI");
                if (!supArr.Contains("SmartCantonese") || !supArr.Contains("Generic-Relaxhk-cin") ||
                    !supArr.Contains("Generic-NewYale-cin") ||
                    !supArr.Contains("SmartMandarin") ||
                    !supArr.Contains("TraditionalMandarin") || !supArr.Contains("Generic-cj5-hk-cin") ||
                    !supArr.Contains("Generic-simplex5-hk-cin") || !supArr.Contains("Generic-cj-cin") ||
                    !supArr.Contains("Generic-simplex-cin") || !supArr.Contains("Generic-stroke5-cin") ||
                    !supArr.Contains("HanyuPinyin") ||
                    !supArr.Contains("BlendedMixed") ||
                    supArr.Contains("Generic-HK-cin"))
                {
                    throw new Exception("ModulesSuppressedFromUI did not match Screenshot 1 state.");
                }
                if (!afterCustomSave.GetBool("EnableEnglishTranslation", false))
                    throw new Exception("EnableEnglishTranslation=true did not persist to com.keykeywin.KeyKey.plist.");
                var blendedDocCheck = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "BlendedMixed"));
                if (blendedDocCheck.GetString("CangjieGeneration", "") != "5" ||
                    !blendedDocCheck.GetBool("UseSpaceAsFirstCandidateSelectionKey", false))
                    throw new Exception("BlendedMixed CangjieGeneration=5 / UseSpaceAsFirstCandidateSelectionKey=true did not persist.");
                string customEnOnDisk = PlistStore.PathForCustomEnglishTranslation(isolatedDir);
                if (!File.Exists(customEnOnDisk) || !File.ReadAllText(customEnOnDisk, new UTF8Encoding(false)).Contains("but\t點都好,但係"))
                    throw new Exception("CustomEnglishTranslation.txt did not persist cleanly.");
                string enNorm;
                int enW, enC;
                string enParseErr;
                if (PlistStore.TryParseCustomEnglishTranslationBytes(Encoding.UTF8.GetBytes("123\t無效\n"), out enNorm, out enW, out enC, out enParseErr))
                    throw new Exception("TryParseCustomEnglishTranslationBytes accepted non-ASCII-alpha key.");
                using (var enReload = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", true))
                {
                    if (!enReload.IsEnableEnglishTranslationCheckedForTest() ||
                        enReload.GetCustomEnglishTranslationWordCountForTest() != 2)
                        throw new Exception("Reloaded PreferencesForm did not restore EnableEnglishTranslation / CustomEnglishTranslation state.");
                    if (!enReload.MatchesPerImSpaceModesForTest(true, true, false))
                        throw new Exception("Reloaded PreferencesForm did not restore independent per-IME Space Key modes.");
                    enReload.ClearCustomEnglishTranslationForTest();
                    enReload.SaveSettings();
                }
                if (File.Exists(customEnOnDisk))
                    throw new Exception("Clearing CustomEnglishTranslation.txt did not delete the file on disk.");

                var hkPlistDoc = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "Generic-HK-cin"));
                if (hkPlistDoc.GetInt("MaximumRadicalLength", 0) != 20 ||
                    !hkPlistDoc.GetBool("UseDynamicFrequency", false) ||
                    !hkPlistDoc.GetBool("ComposeWhileTyping", false) ||
                    hkPlistDoc.GetBool("ShouldCommitAtMaximumRadicalLength", true) ||
                    hkPlistDoc.GetBool("ClearReadingBufferAtCompositionError", true) ||
                    hkPlistDoc.GetBool("UseSpaceAsFirstCandidateSelectionKey", true) ||
                    hkPlistDoc.GetString("MatchOneChar", "?") != "" ||
                    hkPlistDoc.GetString("MatchZeroOrMoreChar", "*") != "")
                {
                    throw new Exception("Generic-HK-cin plist did not round-trip Screenshot 2 Generic settings.");
                }

                // 4b. Verify PlistStore.Load & LoadUserCannedCategories preserve native XML <true/> / <false/>
                //     booleans, and live UI language rebuild does not overwrite active custom .cin settings.
                string boolProbeDir = Path.Combine(isolatedDir, "plist_bool_probe");
                Directory.CreateDirectory(boolProbeDir);
                string boolPlistPath = Path.Combine(boolProbeDir, "bool_probe.plist");
                File.WriteAllText(
                    boolPlistPath,
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>" +
                    "<key>FuzzyLazySounds</key><false/>" +
                    "<key>EnablePhonologicalAbbreviations</key><true/>" +
                    "<key>EnableMixedPhonologicalAbbreviations</key><false></false>" +
                    "<key>UseDynamicFrequency</key><true></true>" +
                    "</dict></plist>\n",
                    new UTF8Encoding(false));
                var boolDoc = PlistStore.Load(boolPlistPath);
                if (!boolDoc.Strings.ContainsKey("FuzzyLazySounds") || boolDoc.GetBool("FuzzyLazySounds", true) ||
                    !boolDoc.Strings.ContainsKey("EnablePhonologicalAbbreviations") || !boolDoc.GetBool("EnablePhonologicalAbbreviations", false) ||
                    !boolDoc.Strings.ContainsKey("EnableMixedPhonologicalAbbreviations") || boolDoc.GetBool("EnableMixedPhonologicalAbbreviations", true) ||
                    !boolDoc.Strings.ContainsKey("UseDynamicFrequency") || !boolDoc.GetBool("UseDynamicFrequency", false))
                {
                    throw new Exception("PlistStore.Load failed to preserve native XML <true/> / <false/> elements.");
                }
                File.WriteAllText(
                    PlistStore.PathForUserCannedMessages(boolProbeDir),
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>CannedMessages</key><array>" +
                    "<dict><key>Name</key><string>BoolTrueCat</string><key>IsSymbolButtonList</key><true/><key>Messages</key><array><string>*</string></array></dict>" +
                    "<dict><key>Name</key><string>BoolFalseCat</string><key>IsButtonList</key><false/><key>Messages</key><array><string>hello</string></array></dict>" +
                    "</array></dict></plist>\n",
                    new UTF8Encoding(false));
                var boolCats = PlistStore.LoadUserCannedCategories(boolProbeDir);
                if (boolCats.Count != 2 || !boolCats[0].IsButtonList || boolCats[1].IsButtonList)
                {
                    throw new Exception("PlistStore.LoadUserCannedCategories failed to preserve native XML <true/> / <false/> flags.");
                }

                using (var langRebuildForm = new PreferencesForm(isolatedDir, systemDb, false, "en", true))
                {
                    if (!langRebuildForm.SelectPageByIndexForTest(2) ||
                        !langRebuildForm.SelectGenericModuleForTest("Generic-HK-cin"))
                    {
                        throw new Exception("Language rebuild test failed to select Generic-HK-cin.");
                    }
                    langRebuildForm.SetSelectedGenericOptionsForTest(7, false, true, false, true, false, "!", "@");
                    langRebuildForm.SaveSettings();
                    langRebuildForm.SetUiLanguageForTest("zh-HK");
                    langRebuildForm.SaveSettings();
                    langRebuildForm.SaveSettings();
                }
                var hkAfterLangRebuild = PlistStore.Load(PlistStore.PathForModule(isolatedDir, "Generic-HK-cin"));
                if (hkAfterLangRebuild.GetInt("MaximumRadicalLength", 0) != 7 ||
                    !hkAfterLangRebuild.GetBool("ComposeWhileTyping", false) ||
                    hkAfterLangRebuild.GetString("MatchOneChar", "") != "!" ||
                    hkAfterLangRebuild.GetString("MatchZeroOrMoreChar", "") != "@")
                {
                    throw new Exception("Live UI language rebuild clobbered active custom .cin settings: MaxLen=" +
                        hkAfterLangRebuild.GetString("MaximumRadicalLength", "MISSING") +
                        ", MatchOne=" + hkAfterLangRebuild.GetString("MatchOneChar", "MISSING"));
                }

                // 5. Verify removing custom .cin restores PrimaryInputMethod cleanly.
                if (!CinHelper.RemoveInstalledCin(isolatedDir, "Generic-HK-cin"))
                    throw new Exception("RemoveInstalledCin returned false for Generic-HK-cin.");
                if (File.Exists(installedHk))
                    throw new Exception("HK.cin still exists after RemoveInstalledCin.");
                var afterRemove = PlistStore.Load(generalPlist);
                if (afterRemove.GetString("PrimaryInputMethod") != PlistStore.DefaultPrimaryInputMethod)
                    throw new Exception("PrimaryInputMethod did not fall back to SmartCantonese after removing sole enabled .cin.");

                // 6. Verify native KeyKeyPhraseHelper.dll CRUD, syllable validation, key-based deletion & export/import.
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7") != 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate accepted mismatched syllable count.");

                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u6E2C\u8A66\u8A5E\u5F59", "\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA,\u310F\u3128\u311F\u02CB") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate failed.");
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate failed for second phrase.");

                int count = PhraseNative.KeyKeyPhrase_GetCount(userDb);
                if (count != 2)
                    throw new Exception("Expected 2 user phrases, got " + count);

                var pBuf = new StringBuilder(128);
                var rBuf = new StringBuilder(256);
                if (PhraseNative.KeyKeyPhrase_GetRow(userDb, 0, pBuf, pBuf.Capacity, rBuf, rBuf.Capacity) == 0)
                    throw new Exception("KeyKeyPhrase_GetRow failed.");
                if (pBuf.ToString() != "\u6E2C\u8A66\u8A5E\u5F59")
                    throw new Exception("Phrase mismatch: " + pBuf);

                if (PhraseNative.KeyKeyPhrase_DeleteRow(userDb, 0) == 0)
                    throw new Exception("KeyKeyPhrase_DeleteRow failed.");
                if (PhraseNative.KeyKeyPhrase_DeletePhrase(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0)
                    throw new Exception("KeyKeyPhrase_DeletePhrase failed.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 0)
                    throw new Exception("Expected 0 user phrases after key-based delete.");

                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u6E2C\u8A66\u8A5E\u5F59", "\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA,\u310F\u3128\u311F\u02CB") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate re-insert failed.");

                string exportFile = Path.Combine(isolatedDir, "exported.txt");
                if (PhraseNative.KeyKeyPhrase_ExportFile(userDb, exportFile) == 0 || !File.Exists(exportFile))
                    throw new Exception("KeyKeyPhrase_ExportFile failed.");

                if (PhraseNative.KeyKeyPhrase_DeletePhrase(userDb, "\u6E2C\u8A66\u8A5E\u5F59", "\u3118\u311C\u02CB,\u3115\u02CB,\u3118\u02CA,\u310F\u3128\u311F\u02CB") == 0)
                    throw new Exception("KeyKeyPhrase_DeletePhrase failed on 4-char phrase.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 0)
                    throw new Exception("Expected 0 user phrases after delete.");

                if (PhraseNative.KeyKeyPhrase_ImportFile(userDb, exportFile) == 0)
                    throw new Exception("KeyKeyPhrase_ImportFile failed.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 1)
                    throw new Exception("Expected 1 user phrase after import.");

                // 7. Verify McBopomofo/vChewing universal phrase import & Exclusion C-ABI CRUD
                string mcFile = Path.Combine(isolatedDir, "mcbopomofo_import.txt");
                File.WriteAllText(
                    mcFile,
                    "# format org.openvanilla.mcbopomofo.sorted\n" +
                    "\u5C0F\u9EA5\u6CE8\u97F3 \u3112\u3127\u3120\u02C7-\u3107\u311E\u02CB-\u3113\u3128\u02CB-\u3127\u3123\n",
                    new UTF8Encoding(false));
                if (PhraseNative.KeyKeyPhrase_ImportFile(userDb, mcFile) == 0)
                    throw new Exception("KeyKeyPhrase_ImportFile failed on McBopomofo data.txt format.");
                if (PhraseNative.KeyKeyPhrase_GetCount(userDb) != 2)
                    throw new Exception("Expected 2 user phrases after McBopomofo import.");

                if (PhraseNative.KeyKeyPhrase_AddExclusion(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0)
                    throw new Exception("KeyKeyPhrase_AddExclusion failed.");
                if (PhraseNative.KeyKeyPhrase_GetExclusionCount(userDb) != 1)
                    throw new Exception("Expected 1 exclusion row.");
                pBuf.Clear();
                rBuf.Clear();
                if (PhraseNative.KeyKeyPhrase_GetExclusionRow(userDb, 0, pBuf, pBuf.Capacity, rBuf, rBuf.Capacity) == 0 ||
                    pBuf.ToString() != "\u4F60\u597D")
                    throw new Exception("KeyKeyPhrase_GetExclusionRow mismatch.");
                if (PhraseNative.KeyKeyPhrase_RemoveExclusion(userDb, "\u4F60\u597D", "\u310B\u3127\u02C7,\u310F\u3120\u02C7") == 0 ||
                    PhraseNative.KeyKeyPhrase_GetExclusionCount(userDb) != 0)
                    throw new Exception("KeyKeyPhrase_RemoveExclusion failed.");

                // 8. Verify Cantonese phrase CRUD via PhraseBridge ("粵:m,goi,saai" and Yale "heung,gong")
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u5514\u8A72\u6652", "\u7CB5:m,goi,saai") == 0)
                    throw new Exception("KeyKeyPhrase_AddOrUpdate failed for Cantonese phrase.");
                if (PhraseNative.KeyKeyPhrase_DeletePhrase(userDb, "\u5514\u8A72\u6652", "\u7CB5:m,goi,saai") == 0)
                    throw new Exception("KeyKeyPhrase_DeletePhrase failed for Cantonese phrase.");

                if (File.Exists(systemDb))
                {
                    string[] readings = PhraseNative.LookupReadingsForChar(systemDb, "\u597D");
                    if (readings.Length == 0)
                        throw new Exception("LookupReadingsForChar returned 0 readings for 好.");
                    string[] cantoReadings = PhraseNative.LookupReadingsForChar(systemDb, "@CANTO:\u5514");
                    if (cantoReadings.Length == 0 || !Array.Exists(cantoReadings, r => r == "\u7CB5:m"))
                        throw new Exception("LookupReadingsForChar(@CANTO:唔) did not return 粵:m from system lexicon.");
                    string[] yaleZan = PhraseNative.LookupReadingsForChar(systemDb, "@CANTO_SCHEME:Yale:\u771F");
                    if (yaleZan.Length == 0 || !Array.Exists(yaleZan, r => r == "jan"))
                        throw new Exception("LookupReadingsForChar(@CANTO_SCHEME:Yale:真) did not return 'jan'.");
                    string cannedRaw = PhraseNative.LookupRawData(systemDb, "@CANNED:zh-HK", 32768);
                    if (string.IsNullOrEmpty(cannedRaw) || cannedRaw.IndexOf('\x1F') < 0)
                        throw new Exception("LookupRawData(@CANNED:zh-HK) did not return structured built-in symbol categories.");
                }

                // 9. Verify ResolveCanonicalRoamingAppData remains immune to transient USERPROFILE overrides
                //    and WinFormsDpiHelper.NormalizeUiLanguage unifies locale tag parsing.
                if (WinFormsDpiHelper.NormalizeUiLanguage("en-HK") != "en" ||
                    WinFormsDpiHelper.NormalizeUiLanguage("en-GB") != "en" ||
                    WinFormsDpiHelper.NormalizeUiLanguage("zh-SG") != "zh-CN" ||
                    WinFormsDpiHelper.NormalizeUiLanguage("zh-Hans-CN") != "zh-CN" ||
                    WinFormsDpiHelper.NormalizeUiLanguage("zh-Hant-HK") != "zh-HK")
                {
                    throw new Exception("WinFormsDpiHelper.NormalizeUiLanguage failed locale normalization assertions.");
                }
                string prevUserProf = Environment.GetEnvironmentVariable("USERPROFILE");
                try
                {
                    Environment.SetEnvironmentVariable("USERPROFILE", isolatedDir);
                    string canonicalRoaming = WinFormsDpiHelper.ResolveCanonicalRoamingAppData();
                    if (string.IsNullOrWhiteSpace(canonicalRoaming) ||
                        !Directory.Exists(canonicalRoaming) ||
                        canonicalRoaming.StartsWith(isolatedDir, StringComparison.OrdinalIgnoreCase))
                    {
                        throw new Exception("ResolveCanonicalRoamingAppData did not resolve canonical ProfileList Roaming directory: " + canonicalRoaming);
                    }
                }
                finally
                {
                    Environment.SetEnvironmentVariable("USERPROFILE", prevUserProf);
                }

                // 10. Verify UpdateChecker (SemVer, HTTPS/GitHub allowlist, redirect blocking,
                //     SHA256SUMS + digest verification, tamper cleanup, ACL-protected staging, and /update IPC)
                UpdateChecker.RunUnitTests(isolatedDir);
                using (var updForm = new PreferencesForm(isolatedDir, systemDb, false, "zh-HK", false, null, false, true))
                {
                    int triggered = 0;
                    updForm.OnUpdateCheckTriggeredForTest = () => { triggered++; };
                    if (updForm.Handle == IntPtr.Zero || !updForm.IsHandleCreated)
                        throw new Exception("updForm handle was not created.");
                    if (!updForm.IsAboutTabSelectedForTest())
                        throw new Exception("PreferencesForm(openUpdateTab: true) did not select About tab.");
                    updForm.SelectPageByIndexForTest(0);
                    updForm.TriggerIpcForTest("OPEN:UPDATE");
                    if (!updForm.IsAboutTabSelectedForTest() || triggered != 1)
                        throw new Exception("HandleIpcCommand(OPEN:UPDATE) did not select About tab and trigger update check.");
                    if (!updForm.TestCancelDownloadPreservesPendingReleaseForTest())
                        throw new Exception("Cancel Download did not preserve pending update or faulted on CancellationTokenSource lifecycle.");
                    if (!updForm.TestLaunchFailureShowsDistinctMessageForTest())
                        throw new Exception("Installer launch failure did not display distinct post-SHA-256 launch error.");
                }

                Console.WriteLine("KeyKeyPreferences self-test PASSED (3 locales x 9-sweep live/1.0x/1.5x/2.0x zero-clip layout, Module Management, Generic tab, UTF-8/Big5 .cin import/remove, PhraseBridge CRUD/import/export, SHA-256 UpdateChecker).");
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("KeyKeyPreferences self-test FAILED: " + ex);
                return 1;
            }
        }

        private static int RunDumpUiPngs(string outDir)
        {
            string tempDir = Path.Combine(Path.GetTempPath(), "KeyKeyPrefsPngDump_" + Process.GetCurrentProcess().Id);
            using (new HermeticNoTipTsfScope(tempDir))
            try
            {
                if (Directory.Exists(tempDir)) Directory.Delete(tempDir, true);
                Directory.CreateDirectory(tempDir);
                string systemDb = PlistStore.ResolveSystemDbPath();
                string userDb = Path.Combine(tempDir, "OVIMMandarinPackage", "SmartMandarinUserData.db");
                Directory.CreateDirectory(Path.GetDirectoryName(userDb));
                // Seed realistic Cantonese phrases & exclusion so DataGridView headers AND rows render populated text
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u5514\u8A72\u6652", "\u7CB5:m,goi,saai") == 0 ||
                    PhraseNative.KeyKeyPhrase_AddOrUpdate(userDb, "\u9999\u6E2F\u4EBA", "\u7CB5:hoeng,gong,jan") == 0 ||
                    PhraseNative.KeyKeyPhrase_AddExclusion(userDb, "\u6E2C\u8A66\u8A5E", "\u7CB5:cak,si,ci") == 0)
                {
                    throw new Exception("RunDumpUiPngs failed to seed sample Cantonese phrases/exclusions.");
                }

                using (var formHk = new PreferencesForm(tempDir, systemDb, false, "zh-HK", false, 1.5f))
                {
                    formHk.DumpUiAuditPngsForTest(outDir, "prefs_150_");
                }
                using (var formEn = new PreferencesForm(tempDir, systemDb, false, "en", false, 1.5f))
                {
                    formEn.DumpUiAuditPngsForTest(outDir, "prefs_en_150_");
                }
                using (var rescaleHk = new PreferencesForm(tempDir, systemDb, false, "zh-HK", false, 1.0f))
                {
                    rescaleHk.DumpLiveRescaledCrit02PngsForTest(outDir, "zhHK");
                }
                using (var rescaleEn = new PreferencesForm(tempDir, systemDb, false, "en", false, 1.0f))
                {
                    rescaleEn.DumpLiveRescaledCrit02PngsForTest(outDir, "en");
                }
                Console.WriteLine("Dumped Preferences 150%-DPI + live-rescaled CRIT-02 PNGs (zh-HK & en) to: " + outDir);
                return 0;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("KeyKeyPreferences --dump-ui-pngs FAILED: " + ex);
                return 1;
            }
            finally
            {
                try { if (Directory.Exists(tempDir)) Directory.Delete(tempDir, true); } catch { }
            }
        }
    }
}
