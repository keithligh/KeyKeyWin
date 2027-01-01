//
// WinFormsDpiHelper.cs
// Canonical SSOT Per-Monitor-DPI-V2 layout, scaling, scale-locked font ownership,
// intrinsic text-fit, live OnDpiChanged rescaling, and automated zero-clip verification helper
// shared by KeyKeyPreferences, KeyKeySetup, and KeyKeyUninstall.
//

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using System.Windows.Forms;
using Microsoft.Win32;

namespace KeyKeyPreferences
{
    // Base Form for all KeyKeyWin WinForms dialogs. During off-screen simulated multi-DPI
    // self-tests (IsSimulatedDpiTest == true), bypasses .NET 4.8 Form.SetBoundsCore and Win32
    // WM_GETMINMAXINFO SM_CXMAXTRACK/SM_CYMAXTRACK clamping (e.g. 1036x780 on 1024x768 CI runners)
    // via SetWindowPos so 1.25x..2.0x simulated layouts receive their true virtual monitor canvas.
    // Live production windows (IsSimulatedDpiTest == false) delegate directly to standard Form.
    public class SimulatedTestAwareForm : Form
    {
        private const int WM_GETMINMAXINFO = 0x0024;
        private const int WS_EX_NOACTIVATE = 0x08000000;
        private const uint SWP_NOMOVE = 0x0002;
        private const uint SWP_NOZORDER = 0x0004;
        private const uint SWP_NOACTIVATE = 0x0010;

        [StructLayout(LayoutKind.Sequential)]
        private struct WIN32_POINT
        {
            public int X;
            public int Y;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct MINMAXINFO
        {
            public WIN32_POINT ptReserved;
            public WIN32_POINT ptMaxSize;
            public WIN32_POINT ptMaxPosition;
            public WIN32_POINT ptMinTrackSize;
            public WIN32_POINT ptMaxTrackSize;
        }

        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);

        protected readonly bool IsSimulatedDpiTest;
        private int _simOuterW;
        private int _simOuterH;
        private int _simClientW;
        private int _simClientH;
        private bool _useSimClient;
        private bool _applyingSwp;
        private Size _simMinSize;

        public SimulatedTestAwareForm(bool isSimulatedDpiTest = false)
        {
            IsSimulatedDpiTest = isSimulatedDpiTest;
        }

        protected override bool ShowWithoutActivation
        {
            get { return WinFormsDpiHelper.IsOffScreenLayoutTestActive || base.ShowWithoutActivation; }
        }

        protected override CreateParams CreateParams
        {
            get
            {
                CreateParams cp = base.CreateParams;
                if (WinFormsDpiHelper.IsOffScreenLayoutTestActive)
                {
                    cp.ExStyle |= WS_EX_NOACTIVATE;
                }
                return cp;
            }
        }

        public override Size MinimumSize
        {
            get { return IsSimulatedDpiTest ? _simMinSize : base.MinimumSize; }
            set
            {
                if (IsSimulatedDpiTest)
                {
                    _simMinSize = value;
                    base.MinimumSize = Size.Empty;
                    return;
                }
                base.MinimumSize = value;
            }
        }

        protected override void SetBoundsCore(int x, int y, int width, int height, BoundsSpecified specified)
        {
            if (IsSimulatedDpiTest && !_applyingSwp)
            {
                if ((specified & BoundsSpecified.Width) != 0 && width > 0)
                {
                    _simOuterW = width;
                    _useSimClient = false;
                }
                if ((specified & BoundsSpecified.Height) != 0 && height > 0)
                {
                    _simOuterH = height;
                    _useSimClient = false;
                }
            }
            base.SetBoundsCore(x, y, width, height, specified);
            if (IsSimulatedDpiTest && !_applyingSwp && IsHandleCreated)
            {
                ApplySimulatedSizeViaSwp();
            }
        }

        protected override void SetClientSizeCore(int x, int y)
        {
            if (IsSimulatedDpiTest && !_applyingSwp)
            {
                _simClientW = x;
                _simClientH = y;
                _useSimClient = true;
            }
            base.SetClientSizeCore(x, y);
            if (IsSimulatedDpiTest && !_applyingSwp && IsHandleCreated)
            {
                ApplySimulatedSizeViaSwp();
            }
        }

        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);
            if (IsSimulatedDpiTest)
            {
                ApplySimulatedSizeViaSwp();
            }
        }

        private void ApplySimulatedSizeViaSwp()
        {
            int targetW = Width;
            int targetH = Height;
            if (_useSimClient)
            {
                int ncW = Math.Max(0, Width - ClientSize.Width);
                int ncH = Math.Max(0, Height - ClientSize.Height);
                if (_simClientW > 0) targetW = _simClientW + ncW;
                if (_simClientH > 0) targetH = _simClientH + ncH;
            }
            else
            {
                if (_simOuterW > 0) targetW = _simOuterW;
                if (_simOuterH > 0) targetH = _simOuterH;
            }
            if (targetW > 0 && targetH > 0 && (Width != targetW || Height != targetH))
            {
                _applyingSwp = true;
                try
                {
                    SetWindowPos(Handle, IntPtr.Zero, 0, 0, targetW, targetH, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                finally
                {
                    _applyingSwp = false;
                }
            }
        }

        protected override void WndProc(ref Message m)
        {
            base.WndProc(ref m);
            if (IsSimulatedDpiTest && m.Msg == WM_GETMINMAXINFO && m.LParam != IntPtr.Zero)
            {
                MINMAXINFO mmi = (MINMAXINFO)Marshal.PtrToStructure(m.LParam, typeof(MINMAXINFO));
                if (mmi.ptMaxTrackSize.X < 8192) mmi.ptMaxTrackSize.X = 8192;
                if (mmi.ptMaxTrackSize.Y < 8192) mmi.ptMaxTrackSize.Y = 8192;
                if (mmi.ptMaxSize.X < 8192) mmi.ptMaxSize.X = 8192;
                if (mmi.ptMaxSize.Y < 8192) mmi.ptMaxSize.Y = 8192;
                Marshal.StructureToPtr(mmi, m.LParam, false);
            }
        }
    }

    internal static class WinFormsDpiHelper
    {
        private const uint MONITOR_DEFAULTTONEAREST = 2;
        private const int MDT_EFFECTIVE_DPI = 0;
        private static readonly object s_iconCacheLock = new object();
        private static byte[] s_cachedAppIconBytes;
        [ThreadStatic]
        private static bool s_offScreenLayoutTestActive;

        internal static bool IsOffScreenLayoutTestActive
        {
            get { return s_offScreenLayoutTestActive; }
        }

        public static string NormalizeUiLanguage(string raw)
        {
            if (string.IsNullOrWhiteSpace(raw)) return "zh-HK";
            string s = raw.Trim();
            if (s.Equals("en", StringComparison.OrdinalIgnoreCase) ||
                s.StartsWith("en-", StringComparison.OrdinalIgnoreCase) ||
                s.StartsWith("en_", StringComparison.OrdinalIgnoreCase))
            {
                return "en";
            }
            if (s.Equals("zh-CN", StringComparison.OrdinalIgnoreCase) ||
                s.Equals("zh_CN", StringComparison.OrdinalIgnoreCase) ||
                s.Equals("zh-SG", StringComparison.OrdinalIgnoreCase) ||
                s.Equals("zh_SG", StringComparison.OrdinalIgnoreCase) ||
                s.StartsWith("zh-Hans", StringComparison.OrdinalIgnoreCase) ||
                s.StartsWith("zh_Hans", StringComparison.OrdinalIgnoreCase))
            {
                return "zh-CN";
            }
            return "zh-HK";
        }

        private static bool IsFullyQualifiedPath(string p)
        {
            if (string.IsNullOrWhiteSpace(p) || p.Length < 3) return false;
            if (char.IsLetter(p[0]) && p[1] == ':' && (p[2] == '\\' || p[2] == '/'))
            {
                return true;
            }
            if (p.Length >= 5 &&
                (p[0] == '\\' || p[0] == '/') &&
                (p[1] == '\\' || p[1] == '/') &&
                p[2] != '\\' && p[2] != '/')
            {
                return true;
            }
            return false;
        }

        // Resolve the desktop user's canonical Roaming AppData path from HKLM ProfileList\<SID>
        // (matching KeyKeyEngineRuntime::ResolveCanonicalRoamingAppData and Install-KeyKeyWin.ps1)
        // so Setup, Preferences, and Uninstall never split config away from desktop TSF hosts when
        // launched from a shell or workspace that overrides USERPROFILE.
        public static string ResolveCanonicalRoamingAppData()
        {
            return ResolveCanonicalShellAppDataFolder(
                "AppData",
                @"AppData\Roaming",
                "APPDATA",
                Environment.SpecialFolder.ApplicationData);
        }

        // Resolve the desktop user's canonical Local AppData path from HKLM ProfileList\<SID>
        // for private per-user staging (e.g. %LOCALAPPDATA%\KeyKeyWin\Updates) without roaming
        // sync bloat or shared %TEMP% exposure.
        public static string ResolveCanonicalLocalAppData()
        {
            return ResolveCanonicalShellAppDataFolder(
                "Local AppData",
                @"AppData\Local",
                "LOCALAPPDATA",
                Environment.SpecialFolder.LocalApplicationData);
        }

        private static string ResolveCanonicalShellAppDataFolder(
            string shellFolderValueName,
            string profileSubPath,
            string envVarName,
            Environment.SpecialFolder specialFolder)
        {
            try
            {
                string sid = null;
                using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                {
                    if (id != null && id.User != null)
                    {
                        sid = id.User.Value;
                    }
                }
                if (!string.IsNullOrEmpty(sid))
                {
                    string rawProfile = null;
                    using (RegistryKey hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64))
                    using (RegistryKey prof = hklm.OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion\ProfileList\" + sid, false))
                    {
                        if (prof != null)
                        {
                            rawProfile = prof.GetValue("ProfileImagePath", null, RegistryValueOptions.DoNotExpandEnvironmentNames) as string;
                        }
                    }

                    if (!string.IsNullOrWhiteSpace(rawProfile))
                    {
                        string expandedProfile = ExpandCanonicalProfileVars(rawProfile, null);
                        if (!string.IsNullOrWhiteSpace(expandedProfile) &&
                            expandedProfile.IndexOf('%') < 0 &&
                            IsFullyQualifiedPath(expandedProfile) &&
                            Directory.Exists(expandedProfile))
                        {
                            try
                            {
                                using (RegistryKey usf = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders", false))
                                {
                                    if (usf != null)
                                    {
                                        string rawFolder = usf.GetValue(shellFolderValueName, null, RegistryValueOptions.DoNotExpandEnvironmentNames) as string;
                                        if (!string.IsNullOrWhiteSpace(rawFolder))
                                        {
                                            string expandedFolder = ExpandCanonicalProfileVars(rawFolder, expandedProfile);
                                            if (!string.IsNullOrWhiteSpace(expandedFolder) &&
                                                expandedFolder.IndexOf('%') < 0 &&
                                                IsFullyQualifiedPath(expandedFolder) &&
                                                Directory.Exists(expandedFolder))
                                            {
                                                return expandedFolder;
                                            }
                                        }
                                    }
                                }
                            }
                            catch
                            {
                            }

                            string fallbackFolder = Path.Combine(expandedProfile, profileSubPath);
                            if (Directory.Exists(fallbackFolder))
                            {
                                return fallbackFolder;
                            }
                        }
                    }
                }
            }
            catch
            {
            }

            string envVal = Environment.GetEnvironmentVariable(envVarName);
            if (IsFullyQualifiedPath(envVal) && Directory.Exists(envVal))
            {
                return envVal;
            }
            string shellVal = Environment.GetFolderPath(specialFolder);
            if (IsFullyQualifiedPath(shellVal))
            {
                return shellVal;
            }
            string userProf = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            if (IsFullyQualifiedPath(userProf))
            {
                return Path.Combine(userProf, profileSubPath);
            }
            return Path.GetFullPath(Path.GetTempPath());
        }

        private static bool IsTransientUserScopedEnvVar(string varName)
        {
            return string.Equals(varName, "USERPROFILE", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(varName, "APPDATA", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(varName, "LOCALAPPDATA", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(varName, "HOME", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(varName, "TEMP", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(varName, "TMP", StringComparison.OrdinalIgnoreCase);
        }

        private static string ExpandCanonicalProfileVars(string raw, string canonicalProfilePath)
        {
            if (string.IsNullOrEmpty(raw))
            {
                return string.Empty;
            }
            var sb = new StringBuilder(raw.Length + 32);
            int i = 0;
            while (i < raw.Length)
            {
                if (raw[i] == '%')
                {
                    int end = raw.IndexOf('%', i + 1);
                    if (end > i + 1)
                    {
                        string varName = raw.Substring(i + 1, end - i - 1);
                        if (!string.IsNullOrEmpty(canonicalProfilePath) &&
                            string.Equals(varName, "USERPROFILE", StringComparison.OrdinalIgnoreCase))
                        {
                            sb.Append(canonicalProfilePath);
                            i = end + 1;
                            continue;
                        }
                        if (!IsTransientUserScopedEnvVar(varName))
                        {
                            string val = Environment.GetEnvironmentVariable(varName);
                            if (!string.IsNullOrEmpty(val))
                            {
                                sb.Append(val);
                                i = end + 1;
                                continue;
                            }
                        }
                    }
                }
                sb.Append(raw[i]);
                ++i;
            }
            return sb.ToString();
        }

        // Load multi-resolution KeyKey.ico from embedded manifest resource bytes so
        // System.Drawing.Icon retains non-null iconData across .NET Framework 4.8
        // Form.UpdateWindowIcon SmallIconSize creation (avoiding the unchecked CopyImage
        // zero-handle bug when Icon.ExtractAssociatedIcon leaves iconData == null).
        public static Icon LoadAppIcon(Assembly asm = null)
        {
            byte[] bytes = GetOrLoadAppIconBytes(asm ?? typeof(WinFormsDpiHelper).Assembly);
            if (bytes != null && bytes.Length > 0)
            {
                try
                {
                    using (var ms = new MemoryStream(bytes, false))
                    {
                        return new Icon(ms);
                    }
                }
                catch
                {
                }
            }
            return null;
        }

        private static byte[] GetOrLoadAppIconBytes(Assembly asm)
        {
            lock (s_iconCacheLock)
            {
                if (s_cachedAppIconBytes != null)
                {
                    return s_cachedAppIconBytes;
                }

                if (asm != null)
                {
                    try
                    {
                        using (Stream res = asm.GetManifestResourceStream("KeyKey.ico"))
                        {
                            if (res != null && res.Length > 0)
                            {
                                using (var ms = new MemoryStream((int)res.Length))
                                {
                                    res.CopyTo(ms);
                                    s_cachedAppIconBytes = ms.ToArray();
                                    return s_cachedAppIconBytes;
                                }
                            }
                        }
                    }
                    catch
                    {
                    }
                }

                try
                {
                    string exe = (asm != null && !string.IsNullOrEmpty(asm.Location))
                        ? asm.Location
                        : Application.ExecutablePath;
                    if (!string.IsNullOrEmpty(exe) && File.Exists(exe))
                    {
                        using (Icon extracted = Icon.ExtractAssociatedIcon(exe))
                        {
                            if (extracted != null)
                            {
                                using (var ms = new MemoryStream())
                                {
                                    extracted.Save(ms);
                                    if (ms.Length > 0)
                                    {
                                        s_cachedAppIconBytes = ms.ToArray();
                                        return s_cachedAppIconBytes;
                                    }
                                }
                            }
                        }
                    }
                }
                catch
                {
                }

                return null;
            }
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct POINT
        {
            public int X;
            public int Y;
        }

        [DllImport("user32.dll")]
        private static extern IntPtr MonitorFromPoint(POINT pt, uint dwFlags);

        [DllImport("shcore.dll")]
        private static extern int GetDpiForMonitor(IntPtr hmonitor, int dpiType, out uint dpiX, out uint dpiY);

        [DllImport("user32.dll")]
        private static extern uint GetDpiForWindow(IntPtr hwnd);

        [DllImport("user32.dll")]
        private static extern uint GetDpiForSystem();

        private const int EM_SETCUEBANNER = 0x1501;

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern IntPtr SendMessageW(IntPtr hWnd, int msg, IntPtr wParam, string lParam);

        public static void SetCueBanner(TextBox textBox, string placeholder, bool showWhenFocused = false)
        {
            if (textBox == null || textBox.IsDisposed || textBox.Multiline)
            {
                return;
            }
            string cue = placeholder ?? string.Empty;
            Action apply = () =>
            {
                if (!textBox.IsDisposed && textBox.IsHandleCreated)
                {
                    try
                    {
                        SendMessageW(textBox.Handle, EM_SETCUEBANNER, showWhenFocused ? new IntPtr(1) : IntPtr.Zero, cue);
                    }
                    catch
                    {
                    }
                }
            };
            textBox.HandleCreated += (s, e) => apply();
            if (textBox.IsHandleCreated)
            {
                apply();
            }
        }

        internal sealed class WidthAwareGroupBox : GroupBox
        {
            public WidthAwareGroupBox()
            {
                AutoSizeMode = AutoSizeMode.GrowAndShrink;
            }

            public override Size GetPreferredSize(Size proposedSize)
            {
                Size basePref = base.GetPreferredSize(proposedSize);
                if (!AutoSize || Controls.Count != 1)
                {
                    return basePref;
                }
                int targetW = proposedSize.Width > 0 ? proposedSize.Width : Width;
                if (targetW <= 0)
                {
                    return basePref;
                }
                int chromeW = (Width > 0 && DisplayRectangle.Width > 0)
                    ? Math.Max(0, Width - DisplayRectangle.Width)
                    : (Padding.Horizontal + 6);
                int chromeH = (Height > 0 && DisplayRectangle.Height > 0)
                    ? Math.Max(0, Height - DisplayRectangle.Height)
                    : (Padding.Vertical + Font.Height + 10);
                int innerW = Math.Max(1, targetW - chromeW);
                Size childPref = Controls[0].GetPreferredSize(new Size(innerW, 0));
                return new Size(basePref.Width, Math.Max(basePref.Height, childPref.Height + chromeH));
            }
        }

        internal sealed class DpiFontBag : IDisposable
        {
            private struct FontSpec
            {
                public string Family;
                public float SizePt;
                public FontStyle Style;
            }

            private sealed class FontReferenceComparer : IEqualityComparer<Font>
            {
                public static readonly FontReferenceComparer Instance = new FontReferenceComparer();

                public bool Equals(Font x, Font y)
                {
                    return ReferenceEquals(x, y);
                }

                public int GetHashCode(Font obj)
                {
                    return obj != null ? RuntimeHelpers.GetHashCode(obj) : 0;
                }
            }

            private readonly List<Font> _allocated = new List<Font>();
            private Dictionary<Font, FontSpec> _specs = new Dictionary<Font, FontSpec>(FontReferenceComparer.Instance);

            public Font Create(string family, float sizePt, float scale, FontStyle style = FontStyle.Regular)
            {
                Font f = CreateFont(family, sizePt, scale, style);
                _allocated.Add(f);
                _specs[f] = new FontSpec { Family = family, SizePt = sizePt, Style = style };
                return f;
            }

            public void RescaleTree(Control root, float newScale)
            {
                if (root == null)
                {
                    return;
                }
                var retired = new List<Font>(_allocated);
                Dictionary<Font, FontSpec> oldSpecs = _specs;
                _allocated.Clear();
                _specs = new Dictionary<Font, FontSpec>(FontReferenceComparer.Instance);
                var remapped = new Dictionary<Font, Font>(FontReferenceComparer.Instance);
                ApplyRescaledFontsRecursive(root, newScale, oldSpecs, remapped, true);
                for (int i = 0; i < retired.Count; ++i)
                {
                    if (retired[i] != null)
                    {
                        retired[i].Dispose();
                    }
                }
            }

            private Font RemapOwnedFont(
                Font current,
                float newScale,
                Dictionary<Font, FontSpec> oldSpecs,
                Dictionary<Font, Font> remapped)
            {
                if (current == null || !oldSpecs.ContainsKey(current))
                {
                    return null;
                }
                Font replacement;
                if (!remapped.TryGetValue(current, out replacement))
                {
                    FontSpec spec = oldSpecs[current];
                    replacement = Create(spec.Family, spec.SizePt, newScale, spec.Style);
                    remapped[current] = replacement;
                }
                return replacement;
            }

            private void RemapCellStyleFont(
                DataGridViewCellStyle style,
                float newScale,
                Dictionary<Font, FontSpec> oldSpecs,
                Dictionary<Font, Font> remapped)
            {
                if (style == null || style.Font == null)
                {
                    return;
                }
                Font replacement = RemapOwnedFont(style.Font, newScale, oldSpecs, remapped);
                if (replacement != null)
                {
                    style.Font = replacement;
                }
            }

            private void ApplyRescaledFontsRecursive(
                Control ctrl,
                float newScale,
                Dictionary<Font, FontSpec> oldSpecs,
                Dictionary<Font, Font> remapped,
                bool isRoot)
            {
                if (ctrl == null)
                {
                    return;
                }
                Font current = ctrl.Font;
                bool hasExplicitOwnedFont = current != null &&
                                            oldSpecs.ContainsKey(current) &&
                                            (isRoot || ctrl.Parent == null || !ReferenceEquals(current, ctrl.Parent.Font));
                if (hasExplicitOwnedFont)
                {
                    Font replacement = RemapOwnedFont(current, newScale, oldSpecs, remapped);
                    if (replacement != null)
                    {
                        ctrl.ResetFont();
                        ctrl.Font = replacement;
                    }
                }

                DataGridView dgv = ctrl as DataGridView;
                if (dgv != null)
                {
                    RemapCellStyleFont(dgv.ColumnHeadersDefaultCellStyle, newScale, oldSpecs, remapped);
                    RemapCellStyleFont(dgv.DefaultCellStyle, newScale, oldSpecs, remapped);
                    RemapCellStyleFont(dgv.RowHeadersDefaultCellStyle, newScale, oldSpecs, remapped);
                    RemapCellStyleFont(dgv.RowsDefaultCellStyle, newScale, oldSpecs, remapped);
                    RemapCellStyleFont(dgv.AlternatingRowsDefaultCellStyle, newScale, oldSpecs, remapped);
                    for (int c = 0; c < dgv.Columns.Count; ++c)
                    {
                        DataGridViewColumn col = dgv.Columns[c];
                        if (col.HasDefaultCellStyle)
                        {
                            RemapCellStyleFont(col.DefaultCellStyle, newScale, oldSpecs, remapped);
                        }
                        if (col.HeaderCell != null && col.HeaderCell.HasStyle)
                        {
                            RemapCellStyleFont(col.HeaderCell.Style, newScale, oldSpecs, remapped);
                        }
                    }
                    int rowHeight = Math.Max(24, (int)Math.Round(28f * newScale));
                    dgv.RowTemplate.Height = rowHeight;
                    for (int r = 0; r < dgv.Rows.Count; ++r)
                    {
                        if (!dgv.Rows[r].IsNewRow)
                        {
                            dgv.Rows[r].Height = rowHeight;
                        }
                    }
                    if (dgv.IsHandleCreated && dgv.ColumnHeadersVisible)
                    {
                        dgv.AutoResizeColumnHeadersHeight();
                    }
                }

                for (int i = 0; i < ctrl.Controls.Count; ++i)
                {
                    ApplyRescaledFontsRecursive(ctrl.Controls[i], newScale, oldSpecs, remapped, false);
                }
            }

            public List<Font> DetachAll()
            {
                var detached = new List<Font>(_allocated);
                _allocated.Clear();
                _specs.Clear();
                return detached;
            }

            public void Dispose()
            {
                DisposeFontList(DetachAll());
            }
        }

        public static void DisposeFontList(List<Font> fonts)
        {
            if (fonts == null)
            {
                return;
            }
            for (int i = 0; i < fonts.Count; ++i)
            {
                if (fonts[i] != null)
                {
                    fonts[i].Dispose();
                }
            }
            fonts.Clear();
        }

        public static float GetDpiScale(Control control, float? testScaleOverride = null)
        {
            if (testScaleOverride.HasValue)
            {
                return Math.Max(1.0f, Math.Min(3.0f, testScaleOverride.Value));
            }

            try
            {
                if (control != null && control.IsHandleCreated)
                {
                    uint winDpi = GetDpiForWindow(control.Handle);
                    if (winDpi >= 72)
                    {
                        return Math.Max(1.0f, Math.Min(3.0f, winDpi / 96.0f));
                    }
                }
            }
            catch
            {
            }

            try
            {
                Point cursor = Cursor.Position;
                IntPtr hMon = MonitorFromPoint(new POINT { X = cursor.X, Y = cursor.Y }, MONITOR_DEFAULTTONEAREST);
                if (hMon != IntPtr.Zero)
                {
                    uint dx, dy;
                    if (GetDpiForMonitor(hMon, MDT_EFFECTIVE_DPI, out dx, out dy) == 0 && dx >= 72)
                    {
                        return Math.Max(1.0f, Math.Min(3.0f, dx / 96.0f));
                    }
                }
            }
            catch
            {
            }

            try
            {
                uint sysDpi = GetDpiForSystem();
                if (sysDpi >= 72)
                {
                    return Math.Max(1.0f, Math.Min(3.0f, sysDpi / 96.0f));
                }
            }
            catch
            {
            }

            try
            {
                using (Graphics g = Graphics.FromHwnd(IntPtr.Zero))
                {
                    if (g.DpiX >= 72.0f)
                    {
                        return Math.Max(1.0f, Math.Min(3.0f, g.DpiX / 96.0f));
                    }
                }
            }
            catch
            {
            }

            return 1.0f;
        }

        public static int Scale(int px96, float scale)
        {
            return (int)Math.Round(px96 * scale);
        }

        public static float ScaleF(float px96, float scale)
        {
            return (float)Math.Round(px96 * scale);
        }

        public static Size ScaleSize(int w96, int h96, float scale)
        {
            return new Size(Scale(w96, scale), Scale(h96, scale));
        }

        public static Padding ScalePadding(int l, int t, int r, int b, float scale)
        {
            return new Padding(Scale(l, scale), Scale(t, scale), Scale(r, scale), Scale(b, scale));
        }

        public static Padding ScalePadding(int all, float scale)
        {
            int s = Scale(all, scale);
            return new Padding(s);
        }

        // Always emit scale-locked GraphicsUnit.Pixel fonts so secondary monitors on mixed-DPI
        // Windows 11 setups and multi-DPI self-tests share one exact typographic code path.
        public static Font CreateFont(string family, float sizePt, float scale, FontStyle style = FontStyle.Regular)
        {
            float clamped = Math.Max(1.0f, Math.Min(3.0f, scale));
            return new Font(family, sizePt * (96.0f / 72.0f) * clamped, style, GraphicsUnit.Pixel);
        }

        public static Size ClampToWorkingArea(Size desiredOuterSize, float scale, bool bypassForSimulatedDpiTest = false)
        {
            if (bypassForSimulatedDpiTest)
            {
                return desiredOuterSize;
            }

            try
            {
                Rectangle wa = Screen.FromPoint(Cursor.Position).WorkingArea;
                if (wa.Width > 0 && wa.Height > 0)
                {
                    int margin = Scale(24, scale);
                    int maxW = Math.Max(360, wa.Width - margin);
                    int maxH = Math.Max(260, wa.Height - margin);
                    return new Size(Math.Min(desiredOuterSize.Width, maxW), Math.Min(desiredOuterSize.Height, maxH));
                }
            }
            catch
            {
            }

            return desiredOuterSize;
        }

        public static Size ClampClientSizeToWorkingArea(Form form, Size desiredClientSize, float scale, bool bypassForSimulatedDpiTest = false)
        {
            if (bypassForSimulatedDpiTest)
            {
                return desiredClientSize;
            }

            try
            {
                Rectangle wa = Screen.FromPoint(Cursor.Position).WorkingArea;
                if (wa.Width > 0 && wa.Height > 0)
                {
                    int nonClientW = Scale(16, scale);
                    int nonClientH = Math.Max(Scale(40, scale), SystemInformation.CaptionHeight + Scale(16, scale));
                    if (form != null && form.IsHandleCreated)
                    {
                        int actualNcW = form.Width - form.ClientSize.Width;
                        int actualNcH = form.Height - form.ClientSize.Height;
                        if (actualNcW > 0) nonClientW = Math.Max(nonClientW, actualNcW);
                        if (actualNcH > 0) nonClientH = Math.Max(nonClientH, actualNcH);
                    }
                    int margin = Scale(24, scale);
                    int maxW = Math.Max(340, wa.Width - margin - nonClientW);
                    int maxH = Math.Max(220, wa.Height - margin - nonClientH);
                    return new Size(Math.Min(desiredClientSize.Width, maxW), Math.Min(desiredClientSize.Height, maxH));
                }
            }
            catch
            {
            }

            return desiredClientSize;
        }

        public static string GetComboItemDisplayText(ComboBox cmb, object item)
        {
            if (item == null)
            {
                return string.Empty;
            }
            if (cmb != null && string.Equals(cmb.DisplayMember, "Value", StringComparison.Ordinal) && item is KeyValuePair<string, string>)
            {
                return ((KeyValuePair<string, string>)item).Value ?? string.Empty;
            }
            return Convert.ToString(item, CultureInfo.InvariantCulture) ?? string.Empty;
        }

        public static void SuspendContainerTree(Control root, List<Control> suspendedOut, Func<Control, bool> shouldSkipSubtree = null)
        {
            if (root == null || suspendedOut == null || root.IsDisposed)
            {
                return;
            }
            if (shouldSkipSubtree != null && shouldSkipSubtree(root))
            {
                return;
            }
            if (root is ContainerControl || root is Panel || root is GroupBox)
            {
                root.SuspendLayout();
                suspendedOut.Add(root);
            }
            if (root.HasChildren)
            {
                for (int i = 0; i < root.Controls.Count; ++i)
                {
                    SuspendContainerTree(root.Controls[i], suspendedOut, shouldSkipSubtree);
                }
            }
        }

        public static void ResumeSuspendedContainers(List<Control> suspended, bool performLayoutOnRoot = false)
        {
            if (suspended == null || suspended.Count == 0)
            {
                return;
            }
            Control root = suspended[0];
            for (int i = suspended.Count - 1; i >= 0; --i)
            {
                Control ctrl = suspended[i];
                if (ctrl != null && !ctrl.IsDisposed)
                {
                    ctrl.ResumeLayout(false);
                }
            }
            suspended.Clear();
            if (performLayoutOnRoot && root != null && !root.IsDisposed)
            {
                root.PerformLayout();
            }
        }

        public static void FitComboBoxWidth(ComboBox cmb, float scale, int minWidth96 = 120, int maxWidth96 = 440, Font referenceFont = null, Graphics measureGraphics = null)
        {
            if (cmb == null)
            {
                return;
            }
            Font f = referenceFont ?? cmb.Font ?? SystemFonts.MessageBoxFont;
            int maxTextW = 0;
            Graphics ownedGraphics = measureGraphics == null ? Graphics.FromHwnd(IntPtr.Zero) : null;
            try
            {
                Graphics g = measureGraphics ?? ownedGraphics;
                for (int i = 0; i < cmb.Items.Count; ++i)
                {
                    string text = GetComboItemDisplayText(cmb, cmb.Items[i]);
                    if (string.IsNullOrEmpty(text))
                    {
                        continue;
                    }
                    Size sz = TextRenderer.MeasureText(g, text, f, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                    if (sz.Width > maxTextW)
                    {
                        maxTextW = sz.Width;
                    }
                }
            }
            finally
            {
                if (ownedGraphics != null)
                {
                    ownedGraphics.Dispose();
                }
            }
            int chromePad = Math.Max(SystemInformation.VerticalScrollBarWidth + Scale(16, scale), Scale(36, scale));
            int needed = maxTextW + chromePad;
            int minPx = Scale(minWidth96, scale);
            int maxPx = Math.Max(minPx, Scale(maxWidth96, scale));
            int targetDropDownW = Math.Max(minPx, needed);
            int targetW = Math.Max(minPx, Math.Min(maxPx, needed));
            if (cmb.DropDownWidth != targetDropDownW)
            {
                cmb.DropDownWidth = targetDropDownW;
            }
            if (cmb.Width != targetW)
            {
                cmb.Width = targetW;
            }
        }

        public static int MeasureWrappedCheckBoxHeight(string text, Font font, int totalControlWidth, float scale)
        {
            int availTextW = Math.Max(40, totalControlWidth - Scale(26, scale));
            Size sz = TextRenderer.MeasureText(
                text ?? string.Empty,
                font ?? SystemFonts.MessageBoxFont,
                new Size(availTextW, int.MaxValue),
                TextFormatFlags.WordBreak | TextFormatFlags.TextBoxControl);
            return Math.Max(Scale(24, scale), sz.Height + Scale(8, scale));
        }

        public static void HandleFormDpiChanged(
            Form form,
            DpiChangedEventArgs e,
            ref float currentScale,
            DpiFontBag fontBag,
            int minOuterW96,
            int minOuterH96,
            Action afterScale)
        {
            if (form == null || e == null || e.DeviceDpiOld <= 0 || e.DeviceDpiNew <= 0 || e.DeviceDpiOld == e.DeviceDpiNew)
            {
                return;
            }

            float ratio = (float)e.DeviceDpiNew / (float)e.DeviceDpiOld;
            float nextScale = Math.Max(1.0f, Math.Min(3.0f, e.DeviceDpiNew / 96.0f));
            RescaleFormInternal(form, ratio, nextScale, ref currentScale, fontBag, e.SuggestedRectangle, minOuterW96, minOuterH96, false, afterScale);
        }

        public static void RescaleFormForTest(
            Form form,
            float oldScale,
            float newScale,
            ref float currentScale,
            DpiFontBag fontBag,
            int minOuterW96,
            int minOuterH96,
            Action afterScale)
        {
            if (form == null || oldScale <= 0.0f || newScale <= 0.0f || Math.Abs(oldScale - newScale) < 0.001f)
            {
                return;
            }
            float ratio = newScale / oldScale;
            int ncW = Math.Max(0, form.Width - form.ClientSize.Width);
            int ncH = Math.Max(0, form.Height - form.ClientSize.Height);
            var suggested = new Rectangle(
                form.Left,
                form.Top,
                ncW + Math.Max(180, (int)Math.Round(form.ClientSize.Width * ratio)),
                ncH + Math.Max(120, (int)Math.Round(form.ClientSize.Height * ratio)));
            RescaleFormInternal(form, ratio, newScale, ref currentScale, fontBag, suggested, minOuterW96, minOuterH96, true, afterScale);
        }

        private static void RescaleFormInternal(
            Form form,
            float ratio,
            float nextScale,
            ref float currentScale,
            DpiFontBag fontBag,
            Rectangle targetBounds,
            int minOuterW96,
            int minOuterH96,
            bool bypassWorkingAreaClamp,
            Action afterScale)
        {
            currentScale = Math.Max(1.0f, Math.Min(3.0f, nextScale));

            form.SuspendLayout();
            try
            {
                form.MinimumSize = Size.Empty;
                // Control.Scale already scales Size, Location, MinimumSize, Padding, Margin,
                // and TableLayoutPanel SizeType.Absolute styles in .NET Framework 4.8.
                // Order font vs geometry scaling by direction so AutoSizeMode.GrowOnly buttons
                // and GroupBoxes neither double-grow on upscale nor clamp on downscale.
                if (ratio < 1.0f)
                {
                    if (fontBag != null)
                    {
                        fontBag.RescaleTree(form, currentScale);
                    }
                    for (int i = 0; i < form.Controls.Count; ++i)
                    {
                        form.Controls[i].Scale(new SizeF(ratio, ratio));
                    }
                }
                else
                {
                    for (int i = 0; i < form.Controls.Count; ++i)
                    {
                        form.Controls[i].Scale(new SizeF(ratio, ratio));
                    }
                    if (fontBag != null)
                    {
                        fontBag.RescaleTree(form, currentScale);
                    }
                }
                RescaleDataGridViewsRecursive(form, currentScale);
                form.Bounds = targetBounds;
                if (minOuterW96 > 0 && minOuterH96 > 0)
                {
                    form.MinimumSize = ClampToWorkingArea(ScaleSize(minOuterW96, minOuterH96, currentScale), currentScale, bypassWorkingAreaClamp);
                }
                if (afterScale != null)
                {
                    afterScale();
                }
            }
            finally
            {
                form.ResumeLayout(true);
                form.PerformLayout();
            }
        }

        private static void RescaleDataGridViewsRecursive(Control parent, float scale)
        {
            if (parent == null)
            {
                return;
            }
            var dgv = parent as DataGridView;
            if (dgv != null)
            {
                int rowH = Math.Max(24, Scale(28, scale));
                if (dgv.RowTemplate != null)
                {
                    dgv.RowTemplate.Height = rowH;
                }
                for (int r = 0; r < dgv.Rows.Count; ++r)
                {
                    dgv.Rows[r].Height = rowH;
                }
                dgv.AutoResizeColumnHeadersHeight();
                return;
            }

            for (int i = 0; i < parent.Controls.Count; ++i)
            {
                RescaleDataGridViewsRecursive(parent.Controls[i], scale);
            }
        }

        public static void PrepareOffScreenForLayoutTest(Form form)
        {
            if (form == null)
            {
                return;
            }
            bool prevActive = s_offScreenLayoutTestActive;
            s_offScreenLayoutTestActive = true;
            try
            {
                form.StartPosition = FormStartPosition.Manual;
                form.Location = new Point(-32000, -32000);
                form.ShowInTaskbar = false;
                form.Opacity = 0.0;
                form.Show();
                form.PerformLayout();
                Application.DoEvents();
            }
            finally
            {
                s_offScreenLayoutTestActive = prevActive;
            }
        }

        public static void VerifyNoClippedControls(Control root, string context, float scale)
        {
            if (root == null)
            {
                throw new ArgumentNullException("root");
            }
            using (Graphics g = Graphics.FromHwnd(IntPtr.Zero))
            {
                VerifyControlTreeRecursive(root, context, scale, true, g);
            }
        }

        private static void VerifyControlTreeRecursive(Control ctrl, string context, float scale, bool isRoot, Graphics measureG)
        {
            if (!ctrl.Visible)
            {
                return;
            }

            string id = context + " -> " + ctrl.GetType().Name + (string.IsNullOrEmpty(ctrl.Text) ? "" : (" ['" + ShortText(ctrl.Text) + "']"));

            if (ctrl.Width <= 0 || ctrl.Height <= 0)
            {
                throw new Exception("Degenerate control size " + ctrl.Size + " at " + id);
            }

            if (!isRoot && ctrl.Parent != null)
            {
                Control p = ctrl.Parent;
                var sc = p as ScrollableControl;
                bool parentAutoScroll = (sc != null && sc.AutoScroll);
                if (!parentAutoScroll)
                {
                    if (ctrl.Left < -2 || ctrl.Right > p.ClientSize.Width + 2)
                    {
                        throw new Exception("Horizontal clip at " + id + ": bounds=" + ctrl.Bounds + ", parent=" + p.GetType().Name + " client=" + p.ClientSize);
                    }
                    if (ctrl.Top < -2 || ctrl.Bottom > p.ClientSize.Height + 2)
                    {
                        throw new Exception("Vertical clip at " + id + ": bounds=" + ctrl.Bounds + ", parent=" + p.GetType().Name + " client=" + p.ClientSize);
                    }
                }
                else
                {
                    if (sc.HorizontalScroll.Visible)
                    {
                        throw new Exception("Unexpected horizontal scrollbar on " + p.GetType().Name + " containing " + id + " (client=" + p.ClientSize + ", ctrl=" + ctrl.Bounds + ")");
                    }
                    if (ctrl.Left < -2 || ctrl.Right > p.ClientSize.Width + 2)
                    {
                        throw new Exception("Horizontal overflow in AutoScroll container at " + id + ": bounds=" + ctrl.Bounds + ", parent client=" + p.ClientSize);
                    }
                }
            }

            var cmb = ctrl as ComboBox;
            if (cmb != null && cmb.DropDownStyle == ComboBoxStyle.DropDownList && cmb.Items.Count > 0)
            {
                int maxTextW = 0;
                string widestText = string.Empty;
                for (int i = 0; i < cmb.Items.Count; ++i)
                {
                    string itemText = GetComboItemDisplayText(cmb, cmb.Items[i]);
                    Size sz = TextRenderer.MeasureText(measureG, itemText, cmb.Font, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                    if (sz.Width > maxTextW)
                    {
                        maxTextW = sz.Width;
                        widestText = itemText;
                    }
                }
                int minNeeded = maxTextW + Math.Max(SystemInformation.VerticalScrollBarWidth, Scale(18, scale)) + Scale(8, scale);
                if (cmb.Width + 2 < minNeeded)
                {
                    throw new Exception("ComboBox text truncated at " + id + ": width=" + cmb.Width + " < needed=" + minNeeded + " for item '" + ShortText(widestText) + "'");
                }
            }

            if (ctrl.GetType() == typeof(Button) && !string.IsNullOrEmpty(ctrl.Text))
            {
                Size textSz = TextRenderer.MeasureText(measureG, ctrl.Text, ctrl.Font, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.SingleLine);
                if (ctrl.ClientSize.Width + 2 < textSz.Width + Scale(8, scale) || ctrl.ClientSize.Height + 2 < textSz.Height + Scale(2, scale))
                {
                    throw new Exception("Button text clipped at " + id + ": client=" + ctrl.ClientSize + ", text=" + textSz);
                }
            }

            if ((ctrl is CheckBox || ctrl is RadioButton) && !string.IsNullOrEmpty(ctrl.Text))
            {
                var btnBase = (ButtonBase)ctrl;
                if (btnBase.UseMnemonic && HasUnescapedAmpersand(ctrl.Text))
                {
                    throw new Exception("Unescaped '&' mnemonic in toggle at " + id);
                }
                if (ctrl.AutoSize)
                {
                    Size pref = ctrl.PreferredSize;
                    if (ctrl.Width + 2 < pref.Width || ctrl.Height + 2 < pref.Height)
                    {
                        throw new Exception("AutoSize toggle clipped at " + id + ": size=" + ctrl.Size + ", pref=" + pref);
                    }
                }
                else
                {
                    int availW = Math.Max(20, ctrl.ClientSize.Width - Scale(26, scale));
                    Size wrapped = TextRenderer.MeasureText(measureG, ctrl.Text, ctrl.Font, new Size(availW, int.MaxValue), TextFormatFlags.WordBreak | TextFormatFlags.TextBoxControl);
                    if (ctrl.ClientSize.Height + 4 < wrapped.Height)
                    {
                        throw new Exception("Wrapped toggle height clipped at " + id + ": client=" + ctrl.ClientSize + ", wrapped=" + wrapped);
                    }
                }
            }

            var lbl = ctrl as Label;
            if (lbl != null)
            {
                if (lbl.UseMnemonic)
                {
                    throw new Exception("Label UseMnemonic must be false to prevent swallowed '&' at " + id);
                }
                if (!string.IsNullOrEmpty(lbl.Text))
                {
                    if (lbl.AutoSize && lbl.Dock == DockStyle.None && lbl.MaximumSize.Width == 0)
                    {
                        Size pref = lbl.PreferredSize;
                        if (lbl.Width + 2 < pref.Width || lbl.Height + 2 < pref.Height)
                        {
                            throw new Exception("Label text clipped at " + id + ": size=" + lbl.Size + ", pref=" + pref);
                        }
                    }
                    else
                    {
                        Size prefAtW = lbl.GetPreferredSize(new Size(Math.Max(1, lbl.Width), 0));
                        if (lbl.Height + 3 < prefAtW.Height || lbl.Width + 3 < prefAtW.Width)
                        {
                            throw new Exception("Wrapped Label clipped at " + id + ": size=" + lbl.Size + ", prefAtWidth=" + prefAtW);
                        }
                    }
                }
            }

            var grp = ctrl as GroupBox;
            if (grp != null && !string.IsNullOrEmpty(grp.Text))
            {
                if (HasUnescapedAmpersand(grp.Text))
                {
                    throw new Exception("Unescaped single '&' in GroupBox.Text (must escape as '&&') at " + id);
                }
                string renderedHdr = grp.Text.Replace("&&", "&");
                Size hdrSz = TextRenderer.MeasureText(measureG, renderedHdr, grp.Font, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                if (grp.ClientSize.Width + 2 < hdrSz.Width + Scale(16, scale))
                {
                    throw new Exception("GroupBox header clipped at " + id + ": clientW=" + grp.ClientSize.Width + ", hdrW=" + hdrSz.Width);
                }
            }

            var tb = ctrl as TextBox;
            if (tb != null && !tb.Multiline)
            {
                if (tb.Height < tb.Font.Height || tb.Width < Scale(40, scale))
                {
                    throw new Exception("Single-line TextBox undersized at " + id + ": size=" + tb.Size + ", fontH=" + tb.Font.Height);
                }
            }

            if (ctrl is Form || ctrl is Panel || ctrl is GroupBox)
            {
                for (int i = 0; i < ctrl.Controls.Count; ++i)
                {
                    VerifyControlTreeRecursive(ctrl.Controls[i], context, scale, false, measureG);
                }
            }
        }

        private static bool HasUnescapedAmpersand(string s)
        {
            if (string.IsNullOrEmpty(s))
            {
                return false;
            }
            for (int i = 0; i < s.Length; ++i)
            {
                if (s[i] == '&')
                {
                    if (i + 1 < s.Length && s[i + 1] == '&')
                    {
                        ++i; // Properly escaped '&&'
                    }
                    else
                    {
                        return true;
                    }
                }
            }
            return false;
        }

        private static string ShortText(string s)
        {
            if (string.IsNullOrEmpty(s))
            {
                return string.Empty;
            }
            string flat = s.Replace("\r", " ").Replace("\n", " ");
            return flat.Length > 48 ? (flat.Substring(0, 45) + "...") : flat;
        }
    }
}
